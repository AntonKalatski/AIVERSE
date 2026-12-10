#pragma once
#include "StrataSpatialSnapshot.h"
#include <functional>

namespace aiverse::render::strata {

// Explicit experimental opt-in. The CPU envelope is not yet a native
// shader parity proof. The caller must independently certify the exact
// resident metadata and backend arithmetic before requesting filtering.
struct SpatialSnapshotGpuLimits {
    uint32_t capacity=4096;
    uint64_t maxAccelerationBytes=8u*1024u*1024u;
    uint64_t maxMaintenanceWork=0;
    bool verifyNegativeMask=false; // Metal/Vulkan diagnostic opt-in
};

// Dedicated owner of acceleration buffers and diagnostic selector.
// Device-thread only. Metadata remains borrowed from GpuMetadataScene.
// No production draw ownership, automatic fallback, or synchronous wait.
class SpatialSnapshotGpu {
public:
    explicit SpatialSnapshotGpu(SpatialSnapshotGpuLimits limits):limits_(limits){}
    SpatialSnapshotGpu(const SpatialSnapshotGpu&)=delete;
    SpatialSnapshotGpu& operator=(const SpatialSnapshotGpu&)=delete;

    uint64_t accelerationLogicalBytes() const { return bytes_; }
    using RouteGate=std::function<bool(spatial::MortonSnapshotRoute)>;

    // On refusal use the ordinary STRATA route. The source must survive
    // through the last consumer fence even after a partially failed call.
    bool dispatch(gfx::Device& d,const GpuMetadataScene& metadataOwner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        uint64_t scene,uint64_t sourceEpoch,bool independentlyCertified,
        GpuSelectionSubmission& out,const RouteGate& gate={}) {
        out={};
        if (owner_&&owner_!=&d) return false;
        if (!d.gpuHealthy()) { invalidate(); return false; }
        if (!independentlyCertified||!scene||!sourceEpoch||!limits_.capacity||
            limits_.capacity>4096||instances.size()>limits_.capacity||
            !d.canUpdateSharedBuffers()||!d.gpuSubmissionFence()) return false;
        PreparedSpatialSnapshot packet;
        if (!prepareSpatialSnapshot(metadataOwner,key,model,asset,instances,
                                    pass,d.frameSerial(),packet)) return false;
        owner_=&d;
        for (uint32_t attempt=0;attempt<slots_.size();++attempt) {
            const uint32_t i=(cursor_+attempt)%uint32_t(slots_.size());
            auto& slot=slots_[i];
            if (!spatial::mortonSnapshotFenceReady(slot.fence,d.gpuCompletedFence()))
                continue;
            // Do not carry accepted deltas between distinct metadata owners,
            // source handles, models or asset lifetimes. Epochs remain the
            // caller's responsibility for recycled identities.
            const bool sameSource=slot.metadata==packet.metadata&&
                slot.metadataOwner==packet.owner&&slot.model==packet.model&&
                slot.asset==packet.asset&&slot.sourceRevision==packet.sourceRevision&&
                slot.sourceKey==packet.sourceKey;
            const spatial::MortonDeltaState empty{};
            spatial::MortonDeltaProposal proposal;
            if (!proposeSpatialSnapshotDelta(packet,sameSource?slot.accepted:empty,
                    scene,uint64_t(i)+1,sourceEpoch,proposal)) continue;
            const auto route=spatial::chooseMortonSnapshotRoute(sameSource&&slot.accepted.stamp.valid(),
                slot.accepted.stamp,proposal.update);
            if (route==spatial::MortonSnapshotRoute::Refused||(gate&&!gate(route))) continue;
            if (!slot.handles[0].valid()&&!allocate(d,slot)) continue;
            SpatialDiagnosticInput input{};
            const auto& h=slot.handles;
            input.build={h[0],h[1],h[2],h[3],h[4],h[5]};
            input.indices=h[6];input.counters=h[7];input.mask=h[8];
            input.inverse=h[9];input.dirtyOrdinals=h[10];input.dirtyFlags=h[11];
            input.metadata=packet.metadata;input.frameSerial=packet.frameSerial;
            input.storageSlot=i;
            input.verifyNegativeMask=limits_.verifyNegativeMask;
            if (!selector_.canPrepareSpatialDiagnostic(d,input)) continue;
            input.persistent=proposal.update;
            input.domain=proposal.next.domain;input.query=packet.query;
            input.topologyRevision=proposal.update.stamp.topology;
            input.maxLogicalBytes=slot.bytes;
            input.maxBuildWork=limits_.maxMaintenanceWork;
            input.certified=true; // explicit caller opt-in checked above
            // Only the predicted route was admitted. Any mismatch is
            // rejected below; the caller must use an independent fallback.
            // A cold prefilter may rebuild even when the CPU proposal
            // predicts reuse. Always upload the complete source bounds.
            slot.fence=d.gpuSubmissionFence();
            cursor_=(i+1)%uint32_t(slots_.size());
            slot.accepted={};
            if (!d.updateStorageBufferChecked(h[0],packet.bounds.data(),
                    packet.bounds.size()*sizeof(spatial::GpuBounds))) return false;
            if (!proposal.dirtyOrdinals.empty()&&
                !d.updateStorageBufferChecked(h[10],proposal.dirtyOrdinals.data(),
                    proposal.dirtyOrdinals.size()*sizeof(uint32_t))) return false;
            if (!selector_.dispatchSpatialDiagnostic(d,packet.metadata,packet.instances,
                                                     pass,input,out)) return false;
            if (out.spatialMaintenance!=route) {
                selector_.invalidateSpatialDiagnostic();
                for (auto& s:slots_) s.accepted={};
                out={};
                return false;
            }
            slot.accepted=std::move(proposal.next);
            slot.metadata=packet.metadata;slot.metadataOwner=packet.owner;
            slot.model=packet.model;slot.asset=packet.asset;
            slot.sourceRevision=packet.sourceRevision;slot.sourceKey=std::move(packet.sourceKey);
            return true;
        }
        return false;
    }

    bool requestReadback(gfx::Device& d,const GpuSelectionSubmission& submission,
                         GpuSelectionReadbackFn callback) {
        if (owner_!=&d) return false;
        return selector_.requestReadback(d,submission,std::move(callback));
    }

    // Invalidation does not release leases. Call on observed GPU failure,
    // owner recovery, external metadata lifetime changes or rollback.
    void invalidate() {
        selector_.invalidateSpatialDiagnostic();
        for (auto& slot:slots_) slot.accepted={};
    }

    // Only the settled owning device may destroy allocations. The caller
    // must also settle any external consumers of returned diagnostic ranges.
    bool shutdown(gfx::Device& d) {
        if (owner_&&owner_!=&d) return false;
        for (const auto& slot:slots_)
            if (!spatial::mortonSnapshotFenceReady(slot.fence,d.gpuCompletedFence()))
                return false;
        selector_.shutdown(d);
        for (auto& slot:slots_) {
            for (auto h:slot.handles) if (h.valid()) d.destroyBuffer(h);
            slot={};
        }
        owner_=nullptr;bytes_=0;cursor_=0;
        return true;
    }
private:
    struct Slot {
        std::array<gfx::BufferHandle,12> handles{};
        uint64_t bytes=0,fence=0;
        spatial::MortonDeltaState accepted{};
        gfx::BufferHandle metadata{};
        const GpuMetadataScene* metadataOwner=nullptr;
        const Model* model=nullptr;
        const ModelAsset* asset=nullptr;
        uint64_t sourceRevision=0;
        std::string sourceKey;
    };
    bool allocate(gfx::Device& d,Slot& slot) {
        const auto p=spatial::planMortonBvh(limits_.capacity);
        if (!p.valid) return false;
        const auto maintenance=spatial::planMortonMaintenance(p,p.entries);
        const size_t n=p.entries;
        const std::array<size_t,12> sizes{
            n*sizeof(spatial::GpuBounds),n*sizeof(spatial::MortonKey),
            n*sizeof(spatial::MortonKey),size_t(p.leaves)*sizeof(spatial::GpuWideNode),
            n*sizeof(spatial::GpuGridEntry),size_t(p.nodes)*sizeof(spatial::GpuWideNode),
            n*4,sizeof(spatial::GpuQueryCounters),(n+1)*4,
            size_t(maintenance.inverseBytes),n*4,size_t(maintenance.flagBytes)};
        uint64_t total=0;
        for (auto size:sizes) total+=size;
        if (bytes_>limits_.maxAccelerationBytes||
            total>limits_.maxAccelerationBytes-bytes_) return false;
        std::array<gfx::BufferHandle,12> created{};
        for (size_t i=0;i<created.size();++i) {
            gfx::BufferDesc desc{};
            desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
            desc.size=sizes[i];desc.label="STRATA SPATIUM owned snapshot";
            created[i]=d.createBuffer(desc);
            if (!created[i].valid()) {
                for (auto h:created) if (h.valid()) d.destroyBuffer(h);
                return false;
            }
        }
        slot.handles=created;slot.bytes=total;bytes_+=total;
        return true;
    }
    SpatialSnapshotGpuLimits limits_;
    gfx::Device* owner_=nullptr;
    uint64_t bytes_=0;
    uint32_t cursor_=0;
    std::array<Slot,StrataSpatialPrefilter::kStorageSlots> slots_{};
    GpuClusterCulling selector_;
};

} // namespace aiverse::render::strata
