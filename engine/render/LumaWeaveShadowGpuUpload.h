// Immutable same-submission transport. No depth texture ownership: the
// Renderer3D atlas owner keeps the resources live through the real fence.
// Optional diagnostic tail is writable by the current hybrid kernel only.
#pragma once
#include "LumaWeaveShadowGpuPacket.h"
#include <memory>

namespace aiverse::render {
// Diagnostic tail (not part of immutable packet ABI). Each hybrid visibility
// evaluation increments one route; rayQueries counts actual traversal calls.
struct LumaVsmGpuCounters {
    uint32_t mapHits=0,mapMisses=0,rayOnly=0,unshadowed=0;
    uint32_t rayQueries=0,reserved0=0,reserved1=0,reserved2=0;
    uint64_t evaluations()const{return uint64_t(mapHits)+mapMisses+rayOnly+unshadowed;}
    bool valid(uint64_t maximum)const{
        return evaluations()<=maximum&&rayQueries<=uint64_t(mapMisses)+rayOnly&&
            !reserved0&&!reserved1&&!reserved2;
    }
};
static_assert(sizeof(LumaVsmGpuCounters)==32);
struct LumaVsmGpuBinding {
    gfx::BufferHandle sidecar{};
    gfx::TextureHandle atlas{},table{};
    ShadowVisibilityStamp stamp{};
    uint64_t clusterGeneration=0;
    uint32_t sourceCount=0,mapCount=0;
    size_t bytes=0;
    uint32_t wordBase=0; // 16-byte word offset; Vulkan combined CSR prefix
    uint32_t counterWord=0; // optional diagnostic tail, absolute 16-byte word offset
    bool valid()const{return sidecar.valid()&&atlas.valid()&&table.valid()&&stamp.valid()&&
        clusterGeneration&&sourceCount&&mapCount&&bytes<=kLumaVsmMaxPacketBytes;}
};
class LumaVsmGpuUpload {
public:
    static constexpr size_t kSlots=3;
    LumaVsmGpuUpload()=default;
    LumaVsmGpuUpload(const LumaVsmGpuUpload&)=delete;
    LumaVsmGpuUpload& operator=(const LumaVsmGpuUpload&)=delete;
    bool publish(gfx::Device& d,const LumaVsmGpuPacket& packet,
                 const LumaGpuInputPacket& sources,uint64_t geometry,bool combineVulkanCsr=false,bool diagnostics=false){
        current_={};
        const auto fence=d.gpuSubmissionFence();
        if((device_&&device_!=&d)||!fence||fence<=lastFence_||
           !d.gpuHealthy()||!d.supportsCompute()||!d.canUpdateSharedBuffers()||
           (d.info().backend!=gfx::Backend::Metal&&d.info().backend!=gfx::Backend::Vulkan)||
           !packet.matches(sources,geometry,fence))return false;
        collect(d);
        size_t slot=0;
        while(slot<slots_.size()&&slots_[slot].handle.valid())++slot;
        if(slot==slots_.size())return false;
        gfx::TextureInfo depth{},table{};
        if(!d.textureInfo(packet.binding.atlas,depth)||!d.textureInfo(packet.binding.table,table)||
           depth.format!=gfx::PixelFormat::Depth||depth.sampleCount!=1||!depth.depthReplay||
           depth.width!=packet.binding.layout.width()||depth.height!=packet.binding.layout.height()||
           table.format!=gfx::PixelFormat::RGBA8||table.sampleCount!=1||
           table.width!=kLocalShadowTiles||table.height!=kLocalShadowTiles)return false;
        std::vector<uint8_t> data;
        try{data=packet.serialize();}catch(...){return false;}
        if(data.empty())return false;
        const size_t sidecarBytes=data.size();
        uint32_t wordBase=0;
        if(combineVulkanCsr){
            if(d.info().backend!=gfx::Backend::Vulkan||
               sources.cells.empty()||sources.cells.size()>LumaWeaveClusters::kMaxCells||
               sources.candidateIndices.size()>(1u<<20))return false;
            const size_t cells=sources.cells.size()*sizeof(LumaGpuClusterEntry);
            const size_t refs=sources.candidateIndices.size()*sizeof(uint32_t);
            const size_t prefix=cells+(refs+15)/16*16;
            if(prefix/16>=1u<<24)return false; // exact float word offset in unused prevEye.x
            wordBase=uint32_t(prefix/16);
            try{
                std::vector<uint8_t> combined(prefix+data.size(),0);
                std::memcpy(combined.data(),sources.cells.data(),cells);
                if(refs)std::memcpy(combined.data()+cells,sources.candidateIndices.data(),refs);
                std::memcpy(combined.data()+prefix,data.data(),data.size());
                data.swap(combined);
            }catch(...){return false;}
        }
        uint32_t counterWord=0;
        if(diagnostics){
            if(data.size()%16||data.size()/16>=1u<<24)return false;
            counterWord=uint32_t(data.size()/16);
            try{data.resize(data.size()+sizeof(LumaVsmGpuCounters),0);}catch(...){return false;}
        }
        if(!budget_)budget_=d.acquireGpuAllocationBudget();
        if(!budget_||!budget_->reserve(data.size()))return false;
        device_=&d;
        gfx::BufferDesc desc;
        desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
        desc.size=data.size();desc.data=data.data();desc.label="Luma VSM same-frame shadow sidecar";
        auto handle=d.createBuffer(desc);
        if(!handle.valid()){budget_->retire(data.size(),0);return false;}
        // Retain even if the native bindability check refuses. Initial
        // upload may already be encoded in this submission.
        slots_[slot]={handle,fence,data.size()};lastFence_=fence;
        gfx::BufferInfo info{};
        if(!d.bufferInfo(handle,info)||info.logicalBytes<data.size()||!info.computeStorageBindable)return false;
        current_={handle,packet.binding.atlas,packet.binding.table,packet.stamp,
            packet.clusterGeneration,uint32_t(packet.sources.size()),uint32_t(packet.maps.size()),sidecarBytes,wordBase,counterWord};
        return true;
    }
    void revoke(){current_={};}
    LumaVsmGpuBinding bindingForFrame(const gfx::Device& d,uint64_t source,
            uint64_t cluster,uint64_t geometry)const{
        return device_==&d&&current_.valid()&&d.gpuHealthy()&&
            current_.stamp.frameFence==d.gpuSubmissionFence()&&
            current_.stamp.sourceRevision==source&&current_.clusterGeneration==cluster&&
            current_.stamp.geometryRevision==geometry?current_:LumaVsmGpuBinding{};
    }
    void collect(gfx::Device& d){
        if(device_!=&d)return;
        const auto completed=d.gpuCompletedFence();
        for(auto& slot:slots_)if(slot.handle.valid()&&slot.fence<=completed){
            if(current_.sidecar==slot.handle)current_={};
            d.destroyBuffer(slot.handle);
            if(budget_)budget_->retire(slot.bytes,0);
            slot={};
        }
    }
    bool canRelease()const{
        if(!device_)return true;
        const auto completed=device_->gpuCompletedFence();
        for(const auto& slot:slots_)if(slot.handle.valid()&&slot.fence>completed)return false;
        return true;
    }
    bool shutdown(){
        if(!canRelease())return false;
        if(device_)collect(*device_);
        current_={};budget_.reset();device_=nullptr;lastFence_=0;return true;
    }
private:
    struct Slot{gfx::BufferHandle handle{};uint64_t fence=0;size_t bytes=0;};
    std::array<Slot,kSlots> slots_{};
    gfx::Device* device_=nullptr;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    uint64_t lastFence_=0;
    LumaVsmGpuBinding current_{};
};
} // namespace aiverse::render
