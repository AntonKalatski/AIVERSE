// Dependency-free PNG writer: RGBA8, top-down rows, filter None, zlib stream of stored (uncompressed) DEFLATE
// blocks. The one copy for the engine (moved from render/CameraPng.h and buildings/BuildingPngEncoder.h, which
// wrote byte-identical files); callers keep their own size limits and error style.
// No GPU twin (outside the GPU-twin rule): file encoding (I/O).
#pragma once
#include "Checksums.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::data {

inline void pngPutU32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(uint8_t(value >> 24)); out.push_back(uint8_t(value >> 16));
    out.push_back(uint8_t(value >> 8)); out.push_back(uint8_t(value));
}

// Appends a chunk: length, type, payload, CRC-32 of type + payload. The payload must fit in 32 bits.
inline void pngPutChunk(std::vector<uint8_t>& out, const char* type, std::span<const uint8_t> payload) {
    pngPutU32(out, uint32_t(payload.size()));
    const size_t start = out.size();
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(type[i]));
    out.insert(out.end(), payload.begin(), payload.end());
    pngPutU32(out, crc32(out.data() + start, out.size() - start));
}

// The whole file. width, height > 0 and rgba.size() == width * height * 4 are the caller's checks.
inline std::vector<uint8_t> pngEncodeRgba8Stored(uint32_t width, uint32_t height, std::span<const uint8_t> rgba) {
    const size_t rowBytes = size_t(width) * 4;
    std::vector<uint8_t> raw;
    raw.reserve((rowBytes + 1) * size_t(height));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0);   // filter: None
        const auto begin = rgba.begin() + std::ptrdiff_t(size_t(y) * rowBytes);
        raw.insert(raw.end(), begin, begin + std::ptrdiff_t(rowBytes));
    }
    std::vector<uint8_t> zlib{0x78, 0x01};   // zlib header, no compression
    for (size_t offset = 0; offset < raw.size();) {
        const size_t count = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + count == raw.size();
        const auto len = uint16_t(count), inv = uint16_t(~len);
        zlib.push_back(last ? 1 : 0);   // BFINAL, BTYPE stored
        zlib.push_back(uint8_t(len)); zlib.push_back(uint8_t(len >> 8));
        zlib.push_back(uint8_t(inv)); zlib.push_back(uint8_t(inv >> 8));
        zlib.insert(zlib.end(), raw.begin() + std::ptrdiff_t(offset), raw.begin() + std::ptrdiff_t(offset + count));
        offset += count;
    }
    pngPutU32(zlib, adler32(raw));
    std::vector<uint8_t> file{137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<uint8_t> ihdr;
    pngPutU32(ihdr, width); pngPutU32(ihdr, height);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});   // 8 bits, RGBA, deflate, adaptive filter, no interlace
    pngPutChunk(file, "IHDR", ihdr);
    pngPutChunk(file, "IDAT", zlib);
    pngPutChunk(file, "IEND", {});
    return file;
}

} // namespace aiverse::data
