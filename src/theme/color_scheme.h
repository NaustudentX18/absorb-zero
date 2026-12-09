#pragma once

// Material 3 colour roles, in the shape ShelfCast uses them.
//
// Headless: no LVGL types, so this can be unit-tested on the host.

#include "tonal_palette.h"

namespace sc::theme {

// The Material 3 roles ShelfCast actually renders with.
struct ColorScheme {
    Rgb primary, on_primary, primary_container, on_primary_container;
    Rgb surface, surface_container_high, surface_container_low;
    Rgb on_surface, on_surface_variant, outline;
    Rgb inverse_surface, on_inverse_surface, inverse_primary, error;
};

// Builds a scheme from a seed colour (usually extracted from the cover art).
// `dark` selects ShelfCast's dark palette; both modes are complete.
//
// The `primary` role is the raw seed in both modes. That is ShelfCast's manual
// scheme override, and in dark mode it is also ShelfCast's vividInDark() rule:
// the accent stays the cover's own colour instead of Material's washed-out
// light tone, which would turn a red cover pale pink.
ColorScheme scheme_from_seed(Rgb seed, bool dark);

// Builds the scheme ShelfCast shows for a book whose accent came from its cover.
//
// In light mode this is scheme_from_seed(). In dark mode it applies ShelfCast's
// vividInDark() (lib/utils/cover_accent.dart:50-65): the accent is lifted
// into the band that reads on black and its saturation is clamped, so a red
// cover does not turn pink. The on-primary colour follows vividInDark()'s own
// 0.35 luminance threshold, which is a different rule from the 0.5 that
// scheme_from_seed() uses for the manual app colour.
ColorScheme scheme_from_cover(Rgb seed, bool dark);

}  // namespace sc::theme
