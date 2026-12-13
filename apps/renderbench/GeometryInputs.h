#pragma once
// GPU-TWIN: exempt — file I/O and change-detection hashing, no computational algorithm (docs/agents/lighting.md).
// Geometry inputs of baked scene data (the automatic light cache, Bench.h autoLightCache): every scene
// geometry file (top level and terra/: .gltf / .glb / .bin) with its size and a hash of its whole content.
// A vertex reorder with the same byte count changes the hash, so baked light made for the old vertex order is
// never reused. Whole-file hashes are remembered in <cache>/geometry-inputs.json by name, size and mtime, so
// an unchanged scene is not read again; a copied scene (new mtimes) hashes once and still hits its cache.
// Each light cache keeps the inputs it was baked from (<cache file>.inputs.json); when the cache misses, the
// newest earlier inputs file says exactly which geometry changed (issue #484: reject stale data and say why).
#include "engine/data/Json.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace aiverse::bench {
struct GeometryInput {
    std::string name;      // "/scene.gltf", "terra/ground.bin"
    uint64_t size = 0;
    uint64_t hash = 0;     // whole content (geometryContentHash)
};

// Change detection only (not a simulation checksum): 8 bytes per step, then the tail bytes.
inline uint64_t geometryContentHash(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    uint64_t h = 0x9e3779b97f4a7c15ull;
    std::vector<char> buffer(1 << 20);
    uint64_t total = 0;
    while (f) {
        f.read(buffer.data(), std::streamsize(buffer.size()));
        const size_t n = size_t(f.gcount());
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
            uint64_t w; std::memcpy(&w, buffer.data() + i, 8);
            h = (h ^ w) * 0x100000001b3ull; h ^= h >> 29;
        }
        for (; i < n; ++i) { h = (h ^ uint8_t(buffer[i])) * 0x100000001b3ull; h ^= h >> 31; }
        total += n;
    }
    return h ^ (total * 0xff51afd7ed558ccdull);
}

inline uint64_t fileTimeTicks(const std::filesystem::path& file) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(file, ec);
    return ec ? 0 : uint64_t(t.time_since_epoch().count());
}

// Sorted by name. memoFile may be empty (no memo: always hash). Writes the memo back when it changed.
inline std::vector<GeometryInput> scanGeometryInputs(const std::filesystem::path& root,
                                                     const std::filesystem::path& memoFile) {
    namespace fs = std::filesystem;
    Json memo = Json::object();
    if (!memoFile.empty()) {
        std::ifstream f(memoFile);
        if (f) { std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                 try { memo = Json::parse(text); } catch (...) { memo = Json::object(); } }
        if (!memo.isObject()) memo = Json::object();
    }
    std::vector<GeometryInput> inputs;
    bool memoChanged = false;
    Json nextMemo = Json::object();
    for (const char* sub : {"", "terra"}) {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root / sub, ec)) {
            const auto ext = e.path().extension().string();
            if (ext != ".gltf" && ext != ".bin" && ext != ".glb") continue;
            std::error_code e2;
            const uint64_t size = uint64_t(e.file_size(e2));
            const uint64_t ticks = fileTimeTicks(e.path());
            GeometryInput in{std::string(sub) + "/" + e.path().filename().string(), size, 0};
            const Json& m = memo[in.name];
            if (m.isObject() && uint64_t(m["size"].toDouble(-1)) == size && m.getStr("mtime") == std::to_string(ticks)
                && !m.getStr("hash").empty()) {
                in.hash = std::stoull(m.getStr("hash"), nullptr, 16);
            } else {
                in.hash = geometryContentHash(e.path());
                memoChanged = true;
            }
            char hex[17]; std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)in.hash);
            Json row = Json::object();
            row.set("size", Json::number(int64_t(size)));
            row.set("mtime", Json::string(std::to_string(ticks)));
            row.set("hash", Json::string(hex));
            nextMemo.set(in.name, row);
            inputs.push_back(in);
        }
    }
    std::sort(inputs.begin(), inputs.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    if (!memoFile.empty() && (memoChanged || nextMemo.size() != memo.size())) {
        std::error_code ec; fs::create_directories(memoFile.parent_path(), ec);
        const auto tmp = memoFile.string() + ".tmp";
        { std::ofstream f(tmp); f << nextMemo.dump() << "\n"; }
        fs::rename(tmp, memoFile, ec);
    }
    return inputs;
}

inline Json geometryInputsJson(const std::vector<GeometryInput>& inputs) {
    Json out = Json::object();
    for (const auto& in : inputs) {
        char hex[17]; std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)in.hash);
        Json row = Json::object(); row.set("size", Json::number(int64_t(in.size))); row.set("hash", Json::string(hex));
        out.set(in.name, row);
    }
    return out;
}

// One line per difference between the inputs a cache was baked from and the current ones.
inline std::vector<std::string> changedGeometryInputs(const Json& baked, const std::vector<GeometryInput>& now) {
    std::vector<std::string> lines;
    const Json current = geometryInputsJson(now);
    for (const auto& [name, row] : current.members()) {
        const Json& old = baked[name];
        if (!old.isObject()) lines.push_back(name + ": added");
        else if (old.getStr("hash") != row.getStr("hash"))
            lines.push_back(name + (old["size"].toDouble(-1) == row["size"].toDouble(-2)
                                        ? ": content changed, same size (vertex order or values; baked UVs / light no longer match)"
                                        : ": content changed (size " + std::to_string(int64_t(old["size"].toDouble())) + " -> "
                                              + std::to_string(int64_t(row["size"].toDouble())) + ")"));
    }
    for (const auto& [name, row] : baked.members()) if (!current.has(name)) lines.push_back(name + ": removed");
    return lines;
}
}  // namespace aiverse::bench
