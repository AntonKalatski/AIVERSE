// SHA-256 (FIPS 180-4). Used to verify downloaded pack chunks: unlike FNV it resists tampering,
// which matters because chunks may come from any mirror or peer. The algorithm lives in engine/data/Sha256.h.
#pragma once
#include "../data/Sha256.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aiverse::pack {

using Sha256 = data::Sha256;
inline std::array<uint8_t, 32> sha256(const void* bytes, size_t n) { return data::sha256(bytes, n); }
std::string toHex(const uint8_t* data, size_t n);

} // namespace aiverse::pack
