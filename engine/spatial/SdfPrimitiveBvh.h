#pragma once
#include "FloatBoxHierarchy.h"
#include <cmath>
#include <stdexcept>

namespace aiverse::spatial {

// BVH over SDF primitives (SPATIUM stage 45): the union (min) of many
// spheres, rounded boxes and capsules answered in O(log n) instead of O(n).
// A primitive's distance is never below the distance to its bounding box when
// the point is outside the box, so a node is skipped when the distance to its
// box exceeds the best distance found (only boxes containing the point are
// visited once the point is inside some primitive). Ties keep the lowest
// primitive index. sphereTrace marches with the same distance. Float, and
// the GPU twin (GpuSdfPrimitiveBvh.h) runs the same formulas.
//   type 0 sphere:      a = centre, c.x = radius
//   type 1 rounded box: a = centre, b = half extents, c.x = rounding radius
//   type 2 capsule:     a, b = segment ends, c.x = radius
struct alignas(16) GpuSdfPrimitive {
    std::array<float,4> a{};   // xyz, w = type
    std::array<float,4> b{};
    std::array<float,4> c{};
};
static_assert(sizeof(GpuSdfPrimitive)==48);
struct SdfPrimitiveHit {float distance=INFINITY;uint32_t primitive=~0u;};

inline float sdfPrimitiveDistance(const GpuSdfPrimitive& s,const std::array<float,3>& p){
    const uint32_t type=uint32_t(s.a[3]);
    if(type==1){
        float q[3],outside=0,inside=-INFINITY;
        for(int k=0;k<3;++k){q[k]=std::fabs(p[size_t(k)]-s.a[size_t(k)])-s.b[size_t(k)];const float m=std::max(q[k],0.0f);outside+=m*m;inside=std::max(inside,q[k]);}
        return std::sqrt(outside)+std::min(inside,0.0f)-s.c[0];
    }
    if(type==2){
        float pa[3],ba[3],dpb=0,dbb=0;
        for(int k=0;k<3;++k){pa[k]=p[size_t(k)]-s.a[size_t(k)];ba[k]=s.b[size_t(k)]-s.a[size_t(k)];dpb+=pa[k]*ba[k];dbb+=ba[k]*ba[k];}
        const float h=dbb>0?std::clamp(dpb/dbb,0.0f,1.0f):0.0f;
        float l=0;for(int k=0;k<3;++k){const float e=pa[k]-ba[k]*h;l+=e*e;}
        return std::sqrt(l)-s.c[0];
    }
    float l=0;for(int k=0;k<3;++k){const float e=p[size_t(k)]-s.a[size_t(k)];l+=e*e;}
    return std::sqrt(l)-s.c[0];
}
inline std::array<float,6> sdfPrimitiveBounds(const GpuSdfPrimitive& s){
    std::array<float,6> b{};
    const uint32_t type=uint32_t(s.a[3]);
    for(int k=0;k<3;++k){
        float lo=s.a[size_t(k)],hi=s.a[size_t(k)];
        if(type==1){lo-=s.b[size_t(k)];hi+=s.b[size_t(k)];}
        if(type==2){lo=std::min(lo,s.b[size_t(k)]);hi=std::max(hi,s.b[size_t(k)]);}
        b[size_t(k)]=lo-s.c[0];b[size_t(k)+3]=hi+s.c[0];
    }
    return b;
}
class SdfPrimitiveBvh {
    std::vector<GpuSdfPrimitive> prims_;
    FloatBoxHierarchy bvh_;
public:
    void build(std::vector<GpuSdfPrimitive> prims,uint32_t leafSize=2){
        for(const auto& s:prims)if(s.a[3]<0||s.a[3]>2||!(s.c[0]>=0))throw std::invalid_argument("sdf primitive");
        prims_=std::move(prims);
        std::vector<std::array<float,6>> boxes;for(const auto& s:prims_)boxes.push_back(sdfPrimitiveBounds(s));
        bvh_.build(boxes,leafSize);
    }
    const std::vector<GpuSdfPrimitive>& primitives()const{return prims_;}
    const FloatBoxHierarchy& hierarchy()const{return bvh_;}
    SdfPrimitiveHit distance(const std::array<float,3>& p)const{
        SdfPrimitiveHit h;
        if(bvh_.nodes.empty())return h;
        uint32_t stack[64];uint32_t top=0;stack[top++]=0;
        while(top){
            const auto& n=bvh_.nodes[stack[--top]];
            if(std::sqrt(boxNodeDistance2(n,p))>h.distance)continue;
            if(n.info[2]==FloatBoxHierarchy::kLeaf){
                for(uint32_t j=n.info[0];j<n.info[0]+n.info[1];++j){
                    const uint32_t id=bvh_.order[j];const float d=sdfPrimitiveDistance(prims_[id],p);
                    if(d<h.distance||(d==h.distance&&id<h.primitive)){h.distance=d;h.primitive=id;}
                }
                continue;
            }
            if(top+2>64)break;
            const float dl=boxNodeDistance2(bvh_.nodes[n.info[2]],p),dr=boxNodeDistance2(bvh_.nodes[n.info[3]],p);
            if(dl<=dr){stack[top++]=n.info[3];stack[top++]=n.info[2];}else{stack[top++]=n.info[2];stack[top++]=n.info[3];}
        }
        return h;
    }
    // First t in [0,tMax] with distance <= eps along unit d (or -1).
    float sphereTrace(const std::array<float,3>& o,const std::array<float,3>& d,float tMax,float eps=1e-3f,uint32_t steps=256)const{
        float t=0;
        for(uint32_t s=0;s<steps&&t<=tMax;++s){
            const float v=distance({o[0]+d[0]*t,o[1]+d[1]*t,o[2]+d[2]*t}).distance;
            if(v<=eps)return t;
            t+=std::max(v,eps);
        }
        return -1;
    }
};

} // namespace aiverse::spatial
