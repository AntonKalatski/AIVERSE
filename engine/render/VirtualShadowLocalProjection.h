// Perspective projection policy for local virtual shadow maps. No camera,
// receiver or scene ownership. Coordinates use canonical Y-up UV; target
// orientation is applied only by the RHI sampling adapter.
#pragma once
#include "VirtualShadowLocalPages.h"
#include "Math3D.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace aiverse::render {
inline bool localShadowFinite(float3 p){
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}
struct LocalShadowWorldBounds {
    float3 lo{},hi{};
    bool valid()const{
        return localShadowFinite(lo)&&localShadowFinite(hi)&&
            lo.x<=hi.x&&lo.y<=hi.y&&lo.z<=hi.z;
    }
};
enum class LocalShadowCoverage : uint8_t { Invalid,Outside,Intersects };
struct LocalShadowProjection {
    VirtualShadowMapIdentity map{};
    float3 position{},forward{},up{},right{};
    float nearPlane=0,farPlane=0,halfTangent=0;
    bool valid()const{
        return map.valid()&&localShadowFinite(position)&&localShadowFinite(forward)&&
            localShadowFinite(up)&&localShadowFinite(right)&&
            std::abs(length(forward)-1.f)<.001f&&std::abs(length(up)-1.f)<.001f&&
            std::abs(length(right)-1.f)<.001f&&std::abs(dot(forward,up))<.001f&&
            std::abs(dot(forward,right))<.001f&&std::abs(dot(up,right))<.001f&&
            std::isfinite(nearPlane)&&std::isfinite(farPlane)&&std::isfinite(halfTangent)&&
            nearPlane>=.001f&&farPlane>nearPlane&&farPlane<=32768.f&&
            halfTangent>=.001f&&halfTangent<=64.f;
    }
    mat4 view()const{
        mat4 m;
        const float3 axes[]={right,up,forward*-1.f};
        for(int i=0;i<3;++i){
            m.at(i,0)=axes[i].x;m.at(i,1)=axes[i].y;m.at(i,2)=axes[i].z;
            m.at(i,3)=-dot(axes[i],position);
        }
        return m;
    }
    // Same near/far depth mapping for every page, only X/Y crop changes.
    bool matrix(bool zeroToOne,mat4& out)const{
        if(!valid())return false;
        const float h=nearPlane*halfTangent;
        const auto m=mat4::frustum(-h,h,-h,h,nearPlane,farPlane,zeroToOne)*view();
        for(float x:m.m)if(!std::isfinite(x))return false;
        out=m;return true;
    }
    bool pageMatrix(LocalShadowPage page,bool zeroToOne,mat4& out)const{
        if(!page.valid()||page.map!=map)return false;
        mat4 full;
        if(!matrix(zeroToOne,full))return false;
        // Homogeneous clip crop keeps Z and W bit-identical to full projection.
        const float n=float(kLocalShadowTiles);
        mat4 crop;
        crop.at(0,0)=n;crop.at(1,1)=n;
        crop.at(0,3)=n-1.f-2.f*float(page.x);
        crop.at(1,3)=n-1.f-2.f*float(page.y);
        const auto m=crop*full;
        for(float x:m.m)if(!std::isfinite(x))return false;
        out=m;return true;
    }
    bool receiver(float3 world,float2& uv,float& depth01)const{
        if(!localShadowFinite(world))return false;
        mat4 m;if(!matrix(true,m))return false;
        const auto q=m*float4{world.x,world.y,world.z,1};
        if(!std::isfinite(q.w)||q.w<=0||!std::isfinite(q.x)||
           !std::isfinite(q.y)||!std::isfinite(q.z))return false;
        const float x=q.x/q.w,y=q.y/q.w,z=q.z/q.w;
        if(x < -1.f||x>1.f||y < -1.f||y>1.f||z<0||z>1)return false;
        uv={x*.5f+.5f,y*.5f+.5f};depth01=z;return true;
    }
    // Conservative AABB clipping: reject only if all corners lie strictly
    // outside a common homogeneous plane. If the near plane cuts the box,
    // use full map coverage rather than dividing behind the light.
    LocalShadowCoverage projectBounds(const LocalShadowWorldBounds& box,LocalShadowBounds& out)const{
        out={};
        mat4 m;if(!box.valid()||!matrix(true,m))return LocalShadowCoverage::Invalid;
        std::array<float4,8> corners{};
        unsigned outside=63;bool nearCross=false;
        for(int i=0;i<8;++i){
            const auto v=m*float4{i&1?box.hi.x:box.lo.x,i&2?box.hi.y:box.lo.y,i&4?box.hi.z:box.lo.z,1};
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)||!std::isfinite(v.w))
                return LocalShadowCoverage::Invalid;
            corners[size_t(i)]=v;
            const double e=1e-4*(1.+std::max({std::abs(double(v.x)),std::abs(double(v.y)),
                std::abs(double(v.z)),std::abs(double(v.w))}));
            unsigned mask=0;
            if(double(v.x)+v.w < -e)mask|=1;
            if(double(v.w)-v.x < -e)mask|=2;
            if(double(v.y)+v.w < -e)mask|=4;
            if(double(v.w)-v.y < -e)mask|=8;
            if(v.z < -e)mask|=16;
            if(double(v.w)-v.z < -e)mask|=32;
            outside&=mask;
            nearCross|=v.w<=nearPlane||v.z<=e;
        }
        if(outside)return LocalShadowCoverage::Outside;
        if(nearCross){out={map,0,0,1,1};return LocalShadowCoverage::Intersects;}
        LocalShadowBounds b{map,1e30,1e30,-1e30,-1e30};
        for(const auto& v:corners){
            const double u=.5+.5*double(v.x)/v.w,y=.5+.5*double(v.y)/v.w;
            b.minX=std::min(b.minX,u);b.maxX=std::max(b.maxX,u);
            b.minY=std::min(b.minY,y);b.maxY=std::max(b.maxY,y);
        }
        // Conservative one-texel slack at grazing boundaries.
        constexpr double e=1./(kLocalShadowTiles*kVirtualShadowPageTexels);
        b.minX=std::clamp(b.minX-e,0.,1.);b.maxX=std::clamp(b.maxX+e,0.,1.);
        b.minY=std::clamp(b.minY-e,0.,1.);b.maxY=std::clamp(b.maxY+e,0.,1.);
        if(!b.valid())return LocalShadowCoverage::Invalid;
        out=b;return LocalShadowCoverage::Intersects;
    }
};

inline bool localShadowMakeProjection(VirtualShadowMapIdentity map,float3 position,
        float3 direction,float3 referenceUp,float nearPlane,float farPlane,float halfTangent,
        LocalShadowProjection& out){
    out={};
    if(!map.valid()||!localShadowFinite(position)||!localShadowFinite(direction)||
       !localShadowFinite(referenceUp)||!std::isfinite(length(direction))||length(direction)<1e-6f)
        return false;
    const auto f=normalize(direction),side=cross(f,referenceUp);
    if(!std::isfinite(length(side))||length(side)<1e-6f)return false;
    const auto r=normalize(side);
    LocalShadowProjection p{map,position,f,cross(r,f),r,nearPlane,farPlane,halfTangent};
    if(!p.valid())return false;
    out=p;return true;
}
inline bool localShadowSpotProjection(VirtualShadowMapIdentity map,float3 position,
        float3 direction,float cosOuter,float nearPlane,float farPlane,LocalShadowProjection& out){
    out={};
    if(map.kind!=VirtualShadowLightKind::Spot||!std::isfinite(cosOuter)||
       cosOuter<=0||cosOuter>=1||!localShadowFinite(direction)||length(direction)<1e-6f)return false;
    const auto f=normalize(direction);
    const auto up=std::abs(f.y)>.99f?float3{0,0,1}:float3{0,1,0};
    const float tangent=std::sqrt(std::max(0.f,1.f-cosOuter*cosOuter))/cosOuter;
    return localShadowMakeProjection(map,position,f,up,nearPlane,farPlane,tangent,out);
}
// Canonical face order +X,-X,+Y,-Y,+Z,-Z. The same basis must be used
// by future receiver shaders; there is no hardware cubemap orientation dependency.
inline bool localShadowPointProjection(VirtualShadowMapIdentity map,float3 position,
        float nearPlane,float farPlane,LocalShadowProjection& out){
    out={};
    if(map.kind!=VirtualShadowLightKind::Point||map.face>=6)return false;
    constexpr float3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    constexpr float3 ups[]={{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
    return localShadowMakeProjection(map,position,directions[map.face],ups[map.face],
        nearPlane,farPlane,1.f,out);
}
inline int localShadowPointFace(float3 delta){
    if(!localShadowFinite(delta))return -1;
    const float x=std::abs(delta.x),y=std::abs(delta.y),z=std::abs(delta.z);
    if(std::max({x,y,z})<=0)return -1;
    if(x>=y&&x>=z)return delta.x>=0?0:1;
    if(y>=z)return delta.y>=0?2:3;
    return delta.z>=0?4:5;
}
} // namespace aiverse::render
