// Terrain grid (cell types, cliff levels, ramps, creep, resource fields, regions), pathfinding
// (A* on 8-connected cells with level/ramp rules), road graph, spatial hash. Integer/fixed only.
#pragma once
#include <algorithm>
#include "BestFirstSearch.h"
#include <chrono>
#include <limits>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "engine/data/Json.h"
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "NavMesh.h"
#include "CompositePlanner.h"
#include "CellGridSearch.h"
#include "GridStepMasks.h"
#include "CellHpa.h"
#include "CellClusterHpa.h"
#include "CellFlowField.h"
#include "PathRequestQueue.h"
#include "engine/spatial/Surface.h"
#include "engine/spatial/DenseBuckets.h"
#include <memory>

namespace aiverse::game {

enum CellFlags : uint8_t {
    kCellGround = 1,   // walkable for ground units
    kCellWater = 2,    // navigable for naval units
    kCellNoBuild = 4,  // no construction
    kCellRamp = 8,     // connects two cliff levels
    kCellRock = 16,    // rock (Dune: buildable; sand-only units can't enter)
    kCellRoad = 32,    // player road network (settlers economy): faster movement, connects buildings
};

// Terrain characters in maps:
//   '.' ground   '~' water   '#' blocked   ',' ground, no build   '=' shallow (ground+water)
//   '/' ramp     'R' rock (ground, buildable when rules require rock)   '+' road (ground)
uint8_t cellFlagsFromChar(char c);

constexpr int kMaxMapSize = 2048;   // cells per side

// Heightfield corners of big maps live in a raw file: terrain.cornersFile = "maps/<name>.r16", (w+1)*(h+1)
// int16 little-endian, row-major. Loaders read it with applyCornersFile (applyTilesToMap does it too), which
// attaches the bytes to the map JSON as terrain.cornersBlob (in memory only; never written to disk).
using ContentReader = std::function<bool(const std::string&, std::string&)>;
bool applyCornersFile(Json& map, const ContentReader& read, std::string* err);
std::string encodeCorners(const std::vector<int16_t>& corners);  // raw int16 LE bytes
bool decodeCorners(const Json& terrain, int w, int h, std::vector<int16_t>& out, std::string* err);

// Hierarchical pathfinding (HPA*) for big maps: NAV CellHpaGraph (engine/nav/CellHpa.h) over the grid's step rules.
// Derived from the grid (never hashed); clusters touched by structures / digging are rebuilt lazily.
using HpaGraph = nav::CellHpaGraph;

// HPA* on cube-sphere bodies (MapHpaSphere.cpp): NAV CellClusterTopo / CellClusterHpaGraph (engine/nav/CellClusterHpa.h).
// Clusters are kC x kC tiles of each face (the last row/column of a face may be partial); clusters touching through
// an orthogonal cell step - inside a face or across a face seam, including the three faces meeting at a cube corner -
// share a border. Topology is static per map; graphs per path layer are derived from the grid exactly like the flat
// HpaGraph (never hashed, rebuilt lazily when dirty).
using SphereHpaTopo = nav::CellClusterTopo;
using SphereHpaGraph = nav::CellClusterHpaGraph;
static_assert(SphereHpaTopo::kC == HpaGraph::kC, "flat and sphere HPA* share the cluster size");

// Flow field for one goal area (FlowField.cpp): integration values (integer cost to the goal area, the A* step
// costs 10/14 and its corner-cutting rules, slope classes through the path layer) and lazily cached directions.
// Small maps: one backward Dijkstra over the whole grid (with the A* clearance penalty). HPA* maps / bodies:
// hierarchical - a resumable reverse Dijkstra over the HPA* entrances gives each portal its cost to the goal (D);
// a cluster's values come from a Dijkstra inside the cluster seeded with its portals' D, computed only for the
// clusters units actually stand in or look into. Values are a pure function of the grid (blocks are revalidated
// against cluster change stamps and their seeds), so caching never changes results and nothing is hashed.
// The field and its algorithms are NAV (engine/nav/CellFlowField.h); FlowField.cpp binds the grid.
using FlowField = nav::CellFlowField;

// Opt-in, non-authoritative cumulative work counters. Not simulation state.
struct MapPathWorkCounter {
    uint64_t calls=0,items=0,lastNs=0,totalNs=0;
};
struct MapPathTelemetry {
    uint64_t cellInvalidations=0;
    MapPathWorkCounter flatHpa,flowFull,flowCluster;
    std::vector<int> recentCellIds,lastHpaClusterIds;
    uint8_t lastHpaLayer=0;
};
// A findPath request (exact endpoints and options): the key of the map grid's path request queue.
struct MapPathKey {
    int64_t from[3]{}, to[3]{};
    int32_t maxNodes = 40000;
    uint8_t layer = 0, clearance = 0, soft = 0;
    bool operator<(const MapPathKey& o) const {
        for (int i = 0; i < 3; ++i) { if (from[i] != o.from[i]) return from[i] < o.from[i]; if (to[i] != o.to[i]) return to[i] < o.to[i]; }
        if (maxNodes != o.maxNodes) return maxNodes < o.maxNodes;
        if (layer != o.layer) return layer < o.layer;
        if (clearance != o.clearance) return clearance < o.clearance;
        return soft < o.soft;
    }
};

// One findPath split into parts (MapGrid::beginPath / stepPath): the request, then the A* stage in progress.
struct MapPathJob {
    Vec3 from{}, to{};
    uint8_t layer = 0;
    int maxNodes = 40000, clear = 0;
    bool soft = false;
    // filled by beginPath
    int sx = 0, sy = 0, gx = 0, gy = 0, pathClear = 0, endA = -1, endB = -1;
    bool goalOk = false, pathSoft = false;
    nav::CellSearchScratch ownScratch;
    nav::CellSearchScratch* scratch = nullptr;
    nav::CellAStarQuery q;
    // the answer
    std::vector<Vec3> out;
    bool found = false;
};

struct MapGrid {
    int w = 0, h = 0;
    // Planet maps (world block): the cube-sphere faces of every body stacked as rows (Surface.h). Null on flat
    // maps, where every function below keeps its classic behaviour bit for bit.
    std::shared_ptr<const Surface> surf;
    // Derived projection of opted-in NEREID mean sea; 0 means legacy body.
    std::vector<Real> planetSeaRadii;
    Real liveSeaRadius(int body) const {return body>=0&&size_t(body)<planetSeaRadii.size()?planetSeaRadii[size_t(body)]:Real{};}
    bool sphere() const { return surf != nullptr; }
    std::vector<uint8_t> flags;
    std::vector<int8_t> level;      // cliff level 0..9
    std::vector<int16_t> height;    // fine height in 1/16 units (visual + editor)
    // Heightfield terrain: heights at cell corners, (w+1)*(h+1), 1/16 units, row-major (corner (x,y) =
    // top-left corner of cell (x,y)). Empty = no heightfield (flat / cliff-level maps). Map JSON:
    // terrain.corners. Simulation use is governed by rules terrain.model (see docs/terrain.md).
    std::vector<int16_t> corner;
    bool hasCorners() const { return !corner.empty(); }
    int cornerIndex(int x, int y) const { return y * (w + 1) + x; }
    // Heightfield simulation (rules terrain.model "heightfield" + corners): set by enableHeightfield().
    // Heights are corner / 16 world units. slope: per cell steepness (rise per cell, 1/256 units, derived).
    bool hf = false;
    std::vector<uint16_t> slope;
    uint16_t slopeLimit[16] = {};   // [0]: ground default, [k]: slope class k (layer bits 4..7)
    uint16_t sandLimit = 0, buildLimit = 0;
    static uint16_t slopeUnits(Real risePerCell);  // Fixed -> 1/256 units, saturating
    void enableHeightfield(Real levelHeight);      // derives slope + cliff levels (floor(h / levelHeight))
    Real surfaceHeight(Real x, Real z) const;    // bilinear on corners (0 without corners)
    Real cellHeight(int x, int y) const;           // centre of the cell: mean of its 4 corners
    Vec3 gradient(Real x, Real z) const;          // dh/dx, 0, dh/dz of the cell under (x, z)
    uint16_t slopeLimitFor(uint8_t layer) const {
        const int cls = layer >> 4;
        return cls ? slopeLimit[cls] : (layer & 8) ? sandLimit : slopeLimit[0];
    }
    std::vector<uint16_t> blocked;  // structures covering the cell
    std::vector<uint8_t> creep;     // >0: creep present
    std::vector<int16_t> fieldRes;  // resource id of the field in this cell, -1 none
    std::vector<Real> fieldAmt;
    std::vector<int16_t> region;    // region index, -1 none
    // dungeon / territory layers
    std::vector<uint8_t> dig;       // diggable kind + 1 (0: not diggable); such cells are solid until dug
    std::vector<Real> digHp;       // remaining hardness
    std::vector<uint8_t> digMark;   // bit (slot-1): marked for digging by that player
    std::vector<uint8_t> territory; // owner slot of the cell (0: nobody) - DK floor, territory-war front
    std::vector<uint8_t> wall;      // owner slot of a reinforced (fortified) rock cell, 0 plain rock: others may not dig it (territory.fortify)
    bool airSolid = false;          // rules movement.airOverRock = false: the air layer only crosses open cells (no flight over rock)
    std::vector<int16_t> room;      // painted room type on the cell, -1 none (owner = territory)
    std::vector<uint8_t> foundation; // owner slot of the concrete on the cell (0: bare); empty without rules "foundation"
    // pathing helpers (not part of the hashed state: derived from it)
    std::vector<uint8_t> clearance; // ground cells: Chebyshev distance to the nearest non-walkable cell (capped)
    bool clearanceDirty = true;
    std::vector<uint8_t> soft;      // per cell: stationary friendly units (soft obstacles for surround paths)
    std::vector<int32_t> softCells; // cells set in `soft` (cleared each tick without a whole-map pass)
    void clearSoft() { for (int32_t i : softCells) soft[size_t(i)] = 0; softCells.clear(); }
    void markSoft(int x, int y) { uint8_t& s = soft[size_t(index(x, y))]; if (!s) { s = 1; softCells.push_back(index(x, y)); } }

    void init(int width, int height_);
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    int index(int x, int y) const { return y * w + x; }
    bool passable(int x, int y, uint8_t layer) const;
    // Can a unit step from (x0,y0) to the neighbour (x1,y1)? Checks cliffs/ramps.
    bool canStep(int x0, int y0, int x1, int y1, uint8_t layer) const;
    int levelAt(int x, int y) const { return inside(x, y) ? level[size_t(index(x, y))] : 0; }
    bool passableAt(Vec3 p, uint8_t layer) const { int x, y; cellXY(p, x, y); return passable(x, y, layer); }
    int cellX(Real x) const { return int(x.floorInt()); }
    int cellY(Real z) const { return int(z.floorInt()); }
    Vec3 cellCenter(int x, int y) const { if (surf) return surf->cellCenter(index(x, y)); return {Real::fromInt(x) + Real::fromRatio(1, 2), Real{}, Real::fromInt(y) + Real::fromRatio(1, 2)}; }
    void block(int x0, int y0, int fw, int fh, int delta);
    void setPathTelemetryEnabled(bool enabled){pathTelemetryEnabled_=enabled;if(!enabled)pathTelemetry_={};}
    const MapPathTelemetry& pathTelemetry()const noexcept{return pathTelemetry_;}
    size_t dirtyFlatHpaClusters()const{
        size_t count=0;for(const auto& graph:hpa_)count+=size_t(std::count(graph.dirty.begin(),graph.dirty.end(),uint8_t(1)));return count;
    }
    void cellChanged(int x, int y);  // terrain of a cell changed at runtime (digging): refresh derived pathing data
    void invalidateSphereTerrain() {
        invalidatePathing();
        for(auto& g:sphereHpa_){std::fill(g.dirty.begin(),g.dirty.end(),uint8_t(1));g.anyDirty=true;}
        ++flowStamp_;
        std::fill(flowClusterStamp_.begin(),flowClusterStamp_.end(),flowStamp_);
    }
    void invalidatePathing() { pathRequests_.clearCache(); ++pathEpoch_; clearanceDirty = true; for (auto& G : hpa_) { std::fill(G.dirty.begin(), G.dirty.end(), uint8_t(1)); G.anyDirty = true; } for (auto& n : nav_) n.mesh.markAllDirty(); hybrid_.clear(); }   // after loading a save
    bool areaBuildable(int x0, int y0, int fw, int fh) const;  // ground, no-build-free, unblocked, flat
    // clearance: cells needed around the path for a body of that size (0 = any walkable cell); narrower
    // cells cost more instead of being forbidden. soft: also route around cells marked in `soft`.
    bool findPath(Vec3 from, Vec3 to, uint8_t layer, std::vector<Vec3>& out, int maxNodes = 40000, int clearance = 0, bool soft = false);
    void updateClearance();
    // findPath in parts (asynchronous paths): beginPath runs everything up to the plain A* stage (straight lines,
    // navigation mesh, composite, HPA*, planets) and returns true when that already answered; otherwise stepPath
    // continues the A* with a budget of settled cells per call (true when done, path in j.out / j.found). findPath is
    // beginPath + one unbounded stepPath, so the parts give the same path bit for bit as long as the grid does not
    // change in between. scratch: A* state to use (null: the job's own, for jobs kept across ticks).
    bool beginPath(MapPathJob& j, nav::CellSearchScratch* scratch = nullptr);
    bool stepPath(MapPathJob& j, size_t budget);
    // GPU batches of the A* stage (NAV GpuCellSearch): the step table of a begun job (octile heuristic to cell
    // (j.gx, j.gy) on a w-wide grid, start (j.sx, j.sy), j.maxNodes settles), and the finish from the cells it returns.
    nav::CellStepTable pathStepTable(const MapPathJob& j);
    void finishPathCells(MapPathJob& j, const std::vector<int>& cells, bool found);
    // Path requests (NAV PathRequestQueue): requestPath queues a findPath; servePathRequests(tick) runs the queue:
    // by priority (with aging), at most maxActive searches in flight, budgetPerTick settled A* cells per tick (a long
    // search continues next tick, urgent requests overtake it; navigation mesh / HPA* / planet stages run whole when
    // a request starts), repeats served from a cache. Any block / cellChanged / reload restarts searches in flight and
    // drops the cache, so every completion equals a direct findPath on the tick it completes, bit for bit. Soft
    // requests (they read per-tick soft cells) run whole when they start and are never cached. status(id) /
    // cancel(id) / setPriority(id) on pathRequests(). A runtime service, not simulation state: a loaded save starts
    // with an empty queue.
    using PathRequests = nav::PathRequestQueue<MapPathKey, std::vector<Vec3>, MapPathJob>;
    uint32_t requestPath(Vec3 from, Vec3 to, uint8_t layer, int32_t priority, uint64_t tick, int maxNodes = 40000, int clearance = 0, bool soft = false) {
        MapPathKey k;
        k.from[0] = q16(from.x); k.from[1] = q16(from.y); k.from[2] = q16(from.z);
        k.to[0] = q16(to.x); k.to[1] = q16(to.y); k.to[2] = q16(to.z);
        k.maxNodes = maxNodes; k.layer = layer; k.clearance = uint8_t(std::clamp(clearance, 0, 255)); k.soft = soft ? 1 : 0;
        return pathRequests_.submit(k, priority, tick, !soft);
    }
    static MapPathJob pathJobOf(const MapPathKey& k) {
        MapPathJob j;
        j.from = {fromQ16(k.from[0]), fromQ16(k.from[1]), fromQ16(k.from[2])};
        j.to = {fromQ16(k.to[0]), fromQ16(k.to[1]), fromQ16(k.to[2])};
        j.layer = k.layer; j.maxNodes = k.maxNodes; j.clear = k.clearance; j.soft = k.soft != 0;
        return j;
    }
    uint64_t pathVersion() const { return (uint64_t(pathEpoch_) << 32) | flowStamp_; }
    std::vector<PathRequests::Completion> servePathRequests(uint64_t tick) {
        return pathRequests_.tickJobs(tick, pathVersion(),
            [&](const MapPathKey& k, MapPathJob& j, uint32_t& work) {
                const MapPathJob init = pathJobOf(k);
                j.from = init.from; j.to = init.to; j.layer = init.layer; j.maxNodes = init.maxNodes; j.clear = init.clear; j.soft = init.soft;
                work = 1;
                if (beginPath(j)) return true;
                if (j.soft) { stepPath(j, SIZE_MAX); work += uint32_t(std::min<size_t>(j.q.settled(), UINT32_MAX - 1)); return true; }
                return false;
            },
            [&](MapPathJob& j, uint32_t budget, uint32_t& work) {
                const size_t before = j.q.settled();
                const bool done = stepPath(j, budget);
                work = uint32_t(j.q.settled() - before);
                return done;
            },
            [](MapPathJob& j, std::vector<Vec3>& out) { out = std::move(j.out); return j.found; });
    }
    PathRequests& pathRequests() { return pathRequests_; }
    bool stepAllowed(int cx, int cy, int nx, int ny, uint8_t layer) const { return stepOk(cx, cy, nx, ny, layer); }
    void prepareHpa(uint8_t layer) { if (bigMap()) hpaRefresh(hpaFor(layer)); } // build at load, not mid-match
    // Big maps (w*h >= hpaMinCells): long paths go through the HPA* graph and are refined with A*.
    int hpaMinCells = 256 * 256;
    bool bigMap() const { return !surf && w * h >= hpaMinCells; }
    bool flatHierarchy() const { return !surf && (bigMap() || pathMode == kPathHybrid); }   // HPA* graph in use (flow fields)
    int hpaStats[2] = {};  // queries answered by HPA*, fallbacks to plain A* (diagnostics only)
    // Path modes (rules / map movement.pathfinding; flat maps; planets always use the grid / HPA*):
    //  grid    - A* / HPA* on cells (default);
    //  navmesh - engine/nav: passable cells of a path layer merged into rectangles, A* over them + funnel = any-angle;
    //  hybrid  - DEPRECATED name, kept for existing rules / maps: the NAV composite planner (engine/nav/CompositePlanner.h)
    //            with one region per HPA* cluster (the clusters also drive flow fields at any map size): open clusters
    //            take navmesh legs, maze clusters (more than hybridMazeRatio rectangles per cell) grid A* legs; regions
    //            are joined at the HPA* border entrances, legs are cached per cluster and the route is string-pulled.
    // Meshes are derived from the grid like HPA* (never hashed; block / cellChanged mark tiles dirty, the next query
    // refreshes them). Searches a mesh can't answer (start or goal off it, no connection within the budget, `soft`
    // surround paths) fall back to the grid search.
    enum PathMode : uint8_t { kPathGrid = 0, kPathNavMesh = 1, kPathHybrid = 2 };
    uint8_t pathMode = kPathGrid;
    Real hybridMazeRatio = Real::fromRatio(15, 100);
    int navStats[2] = {};  // queries answered by the navmesh / hybrid, fallbacks to the grid (diagnostics only)
    void setPathMode(uint8_t mode) { if (mode != pathMode) { pathMode = mode; nav_.clear(); hybrid_.clear(); } }
    void prepareNavMesh(uint8_t layer) { if (pathMode != kPathGrid && !surf) navFor(layer); if (pathMode == kPathHybrid && !surf) hpaRefresh(hpaFor(layer)); }   // build at load, not mid-match
    const nav::Mesh* navMeshFor(uint8_t layer);   // tests / tools: the layer's mesh, refreshed (null on planets / off)
    // ---- flow fields (FlowField.cpp). Index results are valid until the next flowHousekeeping().
    int flowFind(int goalCell, int radius, uint8_t layer, int clear) const;   // clear is ignored for hierarchical fields
    bool flowHierFor(int cell) const;                   // fields toward this goal cell are hierarchical (HPA* map / body)
    // Finds or creates the field for a goal area (cells within `radius` cells of the goal cell, passable for the
    // layer; grows up to 6 rings when none is). -1: no passable goal cell.
    int flowAcquire(Vec3 goal, int radius, uint8_t layer, int clear, uint32_t tick);
    // Waypoints for a unit at `from` following field fi toward `goalPos` (string-pulled descent, or the goal itself
    // when the straight line is walkable). false: the unit's cell can't reach the goal area. arrived: in the area.
    bool flowSteer(int fi, Vec3 from, Vec3 goalPos, std::vector<Vec3>& out, bool& arrived);
    uint32_t flowValue(int fi, int cell);               // integration value of a cell (kInf: unreachable)
    int flowDir(int fi, int cell);                      // best neighbour k (-1 none)
    void flowHousekeeping();                            // LRU eviction of unreferenced fields beyond the budget
    void flowResetRefs() { for (auto& f : flows_) f.refs = 0; }
    void flowRef(int fi, uint32_t tick) { flows_[size_t(fi)].refs++; flows_[size_t(fi)].lastUse = tick; }
    FlowField& flow(int fi) { return flows_[size_t(fi)]; }
    size_t flowCount() const { return flows_.size(); }
    size_t flowBytes() const;
    void flowDropAll() { flows_.clear(); }              // tests: forces full rebuilds
    // Tests: optimal A* cell path (unbounded, no clearance) and its 10/14 cost; -1 when none.
    int64_t astarCellCost(int s, int g, uint8_t layer, std::vector<int>* cells = nullptr);
    size_t flowBudgetBytes = size_t(32) << 20;
    bool blockedGoalNearest = false;   // rules / map movement.blockedGoals: "nearest" (flat maps; planets always do)
    int flowMaxFields = 64;
    // diagnostics (benchmarks): when set, time spent in path searches / field work is added to pathNs
    std::function<int64_t()> clockNs;
    int64_t pathNs = 0;

    // Planets: bodies with at least this many cells (6 N^2) use HPA* for long paths (0 forces it on every body;
    // headless --planet-hpa / AIVERSE_PLANET_HPA=1). Same threshold as the flat 256x256.
    int sphereHpaMinCells = 256 * 256;
    bool sphereHpaBody(int body) const;
    void prepareHpaSphere(uint8_t layer);   // build the graph now (match start) for the active bodies
    // Tests / diagnostics: a digest of the planet HPA* graph of a layer (entrances, partners, costs), after
    // bringing it up to date; resetHpaSphere() drops every graph (the next query rebuilds from scratch).
    uint64_t hpaSphereDigest(uint8_t layer);
    void resetHpaSphere() { sphereHpa_.clear(); }
    // A path given as grid cells (start..goal) on a planet, without string pulling: HPA* (true) or plain A*.
    bool sphereCellPath(int s, int g, uint8_t layer, bool hpa, std::vector<int>& cells, int maxNodes = 1 << 30);
    static int clearanceFor(Real radius);  // body radius -> cells of clearance
    bool lineWalkable(int x0, int y0, int x1, int y1, uint8_t layer) const;
    bool nearestPassable(int& x, int& y, uint8_t layer, int radius = 12) const;

    // ---- position <-> cell on any surface (flat: cellX/cellY of p.x/p.z). Grid cell index or -1.
    int cellOf(Vec3 p) const {
        if (surf) return surf->cellAt(p);
        const int x = cellX(p.x), y = cellY(p.z);
        return inside(x, y) ? index(x, y) : -1;
    }
    bool cellXY(Vec3 p, int& x, int& y) const {      // false: outside the map (x, y still set on flat maps)
        if (!surf) { x = cellX(p.x); y = cellY(p.z); return inside(x, y); }
        const int c = surf->cellAt(p);
        x = c < 0 ? -1 : c % w; y = c < 0 ? -1 : c / w;
        return c >= 0;
    }
    Vec3 centerOf(int c) const { return surf ? surf->cellCenter(c) : cellCenter(c % w, c / w); }
    int offsetCell(int c, int dx, int dy) const {    // cell at a grid offset (across seams on spheres), -1 none
        if (c < 0) return -1;
        if (surf) return surf->offset(c, dx, dy);
        const int x = c % w + dx, y = c / w + dy;
        return inside(x, y) ? index(x, y) : -1;
    }
    // One step between neighbouring cells (8-connected, no corner cutting); on spheres via the neighbour table.
    bool canMoveCells(int c0, int c1, uint8_t layer) const;
    bool canMoveDir(int c0, int k, uint8_t layer) const;   // sphere: step to neighbour k (Surface::kDx/kDy order)
    // Sphere: derives slopes / cliff levels from the bodies' face corners (rules terrain.model heightfield).
    void enableSphereHeights(Real levelHeight);

private:
    bool pathTelemetryEnabled_=false;
    MapPathTelemetry pathTelemetry_{};
    using TelemetryClock=std::chrono::steady_clock;
    TelemetryClock::time_point pathWorkStart()const{return pathTelemetryEnabled_?TelemetryClock::now():TelemetryClock::time_point{};}
    void recordPathWork(MapPathWorkCounter& work,size_t items,TelemetryClock::time_point start){
        if(!pathTelemetryEnabled_)return;
        const auto add=[](uint64_t a,uint64_t b){return a+std::min(std::numeric_limits<uint64_t>::max()-a,b);};
        work.calls=add(work.calls,1);work.items=add(work.items,uint64_t(items));
        work.lastNs=uint64_t(std::max<int64_t>(0,std::chrono::duration_cast<std::chrono::nanoseconds>(TelemetryClock::now()-start).count()));
        work.totalNs=add(work.totalNs,work.lastNs);
    }
    bool findPathSphere(Vec3 from, Vec3 to, uint8_t layer, std::vector<Vec3>& out, int maxNodes, int clear, bool soft);
    bool astarSphere(int s, int g, uint8_t layer, int maxNodes, std::vector<int>& cells);
    bool lineWalkableSphere(int a, int b, uint8_t layer) const;
    void updateClearanceSphere();
    bool hpaPathSphere(int s, int g, uint8_t layer, std::vector<int>& cells);
    SphereHpaGraph& hpaSphereFor(uint8_t layer);
    void hpaSphereRefresh(SphereHpaGraph& G);
    void markSphereDirty(int cell);
    std::shared_ptr<const SphereHpaTopo> sphereTopo_;
    // flow fields
    std::vector<FlowField> flows_;
    uint32_t flowStamp_ = 1;                 // bumps on every grid change (block / cellChanged)
    std::vector<uint32_t> flowClusterStamp_; // per HPA* cluster (flat or sphere): stamp of its last change
    using FlowGraphView = nav::CellFlowGraphView;
    friend struct MapFlowModel;                              // FlowField.cpp: binds the grid to NAV flow fields
    FlowGraphView flowGraph(uint8_t layer);                  // the HPA* graph of the layer, brought up to date
    void flowTouch(int cell);
    void flowValidate(FlowField& f);
    void flowSeeds(FlowField& f) const;
    void flowBuildFull(FlowField& f);
    int flowBlock(FlowField& f, int c);
    int flowClusterOf(int cell) const;
    int flowClusterCount() const;
    void flowClusterRect(int c, int& x0, int& y0, int& cw, int& ch) const;
    int flowLocalIndex(int c, int cell) const;
    int flowNeighbor(int x, int k) const;                    // grid cell or -1
    bool flowStepInto(int v, int u, uint8_t layer, bool& diag) const;   // step v -> u legal? (diag: diagonal step)
    bool flowStepTo(int x, int k, uint8_t layer) const;      // step x -> neighbour k legal?
    bool flowLine(int a, int b, uint8_t layer) const;        // walkable straight line between two cells
    // Backward Dijkstra (cost of reaching the seeds) inside cluster c (c < 0: the whole grid).
    void flowLocal(int c, const std::vector<std::pair<int32_t, uint32_t>>& seeds, uint8_t layer, int clear, std::vector<uint32_t>& val) const;
    std::vector<SphereHpaGraph> sphereHpa_;
    struct NavLayer { uint8_t layer = 0; nav::Mesh mesh; };
    std::vector<NavLayer> nav_;
    bool hybridNoRoute_ = false;   // this query: the composite planner found no route (the HPA* graph would not either)
    struct HybridLayer { uint8_t layer = 0; int clear = 0; nav::CompositeLegCache legs; };   // derived (never hashed)
    std::vector<HybridLayer> hybrid_;
    nav::Mesh& navFor(uint8_t layer);
    void navDirty(int x0, int y0, int x1, int y1) { for (auto& n : nav_) n.mesh.markDirty(x0, y0, x1, y1); stepMasksDirty(x0, y0, x1, y1); }
    // Step masks of the flat grid A* (GridStepMasks.h, docs/simd.md): one byte per cell and movement layer, bit k =
    // flatSteps' canStep / no-corner-cutting test for move k. Derived and never hashed; rebuilt lazily for the dirty
    // rectangles that block / cellChanged report (navDirty: the changed cells and the ring around them), fully after
    // init, heightfield setup or invalidatePathing. Sphere grids (astarSphere, bit k = canMoveDir) keep a list of
    // the reported cells instead and rebuild the masks of the cells within two neighbour rings of each, since
    // flat rectangles do not follow the seams. nullptr: no cache (inconsistent planes).
    struct StepMaskCache {
        uint8_t layer = 0;
        uint16_t slopeLimit = 0;
        int dx0 = 0, dy0 = 0, dx1 = -1, dy1 = -1;   // dirty rectangle (inclusive), empty when dx0 > dx1
        std::vector<int32_t> dirtyCells;           // sphere grids: reported cells
        bool full = false;                         // sphere grids: rebuild every cell
        std::vector<uint8_t> pass, ramp, mask;
    };
    struct StepMaskKey {
        uint32_t epoch = 0; int w = 0, h = 0; bool hf = false, airSolid = false, valid = false;
        const void* topo = nullptr;   // sphere neighbour table
        bool operator==(const StepMaskKey&) const = default;
    };
    mutable std::vector<StepMaskCache> stepMasks_;
    mutable StepMaskKey stepMaskKey_;
    const uint8_t* stepMasksFor(uint8_t layer) const;
    const uint8_t* sphereStepMasksFor(StepMaskCache* c, uint8_t layer, uint16_t limit) const;
    void stepMasksDirty(int x0, int y0, int x1, int y1) {
        if (surf) {
            const size_t cap = size_t(w) * size_t(h) / 8 + 64;
            for (auto& c : stepMasks_) {
                if (c.full) continue;
                for (int y = std::max(0, y0); y <= std::min(h - 1, y1); ++y)
                    for (int x = std::max(0, x0); x <= std::min(w - 1, x1); ++x) c.dirtyCells.push_back(int32_t(index(x, y)));
                if (c.dirtyCells.size() > cap) { c.full = true; c.dirtyCells.clear(); }
            }
            return;
        }
        for (auto& c : stepMasks_) {
            if (c.dx0 > c.dx1) { c.dx0 = x0; c.dy0 = y0; c.dx1 = x1; c.dy1 = y1; continue; }
            c.dx0 = std::min(c.dx0, x0); c.dy0 = std::min(c.dy0, y0); c.dx1 = std::max(c.dx1, x1); c.dy1 = std::max(c.dy1, y1);
        }
    }
    void stepMasksReset() { stepMasks_.clear(); stepMaskKey_ = {}; }
    bool navPath(Vec3 from, Vec3 to, int sx, int sy, uint8_t layer, int maxNodes, int clear, std::vector<Vec3>& out);
    bool hybridPath(Vec3 from, Vec3 to, int sx, int sy, int gx, int gy, uint8_t layer, int maxNodes, int clear, std::vector<Vec3>& out);
    bool hpaRoute(int sx, int sy, int gx, int gy, uint8_t layer, std::vector<int>& way);   // abstract waypoints (cells)
    int pathClear_ = 0;
    bool pathSoft_ = false;
    int pathEndA_ = -1, pathEndB_ = -1;
    bool lineOk(int x, int y) const;
    bool stepOk(int cx, int cy, int nx, int ny, uint8_t layer) const { // one 8-neighbour move, no corner cutting
        if (!canStep(cx, cy, nx, ny, layer)) return false;
        if (nx == cx || ny == cy) return true;
        return canStep(cx, cy, nx, cy, layer) && canStep(cx, cy, cx, ny, layer) && canStep(nx, cy, nx, ny, layer) && canStep(cx, ny, nx, ny, layer);
    }
    void updateClearanceRect(int x0, int y0, int x1, int y1);
    // A* on cells from (sx,sy) towards (gx,gy); `cells` = start..goal (or the closest reached cell). True if found.
    bool astarCells(int sx, int sy, int gx, int gy, uint8_t layer, int maxNodes, std::vector<int>& cells);
    // HPA*: abstract route (start, entrances..., goal) refined into cells. False: no route (caller falls back).
    bool hpaPath(int sx, int sy, int gx, int gy, uint8_t layer, std::vector<int>& cells);
    HpaGraph& hpaFor(uint8_t layer);
    void hpaRefresh(HpaGraph& G);
    std::vector<HpaGraph> hpa_;
    PathRequests pathRequests_{nav::PathQueueConfig{4096, 30, 256, 4}};   // requestPath / servePathRequests
    uint32_t pathEpoch_ = 0;             // bumps on invalidatePathing (reload): restarts queued searches
    template <class Relax> void flatSteps(int cur, uint8_t layer, Relax&& relax) const;
    void finishPath(MapPathJob& j, const std::vector<int>& cells, bool found);
    nav::CellSearchScratch cellSearch_;   // NAV cellAStar state, reused across searches
};

struct RoadGraph {
    std::vector<Entity> nodes;
    std::vector<std::vector<uint16_t>> adj;
    bool empty() const { return nodes.empty(); }
    int nodeOf(Entity e) const;
    std::vector<uint16_t> path(World& w, int from, int to) const;
};

// GameCore adapter: Surface owns spherical topology; SPATIUM owns storage
// and ordered bucket traversal. Keep inherited save fields unchanged.
struct SpatialHash : spatial::DenseBuckets<Entity> {
    std::shared_ptr<const Surface> surf;
    void reset(int worldW, int worldH, int cellSize = 4);
    void insert(Entity e, Vec3 p);
    template <class Fn> void query(Vec3 p, Real radius, Fn&& fn) const {
        if (surf) {
            thread_local std::vector<int32_t> nearBuckets;
            surf->bucketsAround(p, radius, nearBuckets);
            queryBuckets(nearBuckets, fn);
            return;
        }
        queryPlanar(p.x.floorInt(), p.z.floorInt(), radius.floorInt(), fn);
    }

};

} // namespace aiverse::game
