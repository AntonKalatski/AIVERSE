#pragma once
// Stage 20P4a: bounded immutable face-page BVH. Geometry uses the dual
// chart basis and outward-expanded metric halfplanes, not raw UV bounds.
#include "engine/spatial/MedianSplitHierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>

namespace aiverse::render::macro {
inline constexpr uint32_t maxSurfaceRayVirtualFaces=128;
inline constexpr uint32_t maxSurfaceRayVirtualNodes=2u*maxSurfaceRayVirtualFaces-1u;
inline constexpr uint32_t maxSurfaceRayVirtualNodeVisits=64,maxSurfaceRayVirtualFaceVisits=16;
inline constexpr uint32_t maxSurfaceRayVirtualSites=1024;
inline constexpr double surfaceRayVirtualEdgePad=.00005;
using VirtualVec3=std::array<double,3>;
struct SurfaceRayVirtualFaceInput {
    VirtualVec3 origin{},u{},v{},n{};
    std::array<std::array<double,2>,3> metres{};
};
struct SurfaceRayVirtualBounds {std::array<float,3> lo{},hi{};};
struct SurfaceRayVirtualNode {SurfaceRayVirtualBounds bounds{};uint32_t skip=0,face=0;}; // face+1; 0 internal
struct SurfaceRayVirtualBvh {std::array<SurfaceRayVirtualNode,maxSurfaceRayVirtualNodes> nodes{};uint32_t count=0;};
inline VirtualVec3 virtualCross(VirtualVec3 a,VirtualVec3 b)noexcept{
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
inline double virtualDot(VirtualVec3 a,VirtualVec3 b)noexcept{return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline bool virtualFinite(VirtualVec3 a)noexcept{return std::isfinite(a[0])&&std::isfinite(a[1])&&std::isfinite(a[2]);}
inline bool validSurfaceRayVirtualBounds(const SurfaceRayVirtualBounds& b)noexcept{
    for(uint32_t k=0;k<3;++k)if(!std::isfinite(b.lo[k])||!std::isfinite(b.hi[k])||b.lo[k]>b.hi[k])return false;
    return true;
}
inline bool surfaceRayVirtualExpandedBounds(const SurfaceRayVirtualFaceInput& f,SurfaceRayVirtualBounds& out)noexcept{
    out={};
    if(!virtualFinite(f.origin)||virtualDot(f.origin,f.origin)>1.||!virtualFinite(f.u)||!virtualFinite(f.v)||!virtualFinite(f.n))return false;
    for(const auto& a:{f.u,f.v,f.n})if(std::abs(virtualDot(a,a)-1.)>1e-4)return false;
    if(std::abs(virtualDot(f.u,f.v))>1e-4||std::abs(virtualDot(f.u,f.n))>1e-4||std::abs(virtualDot(f.v,f.n))>1e-4)return false;
    const auto du=virtualCross(f.v,f.n),dv=virtualCross(f.n,f.u);
    const double det=virtualDot(f.u,du);
    if(!(std::abs(det)>.999))return false;
    for(const auto& m:f.metres)for(double q:m)if(!std::isfinite(q)||std::abs(q)>1.)return false;
    const auto& a=f.metres[0];const auto& b=f.metres[1];const auto& c=f.metres[2];
    const double area=std::abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]));
    std::array<double,3> edges{},weights{};double sum=0.,maxEdge=0.;
    for(uint32_t i=0;i<3;++i){const auto& x=f.metres[(i+1u)%3u];const auto& y=f.metres[(i+2u)%3u];edges[i]=std::hypot(x[0]-y[0],x[1]-y[1]);maxEdge=std::max(maxEdge,edges[i]);}
    if(!(maxEdge>0.&&area/maxEdge>=1e-6&&maxEdge*maxEdge/area<=64.))return false;
    // lambda_i >= -pad / altitude_i. The expanded triangle vertices are
    // (1+sum k)*v_i - sum(k_j*v_j); map via the exact dual basis.
    std::array<double,2> shift{};
    for(uint32_t i=0;i<3;++i){weights[i]=surfaceRayVirtualEdgePad*edges[i]/area;sum+=weights[i];for(uint32_t k=0;k<2;++k)shift[k]+=weights[i]*f.metres[i][k];}
    VirtualVec3 lo{1e9,1e9,1e9},hi{-1e9,-1e9,-1e9};
    for(const auto& m:f.metres){
        const double x=(1.+sum)*m[0]-shift[0],y=(1.+sum)*m[1]-shift[1];
        for(uint32_t k=0;k<3;++k){const double p=f.origin[k]+(du[k]*x+dv[k]*y)/det;lo[k]=std::min(lo[k],p);hi[k]=std::max(hi[k],p);}
    }
    for(uint32_t k=0;k<3;++k){out.lo[k]=std::nextafter(float(lo[k]-1e-6),-std::numeric_limits<float>::infinity());out.hi[k]=std::nextafter(float(hi[k]+1e-6),std::numeric_limits<float>::infinity());}
    return validSurfaceRayVirtualBounds(out);
}
inline bool buildSurfaceRayVirtualBvh(std::span<const SurfaceRayVirtualBounds> faces,SurfaceRayVirtualBvh& out)noexcept{
    out={};if(faces.empty()||faces.size()>maxSurfaceRayVirtualFaces)return false;
    std::array<uint32_t,maxSurfaceRayVirtualFaces> ids{};
    for(uint32_t i=0;i<faces.size();++i){if(!validSurfaceRayVirtualBounds(faces[i]))return false;ids[i]=i;}
    // SPATIUM median-split hierarchy: one face per leaf, longest-axis split by
    // bounds centre (ties by face id), preorder nodes with skip links.
    struct Ops{
        std::span<const SurfaceRayVirtualBounds> faces;
        std::array<uint32_t,maxSurfaceRayVirtualFaces>& ids;
        SurfaceRayVirtualBvh& out;
        uint32_t open(uint32_t first,uint32_t count,uint32_t)noexcept{
            const uint32_t at=out.count++;auto& node=out.nodes[at];node.bounds=faces[ids[first]];
            for(uint32_t i=first+1;i<first+count;++i)for(uint32_t k=0;k<3;++k){node.bounds.lo[k]=std::min(node.bounds.lo[k],faces[ids[i]].lo[k]);node.bounds.hi[k]=std::max(node.bounds.hi[k],faces[ids[i]].hi[k]);}
            return at;
        }
        bool leaf(uint32_t at,uint32_t first,uint32_t count)noexcept{
            if(count!=1)return false;
            out.nodes[at].face=ids[first]+1u;out.nodes[at].skip=out.count;return true;
        }
        auto less(uint32_t at,uint32_t,uint32_t)const noexcept{
            const auto& bounds=out.nodes[at].bounds;uint32_t axis=0;
            for(uint32_t k=1;k<3;++k)if(double(bounds.hi[k])-bounds.lo[k]>double(bounds.hi[axis])-bounds.lo[axis])axis=k;
            return [f=faces,axis](uint32_t a,uint32_t b){const double x=double(f[a].lo[axis])+f[a].hi[axis],y=double(f[b].lo[axis])+f[b].hi[axis];return x==y?a<b:x<y;};
        }
        void inner(uint32_t at,uint32_t,uint32_t)noexcept{out.nodes[at].skip=out.count;}
    } ops{faces,ids,out};
    spatial::buildMedianSplitHierarchy(std::span<uint32_t>(ids.data(),faces.size()),spatial::MedianPartition::Sort,ops);
    return out.count==2u*faces.size()-1u;
}
// Infinite-line broad phase: if ANY cross-product component excludes the
// expanded box, the line cannot hit it. No near-parallel division.
inline bool surfaceRayVirtualLineCouldHit(const SurfaceRayVirtualBounds& b,VirtualVec3 middle,VirtualVec3 toward,double slack)noexcept{
    if(!validSurfaceRayVirtualBounds(b)||!virtualFinite(middle)||!virtualFinite(toward)||!(slack>=0.&&std::isfinite(slack)))return true;
    VirtualVec3 d{},half{};for(uint32_t k=0;k<3;++k){d[k]=(double(b.lo[k])+b.hi[k])*.5-middle[k];half[k]=(double(b.hi[k])-b.lo[k])*.5;}
    const auto separation=virtualCross(d,toward);
    for(uint32_t k=0;k<3;++k){const uint32_t i=(k+1)%3,j=(k+2)%3;const double r=half[i]*std::abs(toward[j])+half[j]*std::abs(toward[i]);if(std::abs(separation[k])>r+slack)return false;}
    return true;
}
} // namespace aiverse::render::macro
