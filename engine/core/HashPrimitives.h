// Hash primitives of the engine, one copy each (moved from their per-file copies; values bit for bit the same):
//   FNV-1a 32 / 64 over bytes, FNV-1a fed with little-endian integers, the word-wise FNV mix
//   (h ^= word; h *= prime: NOT FNV-1a of the bytes, a separate function some caches use), and the SplitMix64
//   finalizer / step. No dependencies, so platform, data and library code can use them.
// No GPU twin (outside the GPU-twin rule): ids, cache keys and checksums (control and I/O); GPU noise keeps its own hashes in its twins.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace aiverse {

inline constexpr uint32_t kFnv32Offset = 2166136261u;
inline constexpr uint32_t kFnv32Prime = 16777619u;
inline constexpr uint64_t kFnv64Offset = 14695981039346656037ull;   // 0xcbf29ce484222325
inline constexpr uint64_t kFnv64Prime = 1099511628211ull;           // 0x100000001b3

// FNV-1a over bytes, continuing from `h` (the offset basis for a fresh hash).
constexpr uint32_t fnv1a32(const uint8_t* p, size_t n, uint32_t h = kFnv32Offset) {
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= kFnv32Prime; }
    return h;
}
constexpr uint32_t fnv1a32(std::string_view s, uint32_t h = kFnv32Offset) {
    for (char c : s) { h ^= uint8_t(c); h *= kFnv32Prime; }
    return h;
}
constexpr uint64_t fnv1a64(const uint8_t* p, size_t n, uint64_t h = kFnv64Offset) {
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= kFnv64Prime; }
    return h;
}
constexpr uint64_t fnv1a64(std::string_view s, uint64_t h = kFnv64Offset) {
    for (char c : s) { h ^= uint8_t(c); h *= kFnv64Prime; }
    return h;
}
// FNV-1a fed with the low `bytes` bytes of v, least significant first (endian-independent integer feeding).
constexpr uint32_t fnv1a32Le(uint32_t h, uint64_t v, int bytes = 8) {
    for (int i = 0; i < bytes; ++i) { h ^= uint32_t(v >> (8 * i)) & 0xffu; h *= kFnv32Prime; }
    return h;
}
constexpr uint64_t fnv1a64Le(uint64_t h, uint64_t v, int bytes = 8) {
    for (int i = 0; i < bytes; ++i) { h ^= (v >> (8 * i)) & 0xffu; h *= kFnv64Prime; }
    return h;
}
// Word-wise FNV mix: one xor and one multiply per word (not FNV-1a of the word's bytes).
constexpr uint64_t fnvMix64(uint64_t h, uint64_t word) { return (h ^ word) * kFnv64Prime; }

// SplitMix64 finalizer (Stafford variant 13) and the full step (golden-ratio increment, then the finalizer).
inline constexpr uint64_t kSplitMix64Gamma = 0x9e3779b97f4a7c15ull;
constexpr uint64_t splitMix64Finalize(uint64_t x) {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
constexpr uint64_t splitMix64(uint64_t x) { return splitMix64Finalize(x + kSplitMix64Gamma); }
// Advances a SplitMix64 generator state and returns the next output.
constexpr uint64_t splitMix64Next(uint64_t& state) { state += kSplitMix64Gamma; return splitMix64Finalize(state); }

} // namespace aiverse
