/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "mp3_decoder.h"

// The vendored minimp3 keeps its implementation behind this macro; only this
// translation unit defines it, so the decoder is compiled exactly once.
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "third_party/minimp3.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

#if defined(__linux__)
#include <sys/mman.h>
#endif

namespace az::audio {
namespace {

// One MPEG audio frame holds at most 1152 samples per channel.
constexpr size_t kMaxSamplesPerChannel = 1152;
constexpr size_t kMaxChannels = 2;
constexpr size_t kScratchSamples = kMaxSamplesPerChannel * kMaxChannels;

constexpr size_t kPageSize = 4096;

// Page-locks the decode scratch buffer. The device caps RLIMIT_MEMLOCK at
// 8 MB, so a failure here is expected on some systems and must never be
// fatal: an unlocked buffer only costs a page fault.
bool lock_hot_pages(void* ptr, size_t len) {
#if defined(__linux__)
    if (!ptr || len == 0) return false;
    return ::mlock(ptr, len) == 0;
#else
    (void)ptr;
    (void)len;
    return false;
#endif
}

} // namespace

struct Mp3Decoder::Impl {
    mp3dec_t dec{};
    int16_t* scratch = nullptr;
    size_t scratch_bytes = 0;
    int channels = 0;
    int rate = 0;
    size_t frame_bytes = 0;

    Impl() {
        mp3dec_init(&dec);

        // Page aligned so the whole scratch buffer can be locked with mlock().
        scratch_bytes = (kScratchSamples * sizeof(int16_t) + kPageSize - 1) / kPageSize * kPageSize;
        scratch = static_cast<int16_t*>(std::aligned_alloc(kPageSize, scratch_bytes));
        if (!scratch) {
            scratch_bytes = 0;
            return;
        }
        std::memset(scratch, 0, scratch_bytes);
        lock_hot_pages(scratch, scratch_bytes);
    }

    ~Impl() {
        if (!scratch) return;
#if defined(__linux__)
        ::munlock(scratch, scratch_bytes);
#endif
        std::free(scratch);
    }
};

Mp3Decoder::Mp3Decoder() : impl_(new Impl()) {}

Mp3Decoder::~Mp3Decoder() = default;

size_t Mp3Decoder::decode_frame(const uint8_t* data, size_t len, int16_t* out, size_t out_capacity) {
    if (!impl_ || !impl_->scratch || !data || !out || out_capacity == 0 || len == 0) return 0;

    mp3dec_frame_info_t info{};
    // minimp3 locates the frame itself and needs the complete frame in the
    // buffer; info.frame_bytes reports how many bytes it consumed.
    const int samples_per_channel =
        mp3dec_decode_frame(&impl_->dec, data, static_cast<int>(len), impl_->scratch, &info);
    impl_->frame_bytes = info.frame_bytes > 0 ? static_cast<size_t>(info.frame_bytes) : 0;

    if (samples_per_channel <= 0 || info.channels <= 0) return 0;

    const size_t total = static_cast<size_t>(samples_per_channel) * static_cast<size_t>(info.channels);
    const size_t written = std::min(total, out_capacity);
    std::memcpy(out, impl_->scratch, written * sizeof(int16_t));

    impl_->channels = info.channels;
    impl_->rate = info.hz;
    return written;
}

int Mp3Decoder::channels() const { return impl_ ? impl_->channels : 0; }

int Mp3Decoder::sample_rate() const { return impl_ ? impl_->rate : 0; }

size_t Mp3Decoder::last_frame_bytes() const { return impl_ ? impl_->frame_bytes : 0; }

} // namespace az::audio
