// Local-light sampling contract; negative visibility means use the host's
// conventional shadow, never assume a missing page is lit.
#pragma once
#include "VirtualShadowLocalRaster.h"
#include <array>
#include <cmath>

namespace aiverse::render {
inline constexpr int kLocalShadowResolution=kLocalShadowTiles*kVirtualShadowPageTexels;
struct alignas(16) LocalShadowSampleFace {
    float4 right{},up{},forward{},params{}; // near,far,halfTangent,layer (-1 absent)
};
struct alignas(16) LocalShadowSampleUniforms {
    float4 position{}; // xyz, kind (0 disabled, 1 spot, 2 point)
    float4 layout{}; // columns, rows, capacity, flipY
    std::array<LocalShadowSampleFace,6> faces{};
};
static_assert(sizeof(LocalShadowSampleUniforms)==26*16);
inline bool localShadowSamePosition(float3 a,float3 b){
    return a.x==b.x&&a.y==b.y&&a.z==b.z;
}
inline bool localShadowPackSampling(const LocalShadowRasterBank::Binding& b,
        const LocalShadowProjectionSet& set,uint64_t light,uint64_t lifetime,
        uint64_t fence,LocalShadowSampleUniforms& out,
        ShadowSourceOwner owner=ShadowSourceOwner::Legacy){
    out={};
    if(!b.valid()||b.split()||!set.valid()||!light||!lifetime||b.frameFence!=fence||
       b.frame.maps!=set.frame.maps)return false;
    LocalShadowSampleUniforms u{};
    for(auto& face:u.faces)face.params.w=-1;
    const LocalShadowProjection* first=nullptr;
    unsigned mask=0;
    for(size_t layer=0;layer<set.frame.maps.size();++layer){
        const auto& id=set.frame.maps[layer];
        if(!id.valid()||id.owner!=owner||id.light!=light||id.lifetime!=lifetime)continue;
        const auto& p=set.projections[layer];
        if(first&&(p.map.kind!=first->map.kind||!localShadowSamePosition(p.position,first->position)||
           p.nearPlane!=first->nearPlane||p.farPlane!=first->farPlane))return false;
        if(!first)first=&p;
        if(id.kind==VirtualShadowLightKind::Point){
            LocalShadowProjection canonical;
            if(!localShadowPointProjection(id,p.position,p.nearPlane,p.farPlane,canonical)||
               !localShadowSameProjection(p,canonical))return false;
        }
        auto& f=u.faces[id.face];
        f.right={p.right.x,p.right.y,p.right.z,0};
        f.up={p.up.x,p.up.y,p.up.z,0};
        f.forward={p.forward.x,p.forward.y,p.forward.z,0};
        f.params={p.nearPlane,p.farPlane,p.halfTangent,float(layer)};
        mask|=1u<<id.face;
    }
    if(!first||mask!=(first->map.kind==VirtualShadowLightKind::Point?63u:1u))return false;
    u.position={first->position.x,first->position.y,first->position.z,
        first->map.kind==VirtualShadowLightKind::Point?2.f:1.f};
    u.layout={float(b.layout.columns),float(b.layout.rows),float(b.layout.capacity),
        b.renderTargetFlipY?1.f:0.f};
    out=u;return true;
}
inline float3 localShadowXYZ(float4 x){return {x.x,x.y,x.z};}
struct LocalShadowTap{
    int layer=-1,x=-1,y=-1; // absolute virtual texel, Y-up
    float depth=0;
    bool valid()const{return layer>=0&&layer<kLocalShadowLayers&&x>=0&&y>=0&&
        x<kLocalShadowResolution&&y<kLocalShadowResolution&&std::isfinite(depth)&&depth>=0&&depth<=1;}
};
inline bool localShadowProjectDelta(const LocalShadowSampleFace& f,float3 d,float2& uv,float& depth){
    const float z=dot(localShadowXYZ(f.forward),d);
    const float n=f.params.x,far=f.params.y,t=f.params.z;
    if(f.params.w<0||!(z>=n&&z<=far&&n>0&&far>n&&t>0))return false;
    uv={.5f+.5f*dot(localShadowXYZ(f.right),d)/(z*t),
        .5f+.5f*dot(localShadowXYZ(f.up),d)/(z*t)};
    depth=far/(far-n)*(1.f-n/z);
    return std::isfinite(uv.x)&&std::isfinite(uv.y)&&std::isfinite(depth);
}
// Each point tap is reprojected along its cube ray at the receiver's
// radial distance. Compare in the destination face's perspective depth.
// Spot taps beyond the map return unavailable (whole-filter fallback).
inline LocalShadowTap localShadowFilterTap(const LocalShadowSampleUniforms& u,
        int face,int x,int y,float radius,float centerDepth){
    if(face<0||face>=6)return {};
    const auto& src=u.faces[size_t(face)];
    int target=face;
    float depth=centerDepth;
    if(u.position.w==2.f){
        const float a=2.f*(float(x)+.5f)/kLocalShadowResolution-1.f;
        const float b=2.f*(float(y)+.5f)/kLocalShadowResolution-1.f;
        const auto ray=localShadowXYZ(src.forward)+localShadowXYZ(src.right)*a+localShadowXYZ(src.up)*b;
        target=localShadowPointFace(ray);
        if(target<0)return {};
        float2 uv{};
        if(!localShadowProjectDelta(u.faces[size_t(target)],normalize(ray)*radius,uv,depth))return {};
        // On the original face retain the exact integer tap address.
        if(target!=face){
            x=std::clamp(int(uv.x*kLocalShadowResolution),0,kLocalShadowResolution-1);
            y=std::clamp(int(uv.y*kLocalShadowResolution),0,kLocalShadowResolution-1);
        }
    }
    LocalShadowTap tap{int(u.faces[size_t(target)].params.w),x,y,depth};
    return tap.valid()?tap:LocalShadowTap{};
}
struct LocalShadowPhysicalTexel{int x=-1,y=-1;bool valid()const{return x>=0&&y>=0;}};
inline LocalShadowPhysicalTexel localShadowPhysicalAddress(const LocalShadowRasterBank::Binding& b,
        const LocalShadowTap& t,const std::array<uint8_t,4>& bytes){
    if(!b.valid()||!t.valid()||!b.frame.maps[size_t(t.layer)].valid()||bytes[3]<128||bytes[2]!=0)return {};
    const auto rect=b.layout.pageRect(int(bytes[0])+256*int(bytes[1]));
    if(!rect.w)return {};
    const int x=t.x%128,y=t.y%128;
    return {rect.x+x,b.renderTargetFlipY?rect.y+127-y:b.layout.height()-128-rect.y+y};
}
template<class Fetch>
float localShadowVisibility(const LocalShadowSampleUniforms& u,float3 world,float bias,Fetch&& fetch){
    if((u.position.w!=1.f&&u.position.w!=2.f)||!localShadowFinite(world)||
       !std::isfinite(bias)||bias<0||bias>.05f)return -1;
    const auto delta=world-localShadowXYZ(u.position);
    const int face=u.position.w==2.f?localShadowPointFace(delta):0;
    if(face<0)return -1;
    float2 uv{};float depth=0;
    if(!localShadowProjectDelta(u.faces[size_t(face)],delta,uv,depth)||
       uv.x<0||uv.x>1||uv.y<0||uv.y>1)return -1;
    const float radius=length(delta);
    if(!std::isfinite(radius))return -1;
    const float cx=uv.x*kLocalShadowResolution-.5f,cy=uv.y*kLocalShadowResolution-.5f;
    const int ix=int(std::floor(cx)),iy=int(std::floor(cy));
    float result=0,weight=0;
    for(int j=-1;j<=2;++j)for(int i=-1;i<=2;++i){
        const int x=ix+i,y=iy+j;
        const float w=std::max(0.f,2.f-std::abs(float(x)-cx))*std::max(0.f,2.f-std::abs(float(y)-cy));
        if(w<=0)continue;
        const auto tap=localShadowFilterTap(u,face,x,y,radius,depth);
        float stored=0;
        if(!tap.valid()||!fetch(tap,stored)||!std::isfinite(stored)||stored<0||stored>1)return -1;
        result+=(tap.depth-bias<=stored?1.f:0.f)*w;weight+=w;
    }
    return weight>0?result/weight:-1;
}
} // namespace aiverse::render
