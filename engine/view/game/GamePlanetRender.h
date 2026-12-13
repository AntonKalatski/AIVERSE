// Planet renderer of the unit view (GameView owns one when the map has a `world` block).
//
// Terrain: per body six faces, each a quadtree of chunks (16 x 16 quads; level k = 2^k cells per quad),
// CDLOD selection by camera distance with geomorphing in the vertex shader (odd vertices slide onto the
// coarser grid, diagonal (0,0)-(1,1) like the flat terrain), skirts on every chunk edge hide the cracks
// between levels and across face seams (seam vertices are bit-identical: Sphere corner directions).
// Chunks are built lazily on first use and kept. Culling per chunk: frustum (bounding sphere) + horizon
// (the body occludes chunks behind its limb).
// Look: the flat terrain's materials and tiers (TerrainLook: Low = vertex colours by cell kind, Medium+ =
// triplanar splat by cell kind + slope cliff texture), ocean sphere at seaLevel (same chunks projected,
// alpha blended), fog of war per cell (vision atlas), aerial haze; star = emissive sphere, sun direction
// from the star; atmosphere shell (rim scattering, Medium+), starfield sky, orbit lines.
// Coordinates: everything is drawn in the view world of render::SphereViewFrame (GamePlanetCamera.h).
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "../../render/Renderer3D.h"
#include "../../render/TextureCache.h"
#include "GameFog.h"
#include "GamePlanet.h"
#include "engine/world/nereid/NereidSwellFrame.h"
#include "GamePlanetCamera.h"
#include "GameTerrainRender.h"
#include "engine/world/TerraWeaveCavernsPlanetBodyCut.h"
#include <functional>

namespace aiverse::terraweave { struct PlanetSnowFineMeshSet; }
namespace aiverse::game {

class PlanetRenderer {
public:
    void init(gfx::Device& dev, const TerrainLook& look, const render::FileReader& read, const std::string& contentBase);
    void shutdown(gfx::Device& dev);
    void setWorld(const PlanetWorld& w);
    // Same topology only; used after owner height publication.
    void bindSimSurface(std::shared_ptr<const Surface> surf) {
        if(snowFine_&&world_.sim!=surf)snowFineDirty_=true;
        world_.sim=std::move(surf);
    }
    // Exact, complete body leaf replacement from the committed physical mesh.
    // Call at the existing serialized publication barrier, never in a pass.
    bool bindFineSnowMesh(std::shared_ptr<const terraweave::PlanetSnowFineMeshSet> fine,
        std::shared_ptr<const Surface> substrate,const std::function<bool()>& exclusive);
    bool fineSnowMeshMatches(const std::shared_ptr<const terraweave::PlanetSnowFineMeshSet>& fine)const noexcept{
        return !snowFineDirty_&&snowFine_==fine;
    }
    bool fineSnowMeshMatches(const std::shared_ptr<const terraweave::PlanetSnowFineMeshSet>& fine,
        const std::shared_ptr<const Surface>& substrate)const noexcept{
        return fineSnowMeshMatches(fine)&&(!fine||snowSubstrate_==substrate);
    }
    const PlanetWorld& world() const { return world_; }
    bool active() const { return !world_.empty(); }
    const PlanetSurface* surface(int body) const { return body >= 0 && size_t(body) < bodies_.size() && bodies_[size_t(body)].surf ? &*bodies_[size_t(body)].surf : nullptr; }
    // Fog of war of one body: per cell 0 unexplored, 128 explored, 255 visible (6 * N * N); null = off.
    void setVision(int body, const std::vector<uint8_t>* field, const FogLook& look);
    // Edits (editor sculpt): new corner heights for a body; rebuilds the affected chunks.
    void updateHeights(int body, const std::vector<int16_t>& corners);   // only chunks over changed corners rebuild
    // Cell flags of a body changed (painting): colours / splat of every chunk of that body rebuild.
    void updateFlags(int body, const std::vector<uint8_t>& flags);
    void updateSeaLevel(int body,float level){if(body>=0&&size_t(body)<world_.bodies.size())world_.bodies[size_t(body)].seaLevel=level;}
    // Explicit detail heights of a body changed (editor detail sculpt; same scale as drawn): rebuilds the
    // affected chunks. Returns false when the body draws no detail at that scale (caller re-sets the world).
    bool updateDetail(int body, const std::vector<int16_t>& detail);
    int detailScale(int body) const { return surface(body) ? surface(body)->detailScale() : 0; }

    // Opt-in exact leaf replacement; host owns the matching volume and
    // collision publication. Call outside render passes, with readers paused.
    uint64_t caveSurfaceRevision()const noexcept{return caveSurfaceRevision_;}
    std::vector<terraweave::caverns::CavePlanetSurfaceSlotKey> selectCaveSurfaceSlots(
        const terraweave::caverns::CavePlanetFrame& frame,
        terraweave::caverns::SurfaceRectCm footprint,size_t maxSlots=64)const;
    // Enumerate the actual finest physical leaf identities, independent
    // of camera LOD. Bounded; caller chooses residency, never all by default.
    std::vector<terraweave::caverns::CavePlanetSurfaceSlotKey> caveSurfaceLeafKeys(int body,size_t maxKeys=4096)const;
    std::vector<terraweave::caverns::CavePlanetSurfaceSlot> captureCaveSurfaceSlots(int body,
        std::span<const terraweave::caverns::CavePlanetSurfaceSlotKey> keys)const;
    bool installCaveSurfaceCut(int body,const terraweave::caverns::CavePlanetCutPlan& plan,
        const std::function<bool()>& exclusive,const std::function<bool()>& nativeOwnersReady);
    // Complete body-level lease. A native owner must first certify the
    // chart frames and matching physical volume, then supply its live epoch.
    bool installCaveBodyCut(int body,const terraweave::caverns::CavePlanetBodyCutPlan& plan,
        uint64_t expectedEpoch,const std::function<bool()>& exclusive,const std::function<bool()>& nativeOwnersReady);
    bool clearCaveBodyCut(int body,uint64_t expectedEpoch,const std::function<bool()>& exclusive);
    bool clearCaveSurfaceCut(int body,const std::function<bool()>& exclusive);
    uint64_t caveSurfaceCutEpoch(int body)const noexcept;
    uint64_t caveSurfaceCutWatermark(int body)const noexcept;
    struct Options { bool orbits = true, atmosphere = true, sky = true; float lodRange = 48; };
    Options options;
    // Bounded exact leaf domain for the native opaque AO route. Warm only
    // a bounded number of missing GPU leaves per owner frame.
    bool prepareHybridAoCoverage(uint32_t primitiveBudget,uint32_t triangleBudget);
    // Queues everything; the lighting of `r` gets the star direction of `lightBody`.
    void draw(render::Renderer3D& r, const render::SphereViewFrame& frame, double seconds, int lightBody, float planetBlend,
              const std::vector<lib::nereid::SwellFrame>& swells = {});

    struct Stats { int chunks = 0, drawn = 0, built = 0, culledHorizon = 0, culledFrustum = 0; uint64_t triangles = 0; double buildMs = 0; };
    const Stats& stats() const { return stats_; }
    // Planet owner: all six-face chunk VBO/IBOs, per-body vision/detail
    // atlases, shared sphere/atmosphere meshes, and own texture cache.
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const {
        if (!dev_) return {};
        render::GpuOwnedMemoryCounter counter(*dev_);
        counter.buffer(sphere_.vb);
        counter.buffer(sphere_.ib);
        counter.buffer(atmoSphere_.vb);
        counter.buffer(atmoSphere_.ib);
        for (auto tex : {white_,gray_,black_}) counter.texture(tex);
        for (const auto& body : bodies_) {
            counter.texture(body.vision);
            counter.texture(body.detailTex);
            for(const auto& leaf:body.snowLeaves){counter.buffer(leaf.vb);counter.buffer(leaf.ib);}
            for (const auto& chunk : body.chunks) {
                counter.buffer(chunk.vb);
                counter.buffer(chunk.ib);
                counter.buffer(chunk.caveVb);counter.buffer(chunk.caveIb);
            }
        }
        const auto cache=textures_.ownedGpuMemoryStats();
        auto stats=counter.stats();
        stats.textureKnownBytes =
            render::GpuOwnedMemoryCounter::saturatingAdd(
                stats.textureKnownBytes,cache.textureKnownBytes);
        stats.bufferKnownBytes =
            render::GpuOwnedMemoryCounter::saturatingAdd(
                stats.bufferKnownBytes,cache.bufferKnownBytes);
        stats.textures+=cache.textures;
        stats.buffers+=cache.buffers;
        stats.unknownTextures+=cache.unknownTextures;
        stats.unknownBuffers+=cache.unknownBuffers;
        stats.multiVersionBuffers+=cache.multiVersionBuffers;
        return stats;
    }

private:
    struct PV { render::float3 pos, nrm; uint32_t rgba; render::float3 morph; float uv[2]; uint32_t splat; float duv[2]; };
    struct Chunk {
        int face = 0, x0 = 0, y0 = 0, size = 0, level = 0;
        int child = -1;                     // index of the first of 4 children, -1 = leaf
        render::float3 center, dir;         // body-local centre of the chunk, its unit direction
        float boundR = 0, cosAngle = 1, minR = 0, maxR = 0;   // bounding sphere radius, angular extent, radial range
        bool hasSea = false;
        gfx::BufferHandle vb, ib;
        uint32_t indexCount = 0;
        bool built = false;
        gfx::BufferHandle caveVb,caveIb;
        uint32_t caveIndices=0;
        bool caveCut=false,caveDescendant=false;
        uint64_t caveRegion=0; // body-level leaf ownership while cut is active
    };
    struct SnowLeaf {
        gfx::BufferHandle vb,ib;
        uint32_t indexCount=0;
        render::float3 center{};
        float boundR=0,minR=0,maxR=0;
    };
    struct Body {
        std::unique_ptr<PlanetSurface> surf;
        // Complete physical body leaf set; no ordinary CDLOD fallback.
        std::vector<SnowLeaf> snowLeaves;
        std::vector<Chunk> chunks;          // [0..5]: face roots
        int levels = 1, grid = 16;
        uint64_t caveCutEpoch=0,caveCutWatermark=0;
        bool caveCutAggregate=false;
        bool editedSinceLoad=false;
        gfx::TextureHandle vision;
        std::vector<uint8_t> visionPx;
        bool fog = false;
        FogLook fogLook;
        // detail (k > 0): normal + cavity atlas, faces in 3 x 2 blocks of (G+1)^2 texels (G = N * k)
        gfx::TextureHandle detailTex;
        std::vector<uint8_t> detailPx;
        int atlasW = 0, atlasH = 0;
    };
    int detailScaleFor(const PlanetBody& pb) const;
    void setupDetail(const PlanetBody& pb, Body& b);
    void fillAtlas(Body& b, int face, int i0, int j0, int i1, int j1);
    void uploadAtlas(Body& b);
    void freeChunksOver(Body& b, const PlanetSurface::Rect (&gridRect)[6], int margin);
    render::float3 sampleColor(const PlanetBody& pb, const PlanetSurface& s, int face, int i, int j, uint32_t& splat) const;
    void buildTree(Body& b, int idx);
    void computeBounds(Body& b, Chunk& c);
    void buildChunk(gfx::Device& dev, const PlanetBody& pb, Body& b, Chunk& c);
    void freeChunk(gfx::Device& dev, Chunk& c);
    void clearSnowFineBuffers(gfx::Device& dev);
    render::float3 cornerColor(const PlanetBody& pb, const PlanetSurface& s, int face, int i, int j, uint32_t& splat) const;
    gfx::PipelineHandle terrainPipe(gfx::Device& dev, int tier, bool ocean, bool detail = false);
    gfx::PipelineHandle terrainAoReplayPipe(gfx::Device& dev,int tier,bool detail);
    bool completeHybridAoCoverage(uint32_t primitiveBudget,uint32_t triangleBudget,bool requireResident) const;
    void initSpace(gfx::Device& dev);
    int tierFor(const render::Renderer3D& r) const;

    gfx::Device* dev_ = nullptr;
    render::FileReader read_;
    std::string base_;
    TerrainLook look_;
    render::TextureCache textures_;
    render::TextureRef layerTex_[4], cliffTex_;
    bool texturesLoaded_ = false;
    gfx::TextureHandle white_, gray_, black_;
    gfx::ShaderHandle shaders_[3][2];          // [tier][detail]
    gfx::PipelineHandle pipes_[3][2][2];       // [tier][detail][ocean]
    bool shaderFailed_[3][2] = {};
    gfx::ShaderHandle aoReplayShaders_[3][2]{};
    gfx::PipelineHandle aoReplayPipes_[3][2]{};
    bool aoReplayFailed_[3][2]{};
    gfx::ShaderHandle skyShader_, atmoShader_;
    gfx::PipelineHandle skyPipe_, atmoPipe_;
    render::Mesh sphere_, atmoSphere_;   // unit spheres (stars, distant bodies / atmosphere shell)
    PlanetWorld world_;
    std::vector<Body> bodies_;
    Stats stats_;
    uint64_t caveSurfaceRevision_=1;
    std::shared_ptr<const terraweave::PlanetSnowFineMeshSet> snowFine_;
    std::shared_ptr<const Surface> snowSubstrate_;
    bool snowFineDirty_=false;
};

} // namespace aiverse::game
