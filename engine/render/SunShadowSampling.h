// Exact CPU oracle and frame-qualified ABI for the render-generated
// sun-shadow atlas. No resource ownership, no shader activation policy.
#pragma once
#include "SunShadowProjection.h"
#include "SunShadowDepthAtlas.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace aiverse::render {
inline constexpr int kSunVsmAtlasSlot=25,kSunVsmPageTableSlot=26;
inline constexpr int kSunVsmDynamicAtlasSlot=27,kSunVsmDynamicTableSlot=28;
inline constexpr int kSunVsmFilterSide=4,kSunVsmMaxFallbackLevels=3;
inline constexpr double kSunVsmSlopeMetresPerMetre=2.0;

struct alignas(16) SunVsmSamplingUniforms {
    float4 right{},up{},towardsSun{};
    float4 depthRange{}; // min,max,normal bias (texels),enabled
    float4 source{};     // source width,height,clip zero-to-one,split depth flag
    float4 layout{};     // physical columns,rows,capacity,renderTargetFlipY
    std::array<float4,kSunVsmLevels> windows{};
};
static_assert(sizeof(SunVsmSamplingUniforms)==(6+kSunVsmLevels)*16);

// Only the actual returned current-frame binding may be sampled. Old
// windows/space epochs and partially flushed table writes cannot be reused.
inline bool sunVsmPackSampling(const SunVsmDepthBinding& binding,
        const SunVsmProjection& p,uint64_t currentFence,int width,int height,
        bool zeroToOne,float normalBiasTexels,SunVsmSamplingUniforms& out) {
    out={};
    if(!binding.valid()||!p.valid()||binding.frameFence!=currentFence||
       binding.frame.spaceRevision!=p.spaceRevision||width<1||height<1||
       !sunVsmFinitePoint(p.right)||!sunVsmFinitePoint(p.up)||!sunVsmFinitePoint(p.towardsSun)||
       !std::isfinite(p.minLightZ)||!std::isfinite(p.maxLightZ)||
       !std::isfinite(normalBiasTexels)||normalBiasTexels<0||normalBiasTexels>4)return false;
    out.right={p.right.x,p.right.y,p.right.z,0};
    out.up={p.up.x,p.up.y,p.up.z,0};
    out.towardsSun={p.towardsSun.x,p.towardsSun.y,p.towardsSun.z,0};
    out.depthRange={p.minLightZ,p.maxLightZ,normalBiasTexels,1};
    out.source={float(width),float(height),zeroToOne?1.f:0.f,binding.split()?1.f:0.f};
    out.layout={float(binding.layout.columns),float(binding.layout.rows),
                float(binding.layout.capacity),binding.renderTargetFlipY?1.f:0.f};
    for(int l=0;l<kSunVsmLevels;++l){
        const auto w=binding.frame.windows[size_t(l)];
        out.windows[size_t(l)]={float(w.minX),float(w.minY),float(sunVsmPageSpan(l)),float(sunVsmTexel(l))};
    }
    return true;
}

inline int64_t sunVsmFloorDiv(int64_t x,int64_t d){
    const int64_t q=x/d,r=x%d;
    return r<0?q-1:q;
}
struct SunVsmTexelAddress {
    SunVsmPage page;
    int x=0,y=0; // local texel in light-space, positive Y up
    bool valid()const{return page.valid()&&x>=0&&y>=0&&x<128&&y<128;}
};
inline SunVsmTexelAddress sunVsmAddressTexel(const SunVsmFrame& f,int level,int64_t tx,int64_t ty){
    const auto px=sunVsmFloorDiv(tx,128),py=sunVsmFloorDiv(ty,128);
    SunVsmTexelAddress a{{level,px,py},int(tx-px*128),int(ty-py*128)};
    return f.contains(a.page)&&a.valid()?a:SunVsmTexelAddress{};
}
struct SunVsmPhysicalTexel{int x=-1,y=-1;bool valid()const{return x>=0&&y>=0;}};
inline SunVsmPhysicalTexel sunVsmPhysicalAddress(const SunVsmDepthBinding& b,
        const SunVsmTexelAddress& a,const std::array<uint8_t,4>& bytes){
    if(!b.valid()||!a.valid()||!b.frame.contains(a.page)||bytes[3]<128||bytes[2]!=0)return {};
    const int slot=int(bytes[0])+256*int(bytes[1]);
    const auto r=b.layout.pageRect(slot);
    if(!r.w)return {};
    return {r.x+a.x,b.renderTargetFlipY?r.y+127-a.y:b.layout.height()-128-r.y+a.y};
}
inline float2 sunVsmReceiverGradient(const SunVsmProjection& p,float3 normal){
    const float range=p.maxLightZ-p.minLightZ;
    if(!p.valid()||!sunVsmFinitePoint(normal)||!std::isfinite(range)||range<=0)return {};
    const float nz=dot(normal,p.towardsSun);
    if(std::abs(nz)<1.e-7f)return {};
    float2 g{dot(normal,p.right)/nz/range,dot(normal,p.up)/nz/range};
    const float slope=std::sqrt(g.x*g.x+g.y*g.y),limit=float(kSunVsmSlopeMetresPerMetre)/range;
    if(!std::isfinite(slope))return {};
    if(slope>limit){g.x*=limit/slope;g.y*=limit/slope;}
    return g;
}
// CPU reference of the split-layer union. Never multiply filtered
// visibilities: both domains must be complete at EACH positive-weight tap.
template<class StaticFetch,class DynamicFetch>
auto sunVsmUnionFetch(StaticFetch staticFetch,DynamicFetch dynamicFetch){
    return [staticFetch=std::move(staticFetch),dynamicFetch=std::move(dynamicFetch)]
        (const SunVsmTexelAddress& a,float& z)mutable{
        float x=0,y=0;
        if(!staticFetch(a,x)||!dynamicFetch(a,y)||
           !std::isfinite(x)||!std::isfinite(y)||x<0||x>1||y<0||y>1)return false;
        z=std::min(x,y);return true;
    };
}
struct SunVsmFilterResult {
    int level=-1;
    float visibility=-1; // negative = conventional cascade, NEVER treat as lit
    bool valid()const{return level>=0&&visibility>=0&&visibility<=1;}
};

// Fetch callback sees a virtual address (including the signed page) and
// returns actual normalized stored depth or false for missing/invalid data.
// A filter never averages missing taps as lit or mixes unrelated levels.
template<class Fetch>
SunVsmFilterResult sunVsmFilterLevel(const SunVsmFrame& f,int level,double x,double y,
        double depth,float2 gradient,Fetch&& fetch) {
    const double texel=sunVsmTexel(level);
    if(texel<=0||!f.valid()||!std::isfinite(x)||!std::isfinite(y)||
       !std::isfinite(depth)||depth<0||depth>1||
       !std::isfinite(gradient.x)||!std::isfinite(gradient.y))return {};
    if(!f.pageAt(x,y,level,1).valid())return {};
    const double cx=x/texel-.5,cy=y/texel-.5;
    const auto ix=int64_t(std::floor(cx)),iy=int64_t(std::floor(cy));
    double sum=0,weight=0;
    for(int j=-1;j<=2;++j)for(int i=-1;i<=2;++i){
        const int64_t tx=ix+i,ty=iy+j;
        const double wx=std::max(0.0,2-std::abs(double(tx)-cx)),
                     wy=std::max(0.0,2-std::abs(double(ty)-cy)),w=wx*wy;
        if(w<=0)continue;
        const auto a=sunVsmAddressTexel(f,level,tx,ty);
        float stored=0;
        if(!a.valid()||!fetch(a,stored)||!std::isfinite(stored)||stored<0||stored>1)return {};
        const double compare=depth+texel*(gradient.x*(double(tx)-cx)+gradient.y*(double(ty)-cy));
        sum+=(compare<=stored?1.0:0.0)*w;weight+=w;
    }
    return weight>0?SunVsmFilterResult{level,float(sum/weight)}:SunVsmFilterResult{};
}
template<class Fetch>
SunVsmFilterResult sunVsmSample(const SunVsmDepthBinding& b,const SunVsmProjection& p,
        float3 world,float3 normal,double eyeDistance,double footprint,float normalBiasTexels,Fetch&& fetch){
    if(!b.valid()||!p.valid()||p.spaceRevision!=b.frame.spaceRevision||
       !sunVsmFinitePoint(world)||!sunVsmFinitePoint(normal)||
       !std::isfinite(normalBiasTexels)||normalBiasTexels<0||normalBiasTexels>4)return {};
    const float nlen=length(normal);
    if(!std::isfinite(nlen)||nlen<1e-7f)return {};
    normal=normal*(1.f/nlen);
    const auto q=p.project(world);
    if(q.z<p.minLightZ||q.z>p.maxLightZ)return {};
    const auto selected=sunVsmSelect(b.frame,q.x,q.y,eyeDistance,footprint);
    if(!selected.page.valid())return {};
    const float2 gradient=sunVsmReceiverGradient(p,normal);
    const float range=p.maxLightZ-p.minLightZ;
    for(int l=selected.page.level;l<kSunVsmLevels&&l<selected.page.level+kSunVsmMaxFallbackLevels;++l){
        const float texel=float(sunVsmTexel(l));
        const float k=1.f-std::clamp(dot(normal,p.towardsSun),0.f,1.f);
        const auto adjusted=p.project(world+normal*(texel*normalBiasTexels*(.35f+k)));
        const double depth=(p.maxLightZ-adjusted.z)/range-.25*texel/range;
        auto r=sunVsmFilterLevel(b.frame,l,adjusted.x,adjusted.y,depth,gradient,fetch);
        if(r.valid())return r;
    }
    return {};
}
} // namespace aiverse::render
