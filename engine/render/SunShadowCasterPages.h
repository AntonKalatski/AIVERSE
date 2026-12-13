// Reference finite-world rigid caster producer for the existing sun VSM
// depth atlas. No camera-dependent shadow LOD or frustum-culling input.
// The host must certify COMPLETE source submission, stable GPU geometry
// revisions and (opt-in) masked texture generations. No default activation.
#pragma once
#include "SunShadowProjection.h"
#include "SunShadowTerrainSource.h"
#include "SunShadowStrataLeaves.h"
#include "SunShadowDepthAtlas.h"
#include "QualityGovernor.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <iterator>
#include <map>
#include <memory>
#include <functional>
#include <span>
#include <tuple>
#include <vector>

namespace aiverse::render {
inline constexpr size_t kSunVsmMaxCasters=65536;
inline constexpr size_t kSunVsmMaxCasterChanges=256;
// Fixed reference pool size. Work is capped by the optional host budget;
// production pool size and performance have not been accepted on hardware.
inline constexpr int kSunVsmReferencePhysicalPages=1024;
inline constexpr size_t kSunVsmReferencePageBudget=kSunVsmMaxPageJobs;

enum class SunVsmCasterLayout : uint8_t { Mesh,Model,Terrain };
enum class SunVsmCasterRefusal : uint8_t {
    None,Incomplete,UnsupportedGeometry,UnsupportedMaterial,InvalidRange,
    Bounds,Capacity,Pipeline,Atlas,WrongFrame
};
// Bounded immutable snapshot of the existing model shadow U3/U4 ABI.
// Exact values participate in history comparison, not pointer identity or
// a lossy pose hash. Texture content revision is separately host-certified.
inline constexpr size_t kSunVsmMaxAnimationCasters=1024;
struct SunVsmAnimationPacket {
    bool skin=false,morph=false,baked=false,windRig=false,canopyWind=false;
    uint8_t canopyVariant=0; // canonical / spatial / exact field
    gfx::TextureHandle morphTexture{},bakedTexture{};
    std::array<gfx::TextureHandle,2> windTextures{};
    std::array<int,2> windHeights{};
    std::array<float,4> windParameters{}; // actual Inst.anim: local wind x/z, phase, gust
    uint32_t bakedJoints=0,bakedRows=0,bakedPaletteCount=0;
    std::array<float,4> bakedSample{}; // actual atlas rows A/B, blend, reserved
    std::array<float,kMaxPaletteJoints> bakedPalette{};
    std::array<float,size_t(kMaxPaletteJoints)*12> joints{};
    std::array<float,2*kMaxMorphTargets+8> weights{};
    auto key()const{return std::tie(skin,morph,baked,windRig,canopyWind,canopyVariant,morphTexture.id,bakedTexture.id,
        windTextures[0].id,windTextures[1].id,windHeights,windParameters,
        bakedJoints,bakedRows,bakedPaletteCount,bakedSample,bakedPalette,joints,weights);}
    bool valid()const{
        if(canopyVariant>2||(!canopyWind&&canopyVariant))return false;
        if(morph!=morphTexture.valid()||baked!=bakedTexture.valid()||(skin&&baked))return false;
        for(float v:windParameters)if(!std::isfinite(v))return false;
        if(windRig){
            // Canonical packed WindRig + mask library (64 texels per row).
            // Owner certifies actual table contents, indices and bounds.
            if(skin||morph||baked||canopyWind||!windTextures[0].valid()||!windTextures[1].valid()||
               windHeights[0]<1||windHeights[0]>4096||windHeights[1]<1||windHeights[1]>32||
               windParameters[3]<0||windParameters[3]>1)return false;
        }else{
            if(windTextures[0].valid()||windTextures[1].valid()||windHeights!=std::array<int,2>{})return false;
            if(canopyWind){
                if(skin||morph||baked||std::abs(windParameters[0])>1||std::abs(windParameters[1])>1||
                   std::abs(windParameters[2])>4096||windParameters[3]<0||windParameters[3]>1)return false;
            }else if(windParameters!=std::array<float,4>{})return false;
        }
        for(float v:bakedSample)if(!std::isfinite(v))return false;
        for(float v:bakedPalette)if(!std::isfinite(v))return false;
        if(baked){
            if(!bakedJoints||bakedJoints>682||!bakedRows||bakedRows>16777216u||
               !bakedPaletteCount||bakedPaletteCount>kMaxPaletteJoints||
               bakedSample[0]<0||bakedSample[0]>=bakedRows||std::floor(bakedSample[0])!=bakedSample[0]||
               bakedSample[1]<0||bakedSample[1]>=bakedRows||std::floor(bakedSample[1])!=bakedSample[1]||
               bakedSample[2]<0||bakedSample[2]>1||bakedSample[3]!=0)return false;
            for(size_t i=0;i<bakedPalette.size();++i)
                if(bakedPalette[i]<0||bakedPalette[i]>=bakedJoints||
                   std::floor(bakedPalette[i])!=bakedPalette[i]||
                   (i>=bakedPaletteCount&&bakedPalette[i]!=0))return false;
        }else if(bakedJoints||bakedRows||bakedPaletteCount||
                  bakedSample!=std::array<float,4>{}||
                  bakedPalette!=std::array<float,kMaxPaletteJoints>{})return false;
        for(float v:joints)if(!std::isfinite(v))return false;
        for(float v:weights)if(!std::isfinite(v))return false;
        if(morph){
            auto integer=[](float v,float lo,float hi){return v>=lo&&v<=hi&&std::floor(v)==v;};
            constexpr float exact=16777216.f;
            if(!integer(weights[128],0,exact)||!integer(weights[129],0,exact)||
               !integer(weights[130],1,exact)||!integer(weights[131],1,kMaxMorphTargets)||
               !integer(weights[132],1,exact)||!integer(weights[133],1,weights[131])||
               uint64_t(weights[129])+uint64_t(weights[130])>uint64_t(exact)||
               uint64_t(weights[128])+uint64_t(weights[130])*uint64_t(weights[131])*2>uint64_t(exact))return false;
            int previous=-1;
            for(size_t i=0;i<size_t(weights[133]);++i){
                const float channel=weights[kMaxMorphTargets+i];
                if(weights[i]==0.f||!integer(channel,0,weights[131]-1)||channel<=previous)return false;
                previous=int(channel);
            }
        }
        return true;
    }
};
static_assert(kMaxPaletteJoints==80&&kMaxMorphTargets==64);
struct SunVsmCasterDraw {
    gfx::BufferHandle vertex,index;
    uint32_t firstIndex=0,indexCount=0,baseVertex=0;
    uint64_t geometryRevision=0,materialRevision=0,instance=0;
    uint64_t sourceGeneration=0;
    uint64_t vertexStreamRevision=0; // exact content identity, not a handle generation
    uint32_t vertexStreamCount=0;
    uint64_t animationRevision=0;
    std::shared_ptr<const SunVsmAnimationPacket> animation;
    gfx::PipelineHandle animationPipeline{},animationInstancedPipeline{}; // current-frame optimization only
    uint32_t node=0,primitive=0;
    SunVsmCasterLayout layout=SunVsmCasterLayout::Mesh;
    bool doubleSided=false,staticCaster=false;
    // Native terrain uses world-space vertices and primary colour-camera CDLOD.
    // Fence is current submission provenance, not persistent depth identity.
    uint32_t terrainVertexCount=0;
    uint64_t terrainFence=0;
    std::array<float,5> terrainMorph{}; // eye.xyz, start, end
    bool terrainFixedBase=false; // canonical unmorphed resident base geometry
    // Explicit host-certified coverage generation; zero means ordinary opaque.
    // Handles are borrowed only during this submission; previous records
    // retain identity for invalidation, never for GPU access.
    uint64_t alphaEpoch=0;
    gfx::TextureHandle alphaBase{},alphaCoverage{};
    gfx::PipelineHandle alphaPipeline{};
    std::array<float,40> alphaU2{};
    // Keep by-value state only, including for previous snapshots. Never
    // retain pointers into Model, material overrides or frame pose arrays.
    // Current-frame optimization only; exact original record stays the key.
    SunVsmStrataBinding strataLeaves{};
    std::array<float,16> world{};
    std::array<float,6> worldBox{};
    SunVsmWorldBounds bounds()const {
        return {{worldBox[0],worldBox[1],worldBox[2]},
                {worldBox[3],worldBox[4],worldBox[5]}};
    }
    mat4 matrix()const {
        mat4 m;std::copy(world.begin(),world.end(),m.m);return m;
    }
    auto key()const {
        return std::tie(vertex.id,index.id,firstIndex,indexCount,baseVertex,
            geometryRevision,materialRevision,sourceGeneration,vertexStreamRevision,vertexStreamCount,animationRevision,instance,node,primitive,layout,
            doubleSided,staticCaster,alphaEpoch,alphaBase.id,alphaCoverage.id,
            world,worldBox,terrainVertexCount,terrainMorph,terrainFixedBase);
    }
    bool operator<(const SunVsmCasterDraw& b)const{
        const auto order=key()<=>b.key();
        if(order<0)return true;
        if(order>0)return false;
        if(bool(animation)!=bool(b.animation))return bool(animation)<bool(b.animation);
        if(animation&&animation->key()!=b.animation->key())return animation->key()<b.animation->key();
        return alphaEpoch&&alphaU2<b.alphaU2;
    }
    bool valid()const {
        if(!vertex.valid()||!index.valid()||!indexCount||indexCount%3||
           uint64_t(firstIndex)+indexCount>std::numeric_limits<uint32_t>::max()||
           baseVertex>uint32_t(std::numeric_limits<int32_t>::max())||
           !geometryRevision||!materialRevision||!bounds().valid())return false;
        if(layout==SunVsmCasterLayout::Terrain){
            const SunVsmTerrainMorphState morph{{terrainMorph[0],terrainMorph[1],terrainMorph[2]},
                                               terrainMorph[3],terrainMorph[4]};
            const mat4 identity{};
            if(!sourceGeneration||!terrainFence||!terrainVertexCount||staticCaster!=terrainFixedBase||
               (terrainFixedBase&&!sunVsmIsFixedTerrainMorph(terrainMorph))||
               firstIndex||baseVertex||vertexStreamRevision||vertexStreamCount||
               animation||animationRevision||animationPipeline.valid()||
               animationInstancedPipeline.valid()||alphaEpoch||strataLeaves.valid()||
               !morph.valid()||!std::equal(world.begin(),world.end(),identity.m))return false;
        }else if(terrainVertexCount||terrainFence||terrainFixedBase||terrainMorph!=std::array<float,5>{})return false;
        if(bool(vertexStreamRevision)!=bool(vertexStreamCount))return false;
        if(vertexStreamRevision&&(!sourceGeneration||staticCaster||layout!=SunVsmCasterLayout::Model||
           baseVertex||strataLeaves.valid()))return false;
        if(bool(animationRevision)!=bool(animation)||bool(animation)!=animationPipeline.valid())return false;
        if(animation&&(!sourceGeneration||staticCaster||layout!=SunVsmCasterLayout::Model||
           baseVertex||strataLeaves.valid()||!animation->valid()))return false;
        // Dedicated pre-skin streams permit only palette animation, no second morph.
        if(vertexStreamRevision&&animation&&(!animation->skin||animation->morph||
           animation->baked||animation->windRig||animation->canopyWind||animationInstancedPipeline.valid()))return false;
        if(animation&&animation->canopyWind&&(!alphaEpoch||animationInstancedPipeline.valid()))return false;
        if(alphaEpoch){
            if(layout!=SunVsmCasterLayout::Model||!alphaBase.valid()||!alphaPipeline.valid()||
               (animation&&alphaPipeline!=animationPipeline))return false;
            for(float x:alphaU2)if(!std::isfinite(x))return false;
        }else if(alphaBase.valid()||alphaCoverage.valid()||alphaPipeline.valid())return false;
        for(float x:world)if(!std::isfinite(x))return false;
        return world[3]==0&&world[7]==0&&world[11]==0&&world[15]==1;
    }
};

// Optional page-local batching. Only U0 varies; all other bound state
// must match exactly. Pipeline availability is not part of depth identity.
inline bool sunVsmBatchableAnimation(const SunVsmCasterDraw& a){
    return a.animation&&a.animationInstancedPipeline.valid()&&
        !a.animation->skin&&!a.animation->morph&&
        (a.animation->baked||a.animation->windRig)&&!a.staticCaster&&
        !a.baseVertex&&!a.vertexStreamRevision&&!a.strataLeaves.valid();
}
inline bool sunVsmCompatibleAnimationBatch(const SunVsmCasterDraw& a,const SunVsmCasterDraw& b){
    if(!sunVsmBatchableAnimation(a)||!sunVsmBatchableAnimation(b))return false;
    const auto& x=*a.animation;const auto& y=*b.animation;
    return a.animationInstancedPipeline==b.animationInstancedPipeline&&
        a.animationPipeline==b.animationPipeline&&a.vertex==b.vertex&&a.index==b.index&&
        a.firstIndex==b.firstIndex&&a.indexCount==b.indexCount&&a.layout==b.layout&&
        a.geometryRevision==b.geometryRevision&&a.materialRevision==b.materialRevision&&
        a.sourceGeneration==b.sourceGeneration&&a.animationRevision==b.animationRevision&&
        a.doubleSided==b.doubleSided&&a.alphaEpoch==b.alphaEpoch&&
        a.alphaBase==b.alphaBase&&a.alphaCoverage==b.alphaCoverage&&
        (!a.alphaEpoch||a.alphaU2==b.alphaU2)&&
        x.baked==y.baked&&x.windRig==y.windRig&&
        x.bakedTexture==y.bakedTexture&&x.bakedJoints==y.bakedJoints&&x.bakedRows==y.bakedRows&&
        x.bakedPaletteCount==y.bakedPaletteCount&&x.bakedPalette==y.bakedPalette&&
        x.windTextures==y.windTextures&&x.windHeights==y.windHeights;
}
using SunVsmSingleDraw=std::function<bool(const SunVsmCasterDraw&,const mat4&)>;
using SunVsmInstanceDraw=std::function<bool(std::span<const SunVsmCasterDraw* const>,const mat4&)>;
struct SunVsmInstanceBatchStats{
    size_t draws=0,members=0,savedDraws=0;
};
// Bounded contiguous runs of already page-culled original records.
// No allocations, no cross-page ownership and no changes to roster identity.
// A failed checked encode refuses the page, never publishes partial depth.
class SunVsmPageAnimationBatch {
public:
    static constexpr size_t capacity=256;
    SunVsmPageAnimationBatch(const SunVsmSingleDraw& single,const SunVsmInstanceDraw& batch,
            size_t limit,SunVsmInstanceBatchStats& stats):
        single_(single),batch_(batch),limit_(std::min(limit,capacity)),stats_(stats){}
    void reset(){count_=0;}
    bool flush(const mat4& matrix){
        const auto count=count_;count_=0;
        if(!count)return true;
        if(count==1)return single_(*members_[0],matrix);
        if(!batch_(std::span<const SunVsmCasterDraw* const>(members_.data(),count),matrix))return false;
        ++stats_.draws;stats_.members+=count;stats_.savedDraws+=count-1;return true;
    }
    bool append(const SunVsmCasterDraw& record,const mat4& matrix){
        if(!batch_||limit_<2||!sunVsmBatchableAnimation(record)){
            return flush(matrix)&&single_(record,matrix);
        }
        if(count_&&(count_==limit_||!sunVsmCompatibleAnimationBatch(*members_[0],record)))
            if(!flush(matrix))return false;
        members_[count_++]=&record;return true;
    }
private:
    const SunVsmSingleDraw& single_;const SunVsmInstanceDraw& batch_;
    const size_t limit_;SunVsmInstanceBatchStats& stats_;
    std::array<const SunVsmCasterDraw*,capacity> members_{};
    size_t count_=0;
};

inline bool sunVsmSetCasterTransform(SunVsmCasterDraw& d,const mat4& world,
                                     float3 localMin,float3 localMax) {
    if(!sunVsmFinitePoint(localMin)||!sunVsmFinitePoint(localMax)||
       localMin.x>localMax.x||localMin.y>localMax.y||localMin.z>localMax.z)return false;
    for(float a:world.m)if(!std::isfinite(a))return false;
    if(world.m[3]!=0||world.m[7]!=0||world.m[11]!=0||world.m[15]!=1)return false;
    float3 lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f};
    for(int i=0;i<8;++i){
        const auto w=world.transformPoint({i&1?localMax.x:localMin.x,
                                         i&2?localMax.y:localMin.y,
                                         i&4?localMax.z:localMin.z});
        if(!sunVsmFinitePoint(w))return false;
        lo=min3(lo,w);hi=max3(hi,w);
    }
    std::copy(std::begin(world.m),std::end(world.m),d.world.begin());
    d.worldBox={lo.x,lo.y,lo.z,hi.x,hi.y,hi.z};
    return d.valid();
}

inline bool sunVsmContainsBounds(const SunVsmWorldBounds& envelope,const SunVsmWorldBounds& b){
    return envelope.valid()&&b.valid()&&
        b.lo.x>=envelope.lo.x&&b.lo.y>=envelope.lo.y&&b.lo.z>=envelope.lo.z&&
        b.hi.x<=envelope.hi.x&&b.hi.y<=envelope.hi.y&&b.hi.z<=envelope.hi.z;
}
struct SunVsmCasterRosterStats {
    size_t casters=0,staticCasters=0,dynamicCasters=0;
    size_t excludedSources=0; // accounted-for, not rasterizable this view
    size_t added=0,removed=0,unchanged=0,dirtyRegions=0;
    bool fullInvalidation=false,complete=false;
    bool staticFullInvalidation=false,dynamicFullInvalidation=false;
    size_t staticDirtyRegions=0,dynamicDirtyRegions=0;
    SunVsmCasterRefusal refusal=SunVsmCasterRefusal::None;
};

// Exact multiset difference, not a hash or a heuristic stationary timer.
// A move is one removed old record + one added new record; their separate
// bounds dirty both footprints without invalidating the gap between them.
// This also handles anonymous repeated geometry, deletion, and reordering.
class SunVsmCasterRoster {
public:
    void begin(){
        current_.clear();animationCasters_=0;lightBounds_.clear();changes_.clear();
        staticChanges_.clear();dynamicChanges_.clear();excludedWorld_.clear();
        excludedLight_.clear();stats_={};sealed_=false;
    }
    void refuse(SunVsmCasterRefusal why){
        if(stats_.refusal==SunVsmCasterRefusal::None)stats_.refusal=why;
        stats_.complete=false;
    }
    bool add(SunVsmCasterDraw d){
        if(sealed_||stats_.refusal!=SunVsmCasterRefusal::None)return false;
        if(!d.valid()){refuse(SunVsmCasterRefusal::InvalidRange);return false;}
        if(current_.size()>=kSunVsmMaxCasters||(d.animation&&!animationCapacityAvailable())){
            refuse(SunVsmCasterRefusal::Capacity);return false;
        }
        if(d.animation)++animationCasters_;
        current_.push_back(std::move(d));return true;
    }
    bool animationCapacityAvailable()const{return animationCasters_<kSunVsmMaxAnimationCasters;}
    // Host must enumerate EVERY omitted source, with a conservative bound
    // covering its full possible shadow geometry in the stable envelope.
    // Unknown or excessive coverage refuses the entire view, not just a tile.
    bool exclude(SunVsmWorldBounds bounds){
        if(sealed_||stats_.refusal!=SunVsmCasterRefusal::None)return false;
        if(!bounds.valid()){refuse(SunVsmCasterRefusal::Bounds);return false;}
        if(excludedWorld_.size()>=kSunVsmMaxExcludedBounds){
            refuse(SunVsmCasterRefusal::Capacity);return false;
        }
        excludedWorld_.push_back(bounds);return true;
    }
    bool seal(const SunVsmProjection& p,const SunVsmWorldBounds& envelope,bool complete){
        if(sealed_)return false;
        sealed_=true;
        if(!complete||!p.valid()||!envelope.valid())refuse(SunVsmCasterRefusal::Incomplete);
        if(stats_.refusal!=SunVsmCasterRefusal::None){forgetHistory();return false;}
        for(const auto& world:excludedWorld_){
            if(!sunVsmContainsBounds(envelope,world)){
                refuse(SunVsmCasterRefusal::Bounds);forgetHistory();return false;
            }
            const auto b=p.projectBounds(world);
            if(!b.valid()){refuse(SunVsmCasterRefusal::Bounds);forgetHistory();return false;}
            excludedLight_.push_back(b);
        }
        stats_.excludedSources=excludedLight_.size();
        std::sort(current_.begin(),current_.end());
        lightBounds_.reserve(current_.size());
        for(const auto& d:current_){
            if(!sunVsmContainsBounds(envelope,d.bounds())){
                refuse(SunVsmCasterRefusal::Bounds);forgetHistory();return false;
            }
            const auto b=p.projectBounds(d.bounds());
            if(!b.valid()){refuse(SunVsmCasterRefusal::Bounds);forgetHistory();return false;}
            lightBounds_.push_back(b);
            if(d.staticCaster)++stats_.staticCasters;else ++stats_.dynamicCasters;
        }
        stats_.casters=current_.size();
        stats_.fullInvalidation=previousRevision_!=p.spaceRevision;
        stats_.staticFullInvalidation=stats_.dynamicFullInvalidation=stats_.fullInvalidation;
        if(!stats_.fullInvalidation){
            size_t i=0,j=0;
            auto dirty=[&](const SunVsmCasterDraw& d){
                const auto b=p.projectBounds(d.bounds());
                auto append=[&](auto& changes,bool& full){
                    if(full)return;
                    if(!b.valid()||changes.size()>=kSunVsmMaxCasterChanges){
                        changes.clear();full=true;return;
                    }
                    changes.push_back({b,b});
                };
                append(changes_,stats_.fullInvalidation);
                // Even if the combined stream overflows, keep the other
                // domain's exact invalidation history independent.
                if(d.staticCaster)append(staticChanges_,stats_.staticFullInvalidation);
                else append(dynamicChanges_,stats_.dynamicFullInvalidation);
            };
            while(i<previous_.size()||j<current_.size()){
                if(j==current_.size()||(i<previous_.size()&&previous_[i]<current_[j])){
                    dirty(previous_[i++]);++stats_.removed;
                }else if(i==previous_.size()||current_[j]<previous_[i]){
                    dirty(current_[j++]);++stats_.added;
                }else{++i;++j;++stats_.unchanged;}
            }
        }else stats_.added=current_.size();
        stats_.dirtyRegions=changes_.size();stats_.staticDirtyRegions=staticChanges_.size();
        stats_.dynamicDirtyRegions=dynamicChanges_.size();stats_.complete=true;
        return true;
    }
    // Called only when the atlas update has accepted this frame's
    // invalidation stream. A refused/incomplete frame cannot advance history.
    void accept(uint64_t revision){
        if(!stats_.complete||!sealed_||!revision)return;
        previous_=current_;
        for(auto& d:previous_)d.strataLeaves={}; // history never owns sidecars
        previousRevision_=revision;
    }
    void forgetHistory(){previous_.clear();previousRevision_=0;}
    void suspend(){begin();forgetHistory();}
    const SunVsmCasterRosterStats& stats()const{return stats_;}
    std::span<const SunVsmCasterDraw> draws()const{return current_;}
    std::span<const SunVsmBounds> lightBounds()const{return lightBounds_;}
    std::span<const SunVsmBounds> excludedLightBounds()const{return excludedLight_;}
    std::span<const SunVsmWorldBounds> excludedWorldBounds()const{return excludedWorld_;}
    std::span<const SunVsmCasterChange> changes()const{return changes_;}
    std::span<const SunVsmCasterChange> staticChanges()const{return staticChanges_;}
    std::span<const SunVsmCasterChange> dynamicChanges()const{return dynamicChanges_;}
private:
    std::vector<SunVsmCasterDraw> current_,previous_;
    std::vector<SunVsmBounds> lightBounds_,excludedLight_;
    std::vector<SunVsmWorldBounds> excludedWorld_;
    std::vector<SunVsmCasterChange> changes_,staticChanges_,dynamicChanges_;
    SunVsmCasterRosterStats stats_;
    uint64_t previousRevision_=0;
    size_t animationCasters_=0;
    bool sealed_=false;
};

// Exact bounded CPU depth identity. This is intentionally not a hash and
// does not certify that the host enumerated all source owners. A host must
// independently certify completeness for each replay. No GPU sidecars escape.
enum class SunVsmCohortComparison : uint8_t {
    Match, Unavailable, Fence, Refused, Count, InvalidRecord, Record, Exclusion, Allocation
};
class SunVsmCasterCohort {
    std::vector<SunVsmCasterDraw> draws_;
    std::vector<std::array<float,6>> exclusions_;
    uint64_t fence_=0;
    bool valid_=false;
    static std::array<float,6> boxKey(const SunVsmWorldBounds& b){
        return {b.lo.x,b.lo.y,b.lo.z,b.hi.x,b.hi.y,b.hi.z};
    }
    static bool eligible(const SunVsmCasterDraw& d,uint64_t fence){
        return d.valid()&&(d.layout!=SunVsmCasterLayout::Terrain||
            (d.terrainFixedBase&&d.terrainFence==fence));
    }
public:
    bool capture(const SunVsmCasterRoster& roster,uint64_t fence){
        valid_=false;draws_.clear();exclusions_.clear();fence_=0;
        if(!fence||!roster.stats().complete||roster.stats().refusal!=SunVsmCasterRefusal::None||
           roster.draws().size()>kSunVsmMaxCasters||
           roster.excludedWorldBounds().size()>kSunVsmMaxExcludedBounds)return false;
        for(const auto& d:roster.draws())if(!eligible(d,fence))return false;
        try{
            draws_.assign(roster.draws().begin(),roster.draws().end());
            for(auto& d:draws_)d.strataLeaves={};
            std::sort(draws_.begin(),draws_.end());
            for(const auto& b:roster.excludedWorldBounds()){
                if(!b.valid())return false;
                exclusions_.push_back(boxKey(b));
            }
            std::sort(exclusions_.begin(),exclusions_.end());
        }catch(...){draws_.clear();exclusions_.clear();return false;}
        fence_=fence;valid_=true;return true;
    }
    bool valid()const noexcept{return valid_;}
    bool hasFixedTerrain()const noexcept{
        return valid_&&std::any_of(draws_.begin(),draws_.end(),[](const auto& d){return d.terrainFixedBase;});
    }
    size_t drawCount()const noexcept{return draws_.size();}
    size_t exclusionCount()const noexcept{return exclusions_.size();}
    // CPU vector storage only; shared animation allocations and allocator
    // overhead are not included. This is not a GPU memory measurement.
    size_t recordStorageBytes()const noexcept{
        return draws_.capacity()*sizeof(SunVsmCasterDraw)+exclusions_.capacity()*sizeof(std::array<float,6>);
    }
    SunVsmCohortComparison compare(const SunVsmCasterRoster& candidate,uint64_t fence)const{
        using Result=SunVsmCohortComparison;
        if(!valid_)return Result::Unavailable;
        if(fence!=fence_)return Result::Fence;
        if(candidate.stats().refusal!=SunVsmCasterRefusal::None)return Result::Refused;
        if(candidate.draws().size()!=draws_.size())return Result::Count;
        if(candidate.excludedWorldBounds().size()!=exclusions_.size())return Result::Exclusion;
        for(const auto& d:candidate.draws())if(!eligible(d,fence))return Result::InvalidRecord;
        try{
            auto same=[](const auto& a,const auto& b){return !(a<b)&&!(b<a);};
            // Identically ordered submissions avoid a temporary sort.
            if(!std::equal(draws_.begin(),draws_.end(),candidate.draws().begin(),same)){
                std::vector<const SunVsmCasterDraw*> sorted;sorted.reserve(draws_.size());
                for(const auto& d:candidate.draws())sorted.push_back(&d);
                std::sort(sorted.begin(),sorted.end(),[](auto x,auto y){return *x<*y;});
                for(size_t i=0;i<draws_.size();++i)
                    if(!same(draws_[i],*sorted[i]))return Result::Record;
            }
            std::vector<std::array<float,6>> boxes;boxes.reserve(exclusions_.size());
            for(const auto& b:candidate.excludedWorldBounds()){
                if(!b.valid())return Result::Exclusion;
                boxes.push_back(boxKey(b));
            }
            std::sort(boxes.begin(),boxes.end());return boxes==exclusions_?Result::Match:Result::Exclusion;
        }catch(...){return Result::Allocation;}
    }
    bool matches(const SunVsmCasterRoster& candidate,uint64_t fence)const{
        return compare(candidate,fence)==SunVsmCohortComparison::Match;
    }
};

// Bias the first domain's quota using last-frame demand and current exact
// invalidation. The second domain gets the first's unused job budget in
// this frame. Keep a minimum share when both domains might need new pages.
inline size_t sunVsmSplitStaticBudget(size_t total,bool history,
        size_t previousStaticMisses,size_t previousDynamicMisses,
        bool staticDirty,bool dynamicDirty){
    if(total<2)return total;
    const size_t minimum=std::max(size_t(1),total/4);
    if(history){
        const bool staticBusy=previousStaticMisses>0||staticDirty;
        const bool dynamicBusy=previousDynamicMisses>0||dynamicDirty;
        if(staticBusy&&!dynamicBusy)return total-minimum;
        if(!staticBusy&&dynamicBusy)return minimum;
    }
    return total/2;
}
inline size_t sunVsmRemainingPageBudget(size_t total,size_t scheduled){
    return total-std::min(total,scheduled);
}
struct SunVsmCasterPageStats {
    SunVsmCasterRosterStats roster;
    SunVsmDepthStats depth; // combined, or static in split mode
    SunVsmDepthStats dynamicDepth;
    bool splitRequested=false;
    size_t totalPageBudget=0,staticPageBudget=0,dynamicPageBudget=0;
    size_t testedCasters=0,encodedCasters=0;
    size_t encodedStaticCasters=0,encodedDynamicCasters=0;
    SunVsmInstanceBatchStats animationBatches{};
    uint64_t encodedTriangles=0;
    size_t strataPageSelections=0,strataRangeDraws=0;
    uint64_t strataTrianglesAvoided=0;
    size_t strataTreeBuilds=0,strataTreeVisits=0,strataTreeBudgetFallbacks=0;
    size_t strataStreamedSelections=0,strataStreamedFallbacks=0;
    bool sampleBindingReady=false;
    SunVsmCasterRefusal refusal=SunVsmCasterRefusal::None;
};

// Per-renderer diagnostic owner. The host supplies the ordinary rigid sun
// shadow pipeline bindings, preserving shader/depth bias semantics. Only
// checked draws may publish. Uncertified sources never expose a binding.
// Read-only same-frame lease. A publication owns no GPU resources; the
// atlas owner explicitly revokes it before any update or retirement.
class SunVsmPagePublication {
    friend class SunVsmCasterPages;
    bool live_=false;
public:
    SunVsmPagePublication()=default;
    SunVsmPagePublication(const SunVsmPagePublication&)=delete;
    SunVsmPagePublication& operator=(const SunVsmPagePublication&)=delete;
    SunVsmPagePublication(SunVsmPagePublication&&)=delete;
    SunVsmPagePublication& operator=(SunVsmPagePublication&&)=delete;
    const gfx::Device* device=nullptr;
    uint64_t ownerPublication=0;
    SunVsmProjection projection{};
    SunVsmDepthBinding binding{};
    SunVsmCasterCohort cohort{};
    bool readable(const gfx::Device& d,const SunVsmAudience& consumer,
            uint64_t owner,uint64_t epoch)const noexcept{
        return live_&&device==&d&&d.gpuHealthy()&&binding.valid()&&projection.valid()&&
            binding.frameFence==d.gpuSubmissionFence()&&
            binding.frame.spaceRevision==projection.spaceRevision&&
            sunVsmMayShareCasterPublication(projection.audience,consumer,
                ownerPublication,owner,projection.worldEpoch,epoch)&&
            projection.audience.view!=consumer.view;
    }
};

class SunVsmCasterPages {
public:
    using Draw=SunVsmSingleDraw;
    using InstanceDraw=SunVsmInstanceDraw;
    explicit SunVsmCasterPages(int physicalPages=kSunVsmReferencePhysicalPages):physicalPages_(physicalPages){}
    ~SunVsmCasterPages(){revokePublication();}
    // beginScene resets the write-side roster, not the already published
    // same-fence read-only view. Any next write revokes the publication.
    void begin(){roster_.begin();stats_={};binding_={};}
    void suspend(){revokePublication();roster_.suspend();stats_={};binding_={};splitBudgetHistory_=false;}
    SunVsmCasterRoster& roster(){return roster_;}
    const SunVsmCasterRoster& roster()const{return roster_;}
    const SunVsmCasterPageStats& stats()const{return stats_;}
    // Only the same-fence primary owner may survive an explicit receiver-only
    // replay. Do not retain history across arbitrary unrequested frames.
    bool ownsPublication(const SunVsmPagePublication& p)const noexcept{return publication_.get()==&p;}
    bool sameFenceOwner(const gfx::Device& d)const noexcept{
        return atlasDevice_==&d&&lastFence_&&lastFence_==d.gpuSubmissionFence();
    }
    bool update(gfx::Device& d,const SunVsmProjection& p,const SunVsmFrame& f,
                const SunVsmWorldBounds& envelope,std::span<const SunVsmRequest> requests,
                bool complete,const Draw& draw,bool split=false,int pageJobs=kSunVsmMaxPageJobs,
                const InstanceDraw& instanceDraw={},size_t instanceLimit=0) {
        revokePublication();binding_={};stats_={};stats_.splitRequested=split;
        const size_t totalBudget=size_t(clampSunVsmPageJobs(pageJobs));
        stats_.totalPageBudget=totalBudget;
        const auto fence=d.gpuSubmissionFence();
        if((atlasDevice_&&atlasDevice_!=&d)||!fence||fence<=lastFence_||!f.valid()||f.spaceRevision!=p.spaceRevision||!draw){
            roster_.forgetHistory();splitBudgetHistory_=false;
            stats_.refusal=SunVsmCasterRefusal::WrongFrame;return false;
        }
        atlasDevice_=&d;lastFence_=fence;
        // The primary atlas changes meaning on a mode switch. Its old
        // combined/static contents must never be treated as the new domain.
        if(!modeKnown_||previousSplit_!=split){roster_.forgetHistory();splitBudgetHistory_=false;}
        modeKnown_=true;previousSplit_=split;
        const bool sealed=roster_.seal(p,envelope,complete);
        stats_.roster=roster_.stats();
        if(!sealed){
            splitBudgetHistory_=false;stats_.refusal=stats_.roster.refusal;
            if(atlas_.ready())atlas_.update(f,{},0,{},true,{});
            if(dynamicAtlas_.ready())dynamicAtlas_.update(f,{},0,{},true,{});
            stats_.depth=atlas_.stats();stats_.dynamicDepth=dynamicAtlas_.stats();return false;
        }
        // No physical allocation until some receiver demand exists.
        if(!attempted_&&totalBudget&&!requests.empty()){
            attempted_=true;
            atlas_.initialize(d,physicalPages_);
        }
        if(!atlas_.ready()){
            roster_.forgetHistory();splitBudgetHistory_=false;
            if(attempted_)stats_.refusal=SunVsmCasterRefusal::Atlas;
            stats_.depth=atlas_.stats();return false;
        }
        if(split&&!dynamicAttempted_&&totalBudget&&!requests.empty()){
            dynamicAttempted_=true;
            dynamicAtlas_.initialize(d,physicalPages_);
        }
        if(split&&!dynamicAtlas_.ready()){
            roster_.forgetHistory();splitBudgetHistory_=false;
            if(dynamicAttempted_)stats_.refusal=SunVsmCasterRefusal::Atlas;
            stats_.depth=atlas_.stats();stats_.dynamicDepth=dynamicAtlas_.stats();return false;
        }
        const auto draws=roster_.draws();
        const auto bounds=roster_.lightBounds();
        // Project bounded leaf metadata lazily, once per touched caster.
        // Fall back to the original primitive on any proof/budget refusal.
        struct ProjectedStrata {
            std::vector<SunVsmBounds> bounds;
            SunVsmStrataPageTree tree;
        };
        std::map<size_t,ProjectedStrata> strataProjected;
        size_t remainingLeaves=65536,remainingTreeVisits=262144;
        std::vector<SunVsmStrataPageRange> selected,resolved;
        auto encode=[&](const SunVsmRasterPage& page,int domain){
            mat4 matrix;
            if(!p.pageMatrix(page.page,d.info().clipDepthZeroToOne,matrix))return false;
            SunVsmPageAnimationBatch batch(draw,instanceDraw,instanceLimit,stats_.animationBatches);
            for(size_t i=0;i<draws.size();++i){
                if(domain>=0&&draws[i].staticCaster!=(domain==0))continue;
                ++stats_.testedCasters;
                if(!bounds[i].touches(page.page))continue;
                const auto& original=draws[i];
                bool optimized=false;
                const auto& leaf=original.strataLeaves;
                if(!original.alphaEpoch&&!original.animation&&leaf.valid()){
                    auto found=strataProjected.find(i);
                    if(found==strataProjected.end()&&leaf.leaves->size()<=remainingLeaves){
                        remainingLeaves-=leaf.leaves->size();
                        ProjectedStrata projected;
                        if(sunVsmProjectStrataLeaves(*leaf.leaves,original.matrix(),p,projected.bounds)&&
                           projected.tree.build(*leaf.leaves,projected.bounds))++stats_.strataTreeBuilds;
                        found=strataProjected.emplace(i,std::move(projected)).first;
                    }
                    bool rangesReady=false;
                    if(found!=strataProjected.end()&&found->second.tree.valid()){
                        size_t visits=0;
                        rangesReady=found->second.tree.select(*leaf.leaves,found->second.bounds,
                            page.page,selected,visits,remainingTreeVisits);
                        remainingTreeVisits-=visits;
                        stats_.strataTreeVisits+=visits;
                        if(!rangesReady)++stats_.strataTreeBudgetFallbacks;
                    }
                    const bool resolvedReady=rangesReady&&sunVsmResolveStrataRanges(leaf,selected,resolved);
                    if(rangesReady&&!resolvedReady&&leaf.residentRanges)++stats_.strataStreamedFallbacks;
                    if(resolvedReady){
                        uint64_t indices=0;
                        gfx::BufferInfo ib{};
                        bool valid=d.bufferInfo(leaf.index,ib);
                        for(const auto& range:resolved){
                            const uint64_t end=uint64_t(range.firstIndex)+range.indexCount;
                            if(end>UINT32_MAX||end*sizeof(uint32_t)>ib.logicalBytes)valid=false;
                            indices+=range.indexCount;
                        }
                        if(valid&&indices<original.indexCount){
                            if(!batch.flush(matrix))return false;
                            for(const auto& range:resolved){
                                auto part=original;
                                part.index=leaf.index;part.firstIndex=range.firstIndex;
                                part.indexCount=range.indexCount;part.strataLeaves={};
                                if(!draw(part,matrix))return false; // partial write must not publish
                            }
                            ++stats_.strataPageSelections;stats_.strataRangeDraws+=resolved.size();
                            if(leaf.residentRanges)++stats_.strataStreamedSelections;
                            stats_.strataTrianglesAvoided+=(original.indexCount-indices)/3;
                            stats_.encodedTriangles+=indices/3;optimized=true;
                        }
                    }
                }
                if(!optimized){
                    if(!batch.append(original,matrix))return false;
                    stats_.encodedTriangles+=original.indexCount/3;
                }
                ++stats_.encodedCasters;
                if(draws[i].staticCaster)++stats_.encodedStaticCasters;
                else ++stats_.encodedDynamicCasters;

            }
            return batch.flush(matrix); // empty, completely certified tile is valid
        };
        if(split){
            // Preserve the host's total job bound, but do not waste a static
            // reservation on resident or already-pending static pages.
            const size_t budget=sunVsmSplitStaticBudget(totalBudget,splitBudgetHistory_,
                previousStaticMisses_,previousDynamicMisses_,
                stats_.roster.staticFullInvalidation||stats_.roster.staticDirtyRegions>0,
                stats_.roster.dynamicFullInvalidation||stats_.roster.dynamicDirtyRegions>0);
            stats_.staticPageBudget=budget;
            auto a=atlas_.update(f,requests,budget,roster_.staticChanges(),
                stats_.roster.staticFullInvalidation,[&](gfx::Device&,const SunVsmRasterPage& page){
                    return encode(page,0);
                },roster_.excludedLightBounds());
            stats_.dynamicPageBudget=sunVsmRemainingPageBudget(totalBudget,
                atlas_.stats().frameFence==fence?atlas_.stats().jobsScheduled:budget);
            auto b=dynamicAtlas_.update(f,requests,stats_.dynamicPageBudget,roster_.dynamicChanges(),
                stats_.roster.dynamicFullInvalidation,[&](gfx::Device&,const SunVsmRasterPage& page){
                    return encode(page,1);
                },roster_.excludedLightBounds());
            binding_=sunVsmPairDepthBindings(a,b);
            stats_.dynamicDepth=dynamicAtlas_.stats();
        }else binding_=atlas_.update(f,requests,totalBudget,roster_.changes(),
            stats_.roster.fullInvalidation,[&](gfx::Device&,const SunVsmRasterPage& page){
                return encode(page,-1);
            },roster_.excludedLightBounds());
        stats_.depth=atlas_.stats();
        if(stats_.depth.frameFence==fence&&(!split||stats_.dynamicDepth.frameFence==fence)){
            roster_.accept(p.spaceRevision);
            splitBudgetHistory_=split;
            previousStaticMisses_=stats_.depth.requestMisses;
            previousDynamicMisses_=stats_.dynamicDepth.requestMisses;
        }else{roster_.forgetHistory();splitBudgetHistory_=false;}
        stats_.sampleBindingReady=binding_.valid();
        if(binding_.valid())bindingProjection_=p;
        return binding_.valid();
    }
    // Borrowed current-frame resources only. A consumer must also pack
    // and validate the matching projection/window/fence via sunVsmPackSampling.
    // No implicit production shader activation.
    SunVsmDepthBinding bindingForFrame(uint64_t fence)const{
        return binding_.valid()&&binding_.frameFence==fence?binding_:SunVsmDepthBinding{};
    }
    std::weak_ptr<const SunVsmPagePublication> publishForViews(const gfx::Device& device,
            const SunVsmProjection& projection,uint64_t ownerPublication){
        const auto binding=bindingForFrame(device.gpuSubmissionFence());
        // Revision numbers are tracker-local: verify the complete light-space
        // basis, depth interval and audience against the actual encoded packet.
        const auto& encoded=bindingProjection_;
        if(atlasDevice_!=&device||!device.gpuHealthy()||
           !ownerPublication||!projection.valid()||!projection.audience.unrestricted()||
           !projection.audience.audience||!binding.valid()||!stats_.roster.complete||
           binding.frame.spaceRevision!=projection.spaceRevision||
           encoded.spaceRevision!=projection.spaceRevision||
           encoded.worldEpoch!=projection.worldEpoch||encoded.audience!=projection.audience||
           !sunVsmSamePoint(encoded.right,projection.right)||
           !sunVsmSamePoint(encoded.up,projection.up)||
           !sunVsmSamePoint(encoded.towardsSun,projection.towardsSun)||
           encoded.minLightZ!=projection.minLightZ||encoded.maxLightZ!=projection.maxLightZ)return {};
        auto next=std::make_shared<SunVsmPagePublication>();
        next->device=&device;next->ownerPublication=ownerPublication;
        next->projection=encoded;next->binding=binding;next->live_=true;
        // A camera-dependent terrain publication is still usable by the
        // legacy externally-certified lane, never the checked cohort lane.
        (void)next->cohort.capture(roster_,binding.frameFence);
        revokePublication();publication_=std::move(next);return publication_;
    }
    // Diagnostic readback only, not a shader binding.
    gfx::TextureHandle depthForReadback()const{
        return binding_.valid()?atlas_.depthForReadback():gfx::TextureHandle{};
    }
    void releaseAfterIdle(){
        revokePublication();atlas_.releaseAfterIdle();dynamicAtlas_.releaseAfterIdle();suspend();
        attempted_=dynamicAttempted_=modeKnown_=false;lastFence_=0;
        atlasDevice_=nullptr;bindingProjection_={};
    }
private:
    void revokePublication()noexcept{if(publication_)publication_->live_=false;publication_.reset();}
    std::shared_ptr<SunVsmPagePublication> publication_;
    const int physicalPages_;
    SunVsmCasterRoster roster_;
    SunShadowDepthAtlas atlas_,dynamicAtlas_;
    SunVsmDepthBinding binding_;
    const gfx::Device* atlasDevice_=nullptr;
    SunVsmProjection bindingProjection_{};
    SunVsmCasterPageStats stats_;
    uint64_t lastFence_=0;
    bool attempted_=false,dynamicAttempted_=false,modeKnown_=false,previousSplit_=false;
    bool splitBudgetHistory_=false;
    size_t previousStaticMisses_=0,previousDynamicMisses_=0;
};
} // namespace aiverse::render
