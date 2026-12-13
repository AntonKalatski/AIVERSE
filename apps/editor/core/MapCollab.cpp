#include "apps/editor/core/MapCollab.h"
#include <cstring>
#include <set>

namespace aiverse::editor {

namespace {
const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::vector<uint8_t> bytesOf(const std::vector<char>& v) { return {v.begin(), v.end()}; }
std::vector<uint8_t> bytesOf(const std::vector<int8_t>& v) {
    std::vector<uint8_t> out(v.size());
    std::memcpy(out.data(), v.data(), v.size());
    return out;
}
std::vector<uint8_t> bytesOf(const std::vector<int16_t>& v) {
    std::vector<uint8_t> out(v.size() * 2);
    for (size_t i = 0; i < v.size(); ++i) { const auto u = uint16_t(v[i]); out[2 * i] = uint8_t(u & 0xFF); out[2 * i + 1] = uint8_t(u >> 8); }
    return out;
}

struct LayerView { int w = 0, h = 0; size_t elem = 0; uint8_t fill = 0; std::vector<uint8_t> data; };

// Reads a tiled layer; false on any inconsistency (sizes, tile keys, tile lengths).
bool readLayer(const Json& j, LayerView& out, std::string* err) {
    auto fail = [&](const std::string& why) { if (err) *err = why; return false; };
    const int64_t w = j.getInt("w"), h = j.getInt("h"), e = j.getInt("e"), fill = j.getInt("fill");
    if (w < 1 || h < 1 || w > 16385 || h > 16385 || (e != 1 && e != 2 && e != 4) || fill < 0 || fill > 255)
        return fail("bad grid layer header");
    out.w = int(w); out.h = int(h); out.elem = size_t(e); out.fill = uint8_t(fill);
    out.data.assign(size_t(w) * size_t(h) * out.elem, out.fill);
    const int T = MapCollabCodec::kTile;
    std::vector<uint8_t> bytes;
    for (const auto& [k, v] : j["t"].members()) {
        const size_t us = k.find('_');
        if (us == std::string::npos || !v.isString()) return fail("bad grid tile");
        int tx = 0, ty = 0;
        try { tx = std::stoi(k.substr(0, us)); ty = std::stoi(k.substr(us + 1)); } catch (...) { return fail("bad grid tile key"); }
        if (tx < 0 || ty < 0 || tx * T >= out.w || ty * T >= out.h) return fail("grid tile outside the layer");
        const int x0 = tx * T, y0 = ty * T, tw = std::min(T, out.w - x0), th = std::min(T, out.h - y0);
        if (!base64Decode(v.str(), bytes) || bytes.size() != size_t(tw) * size_t(th) * out.elem) return fail("bad grid tile bytes");
        for (int y = 0; y < th; ++y)
            std::memcpy(out.data.data() + (size_t(y0 + y) * size_t(out.w) + size_t(x0)) * out.elem,
                        bytes.data() + size_t(y) * size_t(tw) * out.elem, size_t(tw) * out.elem);
    }
    return true;
}

template <class T> void fillFrom(const LayerView& l, std::vector<T>& out) {
    out.resize(l.data.size() / sizeof(T));
    if constexpr (sizeof(T) == 2) {
        for (size_t i = 0; i < out.size(); ++i) out[i] = T(int16_t(uint16_t(l.data[2 * i]) | uint16_t(l.data[2 * i + 1]) << 8));
    } else {
        std::memcpy(out.data(), l.data.data(), l.data.size());
    }
}
} // namespace

std::string base64Encode(const uint8_t* p, size_t n) {
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = uint32_t(p[i]) << 16 | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < n ? uint32_t(p[i + 2]) : 0);
        out += kB64[v >> 18 & 63];
        out += kB64[v >> 12 & 63];
        out += i + 1 < n ? kB64[v >> 6 & 63] : '=';
        out += i + 2 < n ? kB64[v & 63] : '=';
    }
    return out;
}

bool base64Decode(const std::string& s, std::vector<uint8_t>& out) {
    out.clear();
    if (s.size() % 4) return false;
    out.reserve(s.size() / 4 * 3);
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    for (size_t i = 0; i < s.size(); i += 4) {
        const bool last = i + 4 == s.size();
        const int a = val(s[i]), b = val(s[i + 1]);
        const int c = (last && s[i + 2] == '=') ? -2 : val(s[i + 2]);
        const int d = (last && s[i + 3] == '=') ? -2 : val(s[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1 || (c == -2 && d != -2)) return false;
        const uint32_t v = uint32_t(a) << 18 | uint32_t(b) << 12 | uint32_t(c < 0 ? 0 : c) << 6 | uint32_t(d < 0 ? 0 : d);
        out.push_back(uint8_t(v >> 16));
        if (c >= 0) out.push_back(uint8_t(v >> 8 & 0xFF));
        if (d >= 0) out.push_back(uint8_t(v & 0xFF));
    }
    return true;
}

Json MapCollabCodec::encodeLayer(const std::string& name, int w, int h, size_t elem, const std::vector<uint8_t>& data, uint8_t fill) {
    Layer& c = cache_[name];
    const bool reuse = c.w == w && c.h == h && c.elem == elem && c.data.size() == data.size();
    if (!reuse) c.tiles = Json::object();
    const int T = kTile;
    Json tiles = Json::object();
    for (int ty = 0; ty * T < h; ++ty) {
        for (int tx = 0; tx * T < w; ++tx) {
            const int x0 = tx * T, y0 = ty * T, tw = std::min(T, w - x0), th = std::min(T, h - y0);
            const std::string key = std::to_string(tx) + "_" + std::to_string(ty);
            bool same = reuse, plain = true;
            for (int y = 0; y < th; ++y) {
                const size_t at = (size_t(y0 + y) * size_t(w) + size_t(x0)) * elem, n = size_t(tw) * elem;
                if (same && std::memcmp(data.data() + at, c.data.data() + at, n) != 0) same = false;
                if (plain) for (size_t k = 0; k < n; ++k) if (data[at + k] != fill) { plain = false; break; }
                if (!same && !plain) break;
            }
            if (plain) continue;
            if (same && c.tiles.has(key)) { tiles.set(key, c.tiles[key]); continue; }
            std::vector<uint8_t> bytes;
            bytes.reserve(size_t(tw) * size_t(th) * elem);
            for (int y = 0; y < th; ++y) {
                const size_t at = (size_t(y0 + y) * size_t(w) + size_t(x0)) * elem;
                bytes.insert(bytes.end(), data.begin() + long(at), data.begin() + long(at + size_t(tw) * elem));
            }
            tiles.set(key, Json::string(base64Encode(bytes.data(), bytes.size())));
        }
    }
    c.w = w; c.h = h; c.elem = elem; c.data = data; c.tiles = tiles;
    Json j = Json::object();
    j.set("w", Json::number(int64_t(w)));
    j.set("h", Json::number(int64_t(h)));
    j.set("e", Json::number(int64_t(elem)));
    j.set("fill", Json::number(int64_t(fill)));
    j.set("t", std::move(tiles));
    return j;
}

Json MapCollabCodec::encode(const MapDoc& map) {
    const MapData& d = map.data;
    Json doc = Json::object();
    if (d.worldSpace || d.planet()) {   // carried whole inside "map"
        doc.set("map", map.toJson(true));
        return doc;
    }
    doc.set("map", map.toJson(false));
    Json grid = Json::object();
    const size_t n = size_t(d.w) * size_t(d.h);
    if (d.cells.size() == n) grid.set("cells", encodeLayer("cells", d.w, d.h, 1, bytesOf(d.cells), uint8_t('.')));
    if (d.levels.size() == n) grid.set("levels", encodeLayer("levels", d.w, d.h, 1, bytesOf(d.levels), 0));
    if (d.heights.size() == n) grid.set("heights", encodeLayer("heights", d.w, d.h, 2, bytesOf(d.heights), 0));
    if (d.regions.size() == n) grid.set("regions", encodeLayer("regions", d.w, d.h, 1, bytesOf(d.regions), uint8_t('.')));
    if (d.fieldRes.size() == n && d.fieldAmt.size() == n) {
        grid.set("fieldRes", encodeLayer("fieldRes", d.w, d.h, 1, bytesOf(d.fieldRes), 0xFF));
        grid.set("fieldAmt", encodeLayer("fieldAmt", d.w, d.h, 1, std::vector<uint8_t>(d.fieldAmt.begin(), d.fieldAmt.end()), 0));
    }
    Json res = Json::array();
    for (const auto& r : d.fieldResources) res.push(Json::string(r));
    grid.set("fieldResources", std::move(res));
    if (d.corners.size() == size_t(d.w + 1) * size_t(d.h + 1))
        grid.set("corners", encodeLayer("corners", d.w + 1, d.h + 1, 2, bytesOf(d.corners), 0));
    if (!d.cornersFile.empty()) grid.set("cornersFile", Json::string(d.cornersFile));
    if (d.detailScale > 0) {
        const int M1 = d.w * d.detailScale + 1, N1 = d.h * d.detailScale + 1;
        if (d.detail.size() == size_t(M1) * size_t(N1)) {
            grid.set("detailScale", Json::number(int64_t(d.detailScale)));
            grid.set("detail", encodeLayer("detail", M1, N1, 2, bytesOf(d.detail), 0));
            if (d.detailSplat.size() == size_t(M1) * size_t(N1) * 4)
                grid.set("detailSplat", encodeLayer("detailSplat", M1, N1, 4, d.detailSplat, 0));
        }
        if (!d.detailFile.empty()) grid.set("detailFile", Json::string(d.detailFile));
    }
    doc.set("grid", std::move(grid));
    return doc;
}

bool MapCollabCodec::decode(const Json& doc, MapData& out, std::string* err) {
    if (!doc.isObject() || !doc["map"].isObject()) { if (err) *err = "collab document has no map"; return false; }
    MapData d;
    if (!MapDoc::parseJson(doc["map"], d, err)) return false;
    const Json& g = doc["grid"];
    if (!g.isObject()) { out = std::move(d); return true; }
    LayerView l;
    auto layer = [&](const char* name, int w, int h, size_t elem) -> bool {
        if (!g[name].isObject()) return false;
        if (!readLayer(g[name], l, err)) throw std::runtime_error(err ? *err : "bad grid layer");
        if (l.w != w || l.h != h || l.elem != elem) throw std::runtime_error(std::string("grid layer size mismatch: ") + name);
        return true;
    };
    try {
        if (layer("cells", d.w, d.h, 1)) fillFrom(l, d.cells);
        if (layer("levels", d.w, d.h, 1)) fillFrom(l, d.levels);
        if (layer("heights", d.w, d.h, 2)) fillFrom(l, d.heights);
        if (layer("regions", d.w, d.h, 1)) fillFrom(l, d.regions);
        if (layer("fieldRes", d.w, d.h, 1)) fillFrom(l, d.fieldRes);
        if (layer("fieldAmt", d.w, d.h, 1)) fillFrom(l, d.fieldAmt);
        d.fieldResources.clear();
        for (const auto& r : g["fieldResources"].items()) d.fieldResources.push_back(r.str());
        for (auto& r : d.fieldRes) if (r >= 0 && size_t(r) >= d.fieldResources.size()) r = -1;
        d.corners.clear();
        if (layer("corners", d.w + 1, d.h + 1, 2)) fillFrom(l, d.corners);
        d.cornersFile = g.getStr("cornersFile");
        d.detailScale = 0; d.detail.clear(); d.detailSplat.clear();
        const int64_t k = g.getInt("detailScale");
        if (k > 0 && k <= 16) {
            const int M1 = d.w * int(k) + 1, N1 = d.h * int(k) + 1;
            if (layer("detail", M1, N1, 2)) { d.detailScale = int(k); fillFrom(l, d.detail); }
            if (d.detailScale && layer("detailSplat", M1, N1, 4)) d.detailSplat = l.data;
        }
        d.detailFile = g.getStr("detailFile");
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
    out = std::move(d);
    return true;
}

int assignMissingEntityIds(MapDoc& map) {
    std::set<std::string> used;
    int missing = 0;
    for (const auto& e : map.data.entities) { if (e.id.empty()) ++missing; else used.insert(e.id); }
    if (!missing) return 0;
    map.beginEdit();
    for (auto& e : map.data.entities) {
        if (!e.id.empty()) continue;
        const std::string base = e.type.empty() ? std::string("entity") : e.type;
        for (int i = 1;; ++i) {
            std::string id = base + "_" + std::to_string(i);
            if (used.insert(id).second) { e.id = std::move(id); break; }
        }
    }
    map.touched();
    return missing;
}

} // namespace aiverse::editor
