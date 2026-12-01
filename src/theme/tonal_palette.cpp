#include "tonal_palette.h"

#include <algorithm>
#include <cmath>

// Material 3 tonal palette.
//
// Material 3 defines a *tone* as the CIE L* (perceptual lightness) of the
// resulting colour, so tone 0 is black and tone 100 is white, and a tonal
// palette holds the hue fixed while the tone varies. This implementation
// follows that structure but derives the tone axis with an HSL model:
//
//   seed  -> HSL (hue + saturation are kept, the seed's lightness is dropped)
//   tone  -> CIE L* -> relative luminance target -> HSL lightness
//
// The hue is therefore preserved across the whole palette and the chroma
// falls off naturally towards the black and white ends of the tone range.
//
// NOTE: this is a simplified HSL-based approximation of Material 3's HCT
// mapping, not a bit-exact port of the HCT/CAM16 solver. Tones land at their
// correct perceptual lightness, but the chroma axis is HSL saturation rather
// than HCT chroma, so the colours are close to - not identical with - the
// reference Material 3 palette.

namespace az::theme {
namespace {

double srgb_to_linear(double c) {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

struct Hsl {
    double h = 0.0;  // degrees, 0..360
    double s = 0.0;  // 0..1
    double l = 0.0;  // 0..1
};

Hsl rgb_to_hsl(const Rgb& c) {
    // HSL is defined over gamma-encoded sRGB, so the bytes are used as they
    // are; only the lightness maths below needs a linear space.
    const double r = c.r / 255.0;
    const double g = c.g / 255.0;
    const double b = c.b / 255.0;
    const double mx = std::max({r, g, b});
    const double mn = std::min({r, g, b});
    const double d = mx - mn;

    Hsl hsl;
    hsl.l = 0.5 * (mx + mn);
    if (d <= 1e-9) {
        // Greyscale: the hue angle is undefined, pin it so the palette is
        // deterministic and neutral instead of noise-driven.
        hsl.h = 0.0;
        hsl.s = 0.0;
        return hsl;
    }
    const double denom = 1.0 - std::fabs(2.0 * hsl.l - 1.0);
    hsl.s = denom <= 1e-9 ? 0.0 : d / denom;
    if (mx == r) {
        hsl.h = 60.0 * std::fmod((g - b) / d, 6.0);
    } else if (mx == g) {
        hsl.h = 60.0 * ((b - r) / d + 2.0);
    } else {
        hsl.h = 60.0 * ((r - g) / d + 4.0);
    }
    if (hsl.h < 0.0) hsl.h += 360.0;
    return hsl;
}

Rgb hsl_to_rgb(const Hsl& hsl) {
    const double c = (1.0 - std::fabs(2.0 * hsl.l - 1.0)) * hsl.s;
    const double hp = hsl.h / 60.0;
    const double x = c * (1.0 - std::fabs(std::fmod(hp, 2.0) - 1.0));
    const double m = hsl.l - 0.5 * c;
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    if (hp < 1.0) {
        r = c;
        g = x;
    } else if (hp < 2.0) {
        r = x;
        g = c;
    } else if (hp < 3.0) {
        g = c;
        b = x;
    } else if (hp < 4.0) {
        g = x;
        b = c;
    } else if (hp < 5.0) {
        r = x;
        b = c;
    } else {
        r = c;
        b = x;
    }
    auto to_byte = [](double v) {
        return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
    };
    return Rgb{to_byte(r + m), to_byte(g + m), to_byte(b + m)};
}

// CIE L* -> relative luminance (Y in 0..1, relative to the white point).
double lstar_to_relative_luminance(double lstar) {
    if (lstar <= 8.0) return lstar / 903.2963;
    const double f = (lstar + 16.0) / 116.0;
    return f * f * f;
}

}  // namespace

double relative_luminance(const Rgb& c) {
    return 0.2126 * srgb_to_linear(c.r / 255.0) + 0.7152 * srgb_to_linear(c.g / 255.0) +
           0.0722 * srgb_to_linear(c.b / 255.0);
}

TonalPalette::TonalPalette(Rgb seed) : seed_(seed) {
    const Hsl hsl = rgb_to_hsl(seed);
    hue_ = hsl.h;
    chroma_ = hsl.s;
}

Rgb TonalPalette::tone(int tone_value) const {
    const int t = std::clamp(tone_value, 0, 100);
    if (t == 0) return Rgb{0, 0, 0};
    if (t == 100) return Rgb{255, 255, 255};

    // The tone is a CIE L* value; convert it to the relative luminance the
    // colour must have.
    const double target_luminance = lstar_to_relative_luminance(static_cast<double>(t));

    // Solve for the HSL lightness that yields the target luminance with the
    // palette's hue and saturation held. Luminance is monotonic in HSL
    // lightness, so a bisection converges.
    double lo = 0.0;
    double hi = 1.0;
    for (int i = 0; i < 32; ++i) {
        const double mid = 0.5 * (lo + hi);
        const Hsl probe{hue_, chroma_, mid};
        if (relative_luminance(hsl_to_rgb(probe)) < target_luminance) {
            lo = mid;
        } else {
            hi = mid;
        }
    }

    return hsl_to_rgb(Hsl{hue_, chroma_, 0.5 * (lo + hi)});
}

}  // namespace az::theme
