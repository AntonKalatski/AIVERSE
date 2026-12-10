#pragma once
#include "StrataSpatialSnapshotGpu.h"
#include "StrataSpatialParity.h"
#include "StrataVulkanIndirectContract.h"

namespace aiverse::render::strata {

// Presentation-only owner. Build/query once for a staged source and view,
// then let individual rigid primitive selections borrow its immutable mask.
// The three acceleration slots are retained through every consumer fence.
// No mutable scratch is exposed. Only the explicit separately gated
// production entry may publish a command handle with an owner receipt.
class StrataSpatialBatchMask {
public:
    explicit StrataSpatialBatchMask(SpatialSnapshotGpuLimits limits):limits_(limits){}
    StrataSpatialBatchMask(const StrataSpatialBatchMask&)=delete;
    StrataSpatialBatchMask& operator=(const StrataSpatialBatchMask&)=delete;

    using RouteGate=std::function<bool(spatial::MortonSnapshotRoute)>;
    bool prepare(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch,bool independentlyCertified,
        const RouteGate& gate={}){
        const auto frame=d.frameSerial(),fence=d.gpuSubmissionFence();
        if((device_&&device_!=&d)||!frame||frame<=lastFrame_||!fence||
           !d.gpuHealthy()||!d.canUpdateSharedBuffers()||!independentlyCertified||
           !scene||!sourceEpoch||!limits_.capacity||limits_.capacity>4096||
           instances.size()>limits_.capacity||pass.maxOutputClusters>2048||
           (d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan))
            return false;
        PreparedSpatialSnapshot packet;
        if(!prepareSpatialSnapshot(owner,key,model,asset,instances,pass,frame,packet))return false;
        active_=kSlots;device_=&d;lastFrame_=frame;
        for(uint32_t attempt=0;attempt<kSlots;++attempt){
            const auto i=(cursor_+attempt)%kSlots;
            auto& slot=slots_[i];
            if(!spatial::mortonSnapshotFenceReady(slot.fence,d.gpuCompletedFence()))continue;
            const bool same=slot.owner==&owner&&slot.model==&model&&slot.asset==&asset&&
                slot.key==key&&slot.metadata==packet.metadata&&slot.revision==packet.sourceRevision;
            spatial::MortonDeltaProposal proposal;
            const spatial::MortonDeltaState empty{};
            if(!proposeSpatialSnapshotDelta(packet,same?slot.delta:empty,scene,i+1,sourceEpoch,proposal))
                continue;
            const auto predicted=spatial::chooseMortonSnapshotRoute(same&&slot.delta.stamp.valid(),
                slot.delta.stamp,proposal.update);
            if(predicted==spatial::MortonSnapshotRoute::Refused||(gate&&!gate(predicted)))continue;
            if(!slot.handles[0].valid()&&!allocate(d,slot))continue;
            const auto& h=slot.handles;
            SpatialDiagnosticInput input{};
            input.metadata=packet.metadata;input.frameSerial=frame;input.storageSlot=i;
            input.build={h[0],h[1],h[2],h[3],h[4],h[5]};
            input.indices=h[6];input.counters=h[7];input.mask=h[8];
            input.inverse=h[9];input.dirtyOrdinals=h[10];input.dirtyFlags=h[11];
            input.domain=proposal.next.domain;input.query=packet.query;
            input.persistent=proposal.update;input.topologyRevision=proposal.update.stamp.topology;
            input.maxLogicalBytes=slot.bytes;input.maxBuildWork=limits_.maxMaintenanceWork;
            input.certified=true;input.verifyNegativeMask=true;
            if(!prefilter_.canPrepare(d,input))continue;
            // Keep the reservation even if an upload or compute pass fails.
            slot.fence=fence;cursor_=(i+1)%kSlots;slot.delta={};
            if(!d.updateStorageBufferChecked(h[0],packet.bounds.data(),
                    packet.bounds.size()*sizeof(spatial::GpuBounds))||
               (!proposal.dirtyOrdinals.empty()&&!d.updateStorageBufferChecked(h[10],
                    proposal.dirtyOrdinals.data(),proposal.dirtyOrdinals.size()*sizeof(uint32_t)))||
               !prefilter_.prepare(d,input,uint32_t(instances.size()),packet.metadata,slot.route)){
                prefilter_.invalidate();
                for(auto& s:slots_)s.delta={};
                return false;
            }
            if(slot.route!=predicted){
                prefilter_.invalidate();for(auto& s:slots_)s.delta={};
                return false;
            }
            slot.delta=std::move(proposal.next);slot.owner=&owner;slot.model=&model;
            slot.asset=&asset;slot.key=key;slot.metadata=packet.metadata;slot.revision=packet.sourceRevision;
            packet_=std::move(packet);pass_=pass;active_=i;
            return true;
        }
        return false;
    }

    // Only the exact source, pass and ordered instance captured by prepare
    // may use this ordinal; no stale camera or transformed object is reused.
    // The mask stays read-only and the GPU verifies every negative decision.
    bool dispatchOrdinal(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,uint32_t ordinal,
        const GpuSceneInstance& instance,const GpuPassConfig& pass,GpuSelectionSubmission& out){
        out={};
        if(device_!=&d||active_>=kSlots||!d.gpuHealthy()||
           packet_.frameSerial!=d.frameSerial()||ordinal>=packet_.instances.size()||
           packet_.owner!=&owner||packet_.model!=&model||packet_.asset!=&asset||
           packet_.sourceKey!=key||packet_.sourceRevision!=model.geometryRevision||
           packet_.metadata!=owner.findCasterMetadata(key,model,asset)||
           !sameSpatialParityPass(pass_,pass))return false;
        const auto& expected=packet_.instances[ordinal];
        if(expected.instanceToken!=instance.instanceToken||expected.primitiveIndex!=instance.primitiveIndex||
           expected.enabled!=instance.enabled||expected.reserved!=instance.reserved||
           std::memcmp(expected.objectToWorld,instance.objectToWorld,sizeof(instance.objectToWorld)))return false;
        const auto& slot=slots_[active_];
        if(slot.fence!=d.gpuSubmissionFence())return false;
        const GpuClusterCulling::BatchMaskSlice slice{slot.handles[8],packet_.metadata,
            uint32_t(packet_.instances.size()),ordinal,packet_.frameSerial,slot.fence,slot.route};
        return selector_.dispatchBatchMaskDiagnostic(d,packet_.metadata,instance,pass,slice,out);
    }
    // Borrow the selector only for a live verified Metal receipt. The
    // batch owner and source must survive the renderer's last GPU fence.
    const GpuClusterCulling* verifiedMetalSelector(const gfx::Device& d,
        const GpuSelectionSubmission& selection,const GpuSceneInstance& instance,
        const GpuPassConfig& view)const{
        if(device_!=&d||active_>=kSlots||packet_.frameSerial!=d.frameSerial()||
           slots_[active_].fence!=d.gpuSubmissionFence()||
           !selector_.ownsVerifiedMetalSelection(d,selection,packet_.metadata,instance,view))
            return nullptr;
        return &selector_;
    }

    // Separate production opt-in. Gates belong to the host/deployed build;
    // never infer native selection/raster/cost evidence from diagnostic encode.
    bool dispatchProductionOrdinal(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,uint32_t ordinal,
        const GpuSceneInstance& instance,const GpuPassConfig& pass,
        bool selectionVerified,bool rasterVerified,bool costVerified,
        GpuSelectionSubmission& out,GpuClusterCulling*& commandOwner){
        out={};commandOwner=nullptr;
        if(!selectionVerified||!rasterVerified||!costVerified||
           d.info().backend!=gfx::Backend::Vulkan||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !asset.sourceSeamsCertified||asset.primitives.size()!=1||
           !asset.primitives[0].geometry.seamCertified||
           device_!=&d||active_>=kSlots||!d.gpuHealthy()||
           packet_.frameSerial!=d.frameSerial()||ordinal>=packet_.instances.size()||
           packet_.owner!=&owner||packet_.model!=&model||packet_.asset!=&asset||
           packet_.sourceKey!=key||packet_.sourceRevision!=model.geometryRevision||
           packet_.metadata!=owner.findCasterMetadata(key,model,asset)||
           !sameSpatialParityPass(pass_,pass))return false;
        const auto& expected=packet_.instances[ordinal];
        if(expected.instanceToken!=instance.instanceToken||expected.primitiveIndex!=instance.primitiveIndex||
           expected.enabled!=instance.enabled||expected.reserved!=instance.reserved||
           std::memcmp(expected.objectToWorld,instance.objectToWorld,sizeof(instance.objectToWorld)))return false;
        GpuMetadataScene::IndexBinding binding;
        VulkanIndirectContract contract;GpuPassConfig guarded{};
        if(!owner.indexBinding(key,model,binding)||
           !prepareVulkanIndirectContract(d,model,asset,binding,pass,false,contract,guarded)||
           guarded.maxRasterIndexCount)return false;
        const auto& slot=slots_[active_];
        if(slot.fence!=d.gpuSubmissionFence())return false;
        const GpuClusterCulling::BatchMaskSlice slice{slot.handles[8],packet_.metadata,
            uint32_t(packet_.instances.size()),ordinal,packet_.frameSerial,slot.fence,slot.route};
        if(!selector_.dispatchBatchMaskDiagnostic(d,packet_.metadata,instance,guarded,slice,out,true)){
            out={};return false;
        }
        mat4 world{};std::memcpy(world.m,instance.objectToWorld,sizeof(world.m));
        if(!selector_.ownsSpatialBatchIndirect(d,out.indirect,packet_.metadata,out.capacity,
            instance.primitiveIndex,instance.instanceToken,contract.originalFirstIndex,
            contract.originalIndexCount,contract.pooledBaseVertex,world,pass.viewProjection,
            pass.width,pass.height)){out={};return false;}
        commandOwner=&selector_;return true;
    }
    // Same guarded compute/strict source contract as production, but no
    // cost claim, no command publication and no Renderer3D draw authority.
    bool dispatchGuardedProbeOrdinal(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,uint32_t ordinal,
        const GpuSceneInstance& instance,const GpuPassConfig& pass,
        GpuPassConfig& guardedView,GpuSelectionSubmission& out){
        out={};
        if(!asset.sourceSeamsCertified||asset.primitives.size()!=1||
           !asset.primitives[0].geometry.seamCertified||
           device_!=&d||active_>=kSlots||!d.gpuHealthy()||
           packet_.frameSerial!=d.frameSerial()||ordinal>=packet_.instances.size()||
           packet_.owner!=&owner||packet_.model!=&model||packet_.asset!=&asset||
           packet_.sourceKey!=key||packet_.sourceRevision!=model.geometryRevision||
           packet_.metadata!=owner.findCasterMetadata(key,model,asset)||
           !sameSpatialParityPass(pass_,pass))return false;
        const auto& expected=packet_.instances[ordinal];
        if(expected.instanceToken!=instance.instanceToken||expected.primitiveIndex!=instance.primitiveIndex||
           expected.enabled!=instance.enabled||expected.reserved!=instance.reserved||
           std::memcmp(expected.objectToWorld,instance.objectToWorld,sizeof(instance.objectToWorld)))return false;
        GpuMetadataScene::IndexBinding binding;
        VulkanIndirectContract contract;GpuPassConfig guarded{};
        if(!owner.indexBinding(key,model,binding)||
           !prepareVulkanIndirectContract(d,model,asset,binding,pass,false,contract,guarded)||
           guarded.maxRasterIndexCount)return false;
        const auto& slot=slots_[active_];
        if(slot.fence!=d.gpuSubmissionFence())return false;
        const GpuClusterCulling::BatchMaskSlice slice{slot.handles[8],packet_.metadata,
            uint32_t(packet_.instances.size()),ordinal,packet_.frameSerial,slot.fence,slot.route};
        if(!selector_.dispatchBatchMaskDiagnostic(d,packet_.metadata,instance,guarded,slice,out,false,true))
            return false;
        guardedView=guarded;return true;
    }
    bool requestGuardedProbeBytes(gfx::Device& d,const GpuSelectionSubmission& s,
        std::function<void(std::vector<uint8_t>)> callback){
        if(device_!=&d){if(callback)callback({});return false;}
        return selector_.requestVerifiedSpatialIndirectReadback(d,s,std::move(callback));
    }
    bool requestReadback(gfx::Device& d,const GpuSelectionSubmission& s,GpuSelectionReadbackFn callback){
        if(device_!=&d){if(callback)callback({});return false;}
        return selector_.requestReadback(d,s,std::move(callback));
    }
    spatial::MortonSnapshotRoute maintenanceRoute()const{
        return active_<kSlots?slots_[active_].route:spatial::MortonSnapshotRoute::Refused;
    }
    uint64_t accelerationLogicalBytes()const{return bytes_;}
    void invalidate(){
        active_=kSlots;packet_={};pass_={};prefilter_.invalidate();
        for(auto& s:slots_)s.delta={};
    }
    bool shutdown(gfx::Device& d){
        if(device_&&device_!=&d)return false;
        for(const auto& s:slots_)
            if(!spatial::mortonSnapshotFenceReady(s.fence,d.gpuCompletedFence()))return false;
        selector_.shutdown(d);prefilter_.shutdown(d);
        for(auto& s:slots_){for(auto h:s.handles)if(h.valid())d.destroyBuffer(h);s={};}
        packet_={};pass_={};device_=nullptr;lastFrame_=bytes_=0;cursor_=0;active_=kSlots;
        return true;
    }
private:
    static constexpr uint32_t kSlots=StrataSpatialPrefilter::kStorageSlots;
    struct Slot {
        std::array<gfx::BufferHandle,12> handles{};
        uint64_t bytes=0,fence=0,revision=0;
        spatial::MortonDeltaState delta{};
        spatial::MortonSnapshotRoute route=spatial::MortonSnapshotRoute::Refused;
        const GpuMetadataScene* owner=nullptr;
        const Model* model=nullptr;
        const ModelAsset* asset=nullptr;
        std::string key;
        gfx::BufferHandle metadata{};
    };
    bool allocate(gfx::Device& d,Slot& slot){
        const auto p=spatial::planMortonBvh(limits_.capacity);
        if(!p.valid)return false;
        const auto m=spatial::planMortonMaintenance(p,p.entries);
        const size_t n=p.entries;
        const std::array<size_t,12> sizes{
            n*sizeof(spatial::GpuBounds),n*sizeof(spatial::MortonKey),n*sizeof(spatial::MortonKey),
            size_t(p.leaves)*sizeof(spatial::GpuWideNode),n*sizeof(spatial::GpuGridEntry),
            size_t(p.nodes)*sizeof(spatial::GpuWideNode),n*4,sizeof(spatial::GpuQueryCounters),
            (n+1)*4,size_t(m.inverseBytes),n*4,size_t(m.flagBytes)};
        uint64_t total=0;for(auto size:sizes)total+=size;
        if(bytes_>limits_.maxAccelerationBytes||total>limits_.maxAccelerationBytes-bytes_)return false;
        std::array<gfx::BufferHandle,12> handles{};
        for(size_t i=0;i<handles.size();++i){
            gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
            desc.size=sizes[i];desc.label="STRATA SPATIUM shared batch mask";
            handles[i]=d.createBuffer(desc);
            if(!handles[i].valid()){for(auto h:handles)if(h.valid())d.destroyBuffer(h);return false;}
        }
        slot.handles=handles;slot.bytes=total;bytes_+=total;return true;
    }
    SpatialSnapshotGpuLimits limits_;
    gfx::Device* device_=nullptr;
    uint64_t bytes_=0,lastFrame_=0;
    uint32_t cursor_=0,active_=kSlots;
    std::array<Slot,kSlots> slots_{};
    PreparedSpatialSnapshot packet_{};
    GpuPassConfig pass_{};
    StrataSpatialPrefilter prefilter_;
    GpuClusterCulling selector_;
};

} // namespace aiverse::render::strata
