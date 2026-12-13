// TerraWeave: GPU-owning live terrain patch, compatible with the existing
// render::Model / Renderer3D path. The very same triangles are published to
// SpatialWorld by TerrainCollisionPublisher; there is no second tesselator.
// The caller, never an async worker, owns Device and ECS tick barriers.
#pragma once
#include "engine/world/TerraWeaveTerrainPatch.h"
#include "engine/render/TerraWeaveClipmapTileCertificate.h"
#include "engine/render/Model.h"
#include "engine/render/TerraWeaveSnowVisualPolicy.h"
#include "engine/render/MacroSnowDepthCoating.h"
#include "engine/render/Renderer3D.h"
#include "engine/render/SunShadowRigidPose.h"
#include <atomic>
#include "engine/render/LumaRigidModelCasterSource.h"
#include "engine/render/LumaModelDrawCasterSource.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::terraweave {

struct TerrainPatchRenderOriginCm {
    int64_t x=0,y=0,z=0;
};

// Derive a material copy from an immutable authored base. MACRO's
// coating route still requires an active compatible normal-mapped opaque
// PBR profile. Unsupported shader graphs/transmission are not silently
// reclassified. For ordinary opaque PBR without that route, use a bounded
// untextured far appearance approximation (not an extra snow shader).
inline std::optional<render::Material> terrainSnowMaterial(const render::Model& model,
        const render::Material& base,uint8_t bucket){
    if(!bucket||bucket>snowTerrainMaxBucket||
       base.shading!=render::ShadingModel::Pbr||base.alpha!=render::AlphaMode::Opaque||
       base.transparent||base.shaderGraph||base.proceduralGraphPins||
       base.team!=render::TeamMode::None||base.macro.transmission.strength>0.f||
       base.fixedLight.w!=0.f)return {};
    auto next=base;
    const auto* normal=render::resolveMaterialImage(model,base,&render::Material::normalTex);
    if(normal&&normal->tex.valid()&&
       render::macro::applySnowDepthCoating(base.macro,float(bucket)*.01f,{},next.macro)){
        next.name=base.name+" / Snow coating";
        return next;
    }
    render::macro::CoatingProfile coat;
    if(!render::macro::snowCoatingFromDepth(float(bucket)*.01f,{},coat))return {};
    const float w=render::macro::snowCoatingOpticalWeight(coat.coverage,coat.thicknessMetres);
    const auto blend=[w](float a,float b){return a+(b-a)*w;};
    next.name=base.name+" / Snow PBR";
    next.baseColor.x=blend(base.baseColor.x,render::macro::snowOpticalTintR);
    next.baseColor.y=blend(base.baseColor.y,render::macro::snowOpticalTintG);
    next.baseColor.z=blend(base.baseColor.z,render::macro::snowOpticalTintB);
    next.roughness=blend(base.roughness,.75f);
    next.metallic=blend(base.metallic,0.f);
    // Fallback is deliberately a uniform material-factor proxy. No claim
    // of preserving fine texture contrast on a partially covered triangle.
    next.baseTex=next.mrTex=next.normalTex=next.occlusionTex=next.emissiveTex=next.teamTex=-1;
    next.macro={};next.macroDerivedHeightTex=-1;
    next.emissive=base.emissive*(1.f-w);
    return next;
}

// Optional existing material/texture source must remain GPU-resident
// for the lifetime of the dynamic patch: textures are borrowed, never
// recreated per soil edit. Without a source use an opaque ground material.
inline std::unique_ptr<render::Model> makeEarthworksTerrainModel(
        const TerrainPatch& patch,
        const render::Model* authoredMaterialSource=nullptr,
        float uvScale=0.05f) {
    if(patch.resolution<2 || patch.resolution>129 ||
       patch.cellSizeMetres<16 || patch.cellSizeMetres>4096 ||
       !validTerrainPatchTopology(patch) ||
       patch.heightsCm.size()!=size_t(patch.resolution)*patch.resolution ||
       !std::isfinite(uvScale) || uvScale<=0.f || uvScale>16.f)
        throw std::invalid_argument("TerraWeave invalid render patch");
    if(patch.collision.empty())return {}; // explicitly removed surface, no GPU model
    auto model=std::make_unique<render::Model>();
    model->path="terraweave/dynamic-terrain";
    model->batching.autoLod=false;
    model->batching.allowGeometryPool=false; // mutable and per-tile
    if(authoredMaterialSource) {
        if(authoredMaterialSource->materials.empty())
            throw std::invalid_argument("TerraWeave source has no material");
        model->materials.push_back(authoredMaterialSource->materials.front());
        // Keep texture-slot indices valid; image GPU handles stay borrowed
        // from an externally resident authored model.
        for(const auto& img:authoredMaterialSource->images) {
            if(!img.tex.valid())
                throw std::invalid_argument("TerraWeave source texture not uploaded");
            auto copy=img;
            copy.borrowedTexture=true;
            copy.textureCache.reset(); // no second cache upload/ownership
            copy.rgba.clear();
            copy.sharedRgba.reset();
            copy.compressed.reset();
            model->images.push_back(std::move(copy));
        }
    }else {
        render::Material ground;
        ground.name="TerraWeave Excavated Ground";
        ground.baseColor={0.30f,0.35f,0.22f,1.0f};
        ground.roughness=0.9f;
        ground.doubleSided=true;
        model->materials.push_back(std::move(ground));
    }
    const int64_t cellX=int64_t(patch.cell.x)*patch.cellSizeMetres;
    const int64_t cellZ=int64_t(patch.cell.z)*patch.cellSizeMetres;
    const Vec3 chunkOrigin{Fixed::fromInt(cellX),{},Fixed::fromInt(cellZ)};
    const float uvX=float(cellX)*uvScale,uvZ=float(cellZ)*uvScale;
    render::MeshDef mesh;mesh.name="TerraWeave Terrain Patch";
    std::vector<uint8_t> buckets;
    std::array<uint32_t,snowTerrainMaxBucket+1> materialIds{};
    if(!patch.snowDepthCm.empty()){
        if(patch.snowBaseResolution){
            buckets.reserve(patch.collision.size());
            if(!visitSnowNestedTriangles(patch.snowBaseResolution,patch.resolution,
                                         patch.snowFineEdges,[&](SnowGridTriangle t){
                const auto& d=patch.snowDepthCm;
                buckets.push_back(snowTriangleBucket(d[t.a],d[t.b],d[t.c]));
            }))throw std::invalid_argument("TerraWeave invalid nested snow appearance grid");
        }else if(!snowTerrainBuckets(patch.snowDepthCm,patch.resolution,buckets))
            throw std::invalid_argument("TerraWeave invalid snow appearance grid");
        if(buckets.size()!=patch.collision.size())
            throw std::invalid_argument("TerraWeave snow appearance/geometry mismatch");
        const auto base=model->materials.front();
        for(uint8_t bucket=1;bucket<=snowTerrainMaxBucket;++bucket){
            if(std::find(buckets.begin(),buckets.end(),bucket)==buckets.end())continue;
            if(auto variant=terrainSnowMaterial(*model,base,bucket)){
                materialIds[bucket]=uint32_t(model->materials.size());
                model->materials.push_back(std::move(*variant));
            }else for(auto& value:buckets)if(value==bucket)value=0;
        }
    }
    const auto appendPrimitive=[&](uint32_t material,uint32_t firstVertex,uint32_t firstIndex){
        render::Primitive prim;prim.material=material;prim.firstVertex=firstVertex;prim.firstIndex=firstIndex;
        prim.vertexCount=uint32_t(model->vertices.size())-firstVertex;
        prim.indexCount=uint32_t(model->indices.size())-firstIndex;
        if(prim.indexCount)mesh.primitives.push_back(prim);
    };
    // Preserve the one-quad fast path for flat, uniform-material tiles.
    const bool uniform=buckets.empty()||std::all_of(buckets.begin(),buckets.end(),
        [&](uint8_t b){return b==buckets.front();});
    const bool flatQuad=uniform&&!patch.clippedSurface&&patch.resolution==2 &&
        patch.heightsCm.size()==4 &&
        std::all_of(patch.heightsCm.begin(),patch.heightsCm.end(),
                    [&](int32_t h){return h==patch.heightsCm.front();});
    if(flatQuad) {
        const float side=float(patch.cellSizeMetres);
        const float y=float(patch.heightsCm.front())*0.01f;
        const std::array<render::float3,4> corners{{
            {0.0f,y,0.0f},{side,y,0.0f},
            {side,y,side},{0.0f,y,side}
        }};
        model->vertices.reserve(4);
        for(const auto& p:corners) {
            render::ModelVertex v;
            v.pos=p;
            v.nrm={0,1,0};
            v.uv={uvX+p.x*uvScale,uvZ+p.z*uvScale};
            model->vertices.push_back(v);
        }
        model->indices={0,2,1,0,3,2};
        appendPrimitive(buckets.empty()?0:materialIds[buckets.front()],0,0);
    } else {
        model->vertices.reserve(patch.collision.size()*3u);
        model->indices.reserve(patch.collision.size()*3u);
        // Same triangles as the physical owner, grouped into at most six
        // material ranges. Each triangle is emitted exactly once.
        const auto appendTriangle=[&](const world::Triangle& tri) {
            const auto a=tri.a-chunkOrigin,b=tri.b-chunkOrigin,
                       c=tri.c-chunkOrigin;
            const render::float3 v[3]={
                {float(a.x.toDouble()),float(a.y.toDouble()),float(a.z.toDouble())},
                {float(b.x.toDouble()),float(b.y.toDouble()),float(b.z.toDouble())},
                {float(c.x.toDouble()),float(c.y.toDouble()),float(c.z.toDouble())}
            };
            const auto normal=render::normalize(
                render::cross(v[1]-v[0],v[2]-v[0]));
            for(const auto& p:v) {
                render::ModelVertex vertex;
                vertex.pos=p;
                vertex.nrm=normal;
                vertex.uv={uvX+p.x*uvScale,uvZ+p.z*uvScale};
                model->indices.push_back(
                    static_cast<uint32_t>(model->vertices.size()));
                model->vertices.push_back(vertex);
            }
        };
        if(uniform){
            for(const auto& tri:patch.collision)appendTriangle(tri);
            appendPrimitive(buckets.empty()?0:materialIds[buckets.front()],0,0);
        }else for(uint8_t bucket=0;bucket<=snowTerrainMaxBucket;++bucket){
            const auto v0=uint32_t(model->vertices.size()),i0=uint32_t(model->indices.size());
            for(size_t i=0;i<buckets.size();++i)
                if(buckets[i]==bucket)appendTriangle(patch.collision[i]);
            appendPrimitive(materialIds[bucket],v0,i0);
        }
    }
    model->meshes.push_back(std::move(mesh));
    render::Node root;
    root.name="TerraWeave Terrain";
    root.mesh=0;
    model->nodes.push_back(std::move(root));
    model->finalize();
    return model;
}

struct TerrainPatchDirtyRegion {
    world::Cell cell{};
    RectCm bounds{};
    uint64_t sourceRevision=0;
    uint64_t surfaceEpoch=0;
    // Every consumer (collision, navmesh, Horizon, vegetation) sees this
    // SAME revision and X/Z rectangle after a successfully published tile.
};

// An opt-in replacement for one authored terrain tile. The host must hide
// the original static terrain draw for this tile while this patch is active;
// it must also avoid registering a second set of original collision triangles.
// Actor colliders are never implicitly removed/reassigned by this adapter.
class TerrainPatchResident {
public:
    bool resident() const {return resident_;}
    uint64_t revision() const {return revision_;}
    uint64_t sunVsmPublicationGeneration()const noexcept{return sunVsmGeneration_;}
    // Only the actual committed rigid visual model, never collision geometry.
    bool appendSunVsmBounds(render::SunVsmEnvelopeBuilder& envelope,TerrainPatchRenderOriginCm origin)const{
        // Reject extreme rebases before integer subtraction in the shared
        // presentation transform. int32 cell * 4096 m * 100 fits this range.
        constexpr int64_t safeOrigin=1000000000000000LL;
        if(origin.x < -safeOrigin||origin.x>safeOrigin||origin.y < -safeOrigin||origin.y>safeOrigin||
           origin.z < -safeOrigin||origin.z>safeOrigin)return envelope.reject();
        if(!resident_||!sunVsmGeneration_||!model_||surfaceEpoch_||!surfaceHoles_.empty()||
           !model_->vb.valid()||!model_->ib.valid())return envelope.reject();
        render::SunVsmWorldBounds actual;
        if(!render::sunVsmRigidPoseBounds(*model_,presentationTransform(origin),model_->bindWorld,actual))
            return envelope.reject();
        return envelope.append(actual);
    }
    uint64_t surfaceEpoch()const{return surfaceEpoch_;}
    const std::vector<RectCm>& surfaceHoles()const{return surfaceHoles_;}
    uint32_t visualResolution() const {return visualResolution_;}
    uint8_t snowFineEdges()const noexcept{return snowFineEdges_;}
    const TerraWeaveClipmapTileCertificate& clipmapCertificate()const noexcept{return clipmapCertificate_;}
    const std::array<uint32_t,4>& neighborResolution() const {
        return neighborResolution_;
    }
    world::Cell cell() const {return cell_;}
    const std::vector<TerrainPatchDirtyRegion>& pendingDirty() const {
        return dirty_;
    }
    std::vector<TerrainPatchDirtyRegion> takeDirty() {
        std::vector<TerrainPatchDirtyRegion> result;
        result.swap(dirty_);
        return result;
    }

    // Prepare GPU first, then commit collision. If any collision tile or RHI
    // step fails, the old model and old SpatialWorld remain untouched.
    // A successful call swaps both representations on this Device thread.
    bool publish(gfx::Device& device,world::SpatialWorld& spatial,
                 TerrainCollisionPublisher& collisions,
                 const TerrainPatch& patch,uint32_t firstColliderId,
                 const render::Model* materialSource=nullptr,
                 float uvScale=0.05f,
                 const TerrainPatch* adaptiveVisual=nullptr,
                 std::array<uint32_t,4> neighbors={},
                 bool regularSourcePreserved=true,bool retainLumaCasterGeometry=false) {
        if(resident_ && !(patch.cell==cell_))
            throw std::invalid_argument("TerraWeave resident owns a different tile");
        if(patch.presentationOnly)
            throw std::invalid_argument("TerraWeave collision patch must be authoritative");
        if(adaptiveVisual &&
           (patch.clippedSurface||patch.surfaceEpoch||!adaptiveVisual->presentationOnly ||
            adaptiveVisual->cell!=patch.cell ||
            adaptiveVisual->sourceRevision!=patch.sourceRevision ||
            adaptiveVisual->cellSizeMetres!=patch.cellSizeMetres))
            throw std::invalid_argument("TerraWeave LOD/collision ownership mismatch");
        // Adaptive geometry can replace model allocations referenced by an
        // earlier GPU frame. Require a REAL completion barrier before
        // proceeding. Never infer GPU completion from a CPU frame count.
        if(model_ && (adaptiveVisual||surfaceEpoch_||patch.surfaceEpoch) && !device.waitForResourceIdle())
            return false;
        const TerrainPatch& visual=adaptiveVisual?*adaptiveVisual:patch;
        auto certificate=makeTerraWeaveClipmapTileCertificate(visual,regularSourcePreserved);
        auto candidate=makeEarthworksTerrainModel(
            visual,materialSource,uvScale);
        if(candidate){
            render::prepareModelUpload(*candidate);
            if(!render::uploadModel(device,*candidate,false,true,retainLumaCasterGeometry) || !candidate->vb.valid() || !candidate->ib.valid()){
                render::releaseModel(device,*candidate);return false;
            }
        }
        // Preallocate the navmesh/vegetation dirty notification BEFORE
        // committing collision. Memory allocation failure must not create
        // geometry/collision revision skew.
        std::vector<TerrainPatchDirtyRegion> nextDirty;
        std::vector<RectCm> nextHoles;
        try {
            nextDirty=dirty_;
            nextHoles=patch.surfaceHoles;
            const int64_t x=int64_t(patch.cell.x)*
                            patch.cellSizeMetres*100;
            const int64_t z=int64_t(patch.cell.z)*
                            patch.cellSizeMetres*100;
            const TerrainPatchDirtyRegion region{patch.cell,{
                x,z,x+int64_t(patch.cellSizeMetres)*100,
                z+int64_t(patch.cellSizeMetres)*100},patch.sourceRevision,patch.surfaceEpoch};
            // Coalesce per tile rectangle (keep the newest revision) instead
            // of dropping the oldest records once a fixed cap is reached:
            // a listener that polls late still sees the latest republish.
            const auto same=std::find_if(nextDirty.begin(),nextDirty.end(),
                [&](const TerrainPatchDirtyRegion& d){
                    return d.cell==region.cell &&
                           d.bounds.minX==region.bounds.minX &&
                           d.bounds.minZ==region.bounds.minZ &&
                           d.bounds.maxX==region.bounds.maxX &&
                           d.bounds.maxZ==region.bounds.maxZ;
                });
            if(same==nextDirty.end())nextDirty.push_back(region);
            else if(region.surfaceEpoch>same->surfaceEpoch){
                // A new derived epoch may be a rollback to older soil.
                // Keep the actual pair instead of mixing two timelines.
                same->sourceRevision=region.sourceRevision;
                same->surfaceEpoch=region.surfaceEpoch;
            }else if(region.surfaceEpoch==same->surfaceEpoch)
                same->sourceRevision=std::max(same->sourceRevision,region.sourceRevision);
            collisions.publish(spatial,patch,firstColliderId);
        }catch(...){
            if(candidate)render::releaseModel(device,*candidate);
            throw;
        }
        dirty_.swap(nextDirty);
        if(model_)render::releaseModel(device,*model_);
        model_=std::move(candidate);resident_=true;
        sunVsmGeneration_=nextSunVsmGeneration();
        cell_=patch.cell;
        cellSizeMetres_=patch.cellSizeMetres;
        visualResolution_=visual.resolution;
        snowFineEdges_=patch.snowFineEdges;
        neighborResolution_=adaptiveVisual?neighbors:std::array<uint32_t,4>{};
        revision_=patch.sourceRevision;
        surfaceEpoch_=patch.surfaceEpoch;surfaceHoles_.swap(nextHoles);
        clipmapCertificate_=std::move(certificate);
        return true;
    }

    // Camera LOD is presentation-only. If the authoritative soil revision
    // did not change, switch just the GPU geometry without rebuilding
    // collision triangles, navmesh or dirty ECS events.
    bool replaceVisual(gfx::Device& device,const TerrainPatch& visual,
                       std::array<uint32_t,4> neighbors={},
                       const render::Model* materialSource=nullptr,
                       float uvScale=0.05f,bool retainLumaCasterGeometry=false) {
        if(!model_ || surfaceEpoch_ || !visual.presentationOnly ||
           visual.cell!=cell_ || visual.sourceRevision!=revision_ ||
           visual.cellSizeMetres!=cellSizeMetres_)
            throw std::invalid_argument("TerraWeave visual LOD state mismatch");
        if(visual.resolution==visualResolution_ &&
           neighbors==neighborResolution_)return true;
        // This must be called at a graphics owner PRE-RENDER boundary.
        if(!device.waitForResourceIdle())return false;
        auto certificate=makeTerraWeaveClipmapTileCertificate(visual);
        auto candidate=makeEarthworksTerrainModel(visual,materialSource,uvScale);
        render::prepareModelUpload(*candidate);
        if(!render::uploadModel(device,*candidate,false,true,retainLumaCasterGeometry) ||
           !candidate->vb.valid() || !candidate->ib.valid()) {
            render::releaseModel(device,*candidate);
            return false;
        }
        render::releaseModel(device,*model_);
        model_=std::move(candidate);
        sunVsmGeneration_=nextSunVsmGeneration();
        visualResolution_=visual.resolution;
        neighborResolution_=neighbors;
        clipmapCertificate_=std::move(certificate);
        return true;
    }

    render::mat4 presentationTransform(TerrainPatchRenderOriginCm origin={})const {
        const int64_t x=int64_t(cell_.x)*cellSizeMetres_*100;
        const int64_t z=int64_t(cell_.z)*cellSizeMetres_*100;
        return render::mat4::translate({
            float(x-origin.x)*0.01f,
            float(-origin.y)*0.01f,
            float(z-origin.z)*0.01f
        });
    }
    bool appendLumaRigidCasters(TerrainPatchRenderOriginCm origin,
            std::vector<render::GeometryClipmapLumaSceneCaster>& out,size_t limit)const {
        if(!resident_)return false;
        if(!model_)return true; // explicitly removed surface
        return render::appendLumaRigidModelCasters(*model_,presentationTransform(origin),out,limit);
    }
    // Only the canonical generated, current visual patch (not collision
    // triangles). Heightfield tags are restricted to replaceable surfaces;
    // protected cut/flat/irregular geometry must never be filtered later.
    bool appendMaskedLumaFallbackCasters(const render::Renderer3D& renderer,
            TerrainPatchRenderOriginCm origin,
            std::vector<render::GeometryClipmapLumaSceneCaster>& out,size_t limit)const{
        if(!resident_||renderer.modelLodEnabled()||out.size()>limit)return false;
        if(!model_)return true; // explicitly removed surface
        if(model_->nodes.size()!=1||model_->order.size()!=1||model_->order[0]!=0||
           model_->nodes[0].mesh!=0||model_->meshes.size()!=1||
           model_->meshes[0].primitives.size()!=1||!model_->vb.valid()||!model_->ib.valid())return false;
        render::ModelDraw draw;
        draw.model=model_.get();draw.world=presentationTransform(origin);draw.flags=render::kDrawStatic;
        const size_t first=out.size();
        if(!render::appendLumaRigidDrawCasters(draw,false,renderer.visibilityMask(),out,limit))return false;
        if(cell_.y==0&&surfaceHoles_.empty()&&
           clipmapCertificate_.kind==render::GeometryClipmapSurfaceKind::Heightfield)
            for(size_t i=first;i<out.size();++i)
                out[i].fallbackHeightfieldTile=render::GeometryClipmapTileKey{cell_.x,cell_.z};
        return true;
    }
    void submit(render::Renderer3D& renderer,
                TerrainPatchRenderOriginCm origin={}) const {
        if(!model_)return;
        render::ModelDraw draw;
        draw.model=model_.get();
        draw.world=presentationTransform(origin);
        draw.flags=render::kDrawStatic;
        draw.sunVsmSourceGeneration=sunVsmGeneration_;
        if(renderer.wantsSunVsmCasterSources()&&!sunVsmGeneration_)renderer.rejectSunVsmCasterSource();
        renderer.drawModel(draw);
    }

    // Must run BEFORE the shared graphics Device is destroyed.
    // The host calls this at chunk unload, map change or game shutdown.
    // Returns the dirty records not yet taken by listeners, so the owner can
    // still deliver the last republish of an unloaded tile.
    std::vector<TerrainPatchDirtyRegion> shutdown(
            gfx::Device& device,world::SpatialWorld& spatial,
            TerrainCollisionPublisher& collisions) {
        std::vector<TerrainPatchDirtyRegion> undelivered;
        if(!resident_){undelivered.swap(dirty_);return undelivered;}
        if(model_&&surfaceEpoch_&&!device.waitForResourceIdle())throw std::runtime_error("TerraWeave cut terrain shutdown requires GPU idle");
        collisions.unload(spatial,cell_);
        if(model_)render::releaseModel(device,*model_);
        model_.reset();resident_=false;undelivered.swap(dirty_);
        revision_=0;surfaceEpoch_=0;sunVsmGeneration_=0;surfaceHoles_.clear();
        cellSizeMetres_=0;
        visualResolution_=0;snowFineEdges_=0;
        neighborResolution_={};
        clipmapCertificate_={};
        return undelivered;
    }
private:
    // A tile can be unloaded/recreated and RHI handle IDs recycled. Never
    // restart a per-tile counter at 1. Exhaustion refuses VSM, not terrain.
    static uint64_t nextSunVsmGeneration() noexcept {
        static std::atomic<uint64_t> next{1};
        auto value=next.load(std::memory_order_relaxed);
        while(value&&value!=UINT64_MAX){
            if(next.compare_exchange_weak(value,value+1,std::memory_order_relaxed))return value;
        }
        return 0;
    }
    uint64_t sunVsmGeneration_=0;
    bool resident_=false;
    std::unique_ptr<render::Model> model_;
    world::Cell cell_{};
    int32_t cellSizeMetres_=0;
    uint64_t revision_=0,surfaceEpoch_=0;
    std::vector<RectCm> surfaceHoles_;
    TerraWeaveClipmapTileCertificate clipmapCertificate_;
    uint32_t visualResolution_=0;
    uint8_t snowFineEdges_=0;
    std::array<uint32_t,4> neighborResolution_{};
    std::vector<TerrainPatchDirtyRegion> dirty_;
};

} // namespace aiverse::terraweave
