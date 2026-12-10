#pragma once
#include "GpuWideBvhTypes.h"
#include "GpuRayQuery.h"
#include <cmath>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Shape casts (SPATIUM stage 45): sweep a box with half extents `extent`
// rounded by `radius` (radius only = sphere cast, extent only = box cast,
// both = rounded box) along origin + t*dir, t in [tMin,tMax], against boxes.
// The swept shape hits box B exactly when the centre ray hits the Minkowski
// sum (B grown by extent) + sphere(radius): a rounded box, the union of three
// boxes grown by radius along one axis each, twelve edge cylinders and eight
// corner spheres. The entry time is the smallest entry time over those convex
// pieces (cylinder caps lie inside the corner spheres, so only their lateral
// surface is tested). A shape that starts overlapping a box hits at tMin.
// Closest hit wins, ties keep the lowest original index.
//
// CPU: shapeCastReference (brute force) and shapeCastPacket (the wide BVH
// packet of GpuRayQuery, nodes grown by extent+radius). GPU twin:
// GpuShapeCast.h, the same float formulas on Metal/Vulkan/GLES.
struct alignas(16) GpuShape {
    std::array<float,4> origin{}; // xyz, w = tMin
    std::array<float,4> dir{};    // xyz, w = tMax
    std::array<float,4> extent{}; // xyz half extents (>= 0), w = radius (>= 0)
};
static_assert(sizeof(GpuShape)==48);
using GpuShapeHit=GpuRayHit;

namespace shape_cast_detail {
// Entry time of the ray into a sphere / the lateral surface of an
// axis-aligned cylinder; returns false if none in [tMin,tMax].
inline bool sphereEntry(const std::array<float,3>& o,const std::array<float,3>& d,const std::array<float,3>& c,float r,
                        float tMin,float tMax,float& t){
    const float ox=o[0]-c[0],oy=o[1]-c[1],oz=o[2]-c[2];
    const float cc=ox*ox+oy*oy+oz*oz-r*r;
    if(cc<=0){t=tMin;return true;}
    const float a=d[0]*d[0]+d[1]*d[1]+d[2]*d[2];
    if(!(a>0))return false;
    const float b=ox*d[0]+oy*d[1]+oz*d[2];
    if(b>=0)return false;
    const float disc=b*b-a*cc;
    if(disc<0)return false;
    const float e=(-b-std::sqrt(disc))/a;
    if(!(e<=tMax))return false;
    t=std::max(e,tMin);return true;
}
inline bool cylinderEntry(const std::array<float,3>& o,const std::array<float,3>& d,int axis,float pb,float pc,
                          float lo,float hi,float r,float tMin,float tMax,float& t){
    const int b=(axis+1)%3,c=(axis+2)%3;
    const float ob=o[b]-pb,oc=o[c]-pc;
    const float cc=ob*ob+oc*oc-r*r;
    if(cc<=0){
        if(o[axis]>=lo&&o[axis]<=hi){t=tMin;return true;}
        return false;   // entry through a cap: covered by the corner spheres
    }
    const float a=d[b]*d[b]+d[c]*d[c];
    if(!(a>0))return false;
    const float bb=ob*d[b]+oc*d[c];
    if(bb>=0)return false;
    const float disc=bb*bb-a*cc;
    if(disc<0)return false;
    const float e=(-bb-std::sqrt(disc))/a;
    if(!(e<=tMax))return false;
    const float te=std::max(e,tMin);
    const float x=o[axis]+d[axis]*te;
    if(x<lo||x>hi)return false;
    t=te;return true;
}
inline bool slab(const std::array<float,3>& o,const std::array<float,3>& d,const float lo[3],const float hi[3],
                 float tMin,float tMax,float& t){
    float near=tMin,far=tMax;
    for(int a=0;a<3;++a){
        if(!(lo[a]<=hi[a]))return false;
        if(d[a]==0){if(o[a]<lo[a]||o[a]>hi[a])return false;continue;}
        const float t1=(lo[a]-o[a])/d[a],t2=(hi[a]-o[a])/d[a];
        near=std::max(near,std::min(t1,t2));far=std::min(far,std::max(t1,t2));
    }
    if(!(near<=far))return false;
    t=near;return true;
}
} // namespace shape_cast_detail

// Entry time of `s` into box `b` within [tMin, limit]; false if none.
inline bool shapeCastBox(const GpuShape& s,const GpuBounds& b,float limit,float& t){
    using namespace shape_cast_detail;
    const std::array<float,3> o{s.origin[0],s.origin[1],s.origin[2]},d{s.dir[0],s.dir[1],s.dir[2]};
    const float r=s.extent[3],tMin=s.origin[3];
    float lo[3],hi[3];
    for(int a=0;a<3;++a){
        if(!(b.lo[a]<=b.hi[a]))return false;
        lo[a]=b.lo[a]-s.extent[a];hi[a]=b.hi[a]+s.extent[a];
    }
    bool hit=false;float best=limit;
    float te=0;
    auto take=[&](bool ok){if(ok&&te<=best){best=te;hit=true;}};
    for(int a=0;a<3;++a){
        float l[3]={lo[0],lo[1],lo[2]},h[3]={hi[0],hi[1],hi[2]};
        l[a]-=r;h[a]+=r;
        take(slab(o,d,l,h,tMin,best,te));
    }
    if(r>0){
        for(int a=0;a<3;++a){
            const int bA=(a+1)%3,cA=(a+2)%3;
            for(int k=0;k<4;++k){
                take(cylinderEntry(o,d,a,(k&1)?hi[bA]:lo[bA],(k&2)?hi[cA]:lo[cA],lo[a],hi[a],r,tMin,best,te));
            }
        }
        for(int k=0;k<8;++k){
            take(sphereEntry(o,d,{(k&1)?hi[0]:lo[0],(k&2)?hi[1]:lo[1],(k&4)?hi[2]:lo[2]},r,tMin,best,te));
        }
    }
    if(!hit)return false;
    t=best;return true;
}
inline bool validShape(const GpuShape& s){
    for(int a=0;a<4;++a)if(!std::isfinite(s.origin[a])||!std::isfinite(s.dir[a])||!std::isfinite(s.extent[a])||!(s.extent[a]>=0))return false;
    return s.origin[3]<=s.dir[3];
}
// Brute-force CPU reference.
inline std::vector<GpuShapeHit> shapeCastReference(std::span<const GpuBounds> boxes,std::span<const GpuShape> shapes){
    std::vector<GpuShapeHit> out(shapes.size());
    for(size_t i=0;i<shapes.size();++i){
        if(!validShape(shapes[i]))continue;
        auto& h=out[i];
        for(uint32_t j=0;j<boxes.size();++j){
            float t;
            const float limit=h.index==~0u?shapes[i].dir[3]:h.t;
            if(shapeCastBox(shapes[i],boxes[j],limit,t)&&(h.index==~0u||t<h.t||(t==h.t&&j<h.index)))h={j,t};
        }
    }
    return out;
}
// Accelerated CPU cast over a plain wide BVH packet (buildGpuWideBvh).
inline GpuShapeHit shapeCastPacket(const GpuWidePacket& pk,const GpuShape& s){
    GpuShapeHit h;
    if(!validShape(s))return h;
    float best=s.dir[3];
    GpuRay grow;   // node test: ray against the node box grown by extent+radius
    grow.origin=s.origin;grow.dir=s.dir;
    auto grown=[&](const GpuBounds& b){
        GpuBounds g=b;
        for(int a=0;a<3;++a){g.lo[a]-=s.extent[a]+s.extent[3];g.hi[a]+=s.extent[a]+s.extent[3];}
        return g;
    };
    for(uint32_t root=0;root<pk.roots;++root){
        const auto& top=pk.nodes[root];
        uint32_t at=top.info[0];const uint32_t end=top.info[2];
        if(at<pk.roots||at>=end||end>pk.nodes.size())continue;
        for(uint32_t step=0;step<kWideRootNodeBudget&&at<end;++step){
            const auto& n=pk.nodes[at];
            float t;
            if(n.info[3]==0&&!gpuRaySlab(grow,grown(n.bounds),best,t)){at=n.info[2];continue;}
            if(n.info[1]==0){++at;continue;}
            for(uint32_t j=0;j<n.info[1];++j){
                const uint32_t e=n.info[0]+j;
                if(e>=pk.entries.size())break;
                const auto& en=pk.entries[e];
                if(shapeCastBox(s,en.bounds,best,t)&&(h.index==~0u||t<best||(t==best&&en.info[0]<h.index))){h={en.info[0],t};best=t;}
            }
            at=n.info[2];
        }
    }
    return h;
}

} // namespace aiverse::spatial
