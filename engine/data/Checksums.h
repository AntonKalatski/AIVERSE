// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320, as in PNG, zlib and gzip) and Adler-32 (zlib).
// The one copy for the engine: PNG chunks, region WAL frames, SpectraFX SDF binaries and GPU checkpoint
// exports all call these (moved from their own loops; results are bit for bit the same).
// No GPU twin (outside the GPU-twin rule): byte checksums of files and network frames (I/O), not simulation or bulk compute.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace aiverse::data {

// Continues a CRC-32 over more bytes: start from crc32Begin(), finish with crc32End().
constexpr uint32_t crc32Begin() { return 0xffffffffu; }
inline uint32_t crc32Update(uint32_t crc, const uint8_t* bytes, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return crc;
}
constexpr uint32_t crc32End(uint32_t crc) { return ~crc; }

inline uint32_t crc32(const uint8_t* bytes, size_t size) { return crc32End(crc32Update(crc32Begin(), bytes, size)); }
inline uint32_t crc32(std::span<const uint8_t> bytes) { return crc32(bytes.data(), bytes.size()); }
inline uint32_t crc32(std::string_view bytes) {
    return crc32(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
}

// Adler-32 of a byte run (the trailer of a zlib stream).
inline uint32_t adler32(const uint8_t* bytes, size_t size) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < size; ++i) { a = (a + bytes[i]) % 65521u; b = (b + a) % 65521u; }
    return (b << 16) | a;
}
inline uint32_t adler32(std::span<const uint8_t> bytes) { return adler32(bytes.data(), bytes.size()); }

} // namespace aiverse::data
