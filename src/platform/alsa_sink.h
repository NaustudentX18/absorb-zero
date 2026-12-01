/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

// Opaque ALSA PCM handle; defined in alsa_min.h.
struct az_snd_pcm;

namespace az::platform {

// Plays interleaved stereo S16_LE PCM into an ALSA device.
//
// The sink owns the device format (48 kHz, S16_LE, stereo) and the
// real-time scheduling of the thread that feeds it. The frames handed to the
// device are the master clock: frames_written() is what the UI shows as the
// playback position, never a wall-clock estimate.
class AlsaSink {
public:
    static constexpr unsigned int kSampleRate = 48000;
    static constexpr unsigned int kChannels = 2;

    AlsaSink() = default;
    ~AlsaSink();

    AlsaSink(const AlsaSink&) = delete;
    AlsaSink& operator=(const AlsaSink&) = delete;

    // Opens `device` (for example "plughw:CARD=ES8389Audio,DEV=0") and
    // configures it for 48 kHz S16_LE stereo playback.
    bool open(const char* device, std::string* error);

    // Drops any queued audio and closes the device.
    void close();

    bool is_open() const { return pcm_ != nullptr; }

    // The SCHED_FIFO priority that was actually granted, 0 when real-time
    // scheduling could not be obtained. The requested priority is
    // min(80, RLIMIT_RTPRIO).
    int actual_sched_priority() const { return rtprio_.load(std::memory_order_relaxed); }

    // Requests SCHED_FIFO for the calling thread and returns the priority
    // that was actually granted (0 on failure). The thread that feeds the
    // device is the one that should be real-time, so this belongs on the
    // audio thread, not on the thread that opens the device.
    int request_realtime_scheduling();

    // Writes `frame_count` interleaved stereo frames (two int16 per frame).
    // Blocks until the device accepts them. Returns false on a device error
    // that could not be recovered.
    bool write_frames(const int16_t* interleaved_stereo, size_t frame_count);

    // Writes mono 24 kHz samples, upsampled to 48 kHz stereo by repeating
    // each sample into both channels (G16).
    bool write_mono_frames(const int16_t* mono_24k, size_t mono_count);

    // Frames accepted by the device so far; the master clock.
    uint64_t frames_written() const { return frames_written_.load(std::memory_order_relaxed); }

private:
    az_snd_pcm* pcm_ = nullptr;
    std::atomic<int> rtprio_{0};
    std::atomic<uint64_t> frames_written_{0};

    // Owned staging buffer for the mono -> stereo upsample.
    int16_t* upsample_buf_ = nullptr;
    size_t upsample_capacity_ = 0;
};

} // namespace az::platform
