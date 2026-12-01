#include "presets.h"

namespace az::theme {
namespace {

// The fixed colour presets offered in Manual colour mode, copied verbatim
// from Absorb's kThemePresets (lib/widgets/theme_presets.dart). The dynamic
// (cover-driven) option is handled separately, so it is not in this list.
const std::vector<ThemePreset> kPresets = {
    {"wavelength", "Wavelength", Rgb{0x4D, 0xB6, 0xAC}},
    {"soak", "Soak", Rgb{0x2E, 0x6F, 0xB0}},
    {"inkwell", "Inkwell", Rgb{0x3D, 0x4A, 0x8C}},
    {"tincture", "Tincture", Rgb{0x7C, 0x6F, 0xBF}},
    {"saturate", "Saturate", Rgb{0xC8, 0x48, 0x7E}},
    {"steeped", "Steeped", Rgb{0xB0, 0x7A, 0x3C}},
    {"eventHorizon", "Event Horizon", Rgb{0xF9, 0x73, 0x16}},
    {"redshift", "Redshift", Rgb{0xCC, 0x44, 0x36}},
    {"osmosis", "Osmosis", Rgb{0x2A, 0x9D, 0x8F}},
    {"chlorophyll", "Chlorophyll", Rgb{0x4C, 0xAF, 0x50}},
    {"adsorb", "Adsorb", Rgb{0x3A, 0x3A, 0x3A}},
};

}  // namespace

const std::vector<ThemePreset>& presets() {
    return kPresets;
}

}  // namespace az::theme
