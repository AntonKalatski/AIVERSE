// Gaussian splat importers: 3DGS .ply, antimatter15 .splat, Niantic .spz (versions 1-4) and glTF/GLB.
// All of them produce one SplatCloud in engine space (see SplatCloud.h). Pure CPU parsing:
// File I/O and format decoding: outside the GPU twin rule (control/I/O code), no GPU twin.
#pragma once

#include "SplatChunks.h"
#include "SplatCloud.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::render::splat {

enum class SplatFormat : uint8_t { Unknown, Ply, DotSplat, Spz, Aspl, Gltf };

struct SplatImportOptions {
    // Convert the source axis frame to engine space (RUB). Off keeps the file's own axes.
    bool convertToEngineAxes = true;
    // Higher SH bands than this are dropped (0..3). Degree 4 SPZ data is always cut to 3.
    int maxShDegree = kMaxShDegree;
    // Drop splats with non-finite values, zero opacity or zero scale.
    bool dropInvalid = true;
    // Refuse files that claim more splats than this (guards against hostile headers).
    uint32_t maxSplats = kMaxSplatsPerCloud;
    // Optional glTF sidecar reader. The argument is a validated path relative to the scan's
    // own folder. The host owns the filesystem / pack policy. GLB and data URIs need no reader.
    std::function<bool(const std::string&, std::string&)> readBuffer{};
};

struct SplatImportResult {
    bool ok = false;
    SplatFormat format = SplatFormat::Unknown;
    SplatFrame sourceFrame = SplatFrame::RUB;
    SplatCloud cloud;
    uint32_t declaredCount = 0;   // splats the file declared
    uint32_t dropped = 0;         // removed by dropInvalid
    int sourceShDegree = 0;       // before maxShDegree / degree-4 truncation
    std::string error;            // set when !ok
    std::vector<std::string> warnings;
    // .aspl only: the cloud is already in chunk draw order and this is its chunk table (empty otherwise,
    // or when splats were removed after decoding; SplatRenderer then builds the order itself).
    std::vector<SplatChunk> chunks;
};

// Format from the content (magic bytes / PLY properties), falling back to the file extension.
// A mesh .ply (no Gaussian properties) is Unknown: it belongs to the model importer.
SplatFormat detectSplatFormat(std::string_view fileName, std::span<const uint8_t> bytes);
// True when a .ply header declares Gaussian splat properties (f_dc_0 or scale_0 + rot_0 + opacity).
bool isGaussianSplatPly(std::span<const uint8_t> bytes);
const char* splatFormatName(SplatFormat f);

SplatImportResult importSplats(std::string_view fileName, std::span<const uint8_t> bytes,
                               const SplatImportOptions& options = {});

// Individual decoders (bytes already in memory). Results are in the source frame; importSplats
// applies axis conversion, SH truncation and invalid-splat removal.
SplatImportResult decodeSplatPly(std::span<const uint8_t> bytes, const SplatImportOptions& options);
SplatImportResult decodeDotSplat(std::span<const uint8_t> bytes, const SplatImportOptions& options);
SplatImportResult decodeSplatGltf(std::span<const uint8_t> bytes, const SplatImportOptions& options);
SplatImportResult decodeSpz(std::span<const uint8_t> bytes, const SplatImportOptions& options);

} // namespace aiverse::render::splat
