// Ground overlays of the unit view, drawn as separate passes on top of the terrain (they never touch
// the terrain mesh and only read the simulation):
//   territory  owner colour on the ground + glowing border along territory edges, room floor tint
//   dig        diggable rock as raised blocks with walls, gold / gem veins per diggable kind, the local
//              player's dig marks and digging progress; dug cells disappear
//   lanes      garrison lanes (GameState::lanes) and map roads between buildings as soft ribbons
//   roads      road cells (map '+', player road networks) as road surfaces with joins and curved corners
// Everything is placed with GameView::heightAt and drawn through Renderer3D's lit pipeline (sun
// shadows + point lights). Geometry is rebuilt only when the layers it shows change: the territory /
// dig / room / road layers are compared against a fog-of-war memory (what the viewer last saw) a few
// times per second while GameState::territoryDirty is set, lanes when the lane signature changes.
//
// Look: optional visual `terrain` block in rules.json and/or game.json (game.json wins per key):
//   "terrain": { "territory": {...}, "dig": {...}, "lanes": {...}, "roads": {...} }  (any block may be false)
// Keys are documented in docs/game-format.md ("Terrain overlays"). Without them: built-in defaults.
// Quality: MaterialQuality::Low (weak Android GPUs) drops the glow pulse, vein crystals, side lanes
// and road edge/cobble geometry; AIVERSE_GROUNDFX=low|high overrides for testing.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../render/Renderer3D.h"
#include "../../render/TextureCache.h"
#include "../../render/NativePresentationRetirement.h"
#include "../../render/RenderDeviceLifetime.h"
#include "../../render/SunShadowGroundSource.h"
#include "../../game/GameData.h"
#include "../../game/MapGrid.h"

namespace aiverse::render { class NativeMeshBatch; }

namespace aiverse::game {

struct GameScene;
class GameView;

class GameGroundFx {
public:
    struct Tex {                       // optional world-space texture of a layer (TextureCache::resolve)
        std::string path;
        float scale = 2, strength = 1; // world units per repeat, mix with the vertex colour
        render::TextureRef ref;
    };
    struct TerritoryLook {
        bool on = true;
        float fill = 0.28f;            // alpha of the owner colour on owned cells
        float border = 0.26f;          // glow width (cells)
        float glow = 0.85f;            // emissive strength of the border
        bool pulse = true;             // animated border (high quality only)
        bool smooth = false;           // interpolated ownership field instead of square floor tiles
        float transition = 0.2f, lift = 0.045f;
        std::vector<render::float3> colors;            // per player slot (index 0 = slot 1); default playerColor
        std::map<std::string, render::float3> rooms;   // room id -> floor tint
        float roomFill = 0.5f;
        Tex tex;
    };
    struct DigKind { render::float3 rock, vein; int style = 0; /*0 plain, 1 vein, 2 gem*/ float glow = 0.5f; };
    struct DigLook {
        bool on = true;
        float height = 1.15f;          // keep below the fog-of-war sheet (1.3)
        render::float3 mark{1.0f, 0.80f, 0.22f};
        bool progress = true;
        std::vector<DigKind> kinds;    // per Rules::diggables index
        Tex tex;                       // rock texture (top and walls, triplanar)
    };
    struct LaneLook {
        bool on = true;
        render::float3 color{0.74f, 0.63f, 0.44f}, edge{0.50f, 0.40f, 0.27f};
        float alpha = 0.75f, width = 0; // width 0: covers every lane of a pair
        bool sideLanes = false;         // thin tracks for the offset lanes (high quality only)
        bool all = false;               // false: skip a lane that runs through a third building
        Tex tex;
    };
    struct RoadLook {
        bool on = true;
        render::float3 color{0.72f, 0.63f, 0.48f}, edge{0.40f, 0.33f, 0.24f};
        float width = 0.7f, alpha = 0.96f;
        bool cobbles = true;
        Tex tex;
    };
    struct ConcreteLook {              // foundation cells (rules "foundation": concrete slabs)
        bool on = true;
        render::float3 color{0.56f, 0.55f, 0.52f}, seam{0.30f, 0.29f, 0.27f};
        float alpha = 1.0f;
        Tex tex;
    };

    void setGpuDeviceLease(render::RenderDeviceLifetime::Lease lease) {gpuDeviceLease_=std::move(lease);}
    void init(gfx::Device& dev, const Rules& rules, const render::FileReader& read, const std::string& contentBase);
    // Explicit safe teardown when the caller has not yet established RHI
    // completion. A failed barrier preserves the published GPU owner.
    bool shutdownAfterGpuIdle(gfx::Device& dev);
    void shutdown(gfx::Device& dev);
    bool ownsGpuResources() const noexcept {return dev_!=nullptr;}
    // Poll only at the host pre-render retirement boundary, never in a draw.
    bool collectRetiredMeshBuffers(gfx::Device& dev) {
        checkGpuDevice(dev);
        return retiredMeshes_.collect(dev);
    }
    size_t pendingMeshGpuRetirements() const noexcept {
        return retiredMeshes_.pending();
    }
    uint64_t stateRevision() const noexcept {return publicationRevision_;}
    void invalidate() { geomDirty_ = true; ++publicationRevision_; }   // terrain rebuilt (heights may have changed): rebuild geometry
    // Map roads / lanes between buildings are drawn here (GameView skips its flat road quads).
    bool drawsLinks() const { return lane_.on && pipe_.valid(); }
    // The terrain leaves diggable cells flat when these blocks are drawn instead.
    bool drawsDig() const { return dig_.on && rules_ && !rules_->diggables.empty(); }
    // Stage GroundFX mesh uploads and CPU scene memory without mutating any
    // published state. The returned opaque owner destroys private RHI buffers
    // when abandoned. Suitable for the generic OwnerPrepareCommit coordinator.
    class PreparedFrame;
    std::shared_ptr<PreparedFrame> prepareFrame(
        render::Renderer3D& r, const GameScene& s, double time,
        const std::vector<uint8_t>* vision, const MapGrid& grid,
        const GameView& view);
    // Stage a CPU-only map reset without requiring a camera, scene, clock,
    // or visibility mask. A candidate carries no new GPU meshes; its commit
    // retires old map meshes and lane ribbons with normal completion tokens.
    // Visible chunks are then filled by prepareFrame on the first primary
    // camera. This lets synchronous editor buildTerrain join the same
    // topology cohort as Roads/Shores/Fog.
    std::shared_ptr<PreparedFrame> prepareMapReset(
        const MapGrid& grid,bool forceSameSize=false);
    // Scene-aware topology preparation: fill the PRIVATE map-reset clone
    // directly, before publishing Terrain/Roads/Shore/Fog. All visible
    // GroundFX chunks use the caller's scoped unpublished surface policy.
    // The camera is already configured with Renderer3D::beginScene().
    std::shared_ptr<PreparedFrame> prepareMapSceneFrame(
        render::Renderer3D& renderer,const GameScene& scene,double time,
        const std::vector<uint8_t>* vision,const MapGrid& grid,
        const GameView& view,bool forceSameSize=false);
    bool mapMatches(int w,int h) const noexcept {
        return gridW_==w && gridH_==h && !invalid_;
    }
    void commitFrame(std::shared_ptr<PreparedFrame> candidate) noexcept;
    // Explicit finite full-occupancy proof; unpublished candidate is only
    // inspected, never drawn or retained by this receipt.
    bool appendSunVsmBounds(render::SunVsmEnvelopeBuilder&,const render::Renderer3D&,
        const MapGrid&,const std::shared_ptr<PreparedFrame>& candidate={})const;
    // Draws the current published snapshot; no mesh rebuild or visibility scan.
    void drawCandidate(const std::shared_ptr<PreparedFrame>& frame,
        render::Renderer3D& r,const GameScene& s,double time,
        const std::vector<uint8_t>* vision,const MapGrid& g,const GameView& v);
    void drawPrepared(render::Renderer3D& r, const GameScene& s,
                      double time, const std::vector<uint8_t>* vision,
                      const MapGrid& grid, const GameView& view);
    // Standalone legacy caller uses the same prepare / publish / draw pipeline.
    void draw(render::Renderer3D& r, const GameScene& s, double time,
              const std::vector<uint8_t>* vision, const MapGrid& grid,
              const GameView& view);
    // Looks as configured (planet overlays reuse them: GamePlanetGroundFx).
    const TerritoryLook& territoryLook() const { return terr_; }
    const RoadLook& roadLook() const { return road_; }
    const DigLook& digLook() const { return dig_; }
    const LaneLook& laneLook() const { return lane_; }
    bool showsTerritory() const { return useT_ && terr_.on; }
    bool territoryOn() const { return terr_.on; }
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const {
        if (!dev_) return {};
        render::GpuOwnedMemoryCounter c(*dev_);
        const auto mesh=[&](const render::Mesh& m){c.buffer(m.vb);c.buffer(m.ib);};
        for (const auto& chunk : chunks_) {
            mesh(chunk.fill);mesh(chunk.border);mesh(chunk.rock);
            mesh(chunk.veins);mesh(chunk.gems);mesh(chunk.marks);
            mesh(chunk.road);mesh(chunk.concrete);
        }
        mesh(lanes_);c.texture(white_);
        auto total=c.stats(), cache=textures_.ownedGpuMemoryStats();
        total.textureKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(total.textureKnownBytes,cache.textureKnownBytes);
        total.bufferKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(total.bufferKnownBytes,cache.bufferKnownBytes);
        total.textures+=cache.textures;total.buffers+=cache.buffers;
        total.unknownTextures+=cache.unknownTextures;total.unknownBuffers+=cache.unknownBuffers;
        total.multiVersionBuffers+=cache.multiVersionBuffers;
        return total;
    }

private:
    struct Chunk {
        render::Mesh fill, border, rock, veins, gems, marks, road, concrete;
        bool dT = true, dD = true, dM = true, dR = true, dC = true;
        float yMin = 0, yMax = 2;
        uint64_t sunVsmRockGeneration=0;
    };
    // Initialize a never-published staging owner. The outer init() keeps
    // the live GPU kit untouched until staging and device-idle succeed.
    void initUnpublished(gfx::Device& dev,const Rules& rules,
                         const render::FileReader& read,const std::string& base);
    void parseLook(const Json& terrain);
    void resetGrid(const MapGrid& g);
    std::shared_ptr<PreparedFrame> prepareSceneIntoCandidate(
        std::shared_ptr<PreparedFrame> candidate,
        render::Renderer3D& renderer,const GameScene& scene,double time,
        const std::vector<uint8_t>* vision,const MapGrid& grid,
        const GameView& view);
    void scan(const MapGrid& g, const std::vector<uint8_t>* vision, uint8_t viewer);
    void dirty(int x, int y, bool neighbours, int what);
    void buildTerritory(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void buildSmoothTerritory(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void animateTerritory(const MapGrid& g, double time);
    std::map<int, std::vector<float>> territoryBlend_;
    double territoryTime_ = -1;
    void buildDig(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void buildMarks(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void buildRoads(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void buildConcrete(Chunk& c, int cx, int cy, const MapGrid& g, const GameView& v);
    void buildLanes(const GameScene& s, const MapGrid& g, const GameView& v);
    void drawProgress(render::Renderer3D& r, const MapGrid& g, const GameView& v, const std::vector<uint8_t>* vision);
    float digTop(const MapGrid& g, const GameView& v, int cx, int cy) const;
    void setMesh(render::Mesh& m, const render::MeshBuilder& b);
    void freeMesh(render::Mesh& m);
    render::float3 ownerColor(int slot) const;
    void loadTex(Tex& t);

    void checkGpuDevice(const gfx::Device& dev) const {
        if(gpuDeviceLease_.device() && !gpuDeviceLease_.validFor(dev))
            throw std::logic_error("GameGroundFx GPU device generation expired");
    }
    render::RenderDeviceLifetime::Lease gpuDeviceLease_;
    gfx::Device* dev_ = nullptr;
    render::NativePresentationRetirement retiredMeshes_;
    render::NativeMeshBatch* activeMeshBatch_ = nullptr; // prepare-only GPU batch
    // Non-null exclusively on a temporary CPU staging clone. Its copies of
    // currently published Mesh handles are BORROWED, never destroyed/retired.
    std::vector<render::Mesh*>* stagingJournal_ = nullptr;
    uint64_t publicationRevision_ = 1;
    struct SunVsmGroundReceipt;
    mutable std::shared_ptr<const SunVsmGroundReceipt> sunVsmReceipt_;
    std::shared_ptr<SunVsmGroundReceipt> captureSunVsmGround(
        const render::Renderer3D&,const MapGrid&,uint64_t expectedRevision)const;
    bool submitSunVsmGround(render::Renderer3D&,const MapGrid&);
    const Rules* rules_ = nullptr;
    std::string base_;
    render::TextureCache textures_;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    gfx::TextureHandle white_;
    render::TextureRef cobbleTexture_, dirtTexture_; // immutable GPU kit defaults
    TerritoryLook terr_;
    DigLook dig_;
    LaneLook lane_;
    RoadLook road_;
    ConcreteLook conc_;
    bool useT_ = false, useD_ = false, useR_ = false, useC_ = false;   // layers present in this game
    bool hi_ = true, invalid_ = true, geomDirty_ = false;
    int gridW_ = 0, gridH_ = 0, chunksX_ = 0, chunksY_ = 0;
    double nextScan_ = -1;
    uint8_t viewer_ = 0;
    // what the viewer last saw, per cell (fog of war memory)
    std::vector<uint8_t> memT_, memD_, memR_, memM_, memC_, memW_;   // memW_: reinforced wall owner (territory.fortify)
    std::vector<int16_t> memRoom_;
    std::vector<uint32_t> marked_;             // cells with a mark shown (progress bars)
    std::vector<Chunk> chunks_;
    std::vector<int> visible_;
    uint32_t laneSig_ = ~0u;
    size_t laneCount_ = ~size_t(0);
    render::Mesh lanes_;
    float time_ = 0;
};

} // namespace aiverse::game
