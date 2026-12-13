#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "HzbOcclusion.h"
#include "GpuQuery.h"

namespace aiverse::spatial {

// Portable storage-buffer HZB (Vulkan, GLES 3.1, Metal): build a farthest-
// depth pyramid from a float depth buffer, then classify world-space boxes
// against it. Same algorithm and conventions as HzbOcclusion.h; the renderer
// uses the texture variant through the same shader generators.
struct alignas(16) GpuHzbParams {
    std::array<float,16> viewProjection{};     // column-major clip-from-world
    std::array<uint32_t,4> info{};             // count, levels, sourceWidth, sourceHeight
    std::array<uint32_t,4> pass{};             // build: level, 0, 0, 0
    std::array<std::array<uint32_t,4>,4> offset{},width{},height{};
};
static_assert(sizeof(GpuHzbParams)==288);
struct GpuHzbLayout {
    uint32_t levels=0,words=0;
    std::array<uint32_t,kHzbMaxLevels> offset{},width{},height{};
    bool valid()const{return levels!=0;}
};
inline GpuHzbLayout planGpuHzb(uint32_t w,uint32_t h,HzbConvention c,uint32_t maxLevels){
    GpuHzbLayout l;
    if(!c.valid()||!w||!h||!maxLevels||maxLevels>kHzbMaxLevels||w>65535u*64u||h>65535u)return GpuHzbLayout{};
    uint64_t words=0;
    for(uint32_t i=0;i<maxLevels;++i){
        const uint32_t s=i?c.levelShift:c.baseShift;
        w=(w+(1u<<s)-1)>>s;h=(h+(1u<<s)-1)>>s;
        l.offset[i]=uint32_t(words);l.width[i]=w;l.height[i]=h;++l.levels;
        words+=uint64_t(w)*h;
        if(words>0xffffffffull)return GpuHzbLayout{};
        if(w==1&&h==1)break;
    }
    l.words=uint32_t(words);
    return l;
}
inline void fillGpuHzbParams(GpuHzbParams& p,const GpuHzbLayout& l,uint32_t w,uint32_t h){
    p.info[1]=l.levels;p.info[2]=w;p.info[3]=h;
    for(uint32_t i=0;i<l.levels;++i){p.offset[i/4][i%4]=l.offset[i];p.width[i/4][i%4]=l.width[i];p.height[i/4][i%4]=l.height[i];}
}

namespace gpu_hzb_detail {
inline constexpr char kGlslHeader[]=R"S(#version 450
layout(local_size_x=64) in;
struct Params { mat4 vp; uvec4 info,pass; uvec4 offs[4],widths[4],heights[4]; };
layout(std140,binding=8) uniform HzbUniforms { Params p; };
// Adreno (Galaxy A05s) reads garbage for a dynamic component index into a uvec4 of a uniform block: select it explicitly.
uint hzbPick(uvec4 v,uint i){return i==0u?v.x:(i==1u?v.y:(i==2u?v.z:v.w));}
#define OFF(l) hzbPick(p.offs[(l)>>2u],(l)&3u)
#define WID(l) hzbPick(p.widths[(l)>>2u],(l)&3u)
#define HEI(l) hzbPick(p.heights[(l)>>2u],(l)&3u)
)S";
inline constexpr char kMslHeader[]=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Params { float4x4 vp; uint4 info,pass; uint4 offs[4],widths[4],heights[4]; };
#define OFF(l) p.offs[(l)>>2u][(l)&3u]
#define WID(l) p.widths[(l)>>2u][(l)&3u]
#define HEI(l) p.heights[(l)>>2u][(l)&3u]
)S");
// x,y: destination texel. Level 0 reads `depth` (sanitised), later levels
// read the previous level of `pyr`.
inline std::string buildBody(HzbConvention c){
    return R"S(
    uint l=p.pass.x;
    if(x>=WID(l)||y>=HEI(l))return;
    uint shift=l==0u?)S"+std::to_string(c.baseShift)+"u:"+std::to_string(c.levelShift)+R"S(u;
    uint block=1u<<shift;
    uint sw=l==0u?p.info.z:WID(l-1u),sh=l==0u?p.info.w:HEI(l-1u);
    float farthest=0.0;
    for(uint j=0u;j<block;++j)for(uint k=0u;k<block;++k){
        uint qx=x*block+k,qy=y*block+j;
        if(qx>=sw||qy>=sh)continue;
        float z;
        if(l==0u){z=depth[qy*sw+qx];z=(z>=0.0&&z<=1.0)?z:1.0;}
        else z=pyr[OFF(l-1u)+qy*sw+qx];
        farthest=max(farthest,z);
    }
    pyr[OFF(l)+y*WID(l)+x]=farthest;
)S";
}
inline std::string source(bool build,bool metal,HzbConvention c){
    std::string s;
    if(metal){
        s=kMslHeader;
        if(build){
            s+="kernel void cs_main(device const float* depth [[buffer(0)]],device float* pyr [[buffer(1)]],constant Params& p [[buffer(8)]],uint2 g [[thread_position_in_grid]]){\n    uint x=g.x,y=g.y;\n";
            s+=buildBody(c);
        }else{
            s+="#define HZB_PARAMS ,device const float* pyr,constant Params& p\n";
            s+="#define HZB_DEPTH(l,q) pyr[OFF(l)+(q).y*WID(l)+(q).x]\n";
            s+=hzbHiddenMsl(c);
            s+=AIVERSE_MSL_SOURCE(R"S(struct Box { float4 lo,hi; };
kernel void cs_main(device const Box* boxes [[buffer(0)]],device const float* pyr [[buffer(1)]],device uint* hidden [[buffer(2)]],
                    constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
    if(i>=p.info.x)return;
    Box b=boxes[i];
    hidden[i]=hzbHidden(p.vp,b.lo.xyz,b.hi.xyz,uint2(p.info.z,p.info.w),p.info.y,pyr,p)?1u:0u;
)S");
        }
    }else{
        s=kGlslHeader;
        if(build){
            s+="layout(std430,binding=0) readonly buffer D{float depth[];};\nlayout(std430,binding=1) buffer P{float pyr[];};\n";
            s+="void main(){\n    uint x=gl_GlobalInvocationID.x,y=gl_GlobalInvocationID.y;\n";
            s+=buildBody(c);
        }else{
            s+="struct Box { vec4 lo,hi; };\nlayout(std430,binding=0) readonly buffer B{Box boxes[];};\nlayout(std430,binding=1) readonly buffer P{float pyr[];};\nlayout(std430,binding=2) writeonly buffer H{uint hidden[];};\n";
            s+="#define HZB_DEPTH(l,q) pyr[OFF(l)+uint((q).y)*WID(l)+uint((q).x)]\n";
            s+=hzbHiddenGlsl(c);
            s+=R"S(void main(){
    uint i=gl_GlobalInvocationID.x;
    if(i>=p.info.x)return;
    Box b=boxes[i];
    hidden[i]=hzbHidden(p.vp,b.lo.xyz,b.hi.xyz,ivec2(p.info.zw),p.info.y)?1u:0u;
)S";
        }
    }
    s+="}\n";
    return s;
}
} // namespace gpu_hzb_detail

class GpuHzbOcclusion {
    gfx::ComputeHandle build_{},query_{};
    gfx::Device* owner_=nullptr;
    HzbConvention convention_{};
    bool run(gfx::Device& d,gfx::ComputeHandle k,std::initializer_list<gfx::BufferHandle> buffers,
             const GpuHzbParams& p,uint32_t x,uint32_t y){
        if(!d.beginCompute(k))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(x,y);d.endCompute();return ok;
    }
public:
    GpuHzbOcclusion()=default;
    GpuHzbOcclusion(const GpuHzbOcclusion&)=delete;
    GpuHzbOcclusion& operator=(const GpuHzbOcclusion&)=delete;
    static bool supported(const gfx::Device& d){return GpuFlatQuery::supported(d);}
    HzbConvention convention()const{return convention_;}
    bool initialize(gfx::Device& d,HzbConvention c=HzbConvention::halving()){
        if((owner_&&owner_!=&d)||!supported(d)||!c.valid())return false;
        if(owner_==&d&&query_.valid())return convention_.baseShift==c.baseShift&&convention_.levelShift==c.levelShift&&
            convention_.refineSpan==c.refineSpan&&convention_.maxSpan==c.maxSpan&&convention_.zeroToOneClip==c.zeroToOneClip;
        owner_=&d;convention_=c;
        const auto bm=gpu_hzb_detail::source(true,true,c),bg=gpu_hzb_detail::source(true,false,c);
        const auto qm=gpu_hzb_detail::source(false,true,c),qg=gpu_hzb_detail::source(false,false,c);
        build_=gpu_query_detail::createKernel(d,bm.c_str(),bg.c_str(),"SPATIUM HZB build",3u);
        query_=gpu_query_detail::createKernel(d,qm.c_str(),qg.c_str(),"SPATIUM HZB query",7u);
        if(!build_.valid()||!query_.valid()){shutdown(d);return false;}
        return true;
    }
    // depth: w*h floats in [0,1] (1 = far); pyramid: layout.words floats.
    bool build(gfx::Device& d,gfx::BufferHandle depth,gfx::BufferHandle pyramid,
               uint32_t w,uint32_t h,const GpuHzbLayout& layout){
        if(owner_!=&d||!layout.valid()||!d.frameSerial()||depth==pyramid||
           !gpu_query_detail::bufferFits(d,depth,size_t(w)*h*4)||
           !gpu_query_detail::bufferFits(d,pyramid,size_t(layout.words)*4))return false;
        GpuHzbParams p{};fillGpuHzbParams(p,layout,w,h);
        for(uint32_t l=0;l<layout.levels;++l){
            p.pass[0]=l;
            if(!run(d,build_,{depth,pyramid},p,layout.width[l],layout.height[l]))return false;
        }
        return true;
    }
    // boxes: GpuBounds per box (world space); hidden: one uint per box (1 =
    // occluded). viewProjection in the convention's clip space.
    bool query(gfx::Device& d,gfx::BufferHandle boxes,gfx::BufferHandle pyramid,gfx::BufferHandle hidden,
               uint32_t count,const std::array<float,16>& viewProjection,uint32_t w,uint32_t h,const GpuHzbLayout& layout){
        if(owner_!=&d||!layout.valid()||!count||count>kMaxGpuQueryEntries||!d.frameSerial()||
           boxes==pyramid||boxes==hidden||pyramid==hidden||
           !gpu_query_detail::bufferFits(d,boxes,size_t(count)*sizeof(GpuBounds))||
           !gpu_query_detail::bufferFits(d,pyramid,size_t(layout.words)*4)||
           !gpu_query_detail::bufferFits(d,hidden,size_t(count)*4))return false;
        GpuHzbParams p{};fillGpuHzbParams(p,layout,w,h);
        p.viewProjection=viewProjection;p.info[0]=count;
        return run(d,query_,{boxes,pyramid,hidden},p,count,1);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto* k:{&build_,&query_}){if(k->valid())d.destroyCompute(*k);*k={};}
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
