#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace az::audio {

enum class EqPreset { Flat, Voice, Bass, Treble };

inline EqPreset parse_eq_preset(const std::string& name) {
    if (name == "voice") return EqPreset::Voice;
    if (name == "bass") return EqPreset::Bass;
    if (name == "treble") return EqPreset::Treble;
    return EqPreset::Flat;
}

// Lightweight mono biquad EQ + preamp boost + soft limiter + linear gain
// multiplier (used for sleep fade-out). Runs on the decoded mono PCM buffer.
class AudioDsp {
public:
    void configure(int sample_rate, EqPreset preset, int boost_db);
    void reset();
    void process_mono(int16_t* samples, size_t count, float fade_gain = 1.0f);

private:
    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() {
            z1 = 0.0f;
            z2 = 0.0f;
        }

        float step(float x) {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    int sample_rate_ = 0;
    EqPreset preset_ = EqPreset::Flat;
    int boost_db_ = 0;
    float linear_gain_ = 1.0f;
    bool use_filter_a_ = false;
    bool use_filter_b_ = false;
    Biquad filter_a_{};
    Biquad filter_b_{};
};

}  // namespace az::audio
