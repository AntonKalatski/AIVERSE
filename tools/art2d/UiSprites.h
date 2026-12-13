// Host-only artwork for RmlUi. No device, project or simulation is needed to bake a sheet.
#pragma once
#include "tools/branding/BrandImage.h"
#include <filesystem>
#include <optional>

namespace aiverse::art2d {
struct UiRecipe {
    std::string style = "candy";
    std::string accent; // optional #RRGGBB
    int scale = 1;
    // For auto and illustrated. Omit to generate a new design, reuse the returned seed to replay.
    std::optional<uint32_t> seed = std::nullopt;
    int variant = 0; // Illustrated only, 1..100. Zero selects from seed.
    bool expanded = false; // Append 40 resources to the original 10.
    Json component{}; // Optional modular control recipe, see docs/ui-scripting.md.
};

struct UiSheet {
    branding::Image image;
    Json manifest;
    std::string rcss;
    branding::Image patch; // Runtime frame or button source, independent of preview size.
    std::vector<branding::Image> parts; // Ordered as in manifest.parts, filenames from safe part IDs.
};

// 5 columns by 20 rows of 160x64 buttons, numbered from one, seed equals variant.
branding::Image bakeUiIllustratedGallery();
UiSheet bakeUiSprites(const UiRecipe& recipe);
// Creates a new directory only. Never replaces an existing pack or edits screen files.
void exportUiSprites(const UiSheet& sheet, const std::filesystem::path& directory);
} // namespace aiverse::art2d
