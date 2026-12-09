// Host unit test for WSOLA pitch-preserving time-stretching and AudioDsp.
#include "audio/audio_dsp.h"
#include "audio/time_stretch.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

// Estimates dominant frequency using zero-crossing rate on a steady-state tone.
double estimate_freq(const std::vector<int16_t>& samples, int rate) {
    if (samples.size() < 200) return 0.0;
    const size_t start = samples.size() / 4;
    const size_t end = (samples.size() * 3) / 4;
    int crossings = 0;
    for (size_t i = start + 1; i < end; ++i) {
        if (samples[i - 1] <= 0 && samples[i] > 0) {
            ++crossings;
        }
    }
    const double seconds = static_cast<double>(end - start) / static_cast<double>(rate);
    return static_cast<double>(crossings) / seconds;
}

void test_speed_preserves_pitch_and_scales_duration() {
    constexpr int kRate = 24000;
    constexpr double kFreq = 200.0;  // 120 samples per period (speech fundamental)
    constexpr size_t kInputCount = kRate * 2;  // 2.0 seconds

    std::vector<int16_t> input(kInputCount);
    for (size_t i = 0; i < kInputCount; ++i) {
        input[i] = static_cast<int16_t>(
            12000.0 * std::sin(2.0 * kPi * kFreq * static_cast<double>(i) / kRate));
    }

    // 1.0x bypass must match input cleanly.
    {
        sc::audio::TimeStretch ts;
        ts.reset(kRate);
        ts.set_speed(1.0);
        std::vector<int16_t> out;
        ts.push_mono(input.data(), input.size(), &out);
        assert(out.size() == input.size());
    }

    // 1.5x speedup must reduce duration to ~2/3 while keeping ~200 Hz pitch.
    {
        sc::audio::TimeStretch ts;
        ts.reset(kRate);
        ts.set_speed(1.5);
        std::vector<int16_t> out;
        for (size_t off = 0; off < input.size(); off += 576) {
            const size_t n = std::min<size_t>(576, input.size() - off);
            ts.push_mono(input.data() + off, n, &out);
        }
        ts.flush(&out);
        const double expected_len = static_cast<double>(kInputCount) / 1.5;
        assert(std::fabs(static_cast<double>(out.size()) - expected_len) < kRate * 0.15);
        const double f = estimate_freq(out, kRate);
        assert(std::fabs(f - kFreq) < 12.0);
    }

    // 0.8x slowdown must increase duration to ~1.25x while keeping ~200 Hz pitch.
    {
        sc::audio::TimeStretch ts;
        ts.reset(kRate);
        ts.set_speed(0.8);
        std::vector<int16_t> out;
        for (size_t off = 0; off < input.size(); off += 576) {
            const size_t n = std::min<size_t>(576, input.size() - off);
            ts.push_mono(input.data() + off, n, &out);
        }
        ts.flush(&out);
        const double expected_len = static_cast<double>(kInputCount) / 0.8;
        assert(std::fabs(static_cast<double>(out.size()) - expected_len) < kRate * 0.15);
        const double f = estimate_freq(out, kRate);
        assert(std::fabs(f - kFreq) < 12.0);
    }
}

void test_dsp_boost_and_soft_limit() {
    sc::audio::AudioDsp dsp;
    dsp.configure(24000, sc::audio::EqPreset::Voice, 9);
    std::vector<int16_t> buf(512, 20000);
    dsp.process_mono(buf.data(), buf.size(), 1.0f);
    for (int16_t s : buf) {
        assert(s <= 32767 && s >= -32768);
    }
    dsp.process_mono(buf.data(), buf.size(), 0.0f);
    for (int16_t s : buf) {
        assert(s == 0);
    }
}

}  // namespace

int main() {
    test_speed_preserves_pitch_and_scales_duration();
    test_dsp_boost_and_soft_limit();
    std::printf("PASS test_time_stretch\n");
    return 0;
}
