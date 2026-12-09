#include "rgb.h"

#include <cmath>

namespace sc::theme {
namespace {

double srgb_to_linear(double channel) {
    if (channel <= 0.04045) {
        return channel / 12.92;
    }
    return std::pow((channel + 0.055) / 1.055, 2.4);
}

}  // namespace

double relative_luminance(const Rgb& c) {
    return 0.2126 * srgb_to_linear(c.r / 255.0) + 0.7152 * srgb_to_linear(c.g / 255.0) +
           0.0722 * srgb_to_linear(c.b / 255.0);
}

}  // namespace sc::theme
