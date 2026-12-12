// Content streaming for renderbench recipes ("streaming" in scene.json): presentation only.
//
// Reuses the engine owners:
//   scene::SceneResourceBackend  — async prepare on workers, publish at the owner barrier, retire on unpin
//   scene::SceneStreamingCells   — distance / portal residency with hysteresis, dwell and velocity lookahead
//   render::loadModel / uploadModel / releaseModel, render::GeometryScene::loadPrepared (STRATA sources
//   decoded off-thread), GPU fences (Device::gpuSubmissionFence / gpuCompletedFence) for safe release.
// The bench only maps recipe models / the recipe geometryScene to cells and draws what is resident.
//
// Recipe:
//   "streaming": {"enabled": true, "lookaheadSeconds": 1.5, "publishPerFrame": 1, "cells": [
//      {"id": "hall-1", "bounds": {"min": [x,y,z], "max": [x,y,z]},
//       "portal": {"point": [x,y,z], "normal": [x,y,z]},            optional: seen only through this opening
//       "prefetchDistance": 24, "unloadDistance": 32, "minResidentSeconds": 3,
//       "models": ["<id of an entry in models>"], "geometryScene": false,   true: the recipe geometryScene
//       "releaseDelaySeconds": 4}],                  release condition held this long first (time hysteresis)
//    "uploadBudgetMB": 8, "ownerBudgetMs": 2, "workers": 0}           per-frame owner work, 0 workers = auto
//
// Owner thread per frame (BenchStreaming::update): cell decisions, at most `publishPerFrame` publishes
// (a model publish is a pointer move; a geometryScene part is one STRATA source's GPU upload), then
// sliced texture uploads of published models within uploadBudgetMB / ownerBudgetMs
// (render::ModelUploadSlices), then the final buffer upload and pipeline warm-up
// (Renderer3D::warmModelPipelinesChecked, asynchronous shader jobs) before the cell is drawn.
// Workers: glTF read + decode, prepareModelUpload (LOD generation, batches), STRATA cooked read or
// cluster build. Releases wait for the GPU fence of their last frame; no idle barrier while fences work.
// Streamed models are static (no lights/animation/material overrides). "bake": true (or "collide": true) makes
// StreamedStaticGeometry.h read the model's CPU geometry once at start for the baked shadows / GI and the walk
// collision; drawing still follows the cell. "bake": false: drawn only.
// AIVERSE_STREAMING=off loads everything at start (A/B). Key G (walk): state beacons over each cell's
// door (grey unloaded, amber loading, green resident, red failed), window title and a stderr table.
#pragma once
#include "engine/scene/SceneStreamingCells.h"
#include "engine/render/GeometryScene.h"
#include "engine/render/StrataModelAdapter.h"
#include "engine/render/ModelResidentEstimate.h"
#include "engine/render/Renderer3D.h"
#include "engine/platform/Platform.h"
#include "engine/data/Json.h"
#include "engine/render/ModelUploadSlices.h"
#include "FrameStalls.h"
#include "ModelInstances.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace aiverse::bench {

struct BenchStreaming {
    using Clock = std::chrono::steady_clock;
    struct Source {                       // immutable, shared with workers
        std::string path, textureRoot;
        bool geometry = false;
        std::vector<std::string> geometryFiles;
        std::shared_ptr<const Json> geometryJson;   // this resource's (part of the) geometry scene
    };
    struct Prepared {                     // worker -> owner payload
        std::unique_ptr<render::Model> model;
        std::map<std::string, std::unique_ptr<render::Model>> sources;
        std::shared_ptr<render::strata::SceneStaging> strata;   // cooked read / cluster build, done on the worker
        double prepareMs = 0, strataStageMs = 0;
    };
    struct Content {
        std::string key, cell, id, path;
        render::mat4 transform;
        std::vector<render::mat4> nodeWorld;    // per-node override set by onModelPublished (switch rockers), empty: bind pose
        DetailGrid detailGrid;
        std::vector<ModelInstance> instances;   // entry "instances" (ModelInstances.h)
        bool geometry = false;
        uint64_t estimate = 0, bytes = 0, triangles = 0;
        double prepareMs = 0, publishMs = 0, uploadMs = 0, warmMs = 0;
        // Model path after publish: sliced texture upload -> uploadModel -> pipeline warm-up -> drawn.
        enum class Stage : uint8_t { None, Uploading, Warming, Complete } stage = Stage::None;
        render::ModelUploadSlices slices;
        uint32_t uploadFrames = 0, warmFrames = 0;
        double warmStartedAt = 0;
        bool hooked = false;                    // onModelPublished ran (onModelRetired is due on release)
        Json strata;                            // geometryScene: STRATA cook / load breakdown of the last publish
        std::shared_ptr<const Json> geometryJson;
        std::unique_ptr<render::Model> model;
        std::unique_ptr<render::GeometryScene> scene;
    };
    struct Retired {
        std::string key;
        std::unique_ptr<render::Model> model;
        std::unique_ptr<render::GeometryScene> scene;
        uint64_t fence = 0, bytes = 0;
        bool started = false;
        int polls = 0;
    };
    struct CellReport { uint64_t exposedWalk = 0, exposedFly = 0, peakBytes = 0; };

    bool enabled = false, overlay = false, flying = false;
    std::string root;
    std::map<std::string, Content> content;            // by resource key
    std::vector<Retired> retired;
    std::set<std::string> streamedModelIds;
    bool streamsGeometryScene = false;
    Json geometryJson;
    std::shared_ptr<const std::map<std::string, Source>> sources;
    std::map<std::string, CellReport> cellReports;
    Json events = Json::array();
    float lookahead = 1.5f;
    size_t publishPerFrame = 1;
    uint64_t uploadBudgetBytes = uint64_t(8) << 20;     // sliced texture bytes per frame
    double ownerBudgetMs = 2.0;                         // owner streaming work after which no new step starts this frame
    FrameStalls* stalls = nullptr;                      // host profiler (FrameStalls.h), optional
    // CPU hook on the prepare worker, after a streamed model is read and before its upload is prepared.
    std::shared_ptr<std::function<void(render::Model&)>> beforeUpload = std::make_shared<std::function<void(render::Model&)>>();
    // Texture budget (ModelTextureBudget.h) on the prepare worker, after beforeUpload; the ledger is thread-safe.
    std::shared_ptr<std::function<void(render::Model&, const std::string&)>> textureBudget = std::make_shared<std::function<void(render::Model&, const std::string&)>>();
    uint64_t warmFallbacks = 0, slicedFrames = 0, releaseHoldsGpu = 0;
    uint64_t residentBytes = 0, peakBytes = 0, freedBytes = 0, eagerBytes = 0, fallbackIdleWaits = 0;
    double maxPublishMs = 0, maxOwnerStepMs = 0;
    uint64_t ownerStepsOver16Ms = 0, ownerSteps = 0;
    Clock::time_point start = Clock::now(), lastUpdate{};
    render::float3 lastEye{0, 0, 0}, velocity{0, 0, 0};
    gfx::Device* device = nullptr;
    render::Renderer3D* renderer = nullptr;
    std::unique_ptr<render::Model> beacons[4];
    std::string lastTitle;
    double lastTitleAt = -1;
    scene::SceneStreamingCells cells;
    // Host hooks for streamed models (owner thread): after a model is uploaded and before it is
    // drawn, and when it is released (still alive, no longer drawn). Walk light switches use them.
    std::function<void(Content&)> onModelPublished;
    std::function<void(Content&)> onModelRetired;
    // Last member: its destructor may retire published keys through hooks that use the members above.
    // Workers: one std::async per resource being prepared (a hall's glTF, one STRATA source); up to
    // half the hardware threads (2..8) run at once. configure() may lower / raise it ("workers").
    static size_t defaultWorkers() {
        const unsigned hw = std::thread::hardware_concurrency();
        return std::clamp<size_t>(hw ? hw / 2 : 2, 2, 8);
    }
    scene::SceneResourceBackend backend{{.stagingBytes = sizeof(size_t)>4?size_t(uint64_t(4)<<30):size_t(256)<<20,
        .residentBytes = sizeof(size_t)>4?size_t(uint64_t(8)<<30):size_t(768)<<20,
                                         .maxConcurrent = defaultWorkers(), .maxEntries = 1024}};

    static render::float3 v3(const Json& j, const char* what) {
        if(!j.isArray() || j.size() != 3) throw std::runtime_error(std::string("streaming: ") + what + " needs [x, y, z]");
        return {float(j[0].toDouble()), float(j[1].toDouble()), float(j[2].toDouble())};
    }
    static scene::StreamingVec3 sv(render::float3 v) { return {v.x, v.y, v.z}; }
    double now() const { return std::chrono::duration<double>(Clock::now() - start).count(); }

    // Content reads on workers: plain files under the recipe folder (platform::readContentFile is a
    // main-thread API: hosted view, packs).
    static render::FileReader reader(std::string root, std::string textureRoot = {}) {
        return [root = std::move(root), textureRoot = std::move(textureRoot)](const std::string& file, std::string& out) {
            auto read = [&](const std::filesystem::path& p) {
                std::ifstream in(p, std::ios::binary);
                if(!in) return false;
                out.assign(std::istreambuf_iterator<char>(in), {});
                return bool(in) || in.eof();
            };
            const std::filesystem::path path(file);
            if(path.is_absolute() ? read(path) : read(std::filesystem::path(root) / path)) return true;
            return !textureRoot.empty() && read(std::filesystem::path(root) / textureRoot / path.filename());
        };
    }
    // Conservative size of a glTF on disk: json + buffers + decoded images (PNG: w*h*4 with mips).
    static uint64_t estimateGltf(const std::string& root, const std::string& path) {
        namespace fs = std::filesystem;
        const fs::path file = fs::path(root) / path;
        std::error_code ec;
        uint64_t total = fs::file_size(file, ec);
        if(ec) return 0;
        if(file.extension() != ".gltf") return total * 2;
        std::string text;
        if(!reader(root)(path, text)) return total;
        Json g;
        try { g = Json::parse(text); } catch(...) { return total; }
        const auto dir = fs::path(path).parent_path();
        for(const auto& b : g["buffers"].items()) {
            const auto uri = b.getStr("uri");
            if(!uri.empty() && uri.rfind("data:", 0) != 0) total += fs::file_size(fs::path(root) / dir / uri, ec);
        }
        for(const auto& image : g["images"].items()) {
            const auto uri = image.getStr("uri");
            if(uri.empty() || uri.rfind("data:", 0) == 0) continue;
            const fs::path p = fs::path(root) / dir / uri;
            std::ifstream in(p, std::ios::binary);
            unsigned char h[24]{};
            if(in.read(reinterpret_cast<char*>(h), 24) && h[1] == 'P' && h[2] == 'N' && h[3] == 'G') {
                const uint64_t w = (uint64_t(h[16]) << 24) | (h[17] << 16) | (h[18] << 8) | h[19];
                const uint64_t hh = (uint64_t(h[20]) << 24) | (h[21] << 16) | (h[22] << 8) | h[23];
                total += w * hh * 4 * 4 / 3;
            } else total += fs::file_size(p, ec) * 8;
        }
        return total;
    }

    // Before SceneAssets::load: claim the streamed models / geometryScene. Returns false when off.
    bool configure(const Json& config, const std::string& contentRoot) {
        const auto& s = config["streaming"];
        const char* env = std::getenv("AIVERSE_STREAMING");
        if(!s.isObject() || !s.getBool("enabled", true) || (env && (std::string(env) == "off" || std::string(env) == "0")))
            return false;
        root = contentRoot;
        lookahead = float(s["lookaheadSeconds"].toDouble(1.5));
        const double perFrame = s["publishPerFrame"].toDouble(1);
        if(!std::isfinite(lookahead) || lookahead < 0 || lookahead > 10 || perFrame < 1 || perFrame > 64)
            throw std::runtime_error("streaming: lookaheadSeconds 0..10, publishPerFrame 1..64");
        publishPerFrame = size_t(perFrame);
        const double uploadMB = s["uploadBudgetMB"].toDouble(8), ownerMs = s["ownerBudgetMs"].toDouble(2);
        if(!(uploadMB >= 0.25 && uploadMB <= 1024) || !(ownerMs >= 0.1 && ownerMs <= 100))
            throw std::runtime_error("streaming: uploadBudgetMB 0.25..1024, ownerBudgetMs 0.1..100");
        uploadBudgetBytes = uint64_t(uploadMB * 1048576.0);
        ownerBudgetMs = ownerMs;
        if(const double w = s["workers"].toDouble(0); w != 0) {
            if(!(w >= 1 && w <= 32)) throw std::runtime_error("streaming: workers 1..32 (0 = auto)");
            backend.setMaxConcurrent(size_t(w));
        }
        std::map<std::string, const Json*> models;
        for(const auto& m : config["models"].items()) if(m.has("id")) models[m.getStr("id")] = &m;
        auto table = std::make_shared<std::map<std::string, Source>>();
        scene::SceneResourceHooks hooks;
        for(const auto& c : s["cells"].items()) {
            scene::StreamingCellDesc d;
            d.id = c.getStr("id");
            d.boundsMin = sv(v3(c["bounds"]["min"], "bounds.min"));
            d.boundsMax = sv(v3(c["bounds"]["max"], "bounds.max"));
            d.prefetchDistance = float(c["prefetchDistance"].toDouble(24));
            d.unloadDistance = float(c["unloadDistance"].toDouble(32));
            d.minResidentSeconds = float(c["minResidentSeconds"].toDouble(3));
            d.releaseDelaySeconds = float(c["releaseDelaySeconds"].toDouble(4));   // bench default: no release on a brief crossing
            if(c.has("portal")) {
                d.portal.enabled = true;
                d.portal.point = sv(v3(c["portal"]["point"], "portal.point"));
                d.portal.normal = sv(v3(c["portal"]["normal"], "portal.normal"));
                d.portal.enterMargin = float(c["portal"]["enterMargin"].toDouble(0.5));
                d.portal.exitMargin = float(c["portal"]["exitMargin"].toDouble(1.5));
                d.portal.releaseBehind = c["portal"].getBool("releaseBehind", true);
            }
            for(const auto& idJson : c["models"].items()) {
                const auto id = idJson.str();
                const auto it = models.find(id);
                if(it == models.end()) throw std::runtime_error("streaming cell " + d.id + ": no model with id " + id);
                const Json& e = *it->second;
                for(const char* banned : {"lights", "animation", "materials", "materialGraphs", "meshOcclusion"})
                    if(e.has(banned)) throw std::runtime_error("streaming: model " + id + " cannot stream with '" + banned + "'");
                if(!streamedModelIds.insert(id).second) throw std::runtime_error("streaming: model " + id + " is in two cells");
                Content item;
                item.key = "model/" + id; item.cell = d.id; item.id = id; item.path = e.getStr("path");
                const render::float3 scale = e["scale"].isArray() ? v3(e["scale"], "scale")
                    : render::float3{float(e["scale"].toDouble(1)), float(e["scale"].toDouble(1)), float(e["scale"].toDouble(1))};
                item.transform = render::mat4::translate(e.has("translation") ? v3(e["translation"], "translation") : render::float3{}) * render::mat4::scale(scale);
                item.instances = parseModelInstances(e, scale);
                item.detailGrid.read(e);
                item.estimate = estimateGltf(root, e.getStr("path"));
                (*table)[item.key] = Source{e.getStr("path"), e.getStr("textureRoot"), false, {}, {}};
                d.resources.push_back(item.key);
                content[item.key] = std::move(item);
            }
            if(c.getBool("geometryScene", false)) {
                if(streamsGeometryScene || !config.has("geometryScene")) throw std::runtime_error("streaming: geometryScene needs one cell and a recipe geometryScene");
                std::string text;
                if(!reader(root)(config.getStr("geometryScene"), text)) throw std::runtime_error("streaming: cannot read geometryScene");
                geometryJson = Json::parse(text);
                render::GeometryScene::validate(geometryJson);
                // One streamed resource per source model ("geometryPerSource", default on without HLOD):
                // each publish is one source's GPU upload, so publishPerFrame bounds the owner-thread
                // work per frame to one source instead of the whole scene (~1.4 M triangles in the
                // museum). The cell is drawn once every part is resident (draw()).
                std::set<std::string> files;
                for(const auto& i : geometryJson["instances"].items()) files.insert(i.getStr("model"));
                const bool perSource = s.getBool("geometryPerSource", true) && !geometryJson["hlod"].getBool("enabled") && files.size() > 1;
                std::vector<std::vector<std::string>> parts;
                if(perSource) for(const auto& f : files) parts.push_back({f});
                else parts.push_back({files.begin(), files.end()});
                for(const auto& part : parts) {
                    Json sub = geometryJson;
                    if(perSource) {
                        Json instances = Json::array();
                        for(const auto& i : geometryJson["instances"].items()) if(i.getStr("model") == part[0]) instances.push(i);
                        sub.set("instances", instances);
                    }
                    Source src; src.geometry = true; src.geometryFiles = part;
                    src.geometryJson = std::make_shared<const Json>(std::move(sub));
                    Content item; item.cell = d.id; item.geometry = true; item.geometryJson = src.geometryJson;
                    item.key = perSource ? "geometry/" + d.id + "/" + part[0] : "geometry/" + d.id;
                    item.id = perSource ? part[0] : config.getStr("geometryScene");
                    for(const auto& f : part) item.estimate += estimateGltf(root, f);
                    (*table)[item.key] = std::move(src);
                    d.resources.push_back(item.key);
                    content[item.key] = std::move(item);
                }
                streamsGeometryScene = true;
            }
            std::string error;
            if(!cells.add(d, &error)) throw std::runtime_error(error);
            cellReports[d.id] = {};
        }
        sources = table;
        // AIVERSE_STRATA_COOK_REFRESH=1: a source whose cook is missing or stale is built once and its
        // cook rewritten into the scene's strata.cooked folder, so the next run reads it.
        std::string cookWrite;
        if(const char* refresh = std::getenv("AIVERSE_STRATA_COOK_REFRESH"); refresh && std::string(refresh) == "1" &&
           !geometryJson["strata"].getStr("cooked").empty())
            cookWrite = (std::filesystem::path(root) / geometryJson["strata"].getStr("cooked")).string();
        hooks.prepare = [table, r = root, cookWrite, before = beforeUpload, budget = textureBudget](const std::string& key, std::string& error) -> scene::ScenePreparedResource {
            const auto t0 = Clock::now();
            const auto it = table->find(key);
            if(it == table->end()) { error = "unknown streamed resource " + key; return {}; }
            auto out = std::make_shared<Prepared>();
            if(!it->second.geometry) {
                out->model = render::loadModel(it->second.path, reader(r, it->second.textureRoot));
                if(out->model && before && *before) (*before)(*out->model);   // e.g. streamed VT base colours -> small fallbacks
                if(out->model && budget && *budget) (*budget)(*out->model, it->second.path);
                render::prepareModelUpload(*out->model);       // CPU half of uploadModel, off the owner thread
            } else
                {
                    const Json* geometry = it->second.geometryJson.get();
                    for(const auto& f : it->second.geometryFiles) {
                        auto m = render::loadModel(f, reader(r));
                        render::GeometryScene::prepareStrataSourceOffThread(*geometry, f, *m);
                        out->sources[f] = std::move(m);
                    }
                    // STRATA cooked read (or the build when the cook is missing / stale) here, not in publish.
                    const auto s0 = Clock::now();
                    out->strata = render::GeometryScene::stageStrataSourcesOffThread(*geometry, out->sources, reader(r), cookWrite);
                    out->strataStageMs = std::chrono::duration<double, std::milli>(Clock::now() - s0).count();
                }
            out->prepareMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            return out;
        };
        hooks.publish = [this](const std::string& key, const scene::ScenePreparedResource& payload, std::string& error) {
            return publish(key, payload, error);
        };
        hooks.retire = [this](const std::string& key) { retire(key); };
        if(!backend.registerKind(scene::SceneResourceKind::Render, hooks)) throw std::runtime_error("streaming: backend hooks rejected");
        for(auto& [key, item] : content) {
            const size_t bytes = size_t(std::min<uint64_t>(item.estimate, size_t(2) << 30));
            if(!backend.define(key, {scene::SceneResourceKind::Render, bytes, bytes, bytes}))
                throw std::runtime_error("streaming: cannot define " + key);
            eagerBytes += item.estimate;
        }
        enabled = !content.empty();
        std::fprintf(stderr, "streaming: %zu cells, %zu streamed resources (~%.1f MB if all resident)\n",
                     cells.cells().size(), content.size(), double(eagerBytes) / 1048576.0);
        return enabled;
    }
    // The recipe without the streamed models (SceneAssets loads the rest at start).
    Json residentConfig(const Json& config) const {
        if(!enabled) return config;
        Json copy = config, models = Json::array();
        for(const auto& m : config["models"].items()) if(!streamedModelIds.count(m.getStr("id"))) models.push(m);
        copy.set("models", models);
        return copy;
    }

    // Per-instance GeometryScene report (LodExhibit) for a streamed geometryScene, applied on publish.
    bool instanceFrameReport = false;
    std::vector<const render::GeometryScene*> residentGeometryScenes() const {
        std::vector<const render::GeometryScene*> out;
        for(const auto& [key, item] : content) if(item.scene) out.push_back(item.scene.get());
        return out;
    }
    // STRATA load breakdown of a geometry scene: per source cooked loaded / missing / stale (+ reason,
    // the cooked path that was looked up), the worker staging time and the owner-thread phases.
    static Json strataLoadReport(const render::GeometryScene& scene, double workerStageMs) {
        const auto& st = scene.stats();
        Json j = Json::object();
        uint32_t built = 0;
        Json sources = Json::array();
        for(const auto& r : scene.strataCookRecords()) {
            Json e = Json::object();
            e.set("source", Json::string(r.key));
            e.set("status", Json::string(render::strata::cookStatusName(r.status)));
            e.set("file", Json::string(r.file));
            if(!r.reason.empty()) e.set("reason", Json::string(r.reason));
            e.set("written", Json::fromBool(r.written));
            if(!r.writeError.empty()) e.set("writeError", Json::string(r.writeError));
            e.set("readMs", Json::number(double(r.readMs), 3));
            e.set("buildMs", Json::number(double(r.buildMs), 3));
            if(r.previousBuildMs > 0) e.set("previousBuildMs", Json::number(double(r.previousBuildMs), 3));
            e.set("bytes", Json::number(int64_t(r.bytes)));
            e.set("triangles", Json::number(int64_t(r.triangles)));
            char sig[24]; std::snprintf(sig, sizeof sig, "%016llx", (unsigned long long)r.signature);
            e.set("signature", Json::string(sig));
            if(r.status != render::strata::CookRecord::Status::Loaded) ++built;
            sources.push(e);
        }
        j.set("sources", sources);
        j.set("loaded", Json::number(int64_t(st.strataCookedSources)));
        j.set("missing", Json::number(int64_t(st.strataCookMissingSources)));
        j.set("stale", Json::number(int64_t(st.strataCookStaleSources)));
        j.set("rejected", Json::number(int64_t(st.strataCookRejectedSources)));
        j.set("written", Json::number(int64_t(st.strataCookWrittenSources)));
        j.set("rebuilt", Json::number(int64_t(built)));
        j.set("prestaged", Json::number(int64_t(st.strataPrestagedSources)));
        j.set("cookedLoadMs", Json::number(double(st.strataCookedLoadMs), 3));
        j.set("buildMs", Json::number(double(st.strataBuildMs), 3));
        j.set("workerStageMs", Json::number(workerStageMs, 3));
        j.set("ownerStageMs", Json::number(double(st.strataStageMs), 3));
        j.set("sourceUploadMs", Json::number(double(st.strataSourceUploadMs), 3));
        j.set("portableStageMs", Json::number(double(st.strataPortableStageMs), 3));
        j.set("ownerLoadMs", Json::number(double(st.strataLoadMs), 3));
        return j;
    }
    // STRATA load reports of several parts (geometryPerSource): sources concatenated, counts and times summed.
    Json mergedStrata(const std::vector<std::string>& keys) const {
        Json out;
        for(const auto& key : keys) {
            const auto it = content.find(key);
            if(it == content.end() || !it->second.strata.isObject()) continue;
            const Json& j = it->second.strata;
            if(!out.isObject()) { out = j; out.set("parts", Json::number(int64_t(1))); out.set("maxPartOwnerLoadMs", j["ownerLoadMs"]); continue; }
            Json sources = out["sources"];
            for(const auto& e : j["sources"].items()) sources.push(e);
            out.set("sources", sources);
            for(const char* f : {"loaded", "missing", "stale", "rejected", "written", "rebuilt", "prestaged", "cookedLoadMs", "buildMs",
                                 "workerStageMs", "ownerStageMs", "sourceUploadMs", "portableStageMs", "ownerLoadMs"})
                out.set(f, Json::number(out[f].toDouble() + j[f].toDouble(), 3));
            out.set("maxPartOwnerLoadMs", Json::number(std::max(out["maxPartOwnerLoadMs"].toDouble(), j["ownerLoadMs"].toDouble()), 3));
            out.set("parts", Json::number(out["parts"].toDouble() + 1));
        }
        return out;
    }
    static void printStrataLoad(const std::string& cell, const Json& j) {
        for(const auto& e : j["sources"].items())
            std::fprintf(stderr, "streaming: %s STRATA %s: %s%s%s (read %.1f ms, build %.1f ms)%s\n", cell.c_str(),
                         e.getStr("source").c_str(), e.getStr("status").c_str(),
                         e.has("reason") ? ": " : "", e.has("reason") ? e.getStr("reason").c_str() : "",
                         e["readMs"].toDouble(), e["buildMs"].toDouble(), e["written"].boolean() ? ", cook written" : "");
        std::fprintf(stderr, "streaming: %s STRATA load: cooked %d loaded / %d missing / %d stale / %d rejected, %d rebuilt, %d written;"
                             " worker %.1f ms (cooked read %.1f ms, build %.1f ms), owner %.1f ms (staging %.1f ms, source upload %.1f ms,"
                             " STRATA GPU upload %.1f ms)\n", cell.c_str(),
                     int(j["loaded"].toDouble()), int(j["missing"].toDouble()), int(j["stale"].toDouble()), int(j["rejected"].toDouble()),
                     int(j["rebuilt"].toDouble()), int(j["written"].toDouble()), j["workerStageMs"].toDouble(),
                     j["cookedLoadMs"].toDouble(), j["buildMs"].toDouble(), j["ownerLoadMs"].toDouble(), j["ownerStageMs"].toDouble(),
                     j["sourceUploadMs"].toDouble(), j["portableStageMs"].toDouble());
    }
    bool publish(const std::string& key, const scene::ScenePreparedResource& payload, std::string& error) {
        auto it = content.find(key);
        auto prepared = std::static_pointer_cast<Prepared>(payload);
        if(it == content.end() || !prepared || !device) { error = "streaming: no owner for " + key; return false; }
        Content& item = it->second;
        const auto t0 = Clock::now();
        try {
            if(!item.geometry) {
                // Owner side of a model publish is a pointer move: its GPU upload runs in slices over the
                // next frames (pump), the warm-up after it; it is drawn once Complete.
                item.model = std::move(prepared->model);
                item.triangles = 0;
                for(const auto& n : item.model->nodes) if(n.mesh >= 0)
                    for(const auto& p : item.model->meshes[size_t(n.mesh)].primitives) item.triangles += p.indexCount / 3;
                item.stage = Content::Stage::Uploading;
                item.slices = {};
                item.uploadFrames = item.warmFrames = 0;
                item.uploadMs = item.warmMs = 0;
                item.hooked = false;
                item.nodeWorld.clear();
            } else {
                uint64_t bytes = 0, triangles = 0;
                for(const auto& [f, m] : prepared->sources) {
                    bytes += uint64_t(m->vertices.size()) * sizeof(render::ModelVertex) + uint64_t(m->indices.size()) * 4;
                    triangles += m->indices.size() / 3;
                    for(const auto& image : m->images) bytes += uint64_t(std::max(0, image.width)) * uint64_t(std::max(0, image.height)) * 4;
                }
                auto scene = std::make_unique<render::GeometryScene>();
                scene->setInstanceFrameReportEnabled(instanceFrameReport);
                scene->setStrataContentDirectory(root);   // strata.streaming.diskPages: <root>/<strata.cooked>
                scene->loadPrepared(*device, *item.geometryJson, std::move(prepared->sources), 16000000, reader(root), std::move(prepared->strata));
                const auto& st = scene->stats();
                item.strata = strataLoadReport(*scene, prepared->strataStageMs);
                printStrataLoad(item.cell, item.strata);
                item.bytes = bytes + st.strataPortableGpuIndexBytes + st.strataCompressedCpuIndexBytes;
                item.triangles = triangles;
                item.scene = std::move(scene);
                item.stage = Content::Stage::Complete;
            }
        } catch(const std::exception& e) {
            error = e.what();
            if(item.model && item.hooked && onModelRetired) onModelRetired(item);
            if(item.model) { render::releaseModel(*device, *item.model); }   // nothing of it was drawn yet
            item.model.reset(); item.scene.reset(); item.nodeWorld.clear(); item.stage = Content::Stage::None; return false;
        }
        item.prepareMs = prepared->prepareMs;
        item.publishMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        maxPublishMs = std::max(maxPublishMs, item.publishMs);
        residentBytes += item.bytes;
        peakBytes = std::max(peakBytes, residentBytes);
        if(stalls) {
            char note[320];
            if(item.geometry) {
                const Json& j = item.strata;
                std::snprintf(note, sizeof note, "%s: %.1f ms (staging %.1f, source upload %.1f, STRATA GPU upload %.1f)", key.c_str(),
                              item.publishMs, j["ownerStageMs"].toDouble(), j["sourceUploadMs"].toDouble(), j["portableStageMs"].toDouble());
            } else std::snprintf(note, sizeof note, "%s: %.2f ms (handed to sliced upload)", key.c_str(), item.publishMs);
            stalls->add("stream.publish", item.publishMs, note);
            std::snprintf(note, sizeof note, "%s prepared in %.1f ms on a worker (STRATA cooked read / build %.1f ms)", key.c_str(),
                          prepared->prepareMs, prepared->strataStageMs);
            stalls->note("stream.prepare", note);
        }
        return true;
    }
    // Sliced upload and warm-up of published models (owner thread, frame start). One model advances at a
    // time; `budgetMs` / `budgetBytes` bound the frame's share (at least one slice when anything is due).
    // Returns the owner milliseconds spent.
    double pump(double budgetMs, uint64_t budgetBytes) {
        if(!device) return 0;
        const auto t0 = Clock::now();
        auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); };
        bool sliced = false;
        for(auto& [key, item] : content) {
            if(item.geometry || !item.model || item.stage == Content::Stage::Complete || item.stage == Content::Stage::None) continue;
            if(sliced && elapsed() >= budgetMs) break;
            const auto s0 = Clock::now();
            if(item.stage == Content::Stage::Uploading) {
                ++item.uploadFrames;
                sliced = true;
                const uint64_t before = item.slices.uploadedBytes;
                if(item.slices.step(*device, *item.model, budgetBytes)) {
                    // Remaining images (cache, masked, VT) and the vertex/index buffers.
                    if(!render::uploadModel(*device, *item.model)) {
                        std::fprintf(stderr, "streaming: %s upload failed: %s (kept unloaded)\n", key.c_str(), device->lastError().c_str());
                        render::releaseModel(*device, *item.model);
                        item.model.reset(); item.stage = Content::Stage::None;
                        continue;
                    }
                    item.bytes = render::estimateModelResident(*item.model).knownBytes();
                    residentBytes += item.bytes;
                    peakBytes = std::max(peakBytes, residentBytes);
                    if(onModelPublished) { onModelPublished(item); item.hooked = true; }
                    item.stage = renderer ? Content::Stage::Warming : Content::Stage::Complete;
                }
                const double ms = std::chrono::duration<double, std::milli>(Clock::now() - s0).count();
                item.uploadMs += ms;
                if(stalls) {
                    char note[200];
                    std::snprintf(note, sizeof note, "%s slice %u: %.1f MB textures%s", key.c_str(), item.uploadFrames,
                                  double(item.slices.uploadedBytes - before) / 1048576.0, item.stage != Content::Stage::Uploading ? " + buffers" : "");
                    stalls->add("stream.upload", ms, note);
                }
                ++slicedFrames;
                if(elapsed() >= budgetMs) break;
                continue;
            }
            // Warming: shader programs compile as asynchronous device jobs (Metal: newLibraryWithSource,
            // Vulkan: glslang on a worker); variants for the HDR passes are built here, not at the first draw.
            if(++item.warmFrames == 1) item.warmStartedAt = now();
            if(renderer->hasPendingModelPipelineJobs()) (void)renderer->pollPendingModelPipelineJobs();
            const auto status = renderer->warmModelPipelinesChecked(*item.model);
            if(status != render::Renderer3D::PipelineWarmStatus::Pending || now() - item.warmStartedAt > 20) {
                if(status == render::Renderer3D::PipelineWarmStatus::Pending) ++warmFallbacks;   // drawn; the renderer builds the rest
                item.stage = Content::Stage::Complete;
            }
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - s0).count();
            item.warmMs += ms;
            if(stalls) stalls->add("stream.warm", ms, key);
            sliced = true;
        }
        return elapsed();
    }
    // Every streamed item of the cell is drawable (published, uploaded, warmed).
    bool cellComplete(const scene::StreamingCellStatus& c) const {
        if(c.state != scene::StreamingCellState::Resident) return false;
        for(const auto& key : c.desc.resources) {
            const auto it = content.find(key);
            if(it == content.end()) continue;
            const auto& item = it->second;
            if(item.geometry ? !item.scene : (!item.model || item.stage != Content::Stage::Complete)) return false;
        }
        return true;
    }
    bool cellComplete(const std::string& id) const { const auto* c = cells.find(id); return c && cellComplete(*c); }
    void retire(const std::string& key) {
        auto it = content.find(key);
        if(it == content.end()) return;
        Content& item = it->second;
        Retired r;
        r.key = key; r.bytes = item.bytes;
        if(item.model && item.hooked && onModelRetired) onModelRetired(item);
        item.hooked = false;
        item.stage = Content::Stage::None;
        item.nodeWorld.clear();
        if(renderer) {
            if(item.model) renderer->invalidateModelCachesFor(item.model.get());
            if(item.scene) item.scene->detachRenderer(*renderer);
        }
        r.model = std::move(item.model);
        r.scene = std::move(item.scene);
        // The content is no longer drawn from this frame on; this frame's fence covers every earlier use.
        r.fence = device ? device->gpuSubmissionFence() : 0;
        residentBytes -= std::min(residentBytes, item.bytes);
        item.bytes = 0;
        if(r.model || r.scene) retired.push_back(std::move(r));
    }
    // Free retired content once the GPU has finished every frame that drew it.
    void collect(gfx::Device& d, bool final = false) {
        const uint64_t completed = d.gpuCompletedFence();
        bool idle = false;
        for(auto it = retired.begin(); it != retired.end();) {
            Retired& r = *it;
            bool safe = r.fence && completed >= r.fence;
            // Idle barrier only without fences (backend) or at shutdown. A fence that has not passed
            // keeps the content alive (render-resources Stage 100: fail closed, never a frame-time wait).
            if(!safe && (!r.fence || final)) {
                if(!idle) { idle = d.waitForResourceIdle(); ++fallbackIdleWaits; }
                safe = idle || final;
            }
            if(!safe) {
                if(++r.polls == 600) { ++releaseHoldsGpu; std::fprintf(stderr, "streaming: %s still in use by the GPU after 600 frames (kept)\n", r.key.c_str()); }
                ++it; continue;
            }
            if(r.scene) {
                if(final || !r.fence) r.scene->shutdown(d);
                else {
                    if(!r.started) r.started = r.scene->deferredShutdownEligible() ? r.scene->beginDeferredShutdown(d)
                                                                                    : r.scene->beginDeferredShutdownAfterFence(d, r.fence);
                    if(!r.started) { r.scene->shutdown(d); }   // nothing deferred to wait for: the fence already passed
                    else if(!r.scene->pollDeferredShutdown(d)) { ++r.polls; ++it; continue; }
                }
                r.scene.reset();
            }
            if(r.model) { render::releaseModel(d, *r.model); r.model.reset(); }
            freedBytes += r.bytes;
            it = retired.erase(it);
        }
        for(auto& [key, item] : content) if(item.scene && item.scene->pendingGpuRetirements()) (void)item.scene->collectRetired(d);
    }

    // Frame start (inside the GPU frame, before any encoding): residency for the observer.
    void update(gfx::Device& d, render::Renderer3D& r, render::float3 eye, bool isFlying) {
        if(!enabled) return;
        device = &d; renderer = &r; flying = isFlying;
        {
            const auto c0 = Clock::now();
            collect(d);       // retired content whose GPU fence passed (a STRATA scene without deferred teardown idles here)
            if(stalls) stalls->add("stream.collect", std::chrono::duration<double, std::milli>(Clock::now() - c0).count());
        }
        const auto t = Clock::now();
        if(lastUpdate != Clock::time_point{}) {
            const float dt = std::chrono::duration<float>(t - lastUpdate).count();
            if(dt > 1e-4f && dt < 0.5f) {
                render::float3 v = (eye - lastEye) * (1.0f / dt);
                // Lookahead from real motion only: a camera turn moves the eye a little around the body
                // (and a teleport / spawn a lot); clamp to walking / flying speeds before smoothing.
                const float maxSpeed = isFlying ? 40.f : 9.f, speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                if(speed > maxSpeed * 3) v = {0, 0, 0};
                else if(speed > maxSpeed) v = v * (maxSpeed / speed);
                velocity = velocity * 0.8f + v * 0.2f;             // smoothed: ignore single-frame jumps
            }
        }
        lastUpdate = t; lastEye = eye;
        // Owner-thread streaming work of this frame: sliced uploads / warm-up of published models first,
        // then decisions and at most publishPerFrame publishes (none when the slices used the budget).
        const auto s0 = Clock::now();
        const double pumped = pump(ownerBudgetMs, uploadBudgetBytes);
        step(eye, pumped >= ownerBudgetMs ? 0 : publishPerFrame);
        const double stepMs = std::chrono::duration<double, std::milli>(Clock::now() - s0).count();
        maxOwnerStepMs = std::max(maxOwnerStepMs, stepMs);
        if(stepMs > 16.0) ++ownerStepsOver16Ms;
        ++ownerSteps;
    }
    void step(render::float3 eye, size_t publishOps) {
        scene::StreamingObserver o;
        o.position = sv(eye); o.velocity = sv(velocity); o.lookaheadSeconds = lookahead;
        const scene::StreamingObserver observers[1] = {o};
        const auto d0 = Clock::now();
        cells.update(backend, observers, now());
        backend.poll(2);
        if(stalls) stalls->add("stream.decide", std::chrono::duration<double, std::milli>(Clock::now() - d0).count());
        backend.publish(publishOps, size_t(-1));     // publish hooks add their own stream.publish scopes
        const auto r0 = Clock::now();
        cells.update(backend, observers, now());     // a release retires (retire hook) here
        drainEvents(eye);
        if(stalls) stalls->add("stream.release", std::chrono::duration<double, std::milli>(Clock::now() - r0).count());
        for(const auto& c : cells.cells()) {
            uint64_t bytes = 0;
            for(const auto& key : c.desc.resources) bytes += content[key].bytes;
            auto& rep = cellReports[c.desc.id];
            rep.peakBytes = std::max(rep.peakBytes, bytes);
        }
    }
    // Every published model is uploaded and warmed (geometry scenes have no owner-thread slices).
    bool uploadsDone() const {
        for(const auto& [key, item] : content)
            if(!item.geometry && item.model && item.stage != Content::Stage::Complete && item.stage != Content::Stage::None) return false;
        return true;
    }
    // settle() one frame at a time (a loading screen keeps presenting between the calls): decisions, publishes
    // and sliced uploads for at most about `budgetMs` of owner time. True once everything wanted at `eye` is
    // resident; then the first settle() of the walk returns at once. A single publish is not split (a large
    // STRATA scene publishes in one call).
    bool settleStep(gfx::Device& d, render::Renderer3D& r, render::float3 eye, double budgetMs = 12) {
        if(!enabled) return true;
        device = &d; renderer = &r;
        lastEye = eye; velocity = {0, 0, 0};
        if(stalls) stalls->startupFrame = true;
        const auto t0 = Clock::now();
        step(eye, 1);
        while(!uploadsDone() && std::chrono::duration<double, std::milli>(Clock::now() - t0).count() < budgetMs &&
              pump(budgetMs, uploadBudgetBytes) > 0) {}
        return cells.settled(backend) && backend.status().preparing == 0 && backend.status().prepared == 0 && uploadsDone();
    }
    // Share of the wanted cells that are resident (published; their models may still upload / warm).
    float residentShare() const {
        size_t wanted = 0, resident = 0;
        for(const auto& c : cells.cells()) if(c.wanted) { ++wanted; resident += c.state == scene::StreamingCellState::Resident ? 1 : 0; }
        return wanted ? float(resident) / float(wanted) : 1.0f;
    }
    // Share of the cells wanted at the observer that are complete (loading screen progress).
    float settledShare() const {
        size_t wanted = 0, complete = 0;
        for(const auto& c : cells.cells()) if(c.wanted) { ++wanted; complete += cellComplete(c) ? 1 : 0; }
        return wanted ? float(complete) / float(wanted) : 1.0f;
    }
    // Block until everything wanted at `eye` is resident (stills, the walk spawn): no pop-in on frame 0.
    // The timeout covers a STRATA source rebuilt on the worker (cook missing or stale: minutes).
    void settle(gfx::Device& d, render::Renderer3D& r, render::float3 eye, double timeoutSeconds = 1800) {
        if(!enabled) return;
        device = &d; renderer = &r;
        lastEye = eye; velocity = {0, 0, 0};
        const auto t0 = Clock::now();
        double nextNote = 10;
        if(stalls) stalls->startupFrame = true;
        do {
            step(eye, 64);
            while(!uploadsDone() && pump(1e9, uint64_t(1) << 40) > 0) {}
            if(cells.settled(backend) && backend.status().preparing == 0 && backend.status().prepared == 0 && uploadsDone()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            const double waited = std::chrono::duration<double>(Clock::now() - t0).count();
            if(waited > nextNote) {
                nextNote += 10;
                std::fprintf(stderr, "streaming: settling, %.0f s (preparing %zu on workers)\n", waited, size_t(backend.status().preparing));
            }
        } while(std::chrono::duration<double>(Clock::now() - t0).count() < timeoutSeconds);
        step(eye, 64);
        while(!uploadsDone() && pump(1e9, uint64_t(1) << 40) > 0) {}
        Json e = Json::object();
        e.set("t", Json::number(now(), 4)); e.set("kind", Json::string("settled"));
        e.set("waitMs", Json::number(std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), 3));
        e.set("residentBytes", Json::number(int64_t(residentBytes)));
        events.push(e);
    }
    void drainEvents(render::float3 eye) {
        for(const auto& ev : cells.takeEvents()) {
            const auto* c = cells.find(ev.cell);
            Json e = Json::object();
            e.set("t", Json::number(ev.time, 4));
            e.set("kind", Json::string(scene::streamingEventName(ev.kind)));
            e.set("cell", Json::string(ev.cell));
            e.set("distance", Json::number(std::isfinite(ev.distance) ? double(ev.distance) : -1.0, 3));
            Json p = Json::array(); for(float x : {eye.x, eye.y, eye.z}) p.push(Json::number(double(x), 3));
            e.set("eye", p);
            e.set("mode", Json::string(flying ? "fly" : "walk"));
            uint64_t bytes = 0; double prep = 0, pub = 0;
            if(c) for(const auto& key : c->desc.resources) { const auto& item = content[key]; bytes += item.bytes; prep = std::max(prep, item.prepareMs); pub += item.publishMs; }
            if(ev.kind == scene::StreamingEventKind::Resident) {
                e.set("loadMs", Json::number(ev.loadSeconds * 1000, 3));
                e.set("prepareMs", Json::number(prep, 3));
                e.set("publishMs", Json::number(pub, 3));
                e.set("bytes", Json::number(int64_t(bytes)));
                if(c) { Json st = mergedStrata(c->desc.resources); if(st.isObject()) e.set("strata", st); }
            }
            if(!ev.error.empty()) e.set("error", Json::string(ev.error));
            e.set("residentBytes", Json::number(int64_t(residentBytes)));
            events.push(e);
            if(ev.kind == scene::StreamingEventKind::Resident)
                std::fprintf(stderr, "streaming: %s resident in %.1f ms (prepare %.1f ms worker, publish %.1f ms), %.2f MB, %s\n",
                             ev.cell.c_str(), ev.loadSeconds * 1000, prep, pub, double(bytes) / 1048576.0, flying ? "fly" : "walk");
            else if(!std::isfinite(ev.distance))   // behind the cell's portal plane: not a distance
                std::fprintf(stderr, "streaming: %s %s (behind its portal, eye %.1f %.1f %.1f)%s%s\n", ev.cell.c_str(),
                             scene::streamingEventName(ev.kind), double(eye.x), double(eye.y), double(eye.z),
                             ev.error.empty() ? "" : ": ", ev.error.c_str());
            else
                std::fprintf(stderr, "streaming: %s %s at %.1f m (eye %.1f %.1f %.1f)%s%s\n", ev.cell.c_str(), scene::streamingEventName(ev.kind),
                             double(ev.distance), double(eye.x), double(eye.y), double(eye.z), ev.error.empty() ? "" : ": ", ev.error.c_str());
        }
    }

    // Exposure check (after the frame's camera is known): a cell that is not resident, not behind
    // its portal and whose box is inside the view frustum may be visible (occlusion is ignored, so
    // this over-counts). Walking must report 0.
    void observeView(const render::Camera& camera, float aspect) {
        if(!enabled) return;
        const render::mat4 vp = camera.proj(aspect, false) * camera.view();
        for(const auto& c : cells.cells()) {
            if(cellComplete(c) || c.behindPortal) continue;
            const auto& lo = c.desc.boundsMin; const auto& hi = c.desc.boundsMax;
            int outside[6]{};
            for(int i = 0; i < 8; ++i) {
                const render::float4 p = vp * render::float4{i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1};
                outside[0] += p.x < -p.w; outside[1] += p.x > p.w; outside[2] += p.y < -p.w;
                outside[3] += p.y > p.w; outside[4] += p.z < -p.w; outside[5] += p.w < 0.01f;
            }
            bool culled = false;
            for(int k = 0; k < 6; ++k) culled |= outside[k] == 8;
            if(culled) continue;
            auto& rep = cellReports[c.desc.id];
            ++(flying ? rep.exposedFly : rep.exposedWalk);
        }
    }

    void draw(render::Renderer3D& r) {
        if(!enabled) return;
        // A cell is drawn once all its items are complete (published, uploaded, warmed): no part of a
        // hall (a sculpture, a hall's props) appears frames before the others.
        std::map<std::string, bool> complete;
        for(const auto& c : cells.cells()) complete[c.desc.id] = cellComplete(c);
        for(auto& [key, item] : content) {
            if(!complete[item.cell]) continue;
            if(item.model && item.detailGrid.step) item.detailGrid.draw(r,*item.model);
            else if(item.model) drawModelInstances(r, *item.model, item.transform, item.instances, &item.nodeWorld);
            if(item.scene) item.scene->draw(r);
        }
        if(!overlay || !device) return;
        if(!beacons[0]) {
            const render::float3 colors[4] = {{0.35f, 0.35f, 0.38f}, {1.0f, 0.6f, 0.05f}, {0.1f, 1.0f, 0.25f}, {1.0f, 0.08f, 0.05f}};
            for(int i = 0; i < 4; ++i) {
                render::MeshBuilder mesh; mesh.box({0, 0, 0}, {0.35f, 0.35f, 0.35f});
                render::Material m; m.baseColor = {0.02f, 0.02f, 0.02f, 1}; m.emissive = colors[i]; m.emissiveStrength = 12; m.castShadow = false;
                beacons[i] = render::modelFromParts("streaming-beacon", {{"beacon", &mesh, m, render::mat4{}}});
                if(!render::uploadModel(*device, *beacons[i])) { beacons[i].reset(); overlay = false; return; }
            }
        }
        for(const auto& c : cells.cells()) {
            const auto& d = c.desc;
            const render::float3 at = d.portal.enabled
                ? render::float3{d.portal.point.x + d.portal.normal.x * 0.4f, d.portal.point.y + 3.7f, d.portal.point.z + d.portal.normal.z * 0.4f}
                : render::float3{(d.boundsMin.x + d.boundsMax.x) / 2, d.boundsMax.y + 0.5f, (d.boundsMin.z + d.boundsMax.z) / 2};
            render::ModelDraw md; md.model = beacons[int(c.state)].get(); md.world = render::mat4::translate(at);
            r.drawModel(md);
        }
        const double t = now();
        if(t - lastTitleAt > 0.25) {
            lastTitleAt = t;
            std::string title = "G streaming |";
            char buf[160];
            for(const auto& c : cells.cells()) {
                uint64_t bytes = 0; for(const auto& key : c.desc.resources) bytes += content[key].bytes;
                std::snprintf(buf, sizeof buf, " %s %s %.1f MB |", c.desc.id.c_str(), scene::streamingStateName(c.state), double(bytes) / 1048576.0);
                title += buf;
            }
            std::snprintf(buf, sizeof buf, " resident %.1f / %.1f MB, peak %.1f, freed %.1f", double(residentBytes) / 1048576.0,
                          double(eagerBytes) / 1048576.0, double(peakBytes) / 1048576.0, double(freedBytes) / 1048576.0);
            title += buf;
            if(title != lastTitle) { platform::setTitle(title); lastTitle = title; }
        }
    }
    void event(const platform::Event& e) {
        if(!enabled || e.type != platform::EventType::KeyDown || e.repeat || e.key != platform::Key::G) return;
        overlay = !overlay;
        if(!overlay) { platform::setTitle("AIVERSE — museum"); lastTitle.clear(); return; }
        std::fprintf(stderr, "streaming (G):\n");
        for(const auto& c : cells.cells()) {
            uint64_t bytes = 0; for(const auto& key : c.desc.resources) bytes += content[key].bytes;
            std::fprintf(stderr, "  %-18s %-9s %7.2f MB  distance %6.1f  loads %u releases %u  last %.1f ms max %.1f ms\n",
                         c.desc.id.c_str(), scene::streamingStateName(c.state), double(bytes) / 1048576.0,
                         std::isfinite(c.distance) ? double(c.distance) : -1.0, c.loads, c.releases,
                         c.lastLoadSeconds * 1000, c.maxLoadSeconds * 1000);
        }
    }

    Json report() const {
        Json out = Json::object();
        out.set("enabled", Json::fromBool(enabled));
        if(!enabled) return out;
        Json list = Json::array();
        for(const auto& c : cells.cells()) {
            Json j = Json::object();
            uint64_t bytes = 0, triangles = 0;
            for(const auto& key : c.desc.resources) { const auto it = content.find(key); if(it != content.end()) { bytes += it->second.bytes; triangles += it->second.triangles; } }
            const auto rep = cellReports.at(c.desc.id);
            j.set("id", Json::string(c.desc.id));
            j.set("state", Json::string(scene::streamingStateName(c.state)));
            j.set("residentBytes", Json::number(int64_t(bytes)));
            j.set("peakBytes", Json::number(int64_t(rep.peakBytes)));
            j.set("triangles", Json::number(int64_t(triangles)));
            j.set("loads", Json::number(int64_t(c.loads)));
            j.set("releases", Json::number(int64_t(c.releases)));
            j.set("failures", Json::number(int64_t(c.failures)));
            j.set("releasesAvoided", Json::number(int64_t(c.releasesAvoided)));
            j.set("lastLoadMs", Json::number(c.lastLoadSeconds * 1000, 3));
            j.set("maxLoadMs", Json::number(c.maxLoadSeconds * 1000, 3));
            j.set("exposedFramesWalking", Json::number(int64_t(rep.exposedWalk)));
            j.set("exposedFramesFlying", Json::number(int64_t(rep.exposedFly)));
            { Json st = mergedStrata(c.desc.resources); if(st.isObject()) j.set("strata", st); }
            list.push(j);
        }
        out.set("cells", list);
        out.set("residentBytes", Json::number(int64_t(residentBytes)));
        out.set("peakResidentBytes", Json::number(int64_t(peakBytes)));
        out.set("allResidentEstimateBytes", Json::number(int64_t(eagerBytes)));
        out.set("freedBytes", Json::number(int64_t(freedBytes)));
        out.set("pendingRetired", Json::number(int64_t(retired.size())));
        out.set("idleFallbackWaits", Json::number(int64_t(fallbackIdleWaits)));
        out.set("maxPublishMs", Json::number(maxPublishMs, 3));
        out.set("uploadBudgetBytes", Json::number(int64_t(uploadBudgetBytes)));
        out.set("ownerBudgetMs", Json::number(ownerBudgetMs, 3));
        out.set("workers", Json::number(int64_t(backend.maxConcurrent())));
        out.set("slicedUploadFrames", Json::number(int64_t(slicedFrames)));
        out.set("warmFallbacks", Json::number(int64_t(warmFallbacks)));
        out.set("releasesHeldByGpu", Json::number(int64_t(releaseHoldsGpu)));
        {
            Json items = Json::array();
            for(const auto& [key, item] : content) {
                Json j = Json::object();
                j.set("key", Json::string(key)); j.set("cell", Json::string(item.cell));
                j.set("prepareMs", Json::number(item.prepareMs, 3)); j.set("publishMs", Json::number(item.publishMs, 3));
                j.set("uploadMs", Json::number(item.uploadMs, 3)); j.set("uploadFrames", Json::number(int64_t(item.uploadFrames)));
                j.set("warmMs", Json::number(item.warmMs, 3)); j.set("warmFrames", Json::number(int64_t(item.warmFrames)));
                items.push(j);
            }
            out.set("items", items);
        }
        {   // STRATA cluster index paging (strata.streaming) of the resident geometry scenes, at report time
            Json pg = Json::object();
            uint64_t streamed = 0, disk = 0, diskDeclined = 0, active = 0, arena = 0, uploaded = 0, diskRead = 0, evictions = 0,
                     deferrals = 0, failures = 0, cpuFreed = 0, peakTransfer = 0, peakActive = 0, portableGpu = 0, compressed = 0;
            bool paging = false;
            for(const auto& [key, item] : content) if(item.scene) {
                const auto& st = item.scene->stats();
                paging = paging || item.scene->strataJsonPaging();
                streamed += st.strataStreamedSources; disk += st.strataDiskArchiveSources; diskDeclined += st.strataDiskArchiveDeclined;
                active += st.strataStreamingIndexBytes; arena += st.strataStreamingArenaBytes; uploaded += st.strataStreamingUploadedBytes;
                diskRead += st.strataDiskBytesRead; evictions += st.strataStreamingEvictions; deferrals += st.strataStreamingUploadDeferrals;
                failures += st.strataDiskReadFailures; cpuFreed += st.strataArchivedCpuIndexBytesFreed;
                peakTransfer = std::max(peakTransfer, st.strataStreamPeakGpuTransferBytes);
                peakActive += st.strataStreamPeakActiveIndexBytes;
                portableGpu += st.strataPortableGpuIndexBytes; compressed += st.strataCompressedCpuIndexBytes;
            }
            pg.set("paging", Json::fromBool(paging));
            pg.set("streamedSources", Json::number(int64_t(streamed)));
            pg.set("diskArchiveSources", Json::number(int64_t(disk)));
            pg.set("diskArchiveDeclined", Json::number(int64_t(diskDeclined)));
            pg.set("activeIndexBytes", Json::number(int64_t(active)));
            pg.set("arenaBytes", Json::number(int64_t(arena)));
            pg.set("uploadedBytes", Json::number(int64_t(uploaded)));
            pg.set("diskBytesRead", Json::number(int64_t(diskRead)));
            pg.set("diskReadFailures", Json::number(int64_t(failures)));
            pg.set("evictions", Json::number(int64_t(evictions)));
            pg.set("uploadDeferrals", Json::number(int64_t(deferrals)));
            pg.set("archivedCpuIndexBytesFreed", Json::number(int64_t(cpuFreed)));
            pg.set("peakFrameGpuTransferBytes", Json::number(int64_t(peakTransfer)));
            pg.set("peakActiveIndexBytes", Json::number(int64_t(peakActive)));
            pg.set("portableGpuIndexBytes", Json::number(int64_t(portableGpu)));
            pg.set("compressedCpuIndexBytes", Json::number(int64_t(compressed)));
            out.set("strataPaging", pg);
        }
        out.set("maxOwnerStepMs", Json::number(maxOwnerStepMs, 3));       // worst frame of owner-thread streaming work
        out.set("ownerStepsOver16Ms", Json::number(int64_t(ownerStepsOver16Ms)));
        out.set("ownerSteps", Json::number(int64_t(ownerSteps)));
        {   // the streamed geometryScene (all its per-source parts)
            std::vector<std::string> keys;
            for(const auto& [key, item] : content) if(item.geometry) keys.push_back(key);
            Json st = mergedStrata(keys);
            if(st.isObject()) out.set("strata", st);
        }
        out.set("bytesNote", Json::string("estimates: RGBA8 base mips + vertex/index streams (+ STRATA index sidecars), not driver VRAM"));
        out.set("events", events);
        return out;
    }
    void shutdown(gfx::Device& d) {
        if(!enabled) return;
        device = &d;
        cells.releaseAll(backend, now());
        drainEvents(lastEye);
        collect(d, true);
        for(auto& b : beacons) if(b) { render::releaseModel(d, *b); b.reset(); }
        renderer = nullptr;
    }
};

} // namespace aiverse::bench
