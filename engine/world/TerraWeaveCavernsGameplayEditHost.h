#pragma once
// TerraWeave Caverns Stage34: game-independent live edit preparation host.
// A brush edit -> versioned SDF -> worker meshes -> native collision/nav
// shadow sources -> GPU shard staging. A separate EXCLUSIVE owner barrier
// remains mandatory for gameplay publication; Box3D Scene::create is live.
// Never report committed gameplay just because CPU/GPU preparation completed.
#include "engine/world/TerraWeaveCavernsEditRuntime.h"
#include "engine/world/TerraWeaveCavernsVolumePhysicsStage.h"
#include "engine/world/TerraWeaveCavernsAuthoredNavStage.h"
#include "engine/render/TerraWeaveCavernsShardGpuHost.h"
#include "engine/world/TerraWeaveCavernsOwnedRimGroup.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave::caverns {

struct CaveGameplayEditStats {
    size_t dirty=0,workers=0,cpuReady=0,gpuPending=0,gpuRetired=0;
    uint64_t requestedRevision=0,stagedRevision=0,committedRevision=0;
    bool prepared=false;
};

// Owner callback runs between physics ticks and outside render passes.
// Must quiesce ALL readers and implement real all-or-none publication of
// SpatialWorld, Box3D and Navigation before reporting success.
// NOTE: existing Stage26 shadows are NOT globally rollback-safe; a host
// without a genuine transaction must return false and keep old gameplay.
struct CaveGameplayCommitView {
    const std::vector<CavePreparedEdit>& meshes;
    const std::vector<CaveShardSnapshot>& visualShards;
    std::map<ChunkKey3,std::unique_ptr<CaveVolumePhysicsStage>,KeyLess>& physics;
    CaveAuthoredNavStage& navigation;
    const CaveVolumeSnapshot& snapshot;
    uint64_t visualRevision;
    const CaveSurfaceGroupPlan* rimGroup=nullptr;
};

class CaveGameplayEditHost {
public:
    using ColliderIdAllocator=std::function<uint32_t(ChunkKey3,size_t)>;
    using TerrainHeight=CaveNavSource::Height;
    using CommitOwners=std::function<bool(const CaveGameplayCommitView&)>;

    explicit CaveGameplayEditHost(uint32_t resolution=16,
                                  int32_t spacingCm=100,
                                  CaveShardConfig shardConfig={},
                                  size_t dirtyBudget=1024,
                                  size_t workers=2)
        :worker_(resolution,spacingCm,dirtyBudget,workers),
         geometry_(shardConfig) {}

    CaveGameplayEditHost(const CaveGameplayEditHost&)=delete;
    CaveGameplayEditHost& operator=(const CaveGameplayEditHost&)=delete;

    // World authoring event. Caller supplies the exact resulting snapshot
    // and affected SDF bounds (for Undo, union of old/new influences).
    // A new version invalidates all not-yet-committed resource preparation.
    void edited(CaveDirtyBounds bounds,
                std::shared_ptr<const CaveVolumeSnapshot> source) {
        if(!source||!source->sourceRevision)
            throw std::invalid_argument("Caverns missing game edit snapshot");
        // Saved MapDoc Undo may restore an older sourceRevision. Native jobs
        // need a strictly increasing runtime epoch independent of saved JSON.
        if(runtimeEpoch_==UINT64_MAX)
            throw std::overflow_error("Caverns game edit epoch overflow");
        auto copy=std::make_shared<CaveVolumeSnapshot>(*source);
        canonicalizeCaveSnapshot(*copy);
        const uint64_t next=std::max(runtimeEpoch_,copy->sourceRevision);
        if(next==UINT64_MAX)
            throw std::overflow_error("Caverns game edit revision overflow");
        copy->sourceRevision=next+1;
        cancelPending();
        worker_.invalidate(bounds,copy);
        snapshot_=std::move(copy);
        runtimeEpoch_=snapshot_->sourceRevision;
        authoredRevision_=source->sourceRevision;
        if(!activeRimKeys_.empty()||rimPlan_)rimBarrierClosed_=true;
        rimPlan_.reset();rimRequests_.clear();
    }

    // Full sparse rebuild of the edit-owned native projection. External
    // streamed owners must first retire their leases via their own barrier.
    void restoreAuthoredSnapshot(CaveDirtyBounds fallback,
                                 std::shared_ptr<const CaveVolumeSnapshot> source,
                                 uint32_t resolution,int32_t spacingCm,size_t budget) {
        if(!source||!source->sourceRevision||runtimeEpoch_==UINT64_MAX)
            throw std::invalid_argument("Caverns restore snapshot");
        auto keys=geometry_.catalog().committedKeys();
        for(const auto& key:keys)
            if(!physics_.contains(key))
                throw std::logic_error("Caverns external stream lease requires explicit restore");
        for(const auto& key:worker_.dirtyKeys())keys.insert(key);
        if(keys.empty())
            for(const auto& key:dirtyCaveChunks(fallback,resolution,spacingCm,budget))
                keys.insert(key);
        if(keys.size()>budget)throw std::length_error("Caverns restore resident budget");
        auto copy=std::make_shared<CaveVolumeSnapshot>(*source);
        canonicalizeCaveSnapshot(*copy);
        const auto next=std::max(runtimeEpoch_,copy->sourceRevision);
        if(next==UINT64_MAX)throw std::overflow_error("Caverns restore epoch");
        copy->sourceRevision=next+1;
        cancelPending();
        worker_.invalidateKeys(keys,copy);
        snapshot_=std::move(copy);runtimeEpoch_=snapshot_->sourceRevision;
        authoredRevision_=source->sourceRevision;
        if(!activeRimKeys_.empty()||rimPlan_)rimBarrierClosed_=true;
        rimPlan_.reset();rimRequests_.clear();
    }

    bool consumeAuthoringOperation(const Json& result,
                                   std::shared_ptr<const CaveVolumeSnapshot> source) {
        if(!source || !result.isObject()||
           !result.getBool("ok",false)||
           !result["dirtyBounds"].isObject())return false;
        if(result.getInt("revision",0)!=int64_t(source->sourceRevision))
            throw std::invalid_argument("Caverns authoring operation revision mismatch");
        const Json& b=result["dirtyBounds"];
        edited({b.getInt("minXcm"),b.getInt("minYcm"),b.getInt("minZcm"),
                b.getInt("maxXcm"),b.getInt("maxYcm"),b.getInt("maxZcm")},
               std::move(source));
        return true;
    }

    // Caller owns the frozen surface plan and actual reader exclusion.
    // One isolated rim per existing chunk slot; all old rim slots must be
    // regenerated in this edit epoch (including removed entrances).
    bool configureRimGroup(std::shared_ptr<const CaveSurfaceGroupPlan> plan,
            std::vector<CaveOwnedRimRequest> requests,
            const std::function<bool()>& exclusive,bool expandRequiredSlots=false){
        if(!snapshot_||!plan||!exclusive||!exclusive()||stagedRevision_||gpuBatch_||
           committedRevision_==snapshot_->sourceRevision||plan->authorityRevision!=authoredRevision_||
           !plan->surfaceEpoch||plan->surfaceEpoch<=committedRimSurfaceEpoch_||
           requests.size()<plan->rims.size()||requests.size()>64)return false;
        const auto dirty=worker_.dirtyKeys();
        std::set<ChunkKey3,KeyLess> keys;
        std::map<uint64_t,Fixed> planes;
        for(const auto& request:requests){
            const auto [plane,inserted]=planes.emplace(request.entranceId,request.lowerPlane);
            if((!inserted&&plane->second!=request.lowerPlane)||!keys.insert(request.key).second||
               (!expandRequiredSlots&&std::find(dirty.begin(),dirty.end(),request.key)==dirty.end())||
               std::none_of(plan->rims.begin(),plan->rims.end(),[&](const auto& rim){return rim.entranceId==request.entranceId;}))return false;
            // Never steal an externally streamed native slot.
            if(geometry_.catalog().find(request.key)&&!physics_.contains(request.key))return false;
        }
        if(planes.size()!=plan->rims.size())return false;
        for(const auto& key:activeRimKeys_){
            if(!expandRequiredSlots&&std::find(dirty.begin(),dirty.end(),key)==dirty.end())return false;
            keys.insert(key);
        }
        if(expandRequiredSlots){
            for(const auto& key:keys)if(geometry_.catalog().find(key)&&!physics_.contains(key))return false;
            if(!exclusive())return false;
            worker_.expandPendingKeys(keys);
        }
        rimPlan_=std::move(plan);rimRequests_=std::move(requests);
        rimBarrierClosed_=true;return true;
    }
    bool rimPublicationBlocked()const noexcept{return rimBarrierClosed_;}
    bool ownsRimChunk(ChunkKey3 key)const noexcept{return activeRimKeys_.contains(key);}
    const std::set<ChunkKey3,KeyLess>& activeRimKeys()const noexcept{return activeRimKeys_;}
    uint64_t committedRimSurfaceEpoch()const noexcept{return committedRimSurfaceEpoch_;}
    const CaveSurfaceGroupPlan* rimGroup()const noexcept{return rimPlan_.get();}
    std::shared_ptr<const CaveSurfaceGroupPlan> frozenRimGroup()const noexcept{return rimPlan_;}
    bool rimVolumeCommitted(const CaveSurfaceGroupPlan& plan)const noexcept{
        if(rimPlan_.get()!=&plan||committedRimSurfaceEpoch_!=plan.surfaceEpoch||
           !snapshot_||committedRevision_!=snapshot_->sourceRevision||activeRimKeys_.size()!=rimRequests_.size())return false;
        for(const auto& request:rimRequests_){
            const auto* source=geometry_.catalog().find(request.key);
            const auto it=physics_.find(request.key);
            if(!activeRimKeys_.contains(request.key)||!source||!source->preserveExactSurface||
               source->sourceRevision!=committedRevision_||it==physics_.end()||!it->second||
               it->second->spatialOwner().activeRevision()!=committedRevision_||
               it->second->boxOwner().activeRevision()!=committedRevision_)return false;
        }
        return true;
    }
    // Native volume commit alone is NOT surface/GI/nav readiness. The
    // outer host proves ALL matching owners before unblocking readers.
    bool finishRimGroup(const std::function<bool(const CaveSurfaceGroupPlan&)>& ready,
                         const std::function<bool()>& exclusive){
        if(!rimBarrierClosed_||!rimPlan_||!exclusive||!exclusive()||!ready||
           committedRevision_!=stats().requestedRevision||
           !rimVolumeCommitted(*rimPlan_)||
           !ready(*rimPlan_)||!exclusive())return false;
        rimBarrierClosed_=false;return true;
    }

    // Optional game-owner budget: stage a full cross-shard batch over
    // several pre-render frames. The final owner barrier publishes all
    // staged shards at once; CPU physics/NavMesh shadows remain pending.
    void setGpuUploadLimits(CaveGpuUploadLimits limits){
        geometry_.setUploadLimits(limits);
    }
    CaveGpuUploadStats gpuUploadStats()const noexcept{
        return geometry_.uploadStats();
    }
    CaveGeometrySwapOwner::MemoryStats gpuMemoryStats()const noexcept{
        return geometry_.memoryStats();
    }
    CaveEditTick pumpCpu(size_t budget=8) {
        return worker_.tick(budget);
    }

    // Owner pre-render / between-steps operation. Stages ALL affected cave
    // collision meshes, one authored NavMesh and all modified GPU shards.
    // Must not call while the graphics device has an open render pass.
    // Global collider ID allocator must reserve disjoint ranges across
    // ALL resident engine publishers before staging.
    bool stageReady(gfx::Device& device,
                    const world::SpatialWorld& spatial,
                    CaveNavConfig navConfig,TerrainHeight terrainHeight,
                    const ColliderIdAllocator& colliderIds,
                    uint64_t visualRevision,
                    CaveBatchSpec geometryOptions={}) {
        if(!snapshot_ || !visualRevision || stagedRevision_ || (rimBarrierClosed_&&!rimPlan_))return false;
        // Stage38 pacing: a single consistent batch is prepared once, then
        // its GPU shard uploads advance under the configured frame budget.
        if(gpuBatch_)
            return pumpGpuBatch(device,visualRevision,geometryOptions);
        if(!colliderIds || !terrainHeight)return false;
        auto candidates=worker_.certifiedCandidates();
        if(candidates.empty())return false;
        const uint64_t sourceRevision=snapshot_->sourceRevision;
        for(const auto& c:candidates)
            if(c.candidate.sourceRevision!=sourceRevision ||
               c.dirty.sourceRevision!=sourceRevision)return false;
        // Prepare-only native physics. No Box3D body is created here.
        try {
            std::map<ChunkKey3,CaveCollisionPrepared,KeyLess> exact;
            stagedRimKeys_.clear();
            if(rimPlan_){
                std::map<uint64_t,CaveOwnedRimGroupRequest> groups;
                for(const auto& request:rimRequests_){
                    auto& g=groups[request.entranceId];g.entranceId=request.entranceId;
                    g.lowerPlane=request.lowerPlane;g.keys.push_back(request.key);
                }
                for(const auto& [id,group]:groups){
                    (void)id;
                    std::vector<CaveCertifiedChunk> sources;
                    for(const auto& key:group.keys){
                        const auto it=std::find_if(candidates.begin(),candidates.end(),[&](const auto& c){return c.dirty.key==key;});
                        if(it==candidates.end())throw std::logic_error("Caverns rim source is not in certified dirty batch");
                        sources.push_back(it->candidate);
                    }
                    if(sources.size()==1){
                        const CaveOwnedRimRequest request{group.keys.front(),group.entranceId,group.lowerPlane};
                        auto owned=prepareOwnedRimChunk(sources.front(),request,*rimPlan_,*snapshot_);
                        const auto rim=std::find_if(rimPlan_->rims.begin(),rimPlan_->rims.end(),[&](const auto& r){return r.entranceId==group.entranceId;});
                        if(rim==rimPlan_->rims.end()||!matchesCaveSurfaceRim(*rim,owned.replacement.collar.terrainBoundary))
                            throw std::invalid_argument("Caverns prepared rim mismatch");
                        auto it=std::find_if(candidates.begin(),candidates.end(),[&](const auto& c){return c.dirty.key==request.key;});
                        it->candidate=std::move(owned.candidate);
                        exact.emplace(request.key,std::move(owned.replacement.collision));stagedRimKeys_.insert(request.key);
                    }else{
                        auto owned=prepareOwnedRimGroup(sources,group,*rimPlan_,*snapshot_);
                        for(auto& slot:owned.slots){
                            const auto key=slot.candidate.mesh.key;
                            auto it=std::find_if(candidates.begin(),candidates.end(),[&](const auto& c){return c.dirty.key==key;});
                            if(it==candidates.end()||!exact.emplace(key,std::move(slot.collision)).second)
                                throw std::logic_error("Caverns duplicate exact slot");
                            it->candidate=std::move(slot.candidate);stagedRimKeys_.insert(key);
                        }
                    }
                }
                if(stagedRimKeys_.size()!=rimRequests_.size())throw std::logic_error("Caverns incomplete rim slot group");
            }
            preparedPhysics_.reserve(candidates.size());
            for(const auto& c:candidates) {
                auto& owner=physics_[c.dirty.key];
                if(!owner)owner=std::make_unique<CaveVolumePhysicsStage>();
                const auto found=exact.find(c.dirty.key);
                const auto collision=found==exact.end()?prepareCaveVolumeCollision(c.candidate.mesh,c.candidate.resolution,c.candidate.spacingCm,sourceRevision):found->second;
                const uint32_t firstId=colliderIds(c.dirty.key,collision.triangles.size());
                if(!owner->prepareExact(collision,firstId,spatial))
                    throw std::runtime_error("Caverns collision stage refused");
                preparedPhysics_.push_back(c.dirty.key);
            }
            if(!navigation_.prepare(worker_.indexedSnapshot(),navConfig,
                                    std::move(terrainHeight)))
                throw std::runtime_error("Caverns authored navigation stage refused");
            std::vector<CaveBatchChunk> chunks;
            chunks.reserve(candidates.size());
            for(const auto& item:candidates) {
                CaveBatchChunk chunk;
                chunk.mesh=item.candidate.mesh;
                chunk.revision=item.candidate.renderRevision;
                chunk.sourceRevision=item.candidate.sourceRevision;
                chunk.generatorVersion=snapshot_->generatorVersion;
                chunk.resolution=item.candidate.resolution;
                chunk.spacingCm=item.candidate.spacingCm;
                chunk.preserveExactSurface=stagedRimKeys_.contains(item.dirty.key);
                chunks.push_back(std::move(chunk));
            }
            const auto groups=groupCaveEditsByShard(
                chunks,geometry_.catalog().config());
            auto planned=planCaveMixedLodShardBatch(
                geometry_.catalog(),groups,visualRevision);
            if(!planned.ready()){
                if(!planned.visual.rebuild.empty())
                    (void)worker_.requestLodRepairs(planned.visual.rebuild);
                throw std::runtime_error(
                    "Caverns mixed LOD requires same-snapshot repair");
            }
            stagedMeshes_=candidates;
            stagedVisualRevision_=visualRevision;
            gpuBatchSpec_=geometryOptions;
            gpuBatch_=std::make_unique<CaveMixedLodShardBatch>(
                std::move(planned));
        } catch(...) {
            cancelPending();
            throw;
        }
        // First upload is admitted now; subsequent shards are admitted by
        // later owner frames without redoing collision or nav preparation.
        return pumpGpuBatch(device,visualRevision,geometryOptions);
    }

    // Resume one prospective GPU shard upload. No mixed-epoch publish;
    // all shards remain invisible until commitAtOwnerBarrier is called.
    // Compatibility argument: the batch must use the options frozen at stageReady.
    bool pumpGpuBatch(gfx::Device& device,uint64_t visualRevision,
                      CaveBatchSpec /*spec*/={}) {
        if(!gpuBatch_||stagedVisualRevision_!=visualRevision ||
           !snapshot_||!gpuBatch_->ready())return false;
        if(gpuBatchIndex_>=gpuBatch_->snapshots.size())return false;
        const auto& shard=gpuBatch_->snapshots[gpuBatchIndex_];
        if(!geometry_.stagePlannedShard(device,shard,gpuBatch_->visual,gpuBatchSpec_))
            return false; // frame budget / GPU owner pressure; retry later
        stagedShards_.push_back(shard.shard);
        ++gpuBatchIndex_;
        if(gpuBatchIndex_==gpuBatch_->snapshots.size()){
            stagedRevision_=snapshot_->sourceRevision;
            gpuBatch_.reset();gpuBatchIndex_=0;
            return true;
        }
        return false;
    }

    // Typical game-owner frame hook, after an authored event, outside an
    // active render pass: advance CPU jobs and stage the full matching
    // geometry/collision/nav resources automatically once ready. It does not
    // run or fake the later exclusive game-world commit.
    CaveEditTick advance(gfx::Device& device,
                         const world::SpatialWorld& spatial,
                         CaveNavConfig navConfig,TerrainHeight terrainHeight,
                         const ColliderIdAllocator& colliderIds,
                         uint64_t nextVisualRevision,
                         size_t cpuJobBudget=2,
                         CaveBatchSpec graphicsOptions={}) {
        auto tick=pumpCpu(cpuJobBudget);
        if(!stagedRevision_ && !worker_.inFlight() && tick.pending &&
           tick.ready==tick.pending) {
            // stageReady is deliberately fail-closed; callers can inspect
            // stats and retry if a GPU budget or a source validation fails.
            (void)stageReady(device,spatial,navConfig,std::move(terrainHeight),
                             colliderIds,nextVisualRevision,graphicsOptions);
        }
        return tick;
    }

    // No implicit success callback: the host must actually own a quiescent,
    // rollback-safe physical/nav commit. In particular, the Stage26 Box3D
    // create+destroy procedure is not by itself a global atomic transaction.
    // The callback is invoked before visual activation, with old GPU scene
    // still visible. If false, gameplay dirty queue remains outstanding.
    bool commitAtOwnerBarrier(const CommitOwners& commitOwners) {
        if(!stagedRevision_||!snapshot_||!commitOwners ||
           snapshot_->sourceRevision!=stagedRevision_ ||
           !navigation_.staged(stagedRevision_) ||
           preparedPhysics_.size()!=stagedMeshes_.size())return false;
        for(const auto& key:preparedPhysics_){
            const auto it=physics_.find(key);
            if(it==physics_.end()||!it->second->prepared(stagedRevision_))
                return false;
        }
        const bool accepted=worker_.publishReady([&](const auto& current){
            if(current.size()!=stagedMeshes_.size())return false;
            for(size_t i=0;i<current.size();++i)
                if(current[i].dirty.key!=stagedMeshes_[i].dirty.key ||
                   current[i].dirty.serial!=stagedMeshes_[i].dirty.serial ||
                   current[i].candidate.renderRevision!=
                       stagedMeshes_[i].candidate.renderRevision)
                    return false;
            return geometry_.activateGroup(stagedShards_,
                [&](const std::vector<CaveShardSnapshot>& shards) {
                    return commitOwners(CaveGameplayCommitView{
                        stagedMeshes_,shards,physics_,navigation_,*snapshot_,
                        stagedVisualRevision_,rimPlan_.get()});
                });
        },true);
        if(!accepted)return false;
        committedRevision_=stagedRevision_;
        if(rimPlan_){activeRimKeys_.swap(stagedRimKeys_);committedRimSurfaceEpoch_=rimPlan_->surfaceEpoch;}
        stagedRimKeys_.clear();
        stagedRevision_=stagedVisualRevision_=0;
        stagedMeshes_.clear();
        stagedShards_.clear();
        preparedPhysics_.clear();
        return true;
    }

    void cancelPending() {
        for(const auto& key:stagedShards_)(void)geometry_.cancel(key);
        stagedShards_.clear();
        for(const auto& key:preparedPhysics_) {
            const auto it=physics_.find(key);
            if(it!=physics_.end())(void)it->second->abort(stagedRevision_
                ?stagedRevision_:(snapshot_?snapshot_->sourceRevision:0));
        }
        preparedPhysics_.clear();
        if(snapshot_&&navigation_.staged(snapshot_->sourceRevision))
            (void)navigation_.abort(snapshot_->sourceRevision);
        stagedMeshes_.clear();stagedRimKeys_.clear();
        gpuBatch_.reset();gpuBatchIndex_=0;
        stagedRevision_=stagedVisualRevision_=0;
    }

    void registerCommittedMesh(CaveCertifiedChunk mesh,
                               uint64_t generatorVersion) {
        CaveBatchChunk source;
        source.mesh=mesh.mesh;
        source.generatorVersion=generatorVersion;
        source.revision=mesh.renderRevision;
        source.sourceRevision=mesh.sourceRevision;
        source.resolution=mesh.resolution;
        source.spacingCm=mesh.spacingCm;
        if(!geometry_.registerCommittedSource(source))
            throw std::invalid_argument("Caverns committed mesh registration refused");
        worker_.registerResident(std::move(mesh));
    }

    // The edit host owns these leases, so external bookkeeping cannot
    // discard them. Stage the replacement visual shard first, then retire
    // the exact native leases inside its real activation callback.
    bool retireOwnedChunk(gfx::Device& device,physics::Scene& scene,
                          world::SpatialWorld& spatial,ChunkKey3 key,
                          uint64_t expectedRenderRevision,
                          uint64_t nextRenderRevision,
                          const std::function<bool()>& exclusive,
                          const std::function<bool()>& retireNavigation,
                          CaveBatchSpec spec={}) {
        if(activeRimKeys_.contains(key)||rimBarrierClosed_||!exclusive||!exclusive()||!retireNavigation||!expectedRenderRevision)
            return false;
        const auto it=physics_.find(key);
        if(it==physics_.end()||!it->second)return false;
        const auto dirty=worker_.dirtyKeys();
        if(std::find(dirty.begin(),dirty.end(),key)!=dirty.end())return false;
        auto& box=it->second->boxOwner();
        auto& collision=it->second->spatialOwner();
        if(!box.canRetire(scene)||!collision.canRetire(spatial))return false;
        const auto* old=geometry_.catalog().find(key);
        if(!old||old->revision!=expectedRenderRevision)return false;
        const auto shard=caveShardFor(key,geometry_.catalog().config());
        if(!geometry_.stageVisualRetire(device,key,expectedRenderRevision,
                                       nextRenderRevision,spec))return false;
        bool nativeChanged=false;
        const bool committed=geometry_.activate(shard,[&](const auto&){
            if(!exclusive()||!box.canRetire(scene)||!collision.canRetire(spatial))
                return false;
            // False means the nav callback made no live changes.
            if(!retireNavigation())return false;
            nativeChanged=true;
            if(!exclusive())throw std::logic_error("Caverns lost retirement exclusion");
            box.unload(scene);
            collision.unload(spatial);
            return true;
        });
        if(!committed){
            if(nativeChanged)throw std::logic_error("Caverns GPU retirement failed after native mutation");
            (void)geometry_.cancel(shard);
            return false;
        }
        (void)worker_.forgetResident(key);
        physics_.erase(it);
        return true;
    }

    // Called only after external streaming retirement truly removed the
    // GPU source, Box3D body, SpatialWorld IDs and relevant nav ownership.
    // Forgetting a pending edited chunk is forbidden by residency leases.
    bool forgetCommittedMesh(ChunkKey3 key,uint64_t renderRevision) {
        // Owned native resources must use retireOwnedChunk instead.
        if(physics_.contains(key))return false;
        if(!renderRevision || !geometry_.forgetCommittedSource(key,renderRevision))
            return false;
        (void)worker_.forgetResident(key);
        return true;
    }

    void configureLumaCasterGeometry(bool enabled){geometry_.configureLumaCasterGeometry(enabled);}
    void draw(render::Renderer3D& renderer){if(!rimBarrierClosed_)geometry_.draw(renderer);}
    void drawTranslated(render::Renderer3D& renderer,render::GeometryClipmapRenderOriginCm origin){
        if(!rimBarrierClosed_)geometry_.drawTranslated(renderer,origin);
    }
    bool drawWithLumaMixedCasters(render::Renderer3D& renderer,render::LumaMixedCasterRoster& roster,
            render::GeometryClipmapRenderOriginCm origin){
        if(rimBarrierClosed_)return roster.rejectOwner();
        return geometry_.drawWithLumaMixedCasters(renderer,roster,origin);
    }
    size_t collectGpuCompletedWithoutIdle(gfx::Device& device){
        return geometry_.collectCompletedWithoutIdle(device);
    }
    bool collectAfterGpuIdle(gfx::Device& device){
        return geometry_.collectAfterGpuIdle(device);
    }
    bool hasActivePhysics()const noexcept {
        for(const auto& [key,owner]:physics_) {
            (void)key;
            if(owner&&(owner->spatialOwner().activeRevision()||
                       owner->boxOwner().activeRevision()||
                       owner->spatialOwner().candidateInstalled()||
                       owner->boxOwner().candidateInstalled()))return true;
        }
        return false;
    }
    // All readers must already be stopped, and pending work canceled.
    // Preflight every owner before irreversible retirement begins.
    bool releaseOwnedPhysics(physics::Scene& scene,world::SpatialWorld& spatial) {
        for(const auto& [key,owner]:physics_) {
            (void)key;
            if(!owner||!owner->boxOwner().canRetire(scene)||
               !owner->spatialOwner().canRetire(spatial))return false;
        }
        for(auto& [key,owner]:physics_) {
            (void)key;
            owner->boxOwner().unload(scene);
            owner->spatialOwner().unload(spatial);
        }
        physics_.clear();activeRimKeys_.clear();rimPlan_.reset();rimRequests_.clear();rimBarrierClosed_=false;
        return true;
    }
    bool shutdownAfterGpuIdle(gfx::Device& device){
        if(hasActivePhysics())return false;
        cancelPending();
        worker_.drain();
        return geometry_.shutdownAfterGpuIdle(device);
    }
    CaveGameplayEditStats stats()const {
        const auto gpu=geometry_.stats();
        return {worker_.dirtyCount(),worker_.inFlight(),worker_.preparedCount(),
                gpu.pendingShards,gpu.retiredScenes,
                snapshot_?snapshot_->sourceRevision:0,
                stagedRevision_,committedRevision_,stagedRevision_!=0};
    }
    std::vector<ChunkKey3> pendingEditKeys()const{return worker_.dirtyKeys();}
    std::shared_ptr<const CaveVolumeSnapshot> sourceSnapshot()const {
        return snapshot_;
    }
    std::shared_ptr<const CaveSnapshotSpatialIndex> indexedSnapshot()const {
        return worker_.indexedSnapshot();
    }
    const CaveAuthoredNavStage& navigation()const noexcept{return navigation_;}
    const CaveShardGpuHost& geometry()const noexcept{return geometry_;}
    const std::map<ChunkKey3,std::unique_ptr<CaveVolumePhysicsStage>,KeyLess>&
    physicsStages()const noexcept{return physics_;}
private:
    CaveEditRuntimeBridge worker_;
    CaveShardGpuHost geometry_;
    CaveAuthoredNavStage navigation_;
    std::map<ChunkKey3,std::unique_ptr<CaveVolumePhysicsStage>,KeyLess> physics_;
    std::shared_ptr<const CaveVolumeSnapshot> snapshot_;
    std::vector<CavePreparedEdit> stagedMeshes_;
    std::vector<CaveShardKey> stagedShards_;
    std::unique_ptr<CaveMixedLodShardBatch> gpuBatch_;
    size_t gpuBatchIndex_=0;
    CaveBatchSpec gpuBatchSpec_{};
    std::vector<ChunkKey3> preparedPhysics_;
    uint64_t stagedRevision_=0,stagedVisualRevision_=0,committedRevision_=0;
    uint64_t runtimeEpoch_=0,authoredRevision_=0,committedRimSurfaceEpoch_=0;
    std::shared_ptr<const CaveSurfaceGroupPlan> rimPlan_;
    std::vector<CaveOwnedRimRequest> rimRequests_;
    std::set<ChunkKey3,KeyLess> activeRimKeys_,stagedRimKeys_;
    bool rimBarrierClosed_=false;
};
} // namespace aiverse::terraweave::caverns
