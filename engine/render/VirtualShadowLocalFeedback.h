// Per-view, per-bank local receiver feedback owner. Reuses the existing VT
// pass/decoder and exact captured map identity. No shadow atlas allocation.
#pragma once
#include "VirtualShadowLocalFeedbackShaders.h"
#include "VirtualShadowLocalSampling.h"
#include "engine/gfx/VirtualTextureFeedbackPass.h"
#include <map>

namespace aiverse::render {
inline constexpr uint64_t kLocalShadowFeedbackAge=16;
struct LocalShadowFeedbackStats {
    uint64_t capturedFence=0,consumedFence=0;
    size_t direct=0,expanded=0,stale=0,omitted=0;
    bool pending=false;
};
inline void localShadowExpandRequests(std::span<const gfx::VirtualTextureVisibleRegion> regions,
        const LocalShadowProjectionSet& captured,const LocalShadowProjectionSet& current,
        std::vector<LocalShadowRequest>& out,LocalShadowFeedbackStats& stats,
        size_t limit=kVirtualShadowMaxRequests){
    out.clear();stats.direct=stats.expanded=stats.stale=stats.omitted=0;
    if(!captured.valid()||!current.valid()){stats.stale=regions.size();return;}
    limit=std::min(limit,kVirtualShadowMaxRequests);
    std::map<LocalShadowPage,int> direct,halo;
    size_t droppedHalo=0;
    auto addHalo=[&](LocalShadowPage p,int priority){
        if(!p.valid()||direct.count(p))return;
        auto it=halo.find(p);
        if(it!=halo.end())it->second=std::max(it->second,priority);
        else if(halo.size()<kVirtualShadowMaxRequests)halo.emplace(p,priority);
        else ++droppedHalo;
    };
    auto rank=[](const auto& a,const auto& b){
        return a.priority!=b.priority?a.priority>b.priority:a.page<b.page;
    };
    for(const auto& r:regions.first(std::min(regions.size(),kVirtualShadowMaxRequests))){
        if(r.desiredMip!=0||!std::isfinite(r.u0)||!std::isfinite(r.v0)||
           r.u0<0||r.u0>=1||r.v0<0||r.v0>=1){++stats.stale;continue;}
        const auto key=gfx::VirtualPageKey{0,int(r.u0*kLocalShadowTiles),int(r.v0*kLocalShadowTiles),r.layer};
        const auto p=localShadowFeedbackRequest(key,r.priority,captured.frame,current.frame).page;
        if(!p.valid()||!localShadowSameProjection(captured.projections[size_t(p.layer)],
                current.projections[size_t(p.layer)])){++stats.stale;continue;}
        auto& v=direct[p];v=std::max(v,std::max(1,r.priority));
    }
    for(const auto& [p,priority]:direct){
        const auto& src=current.projections[size_t(p.layer)];
        for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
            if(!x&&!y)continue;
            LocalShadowPage n{p.map,p.layer,p.x+x,p.y+y};
            if(!n.valid()&&p.map.kind==VirtualShadowLightKind::Point){
                // Project the boundary neighbour's center onto the adjacent
                // face. Include a conservative one-page halo there as well.
                const float a=2.f*(float(n.x)+.5f)/kLocalShadowTiles-1.f;
                const float b=2.f*(float(n.y)+.5f)/kLocalShadowTiles-1.f;
                const auto ray=src.forward+src.right*a+src.up*b;
                const int face=localShadowPointFace(ray);
                for(size_t layer=0;layer<current.frame.maps.size();++layer){
                    const auto& id=current.frame.maps[layer];
                    if(!id.valid()||id.owner!=p.map.owner||id.light!=p.map.light||id.lifetime!=p.map.lifetime||
                       id.kind!=VirtualShadowLightKind::Point||id.face!=face)continue;
                    const auto& dst=current.projections[layer];
                    const float z=dot(dst.forward,ray);
                    if(!(z>0))break;
                    const double u=std::clamp(.5+.5*dot(dst.right,ray)/z,0.,1.);
                    const double v=std::clamp(.5+.5*dot(dst.up,ray)/z,0.,1.);
                    const auto center=current.frame.pageAt(int(layer),u,v);
                    if(center.valid())for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
                        LocalShadowPage edge{center.map,center.layer,center.x+dx,center.y+dy};
                        addHalo(edge,std::max(1,priority/8));
                    }
                    break;
                }
                continue;
            }
            addHalo(n,std::max(1,priority/8));
        }
    }
    std::vector<LocalShadowRequest> ranked;
    ranked.reserve(direct.size()+halo.size());
    for(const auto& [p,v]:direct)ranked.push_back({p,v});
    const auto directCount=ranked.size();
    for(const auto& [p,v]:halo)ranked.push_back({p,v});
    std::sort(ranked.begin(),ranked.begin()+directCount,rank);
    std::sort(ranked.begin()+directCount,ranked.end(),rank);
    const auto take=std::min(limit,ranked.size());
    out.assign(ranked.begin(),ranked.begin()+take);
    stats.direct=std::min(take,directCount);stats.expanded=take;
    stats.omitted=droppedHalo+ranked.size()-take+(regions.size()-std::min(regions.size(),kVirtualShadowMaxRequests));
}
class LocalShadowReceiverFeedback {
public:
    static constexpr int maxWidth=480,maxHeight=270;
    bool initialize(gfx::Device& d){
        if(device_)return false;
        if(!d.gpuHealthy()||!d.supportsPersistentDepthAtlas()||
           d.maxUniformBytes()<sizeof(LocalShadowFeedbackUniforms))return false;
        auto budget=d.acquireGpuAllocationBudget();
        constexpr size_t bytes=size_t(maxWidth)*maxHeight*8+6*sizeof(float)+3*sizeof(uint16_t);
        if(!budget||!budget->reserve(bytes))return false;
        device_=&d;budget_=std::move(budget);charged_=bytes;
        gfx::VirtualTextureFeedbackConfig cfg;
        cfg.tilesX=cfg.tilesY=kLocalShadowTiles;cfg.mipLevels=1;cfg.virtualLayers=kLocalShadowLayers;
        cfg.maxUniquePages=cfg.maxVisibleRegions=kVirtualShadowMaxRequests;
        cfg.maxReadbackPixels=size_t(maxWidth)*maxHeight;
        gfx::VirtualTexturePrefetchConfig prefetch;
        prefetch.tilesX=prefetch.tilesY=kLocalShadowTiles;prefetch.mipLevels=1;prefetch.virtualLayers=kLocalShadowLayers;
        if(!pass_.initialize(d,maxWidth,maxHeight,cfg,prefetch,8,true))return false;
        const auto glsl=local_vsm_feedback_shader::glsl(),msl=local_vsm_feedback_shader::metal();
        gfx::ShaderDesc s;s.glslVertex=local_vsm_feedback_shader::vs;s.glslFragment=glsl.c_str();s.msl=msl.c_str();
        s.textureSlots=1;s.uniformSlots=1;s.requireLinkedProgram=true;s.label="local VSM receiver feedback";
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
        ready_=vb_.valid()&&ib_.valid();return ready_;
    }
    bool prepare(const LocalShadowProjectionSet& set){
        requests_.clear();current_={};
        if(!ready_||!device_||!device_->gpuHealthy()||!set.valid())return false;
        current_=set;
        if(pass_.takeVisibleRegions(regions_)){
            consumed_=captured_;stats_.consumedFence=stats_.capturedFence;
        }
        const auto fence=device_->gpuSubmissionFence();
        if(!stats_.consumedFence||fence<stats_.consumedFence||
           fence-stats_.consumedFence>kLocalShadowFeedbackAge){
            regions_.clear();consumed_={};
        }
        localShadowExpandRequests(regions_,consumed_,current_,requests_,stats_);
        stats_.pending=pass_.pending();return true;
    }
    bool capture(gfx::TextureHandle depth,const mat4& vp){
        if(!ready_||!device_||!current_.valid()||pass_.pending()||pass_.readyToSubmit())return false;
        auto& d=*device_;const auto fence=d.gpuSubmissionFence();
        if(!fence||fence<=stats_.capturedFence)return false;
        gfx::TextureInfo info{};
        if(!d.textureInfo(depth,info)||info.format!=gfx::PixelFormat::Depth||
           info.sampleCount!=1||!info.depthReplay||info.width<1||info.height<1)return false;
        const int w=std::min(info.width,maxWidth),h=std::min(info.height,maxHeight);
        LocalShadowFeedbackUniforms u;
        if(!localShadowMakeFeedbackUniforms(current_,vp,info.width,info.height,w,h,
            d.info().clipDepthZeroToOne,d.info().renderTargetFlipY,phase_,u))return false;
        if(!pass_.renderAndCapture([&](gfx::Device& gpu){
            gpu.setViewport({0,0,w,h});gpu.setScissor({0,0,w,h});
            if(!gpu.setPipelineChecked(pipe_))return false;
            gpu.setVertexBuffer(vb_);gpu.setIndexBuffer(ib_);gpu.setTexture(0,depth);
            gpu.setUniforms(0,&u,sizeof u);
            return gpu.drawIndexedChecked(3,0,0,1,true)&&gpu.gpuHealthy();
        }))return false;
        captured_=current_;stats_.capturedFence=fence;stats_.pending=true;++phase_;return true;
    }
    std::span<const LocalShadowRequest> requests()const{return requests_;}
    const LocalShadowFeedbackStats& stats()const{return stats_;}
    void releaseAfterIdle(){
        if(device_){
            pass_.shutdown();
            if(pipe_.valid())device_->destroyPipeline(pipe_);
            if(shader_.valid())device_->destroyShader(shader_);
            if(vb_.valid())device_->destroyBuffer(vb_);
            if(ib_.valid())device_->destroyBuffer(ib_);
            if(budget_&&charged_)budget_->retire(charged_,0);
        }
        device_=nullptr;budget_.reset();charged_=0;ready_=false;phase_=0;
        pipe_={};shader_={};vb_={};ib_={};current_={};captured_={};consumed_={};
        regions_.clear();requests_.clear();stats_={};
    }
private:
    gfx::Device* device_=nullptr;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    size_t charged_=0;
    gfx::VirtualTextureFeedbackPass pass_;
    gfx::ShaderHandle shader_{};
    gfx::PipelineHandle pipe_{};
    gfx::BufferHandle vb_{},ib_{};
    LocalShadowProjectionSet current_{},captured_{},consumed_{};
    std::vector<gfx::VirtualTextureVisibleRegion> regions_;
    std::vector<LocalShadowRequest> requests_;
    LocalShadowFeedbackStats stats_{};
    unsigned phase_=0;
    bool ready_=false;
};
} // namespace aiverse::render
