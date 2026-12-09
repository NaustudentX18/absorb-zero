#pragma once

// The one canonical colour type for the theme layer.
//
// This header is deliberately headless: it must not include lvgl.h and must
// not mention any LVGL type, so the palette can be unit-tested on the host
// without the LVGL runtime. The UI layer converts Rgb to lv_color_t at the
// drawing site.

#include <cstdint>

namespace sc::theme {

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

}  // namespace sc::theme
