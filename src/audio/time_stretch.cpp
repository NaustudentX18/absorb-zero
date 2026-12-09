#include "time_stretch.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace sc::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

int16_t clamp_s16(int64_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<int16_t>(v);
}

}  // namespace

void TimeStretch::init_window(int sample_rate) {
    sample_rate_ = sample_rate > 0 ? sample_rate : 24000;
    // 10 ms synthesis hop, clamped for safety across arbitrary sample rates.
    hop_ = static_cast<size_t>(std::clamp(sample_rate_ / 100, 120, 480));
    // 7.5 ms search radius covers typical speech fundamental periods.
    delta_ = static_cast<long>(std::clamp((sample_rate_ * 3) / 400, 90, 360));

    fade_in_q15_.resize(hop_);
    for (size_t i = 0; i < hop_; ++i) {
        const double w = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(i) /
                                               static_cast<double>(hop_)));
        fade_in_q15_[i] = static_cast<int32_t>(std::lround(w * 32768.0));
    }
    natural_tail_.assign(hop_, 0);
}

void TimeStretch::reset(int sample_rate) {
    init_window(sample_rate);
    initialized_ = false;
    pos_cursor_ = 0.0;
    in_buf_.clear();
    in_buf_.reserve(hop_ * 16);
}

void TimeStretch::set_speed(double factor) {
    speed_ = std::clamp(factor, 0.5, 3.0);
}

size_t TimeStretch::find_best_match(long center) const {
    const long min_cand = std::max(0L, center - delta_);
    const long max_avail =
        static_cast<long>(in_buf_.size()) - static_cast<long>(hop_ * 2);
    const long max_cand = std::min(center + delta_, max_avail);
    if (max_cand <= min_cand) {
        return static_cast<size_t>(std::max(0L, min_cand));
    }

    auto score_at = [&](long cand) -> int64_t {
        int64_t diff = 0;
        const int16_t* p = in_buf_.data() + cand;
        const int16_t* t = natural_tail_.data();
        // Decimate by 2 during correlation search for 2x speedup with virtually
        // identical pitch alignment on speech.
        for (size_t k = 0; k < hop_; k += 2) {
            const int32_t d = static_cast<int32_t>(t[k]) - static_cast<int32_t>(p[k]);
            diff += d < 0 ? -d : d;
        }
        return diff;
    };

    long best_cand = std::clamp(center, min_cand, max_cand);
    int64_t best_score = std::numeric_limits<int64_t>::max();
    for (long cand = min_cand; cand <= max_cand; cand += 2) {
        const int64_t s = score_at(cand);
        if (s < best_score) {
            best_score = s;
            best_cand = cand;
        }
    }

    // Fine +/-1 refinement around the coarse winner.
    const long fine_lo = std::max(min_cand, best_cand - 1);
    const long fine_hi = std::min(max_cand, best_cand + 1);
    for (long cand = fine_lo; cand <= fine_hi; ++cand) {
        const int64_t s = score_at(cand);
        if (s < best_score) {
            best_score = s;
            best_cand = cand;
        }
    }
    return static_cast<size_t>(best_cand);
}

void TimeStretch::push_mono(const int16_t* samples, size_t count, std::vector<int16_t>* out) {
    if (!samples || count == 0 || !out) return;

    if (fade_in_q15_.size() != hop_) {
        init_window(sample_rate_);
    }

    // Fast lossless bypass at 1.0x when no buffered history remains.
    if (std::fabs(speed_ - 1.0) < 0.01 && in_buf_.empty()) {
        out->insert(out->end(), samples, samples + count);
        return;
    }

    in_buf_.insert(in_buf_.end(), samples, samples + count);

    if (!initialized_) {
        if (in_buf_.size() < hop_ * 2) return;
        out->insert(out->end(), in_buf_.begin(), in_buf_.begin() + static_cast<ptrdiff_t>(hop_));
        std::copy_n(in_buf_.begin() + static_cast<ptrdiff_t>(hop_), hop_, natural_tail_.begin());
        pos_cursor_ = static_cast<double>(hop_) * speed_;
        initialized_ = true;
    }

    const size_t need_tail = static_cast<size_t>(delta_) + hop_ * 2;
    while (true) {
        const long center = std::llround(pos_cursor_);
        const size_t required = static_cast<size_t>(std::max(0L, center)) + need_tail;
        if (in_buf_.size() < required) break;

        const size_t best = find_best_match(center);
        const size_t out_base = out->size();
        out->resize(out_base + hop_);
        int16_t* dst = out->data() + out_base;
        const int16_t* cand = in_buf_.data() + best;
        const int16_t* tail = natural_tail_.data();

        for (size_t k = 0; k < hop_; ++k) {
            const int32_t w_in = fade_in_q15_[k];
            const int32_t w_out = 32768 - w_in;
            const int64_t mixed = (static_cast<int64_t>(tail[k]) * w_out +
                                   static_cast<int64_t>(cand[k]) * w_in + 16384) >>
                                  15;
            dst[k] = clamp_s16(mixed);
        }

        std::copy_n(in_buf_.begin() + static_cast<ptrdiff_t>(best + hop_), hop_,
                    natural_tail_.begin());
        pos_cursor_ += static_cast<double>(hop_) * speed_;

        // Discard input history that can no longer be reached by future searches.
        const double keep_margin = static_cast<double>(delta_) + static_cast<double>(hop_) * 2.0;
        if (pos_cursor_ > keep_margin) {
            const size_t drop = static_cast<size_t>(pos_cursor_ - keep_margin);
            if (drop > 0 && drop < in_buf_.size()) {
                in_buf_.erase(in_buf_.begin(), in_buf_.begin() + static_cast<ptrdiff_t>(drop));
                pos_cursor_ -= static_cast<double>(drop);
            }
        }
    }
}

void TimeStretch::flush(std::vector<int16_t>* out) {
    if (!out) return;
    if (std::fabs(speed_ - 1.0) < 0.01 && in_buf_.empty()) return;
    if (initialized_ && !natural_tail_.empty()) {
        out->insert(out->end(), natural_tail_.begin(), natural_tail_.end());
    }
    const size_t start = static_cast<size_t>(std::max(0.0, pos_cursor_));
    if (start < in_buf_.size()) {
        out->insert(out->end(), in_buf_.begin() + static_cast<ptrdiff_t>(start), in_buf_.end());
    }
    in_buf_.clear();
    initialized_ = false;
    pos_cursor_ = 0.0;
}

}  // namespace sc::audio
