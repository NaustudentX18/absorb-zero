#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sc::audio {

// Pitch-preserving WSOLA (Waveform Similarity Overlap-Add) time-scale
// modifier for mono PCM streams.
//
// Decouples playback tempo (0.5x..3.0x) from pitch so sped-up audiobooks
// remain natural without the chipmunk frequency shift. Designed for low CPU
// and memory overhead on Cortex-A53.
class TimeStretch {
public:
    TimeStretch() = default;

    void reset(int sample_rate);
    void set_speed(double factor);
    double speed() const { return speed_; }
    int sample_rate() const { return sample_rate_; }

    // Pushes mono input samples and appends time-stretched mono output samples
    // into `out` (which is not cleared, only appended to).
    void push_mono(const int16_t* samples, size_t count, std::vector<int16_t>* out);

    // Flushes any buffered tail samples when the stream finishes.
    void flush(std::vector<int16_t>* out);

private:
    void init_window(int sample_rate);
    size_t find_best_match(long center) const;

    int sample_rate_ = 24000;
    double speed_ = 1.0;
    size_t hop_ = 240;      // synthesis hop H_s (10 ms @ 24 kHz)
    long delta_ = 180;      // search radius (+/- 7.5 ms @ 24 kHz)
    bool initialized_ = false;
    double pos_cursor_ = 0.0;

    std::vector<int16_t> in_buf_;
    std::vector<int16_t> natural_tail_;
    std::vector<int32_t> fade_in_q15_;
};

}  // namespace sc::audio
