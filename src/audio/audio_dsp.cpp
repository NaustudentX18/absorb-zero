#include "audio_dsp.h"

#include <algorithm>
#include <cmath>

namespace az::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

template <typename BiquadT>
void make_highpass(BiquadT* bq, int rate, double freq_hz, double q = 0.707) {
    const double w0 = 2.0 * kPi * freq_hz / static_cast<double>(rate);
    const double cosw = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    bq->b0 = static_cast<float>(((1.0 + cosw) * 0.5) / a0);
    bq->b1 = static_cast<float>(-(1.0 + cosw) / a0);
    bq->b2 = static_cast<float>(((1.0 + cosw) * 0.5) / a0);
    bq->a1 = static_cast<float>((-2.0 * cosw) / a0);
    bq->a2 = static_cast<float>((1.0 - alpha) / a0);
}

template <typename BiquadT>
void make_low_shelf(BiquadT* bq, int rate, double freq_hz, double gain_db) {
    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * freq_hz / static_cast<double>(rate);
    const double cosw = std::cos(w0);
    const double sinw = std::sin(w0);
    const double alpha = sinw / 2.0 * std::sqrt(2.0);
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) + (A - 1.0) * cosw + two_sqrt_a_alpha;
    bq->b0 = static_cast<float>((A * ((A + 1.0) - (A - 1.0) * cosw + two_sqrt_a_alpha)) / a0);
    bq->b1 = static_cast<float>((2.0 * A * ((A - 1.0) - (A + 1.0) * cosw)) / a0);
    bq->b2 = static_cast<float>((A * ((A + 1.0) - (A - 1.0) * cosw - two_sqrt_a_alpha)) / a0);
    bq->a1 = static_cast<float>((-2.0 * ((A - 1.0) + (A + 1.0) * cosw)) / a0);
    bq->a2 = static_cast<float>(((A + 1.0) + (A - 1.0) * cosw - two_sqrt_a_alpha) / a0);
}

template <typename BiquadT>
void make_high_shelf(BiquadT* bq, int rate, double freq_hz, double gain_db) {
    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * freq_hz / static_cast<double>(rate);
    const double cosw = std::cos(w0);
    const double sinw = std::sin(w0);
    const double alpha = sinw / 2.0 * std::sqrt(2.0);
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;
    const double a0 = (A + 1.0) - (A - 1.0) * cosw + two_sqrt_a_alpha;
    bq->b0 = static_cast<float>((A * ((A + 1.0) + (A - 1.0) * cosw + two_sqrt_a_alpha)) / a0);
    bq->b1 = static_cast<float>((-2.0 * A * ((A - 1.0) + (A + 1.0) * cosw)) / a0);
    bq->b2 = static_cast<float>((A * ((A + 1.0) + (A - 1.0) * cosw - two_sqrt_a_alpha)) / a0);
    bq->a1 = static_cast<float>((2.0 * ((A - 1.0) - (A + 1.0) * cosw)) / a0);
    bq->a2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cosw - two_sqrt_a_alpha) / a0);
}

// Smooth soft-clipper above 26000 to prevent harsh clipping when preamp boost
// pushes loud peaks near 32767.
int16_t soft_limit(float x) {
    constexpr float kThresh = 26000.0f;
    constexpr float kHead = 6767.0f;
    if (x > kThresh) {
        const float over = (x - kThresh) / kHead;
        x = kThresh + kHead * (over / (1.0f + over));
    } else if (x < -kThresh) {
        const float over = (-x - kThresh) / kHead;
        x = -(kThresh + kHead * (over / (1.0f + over)));
    }
    return static_cast<int16_t>(std::clamp(x, -32768.0f, 32767.0f));
}

}  // namespace

void AudioDsp::configure(int sample_rate, EqPreset preset, int boost_db) {
    const int rate = sample_rate > 0 ? sample_rate : 24000;
    const int clamped_boost = std::clamp(boost_db, 0, 12);
    linear_gain_ = static_cast<float>(std::pow(10.0, static_cast<double>(clamped_boost) / 20.0));

    if (rate == sample_rate_ && preset == preset_ && clamped_boost == boost_db_) {
        return;
    }

    sample_rate_ = rate;
    preset_ = preset;
    boost_db_ = clamped_boost;
    filter_a_.reset();
    filter_b_.reset();
    use_filter_a_ = false;
    use_filter_b_ = false;

    switch (preset_) {
        case EqPreset::Voice:
            make_highpass(&filter_a_, rate, 110.0);
            make_high_shelf(&filter_b_, rate, 2400.0, 3.5);
            use_filter_a_ = true;
            use_filter_b_ = true;
            break;
        case EqPreset::Bass:
            make_low_shelf(&filter_a_, rate, 180.0, 4.5);
            use_filter_a_ = true;
            break;
        case EqPreset::Treble:
            make_high_shelf(&filter_a_, rate, 3200.0, 4.5);
            use_filter_a_ = true;
            break;
        case EqPreset::Flat:
        default:
            break;
    }
}

void AudioDsp::reset() {
    filter_a_.reset();
    filter_b_.reset();
}

void AudioDsp::process_mono(int16_t* samples, size_t count, float fade_gain) {
    if (!samples || count == 0) return;
    if (!use_filter_a_ && !use_filter_b_ && boost_db_ == 0 && fade_gain >= 0.999f) {
        return;
    }
    const float gain = linear_gain_ * std::clamp(fade_gain, 0.0f, 1.0f);
    for (size_t i = 0; i < count; ++i) {
        float x = static_cast<float>(samples[i]);
        if (use_filter_a_) x = filter_a_.step(x);
        if (use_filter_b_) x = filter_b_.step(x);
        x *= gain;
        samples[i] = soft_limit(x);
    }
}

}  // namespace az::audio
