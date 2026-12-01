#pragma once

#include <string>
#include <vector>

#include "cover_accent.h"

namespace az::theme {

// A named manual app-colour preset. The names are English-only constants in
// Absorb ("an absorption across domains" theme), never localized.
struct ThemePreset {
    const char* id;
    const char* name;
    Rgb color;
};

// The fixed colour presets offered in Manual colour mode. Absorb handles the
// dynamic (cover-driven) option separately, so it is not in this list.
const std::vector<ThemePreset>& presets();

}  // namespace az::theme
