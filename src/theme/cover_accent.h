#pragma once

#include <cstdint>

#include "rgb.h"

namespace sc::theme {

// Extracts the dominant usable hue from a downscaled RGB888 cover.
//
// Mirrors ShelfCast's cover_accent.dart (accentFromCoverPalette): near-black and
// near-white pixels are discarded, shades of one hue are counted together,
// each by how vivid it is and by how much of the cover it fills, and the
// winning hue is shown by its most vivid representative.
//
// Returns false when the cover has no usable colour (the caller then falls
// back to the palette default).
bool extract_cover_accent(const uint8_t* rgb888, int width, int height, Rgb* out);

// Same extraction over an RGBA8888 buffer. The alpha channel is ignored:
// the cover pipeline may hand over RGBA, but the accent is a colour only.
bool extract_cover_accent_rgba(const uint8_t* rgba8888, int width, int height, Rgb* out);

// Scales an accent so it stays usable on a dark background.
//
// Mirrors ShelfCast's vividInDark(): the hue is kept, the lightness is lifted
// into the range that reads on black and the saturation is clamped so the
// accent does not turn garish. A colour with almost no saturation is left
// alone, exactly as ShelfCast leaves a colourless cover alone.
Rgb vivid_in_dark(Rgb seed);

}  // namespace sc::theme

#include "presets.h"
