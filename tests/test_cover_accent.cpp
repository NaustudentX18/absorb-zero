#include "theme/cover_accent.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

int main() {
    using az::theme::Rgb;
    // A solid green cover yields a green accent.
    std::vector<uint8_t> green(64 * 64 * 3);
    for (size_t i = 0; i < green.size(); i += 3) { green[i]=0x20; green[i+1]=0xC0; green[i+2]=0x40; }
    Rgb out;
    assert(az::theme::extract_cover_accent(green.data(), 64, 64, &out));
    assert(out.g > out.r && out.g > out.b);
    // A near-black cover yields no accent (Absorb falls back to the palette default).
    std::vector<uint8_t> black(64 * 64 * 3, 0x08);
    assert(!az::theme::extract_cover_accent(black.data(), 64, 64, &out));
    // The 11 Absorb presets exist with their exact colours.
    const auto& p = az::theme::presets();
    assert(p.size() == 11);
    assert(std::string(p[0].id) == "wavelength");
    assert(p[0].color.r == 0x4D && p[0].color.g == 0xB6 && p[0].color.b == 0xAC);
    assert(std::string(p[10].id) == "adsorb");
    assert(p[10].color.r == 0x3A && p[10].color.g == 0x3A && p[10].color.b == 0x3A);

    // Every preset carries a name and a distinct colour.
    for (size_t i = 0; i < p.size(); ++i) {
        assert(p[i].id != nullptr && p[i].id[0] != '\0');
        assert(p[i].name != nullptr && p[i].name[0] != '\0');
        for (size_t j = i + 1; j < p.size(); ++j) {
            assert(std::string(p[i].id) != std::string(p[j].id));
        }
    }
    assert(std::string(p[6].id) == "eventHorizon");
    assert(std::string(p[6].name) == "Event Horizon");
    assert(p[6].color.r == 0xF9 && p[6].color.g == 0x73 && p[6].color.b == 0x16);

    // Near-white covers carry no usable colour either.
    std::vector<uint8_t> white(64 * 64 * 3, 0xFA);
    assert(!az::theme::extract_cover_accent(white.data(), 64, 64, &out));

    // A grey cover has no hue to offer.
    std::vector<uint8_t> grey(64 * 64 * 3, 0x80);
    assert(!az::theme::extract_cover_accent(grey.data(), 64, 64, &out));

    // A red title on a black cover wins over the cover's near-black: the red
    // is the most vivid member of the winning hue family.
    std::vector<uint8_t> titled(64 * 64 * 3, 0x08);
    for (int y = 28; y < 36; ++y) {
        for (int x = 8; x < 56; ++x) {
            const size_t i = (static_cast<size_t>(y) * 64 + x) * 3;
            titled[i] = 0xE0;
            titled[i + 1] = 0x20;
            titled[i + 2] = 0x20;
        }
    }
    assert(az::theme::extract_cover_accent(titled.data(), 64, 64, &out));
    assert(out.r > out.g && out.r > out.b);

    // The RGBA overload reads the same pixels and ignores the alpha.
    std::vector<uint8_t> rgba(64 * 64 * 4, 0x00);
    for (size_t i = 0; i < rgba.size(); i += 4) {
        rgba[i] = 0x20;
        rgba[i + 1] = 0xC0;
        rgba[i + 2] = 0x40;
        rgba[i + 3] = 0xFF;
    }
    Rgb rgba_out;
    assert(az::theme::extract_cover_accent_rgba(rgba.data(), 64, 64, &rgba_out));
    assert(rgba_out.r == 0x20 && rgba_out.g == 0xC0 && rgba_out.b == 0x40);

    // vivid_in_dark keeps the hue but lifts the accent so it reads on black.
    const Rgb vivid = az::theme::vivid_in_dark(Rgb{0xCC, 0x44, 0x36});
    assert(vivid.r > vivid.g && vivid.r > vivid.b);
    assert(vivid.r >= 0xC0 && vivid.r <= 0xFF);
    // The hue survives the lift: a red accent stays red, it does not turn pink.
    assert(vivid.r - vivid.g > 0x40);
    // A colourless cover is left alone.
    const Rgb flat = az::theme::vivid_in_dark(Rgb{0x3A, 0x3A, 0x3A});
    assert(flat.r == 0x3A && flat.g == 0x3A && flat.b == 0x3A);

    // A null buffer is handled, not crashed on.
    assert(!az::theme::extract_cover_accent(nullptr, 64, 64, &out));

    std::printf("test_cover_accent: ok\n");
    return 0;
}
