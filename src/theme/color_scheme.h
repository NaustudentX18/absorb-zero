#pragma once

// Material 3 colour roles, in the shape Absorb uses them.
//
// Headless: no LVGL types, so this can be unit-tested on the host.

#include "tonal_palette.h"

namespace az::theme {

// The Material 3 roles Absorb actually renders with.
struct ColorScheme {
    Rgb primary, on_primary, primary_container, on_primary_container;
    Rgb surface, surface_container_high, surface_container_low;
    Rgb on_surface, on_surface_variant, outline;
    Rgb inverse_surface, on_inverse_surface, inverse_primary, error;
};

// Builds a scheme from a seed colour (usually extracted from the cover art).
// `dark` selects Absorb's dark palette; both modes are complete.
//
// The `primary` role is the raw seed in both modes. That is Absorb's manual
// scheme override, and in dark mode it is also Absorb's vividInDark() rule:
// the accent stays the cover's own colour instead of Material's washed-out
// light tone, which would turn a red cover pale pink.
ColorScheme scheme_from_seed(Rgb seed, bool dark);

}  // namespace az::theme
