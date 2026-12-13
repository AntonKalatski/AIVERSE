#pragma once
#include "tools/branding/BrandImage.h"
#include <string_view>

namespace aiverse::art2d::paint {
// Negative resource index means a named control.
branding::Image sprite(std::string_view name, int resource, int width, int height,
                       int scale, int variant, branding::Color accent);
}
