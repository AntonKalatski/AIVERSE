// SHATTER D2: destruction assets. A destruction asset is data (JSON, format "aiverse.destruction" v1): levels of
// chunks (parents before children), bonds between chunks, per-chunk bounds, health and the model node that draws
// the chunk. The modeling library exports it (libraries/modeling/Destruction.cpp); the engine only parses and
// instantiates it, so engine/ never includes libraries/.
//
// {"format":"aiverse.destruction","version":1,"id":"crate","model":"models/crate.glb","material":0,
//  "interiorMaterial":"stone","chunks":[{"id":"crate","node":"crate","parent":-1,"anchored":true,"health":200,
//  "armor":0,"mass":12,"box":[x0,y0,z0,x1,y1,z1]}, ...],"bonds":[{"a":1,"b":2,"strength":120}, ...],
//  "runtimeFracture":{"pieces":8,"grid":12,"maxLevel":2,"minSize":0.25,"bondPerFace":4}}   (last key optional, D8)
//
// Numbers: chunk boxes are read through the deterministic decimal parser in the deterministic numeric mode (Json::fx)
// and as doubles in the float mode, so the same file gives the same simulation state on every machine of a mode.
//
// GPU-TWIN: exempt — I/O: parsing and instantiation run once per placed object.
#pragma once
#include "engine/data/Json.h"
#include "engine/destruction/Destruction.h"
#include <optional>
#include <string>
#include <vector>

namespace aiverse::destruction {

inline constexpr std::size_t kMaxAssetChunks = 4096;
inline constexpr std::size_t kMaxAssetBonds = 16384;

struct AssetChunk {
    std::string id, node;
    int parent = -1;  // index of an earlier chunk, -1 for a top-level chunk
    bool anchored = false;
    std::int64_t health = 100, armor = 0;
    world::Bounds box{};
    std::uint32_t mass = 1;  // load units (D3), 1..2^19
};
struct AssetBond {
    int a = 0, b = 0;
    std::int64_t strength = 1;
};
struct Asset {
    std::string id, model, interiorMaterial;
    std::uint32_t material = 0;
    std::vector<AssetChunk> chunks;
    std::vector<AssetBond> bonds;
    std::optional<RuntimeFracture> runtime;  // D5/D8: optional "runtimeFracture" object (split leaf chunks at runtime)
};

inline std::uint64_t assetKey(const std::string& id) {
    Hasher h;
    h.u64(0x4153534554534854ull);  // "ASSETSHT"
    for (unsigned char c : id) h.u32(c);
    const std::uint64_t k = h.value();
    return k ? k : 1;
}

inline Real jsonReal(const Json& j) {
#if AIVERSE_NUMERIC_FLOAT
    return Real::fromDouble(j.toDouble());
#else
    return j.fx();
#endif
}
inline Json realJson(Real v) {
#if AIVERSE_NUMERIC_FLOAT
    return Json::number(v.toDouble(), 6);
#else
    return Json::number(v);
#endif
}

// Validates everything; on failure returns false, writes a reason and leaves `out` untouched.
inline bool parseAsset(const Json& j, Asset& out, std::string* error = nullptr) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (!j.isObject() || j.getStr("format") != "aiverse.destruction") return fail("format is not aiverse.destruction");
    if (j.getInt("version") != 1) return fail("unsupported destruction asset version");
    Asset a;
    a.id = j.getStr("id");
    a.model = j.getStr("model");
    a.interiorMaterial = j.getStr("interiorMaterial");
    const std::int64_t material = j.getInt("material", 0);
    if (a.id.empty()) return fail("asset id is empty");
    if (material < 0 || material > 0xffffffffll) return fail("material out of range");
    a.material = static_cast<std::uint32_t>(material);
    const Json& chunks = j["chunks"];
    const Json& bonds = j["bonds"];
    if (!chunks.isArray() || chunks.size() == 0 || chunks.size() > kMaxAssetChunks) return fail("chunks: 1..4096 required");
    if (!bonds.isNull() && (!bonds.isArray() || bonds.size() > kMaxAssetBonds)) return fail("bonds: at most 16384");
    std::vector<int> level;
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        const Json& c = chunks[i];
        const std::string where = "chunk " + std::to_string(i) + ": ";
        if (!c.isObject()) return fail(where + "not an object");
        AssetChunk k;
        k.id = c.getStr("id");
        k.node = c.getStr("node");
        const std::int64_t parent = c.getInt("parent", -1);
        k.anchored = c.getBool("anchored", false);
        k.health = c.getInt("health", 100);
        k.armor = c.getInt("armor", 0);
        const std::int64_t mass = c.getInt("mass", 1);
        if (mass < 1 || mass > static_cast<std::int64_t>(kMaxChunkMass)) return fail(where + "mass 1..524288");
        k.mass = static_cast<std::uint32_t>(mass);
        if (k.id.empty()) return fail(where + "id is empty");
        if (parent < -1 || parent >= static_cast<std::int64_t>(i)) return fail(where + "parent must be an earlier chunk");
        k.parent = static_cast<int>(parent);
        const int lv = k.parent < 0 ? 0 : level[static_cast<std::size_t>(k.parent)] + 1;
        if (lv >= kMaxLevels) return fail(where + "too many levels");
        if (k.health <= 0 || k.health > kMaxHealth || k.armor < 0 || k.armor > kMaxHealth)
            return fail(where + "health 1..1e9, armor 0..1e9");
        const Json& b = c["box"];
        if (!b.isArray() || b.size() != 6) return fail(where + "box needs 6 numbers");
        for (std::size_t n = 0; n < 6; ++n)
            if (!b[n].isNumber()) return fail(where + "box needs 6 numbers");
        k.box = {{jsonReal(b[0]), jsonReal(b[1]), jsonReal(b[2])}, {jsonReal(b[3]), jsonReal(b[4]), jsonReal(b[5])}};
        if (!validBox(k.box)) return fail(where + "box min exceeds max");
        for (const auto& other : a.chunks)
            if (other.id == k.id) return fail(where + "duplicate id");
        level.push_back(lv);
        a.chunks.push_back(std::move(k));
    }
    for (std::size_t i = 0; i < bonds.size(); ++i) {
        const Json& b = bonds[i];
        const std::string where = "bond " + std::to_string(i) + ": ";
        const std::int64_t x = b.getInt("a", -1), y = b.getInt("b", -1), s = b.getInt("strength", 0);
        const auto n = static_cast<std::int64_t>(a.chunks.size());
        if (x < 0 || y < 0 || x >= n || y >= n || x == y) return fail(where + "a and b must be two chunk indices");
        if (s <= 0 || s > fracture::kMaxBondStrength) return fail(where + "strength 1..1e9");
        a.bonds.push_back({static_cast<int>(x), static_cast<int>(y), s});
    }
    const Json& rf = j["runtimeFracture"];
    if (!rf.isNull()) {
        if (!rf.isObject()) return fail("runtimeFracture must be an object");
        RuntimeFracture f;
        const std::int64_t pieces = rf.getInt("pieces", f.pieces), grid = rf.getInt("grid", f.grid),
                           maxLevel = rf.getInt("maxLevel", f.maxLevel), bond = rf.getInt("bondPerFace", f.bondPerFace);
        if (pieces < kMinSplitSites || pieces > kMaxSplitSites) return fail("runtimeFracture.pieces 2..32");
        if (grid < kMinSplitGrid || grid > kMaxSplitGrid) return fail("runtimeFracture.grid 2..32");
        if (maxLevel < 1 || maxLevel >= kMaxLevels) return fail("runtimeFracture.maxLevel 1..7");
        if (bond < 1 || bond > fracture::kMaxBondStrength) return fail("runtimeFracture.bondPerFace 1..1e9");
        if (rf.has("minSize") && !rf["minSize"].isNumber()) return fail("runtimeFracture.minSize must be a number");
        f.pieces = static_cast<std::uint32_t>(pieces);
        f.grid = static_cast<std::uint32_t>(grid);
        f.maxLevel = static_cast<std::uint16_t>(maxLevel);
        f.bondPerFace = bond;
        if (rf.has("minSize")) f.minSize = jsonReal(rf["minSize"]);
        if (f.minSize < Real{}) return fail("runtimeFracture.minSize must not be negative");
        a.runtime = f;
    }
    out = std::move(a);
    return true;
}

inline Json assetJson(const Asset& a) {
    auto j = Json::object();
    j.set("format", Json::string("aiverse.destruction"));
    j.set("version", Json::number(std::int64_t{1}));
    j.set("id", Json::string(a.id));
    if (!a.model.empty()) j.set("model", Json::string(a.model));
    j.set("material", Json::number(static_cast<std::int64_t>(a.material)));
    if (!a.interiorMaterial.empty()) j.set("interiorMaterial", Json::string(a.interiorMaterial));
    auto chunks = Json::array();
    for (const auto& c : a.chunks) {
        auto o = Json::object();
        o.set("id", Json::string(c.id));
        if (!c.node.empty()) o.set("node", Json::string(c.node));
        o.set("parent", Json::number(static_cast<std::int64_t>(c.parent)));
        o.set("anchored", Json::fromBool(c.anchored));
        o.set("health", Json::number(c.health));
        o.set("armor", Json::number(c.armor));
        o.set("mass", Json::number(static_cast<std::int64_t>(c.mass)));
        auto b = Json::array();
        for (Real v : {c.box.min.x, c.box.min.y, c.box.min.z, c.box.max.x, c.box.max.y, c.box.max.z}) b.push(realJson(v));
        o.set("box", b);
        chunks.push(o);
    }
    j.set("chunks", chunks);
    auto bonds = Json::array();
    for (const auto& b : a.bonds) {
        auto o = Json::object();
        o.set("a", Json::number(static_cast<std::int64_t>(b.a)));
        o.set("b", Json::number(static_cast<std::int64_t>(b.b)));
        o.set("strength", Json::number(b.strength));
        bonds.push(o);
    }
    j.set("bonds", bonds);
    if (a.runtime) {
        auto rf = Json::object();
        rf.set("pieces", Json::number(static_cast<std::int64_t>(a.runtime->pieces)));
        rf.set("grid", Json::number(static_cast<std::int64_t>(a.runtime->grid)));
        rf.set("maxLevel", Json::number(static_cast<std::int64_t>(a.runtime->maxLevel)));
        rf.set("minSize", realJson(a.runtime->minSize));
        rf.set("bondPerFace", Json::number(a.runtime->bondPerFace));
        j.set("runtimeFracture", rf);
    }
    return j;
}

// Place one asset at `offset` (translation; chunk boxes are asset-local). Returns the Destructible entity and, when
// asked, the chunk entities in asset order. All or nothing: on any failure everything created is destroyed.
inline Entity instantiate(World& world, const Asset& asset, Vec3 offset, DebrisMode debris = DebrisMode::Gameplay,
                          std::vector<Entity>* chunksOut = nullptr) {
    const World& read = world;
    const Entity r = ensureRoot(world);
    const std::size_t budget = read.tryGetConst<Settings>(r)->maxChunks;
    if (asset.chunks.empty() || read.countExisting<Chunk>() + asset.chunks.size() > budget ||
        read.countExisting<fracture::Bond>() + asset.bonds.size() > fracture::kMaxBonds)
        return kNullEntity;
    std::vector<Entity> created;
    const Entity owner = createDestructible(world, {assetKey(asset.id), asset.material, debris});
    if (!owner.valid()) return kNullEntity;
    created.push_back(owner);
    if (asset.runtime) world.add<RuntimeFracture>(owner, *asset.runtime);
    std::vector<Entity> chunks;
    auto rollback = [&]() {
        for (auto it = created.rbegin(); it != created.rend(); ++it) world.destroy(*it);
        return kNullEntity;
    };
    for (const auto& c : asset.chunks) {
        if (c.parent >= static_cast<int>(chunks.size())) return rollback();
        const world::Bounds box{c.box.min + offset, c.box.max + offset};
        const Entity e = addChunk(world, owner, {c.parent < 0 ? kNullEntity : chunks[static_cast<std::size_t>(c.parent)],
                                                 c.health, c.armor, c.anchored, box, c.mass});
        if (!e.valid()) return rollback();
        chunks.push_back(e);
        created.push_back(e);
    }
    for (const auto& b : asset.bonds) {
        if (b.a < 0 || b.b < 0 || b.a >= static_cast<int>(chunks.size()) || b.b >= static_cast<int>(chunks.size()))
            return rollback();
        const Entity e = addBond(world, chunks[static_cast<std::size_t>(b.a)], chunks[static_cast<std::size_t>(b.b)],
                                 b.strength);
        if (!e.valid()) return rollback();
        created.push_back(e);
    }
    if (chunksOut) *chunksOut = std::move(chunks);
    return owner;
}

// World-wide SHATTER settings as JSON (MCP destruction_preview "settings", demos, tools):
// {"loadPaths", "sharedLoad", "bendingLoad", "debris": {"brittle", "scatter" m/s, "tumble" Q8, "topple" Q14, "splitOnDetach",
// "splitOnImpact" m/s, "maxBodies", "lifetime" ticks}}. Unknown keys are refused; values are range-checked.
inline bool applySettingsJson(World& world, const Json& j, std::string* error = nullptr) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (!j.isObject()) return fail("settings must be an object");
    const Entity r = ensureRoot(world);
    Settings s = *world.tryGetConst<Settings>(r);
    DebrisSettings d = *world.tryGetConst<DebrisSettings>(r);
    for (const auto& [k, v] : j.members()) {
        if (k == "loadPaths") s.loadPaths = v.boolean(s.loadPaths);
        else if (k == "sharedLoad") s.sharedLoad = v.boolean(s.sharedLoad);
        else if (k == "bendingLoad") s.bendingLoad = v.boolean(s.bendingLoad);
        else if (k != "debris") return fail("unknown settings key: " + k);
    }
    const Json& dj = j["debris"];
    if (!dj.isNull()) {
        if (!dj.isObject()) return fail("settings.debris must be an object");
        for (const auto& [k, v] : dj.members()) {
            const double x = v.toDouble(0);
            if (k == "brittle") d.brittle = v.boolean(d.brittle);
            else if (k == "splitOnDetach") d.splitOnDetach = v.boolean(d.splitOnDetach);
            else if (k == "scatter" || k == "splitOnImpact") {
                if (!(x >= 0 && x <= 64)) return fail(k + ": 0..64 m/s");
                (k == "scatter" ? d.scatter : d.splitOnImpact) = Real::fromRatio(static_cast<std::int64_t>(x * 256 + .5), 256);
            } else if (k == "tumble") {
                if (!(x >= 0 && x <= 2048)) return fail("tumble: 0..2048 (Q8, 256 = 1x)");
                d.tumble = static_cast<std::int32_t>(x);
            } else if (k == "topple") {
                if (!(x >= 0 && x <= kMaxDebrisSpin)) return fail("topple: 0.." + std::to_string(kMaxDebrisSpin) + " (Q14 rad/tick)");
                d.topple = static_cast<std::int32_t>(x);
            } else if (k == "maxBodies") {
                if (!(x >= 1 && x <= double(kMaxDebrisBodies))) return fail("maxBodies: 1.." + std::to_string(kMaxDebrisBodies));
                d.maxBodies = static_cast<std::uint32_t>(x);
            } else if (k == "lifetime") {
                if (!(x >= 0 && x <= 1e9)) return fail("lifetime: ticks >= 0");
                d.lifetime = static_cast<std::uint32_t>(x);
            } else
                return fail("unknown settings.debris key: " + k);
        }
    }
    world.get<Settings>(r) = s;
    world.get<DebrisSettings>(r) = d;
    world.get<Settings>(r).loadPending = true;
    return true;
}

}  // namespace aiverse::destruction
