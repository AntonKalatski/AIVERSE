#pragma once
// PNG RGBA8 for procedural GLB interchange through the engine PNG writer (engine/data/PngWriter.h: zlib DEFLATE
// stored blocks, no compression; correctness/portability over compactness). Dimensions limited here.
#include "../data/PngWriter.h"
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace aiverse::building {
inline std::vector<uint8_t> encodeBuildingPngRgba(
    const std::vector<uint8_t>& rgba,int width,int height){
    if(width<=0||height<=0||width>2048||height>2048||
       uint64_t(width)*uint64_t(height)*4!=rgba.size())
        throw std::invalid_argument("Unsupported PNG image dimensions or RGBA buffer");
    return data::pngEncodeRgba8Stored(uint32_t(width),uint32_t(height),rgba);
}
} // namespace aiverse::building
