#pragma once
#include "engine/spatial/GpuMortonBvhBuild.h"
#include "engine/spatial/GpuWideBvhQuery.h"
#include "engine/spatial/GpuCandidateMask.h"
#include "engine/spatial/GpuMortonMaintenance.h"
#include "engine/spatial/MortonSnapshotPolicy.h"
#include <array>
namespace aiverse::render::strata {

// Explicit diagnostic-only borrowed inputs. The source owner must certify
// one conservative world AABB for every original instance ordinal, enclosing
// ALL selectable cluster bounds, including fallback ranges, with numerical
// guard for legacy object-to-clip evaluation. The supplied inward frustum
// must conservatively contain the legacy [-w,w] clip volume in that same
// coordinate frame. Do not certify near-plane-tightened or stale bounds.
// Also certify valid complete resident metadata: skipped instances do not
// exercise STRATA's traversal validation. No CPU readback or auto route.
struct SpatialDiagnosticInput {
    gfx::BufferHandle metadata{};
    spatial::GpuMortonBuffers build{};
    gfx::BufferHandle indices{},counters{},mask{};
    spatial::GpuBounds domain{};
    spatial::GpuQueryParams query{};
    uint64_t frameSerial=0,topologyRevision=0;
    uint64_t maxLogicalBytes=0,maxBuildWork=0;
    bool certified=false;
    // Opt-in persistent mode. Default zero stamp retains one-shot behavior.
    // The owner supplies complete bounds/dirty uploads and must keep every
    // retained build handle and inverse immutable between submissions.
    spatial::MortonSnapshotUpdate persistent{};
    gfx::BufferHandle inverse{},dirtyOrdinals{},dirtyFlags{};
    // Explicit independent storage slot; zero preserves Stage 21 behavior.
    uint32_t storageSlot=0;
    // Metal/Vulkan diagnostic-only exact verification of negative mask decisions.
    bool verifyNegativeMask=false;
    std::array<gfx::BufferHandle,12> handles()const{
        return {build.source,build.keysA,build.keysB,build.leaves,build.entries,
                build.nodes,indices,counters,mask,inverse,dirtyOrdinals,dirtyFlags};
    }
};
inline uint64_t spatialDiagnosticLogicalBytes(const spatial::MortonBvhPlan& plan){
    return plan.scratchBytes+plan.outputBytes+uint64_t(plan.entries)*sizeof(spatial::GpuBounds)+
        uint64_t(plan.entries)*8+sizeof(spatial::GpuQueryCounters)+4;
}
inline uint64_t spatialPersistentLogicalBytes(const spatial::MortonBvhPlan& plan){
    const auto maintenance=spatial::planMortonMaintenance(plan,plan.entries);
    return spatialDiagnosticLogicalBytes(plan)+maintenance.inverseBytes+
           uint64_t(plan.entries)*4+maintenance.flagBytes;
}
class StrataSpatialPrefilterSlot {
    spatial::GpuMortonBvhBuilder build_;
    spatial::GpuWideBvhQuery query_;
    spatial::GpuCandidateMask mask_;
    spatial::GpuMortonMaintenance maintenance_;
    const gfx::Device* owner_=nullptr;
    uint64_t lastFence_=0;
    bool warm_=false;
    spatial::MortonSnapshotStamp stamp_{};
    std::array<gfx::BufferHandle,7> retained_{};
    gfx::BufferHandle metadata_{};
    spatial::GpuBounds domain_{};
    spatial::GpuMortonPermutation permutation_{};
    spatial::GpuMortonDirtyBinding binding_{};
    static auto retainedHandles(const SpatialDiagnosticInput& i){
        return std::array<gfx::BufferHandle,7>{i.build.source,i.build.keysA,i.build.keysB,
            i.build.leaves,i.build.entries,i.build.nodes,i.inverse};
    }
public:
    // The caller must settle the prior fence before changing any borrowed
    // storage. Refusal never waits or authorizes external resource reuse.
    bool prepare(gfx::Device& d,const SpatialDiagnosticInput& input,uint32_t count,
                 gfx::BufferHandle metadata,spatial::MortonSnapshotRoute& route){
        using Route=spatial::MortonSnapshotRoute;
        route=Route::Refused;
        if((owner_&&owner_!=&d)||!spatial::mortonSnapshotFenceReady(lastFence_,d.gpuCompletedFence()))
            return false;
        if(!d.gpuHealthy()){warm_=false;return false;}
        const auto plan=spatial::planMortonBvh(count);
        const bool persistent=input.persistent.stamp.scene!=0;
        if(!input.certified||!count||count>4096||!plan.valid||
           input.metadata!=metadata||!metadata.valid()||
           input.frameSerial!=d.frameSerial()||!input.frameSerial||!input.topologyRevision||
           !d.gpuSubmissionFence()||!spatial::validGpuBounds(input.domain)||
           !spatial::validGpuQuery(input.query)||input.query.info[0]!=count||
           input.query.info[1]!=uint32_t(spatial::QueryMode::Frustum))return false;
        if(persistent){
            if(input.persistent.stamp.count!=count||
               input.persistent.stamp.topology!=input.topologyRevision)return false;
        }else if(input.persistent.stamp.geometry||input.persistent.stamp.storage||
                 input.persistent.stamp.topology||input.persistent.stamp.previousGeometry||
                 input.persistent.stamp.count||input.persistent.dirtyCount||
                 input.persistent.completeDirty||input.persistent.forceRebuild||
                 input.inverse.valid()||input.dirtyOrdinals.valid()||input.dirtyFlags.valid())return false;
        const auto handles=input.handles();
        const size_t handleCount=persistent?handles.size():9;
        for(size_t i=0;i<handleCount;++i){
            if(!handles[i].valid()||handles[i]==metadata)return false;
            for(size_t j=0;j<i;++j)if(handles[i]==handles[j])return false;
        }
        const bool matching=warm_&&metadata_==metadata&&retained_==retainedHandles(input)&&
            domain_.lo==input.domain.lo&&domain_.hi==input.domain.hi;
        const auto selected=persistent?spatial::chooseMortonSnapshotRoute(matching,stamp_,input.persistent):Route::Rebuild;
        if(selected==Route::Refused)return false;
        const auto maintenance=spatial::planMortonMaintenance(plan,persistent?input.persistent.dirtyCount:0);
        const uint64_t work=selected==Route::Rebuild?plan.buildWork+(persistent?count:0):
            selected==Route::FullRefit?plan.refitWork:
            selected==Route::DirtyRefit?maintenance.work:0;
        if(work>input.maxBuildWork||
           (persistent?spatialPersistentLogicalBytes(plan):spatialDiagnosticLogicalBytes(plan))>input.maxLogicalBytes)
            return false;
        // Check all capacities even when reusing the acceleration structure.
        const size_t bytes[]={size_t(count)*sizeof(spatial::GpuBounds),
            size_t(count)*sizeof(spatial::MortonKey),size_t(count)*sizeof(spatial::MortonKey),
            size_t(plan.leaves)*sizeof(spatial::GpuWideNode),size_t(count)*sizeof(spatial::GpuGridEntry),
            size_t(plan.nodes)*sizeof(spatial::GpuWideNode),size_t(count)*4,
            sizeof(spatial::GpuQueryCounters),(size_t(count)+1)*4,
            size_t(maintenance.inverseBytes),size_t(count)*4,size_t(maintenance.flagBytes)};
        for(size_t i=0;i<handleCount;++i)
            if(!spatial::gpu_query_detail::bufferFits(d,handles[i],bytes[i]))return false;
        // Pin device identity even if a later pipeline initialization fails.
        owner_=&d;
        if(!build_.initialize(d)||!query_.initialize(d)||!mask_.initialize(d)||
           (persistent&&!maintenance_.initialize(d)))return false;
        lastFence_=d.gpuSubmissionFence();
        // Invalidate before any encoding: failed mutation/query cannot be
        // published. Keep the prior fence even on partial failure.
        warm_=false;
        switch(selected){
        case Route::Rebuild:
            if(!build_.build(d,input.build,count,input.domain,input.topologyRevision,
                             input.maxBuildWork,permutation_))return false;
            binding_={};
            if(persistent&&!maintenance_.prepare(d,input.build,permutation_,input.inverse,binding_))return false;
            break;
        case Route::FullRefit:
            if(!build_.refit(d,input.build,count,permutation_,input.topologyRevision,input.maxBuildWork))return false;
            break;
        case Route::DirtyRefit:
            if(!maintenance_.refit(d,binding_,{input.build.source,input.dirtyOrdinals,input.dirtyFlags},
                input.persistent.dirtyCount,input.topologyRevision,input.maxBuildWork))return false;
            break;
        case Route::Reuse:break;
        default:return false;
        }
        const spatial::GpuWideParams params{input.query,{plan.nodes,plan.roots,8,0}};
        if(!query_.dispatch(d,{input.build.nodes,input.build.entries,input.indices,input.counters},params)||
           !mask_.dispatch(d,input.indices,input.counters,input.mask,count))return false;
        if(persistent){
            stamp_=input.persistent.stamp;retained_=retainedHandles(input);
            metadata_=metadata;domain_=input.domain;warm_=true;
        }
        route=selected;return true;
    }
    void invalidate(){warm_=false;} // does not retire any fence
    void shutdown(gfx::Device& d){
        if(owner_&&owner_!=&d)return;
        maintenance_.shutdown(d);mask_.shutdown(d);query_.shutdown(d);build_.shutdown(d);
        owner_=nullptr;lastFence_=0;warm_=false;stamp_={};permutation_={};binding_={};
        retained_={};metadata_={};domain_={};
    }
};
// Bounded independent diagnostic caches. Each slot has its own pipelines,
// permutation, maintenance binding and fence. External mutable handles
// must be disjoint across slots even after completion, while retained.
// Metadata may be shared read-only, never aliased to another slot's scratch.
// Caller must check admission BEFORE updating borrowed buffers, and retain
// resources through the selector and any subsequent consumers.
class StrataSpatialPrefilter {
public:
    static constexpr uint32_t kStorageSlots=3;
    bool canPrepare(const gfx::Device& d,const SpatialDiagnosticInput& input) const {
        if ((owner_&&owner_!=&d)||input.storageSlot>=kStorageSlots||
            !d.gpuHealthy()||!d.gpuSubmissionFence()||
            !input.frameSerial||input.frameSerial!=d.frameSerial()||
            !input.metadata.valid()) return false;
        const auto& slot=leases_[input.storageSlot];
        if (!spatial::mortonSnapshotFenceReady(slot.fence,d.gpuCompletedFence()))
            return false;
        const auto handles=input.handles();
        for (size_t i=0;i<handles.size();++i) {
            if (!handles[i].valid()) continue;
            if (handles[i]==input.metadata) return false;
            for (size_t j=0;j<i;++j) if (handles[i]==handles[j]) return false;
        }
        for (uint32_t i=0;i<kStorageSlots;++i) {
            if (i==input.storageSlot) continue;
            const auto& other=leases_[i];
            for (auto h:handles) {
                if (!h.valid()) continue;
                if (h==other.metadata) return false;
                for (auto o:other.handles) if (h==o) return false;
            }
            for (auto o:other.handles)
                if (o.valid()&&o==input.metadata) return false;
        }
        return true;
    }
    bool prepare(gfx::Device& d,const SpatialDiagnosticInput& input,uint32_t count,
                 gfx::BufferHandle metadata,spatial::MortonSnapshotRoute& route) {
        route=spatial::MortonSnapshotRoute::Refused;
        if (input.metadata!=metadata||!canPrepare(d,input)) return false;
        owner_=&d;
        auto& lease=leases_[input.storageSlot];
        auto& slot=slots_[input.storageSlot];
        const auto handles=input.handles();
        if (lease.handles!=handles||lease.metadata!=metadata) slot.invalidate();
        lease.handles=handles;
        lease.metadata=metadata;
        // Reserve conservatively before any encoder can touch the handles.
        // Partial failure never releases this fence early.
        lease.fence=d.gpuSubmissionFence();
        if (!slot.prepare(d,input,count,metadata,route)) {
            slot.invalidate();
            return false;
        }
        return true;
    }
    void invalidate() {
        for (auto& slot:slots_) slot.invalidate();
    }
    // Same explicit settled-device shutdown contract as Stage 21.
    void shutdown(gfx::Device& d) {
        if (owner_&&owner_!=&d) return;
        for (auto& slot:slots_) slot.shutdown(d);
        leases_={};owner_=nullptr;
    }
private:
    struct Lease {
        uint64_t fence=0;
        gfx::BufferHandle metadata{};
        std::array<gfx::BufferHandle,12> handles{};
    };
    const gfx::Device* owner_=nullptr;
    std::array<Lease,kStorageSlots> leases_{};
    std::array<StrataSpatialPrefilterSlot,kStorageSlots> slots_{};
};
} // namespace aiverse::render::strata
