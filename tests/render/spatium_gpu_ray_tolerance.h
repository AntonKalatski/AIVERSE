#pragma once
#include "engine/spatial/GpuRayQuery.h"
#include <algorithm>
#include <cmath>
#include <span>

namespace aiverse::spatial::test {
// Vulkan allows float division with up to 2.5 ulp error, and mobile drivers
// (Adreno) use it, so a GPU slab test may disagree with the CPU when a ray
// grazes a box edge or corner (entry and exit times equal). This accepts:
// - exact agreement;
// - the same outcome within distance tolerance (ties, grazing segment ends);
// - a disagreement caused only by a grazing box: the box the CPU hit and the
//   GPU skipped (or the GPU hit and the CPU skipped) has near == far within
//   tolerance, and no non-grazing box is hit closer than the GPU result.
inline float gpuRayTolerance(float t){return 1e-4f*(1.f+std::fabs(t));}
// Unclamped slab span; false for invalid boxes or a parallel-axis miss.
inline bool gpuRaySlabSpan(const GpuRay& r,const GpuBounds& b,float& near,float& far){
    near=r.origin[3];far=r.dir[3];
    for(int a=0;a<3;++a){
        if(!(b.lo[a]<=b.hi[a]))return false;
        if(r.dir[a]==0){if(r.origin[a]<b.lo[a]||r.origin[a]>b.hi[a])return false;continue;}
        const float t1=(b.lo[a]-r.origin[a])/r.dir[a],t2=(b.hi[a]-r.origin[a])/r.dir[a];
        near=std::max(near,std::min(t1,t2));far=std::min(far,std::max(t1,t2));
    }
    return true;
}
inline bool gpuRayGrazes(const GpuRay& r,const GpuBounds& b,float& near){
    float far;
    return gpuRaySlabSpan(r,b,near,far)&&std::fabs(far-near)<=gpuRayTolerance(near);
}
inline bool gpuRayHitAgrees(const GpuRayHit& a,const GpuRayHit& e,const GpuRay& r,
                            std::span<const GpuBounds> boxes,size_t& exact){
    constexpr uint32_t kMiss=0xffffffffu;
    if(a.index==e.index&&(e.index==kMiss||a.t==e.t)){++exact;return true;}
    const float tol=gpuRayTolerance(e.t);
    if((a.index!=kMiss&&e.index!=kMiss&&std::fabs(a.t-e.t)<=tol)||
       (a.index==kMiss&&e.index!=kMiss&&std::fabs(e.t-r.dir[3])<=tol)||
       (e.index==kMiss&&a.index!=kMiss&&std::fabs(a.t-r.dir[3])<=tol))return true;
    if(a.index!=kMiss&&a.index>=boxes.size())return false;
    if(e.index!=kMiss&&e.index>=boxes.size())return false;
    float near=0;
    // The GPU hit a box the CPU rejected: only a grazing box, at its entry time.
    if(a.index!=kMiss&&(e.index==kMiss||a.t<e.t))
        return gpuRayGrazes(r,boxes[a.index],near)&&std::fabs(near-a.t)<=gpuRayTolerance(a.t);
    // The GPU skipped the CPU hit: only if it grazes, and every box hit before
    // the GPU result (or the segment end) grazes as well.
    if(e.index==kMiss||!gpuRayGrazes(r,boxes[e.index],near))return false;
    if(a.index!=kMiss){
        float an,af;
        if(!gpuRaySlabSpan(r,boxes[a.index],an,af)||!(an<=af+gpuRayTolerance(an))||
           std::fabs(an-a.t)>gpuRayTolerance(a.t))return false;
    }
    const float limit=a.index==kMiss?r.dir[3]:a.t-gpuRayTolerance(a.t);
    for(const auto& b:boxes){
        float n,f;
        if(gpuRaySlabSpan(r,b,n,f)&&n<=f&&n<limit&&std::fabs(f-n)>gpuRayTolerance(n))return false;
    }
    return true;
}
} // namespace aiverse::spatial::test
