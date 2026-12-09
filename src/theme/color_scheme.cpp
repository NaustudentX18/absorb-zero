#include "color_scheme.h"

#include <algorithm>
#include <cmath>

#include "cover_accent.h"

// Material 3 colour roles, in the shape ShelfCast uses them.
//
// ShelfCast builds its theme from Flutter's ColorScheme.fromSeed with the
// "vibrant" dynamic scheme variant, then overrides several roles by hand. The
// values below reproduce ShelfCast's observable output.

namespace sc::theme {
namespace {

// Flutter's ThemeData.estimateBrightnessForColor decides dark/light from the
// colour's luminance at a 0.5 threshold. ShelfCast's manualColorScheme uses it
// to pick the on-primary colour.
bool is_dark_for_contrast(const Rgb& c) {
    return relative_luminance(c) <= 0.5;
}

}  // namespace

ColorScheme scheme_from_seed(Rgb seed, bool dark) {
    // The palette holds the seed's hue and saturation across the whole tone
    // range, so the derived accent roles stay close to the cover colour
    // instead of washing out.
    const TonalPalette pal(seed);

    ColorScheme s{};

    // `primary` is the raw seed, never a palette tone.
    //
    // ShelfCast overrides `primary` with the raw cover colour rather than
    // letting Material pick the palette's tone 40. In dark mode the same
    // value carries ShelfCast's vividInDark() rule: Material's dark scheme
    // takes the accent from the *light* end of the tonal palette, where the
    // tone ramp has stripped the chroma, and that is what turns any red
    // cover pale pink. Keeping the cover colour itself as the accent is what
    // ShelfCast does to stop it.
    s.primary = seed;

    // The on-primary colour follows Flutter's
    // estimate_brightness luminance threshold, which is what ShelfCast's
    // manualColorScheme uses (lib/main.dart:100-102). That is a 0.5
    // luminance threshold, NOT the 0.35 that ShelfCast's vividInDark() uses for
    // its own adjusted accent - the two are separate rules upstream and both
    // are reproduced here.
    s.on_primary = is_dark_for_contrast(seed) ? Rgb{255, 255, 255} : Rgb{0, 0, 0};
    s.primary_container = pal.tone(30);
    s.on_primary_container = pal.tone(90);
    // 0x0E0E0E matches ShelfCast's darkTheme.scaffoldBackgroundColor exactly.
    s.surface = dark ? Rgb{0x0E, 0x0E, 0x0E} : pal.tone(98);
    s.surface_container_high = dark ? Rgb{0x24, 0x24, 0x24} : pal.tone(94);
    s.surface_container_low = dark ? Rgb{0x1A, 0x1A, 0x1A} : pal.tone(96);
    s.on_surface = dark ? Rgb{0xE6, 0xE6, 0xE6} : pal.tone(10);
    s.on_surface_variant = dark ? Rgb{0xC4, 0xC4, 0xC4} : pal.tone(30);
    s.outline = dark ? Rgb{0x94, 0x94, 0x94} : pal.tone(50);
    s.inverse_surface = dark ? pal.tone(90) : pal.tone(20);
    s.on_inverse_surface = dark ? pal.tone(20) : pal.tone(95);
    s.inverse_primary = pal.tone(80);
    s.error = Rgb{0xB3, 0x26, 0x1E};
    return s;
}

ColorScheme scheme_from_cover(Rgb seed, bool dark) {
    // ShelfCast's vividInDark() (lib/utils/cover_accent.dart:50-65) rewrites the
    // accent for dark mode so a red cover does not turn pink, and it picks
    // the on-primary colour at a 0.35 luminance threshold - a different rule
    // from manualColorScheme's 0.5. In light mode the scheme is unchanged.
    ColorScheme s = scheme_from_seed(seed, dark);
    if (!dark) {
        return s;
    }
    const Rgb vivid = vivid_in_dark(seed);
    s.primary = vivid;
    s.on_primary = relative_luminance(vivid) > 0.35 ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
    return s;
}

}  // namespace sc::theme
