#pragma once

#include <string>
#include <vector>

#include "cover_accent.h"

namespace sc::theme {

// A named manual app-colour preset. The names are English-only constants in
// ShelfCast ("an absorption across domains" theme), never localized.
struct ThemePreset {
    const char* id;
    const char* name;
    Rgb color;
};

// The fixed colour presets offered in Manual colour mode. ShelfCast handles the
// dynamic (cover-driven) option separately, so it is not in this list.
const std::vector<ThemePreset>& presets();

}  // namespace sc::theme
