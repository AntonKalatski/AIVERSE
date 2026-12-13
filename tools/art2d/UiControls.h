#pragma once
#include "UiSprites.h"
#include <string_view>

namespace aiverse::art2d::controls {
struct Sources {
    branding::Image frame, button;
    branding::Color accent, base, trim;
    bool illustrated, flat;
};
branding::Image glyph(std::string_view name, branding::Color color);
void compose(UiSheet& sheet, const Sources& source, const Json& options, int scale);
} // namespace aiverse::art2d::controls
