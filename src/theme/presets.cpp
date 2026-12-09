#include "presets.h"

namespace sc::theme {
namespace {

// The fixed colour presets offered in Manual colour mode, copied verbatim
// from ShelfCast's kThemePresets (lib/widgets/theme_presets.dart). The dynamic
// (cover-driven) option is handled separately, so it is not in this list.
const std::vector<ThemePreset> kPresets = {
    {"teal", "Teal", Rgb{0x4D, 0xB6, 0xAC}},
    {"cobalt", "Cobalt", Rgb{0x2E, 0x6F, 0xB0}},
    {"indigo", "Indigo", Rgb{0x3D, 0x4A, 0x8C}},
    {"violet", "Violet", Rgb{0x7C, 0x6F, 0xBF}},
    {"rose", "Rose", Rgb{0xC8, 0x48, 0x7E}},
    {"amber", "Amber", Rgb{0xB0, 0x7A, 0x3C}},
    {"tangerine", "Tangerine", Rgb{0xF9, 0x73, 0x16}},
    {"crimson", "Crimson", Rgb{0xCC, 0x44, 0x36}},
    {"lagoon", "Lagoon", Rgb{0x2A, 0x9D, 0x8F}},
    {"emerald", "Emerald", Rgb{0x4C, 0xAF, 0x50}},
    {"slate", "Slate", Rgb{0x3A, 0x3A, 0x3A}},
};

}  // namespace

const std::vector<ThemePreset>& presets() {
    return kPresets;
}

}  // namespace sc::theme
