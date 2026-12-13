// A Studio map as a COLLAB document (docs/collab.md, stage C3).
//
// The document is {"map": <MapDoc::toJson without grid layers>, "grid": {...}}. Grid layers of flat maps
// (cells, levels, heights, corners, detail, detail splat, fields, regions) travel as 32x32 tiles, each tile a
// separate field holding base64 of its raw little-endian bytes; tiles equal to the layer's fill value are left
// out. Two people painting different tiles never conflict; the same tile follows the later write. Entities
// are an id-keyed array, so edits of different objects (and of different fields of one object) merge.
// Planet bodies and world-space scenes are carried inside "map" as they are (coarser merge).
//
// Not a compute algorithm (document encoding for the collaborative session); no GPU twin applies.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "apps/editor/core/MapDoc.h"

namespace aiverse::editor {

class MapCollabCodec {
public:
    static constexpr int kTile = 32;
    // Encodes the document; tiles whose bytes did not change since the last call are reused.
    Json encode(const MapDoc& map);
    // Rebuilds map data from a document (grid layers sized from the document).
    static bool decode(const Json& doc, MapData& out, std::string* err = nullptr);

private:
    struct Layer { int w = 0, h = 0; size_t elem = 0; std::vector<uint8_t> data; Json tiles = Json::object(); };
    Json encodeLayer(const std::string& name, int w, int h, size_t elem, const std::vector<uint8_t>& data, uint8_t fill);
    std::map<std::string, Layer> cache_;
};

// Collaborative edits address entities by id: gives every entity without an id a unique one as one undoable
// edit. Returns how many were assigned.
int assignMissingEntityIds(MapDoc& map);

std::string base64Encode(const uint8_t* data, size_t n);
bool base64Decode(const std::string& text, std::vector<uint8_t>& out);

} // namespace aiverse::editor
