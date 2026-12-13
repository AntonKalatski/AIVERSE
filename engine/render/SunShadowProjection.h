// Camera-independent directional-light axes and shared page depth encoding.
// Finite-world reference path: an explicit complete caster envelope is
// required before a raster consumer may certify pages. No frustum-fitted Z.
#pragma once
#include "SunShadowAudience.h"
#include "Math3D.h"
#include "SunShadowClipmap.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace aiverse::render {
inline constexpr float kSunVsmFiniteWorldLimit = 8192.f;

inline bool sunVsmFinitePoint(float3 p) {
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}
inline bool sunVsmSamePoint(float3 a,float3 b) {
    return a.x==b.x&&a.y==b.y&&a.z==b.z;
}
struct SunVsmWorldBounds {
    float3 lo{},hi{};
    bool valid() const {
        return sunVsmFinitePoint(lo)&&sunVsmFinitePoint(hi)&&
            lo.x<=hi.x&&lo.y<=hi.y&&lo.z<=hi.z&&
            std::max({std::abs(lo.x),std::abs(lo.y),std::abs(lo.z),
                      std::abs(hi.x),std::abs(hi.y),std::abs(hi.z)})<=kSunVsmFiniteWorldLimit;
    }
};
// Host-side finite envelope builder. It is not a completeness certificate:
// each source owner must enumerate every possible caster/receiver and
// retain its immutable resources. A single invalid source poisons the
// builder; never publish a partial envelope after an omitted source.
class SunVsmEnvelopeBuilder {
public:
    bool append(const SunVsmWorldBounds& local,const mat4& world=mat4{}) {
        if(failed_)return false;
        if(count_>=65536||!local.valid())return reject();
        for(float x:world.m)if(!std::isfinite(x))return reject();
        if(world.m[3]!=0||world.m[7]!=0||world.m[11]!=0||world.m[15]!=1)return reject();
        SunVsmWorldBounds b{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
        for(int i=0;i<8;++i){
            const auto p=world.transformPoint({i&1?local.hi.x:local.lo.x,
                i&2?local.hi.y:local.lo.y,i&4?local.hi.z:local.lo.z});
            if(!sunVsmFinitePoint(p))return reject();
            b.lo=min3(b.lo,p);b.hi=max3(b.hi,p);
        }
        if(!b.valid())return reject();
        if(count_){bounds_.lo=min3(bounds_.lo,b.lo);bounds_.hi=max3(bounds_.hi,b.hi);}
        else bounds_=b;
        ++count_;return true;
    }
    bool reject(){failed_=true;return false;}
    bool finish(SunVsmWorldBounds& out)const{
        if(failed_||!count_||!bounds_.valid())return false;
        // A composed node transform can round differently than a model AABB
        // transformed in two steps. Keep a centimetre of conservative slack.
        const float3 margin{.01f,.01f,.01f},limit{kSunVsmFiniteWorldLimit,kSunVsmFiniteWorldLimit,kSunVsmFiniteWorldLimit};
        out={max3(bounds_.lo-margin,limit*-1.f),min3(bounds_.hi+margin,limit)};return out.valid();
    }
    size_t count()const{return count_;}
private:
    SunVsmWorldBounds bounds_{};
    size_t count_=0;
    bool failed_=false;
};
struct SunVsmProjection {
    float3 right{},up{},towardsSun{};
    float minLightZ=0,maxLightZ=0;
    uint64_t worldEpoch=0,spaceRevision=0;
    SunVsmAudience audience{};
    bool valid() const {return worldEpoch&&spaceRevision&&audience.valid()&&maxLightZ>minLightZ;}
    float3 project(float3 p)const {
        return {dot(right,p),dot(up,p),dot(towardsSun,p)};
    }
    SunVsmFrame frameAt(float3 focus)const {
        if(!valid()||!sunVsmFinitePoint(focus))return {};
        const auto p=project(focus);
        return SunVsmFrame::at(p.x,p.y,spaceRevision);
    }
    float depth01(float3 p)const {
        return valid()?(maxLightZ-project(p).z)/(maxLightZ-minLightZ):-1.f;
    }
    // Same depth normalization for every level/page. Absolute XY lattice,
    // positive Y up in light space; API handles native clip depth convention.
    bool pageMatrix(SunVsmPage page,bool zeroToOne,mat4& out)const {
        if(!valid()||!page.valid())return false;
        const double s=sunVsmPageSpan(page.level);
        const float l=float(double(page.x)*s),r=float(double(page.x+1)*s);
        const float b=float(double(page.y)*s),t=float(double(page.y+1)*s);
        if(!std::isfinite(l)||!std::isfinite(r)||!std::isfinite(b)||!std::isfinite(t)||
           !(l<r&&b<t)||std::max({std::abs(l),std::abs(r),std::abs(b),std::abs(t)})>32768.f)
            return false;
        mat4 view;
        const float3 axes[]={right,up,towardsSun};
        for(int i=0;i<3;++i){
            view.at(i,0)=axes[i].x;view.at(i,1)=axes[i].y;view.at(i,2)=axes[i].z;
        }
        out=mat4::ortho(l,r,b,t,-maxLightZ,-minLightZ,zeroToOne)*view;
        return true;
    }
    SunVsmBounds projectBounds(const SunVsmWorldBounds& box)const {
        if(!valid()||!box.valid())return {1,1,0,0};
        SunVsmBounds b{1e30,1e30,-1e30,-1e30};
        for(int i=0;i<8;++i){
            const auto p=project({i&1?box.hi.x:box.lo.x,i&2?box.hi.y:box.lo.y,i&4?box.hi.z:box.lo.z});
            b.minX=std::min(b.minX,double(p.x));b.maxX=std::max(b.maxX,double(p.x));
            b.minY=std::min(b.minY,double(p.y));b.maxY=std::max(b.maxY,double(p.y));
        }
        // Cover rounding at grazing page boundaries.
        constexpr double margin=0.004;
        b.minX-=margin;b.minY-=margin;b.maxX+=margin;b.maxY+=margin;
        return b;
    }
};

class SunVsmProjectionTracker {
public:
    const SunVsmProjection& projection()const{return projection_;}
    void invalidate(){projection_={};}
    // Bounds are scene/caster bounds, not moving camera bounds. Padding and
    // 64m snapping allow motion within the declared envelope. Changes in
    // light basis, normalized depth interval or scene epoch invalidate.
    bool update(float3 sun,const SunVsmWorldBounds& box,uint64_t epoch,SunVsmAudience audience={}) {
        if(!epoch||!audience.valid()||!box.valid()||!sunVsmFinitePoint(sun)||length(sun)<1e-6f||
           !std::isfinite(length(sun))){invalidate();return false;}
        SunVsmProjection next;
        next.towardsSun=normalize(sun);
        const float3 reference=std::abs(next.towardsSun.y)>.99f?float3{0,0,1}:float3{0,1,0};
        next.right=normalize(cross(-next.towardsSun,reference));
        next.up=cross(next.right,-next.towardsSun);
        float lo=1e30f,hi=-1e30f;
        for(int i=0;i<8;++i){
            const float3 p{i&1?box.hi.x:box.lo.x,i&2?box.hi.y:box.lo.y,i&4?box.hi.z:box.lo.z};
            const float z=dot(next.towardsSun,p);
            lo=std::min(lo,z);hi=std::max(hi,z);
        }
        next.minLightZ=std::floor((lo-8.f)/64.f)*64.f;
        next.maxLightZ=std::ceil((hi+8.f)/64.f)*64.f;
        next.worldEpoch=epoch;next.audience=audience;
        if(projection_.valid()&&projection_.worldEpoch==epoch&&projection_.audience==audience&&
           sunVsmSamePoint(projection_.towardsSun,next.towardsSun)&&
           sunVsmSamePoint(projection_.right,next.right)&&sunVsmSamePoint(projection_.up,next.up)&&
           projection_.minLightZ==next.minLightZ&&projection_.maxLightZ==next.maxLightZ)
            return true;
        if(revision_==std::numeric_limits<uint64_t>::max()){invalidate();return false;}
        next.spaceRevision=++revision_;
        projection_=next;
        return true;
    }
private:
    uint64_t revision_=0;
    SunVsmProjection projection_;
};

inline bool sunVsmReconstructReceiver(const mat4& inverseViewProj,float2 uv,
                                      float depth,bool zeroToOne,float3& world) {
    if(!std::isfinite(uv.x)||!std::isfinite(uv.y)||!std::isfinite(depth)||depth<0||depth>=1)
        return false;
    const auto p=inverseViewProj*float4{uv.x*2-1,uv.y*2-1,zeroToOne?depth:2*depth-1,1};
    if(!std::isfinite(p.w)||p.w<=1e-8f)return false;
    world={p.x/p.w,p.y/p.w,p.z/p.w};
    return sunVsmFinitePoint(world);
}
inline double sunVsmLightPlaneDistance(float3 a,float3 b) {
    const double x=double(a.x)-b.x,y=double(a.y)-b.y;
    return std::sqrt(x*x+y*y);
}
// Equal-depth adjacent-pixel footprint: stable even at silhouette
// discontinuities. The sampling shader must use this same metric.
inline SunVsmSelection sunVsmReceiverSelection(const SunVsmProjection& p,
        const SunVsmFrame& f,const mat4& inverseViewProj,float3 eye,float2 uv,
        float depth,int width,int height,bool zeroToOne) {
    if(!p.valid()||p.spaceRevision!=f.spaceRevision||width<1||height<1||
       !sunVsmFinitePoint(eye))return {};
    float3 w,wx,wy;
    if(!sunVsmReconstructReceiver(inverseViewProj,uv,depth,zeroToOne,w)||
       !sunVsmReconstructReceiver(inverseViewProj,{uv.x+1.f/width,uv.y},depth,zeroToOne,wx)||
       !sunVsmReconstructReceiver(inverseViewProj,{uv.x,uv.y+1.f/height},depth,zeroToOne,wy))
        return {};
    const auto q=p.project(w);
    if(q.z<p.minLightZ||q.z>p.maxLightZ)return {};
    const double footprint=std::max(sunVsmLightPlaneDistance(q,p.project(wx)),
                                    sunVsmLightPlaneDistance(q,p.project(wy)));
    return sunVsmSelect(f,q.x,q.y,length(w-eye),footprint);
}
} // namespace aiverse::render
