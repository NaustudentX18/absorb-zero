#pragma once

// Material 3 tonal palette.
//
// This header is deliberately headless: it must not include lvgl.h and must not
// mention any LVGL type, so the palette can be unit-tested on the host without
// the LVGL runtime. The UI layer converts Rgb to lv_color_t at the drawing
// site.

#include <cstdint>

namespace az::theme {

// Plain 8-bit sRGB colour.
struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

constexpr bool operator==(const Rgb& a, const Rgb& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

constexpr bool operator!=(const Rgb& a, const Rgb& b) { return !(a == b); }

// 0xRRGGBB, for logging and for the UI layer's lv_color_t conversion.
constexpr uint32_t rgb_to_u32(const Rgb& c) {
    return (static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) |
           static_cast<uint32_t>(c.b);
}

constexpr Rgb u32_to_rgb(uint32_t v) {
    return Rgb{static_cast<uint8_t>((v >> 16) & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF),
               static_cast<uint8_t>(v & 0xFF)};
}

// WCAG relative luminance, 0.0 (black) .. 1.0 (white).
double relative_luminance(const Rgb& c);

// Material 3 tonal palette: one hue, a tone axis from 0 (black) to 100
// (white).
//
// NOTE: this is a simplified HSL-based approximation of Material 3's HCT
// mapping, not a bit-exact port of the HCT solver. The tone semantics are the
// real ones (a Material 3 tone is a CIE L* value) and the hue is the seed's
// hue, but the chroma axis is HSL saturation rather than HCT chroma.
class TonalPalette {
public:
    explicit TonalPalette(Rgb seed);

    // Material 3 tone, 0..100 (values outside the range are clamped).
    Rgb tone(int tone) const;

    Rgb seed() const { return seed_; }
    double hue() const { return hue_; }        // degrees, 0..360
    double chroma() const { return chroma_; }  // HSL saturation, 0..1

    // The canonical Material 3 tone stops.
    static constexpr int kTones[] = {0,  4,  6,  10, 12, 17, 22, 24,  30, 40,  50,  60,
                                     70, 80, 87, 90, 92, 94, 95, 96, 98, 99, 100};
    static constexpr int kToneCount = 23;

private:
    Rgb seed_;
    double hue_ = 0.0;
    double chroma_ = 0.0;
};

}  // namespace az::theme

// The colour-scheme API lives in its own header, but it is re-exported here so
// that a single include gives the whole theme surface. This include sits at
// the end of the file on purpose: color_scheme.h includes this header back,
// and everything it needs (Rgb, TonalPalette) is already defined above.
#include "color_scheme.h"
