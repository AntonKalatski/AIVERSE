// AIVERSE LENS PNG output: RGBA8 top-down through the engine PNG writer (engine/data/PngWriter.h,
// stored DEFLATE blocks, no external zlib/stb dependency).
#pragma once
#include "../data/PngWriter.h"
#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <vector>
namespace aiverse::render {
inline bool cameraEncodePngRgba8(int width,int height,
                                std::span<const uint8_t> rgba,
                                std::vector<uint8_t>& output) {
    if(width<=0 || height<=0 || width>8192 || height>8192)return false;
    const size_t pixels=size_t(width)*size_t(height);
    if(rgba.size()!=pixels*4)return false;
    output=data::pngEncodeRgba8Stored(uint32_t(width),uint32_t(height),rgba);
    return true;
}
inline bool cameraWritePngRgba8(const std::string& path,int width,int height,
                               std::span<const uint8_t> rgba) {
    std::vector<uint8_t> png;
    if(!cameraEncodePngRgba8(width,height,rgba,png))return false;
    std::ofstream stream(path,std::ios::binary|std::ios::trunc);
    if(!stream)return false;
    stream.write(reinterpret_cast<const char*>(png.data()),std::streamsize(png.size()));
    return bool(stream);
}
} // namespace aiverse::render
