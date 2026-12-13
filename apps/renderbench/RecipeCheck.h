#pragma once
// Renderbench scene recipe (scene.json) check: every problem in one pass (#486).
//
// One table of top-level keys plus range rules for the sections external scenes use most. Used by
// Bench at load (all problems are printed before the section parsers run and stop at the first)
// and by the offline tool tools/renderbench/scene_check.cpp, which also prints the reference page
// docs/renderbench-scene-reference.md from the same table. PRISMA effects, physicalSky and
// interiorVolumes are checked with their own engine parsers, so ranges cannot drift.
// tests/renderbench/scene_check_test.py keeps the table in sync with the keys Bench reads.
#include "engine/data/Json.h"
#include "engine/render/InteriorVolumes.h"
#include "engine/render/PhysicalSky.h"
#include "engine/render/PrismaData.h"
#include <algorithm>
#include <cctype>
#include <iterator>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::bench {

struct RecipeIssue { bool error = true; std::string path, message; };

enum class RecipeKind { Number, Integer, Bool, String, Vec3, Array, Object, Any };

struct RecipeKey {
    const char* key;
    RecipeKind kind;
    const char* section;   // reference grouping
    const char* doc;
};

// Top-level keys read by apps/renderbench (Bench.h, SceneAssets.h and the hosts it includes).
inline const std::vector<RecipeKey>& recipeKeys() {
    using K = RecipeKind;
    static const std::vector<RecipeKey> keys = {
        {"model", K::String, "Scene", "Main glTF model, relative to the scene folder. Required."},
        {"models", K::Array, "Scene", "Extra models: {path, translation|position, scale, bake, collide, animation, materials, lights, meshOcclusion, ...}."},
        {"geometryScene", K::String, "Scene", "Cooked geometry scene file (STRATA / streamed geometry) instead of loose models."},
        {"cameras", K::Array, "Scene", "Benchmark views {name, eye [x,y,z], target [x,y,z], timeOfDay?}. Walk mode spawns at walk.start instead."},
        {"width", K::Integer, "Scene", "Offline render width in pixels (walk mode uses the window size)."},
        {"height", K::Integer, "Scene", "Offline render height in pixels."},
        {"fovYDegrees", K::Number, "Scene", "Vertical field of view in degrees."},
        {"near", K::Number, "Scene", "Near clip plane in metres."},
        {"far", K::Number, "Scene", "Far clip plane in metres."},
        {"clearColor", K::Vec3, "Scene", "Background colour where nothing is drawn (linear RGB)."},
        {"webProfile", K::String, "Scene", "Web build only: render profile when the URL has no ?profile= (baseline, hdr, full, low; default hdr)."},
        {"autoExposureEnabled", K::Bool, "Scene", "Turns on PRISMA auto exposure (otherwise only AIVERSE_PRISMA_AUTO_EXPOSURE=1 does)."},
        {"materialQuality", K::String, "Scene", "Initial material quality (low, medium, high)."},
        {"mainNormalScale", K::Number, "Scene", "Normal map strength of the main model."},
        {"materialGraphs", K::Object, "Scene", "Material name -> shader graph file for the main model."},
        {"modelOptimization", K::Object, "Scene", "Mesh optimisation options applied at load."},
        {"modelReflections", K::Bool, "Scene", "Screen-space model reflections (profile full)."},
        {"modelWindRig", K::Object, "Scene", "Wind rig for foliage models."},
        {"meshOcclusion", K::Object, "Scene", "Baked per-vertex occlusion of the main model {samples 16..256, radius, read, write}."},
        {"sunDirection", K::Vec3, "Lighting", "Sun direction vector."},
        {"sunColor", K::Vec3, "Lighting", "Sun colour (linear RGB)."},
        {"sunIntensity", K::Number, "Lighting", "Sun intensity."},
        {"skyColor", K::Vec3, "Lighting", "Hemisphere ambient, sky side."},
        {"groundColor", K::Vec3, "Lighting", "Hemisphere ambient, ground side."},
        {"fogDensity", K::Number, "Lighting", "Fog density."},
        {"fogColor", K::Vec3, "Lighting", "Fog colour."},
        {"shadowSoftness", K::Number, "Lighting", "Sun shadow softness."},
        {"shadowMapSize", K::Integer, "Lighting", "Sun shadow map size in texels (not in profile low)."},
        {"sunShadowCascade", K::Any, "Lighting", "Sun shadow cascade settings."},
        {"sunShadowCascadeSize", K::Any, "Lighting", "Sun shadow cascade size."},
        {"sunShadowCascadeRefresh", K::Any, "Lighting", "Sun shadow cascade refresh policy."},
        {"sunVsmMode", K::Any, "Lighting", "Virtual shadow map mode of the sun."},
        {"sunVsmPageJobs", K::Any, "Lighting", "Virtual shadow map page jobs per frame."},
        {"screenBounce", K::Any, "Lighting", "Screen-space diffuse bounce (profile full)."},
        {"look", K::Object, "Lighting", "Presentation overrides applied after the light cache key: sunColor, sunIntensity, skyColor, groundColor, fogDensity, fogColor, screenBounce, shadowSoftness, shadowMapSize, sunDirection, sunShadowCascade*, sunVsm*, probeGI {sun, sky, points}, lod, culling, waterReflections."},
        {"pointLights", K::Array, "Lighting", "Recipe point lights {position, color 0..1 linear, radius > 0, intensity 0..1e6, shadowMode, shadowResolution 16..256, sourceRadius 0..0.99}."},
        {"movingLights", K::Array, "Lighting", "Animated point lights."},
        {"forwardMovingPointLights", K::Bool, "Lighting", "Draw moving point lights in the forward pass."},
        {"staticPointLightGrid", K::Bool, "Lighting", "Bake point lights into a static light grid."},
        {"staticPointShadows", K::Bool, "Lighting", "Bake point light shadows (not in profile low)."},
        {"staticPointBounce", K::Object, "Lighting", "Baked single bounce from point lights (needs static point shadows)."},
        {"staticLightCellSize", K::Number, "Lighting", "Cell size of the static light grid in metres."},
        {"pointShadowResolution", K::Integer, "Lighting", "Default baked point shadow resolution."},
        {"pointShadowFilter", K::String, "Lighting", "Point shadow filter."},
        {"enclosedLightCells", K::Object, "Lighting", "Light cells closed off from the sky."},
        {"interiorVolumes", K::Array, "Lighting", "Rooms without open sky: occluded hemisphere ambient (engine/render/InteriorVolumes.h)."},
        {"dynamicGI", K::Object, "Global illumination", "Dynamic probe GI {backend auto|cpu|gpu, dimensions [x,y,z] 1..256, samples 8..128, cascades 1..3, spacing|distance > 0, origin, scroll, cpuBudgetMs, maxProbesPerFrame 1..1024, indirectIntensity 0..16, showWhileConverging, sunDirection, sunColor, sunIntensity, skyColor, skyIntensity}. GI sources are separate from the direct light: sunIntensity and skyIntensity default to 0. WebGL2 has no compute, so it runs on the CPU backend (one cascade, no scroll)."},
        {"probeGI", K::Object, "Global illumination", "Cached environment probes for fixed geometry {quality off|mobile|high, sun, sky, points}. Not combined with dynamicGI."},
        {"luma", K::Object, "Global illumination", "LUMA GI corridor (profile full)."},
        {"reflectionProbes", K::Array, "Reflections", "Reflection probe placements."},
        {"reflectionProbeBake", K::Object, "Reflections", "Reflection probe bake settings."},
        {"planarMirrors", K::Array, "Reflections", "Planar mirrors (not in profile low)."},
        {"rayTracing", K::Any, "Reflections", "Build the ray tracing scene (TLAS)."},
        {"postfx", K::Object, "Post-processing", "PRISMA chain {hdr auto|off|on, effects [{type, ...}], physicalSky {...}, compositor}. Not applied in profile low."},
        {"prismaVolumes", K::Array, "Post-processing", "Local PRISMA volumes (per-area post overrides)."},
        {"volumetricLight", K::Object, "Post-processing", "Volumetric sun light {density 0..1, anisotropy -0.95..0.95, maxDistance 0..1000, steps 4..32, tint, ambient, ambientDensity 0..1, ambientStart >= 0, altitudeFade {start < end, scale 0..1}}. Needs profile full."},
        {"textureBudgetMiB", K::Number, "Scene", "Texture budget in MiB (RGBA8 with mips) shared by the main model, additions and streamed models: larger images are halved before their first upload until the estimate fits; 0 = no budget. Also --texture-mib / ?texture-mib=; without either, the web picks one from navigator.deviceMemory. Report: textureBudget."},
        {"walk", K::Object, "Walk mode", "First-person walk (--walk): start, yawDegrees, pitchDegrees, eyeHeight, walkSpeed, runSpeed, radius, height, stepHeight, sensitivity, graphicsTier 0..2, title, font, help (control bar text, \"\" = none), controlBar, hideBarWhenLocked, crosshair, stats (performance overlay, also ?stats), bodyCam {strideLength, bob, runBob, sway, rollDegrees, joltDegrees, breathDegrees, tremorDegrees, lagSeconds, landDip, leanDegrees, enabled}, splash, timeOfDay, streamDuringStartup, tree, autopilot, poses {name: [x, y, z, yaw?, pitch?]} (named regression poses for --start / ?start=name)."},
        {"streaming", K::Object, "Streaming", "Cells of models or the geometry scene loaded near the camera."},
        {"virtualTextures", K::Object, "Streaming", "Streamed base colour textures (not in profile low)."},
        {"terra", K::Object, "World", "TerraWeave forest and Horizon HLOD around the scene (not in profile low)."},
        {"nereidWater", K::Object, "World", "NEREID water bodies."},
        {"nereidDiscGeomorph", K::Bool, "World", "NEREID disc geomorphing."},
        {"nereidDiscGpuGeomorph", K::Bool, "World", "NEREID disc geomorphing on the GPU."},
        {"nereidGovernorFps", K::Number, "World", "NEREID quality governor frame-rate target."},
        {"nereidOceanFollowCamera", K::Bool, "World", "Ocean grid follows the camera."},
        {"nereidReflectionDual", K::Bool, "World", "Dual reflection targets for water."},
        {"nereidReflectionDualMaxMiB", K::Number, "World", "Memory cap of the dual reflection targets."},
        {"nereidReflectionFade", K::Any, "World", "Water reflection fade settings."},
        {"vivid", K::Object, "World", "VIVID digital humans."},
        {"museum", K::Object, "Engine museum", "Engine museum halls and exhibits."},
        {"lodExhibit", K::Object, "Engine museum", "LOD gallery."},
        {"webExhibits", K::Any, "Engine museum", "Web-only museum exhibits."},
        {"sunStudy", K::Any, "Engine museum", "Sun study exhibit."},
        {"macroMode", K::String, "MACRO review", "MACRO close-up review mode."},
        {"macroShadowGround", K::Any, "MACRO review", "MACRO shadow ground surface."},
        {"macroShadowMinRadius", K::Number, "MACRO review", "MACRO shadow minimum radius."},
        {"macroShadowPrecision", K::Object, "MACRO review", "MACRO shadow precision settings."},
        {"macroShadowRadius", K::Number, "MACRO review", "MACRO shadow radius."},
        {"macroShadowSubject", K::Any, "MACRO review", "MACRO shadow subject."},
        {"macroShadowSurfaces", K::Any, "MACRO review", "MACRO shadow receiving surfaces."},
        {"reviewGrainGroups", K::Any, "MACRO review", "Grain groups for MACRO review."},
        {"reviewGround", K::Any, "MACRO review", "Ground used by MACRO review."},
    };
    return keys;
}

// Recipe keys a profile switches off: {key, profiles that ignore it, why}.
struct RecipeProfileGate { const char* key; const char* profiles; const char* why; };
inline const std::vector<RecipeProfileGate>& recipeProfileGates() {
    static const std::vector<RecipeProfileGate> gates = {
        {"volumetricLight", "baseline hdr low", "requires profile=full (web: \"webProfile\": \"full\" or ?profile=full; native: --profile full)"},
        {"postfx", "low", "is off in profile=low"},
        {"planarMirrors", "low", "is off in profile=low"},
        {"virtualTextures", "low", "is off in profile=low"},
        {"probeGI", "low", "is off in profile=low"},
        {"staticPointShadows", "low", "is off in profile=low"},
        {"staticPointBounce", "low", "is off in profile=low"},
        {"terra", "low", "is off in profile=low"},
    };
    return gates;
}

inline double prismaLensAutoScaleHint(double k) { return double(render::prismaLensAutoScale(float(k))) - 1e-3; }

namespace recipe_detail {
inline size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t prev = row[0]; row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t cur = row[j];
            const bool same = std::tolower(static_cast<unsigned char>(a[i - 1])) == std::tolower(static_cast<unsigned char>(b[j - 1]));
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, prev + (same ? 0 : 1)});
            prev = cur;
        }
    }
    return row[b.size()];
}
inline bool metadataKey(const std::string& k) {
    auto ends = [&](const char* s) { const std::string t(s); return k.size() > t.size() && k.compare(k.size() - t.size(), t.size(), t) == 0; };
    return k == "id" || k == "assetLock" || k == "$schema" || k == "comment" || ends("Note") || ends("Fingerprint");
}
inline const char* kindName(RecipeKind k) {
    switch (k) {
    case RecipeKind::Number: return "number"; case RecipeKind::Integer: return "integer"; case RecipeKind::Bool: return "boolean";
    case RecipeKind::String: return "string"; case RecipeKind::Vec3: return "[x, y, z]"; case RecipeKind::Array: return "array";
    case RecipeKind::Object: return "object"; default: return "any";
    }
}
inline bool finite(const Json& j) { return j.isNumber() && std::isfinite(j.toDouble()); }
inline bool vec3(const Json& j) { return j.isArray() && j.size() == 3 && finite(j[0]) && finite(j[1]) && finite(j[2]); }
inline bool kindMatches(RecipeKind k, const Json& v) {
    switch (k) {
    case RecipeKind::Number: return finite(v);
    case RecipeKind::Integer: return finite(v) && std::floor(v.toDouble()) == v.toDouble();
    case RecipeKind::Bool: return v.type() == Json::Type::Bool;
    case RecipeKind::String: return v.isString();
    case RecipeKind::Vec3: return vec3(v);
    case RecipeKind::Array: return v.isArray();
    case RecipeKind::Object: return v.isObject();
    default: return true;
    }
}
}  // namespace recipe_detail

// All problems of a recipe for a render profile (baseline, hdr, full, low). Errors stop renderbench;
// warnings are settings it ignores or clamps.
inline std::vector<RecipeIssue> checkRecipe(const Json& recipe, const std::string& profile) {
    using namespace recipe_detail;
    std::vector<RecipeIssue> out;
    auto error = [&](const std::string& path, const std::string& m) { out.push_back({true, path, m}); };
    auto warn = [&](const std::string& path, const std::string& m) { out.push_back({false, path, m}); };
    if (!recipe.isObject()) { error("", "scene.json must be a JSON object"); return out; }
    if (profile != "baseline" && profile != "hdr" && profile != "full" && profile != "low")
        error("profile", "must be baseline, hdr, full or low");
    // Top level: types and unknown keys (with the closest known key).
    for (const auto& [key, value] : recipe.members()) {
        const RecipeKey* known = nullptr;
        for (const auto& k : recipeKeys()) if (key == k.key) known = &k;
        if (!known) {
            if (metadataKey(key)) continue;
            std::string best; size_t bestD = 99;
            for (const auto& k : recipeKeys()) { const size_t d = editDistance(key, k.key); if (d < bestD) { bestD = d; best = k.key; } }
            warn(key, "unknown key, ignored" + (bestD <= 3 ? " (did you mean \"" + best + "\"?)" : std::string()));
            continue;
        }
        if (!kindMatches(known->kind, value)) error(key, std::string("expected ") + kindName(known->kind));
    }
    if (!recipe.has("model") && !recipe.has("geometryScene")) error("model", "required (main glTF model, or geometryScene)");
    if (recipe.has("webProfile")) {
        const auto p = recipe.getStr("webProfile");
        if (p != "baseline" && p != "hdr" && p != "full" && p != "low") error("webProfile", "must be baseline, hdr, full or low");
    }
    if (recipe.has("materialQuality")) {
        const auto q = recipe.getStr("materialQuality");
        if (q != "low" && q != "medium" && q != "high") error("materialQuality", "must be low, medium or high");
    }
    // cameras
    const auto& cams = recipe["cameras"];
    for (size_t i = 0; i < cams.size() && cams.isArray(); ++i) {
        const std::string p = "cameras[" + std::to_string(i) + "]";
        if (!vec3(cams[i]["eye"])) error(p + ".eye", "expected [x, y, z]");
        if (!vec3(cams[i]["target"])) error(p + ".target", "expected [x, y, z]");
    }
    // walk
    const auto& walk = recipe["walk"];
    if (walk.isObject()) {
        if (walk.has("start") && !vec3(walk["start"])) error("walk.start", "expected [x, y, z] (feet position in metres)");
        for (const char* k : {"eyeHeight", "walkSpeed", "runSpeed", "radius", "height", "sensitivity"})
            if (walk.has(k) && !(finite(walk[k]) && walk[k].toDouble() > 0)) error(std::string("walk.") + k, "must be a positive number");
        if (walk.has("stepHeight") && !(finite(walk["stepHeight"]) && walk["stepHeight"].toDouble() >= 0)) error("walk.stepHeight", "must be >= 0");
        for (const char* k : {"yawDegrees", "pitchDegrees"})
            if (walk.has(k) && !finite(walk[k])) error(std::string("walk.") + k, "must be a number (degrees)");
        if (walk.has("graphicsTier")) {
            const double t = walk["graphicsTier"].toDouble(-1);
            if (!(t == 0 || t == 1 || t == 2)) error("walk.graphicsTier", "must be 0, 1 or 2");
        }
        for (const char* k : {"controlBar", "hideBarWhenLocked", "crosshair", "stats"})
            if (walk.has(k) && walk[k].type() != Json::Type::Bool) error(std::string("walk.") + k, "expected boolean");
        const auto& body = walk.has("bodyCam") ? walk["bodyCam"] : walk["bodycam"];
        if (!body.isNull() && !body.isObject()) error("walk.bodyCam", "expected object");
        for (const auto& [k, v] : body.members()) {
            static const char* known[] = {"enabled", "strideLength", "bob", "runBob", "sway", "rollDegrees", "joltDegrees",
                                          "breathDegrees", "tremorDegrees", "lagSeconds", "landDip", "leanDegrees"};
            if (std::find_if(std::begin(known), std::end(known), [&](const char* n) { return k == n; }) == std::end(known))
                warn("walk.bodyCam." + k, "unknown key, ignored");
            else if (k == "enabled" ? v.type() != Json::Type::Bool : !(finite(v) && v.toDouble() >= 0 && v.toDouble() <= 10))
                error("walk.bodyCam." + k, k == "enabled" ? "expected boolean" : "must be a number 0..10");
        }
        for (const char* k : {"title", "font", "help"})
            if (walk.has(k) && !walk[k].isString()) error(std::string("walk.") + k, "expected string");
        if (walk.has("poses") && !walk["poses"].isObject()) error("walk.poses", "expected object {name: [x, y, z, yaw?, pitch?]}");
        for (const auto& [name, pose] : walk["poses"].members()) {
            bool ok = name.size() > 0 && (std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_');
            for (char c : name) ok = ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-');
            if (!ok) error("walk.poses." + name, "pose names start with a letter and use letters, digits, '_' or '-'");
            bool nums = pose.isArray() && pose.size() >= 3 && pose.size() <= 5;
            for (const auto& x : pose.items()) nums = nums && finite(x);
            if (!nums) error("walk.poses." + name, "expected [x, y, z, yaw?, pitch?] (metres, degrees)");
        }
    }
    // pointLights (SceneAssets.h)
    const auto& lights = recipe["pointLights"];
    for (size_t i = 0; i < lights.size() && lights.isArray(); ++i) {
        const auto& l = lights[i]; const std::string p = "pointLights[" + std::to_string(i) + "]";
        if (!vec3(l["position"])) error(p + ".position", "expected [x, y, z]");
        if (!vec3(l["color"])) error(p + ".color", "expected [r, g, b]");
        else for (size_t c = 0; c < 3; ++c) if (l["color"][c].toDouble() < 0 || l["color"][c].toDouble() > 1) { error(p + ".color", "channels must be 0..1 (linear RGB; use intensity for brightness)"); break; }
        if (!(finite(l["radius"]) && l["radius"].toDouble() > 0)) error(p + ".radius", "must be > 0");
        if (l.has("intensity") && !(finite(l["intensity"]) && l["intensity"].toDouble() >= 0 && l["intensity"].toDouble() <= 1e6)) error(p + ".intensity", "must be 0..1e6");
        if (l.has("shadowResolution")) {
            const double r = l["shadowResolution"].toDouble(-1);
            if (r != 0 && !(r >= 16 && r <= 256 && std::floor(r) == r)) error(p + ".shadowResolution", "must be an integer 16..256");
        }
        if (l.has("sourceRadius") && !(finite(l["sourceRadius"]) && l["sourceRadius"].toDouble() >= 0 && l["sourceRadius"].toDouble() < 1)) error(p + ".sourceRadius", "must be 0..0.99");
    }
    // dynamicGI (engine/render/DynamicGiHost.h)
    const auto& gi = recipe["dynamicGI"];
    if (gi.isObject()) {
        if (gi.has("dimensions")) {
            const auto& d = gi["dimensions"];
            bool ok = vec3(d);
            for (size_t c = 0; ok && c < 3; ++c) { const double n = d[c].toDouble(); ok = n >= 1 && n <= 256 && std::floor(n) == n; }
            if (!ok) error("dynamicGI.dimensions", "must be [x, y, z] integers 1..256");
        }
        if (gi.has("samples")) { const double s = gi["samples"].toDouble(-1); if (!(s >= 8 && s <= 128 && std::floor(s) == s)) error("dynamicGI.samples", "must be an integer 8..128"); }
        if (gi.has("cascades")) { const double c = gi["cascades"].toDouble(-1); if (!(c >= 1 && c <= 3 && std::floor(c) == c)) error("dynamicGI.cascades", "must be an integer 1..3"); }
        for (const char* k : {"spacing", "distance"})
            if (gi.has(k) && !(finite(gi[k]) && gi[k].toDouble() > 0)) error(std::string("dynamicGI.") + k, "must be > 0");
        if (gi.has("backend")) { const auto b = gi.getStr("backend"); if (b != "auto" && b != "cpu" && b != "gpu") error("dynamicGI.backend", "must be auto, cpu or gpu"); }
        for (const char* k : {"origin", "sunDirection", "sunColor", "skyColor"})
            if (gi.has(k) && !vec3(gi[k])) error(std::string("dynamicGI.") + k, "expected [x, y, z]");
        if (gi.has("maxProbesPerFrame")) { const double m = gi["maxProbesPerFrame"].toDouble(-1); if (!(m >= 1 && m <= 1024 && std::floor(m) == m)) error("dynamicGI.maxProbesPerFrame", "must be an integer 1..1024"); }
        if (gi.has("indirectIntensity") && !(finite(gi["indirectIntensity"]) && gi["indirectIntensity"].toDouble() >= 0 && gi["indirectIntensity"].toDouble() <= 16)) error("dynamicGI.indirectIntensity", "must be 0..16");
        if (gi.has("showWhileConverging") && gi["showWhileConverging"].type() != Json::Type::Bool) error("dynamicGI.showWhileConverging", "expected boolean");
        if (recipe.has("probeGI")) error("dynamicGI", "cannot be combined with probeGI");
    }
    // volumetricLight (Bench.h)
    const auto& vol = recipe["volumetricLight"];
    if (vol.isObject()) {
        auto range = [&](const char* k, double lo, double hi, bool loOpen = false) {
            if (!vol.has(k)) return;
            const double x = vol[k].toDouble(NAN);
            if (!std::isfinite(x) || (loOpen ? x <= lo : x < lo) || x > hi)
                error(std::string("volumetricLight.") + k, "must be " + std::string(loOpen ? "> " : "") + Json::number(lo).dump() + ".." + Json::number(hi).dump());
        };
        range("density", 0, 1); range("anisotropy", -0.95, 0.95); range("maxDistance", 0, 1000, true); range("ambientDensity", 0, 1);
        range("ambientStart", 0, 1e9);
        if (vol.has("steps")) { const double s = vol["steps"].toDouble(-1); if (!(s >= 4 && s <= 32 && std::floor(s) == s)) error("volumetricLight.steps", "must be an integer 4..32"); }
        for (const char* k : {"tint", "ambient"}) {
            if (!vol.has(k)) continue;
            const auto& c = vol[k];
            if (!vec3(c) || c[0].toDouble() < 0 || c[1].toDouble() < 0 || c[2].toDouble() < 0) error(std::string("volumetricLight.") + k, "expected [r, g, b] >= 0");
        }
        if (vol.has("altitudeFade")) {
            const auto& f = vol["altitudeFade"];
            const double s = f["start"].toDouble(0), e = f["end"].toDouble(0), sc = f["scale"].toDouble(1);
            if (!(e > s) || !(sc >= 0 && sc <= 1)) error("volumetricLight.altitudeFade", "requires start < end and scale 0..1");
        }
    }
    // interiorVolumes: the engine parser, one entry at a time so every bad entry is reported.
    const auto& rooms = recipe["interiorVolumes"];
    for (size_t i = 0; i < rooms.size() && rooms.isArray(); ++i) {
        Json one = Json::array(); one.push(rooms[i]);
        try { (void)render::interior_volume::parse(one); }
        catch (const std::exception& e) { error("interiorVolumes[" + std::to_string(i) + "]", e.what()); }
    }
    // postfx: PRISMA's own parser collects every issue; clamps are warnings.
    const auto& post = recipe["postfx"];
    if (post.isObject() || post.isArray()) {
        std::vector<std::string> issues;
        try { (void)render::parsePrisma(post, Json(), &issues); }
        catch (const std::exception& e) { issues.push_back(e.what()); }
        for (const auto& m : issues) {
            if (m.find(" clamped to ") != std::string::npos) warn("postfx", m); else error("postfx", m);
        }
        // Bright-sun hints (#486): values that are valid but rarely what an HDR daylight scene wants.
        const bool hdrOff = post.isObject() && post.getStr("hdr", "auto") == "off";
        for (const auto& e : post.isArray() ? post.items() : post["effects"].items()) {
            const auto type = e.getStr("type");
            if (type == "lensFlare" && !hdrOff && e["threshold"].toDouble(1) < 4)
                warn("postfx lensFlare", "threshold " + Json::number(e["threshold"].toDouble(1)).dump() + " in HDR turns every sunlit surface into ghosts; start near threshold 20-30 and intensity 0.05 (see skills/visuals/aiverse-prisma/references/bright-sun-and-interiors.md)");
            if (type == "lensDistortion" && e["distortion"].toDouble(0) > 0 && !e.getBool("autoScale", false) &&
                e["scale"].toDouble(1) < prismaLensAutoScaleHint(e["distortion"].toDouble(0)))
                warn("postfx lensDistortion", "barrel distortion with scale " + Json::number(e["scale"].toDouble(1)).dump() + " shows black corners; set \"autoScale\": true");
        }
        std::vector<std::string> sky;
        (void)render::parsePhysicalSky(post, Json(), &sky);
        for (const auto& m : sky) error("postfx.physicalSky", m);
    }
    // Keys the profile switches off.
    for (const auto& g : recipeProfileGates()) {
        if (!recipe.has(g.key)) continue;
        if (std::string(g.key) == "volumetricLight" && !recipe["volumetricLight"].getBool("enabled", true)) continue;
        const std::string list = std::string(" ") + g.profiles + " ";
        if (list.find(" " + profile + " ") != std::string::npos) warn(g.key, std::string(g.why) + " (running " + profile + "); ignored");
    }
    return out;
}

// docs/renderbench-scene-reference.md (tools/renderbench/scene_check --reference).
inline std::string recipeReferenceMarkdown() {
    std::string md =
        "# Renderbench scene recipe reference\n\n"
        "<!-- Generated by `aiverse_scene_check --reference` from apps/renderbench/RecipeCheck.h. Do not edit by hand. -->\n\n"
        "`scene.json` drives `aiverse_renderbench` (benchmarks, the engine museum, walk-through demos). Check a recipe "
        "offline with `aiverse_scene_check <scene.json> [--profile full]`: it reports every problem in one pass, with "
        "the same ranges renderbench enforces. PRISMA `postfx` effects are checked by the PRISMA parser itself; their "
        "parameters are in [the PRISMA skill](../skills/visuals/aiverse-prisma/SKILL.md). Web URL parameters and walk "
        "stills: [renderbench-walk-web.md](renderbench-walk-web.md).\n\n"
        "Keys ending in `Note` or `Fingerprint`, and `id`, are free-form metadata.\n";
    std::string section;
    for (const auto& k : recipeKeys()) {
        if (section != k.section) {
            section = k.section;
            md += "\n## " + section + "\n\n| Key | Type | Meaning |\n|---|---|---|\n";
        }
        std::string doc = k.doc;
        for (const auto& g : recipeProfileGates())
            if (std::string(g.key) == k.key) doc += " Ignored in profile " + std::string(g.profiles) + ".";
        std::string esc;
        for (char c : doc) { if (c == '|') esc += "\\|"; else esc += c; }
        md += std::string("| `") + k.key + "` | " + recipe_detail::kindName(k.kind) + " | " + esc + " |\n";
    }
    md += "\n## Profiles\n\n`baseline` (no HDR post), `hdr` (HDR, bloom, FXAA; web default), `full` (adds the screen-space "
          "pass: volumetric light, LUMA, model reflections), `low` (no post, no baked extras). A key the chosen profile "
          "switches off is printed as `[recipe] <key> ...; ignored` and listed under `ignoredSettings` in the report.\n";
    return md;
}

}  // namespace aiverse::bench
