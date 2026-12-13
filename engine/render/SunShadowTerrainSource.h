// Exact CPU-side contract for the native terrain vertex layout and CDLOD
// position morph. No GPU shadow admission is implied by these bounds.
#pragma once
#include "SunShadowProjection.h"
#include <cstddef>
#include <atomic>
#include <array>
#include <limits>
#include <optional>

namespace aiverse::render {
inline constexpr uint32_t kSunVsmTerrainVertexStride=36;
inline constexpr uint32_t kSunVsmTerrainMorphOffset=28;

// Both endpoints matter, including skirts and the apron. The colour vertex
// shader interpolates only Y using a clamped, per-vertex camera distance.
template<class Vertices,class Indices>
std::optional<SunVsmWorldBounds> sunVsmTerrainMorphBounds(
        const Vertices& vertices,const Indices& indices) {
    if(vertices.empty()||indices.empty()||indices.size()%3||
       vertices.size()>std::numeric_limits<uint32_t>::max()||
       indices.size()>std::numeric_limits<uint32_t>::max())return {};
    for(auto i:indices)if(size_t(i)>=vertices.size())return {};
    SunVsmWorldBounds b{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
    for(const auto& v:vertices){
        const float3 p=v.pos,q{p.x,v.morph[0],p.z};
        if(!sunVsmFinitePoint(p)||!sunVsmFinitePoint(q))return {};
        b.lo=min3(b.lo,min3(p,q));b.hi=max3(b.hi,max3(p,q));
    }
    if(!b.valid())return {};
    return b;
}

struct SunVsmTerrainMorphState {
    float3 eye{};
    float start=0,end=0;
    bool valid()const {
        return sunVsmFinitePoint(eye)&&std::isfinite(start)&&std::isfinite(end)&&
            start>=0&&end>start&&std::isfinite(end-start);
    }
    // CPU reference of the native vertex shader, not a substitute for the
    // GPU raster. Eye is the primary colour camera, never the light camera.
    float3 position(float3 p,float nextHeight)const {
        const float k=std::clamp((length(eye-p)-start)/std::max(end-start,.001f),0.f,1.f);
        p.y=p.y*(1.f-k)+nextHeight*k;
        return p;
    }
};
// The fixed-base lane uses existing unmorphed vertices and a sentinel
// range far beyond the bounded finite world. No new GPU vertex format.
inline SunVsmTerrainMorphState sunVsmFixedTerrainMorph(){return {{},1e9f,2e9f};}
inline bool sunVsmFixedTerrainEye(float3 eye){
    return sunVsmFinitePoint(eye)&&std::max({std::abs(eye.x),std::abs(eye.y),std::abs(eye.z)})<=kSunVsmFiniteWorldLimit;
}
inline bool sunVsmIsFixedTerrainMorph(const std::array<float,5>& m){
    return m==std::array<float,5>{0,0,0,1e9f,2e9f};
}
// Never recycle the identity of an uploaded LOD, even when GPU handles
// are recycled or an unpublished candidate is discarded.
inline uint64_t nextSunVsmTerrainUpload()noexcept {
    static std::atomic<uint64_t> next{1};
    auto n=next.load(std::memory_order_relaxed);
    while(n!=std::numeric_limits<uint64_t>::max()){
        if(next.compare_exchange_weak(n,n+1,std::memory_order_relaxed))return n;
    }
    return 0;
}
struct SunVsmTerrainLodChoice {
    int level=0;
    SunVsmTerrainMorphState morph{};
};
// Shared colour/caster selection, based on the distance to the chunk AABB.
// Preserve the original thresholds even if a prepared frame selects a
// different resident LOD. Changing thresholds would change the surface.
inline SunVsmTerrainLodChoice sunVsmTerrainLodChoice(
        float3 eye,float3 lo,float3 hi,int levels,float range){
    SunVsmTerrainLodChoice choice{0,{eye,1e9f,2e9f}};
    if(levels>1){
        const float3 q=max3(lo,min3(eye,hi));
        const float d=length(q-eye);
        while(choice.level+1<levels&&d>=range){++choice.level;range*=2;}
        if(choice.level+1<levels){choice.morph.start=range*.75f;choice.morph.end=range;}
    }
    return choice;
}
template<class Resident>
int sunVsmTerrainResidentLevel(int desired,int levels,const Resident& resident){
    if(desired<0||desired>=levels)return -1;
    int k=desired;
    while(k+1<levels&&!resident(k))++k;
    if(!resident(k))while(k>0&&!resident(k))--k;
    return resident(k)?k:-1;
}
} // namespace aiverse::render
