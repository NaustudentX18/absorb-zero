#include "cover_accent.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sc::theme {
namespace {

// Hue buckets: shades of one hue are counted together in 30 degree families,
// offset by 15 degrees so a family is centred on a multiple of 30 (a hue of
// 350 and a hue of 10 are the same family).
constexpr int kBucketCount = 12;
constexpr double kBucketWidth = 360.0 / kBucketCount;

// ShelfCast's _notBlackOrWhite: the palette's own default drops browns and
// tans, which left a brown cover with nothing but its shadows to pick from.
constexpr double kMinLightness = 0.05;
constexpr double kMaxLightness = 0.95;

// Murky near-blacks and greys do not count as a colour, so they are dropped
// before the hue is scored. This is ShelfCast's own colourfulness gate:
// saturation * value below 0.12 is not a colour.
constexpr double kMinColourfulness = 0.12;

// A hue that fills less of the cover than this is a speck, not the cover's
// colour (ShelfCast uses the same 3% floor on a hue family).
constexpr double kMinBucketShare = 0.03;

// A shade that covers less of the cover than this is a speck too: ShelfCast
// shows the winning hue by its most vivid shade that is not a speck.
constexpr double kMinShadeShare = 0.005;

// The cover's colours are gathered into a small palette so that a shade can
// be told apart from a stray pixel. Eight levels per channel is enough to
// keep a title's red apart from the cover's black.
constexpr int kBinLevels = 8;
constexpr int kBinCount = kBinLevels * kBinLevels * kBinLevels;

struct Hsl {
    double h = 0.0;  // degrees, [0, 360)
    double s = 0.0;  // [0, 1]
    double l = 0.0;  // [0, 1]
};

struct Hsv {
    double h = 0.0;  // degrees, [0, 360)
    double s = 0.0;  // [0, 1]
    double v = 0.0;  // [0, 1]
};

Hsl rgb_to_hsl(uint8_t r, uint8_t g, uint8_t b) {
    const double rf = r / 255.0;
    const double gf = g / 255.0;
    const double bf = b / 255.0;
    const double max_c = std::max({rf, gf, bf});
    const double min_c = std::min({rf, gf, bf});
    const double delta = max_c - min_c;

    Hsl out;
    out.l = (max_c + min_c) / 2.0;
    if (delta <= 0.0) {
        out.h = 0.0;
        out.s = 0.0;
        return out;
    }
    out.s = out.l > 0.5 ? delta / (2.0 - max_c - min_c) : delta / (max_c + min_c);
    if (max_c == rf) {
        out.h = 60.0 * std::fmod((gf - bf) / delta, 6.0);
    } else if (max_c == gf) {
        out.h = 60.0 * ((bf - rf) / delta + 2.0);
    } else {
        out.h = 60.0 * ((rf - gf) / delta + 4.0);
    }
    if (out.h < 0.0) {
        out.h += 360.0;
    }
    return out;
}

Hsv rgb_to_hsv(uint8_t r, uint8_t g, uint8_t b) {
    const double rf = r / 255.0;
    const double gf = g / 255.0;
    const double bf = b / 255.0;
    const double max_c = std::max({rf, gf, bf});
    const double min_c = std::min({rf, gf, bf});
    const double delta = max_c - min_c;

    Hsv out;
    out.v = max_c;
    out.s = max_c <= 0.0 ? 0.0 : delta / max_c;
    if (delta <= 0.0) {
        out.h = 0.0;
        return out;
    }
    if (max_c == rf) {
        out.h = 60.0 * std::fmod((gf - bf) / delta, 6.0);
    } else if (max_c == gf) {
        out.h = 60.0 * ((bf - rf) / delta + 2.0);
    } else {
        out.h = 60.0 * ((rf - gf) / delta + 4.0);
    }
    if (out.h < 0.0) {
        out.h += 360.0;
    }
    return out;
}

Rgb hsl_to_rgb(double h, double s, double l) {
    const double c = (1.0 - std::fabs(2.0 * l - 1.0)) * s;
    const double hp = std::fmod(h, 360.0) / 60.0;
    const double x = c * (1.0 - std::fabs(std::fmod(hp, 2.0) - 1.0));
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    if (hp < 1.0) {
        r = c;
        g = x;
    } else if (hp < 2.0) {
        r = x;
        g = c;
    } else if (hp < 3.0) {
        g = c;
        b = x;
    } else if (hp < 4.0) {
        g = x;
        b = c;
    } else if (hp < 5.0) {
        r = x;
        b = c;
    } else {
        r = c;
        b = x;
    }
    const double m = l - c / 2.0;
    auto to_byte = [m](double v) -> uint8_t {
        const double scaled = std::lround((v + m) * 255.0);
        return static_cast<uint8_t>(std::clamp(scaled, 0.0, 255.0));
    };
    return Rgb{to_byte(r), to_byte(g), to_byte(b)};
}

int bucket_of(double hue) {
    const double shifted = std::fmod(hue + kBucketWidth / 2.0, 360.0);
    int index = static_cast<int>(std::floor(shifted / kBucketWidth));
    if (index < 0) index += kBucketCount;
    if (index >= kBucketCount) index -= kBucketCount;
    return index;
}

int bin_of(uint8_t r, uint8_t g, uint8_t b) {
    const int ri = std::min(r >> 5, kBinLevels - 1);
    const int gi = std::min(g >> 5, kBinLevels - 1);
    const int bi = std::min(b >> 5, kBinLevels - 1);
    return (ri * kBinLevels + gi) * kBinLevels + bi;
}

// One colour of the cover, with the share of the cover it fills.
struct Shade {
    int population = 0;
    double saturation = 0.0;  // HSV
    double value = 0.0;       // HSV
    double hue = 0.0;
    Rgb colour{};
};

// Extraction over a buffer whose pixels are `channels` bytes apart.
bool extract_impl(const uint8_t* pixels, int width, int height, int channels, Rgb* out) {
    if (pixels == nullptr || out == nullptr || width <= 0 || height <= 0) {
        return false;
    }

    // Gather the cover's colours into a small palette, the way ShelfCast reads
    // a cover's palette before it picks an accent from it. Near-black and
    // near-white pixels never reach the palette.
    int bin_population[kBinCount] = {0};
    uint64_t bin_sum[kBinCount][3] = {{0}};
    int total = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = pixels + static_cast<size_t>(y) * width * channels;
        for (int x = 0; x < width; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * channels;
            const Hsl hsl = rgb_to_hsl(px[0], px[1], px[2]);
            if (hsl.l <= kMinLightness || hsl.l >= kMaxLightness) {
                continue;
            }
            ++total;
            const int bin = bin_of(px[0], px[1], px[2]);
            ++bin_population[bin];
            bin_sum[bin][0] += px[0];
            bin_sum[bin][1] += px[1];
            bin_sum[bin][2] += px[2];
        }
    }
    if (total == 0) {
        return false;
    }

    Shade shades[kBinCount];
    for (int i = 0; i < kBinCount; ++i) {
        if (bin_population[i] == 0) {
            continue;
        }
        Shade& shade = shades[i];
        shade.population = bin_population[i];
        shade.colour = Rgb{static_cast<uint8_t>(bin_sum[i][0] / bin_population[i]),
                           static_cast<uint8_t>(bin_sum[i][1] / bin_population[i]),
                           static_cast<uint8_t>(bin_sum[i][2] / bin_population[i])};
        const Hsv hsv = rgb_to_hsv(shade.colour.r, shade.colour.g, shade.colour.b);
        shade.hue = hsv.h;
        shade.saturation = hsv.s;
        shade.value = hsv.v;
    }

    // Score each hue by how vivid it is and by how much of the cover it
    // fills, which is ShelfCast's "saturation x share".
    double score[kBucketCount] = {0.0};
    double share[kBucketCount] = {0.0};
    int family_members[kBucketCount] = {0};
    for (int i = 0; i < kBinCount; ++i) {
        const Shade& shade = shades[i];
        if (shade.population == 0) {
            continue;
        }
        if (shade.saturation * shade.value < kMinColourfulness) {
            continue;
        }
        const int family = bucket_of(shade.hue);
        const double part = static_cast<double>(shade.population) / total;
        score[family] += part * shade.saturation * shade.saturation * shade.value;
        share[family] += part;
        ++family_members[family];
    }

    int best = -1;
    for (int i = 0; i < kBucketCount; ++i) {
        if (family_members[i] == 0) {
            continue;
        }
        if (share[i] < kMinBucketShare) {
            continue;
        }
        if (best < 0 || score[i] > score[best]) {
            best = i;
        }
    }
    if (best < 0) {
        return false;
    }

    // The winning hue is shown by its most vivid shade that is not a speck:
    // a stray speck must not decide the cover's colour, but the red title on
    // a black cover must win over the cover's near-black.
    const Shade* pick = nullptr;
    double pick_vividness = -1.0;
    for (int i = 0; i < kBinCount; ++i) {
        const Shade& shade = shades[i];
        if (shade.population == 0 || bucket_of(shade.hue) != best) {
            continue;
        }
        if (static_cast<double>(shade.population) / total < kMinShadeShare) {
            continue;
        }
        const double vividness = shade.saturation * shade.value;
        if (vividness > pick_vividness) {
            pick_vividness = vividness;
            pick = &shade;
        }
    }
    if (pick == nullptr) {
        // Every shade of the winning hue is a speck; the hue still stands.
        for (int i = 0; i < kBinCount; ++i) {
            const Shade& shade = shades[i];
            if (shade.population > 0 && bucket_of(shade.hue) == best) {
                *out = shade.colour;
                return true;
            }
        }
        return false;
    }

    *out = pick->colour;
    return true;
}

}  // namespace

bool extract_cover_accent(const uint8_t* rgb888, int width, int height, Rgb* out) {
    return extract_impl(rgb888, width, height, 3, out);
}

bool extract_cover_accent_rgba(const uint8_t* rgba8888, int width, int height, Rgb* out) {
    return extract_impl(rgba8888, width, height, 4, out);
}

Rgb vivid_in_dark(Rgb seed) {
    const Hsl hsl = rgb_to_hsl(seed.r, seed.g, seed.b);
    // A cover with no real colour is left alone.
    if (hsl.s < 0.15) {
        return seed;
    }
    // Dark mode makes the main accent a pale version of the colour so it
    // reads on black, which turns any red pink: the hue is kept, the
    // lightness is lifted into the readable band and the saturation is
    // clamped so the accent stays calm.
    const double lightness = std::clamp(hsl.l, 0.6, 0.72);
    const double saturation = std::clamp(hsl.s, 0.45, 0.7);
    return hsl_to_rgb(hsl.h, saturation, lightness);
}

}  // namespace sc::theme
