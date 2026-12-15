// Shared native owner: one queued preview/bake, bounded readback and idle plan cache.
// Host owns the graphics frame, device lease and teardown. One owner per host/device.
// No editor/workspace dependency and no simulation authority.
#pragma once
#include "engine/render/graph/TextureGraphGpu.h"
#include "engine/render/graph/TextureGraphResidentOptions.h"
#include "engine/render/graph/TextureGraphPipelineCache.h"
#include "engine/render/graph/TextureGraphSharedScratch.h"
#include "engine/render/graph/TextureGraphPassSchedule.h"
#include "engine/render/graph/TextureGraphMaterializedDispatch.h"
#include "engine/render/graph/TextureGraphGpuResourceCache.h"
#include "engine/render/graph/TextureGraphRequestQueue.h"
#include "engine/render/graph/TextureGraphOutputReuse.h"
#include "engine/render/graph/GraphGpuProfile.h"
#include <array>
#include <limits>
#include <cstring>
#include <span>
#include "engine/render/CameraExr.h"
#include "engine/render/TextureBcGpu.h"
#include "engine/render/graph/TextureGraphGpuTextureTransfer.h"
#include "AppearanceAssetRegistry.h"
#include <utility>
#include <chrono>
#include <memory>
#include <optional>

namespace aiverse::render::texture_graph {
class TextureGraphGpuOwner {
    gpu::TextureRequestQueue pendingRequests_;
    using RequestTicket = decltype(gpu::TextureRequestQueue::Entry::ticket);
    std::map<RequestTicket,render::texture_graph::Program> queuedPrograms_;
    static constexpr size_t maxQueuedImageBytes=32u*1024u*1024u;
    size_t queuedImageBytes_=0;
    void clearPending(){pendingRequests_.clear();queuedPrograms_.clear();queuedImageBytes_=0;}
    std::string queueScope_,queueTicket_,queueRequest_,queueError_;
    render::RenderDeviceLifetime::Lease queueLease_;
    bool queuePromoting_=false;
    bool requestBusy()const{return active()||inFlight_||matRetirementPending()||gpuCleanupPending();}
    void clearQueue(){clearPending();queueScope_.clear();queueTicket_.clear();queueRequest_.clear();queueError_.clear();queueLease_={};}
    void promoteQueue(gfx::Device& dev,const std::string& scope){
        if(queueScope_.empty()||queueScope_!=scope)return;
        if(!queueLease_.validFor(dev)||!dev.gpuHealthy()){
            clearPending();queueError_="texture queue device epoch expired or unhealthy";
            if(!queueRequest_.empty()){
                if(!published_&&state_!="cancelled"&&state_!="failed")
                    discard("failed","texture queue device epoch expired or unhealthy");
                abandon(); // never retire old-epoch handles through the replacement device
            }
            return;
        }
        if(!queueTicket_.empty()||requestBusy()||!gpuCandidates_.empty()||(state_=="ready"&&!published_))return;
        auto entry=pendingRequests_.pop();if(!entry)return;
        queueTicket_=std::to_string(entry->ticket);queueRequest_.clear();queueError_.clear();
        queuePromoting_=true;
        try{
            auto compiled=queuedPrograms_.extract(entry->ticket);
            if(compiled.empty())throw std::logic_error("missing queued program snapshot");
            queuedImageBytes_-=imageSourceBytes(compiled.mapped());
            queueRequest_=startImpl(Json::parse(entry->payload),scope,queueLease_,{},&compiled.mapped()).getStr("request");
        }
        catch(const std::exception& e){queueError_=e.what();}
        queuePromoting_=false;
    }
    using Program=render::texture_graph::Program;
    using Source=render::texture_graph::gpu::Source;
    struct OutputReceipt {
        std::string scope;
        uint64_t epoch=0;
        view::LiveAppearanceMaterialTarget target;
        gpu::OutputKeys keys,names;
        // Weak original generation: receipts must not pin images or retain raw handles.
        std::map<std::string,render::GraphImageReference> bindings;
        uint64_t modelMaterialRevision=0;
    };
    std::optional<OutputReceipt> lastOutputReceipt_,pendingOutputReceipt_;
    std::optional<view::LiveAppearanceMaterialTarget> outputReuseTarget_;
    gpu::OutputKeys reusedOutputNames_;
    bool outputNoop_=false;
    static bool sameTarget(const view::LiveAppearanceMaterialTarget& a,const view::LiveAppearanceMaterialTarget& b){
        return a.publication==b.publication&&a.version==b.version&&a.material==b.material;
    }
    static gpu::OutputKeys outputKeys(const Program& p,bool mipmaps,bool fusion){
        std::vector<std::vector<size_t>> edges;std::vector<std::string> nodes;
        for(const auto& node:p.nodes){edges.push_back(node.inputs);std::string key;
            gpu::appendOutputField(key,node.info->id,gpu::outputKeyBudget);
            if(!gpu::appendOutputField(key,node.parameters.dump(-1),gpu::outputKeyBudget)||
               !gpu::appendOutputField(key,imageSourceIdentity(node),gpu::outputKeyBudget))return {};
            nodes.push_back(std::move(key));}
        std::map<std::string,size_t> outputs;
        for(const auto& [name,index]:p.outputs)if(materialSlot(name))outputs.emplace(name,index);
        return gpu::outputDependencyKeys(edges,p.order,nodes,outputs,
            std::to_string(p.size)+(mipmaps?":mips":":single")+(fusion?":fused":":plain"));
    }
    struct Read {bool done=false;size_t offset=0,expected=0;std::vector<uint8_t> bytes;};
    std::shared_ptr<Read> read_;
    // Request-local copied textures are still owned by this same native
    // owner until explicitly adopted by the appearance transaction.
    using GpuCopy=render::texture_graph::GraphGpuTextureCopy;
    struct TextureRead {bool done=false;gfx::TextureReadbackResult result;};
    std::shared_ptr<TextureRead> textureRead_;
    std::vector<std::unique_ptr<GpuCopy>> gpuCandidates_;
    render::RenderDeviceLifetime::Lease gpuTransferLease_;
    render::texture_graph::gpu::TextureRequestBudget gpuTransferBudget_;
    std::string gpuGeneration_;
    size_t gpuAcceptedTextures_=0;
    bool gpuTransferRequested_=false,gpuTextureMipmaps_=false,gpuPublished_=false,gpuFenceOnly_=false;
    gfx::BufferHandle buffer_{},scratch_{};gfx::ComputeHandle compute_{},secondCompute_{};
    // Materialized resources belong to this SAME frame-boundary owner.
    // Only successful, fence-retired requests enter the materialized idle cache.
    std::optional<render::texture_graph::gpu::MaterializedSources> matSources_;
    std::vector<gfx::BufferHandle> matSlots_,matImageInputs_;
    size_t matImageBytes_=0;
    std::vector<gfx::ComputeHandle> matNodes_,matPacks_;
    uint64_t matSerial_=0;
    size_t matBytes_=0,matNodePasses_=0,matPackPasses_=0;
    bool matRequested_=false,matFailed_=false,matEncoded_=false;
    using PipelineKey=render::texture_graph::gpu::PipelineCacheKey;
    using PipelineCache=render::texture_graph::gpu::IdlePipelineCache<gfx::ComputeHandle>;
    PipelineKey activeKey_;
    PipelineCache idlePipelines_;
    using MatPipelineCache=render::texture_graph::gpu::IdlePipelineCache<gfx::ComputeHandle,16>;
    MatPipelineCache matIdlePipelines_;
    std::vector<MatPipelineCache::Entry> matActivePipelines_;
    render::texture_graph::gpu::RetiredBufferSet<gfx::BufferHandle> matIdleBuffers_;
    std::vector<size_t> matLayout_;
    gfx::Device* matCacheDevice_=nullptr;
    std::string matCacheProject_;
    uint64_t matLastFence_=0;
    size_t matPipelineHits_=0;
    bool matBufferHit_=false,matFusion_=false,matIncremental_=false;
    std::vector<gpu::IncrementalNodeKey> matKeys_,matIdleKeys_;
    std::vector<bool> matDirty_;
    render::RenderDeviceLifetime::Lease matIdleLease_;
    size_t matReusedNodes_=0;
    size_t matReachableNodes_=0,matFusedNodes_=0;
    bool activePlanAccepted_=false,cacheHit_=false;
    uint64_t cacheHits_=0;
    render::texture_graph::gpu::SharedScalarScratch sharedScratch_;
    bool reusedScratch_=false;
    size_t sharedScratchHits_=0;
    void destroyPair(gfx::Device& dev,gfx::ComputeHandle first,gfx::ComputeHandle second){
        if(first.valid())dev.destroyCompute(first);
        if(second.valid())dev.destroyCompute(second);
    }
    void clearIdle(gfx::Device& dev){
        idlePipelines_.clear([&](auto& e){destroyPair(dev,e.first,e.second);});
    }
    void destroyMatBuffers(gfx::Device& dev,auto& entry){
        for(auto b:entry.handles)if(b.valid())dev.destroyBuffer(b);
    }
    void clearMatIdle(gfx::Device& dev){
        if(matCacheDevice_==&dev&&dev.gpuHealthy()&&(!matIdleLease_.generation()||matIdleLease_.validFor(dev))){
            matIdleBuffers_.clear([&](auto& e){destroyMatBuffers(dev,e);});
            matIdlePipelines_.clear([&](auto& e){destroyPair(dev,e.first,e.second);});
        }else{matIdleBuffers_.abandon();matIdlePipelines_.abandon();}
        matIdleKeys_.clear();matIdleLease_={};matCacheDevice_=nullptr;matCacheProject_.clear();
    }
    bool gpuCleanupPending()const{return !gpuCandidates_.empty()&&
        (published_||state_=="failed"||state_=="cancelled"||project_.empty());}
    bool gpuCandidatesReady()const{return gpuTransferRequested_&&(outputNoop_||!gpuCandidates_.empty())&&
        gpuAcceptedTextures_==gpuCandidates_.size()&&gpuTransferLease_.alive()&&
        state_=="ready"&&!published_&&!active()&&!inFlight_&&!matRetirementPending();}
    // This helper is called only by the frame owner. Unhealthy/expired
    // epochs are abandoned, never destroyed through a different Device.
    bool clearGpuCandidates(gfx::Device& dev,bool afterIdle=false){
        for(const auto& c:gpuCandidates_)
            if(c->image.tex.valid()&&c->lease.validFor(dev)&&dev.gpuHealthy()&&!afterIdle&&
               (!c->fence||dev.gpuCompletedFence()<c->fence))return false;
        for(auto& c:gpuCandidates_)
            if(c->image.tex.valid()&&c->lease.validFor(dev)&&dev.gpuHealthy())dev.destroyTexture(c->image.tex);
        gpuCandidates_.clear();textureRead_.reset();gpuAcceptedTextures_=0;return true;
    }
    bool matRetirementPending()const{return matSources_&&!inFlight_&&
        (matSerial_!=serial_||!matRequested_||matFailed_||!active());}
    size_t capacity_=0,received_=0,blocks_=0,scratchBytes_=0;
    size_t plannedPasses_=0,plannedSlotBytes_=0;
    int passes_=0;bool reused_=false,reusedBuffers_=false,inFlight_=false,bake_=false,published_=false,setBake_=false;
    Json sourceGraph_,overrides_;
    std::vector<std::pair<std::string,size_t>> setOutputs_;
    std::vector<render::Image> setImages_;
    std::vector<std::string> setBackends_;
    size_t reusedOutputs_=0;
    bool setIncomplete()const{return setBake_&&!published_&&setBackends_.size()<setOutputs_.size();}
    bool setPending()const{return setIncomplete()&&state_!="failed"&&state_!="cancelled";}
    using Clock=std::chrono::steady_clock;
    Clock::time_point deadline_{};
    int timeoutMs_=60000;
    uint64_t fence_=0,serial_=0;
    bool active()const{return queued_||state_=="pending"||setPending();}
    // Discard results now; keep submitted resources until owner retirement.
    void discard(const char* state,const char* why){
        sharedScratch_.invalidate();reusedScratch_=false;
        queued_=false;state_=state;reason_=why;backend_="none";pixels_.clear();
        setImages_.clear();setBackends_.clear();program_.reset();sourceGraph_=Json();overrides_=Json();
    }
    std::optional<Program> program_;
    size_t target_=0;int size_=0;
    std::string project_,state_="idle",reason_,backend_="none",submittedBackend_,output_;
    std::vector<uint8_t> pixels_;
    bool queued_=false,requireGpu_=false,rawRadiance_=false;
    size_t residentRadianceBpp_=0;
    std::string gpuBcFormat_;
    bool gpuBcMipmaps_=false;
    gfx::BufferHandle bcBuffer_{};std::vector<gfx::BufferHandle> bcMips_;std::vector<gfx::ComputeHandle> bcPipelines_;
    size_t resultByteCount()const{return gpuBcFormat_.empty()?size_t(size_)*size_*(rawRadiance_?16u:4u):bc_encode::gpuBcBytes(size_,bc_encode::parseFormat(gpuBcFormat_),gpuBcMipmaps_);}
    void releaseBc(gfx::Device& dev){if(bcBuffer_.valid())dev.destroyBuffer(bcBuffer_);for(auto h:bcMips_)if(h.valid())dev.destroyBuffer(h);for(auto h:bcPipelines_)if(h.valid())dev.destroyCompute(h);bcBuffer_={};bcMips_.clear();bcPipelines_.clear();}
    bool ownsActiveResources()const{return buffer_.valid()||scratch_.valid()||compute_.valid()||secondCompute_.valid()||matSources_.has_value()||bcBuffer_.valid()||!bcMips_.empty()||!bcPipelines_.empty();}
    bool ownsResources()const{return ownsActiveResources()||idlePipelines_.size()!=0||matIdleBuffers_.bytes()!=0||matIdlePipelines_.size()!=0||!gpuCandidates_.empty();}
    void abandonActive(){bcBuffer_={};bcMips_.clear();bcPipelines_.clear();matKeys_.clear();matDirty_.clear();textureRead_.reset();matActivePipelines_.clear();matLayout_.clear();matLastFence_=0;matSources_.reset();matSlots_.clear();matImageInputs_.clear();matImageBytes_=0;matNodes_.clear();matPacks_.clear();matSerial_=0;matBytes_=0;matEncoded_=false;sharedScratch_.invalidate();reusedScratch_=false;buffer_={};scratch_={};compute_={};secondCompute_={};read_.reset();fence_=0;capacity_=0;activeKey_={};activePlanAccepted_=false;idlePipelines_.abandon();inFlight_=false;}
    void abandon(){matIdleKeys_.clear();matIdleLease_={};abandonActive();gpuCandidates_.clear();gpuAcceptedTextures_=0;matIdleBuffers_.abandon();matIdlePipelines_.abandon();matCacheDevice_=nullptr;matCacheProject_.clear();}
    void release(gfx::Device& dev,bool afterIdle=false){
        if(!clearGpuCandidates(dev,afterIdle))return;
        releaseBc(dev);
        for(auto& e:matActivePipelines_)destroyPair(dev,e.first,e.second);
        for(auto h:matSlots_)if(h.valid())dev.destroyBuffer(h);
        for(auto h:matImageInputs_)if(h.valid())dev.destroyBuffer(h);
        clearMatIdle(dev);clearIdle(dev);
        if(compute_.valid())dev.destroyCompute(compute_);
        if(secondCompute_.valid())dev.destroyCompute(secondCompute_);
        if(buffer_.valid())dev.destroyBuffer(buffer_);
        if(scratch_.valid())dev.destroyBuffer(scratch_);
        abandon();
    }
    // Even after the last readback callback, cache transfer needs a
    // completed token covering the whole last submitted frame.
    bool retireMaterialized(gfx::Device& dev){
        if(!matRetirementPending())return false;
        if(!dev.gpuHealthy()){abandon();return true;}
        if(matLastFence_&&dev.gpuCompletedFence()<matLastFence_)return false;
        const bool keep=matLastFence_&&matSerial_==serial_&&matRequested_&&!matFailed_&&
            !active()&&state_=="ready"&&project_==matCacheProject_&&matCacheDevice_==&dev&&
            (backend_=="metal"||backend_=="vulkan");
        if(!keep){release(dev);return true;}
        releaseBc(dev);
        for(auto h:matImageInputs_)if(h.valid())dev.destroyBuffer(h);
        matImageInputs_.clear();matImageBytes_=0;
        matSlots_.push_back(buffer_);buffer_={};
        matIdleBuffers_.put({std::move(matLayout_),std::move(matSlots_)},
            render::texture_graph::gpu::materializedBudgetBytes,[&](auto& e){destroyMatBuffers(dev,e);});
        matIdleKeys_=matIncremental_?std::move(matKeys_):std::vector<gpu::IncrementalNodeKey>{};
        matIdleLease_=matIncremental_?gpuTransferLease_:render::RenderDeviceLifetime::Lease{};
        for(auto& e:matActivePipelines_)
            matIdlePipelines_.put(std::move(e),[&](auto& old){destroyPair(dev,old.first,old.second);});
        abandonActive();return true;
    }
    void fallback(const std::string& why){
        if(matRequested_)matFailed_=true;
        sharedScratch_.invalidate();reusedScratch_=false;
        reason_=why;queued_=false;backend_="none";
        if(requireGpu_){state_="failed";pixels_.clear();return;}
        try{pixels_=render::texture_graph::evaluate(*program_,target_,size_).rgba;state_="ready";backend_="cpu";}
        catch(const std::exception& e){state_="failed";reason_=e.what();pixels_.clear();}
    }
    void finish(){
        if(!gpuBcFormat_.empty()){
            bool valid=received_==resultByteCount()&&pixels_.size()==received_;
            if(valid)try{
                const auto reference=evaluate(*program_,target_,size_);
                const auto kind=outputKind(output_);
                valid=bc_encode::validateGpuBcChain(reference.rgba,size_,bc_encode::parseFormat(gpuBcFormat_),kind==Kind::Color,kind==Kind::Normal,gpuBcMipmaps_,pixels_);
            }catch(...){valid=false;}
            if(valid){state_="ready";backend_=submittedBackend_;reason_="GPU BC blocks decoded-error validated against CPU encoder";}
            else fallback("GPU BC block validation failed");
            return;
        }
        if(rawRadiance_){
            bool valid=received_==resultByteCount()&&pixels_.size()==received_;
            if(valid)try{
                const auto reference=evaluateRadiance(*program_,target_,size_);
                valid=reference.size()*sizeof(float)==pixels_.size();
                if(valid)for(size_t i=0;i<reference.size();++i){
                    float v;std::memcpy(&v,pixels_.data()+i*sizeof(float),sizeof(float));
                    const float tolerance=std::max(0.0001f,std::abs(reference[i])*0.0001f);
                    if(!std::isfinite(v)||std::abs(v)>65504.f||(i%4==3&&(v<0.f||v>1.f))||std::abs(v-reference[i])>tolerance){valid=false;break;}
                }
            }catch(...){valid=false;}
            if(valid){state_="ready";backend_=submittedBackend_;reason_="complete RGBA32F native readback; CPU reference validated";}
            else fallback("HDR GPU readback or float parity check failed");
            return;
        }
        bool valid=received_==size_t(size_)*size_*4&&pixels_.size()==received_;
        if(valid)for(size_t i=3;i<pixels_.size();i+=4)if(pixels_[i]!=255){valid=false;break;}
        if(valid)try{
            const auto ref=render::texture_graph::evaluate(*program_,target_,size_);
            if(ref.rgba.size()!=pixels_.size())valid=false;
            else for(size_t i=0;i<pixels_.size();++i)if(std::abs(int(pixels_[i])-int(ref.rgba[i]))>1){valid=false;break;}
        }catch(...){valid=false;}
        if(valid){sharedScratch_.accept();if(reusedScratch_)++sharedScratchHits_;activePlanAccepted_=!matRequested_;state_="ready";backend_=submittedBackend_;reason_="complete native readback; CPU reference within one RGBA8 unit";}
        else fallback("GPU readback or CPU parity check failed");
    }
    // Collect only a completed output. Multiple named outputs pointing to
    // the same compiled node reuse its validated bytes and actual backend.
    void advanceSet(){
        if(!setPending()||state_!="ready"||inFlight_)return;
        if(!gpuFenceOnly_){render::Image image;image.width=image.height=size_;image.rgba=std::move(pixels_);
            setImages_.push_back(std::move(image));}
        setBackends_.push_back(backend_);
        while(setIncomplete()){
            const auto next=setBackends_.size();
            // Every bindable output gets its own exclusively owned texture,
            // even if two named channels reference the same graph node.
            if(gpuTransferRequested_&&render::texture_graph::materialSlot(setOutputs_[next].first))break;
            size_t previous=next;
            for(size_t i=0;i<next;++i)if(setOutputs_[i].second==setOutputs_[next].second){previous=i;break;}
            if(previous==next)break;
            setImages_.push_back(setImages_[previous]);setBackends_.push_back(setBackends_[previous]);++reusedOutputs_;
        }
        if(!setIncomplete()){
            backend_=setBackends_.front();
            for(const auto& b:setBackends_)if(b!=backend_){backend_="mixed";break;}
            reason_=gpuFenceOnly_?"all material textures fence-complete; numerical parity not checked":"all declared outputs completed";return;
        }
        const auto& next=setOutputs_[setBackends_.size()];output_=next.first;target_=next.second;
        received_=blocks_=scratchBytes_=0;plannedPasses_=plannedSlotBytes_=0;passes_=0;reused_=reusedBuffers_=cacheHit_=reusedScratch_=false;pixels_.clear();
        backend_="none";reason_.clear();queued_=true;state_="queued";
    }
    // One range in flight, with exact offset and length. No graphics stalls.
    bool queueRange(gfx::Device& dev){
        if(received_>=pixels_.size())return false;
        auto read=std::make_shared<Read>();read->offset=received_;read->expected=std::min(render::texture_graph::gpu::readbackBlockBytes,pixels_.size()-received_);
        auto callback=[read](std::vector<uint8_t> bytes){read->bytes=std::move(bytes);read->done=true;};
        if(matSources_){
            const auto token=dev.gpuSubmissionFence();
            if(!token||token<=dev.gpuCompletedFence())return false;
            matLastFence_=token;
        }
        if(!dev.readBufferRangeAsync(bcBuffer_.valid()?bcBuffer_:buffer_,read->offset,read->expected,callback))return false;
        read_=std::move(read);fence_=dev.gpuSubmissionFence();inFlight_=true;return true;
    }
    // Called only when no previous readback/submission is outstanding.
    // RHI barriers order the node dispatches within the frame. All materialized
    // slots remain pinned until the last packed output is accepted or retired.
    static void beginProfileScope(std::optional<graph_gpu_profile::Scope>& scope,gfx::Device& dev,
            graph_gpu_profile::Capture* profile,const char* label,uint64_t request,const char* output,
            const graph_gpu_profile::TextureGroupScope* group=nullptr){
        if(!profile||!profile->enabled())return;
        // Optional diagnostics must not fail generation on CPU metadata allocation.
        try{scope.emplace(dev,*profile,label,0,false,request,output,group);}catch(...){scope.reset();}
    }
    // Capture is a borrowed optional host diagnostic; the owner never drains
    // the shared device timing queue. A refused scope does not refuse work.
    void submitMaterialized(gfx::Device& dev,bool metal,graph_gpu_profile::Capture* profile){
        using namespace render::texture_graph::gpu;
        try{
            const auto token=dev.gpuSubmissionFence();
            if(!token||token<=dev.gpuCompletedFence()){fallback("materialized DAG requires a current native submission fence");return;}
            const bool first=!matSources_;
            if(first){
                // Drop idle fused allocations before admitting the 32 MiB DAG.
                if(ownsActiveResources()||idlePipelines_.size()!=0)release(dev);
                if(matCacheDevice_!=&dev||matCacheProject_!=project_||
                   (matIdleLease_.generation()&&(!matIdleLease_.validFor(dev)||
                    (matIncremental_&&matIdleLease_.generation()!=gpuTransferLease_.generation()))))clearMatIdle(dev);
                matCacheDevice_=&dev;matCacheProject_=project_;
                std::vector<size_t> targets;
                if(setBake_){for(const auto& pair:setOutputs_)targets.push_back(pair.second);}
                else targets.push_back(target_);
                const size_t bcExtra=gpuBcFormat_.empty()?0:resultByteCount()+bc_encode::gpuBcScratchBytes(size_,gpuBcMipmaps_);
                if(bcExtra>=materializedBudgetBytes)throw std::runtime_error("GPU BC scratch budget exhausted");
                const auto budget=gpuTransferRequested_?gpuTransferBudget_.dagBudget:materializedBudgetBytes-bcExtra;
                if(gpuTransferRequested_&&(!gpuTransferLease_.validFor(dev)||!dev.supportsStorageBufferTextureCopy()))
                    throw std::runtime_error("GPU texture transfer requires a live native device and copy support");
                matSources_=compileMaterializedDag(*program_,targets,size_,budget,matFusion_,gpuTransferRequested_,matIncremental_,rawRadiance_,residentRadianceBpp_);
                if(gpuTransferRequested_){
                    for(size_t i=0;i<setOutputs_.size();++i)if(render::texture_graph::materialSlot(setOutputs_[i].first)){
                        const auto kind=program_->nodes.at(targets[i]).info->output;
                        matSources_->packs[i]=packMaterializedTextureKernel(materializedValue(kind),size_).source;
                    }
                }
                matReachableNodes_=matSources_->reachableNodes;matFusedNodes_=matSources_->fusedNodes;
                matSerial_=serial_;
                auto& sources=*matSources_;
                if(matIncremental_)matKeys_=incrementalKeys(sources.plan.schedule,[&](size_t node){
                    const auto& source=sources.nodes.at(node);
                    std::string key=metal?source.msl:source.glsl;
                    const auto& authored=program_->nodes.at(node);
                    if(isImageSource(authored.info->id))key+=authored.parameters.dump(-1)+imageSourceIdentity(authored);
                    return key;
                });
                matLayout_=sources.plan.schedule.slotBytes;
                matLayout_.push_back(sources.resultCapacityBytes);
                if(!RetiredBufferSet<gfx::BufferHandle>::admissible(matLayout_,materializedBudgetBytes))
                    throw std::runtime_error("materialized layout exceeds cache budget");
                matNodes_.resize(sources.nodes.size());matPacks_.resize(sources.packs.size());matImageInputs_.resize(sources.nodes.size());
                matActivePipelines_.reserve(sources.plan.schedule.passes.size()+sources.packs.size());
                // Any partial creation or submission belongs to this fence.
                fence_=matLastFence_=token;inFlight_=true;
                auto create=[&](const Source& source){
                    const auto& code=metal?source.msl:source.glsl;
                    PipelineKey key{metal?"metal":"vulkan",code,{}};
                    for(const auto& e:matActivePipelines_)if(e.key==key)return e.first;
                    if(auto hit=matIdlePipelines_.take(key)){
                        ++matPipelineHits_;matActivePipelines_.push_back(std::move(*hit));
                        return matActivePipelines_.back().first;
                    }
                    auto h=dev.createCompute({metal?code.c_str():nullptr,metal?nullptr:code.c_str(),"TextureGraph materialized"});
                    if(!h.valid())throw std::runtime_error("materialized pipeline rejected");
                    matActivePipelines_.push_back({std::move(key),h,{}});return h;
                };
                for(const auto& pass:sources.plan.schedule.passes)
                    matNodes_.at(pass.pipeline)=create(sources.nodes.at(pass.pipeline));
                for(size_t i=0;i<matPacks_.size();++i)matPacks_[i]=create(sources.packs[i]);
                if(auto cached=matIdleBuffers_.take(matLayout_)){
                    matSlots_=std::move(cached->handles);buffer_=matSlots_.back();matSlots_.pop_back();
                    matBytes_=sources.plan.allocatedBytes;capacity_=sources.resultCapacityBytes;matBufferHit_=true;
                    if(matIncremental_&&matIdleLease_.validFor(dev)&&matIdleLease_.generation()==gpuTransferLease_.generation())
                        matDirty_=incrementalDirty(matIdleKeys_,matKeys_,sources.plan.schedule.passes.size());
                    matIdleKeys_.clear();matIdleLease_={};
                }else{
                    matIdleBuffers_.clear([&](auto& e){destroyMatBuffers(dev,e);});
                    matIdleKeys_.clear();matIdleLease_={};
                    matSlots_.resize(sources.plan.schedule.slotBytes.size());
                    matSlots_.reserve(matSlots_.size()+1);
                    gfx::BufferDesc desc;desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;desc.label="TextureGraph materialized slot";
                    for(size_t i=0;i<matSlots_.size();++i){
                        desc.size=sources.plan.schedule.slotBytes[i];matSlots_[i]=dev.createBuffer(desc);
                        if(!matSlots_[i].valid())throw std::runtime_error("materialized slot allocation rejected");
                        matBytes_+=desc.size;
                    }
                    desc.size=sources.resultCapacityBytes;desc.label="TextureGraph packed result";buffer_=dev.createBuffer(desc);
                    if(!buffer_.valid())throw std::runtime_error("materialized result allocation rejected");
                    capacity_=desc.size;
                }
                if(matIncremental_&&matDirty_.empty())matDirty_.assign(sources.plan.schedule.passes.size(),true);
            }
            auto& sources=*matSources_;
            if(matSerial_!=serial_||(!first&&!matEncoded_))throw std::logic_error("stale materialized execution");
            const size_t index=setBake_?setBackends_.size():0;
            if(index>=sources.packs.size())throw std::logic_error("invalid materialized output ordinal");
            const auto pixels=uint32_t(size_t(size_)*size_);
            // Allocate CPU output before encoding work; failures still retain
            // any newly created handles through the owner retirement path.
            if(!gpuFenceOnly_)pixels_.assign(gpuBcFormat_.empty()?sources.resultBytes:resultByteCount(),0);
            submittedBackend_=metal?"metal":"vulkan";
            plannedPasses_=(first?sources.plan.schedule.passes.size():0)+1;
            plannedSlotBytes_=sources.totalBytes;scratchBytes_=sources.plan.allocatedBytes;
            fence_=matLastFence_=token;inFlight_=true;
            std::optional<graph_gpu_profile::Scope> dispatchScope;
            const bool groupDetail=profile&&profile->textureGroups();
            if(!groupDetail)beginProfileScope(dispatchScope,dev,profile,"texture-graph-materialized-dispatch",serial_,output_.c_str());
            if(first){
                size_t ordinal=0;
                const auto result=encodePassSchedule(sources.plan.schedule,(gpuTransferRequested_?gpuTransferBudget_.dagBudget:materializedBudgetBytes)-sources.resultCapacityBytes-sources.imageSourceBytes,[&](const ScheduledPass& pass){
                    const size_t passOrdinal=ordinal++;
                    // The full schedule is preflighted. A clean dedicated slot
                    // contains the exact previously fence-retired value.
                    if(matIncremental_&&!matDirty_.at(pass.output)){++matReusedNodes_;return true;}
                    std::array<gfx::BufferHandle,3> inputs{};
                    if(pass.inputs.size()>inputs.size())return false;
                    for(size_t i=0;i<pass.inputs.size();++i)inputs[i]=matSlots_.at(pass.inputs[i]);
                    std::optional<graph_gpu_profile::Scope> groupScope;
                    if(groupDetail)try{
                        graph_gpu_profile::TextureGroupScope meta;
                        meta.ordinal=passOrdinal;meta.slot=pass.output;meta.slotBytes=sources.plan.schedule.slotBytes.at(pass.output);
                        meta.root=program_->nodes.at(pass.pipeline).id;
                        for(auto node:sources.regionMembers.at(pass.pipeline))meta.members.push_back(program_->nodes.at(node).id);
                        beginProfileScope(groupScope,dev,profile,"texture-graph-materialized-group",serial_,output_.c_str(),&meta);
                    }catch(...){groupScope.reset();}
                    size_t inputCount=pass.inputs.size();
                    const auto& node=program_->nodes.at(pass.pipeline);
                    if(isImageSource(node.info->id)){
                        if(inputCount!=0||!node.image)return false;
                        const size_t bytes=node.image->bytes();
                        if(bytes>sources.imageSourceBytes-matImageBytes_)return false;
                        gfx::BufferDesc desc;desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;
                        desc.size=bytes;desc.data=node.image->data();desc.label="TextureGraph immutable raster source";
                        auto& input=matImageInputs_.at(pass.pipeline);input=dev.createBuffer(desc);
                        if(!input.valid())return false;
                        matImageBytes_+=bytes;inputs[0]=input;inputCount=1;
                    }
                    if(!dispatchMaterializedPass(dev,matNodes_.at(pass.pipeline),matSlots_.at(pass.output),
                            std::span<const gfx::BufferHandle>(inputs.data(),inputCount),pixels,metal))return false;
                    if(groupScope)groupScope->finish();
                    ++passes_;++matNodePasses_;return true;
                });
                if(!result.complete)throw std::runtime_error("materialized node dispatch rejected");
                matEncoded_=true;
            }
            const std::array<gfx::BufferHandle,1> input{matSlots_.at(sources.plan.outputSlots.at(index))};
            std::optional<graph_gpu_profile::Scope> packScope;
            if(groupDetail)beginProfileScope(packScope,dev,profile,"texture-graph-output-pack",serial_,output_.c_str());
            if(!dispatchMaterializedPass(dev,matPacks_.at(index),buffer_,
                    std::span<const gfx::BufferHandle>(input),pixels,metal))
                throw std::runtime_error("materialized output packing rejected");
            ++passes_;++matPackPasses_;
            if(packScope)packScope->finish();
            if(dispatchScope)dispatchScope->finish();
            state_="pending";
            if(!gpuBcFormat_.empty()){
                const auto format=bc_encode::parseFormat(gpuBcFormat_);
                const auto kind=outputKind(output_);
                gfx::BufferDesc bd;bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Immutable;bd.size=resultByteCount();bd.label="TextureGraph BC blocks";
                bcBuffer_=dev.createBuffer(bd);
                // Pre-reserve every handle before allocation so ownership remains
                // recoverable if a later compiler/encoder dispatch fails.
                bcMips_.reserve(10);bcPipelines_.reserve(21);
                auto create=[&](const std::string& code){
                    const auto h=dev.createCompute({metal?code.c_str():nullptr,metal?nullptr:code.c_str(),"TextureGraph BC encoder/mip"});
                    bcPipelines_.push_back(h);return h;
                };
                auto run=[&](gfx::ComputeHandle pipeline,gfx::BufferHandle dst,gfx::BufferHandle src,uint32_t count){
                    const std::array<gfx::BufferHandle,1> in{src};
                    if(!dispatchMaterializedPass(dev,pipeline,dst,std::span<const gfx::BufferHandle>(in),count,metal))throw std::runtime_error("GPU BC/mip dispatch rejected");
                    ++passes_;
                };
                auto src=buffer_;size_t wordOffset=0;int n=size_;
                for(;;){
                    run(create(bc_encode::gpuBcSource(metal,n,format,wordOffset)),bcBuffer_,src,uint32_t(bc_encode::gpuBlockCount(n)));
                    wordOffset+=bc_encode::gpuBlockCount(n)*bc_encode::bytes(format)/4u;
                    if(!gpuBcMipmaps_||n==1)break;
                    const int next=std::max(1,n/2);bd.size=size_t(next)*next*4u;bd.label="TextureGraph BC mip scratch";
                    const auto mip=dev.createBuffer(bd);bcMips_.push_back(mip);
                    run(create(bc_encode::gpuBcDownsampleSource(metal,n,kind==Kind::Color,kind==Kind::Normal)),mip,src,uint32_t(next*next));
                    src=mip;n=next;
                }
                if(!queueRange(dev))throw std::runtime_error("GPU BC readback rejected");
                return;
            }
            if(residentRadianceBpp_){
                gpuCandidates_.push_back(std::make_unique<GpuCopy>());
                const auto layout=gfx::rgbaCopyLayout(size_,size_,residentRadianceBpp_);
                const gfx::BufferTextureCopy2D copy{size_,size_,0,layout.rowPitchBytes,gpuTextureMipmaps_,residentRadianceBpp_};
                const auto format=residentRadianceBpp_==8?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA32F;
                if(!queueRadianceGpuTextureCopy(dev,gpuTransferLease_,size_,format,buffer_,copy,*gpuCandidates_.back()))throw std::runtime_error("HDR GPU texture copy rejected");
                return; // fence-only; no CPU pixels, readback or reference evaluation.
            }
            if(gpuTransferRequested_&&render::texture_graph::materialSlot(setOutputs_.at(index).first)){
                auto candidate=std::make_unique<GpuCopy>();
                auto* item=candidate.get();
                // Allocate host storage before recording a new texture.
                gpuCandidates_.push_back(std::move(candidate));
                const auto layout=gfx::rgba8CopyLayout(size_,size_);
                const gfx::BufferTextureCopy2D copy{size_,size_,0,layout.rowPitchBytes,gpuTextureMipmaps_};
                std::optional<graph_gpu_profile::Scope> copyScope;
                beginProfileScope(copyScope,dev,profile,"texture-graph-texture-copy",serial_,output_.c_str());
                if(!render::texture_graph::queueGraphGpuTextureCopy(dev,gpuTransferLease_,*program_,
                        gpuGeneration_,setOutputs_[index].first,buffer_,copy,*item))
                    throw std::runtime_error("materialized GPU texture copy rejected");
                if(copyScope)copyScope->finish();
                if(gpuFenceOnly_)return; // The existing owner polls the actual submission fence.
                auto read=std::make_shared<TextureRead>();
                // Compare the actual destination mip zero, not a second
                // independently packed buffer. This is validation only.
                if(!dev.readTextureAsync(item->image.tex,{},[read](auto result){
                        read->result=std::move(result);read->done=true;
                    }))throw std::runtime_error("GPU texture validation readback rejected");
                textureRead_=std::move(read);
            }else if(!queueRange(dev))fallback("materialized readback request rejected");
        }catch(const std::exception& e){fallback(e.what());}
    }
public:
    TextureGraphGpuOwner()=default;
    TextureGraphGpuOwner(const TextureGraphGpuOwner&)=delete;
    TextureGraphGpuOwner& operator=(const TextureGraphGpuOwner&)=delete;
    // A host must drain/shutdown after idle before destroying the owner; it
    // is not a RAII device owner and must not be relocated while active.
    TextureGraphGpuOwner(TextureGraphGpuOwner&&)=delete;
    TextureGraphGpuOwner& operator=(TextureGraphGpuOwner&&)=delete;
private:
    static Json residentRequest(const Json& graph,const Json& overrides,const ResidentMaterialOptions& options){
        Json p=Json::object();p.set("graph",graph);p.set("overrides",overrides);
        p.set("materialized",Json::fromBool(true));p.set("bakeSet",Json::fromBool(true));
        p.set("gpuTextureTransfer",Json::fromBool(true));p.set("requireGpu",Json::fromBool(true));
        p.set("gpuTextureMipmaps",Json::fromBool(options.mipmaps));
        p.set("fusePointwise",Json::fromBool(options.fusePointwise));
        p.set("incremental",Json::fromBool(options.incremental));
        p.set("incrementalOutputs",Json::fromBool(options.incrementalOutputs));
        p.set("gpuTextureFenceOnly",Json::fromBool(options.acceptance==ResidentAcceptance::FenceOnly));
        p.set("timeoutMs",Json::number(int64_t(options.timeoutMs)));
        return p;
    }
public:
    Json startResidentMaterial(const Json& graph,const Json& overrides,const std::string& scope,
            const render::RenderDeviceLifetime::Lease& lease,const ResidentMaterialOptions& options={},
            const view::LiveAppearanceMaterialTarget& target={},const ImageResolver& resolver={}){
        auto p=residentRequest(graph,overrides,options);
        if(options.incrementalOutputs){if(target.material>65535)throw std::invalid_argument("invalid incremental material index");p.set("expectedModelPublication",Json::string(std::to_string(target.publication)));
            p.set("expectedVersion",Json::string(std::to_string(target.version)));p.set("materialIndex",Json::number(int64_t(target.material)));}
        return start(p,scope,lease,resolver);
    }
    Json enqueueResidentMaterial(const Json& graph,const Json& overrides,const std::string& scope,
            const render::RenderDeviceLifetime::Lease& lease,const ResidentMaterialOptions& options={},int priority=1,const ImageResolver& resolver={}){
        return enqueue(residentRequest(graph,overrides,options),scope,lease,priority,resolver);
    }
    // Queue stores immutable validated programs and bounded original RGB snapshots; no GPU handles.
    Json enqueue(const Json& p,const std::string& scope,const render::RenderDeviceLifetime::Lease& lease,int priority=1,const ImageResolver& resolver={}){
        if(p.getBool("incrementalOutputs"))throw std::invalid_argument("incremental output reuse requires direct live-target request");
        if(scope.empty()||!lease.alive()||!lease.device()||!lease.validFor(*lease.device()))
            throw std::invalid_argument("texture queue requires live native scope and lease");
        checkProject(scope);
        if(!queueScope_.empty()&&(queueScope_!=scope||queueLease_.generation()!=lease.generation())){
            if(!pendingRequests_.pending().empty()||!queueTicket_.empty())throw std::runtime_error("previous texture queue epoch not released");
            clearQueue();
        }
        auto payload=p.dump(-1);
        if(payload.size()>gpu::TextureRequestQueue::maxPayloadBytes)throw std::invalid_argument("texture queue payload exceeds cap");
        auto program=render::texture_graph::compile(p["graph"],p.has("overrides")?p["overrides"]:Json::object(),resolver);
        if(program.outputs.count("radiance")&&!(p.getBool("gpuTextureFenceOnly")&&p.getBool("gpuTextureTransfer"))&&!(p.getBool("bake")&&!p.getBool("bakeSet")&&p.getStr("output")=="radiance"))throw std::invalid_argument("queue HDR as a separate radiance bake");
        const auto bytes=imageSourceBytes(program);
        if(bytes>maxQueuedImageBytes-queuedImageBytes_)throw std::invalid_argument("texture queue image snapshot budget exceeded");
        const auto id=pendingRequests_.push(std::move(payload),priority);
        try{queuedPrograms_.emplace(id,std::move(program));}catch(...){pendingRequests_.cancel(id);throw;}
        queuedImageBytes_+=bytes;
        queueScope_=scope;queueLease_=lease;
        Json r=Json::object();r.set("ok",Json::fromBool(true));r.set("ticket",Json::string(std::to_string(id)));r.set("state",Json::string("waiting"));return r;
    }
    Json queueStatus()const{
        Json r=Json::object(),pending=Json::array();
        for(const auto& e:pendingRequests_.pending()){Json row=Json::object();row.set("ticket",Json::string(std::to_string(e.ticket)));row.set("priority",Json::number(int64_t(e.priority)));pending.push(row);}
        r.set("ok",Json::fromBool(true));r.set("pending",pending);r.set("pendingBytes",Json::number(int64_t(pendingRequests_.bytes())));r.set("pendingImageBytes",Json::number(int64_t(queuedImageBytes_)));r.set("maxPendingImageBytes",Json::number(int64_t(maxQueuedImageBytes)));
        r.set("blockedByUnreleasedResult",Json::fromBool(queueTicket_.empty()&&state_=="ready"&&!published_));
        r.set("activeTicket",Json::string(queueTicket_));r.set("activeRequest",Json::string(queueRequest_));r.set("error",Json::string(queueError_));
        if(!queueRequest_.empty())r.set("result",status());
        return r;
    }
    Json cancelTicket(const std::string& ticket,const std::string& scope){
        checkProject(scope);
        if(ticket.empty()||scope!=queueScope_)throw std::invalid_argument("unknown texture queue ticket");
        if(ticket==queueTicket_&&!queueRequest_.empty()){
            Json p=Json::object();p.set("request",Json::string(queueRequest_));cancel(p,scope);
        }else{
            uint64_t id=0;for(const auto& e:pendingRequests_.pending())if(std::to_string(e.ticket)==ticket){id=e.ticket;break;}
            if(!id||!pendingRequests_.cancel(id))throw std::invalid_argument("unknown pending texture queue ticket");
            auto compiled=queuedPrograms_.extract(id);if(!compiled.empty())queuedImageBytes_-=imageSourceBytes(compiled.mapped());
        }
        return queueStatus();
    }
    // Explicit acknowledgement preserves the result until publication or caller discard.
    Json releaseTicket(const std::string& ticket,const std::string& scope,bool discardResult=false){
        checkProject(scope);
        if(ticket.empty()||ticket!=queueTicket_||scope!=queueScope_)throw std::invalid_argument("unknown active texture queue ticket");
        if(requestBusy())throw std::runtime_error("texture request still busy or draining");
        if(!queueRequest_.empty()&&state_=="ready"&&!published_){
            if(!discardResult)throw std::runtime_error("publish or explicitly discard the texture result");
            Json p=Json::object();p.set("request",Json::string(queueRequest_));cancel(p,scope);
            if(requestBusy())return queueStatus();
        }
        queueTicket_.clear();queueRequest_.clear();queueError_.clear();return queueStatus();
    }
    // Host calls only between requests after a Model image collection or
    // other untracked mutation. Never certifies a pending incremental result.
    void invalidateOutputReuseReceipt(){lastOutputReceipt_.reset();}
    Json status() const{
        Json r=Json::object();r.set("ok",Json::fromBool(true));r.set("state",Json::string(setPending()&&state_=="ready"?"pending":state_));r.set("backend",Json::string(backend_));
        r.set("request",Json::string(std::to_string(serial_)));r.set("reason",Json::string(reason_));
        r.set("busy",Json::fromBool(active()||inFlight_||matRetirementPending()||gpuCleanupPending()));
        r.set("draining",Json::fromBool(matRetirementPending()||gpuCleanupPending()||(inFlight_&&(state_=="cancelled"||state_=="failed"))));
        r.set("timeoutMs",Json::number(int64_t(timeoutMs_)));
        r.set("plannedPasses",Json::number(int64_t(plannedPasses_)));
        r.set("plannedSlotBytes",Json::number(int64_t(plannedSlotBytes_)));
        r.set("encodedPasses",Json::number(int64_t(passes_)));r.set("plannedScratchBytes",Json::number(int64_t(scratchBytes_)));
        r.set("bake",Json::fromBool(bake_));r.set("setBake",Json::fromBool(setBake_));
        r.set("completedOutputs",Json::number(int64_t(published_&&setBake_?setOutputs_.size():setBackends_.size())));r.set("totalOutputs",Json::number(int64_t(setOutputs_.size())));
        r.set("currentOutput",Json::string(output_));r.set("reusedOutputs",Json::number(int64_t(reusedOutputs_)));
        Json outputs=Json::array();for(size_t i=0;i<setBackends_.size();++i){Json row=Json::object();row.set("output",Json::string(setOutputs_[i].first));row.set("backend",Json::string(setBackends_[i]));outputs.push(row);}r.set("outputs",outputs);r.set("published",Json::fromBool(published_));
        r.set("receivedBytes",Json::number(int64_t(received_)));r.set("totalBytes",Json::number(int64_t(gpuFenceOnly_?0:resultByteCount())));
        r.set("readbackBlocks",Json::number(int64_t(blocks_)));r.set("reusedPlan",Json::fromBool(reused_));r.set("reusedBuffers",Json::fromBool(reusedBuffers_));
        r.set("pipelineCacheHit",Json::fromBool(cacheHit_));
        r.set("pipelineCacheHits",Json::number(int64_t(std::min<uint64_t>(cacheHits_,uint64_t(std::numeric_limits<int64_t>::max())))));
        r.set("idlePipelinePlans",Json::number(int64_t(idlePipelines_.size())));
        r.set("reusedScratch",Json::fromBool(reusedScratch_));
        r.set("sharedScratchHits",Json::number(int64_t(sharedScratchHits_)));
        r.set("materializedRequested",Json::fromBool(matRequested_));
        r.set("materializedFailed",Json::fromBool(matFailed_));
        r.set("materializedNodePasses",Json::number(int64_t(matNodePasses_)));
        r.set("incrementalRequested",Json::fromBool(matIncremental_));
        // Legacy counter counts skipped materialized passes, including fused regions.
        r.set("incrementalReusedNodes",Json::number(int64_t(matReusedNodes_)));
        r.set("incrementalReusedPasses",Json::number(int64_t(matReusedNodes_)));
        r.set("incrementalDispatchedPasses",Json::number(int64_t(matNodePasses_)));
        r.set("fusionRequested",Json::fromBool(matFusion_));
        r.set("fusionReachableNodes",Json::number(int64_t(matReachableNodes_)));
        r.set("fusionElidedPasses",Json::number(int64_t(matFusedNodes_)));
        r.set("materializedPackPasses",Json::number(int64_t(matPackPasses_)));
        r.set("materializedBufferCacheHit",Json::fromBool(matBufferHit_));
        r.set("materializedPipelineCacheHits",Json::number(int64_t(matPipelineHits_)));
        r.set("materializedIdleBytes",Json::number(int64_t(matIdleBuffers_.bytes())));
        r.set("materializedIdlePipelines",Json::number(int64_t(matIdlePipelines_.size())));
        r.set("retainedBufferBytes",Json::number(int64_t(matIdleBuffers_.bytes()+matBytes_+matImageBytes_+capacity_*(scratch_.valid()?2:1)+(bcBuffer_.valid()?resultByteCount()+bc_encode::gpuBcScratchBytes(size_,gpuBcMipmaps_):0))));
        r.set("incrementalOutputsRequested",Json::fromBool(outputReuseTarget_.has_value()));
        r.set("incrementalOutputNoop",Json::fromBool(outputNoop_));
        Json reusedMaps=Json::array();for(const auto& [name,image]:reusedOutputNames_){(void)image;reusedMaps.push(Json::string(name));}
        r.set("incrementalReusedOutputs",reusedMaps);
        r.set("gpuTextureTransferRequested",Json::fromBool(gpuTransferRequested_));
        r.set("gpuTextureMipmaps",Json::fromBool(gpuTextureMipmaps_));
        r.set("gpuTextureFenceOnly",Json::fromBool(gpuFenceOnly_));
        r.set("gpuTextureAcceptance",Json::string(gpuFenceOnly_?"fence_only":"cpu_reference"));
        r.set("fileExportAvailable",Json::fromBool(!gpuFenceOnly_));
        r.set("gpuBcFormat",Json::string(gpuBcFormat_));r.set("gpuBcMipmaps",Json::fromBool(gpuBcMipmaps_));
        r.set("resultFormat",Json::string(!gpuBcFormat_.empty()?gpuBcFormat_:residentRadianceBpp_==8?"rgba16f-resident":residentRadianceBpp_==16?"rgba32f-resident":rawRadiance_?"rgba32f-linear":"rgba8"));
        r.set("residentRadianceReady",Json::fromBool(residentRadianceBpp_&&gpuCandidatesReady()));
        r.set("gpuTextureGeneration",Json::string(gpuGeneration_));
        r.set("gpuTextureSetReady",Json::fromBool(!residentRadianceBpp_&&gpuCandidatesReady()));
        r.set("gpuTexturePublished",Json::fromBool(gpuPublished_));
        r.set("gpuTextureAccepted",Json::number(int64_t(gpuAcceptedTextures_)));
        r.set("gpuTextureReservedBytes",Json::number(int64_t(gpuTransferBudget_.textureBytes)));
        r.set("gpuTextureValidationBytes",Json::number(int64_t(gpuTransferBudget_.validationBytes)));
        r.set("gpuTextureDagBudget",Json::number(int64_t(gpuTransferBudget_.dagBudget)));
        if(state_=="ready"){
            r.set("width",Json::number(int64_t(size_)));r.set("height",Json::number(int64_t(size_)));
            // Full-size images never cross the JSON bridge.
            if(!bake_){std::string hex;hex.reserve(pixels_.size()*2);for(auto v:pixels_){hex+="0123456789abcdef"[v>>4];hex+="0123456789abcdef"[v&15];}r.set("rgbaHex",Json::string(hex));}
        }return r;
    }
    Json start(const Json& p,const std::string& project,render::RenderDeviceLifetime::Lease lease={},const ImageResolver& resolver={}){
        return startImpl(p,project,lease,resolver,nullptr);
    }
private:
    Json startImpl(const Json& p,const std::string& project,render::RenderDeviceLifetime::Lease lease,const ImageResolver& resolver,Program* prepared){
        if(!queuePromoting_&&(!queueTicket_.empty()||!pendingRequests_.pending().empty()))throw std::runtime_error("texture queue owns scheduling; release active ticket first");
        if(queued_||inFlight_||matRetirementPending()||state_=="pending"||setPending())throw std::runtime_error("previous GPU texture request still active");
        if(!gpuCandidates_.empty()||(outputNoop_&&state_=="ready"&&!published_))throw std::runtime_error("publish or cancel the previous GPU texture set, then retire it");
        if(project.empty())throw std::invalid_argument("open project first");
        auto program=prepared?std::move(*prepared):render::texture_graph::compile(p["graph"],p.has("overrides")?p["overrides"]:Json::object(),resolver);
        size_t target=program.nodes.size();const bool setBake=p.getBool("bakeSet"),bake=setBake||p.getBool("bake");
        const auto residentFormat=p.getStr("residentRadianceFormat");
        const size_t residentBpp=residentFormat=="rgba16f"?8u:residentFormat=="rgba32f"?16u:0u;
        if(p.has("residentRadianceFormat")&&(!residentBpp||!bake||setBake||p.getStr("output")!="radiance"||p.getBool("gpuTextureTransfer")||p.getBool("incrementalOutputs")))throw std::invalid_argument("resident HDR requires a separate radiance bake and explicit float format");
        const bool transfer=residentBpp||p.getBool("gpuTextureTransfer"),mipmaps=p.getBool("gpuTextureMipmaps"),fenceOnly=residentBpp||p.getBool("gpuTextureFenceOnly");
        const bool rawRadiance=!residentBpp&&bake&&!setBake&&p.getStr("output")=="radiance";
        if(setBake&&program.outputs.count("radiance")&&!fenceOnly)throw std::invalid_argument("export radiance as a separate HDR bake");
        if(rawRadiance&&(transfer||mipmaps||fenceOnly||p.getBool("incrementalOutputs")))throw std::invalid_argument("HDR raw bake does not support material texture transfer");
        if(fenceOnly&&!transfer)throw std::invalid_argument("fence-only mode requires GPU texture transfer");
        const auto bcFormat=p.getStr("gpuBcFormat");
        if(!bcFormat.empty()){
            const auto f=bc_encode::parseFormat(bcFormat);
            if(!bake||setBake||transfer||rawRadiance||p.getBool("incremental"))throw std::invalid_argument("GPU BC export requires a single non-HDR bake");
            const auto k=outputKind(p.getStr("output"));
            if(k==Kind::Radiance||(f==bc_encode::Format::BC4&&k!=Kind::Scalar)||(f==bc_encode::Format::BC5&&k!=Kind::Normal))
                throw std::invalid_argument("Incompatible GPU BC output");
        }
        const bool materialized=!bcFormat.empty()||p.getBool("materialized")||p.getBool("materializedDag")||render::texture_graph::requiresMaterialized(program),incremental=p.getBool("incremental");
        if(incremental&&!materialized)
            throw std::invalid_argument("incremental requires materialized DAG");
        if(incremental&&(!lease.alive()||!lease.device()||!lease.validFor(*lease.device())))
            throw std::invalid_argument("incremental requires native device lease");
        const bool reuseOutputs=p.getBool("incrementalOutputs");
        std::optional<view::LiveAppearanceMaterialTarget> reuseTarget;
        std::optional<OutputReceipt> receipt;
        gpu::OutputKeys reusedNames;
        if(reuseOutputs){
            if(!transfer||!fenceOnly||!setBake||!materialized||!incremental)
                throw std::invalid_argument("incremental outputs require incremental materialized fence-only GPU set");
            const view::LiveAppearanceMaterialTarget stamp{view::parseAppearanceIdentity(p.getStr("expectedModelPublication")),
                view::parseAppearanceIdentity(p.getStr("expectedVersion")),size_t(render::texture_graph::integer(p["materialIndex"],-1,0,65535))};
            if(!p["materialIndex"].isNumber()||!stamp.publication||!stamp.nextVersion())throw std::invalid_argument("incremental outputs require exact live target");
            reuseTarget=stamp;
            if(serial_==~uint64_t{0})throw std::overflow_error("GPU texture identity exhausted");
            auto keys=outputKeys(program,mipmaps,p.getBool("fusePointwise"));
            if(!keys.empty()){
                OutputReceipt next;next.scope=project;next.epoch=lease.generation();next.target=stamp;next.keys=std::move(keys);
                const bool matching=lastOutputReceipt_&&lastOutputReceipt_->scope==project&&lastOutputReceipt_->epoch==lease.generation()&&sameTarget(lastOutputReceipt_->target,stamp);
                const auto generation="gpu_"+std::to_string(lease.generation())+"_"+std::to_string(serial_+1);
                for(const auto& [name,key]:next.keys){(void)key;
                    if(matching&&gpu::unchangedOutput(lastOutputReceipt_->keys,next.keys,name)&&lastOutputReceipt_->names.contains(name)&&lastOutputReceipt_->bindings.contains(name)){
                        const auto& image=lastOutputReceipt_->names.at(name);reusedNames.emplace(name,image);next.names.emplace(name,image);program.outputs.erase(name);
                    }else next.names.emplace(name,gpuGraphImageName(generation,name));
                    next.bindings.emplace(name,render::GraphImageReference{});
                }
                receipt=std::move(next);
            }
        }
        bool noop=reuseTarget.has_value()&&!reusedNames.empty();
        for(const auto& [name,index]:program.outputs){(void)index;if(materialSlot(name))noop=false;}
        render::texture_graph::gpu::TextureRequestBudget transferBudget;
        if(mipmaps&&!transfer)throw std::invalid_argument("GPU texture mipmaps require texture transfer");
        if(transfer){
            if((!setBake&&!residentBpp)||!materialized)throw std::invalid_argument("GPU texture transfer requires materialized bakeSet or radiance");
            if(!lease.alive()||!lease.device()||!lease.validFor(*lease.device()))
                throw std::invalid_argument("GPU texture transfer requires native device lease");
            if(residentBpp){
                const auto format=residentBpp==8?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA32F;
                if(!lease.device()->supports(format)||!lease.device()->supportsStorageBufferTextureCopy())throw std::invalid_argument("resident HDR format unavailable");
                if(mipmaps&&!lease.device()->supportsHdrTextureMipGeneration(format))throw std::invalid_argument("resident HDR mip generation unavailable for this format");
                gfx::TextureDesc desc;desc.width=desc.height=program.size;desc.format=format;desc.mipmaps=mipmaps;desc.mipLevels=mipmaps?0:1;
                transferBudget=gpu::textureRequestBudget(1,gfx::estimateTextureFootprint(desc),0,gpu::materializedBudgetBytes,gpu::maxTextureRequestBytes,true);
            }else if(!noop)transferBudget=render::texture_graph::graphGpuTextureBudget(program,mipmaps,
                render::texture_graph::gpu::materializedBudgetBytes,fenceOnly);
            if(!noop&&!transferBudget)throw std::invalid_argument("GPU texture request exceeds budget or has no bindable outputs");
            gpuCandidates_.reserve(render::texture_graph::gpu::maxTextureSetImages);
        }
        auto output=p.getStr("output");
        if(setBake){for(const auto& [name,index]:program.outputs){if(fenceOnly&&!render::texture_graph::materialSlot(name))continue;output=name;target=index;break;}}
        else if(!bake&&p.has("node")){for(size_t i=0;i<program.nodes.size();++i)if(program.nodes[i].id==p.getStr("node"))target=i;}
        else{auto it=program.outputs.find(output);if(it!=program.outputs.end())target=it->second;}
        if(!noop&&target>=program.nodes.size())throw std::invalid_argument("unknown texture target");
        if(noop){target=0;output.clear();}
        if(serial_==~uint64_t{0})throw std::overflow_error("GPU texture identity exhausted");
        const int requested=bake?program.size:render::texture_graph::integer(p["resolution"],32,8,render::texture_graph::gpu::maxPreviewSize);
        timeoutMs_=render::texture_graph::integer(p["timeoutMs"],60000,1000,300000);
        deadline_=Clock::now()+std::chrono::milliseconds(timeoutMs_);
        sharedScratch_.invalidate();reusedScratch_=false;sharedScratchHits_=0;
        matIncremental_=incremental;matReusedNodes_=0;matRequested_=materialized;matFusion_=matRequested_&&p.getBool("fusePointwise");matReachableNodes_=matFusedNodes_=0;matFailed_=false;matNodePasses_=matPackPasses_=matPipelineHits_=0;matBufferHit_=false;
        outputReuseTarget_=reuseTarget;pendingOutputReceipt_=std::move(receipt);reusedOutputNames_=std::move(reusedNames);outputNoop_=noop;
        ++serial_;gpuBcFormat_=bcFormat;gpuBcMipmaps_=!bcFormat.empty()&&p.getBool("gpuBcMipmaps");rawRadiance_=rawRadiance;residentRadianceBpp_=residentBpp;gpuTransferRequested_=transfer;gpuTextureMipmaps_=mipmaps;gpuPublished_=false;gpuFenceOnly_=fenceOnly;
        gpuTransferLease_=(transfer||incremental)?lease:render::RenderDeviceLifetime::Lease{};gpuTransferBudget_=transferBudget;
        gpuAcceptedTextures_=0;gpuGeneration_=transfer?"gpu_"+std::to_string(lease.generation())+"_"+std::to_string(serial_):std::string{};
        size_=std::min(program.size,requested);target_=target;program_=std::move(program);project_=project;output_=output;bake_=bake;published_=false;setBake_=setBake;
        sourceGraph_=setBake?p["graph"]:Json();overrides_=setBake?(p.has("overrides")?p["overrides"]:Json::object()):Json();
        setOutputs_.clear();setImages_.clear();setBackends_.clear();reusedOutputs_=0;
        if(setBake_){for(const auto& pair:program_->outputs)if(!gpuFenceOnly_||render::texture_graph::materialSlot(pair.first))setOutputs_.push_back(pair);setImages_.reserve(setOutputs_.size());setBackends_.reserve(setOutputs_.size());}
        plannedPasses_=plannedSlotBytes_=0;passes_=0;blocks_=received_=scratchBytes_=0;reused_=reusedBuffers_=cacheHit_=false;requireGpu_=!bcFormat.empty()||rawRadiance||transfer||incremental||p.getBool("requireGpu");pixels_.clear();reason_.clear();backend_="none";queued_=!outputNoop_;state_=outputNoop_?"ready":"queued";
        if(outputNoop_){backend_="reused";reason_="all material outputs unchanged; no GPU generation";}return status();
    }
public:
    void checkProject(const std::string& project){
        if(!queueScope_.empty()&&queueScope_!=project)clearQueue();
        if(lastOutputReceipt_&&lastOutputReceipt_->scope!=project)lastOutputReceipt_.reset();
        if(!project_.empty()&&project_!=project){discard("cancelled","project changed");project_.clear();}
    }
    Json cancel(const Json& p,const std::string& project){
        checkProject(project);
        if(project_.empty()||p.getStr("request")!=std::to_string(serial_)||published_||
            (!active()&&state_!="ready"))throw std::runtime_error("no matching cancellable GPU texture request");
        discard("cancelled","cancelled by caller");return status();
    }
    // Native host integration point; only the owning appearance transaction
    // may commit the returned candidate. No project-file mutation here.
    render::Material stageCompletedMaterial(const std::string& project,const std::string& request,
            std::string_view generation,render::ModelImageUploadTransaction& transaction,
            render::Model& model,const render::Material& base) const {
        if(!setBake_||published_||state_!="ready"||active()||inFlight_||matRetirementPending()||setIncomplete()||
           !program_||project.empty()||project_!=project||request!=std::to_string(serial_))
            throw std::runtime_error("no matching completed texture set for material staging");
        if(gpuTransferRequested_)throw std::runtime_error("GPU texture sets require native completed GPU publication");
        auto plan=render::texture_graph::prepareMaterialImages(*program_,setImages_,generation);
        return render::texture_graph::stageMaterialImages(transaction,model,base,std::move(plan));
    }
    // Native appearance owner entry point; the host supplies its actual
    // registry, Model, graphics epoch and rollback pool. No raw-handle RPC.
    bool publishCompletedMaterial(const std::string& project,const std::string& request,
            std::string_view generation,view::AppearanceAssetRegistry& registry,
            const std::string& key,uint64_t expectedVersion,uint64_t expectedModelPublication,
            size_t materialIndex,render::Model& model,gfx::Device& device,
            const render::RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,std::string* error=nullptr) const {
        if(!setBake_||published_||state_!="ready"||active()||inFlight_||matRetirementPending()||setIncomplete()||
           !program_||project.empty()||project_!=project||request!=std::to_string(serial_)){
            if(error)*error="no matching completed texture set";
            return false;
        }
        if(gpuTransferRequested_){if(error)*error="GPU texture sets require native completed GPU publication";return false;}
        return registry.publishTextureGraphMaterial(key,expectedVersion,expectedModelPublication,
            materialIndex,model,device,lease,rollback,*program_,setImages_,generation,error);
    }
    // One-shot adoption of the exact textures accepted by this request.
    // The caller must own a stable live appearance snapshot/model and invoke
    // at its joined frame boundary. No raw GPU handles are exported by RPC.
private:
    template<class Publish>
    bool adoptCompletedGpuMaterial(const std::string& project,const std::string& request,
            gfx::Device& dev,const render::RenderDeviceLifetime::Lease& lease,
            Publish&& publish,std::string* error){
        if(residentRadianceBpp_||!gpuCandidatesReady()||!program_||project.empty()||project_!=project||
           request!=std::to_string(serial_)||!gpuTransferLease_.validFor(dev)||
           !lease.validFor(dev)||lease.generation()!=gpuTransferLease_.generation()||!dev.gpuHealthy()){
            if(error)*error="no matching completed GPU texture request";return false;
        }
        std::array<GpuCopy*,render::texture_graph::gpu::maxTextureSetImages> candidates{};
        size_t count=0;
        for(const auto& [name,node]:setOutputs_){(void)node;if(render::texture_graph::materialSlot(name))++count;}
        if(count!=gpuCandidates_.size()||count>candidates.size()){
            if(error)*error="incomplete GPU texture candidate set";return false;
        }
        for(size_t i=0;i<count;++i)candidates[i]=gpuCandidates_[i].get();
        const bool ok=publish(*program_,std::span<GpuCopy* const>(candidates.data(),count),gpuGeneration_,error);
        if(!ok){
            // An aborted transaction may have consumed some handles into the
            // existing rollback pool. Never retry a partially adopted set.
            discard("failed","GPU material publication rejected");return false;
        }
        gpuCandidates_.clear();published_=gpuPublished_=true;setImages_.clear();pixels_.clear();
        reason_="GPU textures adopted by native material owner";return true;
    }
public:
    bool publishCompletedGpuMaterial(const std::string& project,const std::string& request,
            view::AppearanceAssetRegistry& registry,const std::string& key,
            uint64_t expectedVersion,uint64_t expectedModelPublication,size_t materialIndex,
            render::Model& model,gfx::Device& dev,const render::RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,std::string* error=nullptr){
        if(outputReuseTarget_){if(error)*error="incremental outputs require matching live snapshot publication";return false;}
        return adoptCompletedGpuMaterial(project,request,dev,lease,
            [&](const Program& program,std::span<GpuCopy* const> copies,std::string_view generation,std::string* why){
                return registry.publishGpuTextureGraphMaterial(key,expectedVersion,expectedModelPublication,
                    materialIndex,model,dev,lease,rollback,program,copies,generation,true,why);
            },error);
    }
    // Direct publication into the actual host snapshot, not a temporary
    // registry entry. Host resolves the model at a joined frame boundary.
    bool publishCompletedGpuSnapshot(const std::string& project,const std::string& request,
            view::AppearanceAssetRegistry::Snapshot& live,const view::LiveAppearanceMaterialTarget& target,
            render::Model& model,gfx::Device& dev,const render::RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,std::vector<render::Material>* mirror=nullptr,
            std::string* error=nullptr){
        if(outputReuseTarget_){
            if(!sameTarget(*outputReuseTarget_,target)||!live||live->model!=&model||
               !target.matches(live->modelPublicationGeneration,live->version,live->materials.size())||
               !lease.validFor(dev)||!gpuTransferLease_.validFor(dev)||lease.generation()!=gpuTransferLease_.generation()||
               !dev.gpuHealthy()||!gpuCandidatesReady()||project_!=project||request!=std::to_string(serial_)){
                if(error)*error="incremental output target changed";return false;
            }
            if(!reusedOutputNames_.empty()&&(!lastOutputReceipt_||lastOutputReceipt_->modelMaterialRevision!=model.materialRevision)){
                lastOutputReceipt_.reset();if(error)*error="incremental output model revision changed; regenerate";return false;
            }
            for(const auto& [name,expected]:reusedOutputNames_){
                const auto slot=materialSlot(name);const int index=slot?live->materials[target.material].*slot:-1;
                const auto binding=lastOutputReceipt_->bindings.find(name);
                const auto materialAccess=slot?acquirePublishedGraphImage(model,
                    referenceGraphMaterialImage(live->materials[target.material],slot)):PublishedGraphImageAccess{};
                // The current material's original generation, the receipt and
                // the resident slot must agree. Identical index/name/handle
                // values alone are not proof of the same publication.
                if(binding==lastOutputReceipt_->bindings.end()||index<0||!materialAccess||
                   !binding->second.acquire(size_t(index),materialAccess.pin)||
                   model.images[size_t(index)].name!=expected){
                    lastOutputReceipt_.reset();if(error)*error="incremental output binding changed; regenerate";return false;
                }
            }
            if(outputNoop_){published_=gpuPublished_=true;reason_="unchanged material; no publication mutation";return true;}
        }
        const bool ok=adoptCompletedGpuMaterial(project,request,dev,lease,
            [&](const Program& program,std::span<GpuCopy* const> copies,std::string_view generation,std::string* why){
                return view::AppearanceAssetRegistry::publishGpuTextureGraphSnapshot(live,target,model,dev,lease,
                    rollback,program,copies,generation,true,mirror,why);
            },error);
        if(ok&&pendingOutputReceipt_){
            auto& next=*pendingOutputReceipt_;next.target.version=live->version;next.modelMaterialRevision=model.materialRevision;
            bool valid=true;
            for(auto& [name,binding]:next.bindings){
                const auto slot=materialSlot(name);const int index=slot?live->materials[target.material].*slot:-1;
                const auto reference=slot?referenceGraphMaterialImage(live->materials[target.material],slot):render::GraphImageReference{};
                const auto access=acquirePublishedGraphImage(model,reference);
                if(index<0||!access||model.images[size_t(index)].name!=next.names.at(name)){valid=false;break;}
                binding=reference;
            }
            if(valid)lastOutputReceipt_=std::move(pendingOutputReceipt_);else lastOutputReceipt_.reset();
        }
        return ok;
    }
protected:
    // The editor adapter supplies an explicit asset sink; runtime never needs
    // Workspace or filesystem APIs. Sink is synchronous and must not reenter
    // the owner or retain references. Throw on failure before marking published.
    template<class PublishSet,class PublishImage>
    Json publishBaked(const std::string& scope,const std::string& request,
            PublishSet&& publishSet,PublishImage&& publishImage){
        checkProject(scope);
        if(rawRadiance_||!gpuBcFormat_.empty())throw std::runtime_error("specialized bake requires format-specific publication");
        if(gpuFenceOnly_)throw std::runtime_error("fence-only GPU textures cannot be exported; use validated bake");
        if(!bake_||published_||state_!="ready"||request!=std::to_string(serial_)||inFlight_||matRetirementPending()||setIncomplete()||project_!=scope)
            throw std::runtime_error("no matching completed unpublished texture bake");
        Json r;
        if(setBake_)r=publishSet(sourceGraph_,overrides_,setImages_,setBackends_);
        else{render::Image img;img.width=img.height=size_;img.rgba=pixels_;r=publishImage(output_,img);}
        published_=true;pixels_.clear();setImages_.clear();r.set("backend",Json::string(backend_));r.set("request",Json::string(std::to_string(serial_)));return r;
    }
protected:
    template<class Publish>
    Json publishBcBaked(const std::string& scope,const std::string& request,Publish&& publish){
        checkProject(scope);
        if(gpuBcFormat_.empty()||!bake_||published_||state_!="ready"||request!=std::to_string(serial_)||inFlight_||matRetirementPending()||project_!=scope||
           pixels_.size()!=resultByteCount()||(backend_!="metal"&&backend_!="vulkan"))throw std::runtime_error("No matching completed GPU BC bake");
        auto r=publish(size_,output_,gpuBcFormat_,std::span<const uint8_t>(pixels_));
        published_=true;pixels_.clear();r.set("backend",Json::string(backend_));r.set("request",Json::string(request));return r;
    }
    bool isBcBake()const noexcept{return !gpuBcFormat_.empty();}
    template<class Publish>
    Json publishRadianceBaked(const std::string& scope,const std::string& request,Publish&& publish){
        auto rgba=readAcceptedRadiance(scope,request);
        Json r=publish(size_,std::span<const float>(rgba.data(),rgba.size()));
        published_=true;pixels_.clear();
        r.set("backend",Json::string(backend_));r.set("request",Json::string(request));return r;
    }
public:
    bool publishResidentRadianceColor(const std::string& scope,const std::string& request,
            view::AppearanceAssetRegistry::Snapshot& live,const view::LiveAppearanceMaterialTarget& target,
            render::Model& model,gfx::Device& dev,const RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,bool baseColor,std::string* error=nullptr){
        if(!residentRadianceBpp_||!gpuCandidatesReady()||scope!=project_||request!=std::to_string(serial_)||
           !lease.validFor(dev)||!gpuTransferLease_.validFor(dev)||lease.generation()!=gpuTransferLease_.generation()||gpuCandidates_.size()!=1){
            if(error)*error="no matching completed resident HDR request";return false;
        }
        if(!view::AppearanceAssetRegistry::publishRadianceColorSnapshot(live,target,model,dev,lease,rollback,*gpuCandidates_.front(),gpuGeneration_,baseColor,error)){
            discard("failed","HDR color publication rejected");return false;
        }
        gpuCandidates_.clear();gpuAcceptedTextures_=0;published_=gpuPublished_=true;reason_=baseColor?"linear HDR base color adopted":"linear HDR emissive adopted";return true;
    }
    bool publishResidentRadianceGraph(const std::string& scope,const std::string& request,
            view::AppearanceAssetRegistry::Snapshot& live,const view::LiveAppearanceMaterialTarget& target,
            render::Model& model,gfx::Device& dev,const RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,const render::graph::Program& graph,std::string* error=nullptr){
        if(!residentRadianceBpp_||!gpuCandidatesReady()||scope!=project_||request!=std::to_string(serial_)||
           !lease.validFor(dev)||!gpuTransferLease_.validFor(dev)||lease.generation()!=gpuTransferLease_.generation()||gpuCandidates_.size()!=1){
            if(error)*error="no matching completed resident HDR request";return false;
        }
        if(!view::AppearanceAssetRegistry::publishRadianceGraphSnapshot(live,target,model,dev,lease,rollback,*gpuCandidates_.front(),gpuGeneration_,graph,error)){
            discard("failed","HDR Shader Graph publication rejected");return false;
        }
        gpuCandidates_.clear();gpuAcceptedTextures_=0;published_=gpuPublished_=true;reason_="linear HDR Shader Graph source adopted";return true;
    }
    bool publishResidentRadianceEmissive(const std::string& scope,const std::string& request,
            view::AppearanceAssetRegistry::Snapshot& live,const view::LiveAppearanceMaterialTarget& target,
            render::Model& model,gfx::Device& dev,const RenderDeviceLifetime::Lease& lease,
            render::ModelImageRollbackPool& rollback,std::string* error=nullptr){
        return publishResidentRadianceColor(scope,request,live,target,model,dev,lease,rollback,false,error);
    }
    bool isRadianceBake()const noexcept{return rawRadiance_;}
    // Native-only ownership transfer after the exact covering fence. Caller
    // retains the device lease and destroys the returned texture after use.
    gfx::TextureHandle takeResidentRadiance(gfx::Device& dev,const RenderDeviceLifetime::Lease& lease,
            const std::string& scope,const std::string& request){
        require(residentRadianceBpp_&&gpuCandidatesReady()&&scope==project_&&request==std::to_string(serial_)&&
            lease.validFor(dev)&&gpuTransferLease_.validFor(dev)&&lease.generation()==gpuTransferLease_.generation()&&gpuCandidates_.size()==1&&
            graphGpuTextureCopyComplete(*gpuCandidates_.front(),dev),"no matching completed resident HDR texture");
        const auto texture=gpuCandidates_.front()->image.tex;
        gpuCandidates_.front()->image.tex={};gpuCandidates_.clear();gpuAcceptedTextures_=0;
        published_=gpuPublished_=true;return texture;
    }
    // Copy only accepted GPU bytes, never the CPU reference. Native caller
    // must use the owner's thread and exact request/scope identity.
    std::vector<float> readAcceptedRadiance(const std::string& scope,const std::string& request)const{
        if(!rawRadiance_||!bake_||published_||state_!="ready"||request!=std::to_string(serial_)||inFlight_||matRetirementPending()||project_!=scope||pixels_.size()!=resultByteCount()||(backend_!="metal"&&backend_!="vulkan"))
            throw std::runtime_error("no matching accepted HDR GPU bake");
        std::vector<float> rgba(pixels_.size()/sizeof(float));
        std::memcpy(rgba.data(),pixels_.data(),pixels_.size());return rgba;
    }
    // Explicit CPU-staged upload from accepted GPU readback, NOT zero-copy.
    // Returned texture is caller-owned; no adoption into Model material slots.
    gfx::TextureHandle uploadAcceptedRadiance(gfx::Device& dev,const RenderDeviceLifetime::Lease& lease,
            const std::string& scope,const std::string& request,gfx::PixelFormat format){
        require(lease.validFor(dev)&&dev.gpuHealthy(),"HDR upload requires live device lease");
        require((format==gfx::PixelFormat::RGBA16F||format==gfx::PixelFormat::RGBA32F)&&dev.supports(format),"unsupported HDR upload format");
        const auto rgba=readAcceptedRadiance(scope,request);
        gfx::TextureDesc desc;desc.width=desc.height=size_;desc.format=format;desc.filter=gfx::Filter::Linear;
        std::vector<uint16_t> half;
        if(format==gfx::PixelFormat::RGBA16F){half.reserve(rgba.size());for(float v:rgba)half.push_back(cameraFloatToHalf(v));desc.data=half.data();}
        else desc.data=rgba.data();
        auto texture=dev.createTexture(desc);if(!texture.valid())throw std::runtime_error("HDR texture upload rejected");return texture;
    }
    // Native tools stop scheduling empty frames once no work can advance.
    bool needsFrame() const {
        return requestBusy() || (project_.empty() && ownsResources()) ||
            (!pendingRequests_.pending().empty() && queueTicket_.empty() &&
             !(state_=="ready"&&!published_));
    }
    // Called at owner frame boundary, no active encoder. Read callback
    // owns only its bytes and is delivered on the owner thread.
    void tick(gfx::Device& dev,const std::string& project,graph_gpu_profile::Capture* profile=nullptr){
        checkProject(project);
        promoteQueue(dev,project);
        if(lastOutputReceipt_&&(!dev.gpuHealthy()||!gpuTransferLease_.validFor(dev)||
           lastOutputReceipt_->epoch!=gpuTransferLease_.generation()))lastOutputReceipt_.reset();
        // Request-wide monotonic deadline, evaluated at owner frame boundaries.
        if(active()&&Clock::now()>=deadline_)discard("failed","GPU texture request timed out");
        if((gpuTransferRequested_||matIncremental_)&&!gpuTransferLease_.validFor(dev)){
            abandon();
            if(!published_&&state_!="cancelled"&&state_!="failed")discard("failed","GPU texture device generation expired");
            return;
        }
        if(matCacheDevice_&&matCacheDevice_!=&dev){
            abandon();
            if(state_=="pending")fallback("materialized device replaced");
        }
        if(ownsResources()&&!dev.gpuHealthy()){
            abandon();
            if((gpuTransferRequested_||matIncremental_)&&!published_)discard("failed","GPU texture device unhealthy");
            else if(state_=="pending")fallback("GPU device unhealthy");
        }
        if(gpuFenceOnly_&&inFlight_&&!textureRead_&&!read_&&state_=="pending"){
            if(!fence_||dev.gpuCompletedFence()<fence_)return;
            inFlight_=false;fence_=0;
            if(gpuCandidates_.empty()||!render::texture_graph::graphGpuTextureCopyComplete(*gpuCandidates_.back(),dev))
                fallback("GPU texture copy fence or ownership invalid");
            else{++gpuAcceptedTextures_;state_="ready";backend_=submittedBackend_;reason_="GPU copy fence complete; numerical parity not checked";}
        }else if(textureRead_){
            // A callback may be delivered before the full frame fence.
            if(!textureRead_->done||!fence_||dev.gpuCompletedFence()<fence_)return;
            auto read=std::move(textureRead_);inFlight_=false;fence_=0;
            if(state_=="pending"){
                auto& image=read->result;
                if(image.width!=size_||image.height!=size_||image.format!=gfx::PixelFormat::RGBA8||
                   image.pixels.size()!=size_t(size_)*size_*4u)fallback("invalid copied GPU texture bytes");
                else{
                    pixels_=std::move(image.pixels);received_=pixels_.size();finish();
                    if(state_=="ready"&&backend_==submittedBackend_)++gpuAcceptedTextures_;
                }
            }
        }else if(read_&&read_->done&&(!gpuTransferRequested_||(fence_&&dev.gpuCompletedFence()>=fence_))){
            auto read=std::move(read_);inFlight_=false;fence_=0;
            if(state_=="pending"){
                if(read->offset!=received_||read->bytes.size()!=read->expected||received_>pixels_.size()||read->expected>pixels_.size()-received_){fallback("invalid GPU readback block");if(!matSources_)release(dev);}
                else {
                    std::copy(read->bytes.begin(),read->bytes.end(),pixels_.begin()+received_);received_+=read->expected;++blocks_;
                    if(received_==pixels_.size())finish();
                    else if(!queueRange(dev)){fallback("GPU readback block rejected");if(!matSources_)release(dev);}
                }
            }else if(!matSources_)release(dev);
        }else if(inFlight_&&!read_&&fence_&&dev.gpuCompletedFence()>=fence_&&dev.gpuHealthy())release(dev);
        if(matRetirementPending()&&!retireMaterialized(dev))return;
        if(!matSources_&&!inFlight_&&gpuCleanupPending()&&!clearGpuCandidates(dev))return;
        if(!matSources_&&!inFlight_&&(project_.empty()||state_=="cancelled"||state_=="failed"||
            (matCacheDevice_&&matCacheProject_!=project_)||matFailed_||(queued_&&!matRequested_)))clearMatIdle(dev);
        if(project_.empty()&&!inFlight_&&ownsResources())release(dev);
        if(setBake_&&state_=="failed"){setImages_.clear();setBackends_.clear();}
        if(setPending()&&state_=="ready"&&!inFlight_){advanceSet();if(!setPending()&&matSources_)retireMaterialized(dev);return;}
        if(!queued_)return;
        queued_=false;
        const bool metal=dev.info().backend==gfx::Backend::Metal,vulkan=dev.info().backend==gfx::Backend::Vulkan;
        if((!metal&&!vulkan)||!dev.supportsCompute()||!dev.gpuHealthy()){fallback("Metal/Vulkan compute unavailable");return;}
        if(matRequested_){
            if(matFailed_)fallback("materialized request previously failed; CPU fallback");
            else submitMaterialized(dev,metal,profile);
            return;
        }
        auto plan=render::texture_graph::gpu::plan(*program_,target_,size_,setBake_);
        if(plan.first.msl.empty()){fallback(plan.first.reason);return;}
        scratchBytes_=plan.scratchBytes;submittedBackend_=metal?"metal":"vulkan";
        const auto first=metal?plan.first.msl:plan.first.glsl;
        const auto second=metal?plan.second.msl:plan.second.glsl;
        const size_t bytes=size_t(size_)*size_*4;
        // Cache only completed, parity-accepted plans; buffers stay single-owner.
        PipelineKey key{submittedBackend_,first,second};
        reused_=activePlanAccepted_&&capacity_==bytes&&key==activeKey_&&buffer_.valid()&&compute_.valid()&&
            (!plan.twoPass||(scratch_.valid()&&secondCompute_.valid()));
        if(!reused_){
            // On a completed plan boundary, same-sized storage is reusable
            // even when the next output requires different shader source.
            const bool keepBuffers=capacity_==bytes&&buffer_.valid();
            auto cached=idlePipelines_.take(key);
            if(activePlanAccepted_&&compute_.valid())
                idlePipelines_.put({std::move(activeKey_),compute_,secondCompute_},
                    [&](auto& e){destroyPair(dev,e.first,e.second);});
            else destroyPair(dev,compute_,secondCompute_);
            compute_={};secondCompute_={};activeKey_={};activePlanAccepted_=false;
            if(!keepBuffers){sharedScratch_.invalidate();if(buffer_.valid())dev.destroyBuffer(buffer_);buffer_={};if(scratch_.valid())dev.destroyBuffer(scratch_);scratch_={};capacity_=0;}
            reusedBuffers_=keepBuffers;
            fence_=dev.gpuSubmissionFence();inFlight_=true;
            auto createPipeline=[&](const Source& source){return dev.createCompute({metal?source.msl.c_str():nullptr,vulkan?source.glsl.c_str():nullptr,"TextureGraph compute"});};
            if(cached){
                compute_=cached->first;secondCompute_=cached->second;cacheHit_=true;
                if(cacheHits_!=~uint64_t{0})++cacheHits_;
            }else{
                compute_=createPipeline(plan.first);
                if(plan.twoPass)secondCompute_=createPipeline(plan.second);
            }
            gfx::BufferDesc desc;desc.type=gfx::BufferType::Storage;desc.usage=gfx::Usage::Immutable;desc.size=bytes;desc.label="TextureGraph output";
            if(!buffer_.valid())buffer_=dev.createBuffer(desc);
            if(plan.twoPass&&!scratch_.valid()){sharedScratch_.invalidate();desc.label="TextureGraph height scratch";scratch_=dev.createBuffer(desc);}
            if(!compute_.valid()||!buffer_.valid()||(plan.twoPass&&(!secondCompute_.valid()||!scratch_.valid()))){if(!ownsActiveResources())inFlight_=false;fallback("GPU plan allocation rejected");return;}
            capacity_=bytes;activeKey_=std::move(key);
        }
        activePlanAccepted_=false;
        fence_=dev.gpuSubmissionFence();inFlight_=true;
        auto dispatch=[&](gfx::ComputeHandle pipeline,gfx::BufferHandle out,gfx::BufferHandle in){
            if(!dev.beginCompute(pipeline))return false;
            dev.setComputeBuffer(0,out);if(in.valid())dev.setComputeBuffer(1,in);
            const bool encoded=dev.dispatchChecked(uint32_t(bytes/4));dev.endCompute();
            if(!encoded||(metal&&!dev.computeDispatchSucceeded()))return false;
            ++passes_;return true;
        };
        // Scratch is request-local and may survive intervening pointwise outputs.
        // Only an accepted producer with the same scalar node, size and backend
        // can skip the first pass. Every consumer still receives CPU parity.
        reusedScratch_=false;
        if(setBake_&&plan.twoPass){
            const auto& node=program_->nodes[target_];
            const auto scalarTarget=std::string(node.info->id)=="normal"?node.inputs[0]:target_;
            reusedScratch_=sharedScratch_.begin({serial_,scalarTarget,size_,vulkan});
        }else if(plan.twoPass)sharedScratch_.invalidate();
        using namespace render::texture_graph::gpu;
        PassSchedule schedule;
        schedule.slotBytes={bytes};
        if(plan.twoPass||scratch_.valid())schedule.slotBytes.push_back(bytes);
        if(plan.twoPass){
            if(reusedScratch_)schedule.externalReady={1};
            else schedule.passes.push_back({0,1,{}});
            schedule.passes.push_back({1,0,{1}});
        }else schedule.passes.push_back({0,0,{}});
        plannedPasses_=schedule.passes.size();
        plannedSlotBytes_=bytes*schedule.slotBytes.size();
        std::optional<graph_gpu_profile::Scope> dispatchScope;
        beginProfileScope(dispatchScope,dev,profile,"texture-graph-fused-dispatch",serial_,output_.c_str());
        const auto encoded=encodePassSchedule(schedule,8u*1024u*1024u,[&](const ScheduledPass& pass){
            const auto pipeline=pass.pipeline==0?compute_:secondCompute_;
            const auto output=pass.output==0?buffer_:scratch_;
            const auto input=pass.inputs.empty()?gfx::BufferHandle{}:
                (pass.inputs.front()==0?buffer_:scratch_);
            return dispatch(pipeline,output,input);
        });
        if(!encoded.complete){fallback("GPU pass schedule or dispatch rejected");return;}
        if(dispatchScope)dispatchScope->finish();
        pixels_.assign(bytes,0);state_="pending";
        if(!queueRange(dev))fallback("GPU readback request rejected");
    }
    void shutdownAfterIdle(gfx::Device& dev){lastOutputReceipt_.reset();pendingOutputReceipt_.reset();clearQueue();discard("cancelled","owner shutdown");if(dev.gpuHealthy())release(dev,true);else abandon();}
};
} // namespace aiverse::render::texture_graph
