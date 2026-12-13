// Actual screen receiver demand from resolved native depth, using the
// existing virtual texture feedback pass/decoder. Diagnostic admission only:
// no VSM shading or caster completeness is inferred from visible receivers.
#pragma once
#include "SunShadowFeedbackShaders.h"
#include "engine/gfx/VirtualTextureFeedbackPass.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace aiverse::render {
struct SunVsmReceiverFeedbackStats {
    uint64_t capturedFence=0,consumedFence=0,preparedFence=0;
    size_t receiverRequests=0,expandedRequests=0,staleRequests=0;
    size_t targetBytesEstimate=0,readbackBytesPerCapture=0;
    size_t duplicateRequests=0,omittedRequests=0;
    uint64_t feedbackAgeFences=0,expiredCaptures=0,requestRebuilds=0,requestReuses=0;
    unsigned samplePhase=0;
    bool expired=false;
    int sourceWidth=0,sourceHeight=0,feedbackWidth=0,feedbackHeight=0;
    bool pending=false,validFrame=false,downsampled=false;
    gfx::VirtualTextureFeedbackStats decoder;
};

// Dense scratch is indexed by the existing toroidal key. A current clip
// window is bijective, so this is exact after decoding against the captured
// frame and rejecting addresses outside the current frame. No GPU ownership.
inline constexpr size_t kSunVsmFeedbackKeyCount=
    size_t(kSunVsmLevels)*kSunVsmPagesPerLevel*kSunVsmPagesPerLevel;
inline constexpr uint64_t kSunVsmMaxFeedbackAgeFences=8;
inline bool sunVsmFeedbackFresh(uint64_t captured,uint64_t current){
    return captured&&current>=captured&&current-captured<=kSunVsmMaxFeedbackAgeFences;
}
inline bool sunVsmSameFeedbackFrame(const SunVsmFrame& a,const SunVsmFrame& b){
    if(!a.valid()||!b.valid()||a.spaceRevision!=b.spaceRevision)return false;
    for(int l=0;l<kSunVsmLevels;++l){
        const auto x=a.windows[size_t(l)],y=b.windows[size_t(l)];
        if(x.minX!=y.minX||x.minY!=y.minY)return false;
    }
    return true;
}
struct SunVsmRequestScratch {
    std::vector<int32_t> indices;
    std::vector<SunVsmRequest> candidates;
    void reserve(){
        indices.resize(kSunVsmFeedbackKeyCount);
        candidates.reserve(kSunVsmFeedbackKeyCount);
    }
};
inline size_t sunVsmFeedbackIndex(const SunVsmPage& p){
    const auto k=p.key();
    return (size_t(k.layer)*kSunVsmPagesPerLevel+size_t(k.y))*kSunVsmPagesPerLevel+size_t(k.x);
}
// Direct requests take precedence over halo requests at the output cap.
// Duplicate direct requests keep their maximum priority, duplicate halo
// requests keep the strongest neighbour priority. Missing support never
// implies complete coverage: the sampling path still checks every tap.
inline void sunVsmExpandReceiverRequests(std::span<const gfx::VirtualTextureVisibleRegion> regions,
        const SunVsmFrame& captured,const SunVsmFrame& current,
        std::vector<SunVsmRequest>& out,SunVsmReceiverFeedbackStats& stats,
        SunVsmRequestScratch& scratch,size_t limit=kSunVsmMaxRequests) {
    out.clear();stats.receiverRequests=stats.expandedRequests=stats.staleRequests=0;
    stats.duplicateRequests=stats.omittedRequests=0;
    limit=std::min(limit,kSunVsmMaxRequests);
    if(!captured.valid()||!current.valid()||captured.spaceRevision!=current.spaceRevision){
        stats.staleRequests=regions.size();return;
    }
    if(regions.empty())return;
    scratch.reserve();
    auto& indices=scratch.indices;
    auto& candidates=scratch.candidates;
    std::fill(indices.begin(),indices.end(),-1);candidates.clear();
    auto add=[&](SunVsmRequest r,size_t directCount,bool halo){
        const auto key=sunVsmFeedbackIndex(r.page);
        auto& i=indices[key];
        if(i>=0){
            ++stats.duplicateRequests;
            // Do not let a neighbour overwrite the direct receiver rank.
            if(!halo||size_t(i)>=directCount)
                candidates[size_t(i)].priority=std::max(candidates[size_t(i)].priority,r.priority);
        }else{
            i=int32_t(candidates.size());candidates.push_back(r);
        }
    };
    const size_t count=std::min(regions.size(),kSunVsmMaxRequests);
    stats.omittedRequests=regions.size()-count;
    for(size_t i=0;i<count;++i){
        auto r=sunVsmFeedbackRequest(regions[i],captured,current);
        if(!r.page.valid()){++stats.staleRequests;continue;}
        r.priority=std::max(1,r.priority);
        add(r,0,false);
    }
    const size_t direct=candidates.size();
    for(size_t i=0;i<direct;++i){
        const auto r=candidates[i];
        for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
            if(!x&&!y)continue;
            const SunVsmPage n{r.page.level,r.page.x+x,r.page.y+y};
            if(current.contains(n))add({n,std::max(1,r.priority/8)},direct,true);
        }
    }
    const auto rank=[](const auto& a,const auto& b){
        return a.priority!=b.priority?a.priority>b.priority:a.page<b.page;
    };
    // Index scratch is no longer used after ranking.
    std::sort(candidates.begin(),candidates.begin()+direct,rank);
    std::sort(candidates.begin()+direct,candidates.end(),rank);
    const size_t take=std::min(limit,candidates.size());
    out.assign(candidates.begin(),candidates.begin()+take);
    stats.receiverRequests=std::min(direct,take);
    stats.expandedRequests=take;
    stats.omittedRequests+=candidates.size()-take;
}
inline void sunVsmExpandReceiverRequests(std::span<const gfx::VirtualTextureVisibleRegion> regions,
        const SunVsmFrame& captured,const SunVsmFrame& current,
        std::vector<SunVsmRequest>& out,SunVsmReceiverFeedbackStats& stats) {
    SunVsmRequestScratch scratch;
    sunVsmExpandReceiverRequests(regions,captured,current,out,stats,scratch);
}

// Advisory demand only: never a caster-cohort certificate or GPU lease.
// Each capture carries its own tracker-local revision and absolute pages.
inline constexpr size_t kSunVsmMaxSecondaryViews=7;
struct SunVsmViewDemand {
    SunVsmProjection projection{};
    SunVsmFrame frame{};
    uint64_t capturedFence=0;
    std::vector<SunVsmRequest> requests;
    const gfx::Device* sourceDevice=nullptr; // advisory identity, no ownership
};
struct SunVsmSecondaryDemand {
    std::vector<SunVsmViewDemand> views;
    bool bounded()const{
        if(views.size()>kSunVsmMaxSecondaryViews)return false;
        for(const auto& v:views)if(v.requests.size()>kSunVsmMaxRequests)return false;
        return true;
    }
};
struct SunVsmMultiViewStats {
    size_t acceptedViews=0,rejectedViews=0,outsideRequests=0,duplicateRequests=0,omittedRequests=0;
};
inline bool sunVsmCompatibleDemand(const SunVsmProjection& primary,const SunVsmViewDemand& v,uint64_t fence){
    const auto& p=v.projection;
    return primary.valid()&&primary.audience.unrestricted()&&p.valid()&&p.audience.unrestricted()&&
        primary.audience.sameAudience(p.audience)&&primary.audience.view!=p.audience.view&&
        primary.worldEpoch==p.worldEpoch&&v.frame.valid()&&v.frame.spaceRevision==p.spaceRevision&&
        sunVsmFeedbackFresh(v.capturedFence,fence)&&v.capturedFence<fence&&
        sunVsmSamePoint(primary.right,p.right)&&sunVsmSamePoint(primary.up,p.up)&&
        sunVsmSamePoint(primary.towardsSun,p.towardsSun)&&
        primary.minLightZ==p.minLightZ&&primary.maxLightZ==p.maxLightZ;
}
// A single primary clip window is authoritative. Never merge wrapped keys
// across windows: first check absolute coordinates, then deduplicate. Each
// accepted view gets one NEW page per round, primary first, then stable view
// identity order. The existing cache sorts priorities again, so encode the
// round-robin rank in the priority. Its existing physical/job quotas remain
// authoritative. Single-view fallback retains the original request ranks.
inline bool sunVsmMergeViewDemand(const SunVsmProjection& projection,const SunVsmFrame& frame,
        std::span<const SunVsmRequest> primary,const SunVsmSecondaryDemand& secondary,
        uint64_t fence,std::vector<SunVsmRequest>& out,SunVsmMultiViewStats& stats,
        size_t limit=kSunVsmMaxRequests){
    out.clear();stats={};limit=std::min(limit,kSunVsmMaxRequests);
    if(!projection.valid()||!frame.valid()||frame.spaceRevision!=projection.spaceRevision||
       primary.size()>kSunVsmMaxRequests||!secondary.bounded())return false;
    std::array<const SunVsmViewDemand*,kSunVsmMaxSecondaryViews> sorted{};
    size_t count=0;
    for(const auto& v:secondary.views)sorted[count++]=&v;
    std::sort(sorted.begin(),sorted.begin()+count,[](auto a,auto b){
        return a->projection.audience.view<b->projection.audience.view;
    });
    struct Cursor {
        std::span<const SunVsmRequest> requests;
        const SunVsmFrame* source=nullptr;
        size_t next=0;
    };
    std::array<Cursor,kSunVsmMaxSecondaryViews+1> cursors{};
    cursors[0]={primary,&frame,0};
    size_t active=1;
    for(size_t i=0;i<count;++i){
        const auto& v=*sorted[i];const auto id=v.projection.audience.view;
        const bool duplicate=(i&&sorted[i-1]->projection.audience.view==id)||
            (i+1<count&&sorted[i+1]->projection.audience.view==id);
        if(duplicate||v.requests.empty()||!sunVsmCompatibleDemand(projection,v,fence)){
            ++stats.rejectedViews;continue;
        }
        cursors[active++]={v.requests,&v.frame,0};++stats.acceptedViews;
    }
    if(!stats.acceptedViews)return false;
    std::vector<uint8_t> seen(kSunVsmFeedbackKeyCount,0);
    out.reserve(std::min(limit,primary.size()+size_t(256)));
    bool progress=true;
    while(progress){
        progress=false;
        for(size_t i=0;i<active;++i){
            auto& cursor=cursors[i];
            while(cursor.next<cursor.requests.size()){
                const auto r=cursor.requests[cursor.next++];
                if(!cursor.source->contains(r.page)||!frame.contains(r.page)){
                    ++stats.outsideRequests;continue;
                }
                const auto key=sunVsmFeedbackIndex(r.page);
                if(seen[key]){++stats.duplicateRequests;continue;}
                seen[key]=1;progress=true;
                if(out.size()<limit)out.push_back({r.page,int(kSunVsmMaxRequests-out.size())});
                else ++stats.omittedRequests;
                break;
            }
        }
    }
    return true;
}

class SunShadowReceiverFeedback {
public:
    // Fixed half-1080p reference target; discovery is decimated, never the
    // receiver footprint. Keep native attachment ABI and avoid reallocating
    // in-flight targets on viewport resize.
    static constexpr int maxWidth=960,maxHeight=540;
    static constexpr size_t targetBytes=size_t(maxWidth)*maxHeight*8;
    static constexpr size_t readbackBytes=size_t(maxWidth)*maxHeight*4;
    bool initialize(gfx::Device& d) {
        if(attempted_)return ready_;
        attempted_=true;
        if(!d.supportsPersistentDepthAtlas()||!d.gpuHealthy())return false;
        auto budget=d.acquireGpuAllocationBudget();
        constexpr size_t bytes=targetBytes+6*sizeof(float)+3*sizeof(uint16_t);
        if(!budget||!budget->reserve(bytes))return false;
        gpu_=&d;budget_=std::move(budget);charged_=bytes;
        stats_.targetBytesEstimate=targetBytes;stats_.readbackBytesPerCapture=readbackBytes;
        auto cfg=sunVsmFeedbackConfig();
        cfg.maxReadbackPixels=size_t(maxWidth)*maxHeight;
        gfx::VirtualTexturePrefetchConfig prefetch;
        prefetch.tilesX=prefetch.tilesY=kSunVsmPagesPerLevel;
        prefetch.mipLevels=1;prefetch.virtualLayers=kSunVsmLevels;
        if(!pass_.initialize(d,maxWidth,maxHeight,cfg,prefetch,8,true))return false;
        const auto glsl=sun_vsm_feedback_shader::glsl(),msl=sun_vsm_feedback_shader::metal();
        gfx::ShaderDesc s;s.glslVertex=sun_vsm_feedback_shader::vs;
        s.glslFragment=glsl.c_str();s.msl=msl.c_str();s.textureSlots=1;s.uniformSlots=1;
        s.requireLinkedProgram=true;s.label="sun VSM receiver feedback";
        shader_=d.createShader(s);
        if(!shader_.valid())return false;
        auto p=gfx::virtualTextureFeedbackPipelineDesc(shader_,true);
        p.depthTest=p.depthWrite=false;p.cull=gfx::CullMode::None;
        p.attrs[0]={0,gfx::VertexFormat::Float2,0};p.attrCount=1;p.stride=2*sizeof(float);
        pipe_=d.createPipeline(p);
        if(!pipe_.valid())return false;
        constexpr float vertices[]={-1,-1,3,-1,-1,3};
        constexpr uint16_t indices[]={0,1,2};
        vb_=d.createBuffer({gfx::BufferType::Vertex,gfx::Usage::Immutable,sizeof(vertices),vertices});
        ib_=d.createBuffer({gfx::BufferType::Index,gfx::Usage::Immutable,sizeof(indices),indices});
        regions_.reserve(kSunVsmMaxRequests);requests_.reserve(kSunVsmMaxRequests);scratch_.reserve();
        ready_=vb_.valid()&&ib_.valid();return ready_;
    }
    // At the start of the selected primary render. Keep previous visibility
    // only while its captured coordinate epoch remains valid; always decode
    // toroidal addresses against the original frame, not the current window.
    bool prepare(float3 sun,const SunVsmWorldBounds& bounds,float3 focus,uint64_t epoch,SunVsmAudience audience={}) {
        const auto previousFrame=frame_;
        frame_={};stats_.validFrame=false;stats_.preparedFence=0;
        if(!ready_||!gpu_||!gpu_->gpuHealthy()){requests_.clear();return false;}
        if(tracker_.update(sun,bounds,epoch,audience))frame_=tracker_.projection().frameAt(focus);
        if(frame_.valid())stats_.preparedFence=gpu_->gpuSubmissionFence();
        return consumeFeedback(previousFrame);
    }
    // Poll a secondary producer at the next host frame boundary without
    // changing the last actual camera projection or its prepared fence.
    bool pollDemand(){
        if(!ready_||!gpu_||!gpu_->gpuHealthy()||!frame_.valid())return false;
        return consumeFeedback(frame_);
    }
    bool belongsTo(const gfx::Device& d)const{return gpu_==&d;}
    // Reassign a completed producer to a different camera without allocating
    // a second target. The owner proves completion of every attempted fence.
    bool resetForCameraReuse(){
        if(!ready_||!gpu_||!gpu_->gpuHealthy()||pass_.active()||
           stats_.capturedFence>gpu_->gpuCompletedFence()||pass_.pending())return false;
        (void)pass_.takeVisibleRegions(regions_);
        if(pass_.pending()||pass_.readyToSubmit())return false;
        tracker_.invalidate();frame_={};capturedFrame_={};consumedFrame_={};
        regions_.clear();requests_.clear();stats_={};nextPhase_=0;
        stats_.targetBytesEstimate=targetBytes;stats_.readbackBytesPerCapture=readbackBytes;
        return true;
    }
private:
    bool consumeFeedback(const SunVsmFrame& previousFrame){
        const bool consumed=pass_.takeVisibleRegions(regions_,&stats_.decoder);
        if(consumed){
            consumedFrame_=capturedFrame_;
            stats_.consumedFence=stats_.capturedFence;stats_.expired=false;
        }
        const auto fence=gpu_->gpuSubmissionFence();
        stats_.feedbackAgeFences=fence>=stats_.consumedFence&&stats_.consumedFence?
            fence-stats_.consumedFence:0;
        const bool expire=stats_.consumedFence&&!stats_.expired&&!sunVsmFeedbackFresh(stats_.consumedFence,fence);
        if(expire){
            regions_.clear();consumedFrame_={};stats_.expired=true;++stats_.expiredCaptures;
        }
        if(consumed||expire||!sunVsmSameFeedbackFrame(previousFrame,frame_)){
            sunVsmExpandReceiverRequests(regions_,consumedFrame_,frame_,requests_,stats_,scratch_);
            ++stats_.requestRebuilds;
        }else ++stats_.requestReuses;
        stats_.pending=pass_.pending();stats_.validFrame=frame_.valid();
        return frame_.valid();
    }
public:
    // After the resolved scene pass closes, before PRISMA consumes depth.
    // Native source must be a stored single-sample depth texture. A
    // sample at or below 960x540 corresponds to one source pixel. Larger
    // views rotate deterministic sub-cell samples; coverage is approximate.
    // Never read or interrupt the active main pass.
    bool capture(gfx::TextureHandle depth,const mat4& viewProj,float3 eye) {
        if(!ready_||!gpu_||!frame_.valid()||!depth.valid()||
           pass_.pending()||pass_.readyToSubmit())return false;
        auto& d=*gpu_;
        const auto fence=d.gpuSubmissionFence();
        if(!fence||fence<=stats_.capturedFence)return false;
        gfx::TextureInfo info{};
        if(!d.textureInfo(depth,info)||info.format!=gfx::PixelFormat::Depth||
           info.sampleCount!=1||!info.depthReplay||info.width<1||info.height<1)return false;
        const int w=std::min(info.width,maxWidth),h=std::min(info.height,maxHeight);
        const unsigned phase=nextPhase_&3u;
        SunVsmFeedbackUniforms uniforms;
        if(!sunVsmMakeFeedbackUniforms(tracker_.projection(),frame_,viewProj,eye,info.width,info.height,
                                       d.info().clipDepthZeroToOne,uniforms,w,h,phase))return false;
        if(!pass_.renderAndCapture([&](gfx::Device& gpu){
            gpu.setViewport({0,0,w,h});gpu.setScissor({0,0,w,h});
            if(!gpu.setPipelineChecked(pipe_))return false;
            gpu.setVertexBuffer(vb_);gpu.setIndexBuffer(ib_);
            gpu.setTexture(0,depth);gpu.setUniforms(0,&uniforms,sizeof(uniforms));
            return gpu.drawIndexedChecked(3,0,0,1,true)&&gpu.gpuHealthy();
        }))return false;
        capturedFrame_=frame_;stats_.capturedFence=fence;stats_.pending=true;
        stats_.samplePhase=phase;if(w<info.width||h<info.height)nextPhase_=(phase+1u)&3u;
        stats_.sourceWidth=info.width;stats_.sourceHeight=info.height;
        stats_.feedbackWidth=w;stats_.feedbackHeight=h;stats_.downsampled=w<info.width||h<info.height;
        return true;
    }
    // Host-owned snapshot after prepare; capture is asynchronous and demand
    // remains advisory. No references into reusable feedback scratch escape.
    bool snapshotDemand(SunVsmViewDemand& out)const{
        out={};
        if(!ready_||!gpu_||!stats_.validFrame||stats_.expired||
           !sunVsmFeedbackFresh(stats_.consumedFence,gpu_->gpuSubmissionFence())||
           !tracker_.projection().valid()||requests_.empty())return false;
        out.projection=tracker_.projection();out.frame=frame_;
        out.capturedFence=stats_.consumedFence;out.requests=requests_;out.sourceDevice=gpu_;return true;
    }
    const SunVsmProjection& projection()const{return tracker_.projection();}
    const SunVsmFrame& frame()const{return frame_;}
    std::span<const SunVsmRequest> requests()const{return requests_;}
    const SunVsmReceiverFeedbackStats& stats()const{return stats_;}
    bool ready()const{return ready_;}
    // Existing renderer shutdown must have proven device idle.
    void releaseAfterIdle(){
        if(gpu_){
            pass_.shutdown();
            if(pipe_.valid())gpu_->destroyPipeline(pipe_);
            if(shader_.valid())gpu_->destroyShader(shader_);
            if(vb_.valid())gpu_->destroyBuffer(vb_);
            if(ib_.valid())gpu_->destroyBuffer(ib_);
            if(budget_&&charged_)budget_->retire(charged_,0);
        }
        gpu_=nullptr;budget_.reset();charged_=0;pipe_={};shader_={};vb_={};ib_={};
        tracker_.invalidate();frame_={};capturedFrame_={};consumedFrame_={};
        regions_.clear();requests_.clear();scratch_={};stats_={};nextPhase_=0;ready_=attempted_=false;
    }
private:
    gfx::Device* gpu_=nullptr;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    size_t charged_=0;
    gfx::VirtualTextureFeedbackPass pass_;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    gfx::BufferHandle vb_,ib_;
    SunVsmProjectionTracker tracker_;
    SunVsmFrame frame_,capturedFrame_,consumedFrame_;
    std::vector<gfx::VirtualTextureVisibleRegion> regions_;
    std::vector<SunVsmRequest> requests_;
    SunVsmReceiverFeedbackStats stats_;
    SunVsmRequestScratch scratch_;
    unsigned nextPhase_=0;
    bool attempted_=false,ready_=false;
};
} // namespace aiverse::render
