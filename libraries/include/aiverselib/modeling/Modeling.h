// Modeling library (AIVERSE::lib_modeling, docs/modeling.md): libraries layer above the engine; the engine never
// includes it. Documents are independent of uploaded runtime models.
#pragma once
#include "engine/data/Json.h"
#include "engine/render/Model.h"
#include "engine/render/Animation.h"
#include <atomic>
#include <map>
#include <mutex>
namespace aiverse::modeling {
using namespace render;
struct Mesh {
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t> indices;
};
struct GeometryCache {
    std::mutex mutex;
    std::map<std::string, Mesh> meshes;
    size_t vertices = 0;
};
struct Build {
    std::unique_ptr<Model> model;
    Json report;
};
Json catalog();
Json emptyDocument();
Json evaluateDocument(const Json &document);
Json robotDocument();
Json edit(const Json &document, const Json &commands);
Build build(const Json &document, const std::atomic<bool> *cancel = nullptr, GeometryCache *cache = nullptr);
Mesh geometry(const Json &specification, const std::atomic<bool> *cancel = nullptr);
Mesh volumeCsgGeometry(const Json &specification, const std::atomic<bool> *cancel = nullptr);
Mesh cableGeometry(const Json &specification, const std::atomic<bool> *cancel = nullptr);
// Stage M9 (Curves.cpp). A curve: a point list, or {"type": polyline|catmullRom|bezier|circle|rect, "points",
// "closed", "samples", "round", "radius", "size", "angle", "center", "resample"}; dims 2 (profiles) or 3 (paths;
// circle and rect lie in XZ). length[i] is the arclength at points[i] (one more entry when closed).
struct CurveSamples {
    std::vector<render::float3> points;
    std::vector<float> length;
    bool closed = false;
};
CurveSamples sampleCurve(const Json &specification, int dimensions, bool closedDefault = false);
Json curveJson(const CurveSamples &curve);
// sweep (profile along path: twist, scale, up, caps, smooth), loft (sections: profile/at/rotate/scale, samples,
// smooth, steps, caps) and lathe (profile, segments, angle, caps, smooth). extrude is a sweep along a fixed path.
Mesh sweepGeometry(const Json &specification, const std::vector<render::float3> *fixedPath = nullptr);
Mesh loftGeometry(const Json &specification);
Mesh latheGeometry(const Json &specification);
Mesh booleanMesh(const Mesh &a, const Mesh &b, const std::string &operation);
void bevelConvex(Mesh &mesh, float amount);
void smoothSubdivision(Mesh &mesh, int levels);
void modifier(Mesh &mesh, const Json &operation);
// Mesh operations of stage M2 (MeshOps.cpp): weld, smooth, displace, solidify, decimate, remesh. Returns false for
// other kinds.
bool meshOperation(Mesh &mesh, const Json &operation, const std::atomic<bool> *cancel = nullptr);
Mesh remeshVolume(const Mesh &source, int resolution, int dimension, const std::atomic<bool> *cancel = nullptr);
// Parts (stage M3, Parts.cpp): built-in part library and instance expansion (run by build before parameters).
Json builtinParts();
Json expandParts(const Json &document);
// Stage M5. Run a sandboxed Lua model script (node/material/part/clip/skin/instance/parameter/set/print) and return
// the model document it builds; `parameters` override parameter() defaults; print() lines go to *log.
Json runModelingScript(const std::string &source, const Json &parameters = Json(), Json *log = nullptr);
// Stage M5. Frame an exported GLB as a LivePatch model packet (LPMDL1, engine/livepatch/AssetPatch.h) and check a
// live target "model:TYPE[:INDEX]".
std::string livePatchModelPacket(const std::string &glb);
bool liveModelTarget(const std::string &target);
// Stage M6. Authoring viewport: preview framing (shared by the Studio preview and picking), ray pick against the bind
// pose (x, y in 0..1 of the view, y down), and 2D drag gizmos (dx, dy in view fractions) that edit one node.
render::Camera previewCamera(render::float3 low, render::float3 high, float yaw, float pitch);
render::Camera previewCamera(const Model &model, float yaw, float pitch);
struct PickHit {
    bool hit = false;
    int node = -1;
    uint32_t triangle = 0;
    float distance = 0;
    render::float3 position{}, normal{}, localNormal{};
};
PickHit pickModel(const Model &model, const render::Camera &camera, float x, float y, float aspect = 1);
Json pickJson(const Model &model, const PickHit &hit);
// Stage M7. Overall and per-node world bounds, materials and triangle counts of a built model, with warnings for
// floating parts, tiny parts and a bottom off y = 0 (checks for models generated from a description).
Json describeModel(const Model &model);
// Stage M8. Collision shapes for the Box3D wrapper (docs/physics.md): per-node and whole-model box/sphere/capsule
// fits (smallest by volume), optional welded static mesh (options.mode "mesh"); physicsBodies turns them into
// physics scene "bodies" (static: one body per part or the mesh; dynamic/kinematic: one body from "whole").
Json collisionShapes(const Model &model, const Json &options = Json());
Json physicsBodies(const Json &collision, const std::string &prefix, const std::string &motion, render::float3 origin = {});
// Stage M8. Split a node into 2..32 editable Voronoi pieces (boolean intersect of the node and a cell each) and report
// bonds between pieces whose cells share a face (for FRACTURE members/bonds). Returns {document, pieces, bonds}.
Json fractureDocument(const Json &document, const std::string &node, int pieces, uint64_t seed);
// Texture baking (4.1.0, TextureBake.cpp): build() bakes every visible node with a "bake" key from its source node
// (default itself) into its UVs and, with "lods":true, into each LOD level: normal, occlusion, curvature masks and
// procedural wear (edge wear, dirt, chips) as textures of a material copy. Returns per-node reports ("textureBakes").
Json applyTextureBakes(Model &model, const Json &document, const std::map<std::string, Mesh> &built,
                       const std::atomic<bool> *cancel = nullptr);
Json textureBakeCatalog();
// SHATTER D2. Turn a fractureDocument result into a destruction asset (engine/destruction/Asset.h, format
// "aiverse.destruction" v1): one chunk per piece with world bounds, an intact level-0 chunk (options.intact, default
// true), health from volume (healthPerCubicMeter, default 1000), bond strength from shared area
// (strengthPerSquareMeter, default 2000), mass from volume (massPerCubicMeter, default 1000), chunks at the model
// bottom anchored (or below options.anchorBelow).
Json destructionAsset(const Json &fractured, const std::string &node, const Json &options = Json());
Json gizmoEdit(const Json &document, const std::string &node, const std::string &mode, float dx, float dy, float yaw,
               float pitch);
// Stage M10: gizmo with snapping {"move": metres, "angle": degrees, "scale": step} (0 or missing = free).
Json gizmoEdit(const Json &document, const std::string &node, const std::string &mode, float dx, float dy, float yaw,
               float pitch, const Json &snap);
// Stage M10 (Edges.cpp). Modifiers: bevelEdges {amount, segments, angle, convex, concave, min, max} chamfers (segments
// 1) or rounds sharp edges of any manifold mesh; symmetrize {axis, keep, at} cuts at a plane and mirrors the kept
// half; reflect {axis} mirrors in place.
void bevelEdges(Mesh &mesh, const Json &operation);
void symmetrize(Mesh &mesh, const Json &operation);
void reflect(Mesh &mesh, const Json &operation);
// Snap a world point to the built model: options {targets: [vertex, edge, face, grid] in priority order, radius,
// grid, node (only), exclude}. Returns {kind, position, normal?, node?, distance}.
Json snapPoint(const Model &model, render::float3 point, const Json &options = Json());
// Place a node on another node's surface: options {origin, direction (ray; default nearest point), offset, align
// (default true: local +Y along the normal), forward, spin (degrees)}. Returns the edited document.
Json placeOnSurface(const Json &document, const std::string &node, const std::string &onto, const Json &options,
                    GeometryCache *cache = nullptr);
// Mirror a top-level node into a new node across a parent-space plane (axis x/y/z through the parent origin).
Json mirrorNode(const Json &document, const std::string &node, const std::string &newId, const std::string &axis);
render::quat basisRotation(render::float3 up, render::float3 forward);
std::string exportGlb(const Model &model);
Pose samplePose(const Model &model, const Json &request);
std::string exportGlb(const Model &model, const Json& assetExtras);
Json sample(const Model &model, const Json &request);
Json autoWeights(const Json &document, const Json &request);
Json generateClip(const Json &document, const Json &request);
Json duplicateParts(const Json &document, const Json &request);
Json bake(const Json &document, const Json &request);
float number(const Json &value, float fallback, const std::string &path);
float3 vector3(const Json &value, float3 fallback, const std::string &path);
void require(bool condition, const std::string &message);
} // namespace aiverse::modeling
