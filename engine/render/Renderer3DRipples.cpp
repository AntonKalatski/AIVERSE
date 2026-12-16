#include "Renderer3D.h"
#include "Renderer3DDrawUniforms.h"
#include "Shaders.h"
#include "NereidWaterReflectionPolicy.h"
#include "NereidRangeBatch.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace aiverse::render {

using renderer3d_detail::DrawUniforms;

namespace {
struct CompactRippleDrawUniforms {
    float model[16],color[4],params[4],range[4];
    float waterWind[4],waterHydraulics[4],waterRapidColor[4],waterFlowRect[4];
};
static_assert(sizeof(DrawUniforms)==NereidRippleAtlas::legacyUniformBytes);
static_assert(sizeof(CompactRippleDrawUniforms)==NereidRippleAtlas::compactUniformBytes);
} // namespace

void Renderer3D::retireRippleAtlas(){
    rippleAtlasBinding_=false;
    rippleAtlasTexture_={};rippleCullMask_={};rippleAtlasRanges_.clear();
    rippleSelectionTexture_={};rippleSelectionSource_={};rippleSelectionRows_.clear();
}
void Renderer3D::destroyRippleAtlasPoolAfterIdle(){
    retireRippleAtlas();
    for(auto& texture:rippleAtlasPool_){
        if(texture.valid())dev_->destroyTexture(texture);
        texture={};
    }
    rippleAtlasPoolStates_={};
    for(auto& slot:rippleCullSlots_){
        if(slot.rows.valid())dev_->destroyBuffer(slot.rows);
        if(slot.mask.valid())dev_->destroyTexture(slot.mask);
        slot={};
    }
    if(rippleGpuCullKernel_.valid())dev_->destroyCompute(rippleGpuCullKernel_);
    rippleGpuCullKernel_={};rippleGpuCullRequested_=rippleGpuCullShader_=false;
    for(auto& slot:rippleSelectionSlots_){
        if(slot.events.valid())dev_->destroyBuffer(slot.events);
        if(slot.rows.valid())dev_->destroyBuffer(slot.rows);
        if(slot.source.valid())dev_->destroyTexture(slot.source);
        if(slot.selected.valid())dev_->destroyTexture(slot.selected);
        slot={};
    }
    if(rippleSelectionKernel_.valid())dev_->destroyCompute(rippleSelectionKernel_);
    rippleSelectionKernel_={};rippleSelectionRequested_=rippleSelectionShader_=false;
    rippleSchedulerMode_=RippleSchedulerMode::Auto;rippleSchedulerAccepted_=false;rippleSchedulerLoad_={};
    for(const auto& pending:rippleFeedbackPending_)dev_->gpuScopeTimingRouter().cancel(pending.tag);
    rippleFeedbackPending_.clear();rippleFeedback_.clear();rippleFeedbackEnabled_=false;
}
void Renderer3D::materializeDeferredRipplePacket(DrawItem& item){
    if(!item.rippleSelection.deferred)return;
    const auto packet=resolveDeferredRipplePacket(item.rippleSelection);
    for(size_t i=0;i<16;++i){
        const auto& r=packet.rings[i];const auto& s=packet.shapes[i];
        item.waterRipples[i]={r[0],r[1],r[2],r[3]};
        item.waterWakeShapes[i]={s[0],s[1],s[2],s[3]};
    }
    item.rippleSelection.deferred=false;
    ++rippleAtlasStats_.cpuFallbackPackets;
}
void Renderer3D::materializeDeferredRipplePackets(bool preserveGpuRows){
    for(size_t i=0;i<items_.size();++i){
        if(!items_[i].rippleSelection.deferred)continue;
        if(preserveGpuRows&&rippleSelectionTexture_.valid()&&i<rippleSelectionRows_.size()&&rippleSelectionRows_[i]){
            ++rippleAtlasStats_.cpuDeferredPackets;
            continue;
        }
        materializeDeferredRipplePacket(items_[i]);
    }
}
void Renderer3D::pollRippleFeedback(){
    if(!rippleFeedbackEnabled_)return;
    rippleFeedback_.advance();
    auto& router=dev_->gpuScopeTimingRouter();router.poll(*dev_);
    for(size_t i=0;i<rippleFeedbackPending_.size();){
        const auto p=rippleFeedbackPending_[i];
        const auto sample=router.take(p.tag);
        if(sample){
            if(sample->valid&&RippleFeedbackHistory::validMs(sample->milliseconds))
                rippleFeedback_.record(p.key,true,p.cpuEncodeMs+sample->milliseconds,p.epoch);
        }else if(rippleFeedback_.epoch()-p.epoch<=240){++i;continue;}
        else router.cancel(p.tag);
        rippleFeedbackPending_.erase(rippleFeedbackPending_.begin()+i);
    }
}
bool Renderer3D::prepareNereidDualReflectionPipeline(gfx::PixelFormat format){
    // Needed this frame only during a dual transition; prepared (not used) as soon as a tagged water
    // surface has been reflected, so the asynchronous Metal HDR variant is ready when one starts.
    const bool wanted=waterGovernorBudget_.reflectionSecondaryDivisor!=0;
    nereidDualReflectionWarm_=false;
    if((!wanted&&!nereidTaggedReflectionSeen_)||!dev_->gpuHealthy()||
       dev_->info().backend!=gfx::Backend::Metal||dev_->maxFragmentTextureSlots()<8||
       rippleAtlasRequested_||drawCallDebug_||studioDebugMode_!=0||std::getenv("AIVERSE_NEREID_DIAGNOSTIC"))return false;
    if(!nereidDualReflectionAttempted_){
        nereidDualReflectionAttempted_=true;
        const std::string prefix="#define AIVERSE_NEREID_DUAL_REFLECTION 1\n";
        const std::string fs=prefix+shaders::kLitFS,msl=prefix+shaders::kLitMSL;
        gfx::ShaderDesc desc;desc.glslVertex=shaders::kLitVS;desc.glslFragment=fs.c_str();desc.msl=msl.c_str();
        desc.uniformSlots=3;desc.textureSlots=8;desc.requireLinkedProgram=true;desc.label="NEREID dual fresh reflection";
        nereidDualReflectionShader_=dev_->createShader(desc);
        if(nereidDualReflectionShader_.valid()){
            gfx::PipelineDesc mp;mp.shader=nereidDualReflectionShader_;
            mp.attrs[0]={0,gfx::VertexFormat::Float3,0};mp.attrs[1]={1,gfx::VertexFormat::Float3,12};
            mp.attrs[2]={2,gfx::VertexFormat::UByte4N,24};mp.attrCount=3;mp.stride=sizeof(MeshVertex);
            mp.indexType=gfx::IndexType::UInt32;mp.blend=gfx::BlendMode::Alpha;mp.depthWrite=false;
            nereidDualReflectionPipe_=dev_->createPipeline(mp);
            if(!nereidDualReflectionPipe_.valid()){dev_->destroyShader(nereidDualReflectionShader_);nereidDualReflectionShader_={};}
        }
    }
    nereidDualReflectionWarm_=nereidDualReflectionPipe_.valid()&&
        dev_->warmPipelineColorStatus(nereidDualReflectionPipe_,format)==gfx::Device::PipelineColorWarmStatus::Ready;
    return wanted&&nereidDualReflectionWarm_;
}
void Renderer3D::resolveNereidMobilePrograms(gfx::PixelFormat format){
    if(!nereidMobilePending_&&!nereidLitePending_)return;
    using S=gfx::Device::PipelineColorWarmStatus;
    const auto dropLite=[&]{
        if(mobileLitePipe_.valid())dev_->destroyPipeline(mobileLitePipe_);
        if(mobileLiteShader_.valid())dev_->destroyShader(mobileLiteShader_);
        mobileLitePipe_={};mobileLiteShader_={};nereidLitePending_=false;
    };
    if(nereidMobilePending_){
        const S status=dev_->warmPipelineColorStatus(mobileBlendPipe_,format);
        if(status==S::Pending)return; // draws of a pending program are skipped; the lite check waits too
        nereidMobilePending_=false;
        if(status==S::Failed){
            // Same order as the eager selection: drop the LOD experiments first, then the mobile program.
            dev_->destroyPipeline(mobileBlendPipe_);dev_->destroyShader(mobileBlendShader_);
            mobileBlendPipe_={};mobileBlendShader_={};
            dropLite();
            if(mobileWaveLod_||mobileOpticsLod_){
                std::fprintf(stderr,"[nereid] wave/optics LOD program failed to build; using full waves and optics\n");
                mobileWaveLod_=mobileOpticsLod_=false;
                const std::string fs=std::string("#define AIVERSE_MOBILE_SINGLE_COMPARE 1\n")+nereidMobileBaseShader_.glslFragment;
                auto desc=nereidMobileBaseShader_;desc.glslFragment=fs.c_str();
                desc.requireLinkedProgram=true; // failure path only: one blocking build
                mobileBlendShader_=dev_->createShader(desc);
                if(mobileBlendShader_.valid()){
                    auto mp=nereidMobilePipeDesc_;mp.shader=mobileBlendShader_;
                    mobileBlendPipe_=dev_->createPipeline(mp);
                    if(!mobileBlendPipe_.valid()){dev_->destroyShader(mobileBlendShader_);mobileBlendShader_={};}
                }
            }
            if(!mobileBlendPipe_.valid())
                std::fprintf(stderr,"[nereid] mobile water program failed to build; using the ordinary blend pipeline\n");
            return;
        }
    }
    if(nereidLitePending_){
        const S status=dev_->warmPipelineColorStatus(mobileLitePipe_,format);
        if(status==S::Pending)return;
        nereidLitePending_=false;
        if(status==S::Failed){
            std::fprintf(stderr,"[nereid] mobile lite program failed to build; using the mobile program\n");
            dropLite();
        }
    }
}

void Renderer3D::prepareRippleAtlas(gfx::PixelFormat targetFormat){
    retireRippleAtlas();
    rippleAtlasStats_={};rippleAtlasStats_.requested=rippleAtlasRequested_;
    rippleAtlasStats_.gpuCullRequested=rippleGpuCullRequested_;
    rippleAtlasStats_.gpuCullFallback=rippleGpuCullRequested_;
    rippleAtlasStats_.gpuSelectionRequested=rippleSelectionRequested_;
    rippleAtlasStats_.gpuSelectionFallback=rippleSelectionRequested_;
    rippleAtlasStats_.schedulerMode=rippleSchedulerMode_;
    rippleAtlasStats_.schedulerLoad=rippleSchedulerLoad_;
    pollRippleFeedback();
    rippleAtlasStats_.feedbackEnabled=rippleFeedbackEnabled_;
    rippleAtlasStats_.feedbackPending=uint32_t(rippleFeedbackPending_.size());
    RippleSchedulerInput initial{};
    initial.mode=rippleSchedulerMode_;initial.accepted=rippleSchedulerAccepted_;
    initial.available=false;initial.load=rippleSchedulerLoad_;
    rippleAtlasStats_.scheduler=chooseRippleScheduler(initial);
    for(auto texture:rippleAtlasPool_)if(texture.valid())
        rippleAtlasStats_.residentBytes+=uint64_t(NereidRippleAtlas::width)*NereidRippleAtlas::maxRows*sizeof(NereidRippleTexel);
    if(!rippleAtlasRequested_){materializeDeferredRipplePackets(false);return;}
    if(!rippleAtlasPipe_.valid()||!mobileSingleCompare()||drawCallDebug_||studioDebugMode_!=0||
       items_.size()>NereidRippleAtlas::maxDrawItems||
       (targetFormat!=gfx::PixelFormat::RGBA8&&targetFormat!=gfx::PixelFormat::RGBA16F)){
        rippleAtlasStats_.fallback=true;materializeDeferredRipplePackets(false);return;
    }
    if(dev_->warmPipelineColorStatus(rippleAtlasPipe_,targetFormat)!=gfx::Device::PipelineColorWarmStatus::Ready){
        rippleAtlasStats_.fallback=true;materializeDeferredRipplePackets(false);return;
    }
    // Compute first, then construct only CPU packets not admitted by it.
    if(rippleSelectionShader_)prepareRippleGpuSelection();
    materializeDeferredRipplePackets(true);
    const auto fallback=[&](){
        materializeDeferredRipplePackets(false);
        retireRippleAtlas();
        rippleAtlasStats_.cpuDeferredPackets=0;
        rippleAtlasStats_.gpuSelectionFallback=rippleSelectionRequested_;
        if(rippleAtlasStats_.scheduler.gpu){
            rippleAtlasStats_.scheduler.gpu=false;
            rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::DispatchFailed;
        }
        rippleAtlasStats_.fallback=true;
    };
    NereidRippleAtlas atlas;
    rippleAtlasRanges_.resize(items_.size());
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];
        if(it.color.w>=.99f||!(it.flags&kDrawWaterSurface)||!it.waterFlow.validForReplay())continue;
        if(rippleSelectionTexture_.valid()&&i<rippleSelectionRows_.size()&&rippleSelectionRows_[i])continue;
        if(!atlas.append(it.waterRipples,it.waterWakeShapes,rippleAtlasRanges_[i])){
            fallback();return;
        }
    }
    if(!atlas.eventCount()){
        if(rippleSelectionTexture_.valid()){
            // GPU-only views do not allocate/upload a redundant CPU atlas.
            rippleAtlasTexture_=white_;
            rippleAtlasStats_.prepared=true;
        }else rippleAtlasRanges_.clear();
        return;
    }
    const auto submission=dev_->gpuSubmissionFence();
    const auto completed=dev_->gpuCompletedFence();
    const auto& pixels=atlas.texels();
    const auto chosen=selectRippleAtlasSlot(rippleAtlasPoolStates_,pixels,submission,completed);
    if(!dev_->gpuHealthy()||chosen.slot>=rippleAtlasPool_.size()){
        ++rippleAtlasStats_.poolBusy;fallback();return;
    }
    auto& slot=rippleAtlasPoolStates_[chosen.slot];
    auto& texture=rippleAtlasPool_[chosen.slot];
    if(chosen.unchanged){
        // Read-only sharing is safe even if a different camera in the
        // current frame already sampled this exact immutable payload.
        slot.fence=std::max(slot.fence,submission);
        ++rippleAtlasStats_.unchangedHits;
    }else{
        if(!texture.valid()){
            gfx::TextureDesc td{};td.width=int(NereidRippleAtlas::width);
            td.height=int(NereidRippleAtlas::maxRows);
            td.format=gfx::PixelFormat::RGBA32F;td.filter=gfx::Filter::Nearest;
            td.label="NEREID persistent ripple atlas slot";
            texture=dev_->createTexture(td);
            if(!texture.valid()){fallback();return;}
            slot.allocated=true;slot.valid=false;
            ++rippleAtlasStats_.allocations;
            rippleAtlasStats_.residentBytes+=uint64_t(td.width)*td.height*sizeof(NereidRippleTexel);
        }else ++rippleAtlasStats_.reuses;
        const auto spans=rippleAtlasDirtySpans(slot,pixels);
        // Claim the submission BEFORE the first write. On a partial failure
        // never publish the slot, never reuse until completion, and force a
        // full upload of the next active prefix.
        slot.fence=submission;slot.valid=false;
        for(const auto& span:spans){
            gfx::TextureUploadDesc upload{};
            upload.x=int(span.x);upload.y=int(span.y);upload.width=int(span.width);upload.height=1;
            upload.rowPitchBytes=int(span.width*sizeof(NereidRippleTexel));
            upload.data=pixels.data()+size_t(span.y)*NereidRippleAtlas::width+span.x;
            if(!dev_->updateTextureRegion(texture,upload)){
                ++rippleAtlasStats_.uploadFailures;fallback();return;
            }
            ++rippleAtlasStats_.uploadRegions;
            rippleAtlasStats_.textureBytes+=uint64_t(upload.rowPitchBytes);
        }
        slot.shadow=pixels;slot.valid=true;
    }
    rippleAtlasTexture_=texture;
    rippleAtlasStats_.prepared=true;rippleAtlasStats_.events=atlas.eventCount();
    rippleAtlasStats_.uniquePackets=atlas.uniquePackets();
    if(!rippleSelectionShader_)prepareRippleGpuCull(atlas.eventCount());
}
void Renderer3D::prepareRippleGpuSelection(){
    if(!rippleSelectionShader_||!dev_->gpuHealthy()||items_.empty()||items_.size()>kRippleSelectionMaxDraws)return;
    const auto submission=dev_->gpuSubmissionFence(),completed=dev_->gpuCompletedFence();
    if(!submission||completed>=submission)return;
    std::shared_ptr<const NereidRippleSelectionSource> source;
    std::vector<NereidRippleSelectionRow> rows(items_.size());
    std::vector<uint8_t> admitted(items_.size());
    uint32_t selectedRows=0,totalBudget=0,deferredRows=0;
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];const auto& query=it.rippleSelection;
        if(it.color.w>=.99f||!(it.flags&kDrawWaterSurface)||!it.waterFlow.validForReplay()||!query.valid())continue;
        if(!source){if(!validRippleSelectionSource(*query.source))continue;source=query.source;}
        if(source!=query.source)continue; // a second scene source stays on CPU atlas
        rows[i]=query.row;admitted[i]=1;++selectedRows;
        totalBudget+=query.row.bodyBudget[2];deferredRows+=query.deferred;
    }
    RippleSelectionSlot* slot=nullptr;
    for(auto& s:rippleSelectionSlots_)if(!s.fence||(completed&&s.fence<=completed)){slot=&s;break;}
    // Count exact material-group queries, not repeated sectors. This is
    // an estimate of useful CPU work avoided, not a timing measurement.
    std::set<std::tuple<std::array<double,4>,std::array<uint32_t,4>>> unique;
    for(size_t i=0;i<items_.size();++i)if(admitted[i]){
        const auto& q=items_[i].rippleSelection;
        unique.emplace(q.exactBounds,q.row.bodyBudget);
    }
    RippleSchedulerInput workload{};
    workload.mode=rippleSchedulerMode_;workload.accepted=rippleSchedulerAccepted_;
    workload.available=true;workload.slotAvailable=slot!=nullptr;
    workload.events=source?uint32_t(source->events.size()):0;
    workload.uniqueQueries=uint32_t(unique.size());workload.eligibleRows=selectedRows;
    workload.dispatchRows=uint32_t(rows.size());workload.load=rippleSchedulerLoad_;
    const auto baseline=chooseRippleScheduler(workload);
    const RippleFeedbackKey feedbackKey{workload.events,workload.uniqueQueries,selectedRows,workload.dispatchRows,totalBudget};
    // Only compare like-for-like: all selected rows must be deferred, so
    // a CPU probe measures the same work that GPU selection replaces.
    const bool feedbackEligible=rippleFeedbackEnabled_&&selectedRows&&deferredRows==selectedRows&&
        (rippleSchedulerMode_==RippleSchedulerMode::Adaptive||rippleSchedulerMode_==RippleSchedulerMode::Auto);
    const auto feedbackChoice=rippleFeedback_.choose(feedbackKey,baseline,feedbackEligible);
    const auto decision=feedbackChoice.decision;
    rippleAtlasStats_.scheduler=decision;
    rippleAtlasStats_.feedbackCpuSamples=feedbackChoice.cpuSamples;
    rippleAtlasStats_.feedbackGpuSamples=feedbackChoice.gpuSamples;
    rippleAtlasStats_.feedbackCpuMs=feedbackChoice.cpuMs;
    rippleAtlasStats_.feedbackGpuCostMs=feedbackChoice.gpuCostMs;
    rippleAtlasStats_.schedulerUniqueQueries=workload.uniqueQueries;
    rippleAtlasStats_.schedulerEligibleRows=selectedRows;
    rippleAtlasStats_.schedulerDispatchRows=workload.dispatchRows;
    if(!decision.gpu||!source||!slot){
        if(feedbackEligible&&baseline.gpu){
            const auto start=std::chrono::steady_clock::now();
            for(size_t i=0;i<items_.size();++i)if(admitted[i])materializeDeferredRipplePacket(items_[i]);
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            rippleFeedback_.record(feedbackKey,false,ms,rippleFeedback_.epoch());
        }
        return;
    }
    // If any subsequent allocation/encode is refused, preserve its reason.
    rippleAtlasStats_.scheduler.gpu=false;
    rippleAtlasStats_.scheduler.reason=RippleSchedulerReason::DispatchFailed;
    auto allocBuffer=[&](gfx::BufferHandle& buffer,size_t size,const char* label){
        if(buffer.valid())return true;
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Dynamic;bd.size=size;bd.label=label;
        buffer=dev_->createBuffer(bd);return buffer.valid();
    };
    if(!allocBuffer(slot->events,kRippleSelectionMaxEvents*sizeof(NereidRippleSelectionEvent),"NEREID complete source events")||
       !allocBuffer(slot->rows,kRippleSelectionMaxDraws*sizeof(NereidRippleSelectionRow),"NEREID selection queries"))return;
    if(!slot->source.valid()){
        gfx::TextureDesc td{};td.width=256;td.height=2;td.format=gfx::PixelFormat::RGBA32F;
        td.filter=gfx::Filter::Nearest;td.label="NEREID source event data";slot->source=dev_->createTexture(td);
        if(!slot->source.valid())return;
    }
    if(!slot->selected.valid()){
        gfx::TextureDesc td{};td.width=kRippleSelectionWidth;td.height=kRippleSelectionRows;
        td.format=gfx::PixelFormat::RGBA16F;td.filter=gfx::Filter::Nearest;td.storage=true;td.renderTarget=true;
        td.label="NEREID GPU Top-K indices";slot->selected=dev_->createTexture(td);
        if(!slot->selected.valid())return;
    }
    slot->fence=submission;
    const auto eventBytes=source->events.size()*sizeof(NereidRippleSelectionEvent),rowBytes=rows.size()*sizeof(rows[0]);
    const auto encodeStart=std::chrono::steady_clock::now();
    // Scope includes uploads and compute, not just command submission.
    // RAII closes on every error path. Unsupported/overlapping timing
    // requests return zero and must not generate a fabricated sample.
    struct FeedbackScope {
        gfx::Device& d;uint64_t tag=0;
        ~FeedbackScope(){if(tag){d.endGpuScope();d.gpuScopeTimingRouter().cancel(tag);}}
        uint64_t finish(){if(tag)d.endGpuScope();const auto out=tag;tag=0;return out;}
    } timing{*dev_,0};
    if(feedbackEligible&&baseline.gpu&&rippleFeedbackPending_.size()<8)
        timing.tag=dev_->gpuScopeTimingRouter().begin(*dev_);
    if(!dev_->updateStorageBufferChecked(slot->events,source->events.data(),eventBytes)||
       !dev_->updateStorageBufferChecked(slot->rows,rows.data(),rowBytes))return;
    std::array<NereidRippleTexel,512> texels{};
    for(size_t i=0;i<source->events.size();++i){texels[i*2]=source->events[i].ring;texels[i*2+1]=source->events[i].shape;}
    gfx::TextureUploadDesc upload{};upload.width=256;upload.height=2;upload.rowPitchBytes=256*sizeof(NereidRippleTexel);upload.data=texels.data();
    if(!dev_->updateTextureRegion(slot->source,upload))return;
    rippleAtlasStats_.gpuSelectionUploadBytes=eventBytes+rowBytes+sizeof(texels);
    if(!dispatchNereidRippleSelection(*dev_,rippleSelectionKernel_,slot->events,slot->rows,slot->selected,
            uint32_t(rows.size()),uint32_t(source->events.size())))return;
    const auto timingTag=timing.finish();
    if(timingTag){
        const double encodeMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-encodeStart).count();
        rippleFeedbackPending_.push_back({timingTag,rippleFeedback_.epoch(),feedbackKey,encodeMs});
        rippleAtlasStats_.feedbackPending=uint32_t(rippleFeedbackPending_.size());
    }
    rippleSelectionTexture_=slot->selected;rippleSelectionSource_=slot->source;rippleSelectionRows_=std::move(admitted);
    rippleAtlasStats_.gpuSelectionEncoded=true;rippleAtlasStats_.gpuSelectionFallback=false;
    rippleAtlasStats_.scheduler=decision;
    rippleAtlasStats_.gpuSelectionRows=selectedRows;rippleAtlasStats_.gpuSelectionEvents=uint32_t(source->events.size());
}
void Renderer3D::prepareRippleGpuCull(uint32_t eventCount){
    if(!rippleGpuCullRequested_)return;
    // The widened optics Gaussian needs a separate conservative support bound.
    // Unknown/cascade/non-translation bounds never enter the culling path.
    if(!rippleGpuCullShader_||mobileOpticsLod_||!dev_->gpuHealthy())return;
    const auto submission=dev_->gpuSubmissionFence(),completed=dev_->gpuCompletedFence();
    if(!submission||completed>=submission||items_.empty()||items_.size()>kRippleCullMaxDraws)return;
    std::vector<NereidRippleCullRow> rows(items_.size());
    uint32_t certified=0;
    for(size_t i=0;i<items_.size();++i){
        const auto& it=items_[i];const auto range=rippleAtlasRanges_[i];
        auto& row=rows[i];row.range={range.first,range.count,0,0};
        if(!range.count||!it.waterBounds.valid||!(it.flags&kDrawWaterSurface)||
           (it.flags&kDrawNereidCascade))continue;
        bool translation=true;
        for(int r=0;r<4;++r)for(int c=0;c<4;++c){
            const auto v=it.model.at(r,c);
            if(!std::isfinite(v)||( !(c==3&&r<3) && v!=(r==c?1.f:0.f)))translation=false;
        }
        if(!translation)continue;
        const auto& b=it.waterBounds;
        const float x0=b.lo.x+it.model.at(0,3),z0=b.lo.z+it.model.at(2,3);
        const float x1=b.hi.x+it.model.at(0,3),z1=b.hi.z+it.model.at(2,3);
        if(!std::isfinite(x0)||!std::isfinite(z0)||!std::isfinite(x1)||!std::isfinite(z1)||
           x0>x1||z0>z1||std::max({std::abs(x0),std::abs(z0),std::abs(x1),std::abs(z1)})>99999.f)continue;
        row.bounds={x0-.25f,z0-.25f,x1+.25f,z1+.25f};row.range[2]=1;++certified;
    }
    if(!certified)return;
    RippleCullSlot* slot=nullptr;
    for(auto& s:rippleCullSlots_){
        if(s.rows.valid())rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(kRippleCullMaxDraws)*sizeof(NereidRippleCullRow);
        if(s.mask.valid())rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(kRippleCullWidth)*kRippleCullRows*8;
        if(!slot&&(!s.fence||(completed&&s.fence<=completed)))slot=&s;
    }
    if(!slot)return;
    if(!slot->rows.valid()){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Dynamic;
        bd.size=size_t(kRippleCullMaxDraws)*sizeof(NereidRippleCullRow);bd.label="NEREID ripple cull rows";
        slot->rows=dev_->createBuffer(bd);
        if(!slot->rows.valid())return;
        rippleAtlasStats_.gpuCullResidentBytes+=bd.size;
    }
    if(!slot->mask.valid()){
        gfx::TextureDesc td{};td.width=kRippleCullWidth;td.height=kRippleCullRows;
        td.format=gfx::PixelFormat::RGBA16F;td.filter=gfx::Filter::Nearest;td.storage=true;td.renderTarget=true;
        td.label="NEREID ripple cull mask";
        slot->mask=dev_->createTexture(td);
        if(!slot->mask.valid())return;
        rippleAtlasStats_.gpuCullResidentBytes+=uint64_t(td.width)*td.height*8;
    }
    slot->fence=submission;
    const size_t bytes=rows.size()*sizeof(rows[0]);
    if(!dev_->updateStorageBufferChecked(slot->rows,rows.data(),bytes))return;
    rippleAtlasStats_.gpuCullInputBytes=bytes;
    if(!dispatchNereidRippleCull(*dev_,rippleGpuCullKernel_,slot->rows,rippleAtlasTexture_,slot->mask,
                               uint32_t(rows.size()),eventCount))return;
    rippleCullMask_=slot->mask;
    rippleAtlasStats_.gpuCullEncoded=true;rippleAtlasStats_.gpuCullFallback=false;
    rippleAtlasStats_.gpuCullRows=uint32_t(rows.size());rippleAtlasStats_.gpuCullCertifiedRows=certified;
}
bool Renderer3D::bindMeshDrawState(const DrawItem& it) {
    if(!it.waterFlow.validForReplay())return false;
    DrawUniforms u{};
    std::memcpy(u.model, it.model.m, sizeof u.model);
    u.color[0] = it.color.x; u.color[1] = it.color.y; u.color[2] = it.color.z; u.color[3] = it.color.w;
    // Shader -1: reflective NEREID water. -2: NEREID water at a
    // different elevation than the single planar reflection texture.
    // Keep waves and SSR on secondary surfaces, but skip the wrong plane.
    const bool markedWater=(it.flags & kDrawWaterSurface)!=0;
    const bool otherPlane=markedWater && reflectionPlaneValid_ &&
        !sameWaterReflectionPlane(
            it.model.transformPoint((it.mesh->boundsMin+
                                     it.mesh->boundsMax)*0.5f).y,
            reflectionPlaneY_);
    u.params[0] = markedWater ?
                  ((it.flags & kDrawNereidCascade) ? -3.f :
                   (otherPlane ? -2.f : -1.f)) :
                  ((it.flags & kDrawUnlit) ? 1.f : 0.f);
    // Fractional tags retain the original reflection/cascade thresholds.
    // Only the opt-in GLES low-shadow shader interprets the extra marker.
    if(markedWater && !(it.flags&kDrawNereidCascade) && it.waterBounds.valid &&
       it.waterIndexCount && it.color.w<0.99f && (nereidWaveLodActive()||nereidOpticsLodActive()))
        u.params[0]-=nereidWaterMarker(waterGovernorBudget_);
    u.params[1] = it.specular;
    u.params[2] = (it.flags & kDrawNoReceiveShadow) ? 0.f : 1.f;
    // Lit U0 receive-shadow lane is a threshold, not a multiplier.
    // 2..3 explicitly tags the centered fine disc vertex transform while
    // preserving receive-shadow semantics and the compact/legacy ABI.
    if(markedWater&&it.waterDiscMorph>0.f&&u.params[2]>.5f)
        u.params[2]=2.f+it.waterDiscMorph;
    u.params[3] = it.emissive;
    std::memcpy(u.waterRipples,it.waterRipples.data(),sizeof u.waterRipples);
    std::memcpy(u.waterWakeShapes,it.waterWakeShapes.data(),sizeof u.waterWakeShapes);
    // The lite program stops at the first empty ripple slot (NereidMobileLite.h).
    if(packLiteRipples_)nereidPackActiveRipples(u.waterRipples,u.waterWakeShapes);
    std::memcpy(u.waterWind,&it.waterWind,sizeof u.waterWind);
    std::memcpy(u.waterHydraulics,&it.waterHydraulics,
                sizeof u.waterHydraulics);
    std::memcpy(u.waterRapidColor,&it.waterRapidColor,
                sizeof u.waterRapidColor);
    const bool localFlow=it.waterFlow.available();
    if(localFlow)std::memcpy(u.waterFlowRect,&it.waterFlow.rect,sizeof u.waterFlowRect);
    dev_->setTexture(6,localFlow?it.waterFlow.texture:white_);
    if (studioDebugMode_ == 2 || studioDebugMode_ == 4 || studioDebugMode_ == 9)
        u.params[0] = 10.0f + float(studioDebugMode_);
    if (drawCallDebug_) {
        const float4 c = drawCallDebugColor(++debugMainDrawId_);
        u.color[0] = c.x; u.color[1] = c.y; u.color[2] = c.z; u.color[3] = 1.0f;
        u.params[0] = 2.0f; // solid diagnostic output in GLSL and Metal
    }
    if(rippleAtlasBinding_){
        CompactRippleDrawUniforms compact{};
        std::memcpy(compact.model,u.model,sizeof u.model);
        std::memcpy(compact.color,u.color,sizeof u.color);
        std::memcpy(compact.params,u.params,sizeof u.params);
        const auto range=rippleAtlasRanges_[size_t(&it-items_.data())];
        compact.range[0]=float(range.first);compact.range[1]=float(range.count);
        if(rippleGpuCullShader_){
            compact.range[2]=rippleCullMask_.valid()?float(size_t(&it-items_.data())+1):0.f;
            dev_->setTexture(8,rippleCullMask_.valid()?rippleCullMask_:white_);
        }
        if(rippleSelectionShader_){
            const auto row=size_t(&it-items_.data());
            const bool selected=rippleSelectionTexture_.valid()&&row<rippleSelectionRows_.size()&&rippleSelectionRows_[row];
            compact.range[3]=selected?float(row+1):0.f;
            dev_->setTexture(8,rippleSelectionTexture_.valid()?rippleSelectionTexture_:white_);
            dev_->setTexture(9,rippleSelectionSource_.valid()?rippleSelectionSource_:white_);
            if(selected)++rippleAtlasStats_.gpuSelectionDraws;
        }
        std::memcpy(compact.waterWind,u.waterWind,sizeof u.waterWind);
        std::memcpy(compact.waterHydraulics,u.waterHydraulics,sizeof u.waterHydraulics);
        std::memcpy(compact.waterRapidColor,u.waterRapidColor,sizeof u.waterRapidColor);
        std::memcpy(compact.waterFlowRect,u.waterFlowRect,sizeof u.waterFlowRect);
        dev_->setTexture(7,rippleAtlasTexture_);
        dev_->setUniforms(0,&compact,sizeof compact);
        ++rippleAtlasStats_.draws;
        rippleAtlasStats_.uniformBytes+=sizeof compact;
        rippleAtlasStats_.legacyUniformBytes+=sizeof u;
    }else dev_->setUniforms(0, &u, sizeof u);
    return true;
}

} // namespace aiverse::render
