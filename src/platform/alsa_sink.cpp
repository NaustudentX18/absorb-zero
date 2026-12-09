/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "alsa_sink.h"

// ALSA is a Linux-only dependency. The build system sets AZ_USE_ALSA=0 for
// desktop hosts without it; on Linux the sink is always compiled in.
#if !defined(AZ_USE_ALSA)
#if defined(__linux__)
#define AZ_USE_ALSA 1
#else
#define AZ_USE_ALSA 0
#endif
#endif

#if AZ_USE_ALSA

#include "alsa_min.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

namespace sc::platform {
namespace {

// Upper bound for the SCHED_FIFO priority we ask for (G9).
constexpr int kMaxRtPriority = 80;

// Requested device latencies in microseconds, tried in order. The ES8389
// codec only accepts certain period sizes, so the first value that the
// hardware accepts wins.
constexpr unsigned int kLatencyCandidatesUs[] = {50000, 20000, 10000};

// Mono samples converted per chunk. Bounds the staging buffer to 32 kB.
constexpr size_t kMonoChunkSamples = 4096;

constexpr size_t kPageSize = 4096;

// Page-locks a hot buffer. The device caps RLIMIT_MEMLOCK at 8 MB, so this
// can legitimately fail; the audio path keeps running without the lock.
bool lock_hot_pages(void* ptr, size_t len) {
    if (!ptr || len == 0) return false;
    return ::mlock(ptr, len) == 0;
}

// Per-thread flag: the feeding thread asks for SCHED_FIFO exactly once.
thread_local bool t_realtime_requested = false;

} // namespace

AlsaSink::~AlsaSink() {
    close();
    if (upsample_buf_) {
        ::munlock(upsample_buf_, upsample_capacity_ * sizeof(int16_t));
        std::free(upsample_buf_);
    }
}

bool AlsaSink::open(const char* device, std::string* error) {
    close();

    if (!device || !*device) {
        if (error) *error = "no ALSA device given";
        return false;
    }

    struct az_snd_pcm* pcm = nullptr;
    int rc = snd_pcm_open(&pcm, device, AZ_SND_PCM_STREAM_PLAYBACK, 0);
    if (rc < 0) {
        if (error) {
            *error = std::string("snd_pcm_open ") + device + ": " + std::strerror(-rc);
        }
        return false;
    }

    // 48 kHz S16_LE stereo (G8). soft_resample lets the plughw layer handle a
    // mismatch with the codec instead of failing the open.
    for (unsigned int latency : kLatencyCandidatesUs) {
        rc = snd_pcm_set_params(pcm,
                                 AZ_SND_PCM_FORMAT_S16_LE,
                                 AZ_SND_PCM_ACCESS_RW_INTERLEAVED,
                                 kChannels,
                                 kSampleRate,
                                 1,
                                 latency);
        if (rc == 0) break;
        snd_pcm_prepare(pcm);
    }
    if (rc < 0) {
        if (error) {
            *error = std::string("snd_pcm_set_params ") + device + ": " + std::strerror(-rc);
        }
        snd_pcm_close(pcm);
        return false;
    }

    pcm_ = pcm;
    frames_written_.store(0, std::memory_order_relaxed);

    if (!upsample_buf_) {
        // Two 48 kHz frames per 24 kHz mono sample, two channels each.
        const size_t frames = kMonoChunkSamples * 2;
        const size_t bytes = frames * kChannels * sizeof(int16_t);
        upsample_capacity_ = bytes / sizeof(int16_t);
        upsample_buf_ = static_cast<int16_t*>(std::aligned_alloc(kPageSize, bytes));
        if (upsample_buf_) {
            lock_hot_pages(upsample_buf_, bytes);
        }
    }

    return true;
}

void AlsaSink::close() {
    if (!pcm_) return;
    // Drain what is queued so playback does not click, but never block on a
    // broken device.
    if (snd_pcm_state(pcm_) == AZ_SND_PCM_STATE_RUNNING) {
        snd_pcm_drain(pcm_);
    }
    snd_pcm_drop(pcm_);
    snd_pcm_close(pcm_);
    pcm_ = nullptr;
}

int AlsaSink::request_realtime_scheduling() {
    int want = kMaxRtPriority;

    struct rlimit limit{};
    if (getrlimit(RLIMIT_RTPRIO, &limit) == 0) {
        if (limit.rlim_cur == RLIM_INFINITY) {
            want = kMaxRtPriority;
        } else {
            want = static_cast<int>(std::min<long>(limit.rlim_cur, kMaxRtPriority));
        }
    }

    // SCHED_FIFO rejects priority 0, and an unprivileged process may not
    // exceed RLIMIT_RTPRIO. Report 0 when no priority can be obtained.
    if (want < 1) {
        rtprio_.store(0, std::memory_order_relaxed);
        return 0;
    }

    struct sched_param param{};
    param.sched_priority = want;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &param) != 0) {
        rtprio_.store(0, std::memory_order_relaxed);
        return 0;
    }

    // Read back what the kernel actually granted.
    int policy = 0;
    struct sched_param granted{};
    if (pthread_getschedparam(pthread_self(), &policy, &granted) != 0 ||
        policy != SCHED_FIFO) {
        rtprio_.store(0, std::memory_order_relaxed);
        return 0;
    }

    rtprio_.store(granted.sched_priority, std::memory_order_relaxed);
    return granted.sched_priority;
}

bool AlsaSink::write_frames(const int16_t* interleaved_stereo, size_t frame_count) {
    if (!pcm_) return false;
    if (frame_count == 0) return true;
    if (!interleaved_stereo) return false;

    // The thread that feeds the device is the one that has to be real-time.
    if (!t_realtime_requested) {
        t_realtime_requested = true;
        request_realtime_scheduling();
    }

    const int16_t* cursor = interleaved_stereo;
    size_t remaining = frame_count;

    while (remaining > 0) {
        const long written = snd_pcm_writei(pcm_, cursor, remaining);
        if (written < 0) {
            const int err = static_cast<int>(written);
            // An underrun is recoverable: re-prepare and write the same data.
            if (snd_pcm_recover(pcm_, err, 1) < 0) return false;
            continue;
        }
        cursor += static_cast<size_t>(written) * kChannels;
        remaining -= static_cast<size_t>(written);
        frames_written_.fetch_add(static_cast<uint64_t>(written), std::memory_order_relaxed);
    }

    return true;
}

bool AlsaSink::write_mono_frames(const int16_t* mono_24k, size_t mono_count) {
    if (!pcm_) return false;
    if (mono_count == 0) return true;
    if (!mono_24k) return false;
    if (!upsample_buf_) return false;

    size_t done = 0;
    while (done < mono_count) {
        const size_t chunk = std::min(mono_count - done, kMonoChunkSamples);
        // 24 kHz mono -> 48 kHz stereo: every mono sample becomes two
        // frames, each carrying the sample in both channels.
        int16_t* out = upsample_buf_;
        for (size_t i = 0; i < chunk; ++i) {
            const int16_t sample = mono_24k[done + i];
            out[0] = sample;
            out[1] = sample;
            out[2] = sample;
            out[3] = sample;
            out += 4;
        }
        if (!write_frames(upsample_buf_, chunk * 2)) return false;
        done += chunk;
    }

    return true;
}

} // namespace sc::platform

#else // !AZ_USE_ALSA

// Hosts without ALSA build the sink as a stub so the app still links.
namespace sc::platform {

AlsaSink::~AlsaSink() = default;

bool AlsaSink::open(const char* device, std::string* error) {
    (void)device;
    if (error) *error = "ALSA is not available on this platform";
    return false;
}

void AlsaSink::close() {}

int AlsaSink::request_realtime_scheduling() { return 0; }

bool AlsaSink::write_frames(const int16_t* interleaved_stereo, size_t frame_count) {
    (void)interleaved_stereo;
    (void)frame_count;
    return false;
}

bool AlsaSink::write_mono_frames(const int16_t* mono_24k, size_t mono_count) {
    (void)mono_24k;
    (void)mono_count;
    return false;
}

} // namespace sc::platform

#endif // AZ_USE_ALSA
