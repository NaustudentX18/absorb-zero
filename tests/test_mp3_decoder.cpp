/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "audio/mp3_decoder.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

// The fixture the server-side transcode produces (G16): MP3, 48 kbps, mono,
// 24 kHz. Override with argv[1] to test a different file.
constexpr const char* kDefaultFixture = "/tmp/probe.mp3";
constexpr int kFixtureChannels = 1;
constexpr int kFixtureSampleRate = 24000;
constexpr double kFixtureSeconds = 5.0;

} // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : kDefaultFixture;

    std::FILE* file = std::fopen(path, "rb");
    if (!file) {
        std::printf("SKIP: no fixture at %s\n", path);
        return 0;
    }
    std::vector<uint8_t> bytes;
    uint8_t chunk[16384];
    size_t read = 0;
    while ((read = std::fread(chunk, 1, sizeof chunk, file)) > 0) {
        bytes.insert(bytes.end(), chunk, chunk + read);
    }
    std::fclose(file);

    assert(!bytes.empty());

    sc::audio::Mp3Decoder decoder;
    std::vector<int16_t> pcm(sc::audio::Mp3Decoder::kMaxFrameSamples);

    // The first frame must decode and describe the stream.
    const size_t samples = decoder.decode_frame(bytes.data(), bytes.size(), pcm.data(), pcm.size());
    assert(samples > 0);
    assert(decoder.channels() == kFixtureChannels);
    assert(decoder.sample_rate() == kFixtureSampleRate);

    // Walk the whole file: every frame must decode, keep the same format and
    // together carry the expected duration.
    size_t offset = decoder.last_frame_bytes();
    size_t total = samples;
    size_t frames = 1;
    while (offset < bytes.size()) {
        const size_t got = decoder.decode_frame(bytes.data() + offset, bytes.size() - offset,
                                                pcm.data(), pcm.size());
        if (got == 0) break;
        assert(decoder.channels() == kFixtureChannels);
        assert(decoder.sample_rate() == kFixtureSampleRate);
        total += got;
        ++frames;
        const size_t consumed = decoder.last_frame_bytes();
        if (consumed == 0) break;
        offset += consumed;
    }

    const double seconds = static_cast<double>(total) / kFixtureSampleRate;
    // MPEG-2 Layer III pads the last frame, so allow a small margin.
    assert(seconds > kFixtureSeconds - 0.5);
    assert(seconds < kFixtureSeconds + 0.5);
    assert(frames > 10);

    std::printf("frames=%zu samples=%zu seconds=%.3f channels=%d rate=%d\n", frames, total, seconds,
                decoder.channels(), decoder.sample_rate());
    return 0;
}
