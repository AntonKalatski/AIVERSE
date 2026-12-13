// Modeling library: GPU twin of the joint sweep work items (JointSweep.h jointSweepItem), one kernel body for
// Vulkan / GLES 3.1 / Metal. One thread per (sample, point): pose the point (forward transform for moving points,
// inverse for the others), nearest-triangle distance and fixed-ray crossing parity against the opposite triangle set.
// Check: Tolerance (authoring query, not simulation state): |gpu - cpu| <= 1e-5 + 1e-5 d per distance; inside flags
// equal except for at most 0.1% of the items (a ray grazing an edge may count differently under float contraction).
// Fixture: tests/render/compute_gpu_modeling_joints_fixture.h. Catalog: modeling.joint_sweep.
#pragma once
#include "JointSweep.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::modeling {

struct alignas(16) GpuJointSweepParams {
    std::array<uint32_t, 4> counts{};   // moving points, other points, moving triangles, other triangles
    std::array<uint32_t, 4> info{};     // samples, total items, 0, 0
    std::array<float, 4> ray{};         // fixed inside-test ray direction
};

namespace gpu_joint_sweep_detail {
inline constexpr char kBody[] = R"S(
    uint n=p.counts.x+p.counts.y;
    if(i>=p.info.y)return;
    uint k=i/n;uint j=i-k*n;
    bool moving=j<p.counts.x;
    uint row=k*6u+(moving?0u:3u);
    vec4 q=points[j];
    vec4 r0=xf[row];vec4 r1=xf[row+1u];vec4 r2=xf[row+2u];
    vec3 pt=vec3(r0.x*q.x+r0.y*q.y+r0.z*q.z+r0.w,r1.x*q.x+r1.y*q.y+r1.z*q.z+r1.w,r2.x*q.x+r2.y*q.y+r2.z*q.z+r2.w);
    uint first=moving?p.counts.z:0u;uint count=moving?p.counts.w:p.counts.z;
    vec3 dir=vec3(p.ray.x,p.ray.y,p.ray.z);
    float best=3.0e38;uint crossings=0u;
    for(uint t=first;t<first+count;++t){
        vec3 a=tris[t*3u].xyz;vec3 b=tris[t*3u+1u].xyz;vec3 c=tris[t*3u+2u].xyz;
        vec3 ab=b-a;vec3 ac=c-a;vec3 ap=pt-a;
        float d1=dot(ab,ap);float d2=dot(ac,ap);
        vec3 cl;
        if(d1<=0.0&&d2<=0.0){cl=a;}
        else{
            vec3 bp=pt-b;float d3v=dot(ab,bp);float d4=dot(ac,bp);
            if(d3v>=0.0&&d4<=d3v){cl=b;}
            else{
                float vc=d1*d4-d3v*d2;
                if(vc<=0.0&&d1>=0.0&&d3v<=0.0){cl=a+ab*(d1/(d1-d3v));}
                else{
                    vec3 cp=pt-c;float d5=dot(ab,cp);float d6=dot(ac,cp);
                    if(d6>=0.0&&d5<=d6){cl=c;}
                    else{
                        float vb=d5*d2-d1*d6;
                        if(vb<=0.0&&d2>=0.0&&d6<=0.0){cl=a+ac*(d2/(d2-d6));}
                        else{
                            float va=d3v*d6-d5*d4;
                            if(va<=0.0&&(d4-d3v)>=0.0&&(d5-d6)>=0.0){cl=b+(c-b)*((d4-d3v)/((d4-d3v)+(d5-d6)));}
                            else{float den=1.0/(va+vb+vc);cl=a+ab*(vb*den)+ac*(vc*den);}
                        }
                    }
                }
            }
        }
        vec3 e=pt-cl;float dd=dot(e,e);
        if(dd<best)best=dd;
        vec3 e1=ab;vec3 e2=ac;vec3 pv=cross(dir,e2);float det=dot(e1,pv);
        if(abs(det)>=1e-12){
            float inv=1.0/det;vec3 tv=pt-a;float u=dot(tv,pv)*inv;
            if(u>=0.0&&u<=1.0){
                vec3 qv=cross(tv,e1);float v=dot(dir,qv)*inv;
                if(v>=0.0&&u+v<=1.0&&dot(e2,qv)*inv>0.0)crossings=crossings+1u;
            }
        }
    }
    dist[i]=sqrt(best);
    inside[i]=crossings&1u;
)S";
inline constexpr char kParams[] = "uvec4 counts; uvec4 info; vec4 ray;";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "points"}, {"vec4", "tris"}, {"vec4", "xf"}, {"float", "dist", false}, {"uint", "inside", false}},
                                    kParams, "", kBody);
}
} // namespace gpu_joint_sweep_detail

class GpuJointSweep {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 5); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_joint_sweep_detail::source(true), gpu_joint_sweep_detail::source(false), 5}}, "GPU modeling joint sweep");
    }
    // Buffers as JointSweepInput: points (vec4), triangles (3 x vec4 each), transforms (6 x vec4 per sample); outputs one
    // float distance and one uint inside flag per item.
    bool sweep(gfx::Device& d, gfx::BufferHandle points, gfx::BufferHandle triangles, gfx::BufferHandle transforms, gfx::BufferHandle distance,
               gfx::BufferHandle inside, const JointSweepInput& shape) {
        const uint64_t total = uint64_t(shape.samples) * (uint64_t(shape.movingPoints) + shape.otherPoints);
        if (!set_.ready(d) || !d.frameSerial() || !total || total > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({points, triangles, transforms, distance, inside}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        const size_t pointCount = size_t(shape.movingPoints) + shape.otherPoints;
        const size_t triangleCount = size_t(shape.movingTriangles) + shape.otherTriangles;
        if (!bufferFits(d, points, pointCount * 16) || !bufferFits(d, triangles, std::max<size_t>(triangleCount, 1) * 48) ||
            !bufferFits(d, transforms, size_t(shape.samples) * 96) || !bufferFits(d, distance, size_t(total) * 4) ||
            !bufferFits(d, inside, size_t(total) * 4))
            return false;
        GpuJointSweepParams p;
        p.counts = {shape.movingPoints, shape.otherPoints, shape.movingTriangles, shape.otherTriangles};
        p.info = {shape.samples, uint32_t(total), 0, 0};
        p.ray = {kJointSweepRay[0], kJointSweepRay[1], kJointSweepRay[2], 0};
        return set_.encode(d, 0, {points, triangles, transforms, distance, inside}, &p, sizeof p, uint32_t(total));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
