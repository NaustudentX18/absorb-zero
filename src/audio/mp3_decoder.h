/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace az::audio {

// Decodes MPEG audio (MP3) frames with the vendored minimp3 decoder.
//
// The decoder keeps the bit reservoir and the overlap state between frames,
// so one instance must be used for a whole stream: frames have to be fed in
// decode order.
class Mp3Decoder {
public:
    // The largest number of interleaved samples a single MPEG audio frame can
    // produce: 1152 samples per channel, two channels.
    static constexpr size_t kMaxFrameSamples = 1152 * 2;

    Mp3Decoder();
    ~Mp3Decoder();

    Mp3Decoder(const Mp3Decoder&) = delete;
    Mp3Decoder& operator=(const Mp3Decoder&) = delete;

    // Decodes one MP3 frame. Returns the number of samples written into
    // `out` (frames * channels), or 0 when the frame could not be decoded.
    // `out` must be able to hold kMaxFrameSamples samples; a smaller buffer
    // truncates the frame.
    size_t decode_frame(const uint8_t* data, size_t len, int16_t* out, size_t out_capacity);

    // Channel count and sample rate of the last decoded frame, 0 before the
    // first successful decode.
    int channels() const;
    int sample_rate() const;

    // Number of bytes consumed by the last decode_frame() call, including
    // any leading garbage that was skipped.
    size_t last_frame_bytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace az::audio
