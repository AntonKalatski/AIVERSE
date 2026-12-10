#pragma once
#include "StrataMetalIcbArguments.h"
#include "StrataMetalIcbInstanceRows.h"
#include "StrataVulkanIndirectContract.h"
#include "StrataSpatialParity.h"
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

namespace aiverse::render::strata {

// Explicit backend acceptance probe, not a Renderer3D production packet.
// The caller owns pipeline, pass, material/uniform bindings and source
// lifetime. No raw token or mutable command buffer leaves this owner.
// One probe per frame; three retained slots; one-shot execution.
class StrataMetalIcbProbe {
public:
    enum class ExecutionStatus { Selected, OriginalFallback, Invalid };
    using StatusCallback=std::function<void(ExecutionStatus)>;

    StrataMetalIcbProbe()=default;
    StrataMetalIcbProbe(const StrataMetalIcbProbe&)=delete;
    StrataMetalIcbProbe& operator=(const StrataMetalIcbProbe&)=delete;

    bool prepare(gfx::Device& d,const GpuClusterCulling& selector,
        const GpuMetadataScene& owner,const std::string& key,const Model& model,
        const ModelAsset& asset,const GpuSceneInstance& instance,const GpuPassConfig& view,
        const GpuSelectionSubmission& selection,const MetalIcbInstanceRow& row){
        const auto frame=d.frameSerial(),fence=d.gpuSubmissionFence();
        if((device_&&device_!=&d)||!frame||frame<=lastFrame_||!fence||
           d.info().backend!=gfx::Backend::Metal||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !d.gpuHealthy()||!d.canUpdateSharedBuffers()||!d.supportsGpuEncodedIcb()||
           instance.primitiveIndex!=0||instance.enabled!=1||instance.reserved||
           !instance.instanceToken)return false;
        const auto metadata=owner.findCasterMetadata(key,model,asset);
        if(!selector.ownsVerifiedMetalSelection(d,selection,metadata,instance,view))return false;
        GpuMetadataScene::IndexBinding binding;
        VulkanIndirectContract contract;GpuPassConfig guarded{};
        if(!owner.indexBinding(key,model,binding)||
           !prepareMetalIcbProbeContract(d,model,asset,binding,view,contract,guarded))return false;
        const uint32_t count=std::max(2u,selection.capacity);
        MetalIcbInstanceRows rows;
        if(!repeatMetalIcbInstanceRow(row,instance.objectToWorld,count,rows))return false;
        auto& slot=slots_[frame%slots_.size()];
        if(!spatial::mortonSnapshotFenceReady(slot.fence,d.gpuCompletedFence()))return false;
        device_=&d;lastFrame_=frame;active_=nullptr;
        // Reserve before any writes/encode; partial failure remains leased.
        slot.fence=fence;slot.token=0;slot.consumed=false;
        slot.executed=false;slot.statusRequested=false;
        if(!allocate(d,slot))return false;
        const MetalIcbArgumentParams params{selection.capacity,count,binding.firstIndex,binding.indexCount,
            contract.originalFirstIndex,contract.originalIndexCount,uint32_t(contract.pooledBaseVertex),
            instance.instanceToken,contract.primitiveOrdinal,contract.expectedMaterial};
        if(!arguments_.dispatch(d,selection,params,slot.commands,slot.status))return false;
        struct Finish {gfx::Device& d;~Finish(){d.finishGpuEncodedIcbPreparation();}} finish{d};
        const auto token=d.prepareGpuEncodedIndexedIcb(slot.commands,contract.vertex,contract.index,
            rows.sourceSlots.data(),rows.count,rows.rows.data(),size_t(rows.count)*36*sizeof(float));
        if(!token||!d.gpuHealthy()||d.gpuSubmissionFence()!=fence)return false;
        slot.token=token;slot.frame=frame;slot.owner=&owner;slot.model=&model;slot.asset=&asset;
        slot.key=key;slot.metadata=metadata;slot.contract=contract;
        slot.instance=instance;slot.view=view;slot.row=row;active_=&slot;
        return true;
    }

    bool matches(const gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const GpuSceneInstance& instance,
        const GpuPassConfig& view,const MetalIcbInstanceRow& row)const{
        if(device_!=&d||!active_||!d.gpuHealthy()||!active_->token||active_->consumed||
           active_->frame!=d.frameSerial()||active_->fence!=d.gpuSubmissionFence())return false;
        const auto& s=*active_;const auto& a=s.instance;const auto& c=s.contract;
        return s.owner==&owner&&s.model==&model&&s.asset==&asset&&s.key==key&&
            s.metadata.valid()&&s.metadata==owner.findCasterMetadata(key,model,asset)&&
            c.geometryRevision==model.geometryRevision&&c.materialRevision==model.materialRevision&&
            c.vertex==model.vb&&c.index==model.ib&&c.pooledBaseVertex>=0&&
            uint32_t(c.pooledBaseVertex)==model.gpuBaseVertex&&
            !model.meshes.empty()&&!model.meshes[0].primitives.empty()&&
            uint64_t(model.gpuFirstIndex)+model.meshes[0].primitives[0].firstIndex==c.originalFirstIndex&&
            model.meshes[0].primitives[0].indexCount==c.originalIndexCount&&
            a.instanceToken==instance.instanceToken&&a.primitiveIndex==instance.primitiveIndex&&
            a.enabled==instance.enabled&&a.reserved==instance.reserved&&
            !std::memcmp(a.objectToWorld,instance.objectToWorld,sizeof(a.objectToWorld))&&
            sameSpatialParityPass(s.view,view)&&!std::memcmp(s.row.data(),row.data(),sizeof(row));
    }
    // Native acceptance only. Caller binds the matching pipeline, pooled
    // VB/IB and pass-specific uniforms, and opens the render pass. Never
    // retry after an attempted execution; the native pass owns failure.
    bool execute(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const GpuSceneInstance& instance,
        const GpuPassConfig& view,const MetalIcbInstanceRow& row){
        if(!matches(d,owner,key,model,asset,instance,view,row))return false;
        active_->consumed=true;
        struct Binding {gfx::Device& d;~Binding(){d.setGpuIcbUniformBinding(false);}} binding{d};
        d.setGpuIcbUniformBinding(true);
        active_->executed=d.executeGpuEncodedIndexedIcb(active_->token)&&d.gpuHealthy();
        return active_->executed;
    }

    // Explicit diagnostic readback only, after the graphics pass closes.
    // Never use this asynchronous result to admit or replay a draw. No
    // command buffer or slot pointer escapes; the backend owns the copy.
    bool requestExecutionStatus(gfx::Device& d,StatusCallback callback){
        if(device_!=&d||!active_||!callback||!d.gpuHealthy()||
           !active_->executed||active_->statusRequested||
           active_->frame!=d.frameSerial()||active_->fence!=d.gpuSubmissionFence())return false;
        const bool accepted=d.readBufferAsync(active_->status,sizeof(uint32_t),
            [callback=std::move(callback)](std::vector<uint8_t> bytes){
                uint32_t status=UINT32_MAX;
                if(bytes.size()==sizeof(status))std::memcpy(&status,bytes.data(),sizeof(status));
                callback(status==0?ExecutionStatus::Selected:
                    status==1?ExecutionStatus::OriginalFallback:ExecutionStatus::Invalid);
            });
        if(accepted)active_->statusRequested=true;
        return accepted;
    }

    bool shutdown(gfx::Device& d){
        if(device_&&device_!=&d)return false;
        for(const auto& s:slots_)
            if(!spatial::mortonSnapshotFenceReady(s.fence,d.gpuCompletedFence()))return false;
        arguments_.shutdown(d);
        for(auto& s:slots_){
            if(s.commands.valid())d.destroyBuffer(s.commands);
            if(s.status.valid())d.destroyBuffer(s.status);
            s={};
        }
        device_=nullptr;lastFrame_=0;active_=nullptr;return true;
    }
private:
    struct Slot{
        gfx::BufferHandle commands{},status{},metadata{};
        uint64_t frame=0,fence=0;uint32_t token=0;
        bool consumed=false,executed=false,statusRequested=false;
        const GpuMetadataScene* owner=nullptr;const Model* model=nullptr;const ModelAsset* asset=nullptr;
        std::string key;
        VulkanIndirectContract contract{};
        GpuSceneInstance instance{};GpuPassConfig view{};MetalIcbInstanceRow row{};
    };
    bool allocate(gfx::Device& d,Slot& s){
        gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;
        desc.usage=gfx::Usage::Immutable;
        if(!s.commands.valid()){
            desc.size=256*sizeof(gfx::DrawIndexedIndirectCommand);
            desc.label="STRATA Metal ICB probe commands";
            s.commands=d.createBuffer(desc);
        }
        if(!s.status.valid()){
            desc.size=sizeof(uint32_t);desc.label="STRATA Metal ICB probe status";
            s.status=d.createBuffer(desc);
        }
        return s.commands.valid()&&s.status.valid();
    }
    gfx::Device* device_=nullptr;uint64_t lastFrame_=0;
    std::array<Slot,3> slots_{};Slot* active_=nullptr;
    MetalIcbArguments arguments_;
};

} // namespace aiverse::render::strata
