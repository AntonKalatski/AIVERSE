// Recipe "terra": TerraWeave forest (individual Arbor trees, LOD + impostors) and Horizon HLOD (far terrain and
// forest canopy out to ~6 km) around an authored scene, from the engine's own manifest factories
// (world::forestSceneFromManifest / horizonSceneFromManifest, the same blocks a WorldScene reads). No genre
// or museum code: the host only supplies the landscape the two engine scenes stand on.
//
//   "terra": {
//     "nearGround": {"file": "terra-near.bin", "rings": R, "angles": A, "stepM": s},   // authored ground, polar
//     "terrain": {"seed", "baseHeightCm", "reliefCm", "basePeriodCm", "octaves"},       // engine heightAtCm
//     "peaks": [{"xCm","zCm","radiusXcm","radiusZcm","heightCm","shearPermille","morphology"}],  // TerraWeaveAlpine
//     "blendM": 600,                       // authored rim -> mountains transition width
//     "terrainTiles": {"cellM": 512, "resolution": 129, "extentM": 3072},   // detailed ground (engine patches + LOD)
//     "material": {"graph": "terra-ground-graph.json"},   // Shader Graph of the tiles; vertex colour = layer weights
//     "hiddenInside": [{"center": [x, z], "radius": r, "y": [y0, y1]}],   // vertical cylinders the outside is invisible from
//     "terraweaveForest": {...}, "terraweaveHorizon": {...}                       // engine manifest blocks
//   }
//
// The authored ground (a polar height grid around the origin, float32 metres, ring-major) owns the near terrain:
// Horizon removes its proxy ground there and welds to it; beyond the last ring the height blends into the
// engine's alpine massifs. AIVERSE_TERRA=0 disables (before/after captures).
#pragma once
#include "engine/render/SunShadowRigidPose.h"
#ifdef AIVERSE_BENCH_TERRA
#include "engine/world/TerraWeaveForestManifest.h"
#include "engine/world/TerraWeaveHorizonManifest.h"
#include "engine/world/TerraWeaveAlpine.h"
#include "engine/world/TerraWeaveExclusions.h"
#include "engine/world/TerraWeaveEarthworks.h"
#include "engine/world/TerraWeaveTerrainPatch.h"
#include "engine/render/TerraWeaveTerrainPatchRender.h"
#include "engine/render/TerraWeaveTerrainLod.h"
#include "engine/render/graph/ShaderGraph.h"
#include <atomic>
#include <future>
#include "engine/data/Json.h"
#include "engine/render/Renderer3D.h"
#include <chrono>
#include <numbers>
#include <cmath>
#include <thread>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>

namespace aiverse::bench {

struct BenchTerra {
    bool enabled = false, deferHiddenUploads = false;
    std::unique_ptr<terraweave::TerraWeaveForestScene> forest;
    std::unique_ptr<terraweave::TerraWeaveHorizonScene> horizon;
    bool forestUploaded = false;
    mutable bool forestSunVsmPrepared=false;
    std::shared_ptr<const terraweave::HorizonSurfaceSources> surface;   // what Horizon bakes from (diagnostics)
    // Detailed ground: engine Earthworks patches (bakeEarthworksTerrainPatch -> makeEarthworksTerrainModel ->
    // appendTerrainPatchLods, the aiverse_terraweave_landscape recipe) baked on a worker, uploaded a few per frame.
    struct Tile { std::unique_ptr<render::Model> model; render::mat4 world; bool uploaded = false; };
    std::future<std::vector<Tile>> tilesJob;
    std::vector<Tile> tiles;
    // Traced sun shadows over the landscape (Renderer3D height field, trace tier): ground + a forest canopy layer,
    // so ranges shade the valleys and the forest has crown volume and ground shadows far past the sun shadow map.
    struct Field { std::vector<uint8_t> rgba; int size = 0; float half = 0, hmin = 0, hrange = 0; };
    std::future<Field> fieldJob;
    gfx::TextureHandle fieldTex;
    render::HeightField field;
    size_t tilesUploaded = 0, expectedTerrainTiles = 0;
    // Interiors the landscape cannot be seen from: nothing of it is submitted (main view, shadows, mirrors) while
    // the eye is inside one (walls of a building, enclosed rooms). The host adds its own enclosed boxes.
    struct Cylinder { float x = 0, z = 0, r = 0, y0 = 0, y1 = 0; };
    std::vector<Cylinder> hiddenInside;
    std::function<bool(render::float3)> hiddenExtra;
    bool visibleFrom(render::float3 e) const {
        for(const auto& c : hiddenInside)
            if(e.y >= c.y0 && e.y <= c.y1 && (e.x - c.x) * (e.x - c.x) + (e.z - c.z) * (e.z - c.z) <= c.r * c.r) return false;
        return !(hiddenExtra && hiddenExtra(e));
    }
    std::unique_ptr<render::Model> groundSource;   // the tiles' graph material + textures, uploaded once, borrowed
    bool groundUploaded = false;
    std::optional<std::chrono::steady_clock::time_point> started;
    bool horizonLogged = false, forestLogged = false, timeoutLogged = false;

    // CPU, owner thread, before the first update. read: content file reader of the scene.
    void configure(const Json& config, const std::function<bool(const std::string&, std::string&)>& read) {
        const Json& t = config["terra"];
        if(!t.isObject()) return;
        if(const char* e = std::getenv("AIVERSE_TERRA"); e && std::string(e) == "0") return;
        auto land = std::make_shared<Land>();
        const Json& near = t["nearGround"];
        if(near.isObject()) {
            std::string bytes;
            if(!read(near.getStr("file"), bytes)) throw std::runtime_error("terra: cannot read nearGround " + near.getStr("file"));
            land->rings = int(near.getInt("rings")); land->angles = int(near.getInt("angles"));
            land->stepM = float(near["stepM"].toDouble(2));
            if(land->rings < 2 || land->angles < 8 || bytes.size() != size_t(land->rings) * size_t(land->angles) * 4)
                throw std::runtime_error("terra: nearGround size mismatch");
            land->h.resize(size_t(land->rings) * size_t(land->angles));
            std::memcpy(land->h.data(), bytes.data(), bytes.size());
        }
        const Json& tr = t["terrain"];
        land->terrain.seed = uint64_t(tr.getInt("seed", 7));
        land->terrain.baseHeightCm = int32_t(tr.getInt("baseHeightCm", 0));
        land->terrain.reliefCm = int32_t(tr.getInt("reliefCm", 4000));
        land->terrain.basePeriodCm = int32_t(tr.getInt("basePeriodCm", 64000));
        land->terrain.octaves = uint32_t(tr.getInt("octaves", 6));
        deferHiddenUploads=t.getBool("deferHiddenUploads",false);
        for(const auto& p : t["peaks"].items()) {
            terraweave::AlpinePeak k{p.getInt("xCm"), p.getInt("zCm"), int32_t(p.getInt("radiusXcm", 60000)),
                                     int32_t(p.getInt("radiusZcm", 80000)), int32_t(p.getInt("heightCm", 80000)),
                                     int32_t(p.getInt("shearPermille", 0))};
            const auto m = p.getStr("morphology", "cragged_massif");
            k.morphology = m == "ridged_massif" ? terraweave::AlpineMorphology::RidgedMassif
                         : m == "legacy" ? terraweave::AlpineMorphology::LegacyCone : terraweave::AlpineMorphology::CraggedMassif;
            land->peaks.push_back(k);
        }
        land->blendM = float(t["blendM"].toDouble(600));
        for(const auto& h : t["hiddenInside"].items())
            hiddenInside.push_back({float(h["center"][0].toDouble()), float(h["center"][1].toDouble()), float(h["radius"].toDouble()),
                                    float(h["y"][0].toDouble(-1e9)), float(h["y"][1].toDouble(1e9))});
        try { for(int64_t r : {0LL, 40000LL, 200000LL, 600000LL}) (void)land->heightCm(r, -r / 2); }   // engine limits fail here,
        catch(const std::exception& e) { throw std::runtime_error(std::string("terra: invalid landscape: ") + e.what()); }   // not in a worker
        forest = world::forestSceneFromManifest(t, read);
        horizon = world::horizonSceneFromManifest(t, forest.get(), read);
        const auto height = [land](int64_t x, int64_t z) { return land->heightCm(x, z); };
        if(forest) {
            forest->setLandscapeSources(height, nullptr);
            // Scatter uses the biome terrain before the authored near-ground heights are applied.
            // Reject submerged roots on the worker after the final height has been sampled.
            if(t.has("treeLineMinCm")) {
                const auto minimum = t.getInt("treeLineMinCm");
                forest->setPlacementFilter([minimum](const auto& tree) { return tree.heightCm >= minimum; });
            }
            // Manifest parsed before the final immutable height/filter
            // providers; refresh once before any residency request.
            if(forest->hasSunVsmFiniteDomain()&&!forest->refreshSunVsmFiniteDomain())
                throw JsonError("terra.terraweaveForest.sunVsmFinite: final landscape catalog refused");
        }
        if(horizon) {
            auto s = std::make_shared<terraweave::HorizonSurfaceSources>();
            s->heightAtCm = height;
            const double ownR = land->ownedRadiusM() * 100.0;
            // Near ground owned by the host: the authored disc, or the whole detailed tile square when "terrainTiles".
            const Json& tt = t["terrainTiles"];
            const int64_t half = tt.isObject() ? int64_t(tt.getInt("extentM", 3072)) * 100 : 0;
            s->ownsNearTerrainRect = [ownR, half](int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
                const int64_t ax = std::max(std::llabs(x0), std::llabs(x1)), az = std::max(std::llabs(z0), std::llabs(z1));
                return (half > 0 && ax <= half && az <= half) || (ownR > 0 && std::hypot(double(ax), double(az)) < ownR);
            };
            s->nearGroundHeightAtCm = [land, half](int64_t x, int64_t z) -> std::optional<int32_t> {
                if(!(half > 0 && std::llabs(x) <= half && std::llabs(z) <= half) && !land->inside(x, z)) return std::nullopt;
                return land->heightCm(x, z);
            };
            // "horizonCanopy": false - far terrain only, no canopy cards (the near forest scene owns the trees).
            if(!t.getBool("horizonCanopy", true)) s->allowsCanopyAt = [](int64_t, int64_t) { return false; };
            surface = s;
            horizon->setSurfaceSources(std::move(s));
        }
        if(const Json& mat = t["material"]; mat.isObject() && !mat.getStr("graph").empty()) groundSource = loadGround(mat.getStr("graph"), read);
        if(const Json& tt = t["terrainTiles"]; tt.isObject()) {
            const int cellM = int(tt.getInt("cellM", 512)), res = int(tt.getInt("resolution", 129)), extentM = int(tt.getInt("extentM", 3072));
            if(cellM < 64 || cellM > 4096 || extentM < cellM || extentM / cellM > 16 || (res - 1) < 8 || ((res - 1) & (res - 2)) || res > 129)
                throw std::runtime_error("terra.terrainTiles: cellM 64..4096, extentM/cellM <= 16, resolution 2^k+1 <= 129");
            const size_t side=size_t(2*(extentM/cellM));
            expectedTerrainTiles=side*side;
            tilesJob = std::async(std::launch::async, [land, cellM, res, extentM] { return bakeTiles(*land, cellM, res, extentM); });
            std::vector<terraweave::RectCm> clear;
            for(const auto& e : t["terraweaveForest"]["exclusions"].items())
                clear.push_back({e[0].integer(), e[1].integer(), e[2].integer(), e[3].integer()});
            const float canopy = float(t["canopyShadow"]["heightM"].toDouble(11.0)), reach = float(t["canopyShadow"]["radiusM"].toDouble(560.0));
            fieldJob = std::async(std::launch::async, [land, extentM, clear, canopy, reach] { return bakeField(*land, extentM, clear, canopy, reach); });
            enabled = true;
        }
        enabled = enabled || forest || horizon;
        if(enabled) std::fprintf(stderr, "[terra] forest %s, horizon %s, %zu peaks, authored ground %.0f m\n",
                                 forest ? "on" : "off", horizon ? "on" : "off", land->peaks.size(), land->ownedRadiusM());
    }

    // Device thread, every frame before scene submission. eye in metres.
    void update(gfx::Device& d, render::float3 eye) {
        if(!enabled) return;
        if(fieldJob.valid() && fieldJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const auto f = fieldJob.get();
            gfx::TextureDesc td; td.width = td.height = f.size; td.format = gfx::PixelFormat::RGBA8; td.filter = gfx::Filter::Linear;
            td.data = f.rgba.data(); td.label = "terra height field";
            fieldTex = d.createTexture(td);
            if(fieldTex.valid()) {
                field.tex = fieldTex; field.originX = field.originZ = -f.half; field.extentX = field.extentZ = 2 * f.half;
                field.heightMin = f.hmin; field.heightRange = f.hrange;
                std::fprintf(stderr, "[terra] traced shadow height field %dx%d over %.0f m\n", f.size, f.size, 2 * f.half);
            }
        }
        if(deferHiddenUploads && !visibleFrom(eye))return;
        const terraweave::ForestCameraCm cam{int64_t(std::llround(double(eye.x) * 100.0)), int64_t(std::llround(double(eye.z) * 100.0))};
        if(forest) {
            forest->streamAt(cam);
            if(!forestUploaded || forest->pendingRootUploads()) {
                if(!forest->uploadModels(d)) throw std::runtime_error("terra: forest model upload failed");
                forestUploaded = true;
            }
        }
        if(horizon) horizon->update(d, cam);
        if(tilesJob.valid() && tilesJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            tiles = tilesJob.get();
            std::fprintf(stderr, "[terra] %zu terrain tiles baked\n", tiles.size());
        }
        if(groundSource && !groundUploaded && !tiles.empty()) {
            if(!render::uploadModel(d, *groundSource)) throw std::runtime_error("terra: ground material upload failed");
            groundUploaded = true;
        }
        for(int budget = 6; budget > 0 && tilesUploaded < tiles.size(); --budget) {   // ~6 tiles of 16k vertices a frame
            auto& t = tiles[tilesUploaded++];
            if(groundSource) borrowGround(*t.model);
            if(!render::uploadModel(d, *t.model)) throw std::runtime_error("terra: terrain tile upload failed");
            t.uploaded = true;
        }
        if(!started) started = std::chrono::steady_clock::now();
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - *started).count();
        if(horizon && !horizonLogged && horizon->ready()) { horizonLogged = true; std::fprintf(stderr, "[terra] horizon ready after %.1f s\n", t); }
        if(forest && !forestLogged && forest->stats().instances > 0) {
            forestLogged = true; std::fprintf(stderr, "[terra] forest: %zu trees after %.1f s\n", forest->stats().instances, t); }
        if(!timeoutLogged && t > 60 && (!horizonLogged || !forestLogged)) {
            timeoutLogged = true;
            std::fprintf(stderr, "[terra] after 60 s: horizon %s (preparing %zu), forest %zu trees (preparing %zu, chunks %zu)\n",
                         horizon && horizon->ready() ? "ready" : "not ready", horizon ? horizon->runtimeStats().preparing : size_t(0),
                         forest ? forest->stats().instances : size_t(0), forest ? forest->stats().preparing : size_t(0),
                         forest ? forest->stats().chunks : size_t(0));
        }
    }

    // landscape = false (eye inside an interior): only the traced-shadow height field is bound.
    // Ordinary complete Earthworks tiles and explicit finite forest only.
    // Hidden terrain, Horizon proxies and graph materials still refuse.
    bool appendSunVsmTerrainBounds(render::SunVsmEnvelopeBuilder& envelope,bool landscape)const{
        if(!enabled||!landscape||horizon||groundSource||tilesJob.valid()||
           (!expectedTerrainTiles&&!forest)||tiles.size()!=expectedTerrainTiles||
           tilesUploaded!=expectedTerrainTiles)return envelope.reject();
        for(const auto& t:tiles){
            const auto* m=t.model.get();
            if(!t.uploaded||!m||!m->vb.valid()||!m->ib.valid())return envelope.reject();
            render::SunVsmWorldBounds actual;
            if(!render::sunVsmRigidPoseBounds(*m,t.world,m->bindWorld,actual)||
               !envelope.append(actual))return envelope.reject();
        }
        return true;
    }
    bool appendSunVsmResidentBounds(render::SunVsmEnvelopeBuilder& envelope,bool landscape,
            const gfx::Device* device=nullptr,const render::wind::SceneWind& wind={})const{
        forestSunVsmPrepared=false;
        if(!appendSunVsmTerrainBounds(envelope,landscape))return false;
        if(!forest)return true;
        const auto ceiling=forest->settings().sunVsmMaxLocalWind;
        if(!device||!forestUploaded||!forest->hasSunVsmFiniteDomain()||!ceiling||
           !forest->appendSunVsmFiniteBounds(envelope,*device,wind,{},*ceiling))
            return envelope.reject();
        forestSunVsmPrepared=true;
        return true;
    }
    void draw(render::Renderer3D& r, bool landscape = true,gfx::Device* device=nullptr) const {
        const bool vsm=r.wantsSunVsmCasterSources();
        const bool prepared=std::exchange(forestSunVsmPrepared,false);
        if(vsm&&enabled){
            render::SunVsmEnvelopeBuilder proof;
            if(!appendSunVsmTerrainBounds(proof,landscape)||
               (forest&&(!prepared||!device||!forestUploaded)))r.rejectSunVsmCasterSource();
        }
        if(!enabled) return;
        if(field.tex.valid()) {   // also from inside (oculus, terrace): the ranges shade the landscape everywhere
            r.setHeightField(field);
            r.lighting.terrainShadowDistance = 2400.0f; r.lighting.terrainShadowSoftness = 0.02f;
        }
        if(!landscape) return;
        for(const auto& t : tiles) if(t.uploaded) { render::ModelDraw md; md.model = t.model.get(); md.world = t.world; md.sunVsmStaticCaster=vsm; r.drawModel(md); }
        if(forest && forestUploaded){
            const auto ceiling=forest->settings().sunVsmMaxLocalWind;
            if(vsm&&prepared&&device&&ceiling)
                forest->submitSunVsmFinite(r,*device,{},*ceiling);
            else forest->submit(r,{});
        }
        if(horizon && horizon->ready()) horizon->submit(r, {});
    }

    void release(gfx::Device& d) {
        if(forest) { forest->shutdownAsync(); if(forestUploaded) forest->releaseModels(d); }
        if(horizon) horizon->shutdown(d);
        if(tilesJob.valid()) tilesJob.wait();
        if(fieldJob.valid()) fieldJob.wait();
        if(fieldTex.valid()) d.destroyTexture(fieldTex);
        fieldTex = {}; field = {};
        for(auto& t : tiles) if(t.uploaded) render::releaseModel(d, *t.model);
        tiles.clear(); tilesUploaded = expectedTerrainTiles = 0;
        if(groundSource && groundUploaded) render::releaseModel(d, *groundSource);
        groundSource.reset(); groundUploaded = false;
        forest.reset(); horizon.reset(); forestUploaded = false; forestSunVsmPrepared=false; enabled = false;
    }

private:
    struct Land {
        int rings = 0, angles = 0; float stepM = 2, blendM = 600;
        std::vector<float> h;                       // ring-major: h[ring * angles + angle], metres
        terraweave::TerrainSettings terrain;
        std::vector<terraweave::AlpinePeak> peaks;
        double ownedRadiusM() const { return rings > 1 ? double(rings - 1) * stepM : 0.0; }
        bool inside(int64_t x, int64_t z) const { return rings > 1 && std::hypot(double(x), double(z)) * 0.01 <= ownedRadiusM(); }
        float polar(double r, double a) const {     // bilinear in (ring, angle), angle wraps
            const double fr = std::clamp(r / stepM, 0.0, double(rings - 1)), fa = a / (2 * std::numbers::pi) * angles;
            const int r0 = std::min(int(fr), rings - 2); const double tr = fr - r0;
            const int a0 = int(std::floor(fa)); const double ta = fa - a0;
            auto at = [&](int ri, int ai) { ai %= angles; if(ai < 0) ai += angles; return double(h[size_t(ri) * size_t(angles) + size_t(ai)]); };
            const double lo = at(r0, a0) * (1 - ta) + at(r0, a0 + 1) * ta, hi = at(r0 + 1, a0) * (1 - ta) + at(r0 + 1, a0 + 1) * ta;
            return float(lo * (1 - tr) + hi * tr);
        }
        int32_t heightCm(int64_t x, int64_t z) const {
            const double xm = double(x) * 0.01, zm = double(z) * 0.01, r = std::hypot(xm, zm);
            double a = std::atan2(zm, xm); if(a < 0) a += 2 * std::numbers::pi;
            const double far = double(terraweave::alpineHeightCm(terrain, peaks, x, z)) * 0.01;
            if(rings < 2) return int32_t(std::llround(far * 100.0));
            const double own = ownedRadiusM();
            if(r <= own) return int32_t(std::llround(double(polar(r, a)) * 100.0));
            double s = std::clamp((r - own) / std::max(1.0, double(blendM)), 0.0, 1.0); s = s * s * (3 - 2 * s);
            return int32_t(std::llround((double(polar(own, a)) * (1 - s) + far * s) * 100.0));
        }
    };

    // The tiles' material: one compiled Shader Graph and its decoded textures on a tiny model (one triangle, never
    // drawn) that uploads them once; every tile borrows its GPU textures (as makeEarthworksTerrainModel does with
    // an authored material source).
    static std::unique_ptr<render::Model> loadGround(const std::string& path, const std::function<bool(const std::string&, std::string&)>& read) {
        std::string bytes;
        if(!read(path, bytes)) throw std::runtime_error("terra: cannot read ground graph " + path);
        auto program = std::make_shared<render::graph::Program>(render::graph::compile(Json::parse(bytes), "material"));
        auto m = std::make_unique<render::Model>();
        m->path = "terraweave/terra-ground-material";
        render::Material mat;
        mat.name = "TerraGround"; mat.baseColor = {1, 1, 1, 1}; mat.roughness = 0.93f; mat.metallic = 0.0f;
        mat.shaderGraph = program;
        for(size_t i = 0; i < program->textures.size(); ++i) {
            std::string data; render::Image image; image.name = program->textures[i];
            if(!read(image.name, data) || !render::decodeImage(data, image)) throw std::runtime_error("terra: cannot read ground texture " + image.name);
            mat.graphTextures[i] = int(m->images.size());
            m->images.push_back(std::move(image));
        }
        m->materials.push_back(std::move(mat));
        for(int k = 0; k < 3; ++k) { render::ModelVertex v; v.pos = {float(k == 1), 0, float(k == 2)}; v.nrm = {0, 1, 0}; m->vertices.push_back(v); }
        m->indices = {0, 2, 1};
        render::Primitive prim; prim.material = 0; prim.indexCount = 3; prim.vertexCount = 3;
        render::MeshDef mesh; mesh.name = "TerraGround material"; mesh.primitives.push_back(prim);
        m->meshes.push_back(std::move(mesh));
        render::Node node; node.name = "TerraGround material"; node.mesh = 0; m->nodes.push_back(std::move(node));
        m->finalize();
        return m;
    }
    void borrowGround(render::Model& tile) const {
        tile.materials[0] = groundSource->materials[0];
        tile.images.clear();
        for(const auto& img : groundSource->images) {
            auto copy = img;
            copy.borrowedTexture = true; copy.textureCache.reset(); copy.rgba.clear(); copy.sharedRgba.reset(); copy.compressed.reset();
            tile.images.push_back(std::move(copy));
        }
    }

    // Worker: one engine terrain patch per cell of the square around the origin. Inside the authored ground the
    // patch sinks below the authored mesh (which owns those metres) and rises to it at the rim; vertex colours
    // from height and slope (meadow, forest floor, rock on steep faces, snow on the high range).
    static std::vector<Tile> bakeTiles(const Land& land, int cellM, int res, int extentM) {
        const double own = land.ownedRadiusM();
        const auto ground = [&land, own](int64_t x, int64_t z) {
            const double r = std::hypot(double(x), double(z)) * 0.01;
            const double sink = own > 0 ? 600.0 * (1.0 - std::clamp((r - (own - 6.0)) / 6.0, 0.0, 1.0)) : 0.0;
            return land.heightCm(x, z) - int32_t(sink);
        };
        const int n = extentM / cellM;
        std::vector<std::pair<int, int>> cells;
        for(int cz = -n; cz < n; ++cz) for(int cx = -n; cx < n; ++cx) cells.push_back({cx, cz});
        std::sort(cells.begin(), cells.end(), [](auto a, auto b) {   // nearest first: they upload first
            return std::hypot(a.first + 0.5, a.second + 0.5) < std::hypot(b.first + 0.5, b.second + 0.5); });
        std::vector<Tile> out(cells.size());
        std::atomic<size_t> next{0};
        auto work = [&] {
            terraweave::EarthworksLayer earth(50, ground);   // per worker: the layer caches edits, none here
            for(size_t k; (k = next.fetch_add(1)) < cells.size();) {
                const auto [cx, cz] = cells[k];
                const auto patch = terraweave::bakeEarthworksTerrainPatch(earth, {cx, 0, cz}, cellM, uint32_t(res));
                auto model = terraweave::makeEarthworksTerrainModel(patch, nullptr, 1.0f / 8.0f);
                if(!model) continue;
                weld(*model, double(cellM) / (res - 1), uint32_t(res));
                model->path = "terraweave/terra-ground";
                model->materials[0].name = "TerraGround";
                model->materials[0].baseColor = {1, 1, 1, 1};
                model->materials[0].roughness = 0.92f;
                const int64_t ox = int64_t(cx) * cellM * 100, oz = int64_t(cz) * cellM * 100;
                for(auto& v : model->vertices) {
                    const int64_t wx = ox + int64_t(std::llround(v.pos.x * 100)), wz = oz + int64_t(std::llround(v.pos.z * 100));
                    const float dx = float(ground(wx + 200, wz) - ground(wx - 200, wz)) * 0.0025f;
                    const float dz = float(ground(wx, wz + 200) - ground(wx, wz - 200)) * 0.0025f;
                    v.nrm = render::normalize(render::float3{-dx, 1, -dz});
                    v.color = groundColour(v.pos.y, std::sqrt(dx * dx + dz * dz), wx, wz);
                }
                render::generateTangents(model->vertices, model->indices, 0, uint32_t(model->indices.size()));
                terraweave::appendTerrainPatchLods(*model, patch);
                out[k].model = std::move(model);
                out[k].world = render::mat4::translate({float(cx * cellM), 0.0f, float(cz * cellM)});
            }
        };
        std::vector<std::thread> pool;
        for(unsigned i = 1; i < std::max(2u, std::min(8u, std::thread::hardware_concurrency())); ++i) pool.emplace_back(work);
        work();
        for(auto& t : pool) t.join();
        out.erase(std::remove_if(out.begin(), out.end(), [](const Tile& t) { return !t.model; }), out.end());
        return out;
    }
    static Field bakeField(const Land& land, int extentM, const std::vector<terraweave::RectCm>& clear, float canopy, float reach) {
        Field f; f.size = 2048; f.half = float(extentM);
        const float step = 2 * f.half / f.size;
        std::vector<float> h(size_t(f.size) * f.size);
        auto hash = [](int64_t a, int64_t b) { uint64_t x = uint64_t(a) * 0x9E3779B97F4A7C15ULL ^ uint64_t(b) * 0xC2B2AE3D27D4EB4FULL;
                                               x ^= x >> 29; x *= 0xBF58476D1CE4E5B9ULL; x ^= x >> 32; return float(x & 0xffff) / 65535.0f; };
        std::atomic<int> row{0};
        auto work = [&] {
            for(int j; (j = row.fetch_add(1)) < f.size;)
                for(int i = 0; i < f.size; ++i) {
                    const float x = -f.half + (i + 0.5f) * step, z = -f.half + (j + 0.5f) * step;
                    const int64_t xc = int64_t(x * 100), zc = int64_t(z * 100);
                    const float g = float(land.heightCm(xc, zc)) * 0.01f;
                    float c = 0;
                    const float r = std::hypot(x, z);
                    bool open = r > reach;
                    for(const auto& e : clear) if(xc >= e.minX && xc < e.maxX && zc >= e.minZ && zc < e.maxZ) open = true;
                    if(!open && g < 600.0f) {   // forest below the tree line: an uneven crown surface
                        const float dx = float(land.heightCm(xc + 300, zc) - land.heightCm(xc - 300, zc)) / 600.0f;
                        const float dz = float(land.heightCm(xc, zc + 300) - land.heightCm(xc, zc - 300)) / 600.0f;
                        if(std::sqrt(dx * dx + dz * dz) < 0.7f)
                            c = canopy * (0.55f + 0.45f * hash(xc / 500, zc / 500)) * std::clamp((reach - r) / 40.0f, 0.0f, 1.0f);
                    }
                    h[size_t(j) * f.size + i] = g + c;
                }
        };
        std::vector<std::thread> pool;
        for(unsigned k = 1; k < std::max(2u, std::min(8u, std::thread::hardware_concurrency())); ++k) pool.emplace_back(work);
        work();
        for(auto& t : pool) t.join();
        f.hmin = *std::min_element(h.begin(), h.end()) - 1.0f;
        f.hrange = *std::max_element(h.begin(), h.end()) - f.hmin + 1.0f;
        f.rgba.resize(h.size() * 4);
        for(size_t k = 0; k < h.size(); ++k) {
            const uint32_t q = uint32_t(std::clamp((h[k] - f.hmin) / f.hrange, 0.0f, 1.0f) * 65535.0f + 0.5f);
            f.rgba[k * 4] = uint8_t(q >> 8); f.rgba[k * 4 + 1] = uint8_t(q & 255); f.rgba[k * 4 + 2] = 0; f.rgba[k * 4 + 3] = 255;
        }
        return f;
    }
    // makeEarthworksTerrainModel emits three vertices per triangle (the collision triangles); share one vertex per
    // grid point (16.6k instead of 98k for a 129 patch). appendTerrainPatchLods maps vertices to the same grid.
    static void weld(render::Model& m, double step, uint32_t res) {
        std::vector<uint32_t> map(size_t(res) * res, UINT32_MAX);
        std::vector<render::ModelVertex> verts;
        verts.reserve(map.size());
        for(auto& i : m.indices) {
            const auto& v = m.vertices[i];
            const auto gx = uint32_t(std::llround(v.pos.x / step)), gz = uint32_t(std::llround(v.pos.z / step));
            auto& slot = map[size_t(std::min(gz, res - 1)) * res + std::min(gx, res - 1)];
            if(slot == UINT32_MAX) { slot = uint32_t(verts.size()); verts.push_back(v); }
            i = slot;
        }
        m.vertices = std::move(verts);
        auto& prim = m.meshes[0].primitives[0];
        prim.firstVertex = 0; prim.vertexCount = uint32_t(m.vertices.size());
    }
    // Vertex colour of the ground: layer weights for the "material" graph (R granite, G snow, B forest floor,
    // A macro tint); without a graph the same weights shade a plain colour ramp.
    static uint32_t groundColour(float y, float slope, int64_t x, int64_t z) {
        auto hash = [](int64_t a, int64_t b) { uint64_t h = uint64_t(a) * 0x9E3779B97F4A7C15ULL ^ uint64_t(b) * 0xC2B2AE3D27D4EB4FULL;
                                               h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 32; return float(h & 0xffff) / 65535.0f; };
        auto smooth = [](float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); };
        const float n1 = hash(x / 900, z / 900), n2 = hash(x / 140, z / 140), n3 = hash(x / 35, z / 35);
        const float rock = std::clamp(smooth(0.42f, 0.8f, slope + 0.12f * (n2 - 0.5f)) + 0.6f * smooth(640.0f, 900.0f, y + 60.0f * (n1 - 0.5f)), 0.0f, 1.0f);
        const float snow = smooth(720.0f, 840.0f, y + 70.0f * (n2 - 0.5f)) * (1.0f - smooth(0.85f, 1.25f, slope));
        const float forest = smooth(25.0f, 110.0f, y + 40.0f * (n1 - 0.5f)) * (1.0f - smooth(560.0f, 700.0f, y)) * (0.6f + 0.4f * n2);
        const float macro = std::clamp(0.35f + 0.4f * n1 + 0.2f * n2 + 0.1f * n3, 0.0f, 1.0f);
        auto b = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return b(rock) | (b(snow) << 8) | (b(forest) << 16) | (b(macro) << 24);
    }
};

}  // namespace aiverse::bench
#endif
