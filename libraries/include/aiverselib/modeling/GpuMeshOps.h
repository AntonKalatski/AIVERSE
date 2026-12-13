// Modeling library: GPU twins of the mesh operations in MeshOps.h (Vulkan / GLES 3.1 / Metal, one body each).
//  - smooth: one Jacobi step of smoothStep per dispatch (Taubin = lambda step + mu step); neighbours summed in the
//    CPU's CSR order, so the GPU differs only by float contraction (fused multiply-add).
//  - displace: displaceAlongNormals (noise octaves through GpuNoise's latticeSample, bit-identical lattice; or a
//    constant offset for solidify). Coordinates are rounded from float products on both sides.
// Check: Tolerance (authoring geometry, not simulation state): |gpu - cpu| <= 1e-5 + 1e-5 |p| per coordinate after
// the whole operation (fixture tests/render/compute_gpu_modeling_fixture.h).
#pragma once
#include "MeshOps.h"
#include "../algorithms/GpuNoise.h"

namespace aiverse::modeling {

struct alignas(16) GpuMeshOpsParams {
    std::array<uint32_t, 4> info{};    // vertex count, pin boundary (smooth) / noise (displace), octaves, seed (as uint)
    std::array<float, 4> values{};     // smooth: factor; displace: amplitude, frequency
};

namespace gpu_mesh_ops_detail {
inline constexpr char kSmooth[] = R"S(
    uint n=p.info.x;
    if(i>=n)return;
    vec4 c=pin[i];
    uint b=offsets[i];uint e=offsets[i+1u];
    if(b==e||(p.info.y!=0u&&boundary[i]!=0u)){pout[i]=c;return;}
    vec3 s=vec3(0.0,0.0,0.0);
    for(uint k=b;k<e;++k){vec4 q=pin[neighbors[k]];s=vec3(s.x+q.x,s.y+q.y,s.z+q.z);}
    float inv=1.0/float(e-b);
    float f=p.values.x;
    pout[i]=vec4(c.x+f*(s.x*inv-c.x),c.y+f*(s.y*inv-c.y),c.z+f*(s.z*inv-c.z),0.0);
)S";
inline constexpr char kDisplace[] = R"S(
    uint n=p.info.x;
    if(i>=n)return;
    vec4 c=pin[i];vec4 nr=normals[i];
    float d=p.values.x;
    bool ok=true;
    if(p.info.y!=0u){
        float sum=0.0;float weight=1.0;float freq=p.values.y;
        for(uint k=0u;k<p.info.z;++k){
            vec3 q=vec3(c.x*freq,c.y*freq,c.z*freq);
            if(!(abs(q.x)<32768.0&&abs(q.y)<32768.0&&abs(q.z)<32768.0))ok=false;
            P np;
            np.c[0]=L(ok?mshRound(q.x*65536.0):0);
            np.c[1]=L(ok?mshRound(q.y*65536.0):0);
            np.c[2]=L(ok?mshRound(q.z*65536.0):0);
            S ns=latticeSample(np,xAdd(L(int(p.info.w)),LU(k)),ivec4(0,0,0,0),0u);
            if(!ns.ok)ok=false;
            sum=sum+weight*(float(int(ns.v.x))/65536.0);
            weight=weight*0.5;freq=freq*2.0;
        }
        d=p.values.x*sum;
    }
    pout[i]=vec4(c.x+d*nr.x,c.y+d*nr.y,c.z+d*nr.z,0.0);
    status[i]=ok?1u:0u;
)S";
inline constexpr char kRound[] = "int mshRound(float a){return a<0.0?-int(floor(-a+0.5)):int(floor(a+0.5));}\n";
inline constexpr char kParams[] = "uvec4 info; vec4 values;";
inline std::string smooth(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "pin"}, {"uint", "offsets"}, {"uint", "neighbors"}, {"uint", "boundary"}, {"vec4", "pout", false}},
                                    kParams, "", kSmooth);
}
inline std::string displace(bool metal) {
    const std::string decl = std::string("#define NDIM 3\n") + spatial::kGpuFixedFunctions + kGpuInt64Functions +
                             lib::algorithms::gpu_noise_detail::kInt64 + lib::algorithms::gpu_noise_detail::kNoise + kRound;
    return spatial::gpuKernelSource(metal, {{"vec4", "pin"}, {"vec4", "normals"}, {"vec4", "pout", false}, {"uint", "status", false}},
                                    kParams, decl, kDisplace);
}
} // namespace gpu_mesh_ops_detail

// Buffer layouts: positions / normals as vec4 (xyz, 0); topology as uint (offsets n + 1, neighbours, boundary n).
inline std::vector<std::array<float, 4>> gpuMeshPackPoints(const std::vector<render::float3>& p) {
    std::vector<std::array<float, 4>> out(p.size());
    for (size_t i = 0; i < p.size(); ++i) out[i] = {p[i].x, p[i].y, p[i].z, 0};
    return out;
}

class GpuMeshOps {
    spatial::GpuKernelSet set_;
    enum K { Smooth, Displace };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 5); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_mesh_ops_detail;
        return set_.initialize(d, {{gpu_mesh_ops_detail::smooth(true), gpu_mesh_ops_detail::smooth(false), 5},
                                   {gpu_mesh_ops_detail::displace(true), gpu_mesh_ops_detail::displace(false), 4}}, "GPU modeling mesh ops");
    }
    // One smoothStep (factor = lambda or mu). boundary: one uint per vertex.
    bool smoothStep(gfx::Device& d, gfx::BufferHandle in, gfx::BufferHandle offsets, gfx::BufferHandle neighbors, gfx::BufferHandle boundary,
                    gfx::BufferHandle out, uint32_t count, float factor, bool pinBoundary) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({in, offsets, neighbors, boundary, out}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, in, size_t(count) * 16) || !bufferFits(d, out, size_t(count) * 16) || !bufferFits(d, offsets, size_t(count + 1) * 4) ||
            !bufferFits(d, boundary, size_t(count) * 4))
            return false;
        GpuMeshOpsParams p;
        p.info = {count, pinBoundary ? 1u : 0u, 0, 0};
        p.values = {factor, 0, 0, 0};
        return set_.encode(d, Smooth, {in, offsets, neighbors, boundary, out}, &p, sizeof p, count);
    }
    // displaceAlongNormals; status: one uint per vertex (0 = noise coordinate out of range, use the CPU).
    bool displace(gfx::Device& d, gfx::BufferHandle in, gfx::BufferHandle normals, gfx::BufferHandle out, gfx::BufferHandle status,
                  uint32_t count, const DisplaceOptions& o) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries || o.octaves < 1 || o.octaves > 8 ||
            !spatial::gpuBuffersDistinct({in, normals, out, status}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, in, size_t(count) * 16) || !bufferFits(d, normals, size_t(count) * 16) || !bufferFits(d, out, size_t(count) * 16) ||
            !bufferFits(d, status, size_t(count) * 4))
            return false;
        GpuMeshOpsParams p;
        p.info = {count, o.noise ? 1u : 0u, uint32_t(o.octaves), uint32_t(o.seed)};
        p.values = {o.amplitude, o.frequency, 0, 0};
        return set_.encode(d, Displace, {in, normals, out, status}, &p, sizeof p, count);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
