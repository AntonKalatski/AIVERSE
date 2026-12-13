// Modeling asset packs (docs/modeling-packages.md): a set of modeling documents becomes one content package of the
// AIVERSE-PACKAGES catalog (category "models", schema 2, the same layout as models/terraweave-rocks): GLB models with
// their LOD chain under files/, catalog.json with triangle counts and source hashes, optional editable sources,
// thumbnails, a contact-sheet preview.jpg, README.md and aiverse.package.json. Building a pack writes nothing outside
// the returned file list; publishing it to the catalog is a separate, user-confirmed step (tools/pkg/publish_package.py).
#pragma once
#include <aiverselib/modeling/Modeling.h>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::modeling {

// Validates a pack specification and fills defaults (version 1.0.0, license MIT, minEngine, install.mount
// models/<id>, the default LOD chain, includeSources true). Throws std::runtime_error with the first problem.
// Spec keys: id, version, title, summary, description (+ "-<lang>" translations for ru, zh-CN, ja, ko, es, pt-BR,
// de, fr), license (SPDX id the catalog accepts), authors, homepage, tags, minEngine, dependencies, mount,
// models [{name, title, title-<lang>}], lod ({levels:[...]} applied to documents without their own chain, or false),
// includeSources, thumbnails (bool), previewYaw, previewPitch.
Json assetPackSpec(const Json &spec);

struct AssetPackFile {
    std::string path;   // package-relative ("aiverse.package.json", "files/crate.glb", ...)
    std::string bytes;
};

struct AssetPackInput {
    std::string name;                 // model source name (models/source/<name>.model.json)
    Json document;                    // modeling document
    std::string previewImage;         // optional encoded PNG/JPEG of a real engine frame; empty: CPU thumbnail
};

struct AssetPack {
    Json manifest;                    // aiverse.package.json
    Json catalog;                     // files/catalog.json
    std::vector<AssetPackFile> files; // everything to write into <catalog>/models/<id>/
    Json report;                      // {id, version, models, triangles, bytes, previewSource, warnings}
};

AssetPack buildAssetPack(const Json &spec, const std::vector<AssetPackInput> &models,
                         const std::atomic<bool> *cancel = nullptr);

// Offline package thumbnail of a built model in its bind pose: flat-lit z-buffered triangles on a neutral
// background, framed like the editor preview (previewCamera). Returns RGB8, width * height * 3 bytes.
// No GPU twin (exemption and reason in AssetPack.cpp, catalog row modeling.asset_pack): runs once per exported model when no engine frame is supplied (headless MCP/CLI); package
// previews are offline I/O, not a simulation or per-frame workload.
std::vector<uint8_t> renderThumbnail(const Model &model, int width, int height, float yaw, float pitch);

// Baseline JPEG of RGB8 pixels (stb_image_write).
std::string encodeJpeg(const std::vector<uint8_t> &rgb, int width, int height, int quality);

// Stable short content hash (FNV-1a 64, hex) used for source/document fingerprints in catalog.json.
std::string contentHash(const std::string &bytes);

} // namespace aiverse::modeling
