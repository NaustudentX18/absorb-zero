// Host unit test for the Material 3 tonal palette and the ShelfCast colour
// scheme. Plain g++ program, no framework:
//
//   g++ -std=c++17 -Isrc tests/test_tonal_palette.cpp \
//       src/theme/tonal_palette.cpp src/theme/color_scheme.cpp -o /tmp/t_tp && /tmp/t_tp

#include "theme/tonal_palette.h"

#include <cassert>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <vector>

namespace {

using sc::theme::Rgb;

// WCAG contrast ratio between two colours.
double contrast_ratio(const Rgb& a, const Rgb& b) {
    const double la = relative_luminance(a);
    const double lb = relative_luminance(b);
    const double hi = std::max(la, lb);
    const double lo = std::min(la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

int g_failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

}  // namespace

int main() {
    using sc::theme::ColorScheme;
    using sc::theme::TonalPalette;

    // Tone 0 is black and tone 100 is white for every seed.
    TonalPalette p{Rgb{0x4D, 0xB6, 0xAC}};
    auto t0 = p.tone(0);
    auto t100 = p.tone(100);
    assert(t0.r < 8 && t0.g < 8 && t0.b < 8);
    assert(t100.r > 248 && t100.g > 248 && t100.b > 248);
    // The seed hue must survive into the mid tones (green seed -> green dominant).
    auto t40 = p.tone(40);
    assert(t40.g > t40.r && t40.g > t40.b);
    // A red seed must not produce a blue mid tone.
    TonalPalette red{Rgb{0xCC, 0x44, 0x36}};
    auto rt = red.tone(40);
    assert(rt.r > rt.b);
    // The scheme must be complete and readable.
    auto s = sc::theme::scheme_from_seed(Rgb{0x4D, 0xB6, 0xAC}, true);
    assert(s.primary.r + s.primary.g + s.primary.b > 60);
    assert(s.on_surface.r + s.on_surface.g + s.on_surface.b > 60);

    // --- Additional checks -------------------------------------------------

    // The palette is monotone in tone: a higher tone is never darker.
    for (Rgb seed : {Rgb{0x4D, 0xB6, 0xAC}, Rgb{0xCC, 0x44, 0x36}, Rgb{0x2E, 0x6F, 0xB0},
                      Rgb{0x3A, 0x3A, 0x3A}}) {
        TonalPalette pal{seed};
        double previous = -1.0;
        for (int tone = 0; tone <= 100; ++tone) {
            const double lum = relative_luminance(pal.tone(tone));
            check(lum >= previous - 1e-9, "tone luminance is monotone");
            previous = lum;
        }
    }

    // Tones outside 0..100 are clamped, not wrapped.
    TonalPalette clamp_pal{Rgb{0x4D, 0xB6, 0xAC}};
    check(clamp_pal.tone(-5) == clamp_pal.tone(0), "negative tone clamps to 0");
    check(clamp_pal.tone(500) == clamp_pal.tone(100), "tone above 100 clamps to 100");

    // A greyscale seed stays neutral: no hue leaks in from the ramp.
    TonalPalette grey{Rgb{0x80, 0x80, 0x80}};
    const Rgb grey40 = grey.tone(40);
    check(grey40.r == grey40.g && grey40.g == grey40.b, "greyscale seed stays greyscale");

    // The dark scheme matches ShelfCast's dark scaffold exactly.
    const ColorScheme dark = sc::theme::scheme_from_seed(Rgb{0x4D, 0xB6, 0xAC}, true);
    check(dark.surface == Rgb{0x0E, 0x0E, 0x0E}, "dark surface is #0E0E0E");
    check(dark.surface_container_high == Rgb{0x24, 0x24, 0x24}, "dark container high");
    check(dark.surface_container_low == Rgb{0x1A, 0x1A, 0x1A}, "dark container low");
    check(dark.on_surface == Rgb{0xE6, 0xE6, 0xE6}, "dark on_surface");
    check(dark.on_surface_variant == Rgb{0xC4, 0xC4, 0xC4}, "dark on_surface_variant");
    check(dark.outline == Rgb{0x94, 0x94, 0x94}, "dark outline");
    check(dark.error == Rgb{0xB3, 0x26, 0x1E}, "error colour");

    // The primary is the raw seed (ShelfCast's manualColorScheme override), in
    // both brightnesses.
    for (Rgb seed : {Rgb{0x4D, 0xB6, 0xAC}, Rgb{0xCC, 0x44, 0x36}, Rgb{0x3A, 0x3A, 0x3A}}) {
        check(sc::theme::scheme_from_seed(seed, true).primary == seed, "dark primary is the seed");
        check(sc::theme::scheme_from_seed(seed, false).primary == seed, "light primary is the seed");
    }

    // Text must be readable on every surface it is drawn on, in both modes.
    for (bool is_dark : {true, false}) {
        const ColorScheme scheme = sc::theme::scheme_from_seed(Rgb{0x4D, 0xB6, 0xAC}, is_dark);
        check(contrast_ratio(scheme.on_surface, scheme.surface) >= 4.5,
              "on_surface on surface has AA contrast");
        check(contrast_ratio(scheme.on_surface_variant, scheme.surface) >= 4.5,
              "on_surface_variant on surface has AA contrast");
        check(contrast_ratio(scheme.on_primary_container, scheme.primary_container) >= 4.5,
              "on_primary_container on primary_container has AA contrast");
        check(contrast_ratio(scheme.on_inverse_surface, scheme.inverse_surface) >= 4.5,
              "on_inverse_surface on inverse_surface has AA contrast");
        check(contrast_ratio(scheme.outline, scheme.surface) >= 3.0,
              "outline on surface has UI contrast");
    }

    // The light scheme's surface is light and its on_surface is dark.
    const ColorScheme light = sc::theme::scheme_from_seed(Rgb{0x4D, 0xB6, 0xAC}, false);
    check(relative_luminance(light.surface) > 0.8, "light surface is light");
    check(relative_luminance(light.on_surface) < 0.2, "light on_surface is dark");
    check(relative_luminance(light.inverse_surface) < 0.2, "light inverse_surface is dark");
    check(relative_luminance(light.on_inverse_surface) > 0.8, "light on_inverse_surface is light");

    // The 0xRRGGBB helper round-trips.
    const Rgb seed{0x4D, 0xB6, 0xAC};
    check(sc::theme::rgb_to_u32(seed) == 0x4DB6ACu, "rgb_to_u32 packs the bytes");
    check(sc::theme::u32_to_rgb(0x4DB6ACu) == seed, "u32_to_rgb unpacks the bytes");

    // ShelfCast's vividInDark(): the dark accent keeps the cover's colour, so it
    // never washes out to the pale tint Material's light palette tone would
    // give. Checked as "the dark accent is more colourful than the palette's
    // own light tone" for a saturated cover.
    {
        const Rgb red{0xCC, 0x44, 0x36};
        const sc::theme::TonalPalette pal{red};
        const ColorScheme dark_red = sc::theme::scheme_from_seed(red, true);
        const Rgb washed_out = pal.tone(80);
        auto chroma = [](const Rgb& c) {
            const int mx = std::max({c.r, c.g, c.b});
            const int mn = std::min({c.r, c.g, c.b});
            return mx - mn;
        };
        check(chroma(dark_red.primary) > chroma(washed_out),
              "dark accent keeps more colour than the palette light tone");
        check(dark_red.primary == red, "dark accent is the cover colour itself");
    }

    // ShelfCast's cover-driven scheme. In light mode it is the same as
    // scheme_from_seed(); in dark mode vividInDark() lifts the accent so it
    // reads on black, and the on-primary colour follows vividInDark()'s own
    // 0.35 luminance threshold rather than the 0.5 that the manual app colour
    // uses. (lib/utils/cover_accent.dart:50-65)
    {
        const Rgb red{0xCC, 0x44, 0x36};
        const ColorScheme light_red = sc::theme::scheme_from_cover(red, false);
        const ColorScheme seed_red = sc::theme::scheme_from_seed(red, false);
        check(light_red.primary == seed_red.primary,
              "light cover scheme matches the seeded scheme");

        const ColorScheme dark_cover = sc::theme::scheme_from_cover(red, true);
        const ColorScheme dark_seed = sc::theme::scheme_from_seed(red, true);
        check(dark_cover.primary != dark_seed.primary,
              "dark cover scheme applies the vivid-in-dark adjustment");
        check(dark_cover.primary != red, "the dark cover accent is adjusted, not raw");
        // The adjusted accent must stay readable on the dark surface.
        check(sc::theme::relative_luminance(dark_cover.primary) >
                  sc::theme::relative_luminance(dark_seed.primary),
              "the adjusted accent is brighter than the raw cover colour");
        // A grey cover has no hue to preserve and is left alone.
        const ColorScheme dark_grey = sc::theme::scheme_from_cover(Rgb{0x3A, 0x3A, 0x3A}, true);
        check(dark_grey.primary == Rgb{0x3A, 0x3A, 0x3A},
              "a colourless cover is left alone by vivid-in-dark");
    }

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}
