// .aspl — AIVERSE splat format (stage G4). A cloud in engine space (RUB) and in draw order: chunks of
// 256 splats (SplatChunks.h) with their bounding spheres and quantisation boxes up front, then one
// quantised stream per attribute, optionally zstd-compressed as a whole. Roughly 20 bytes per splat plus
// 1 byte per SH coefficient before compression (3DGS PLY: 248 bytes at SH degree 3).
//
// Layout (little endian):
//   header, 64 bytes: "ASPL", u32 version (1), u32 count, u32 chunkCount, u8 shDegree,
//     u8 flags (bit 0 antialiased, bit 1 zstd payload), u16 0, f32 SH scale, u64 payload bytes,
//     u64 stored bytes, 24 bytes 0.
//   payload: chunk table (chunkCount x 12 f32: sphere centre xyz, radius, box lo xyz, box hi xyz,
//     log-scale lo, log-scale hi), then streams over all splats in draw order:
//     positions u16 x 3 in the chunk box, log scales u8 x 3 in the chunk range, opacity u8,
//     rotation u32 (smallest three, 2-bit index + 3 x 10 bits), SH DC i16 x 3 (/4096),
//     SH rest i8 x (3 x coefficients) (x SH scale / 127).
//
// File I/O and format coding: outside the GPU twin rule (I/O code), no GPU twin.
#pragma once

#include "SplatChunks.h"
#include "SplatImport.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aiverse::render::splat {

inline constexpr uint32_t kAsplVersion = 1;

struct SplatAsplWriteOptions {
    bool compress = true;   // zstd; ignored (stored uncompressed) in builds without the zstd encoder
    int zstdLevel = 9;
};

// True when this build can write compressed .aspl (host tools and tests).
bool splatAsplCanCompress();

// Writes `cloud` (engine space) as .aspl in chunk draw order. False with `error` on invalid input.
bool writeSplatAspl(const SplatCloud& cloud, std::vector<uint8_t>& out, std::string* error = nullptr,
                    const SplatAsplWriteOptions& options = {});

// Decodes .aspl: cloud in draw order plus its chunk table (SplatImportResult::chunks).
SplatImportResult decodeSplatAspl(std::span<const uint8_t> bytes, const SplatImportOptions& options);

// Block reads of loose, uncompressed .aspl. Nullopt means a zstd stream requiring
// ordinary import. Read errors, malformed files and unsupported headers fail closed.
// The optional callback runs once on the caller's thread, for the first page of
// a multi-page scan. The returned full cloud retains a single global draw order.
using SplatRangeRead = std::function<bool(uint64_t offset, void* dst, size_t bytes)>;
using SplatPageReady = std::function<void(SplatImportResult&&)>;
std::optional<SplatImportResult> streamSplatAspl(uint64_t fileBytes, const SplatRangeRead& read,
    const SplatImportOptions& options = {}, const SplatPageReady& firstPage = {}, uint32_t chunksPerPage = 256);

} // namespace aiverse::render::splat
