// Modeling library: GPU twin of volume surface extraction (volumeCsgGeometry in libraries/modeling/VolumeCsg.cpp),
// Vulkan / GLES 3.1 / Metal from one kernel body.
//
// The CPU meshes a volume with the shared Caverns marching tetrahedra (generateCaveMeshSampled, one chunk of up to 64
// cells: the whole volume up to 64 cells, otherwise one 16-cell brick at a time). Its sampler is the float node lattice
// of the volume, trilinearly interpolated and rounded to integer micrometres. This twin runs the Caverns GPU mesh
// pipeline (engine/render/TerraWeaveCavernsGpuMesh.h: per-cube counts and per-node edge masks, CPU prefix and edge
// table, one thread per crossing edge, emission as edge references in the CPU's order, gpuCaveCompact) with two
// modeling kernels in place of the cave field:
//  - quantize: chunk samples llround(double(value) * 1e6) from the lattice, computed exactly in integers from the
//    float bits (mantissa * 10^6, then a rounding shift), so samples are bit-identical to the CPU for the same lattice;
//  - edge vertices: the Caverns edge kernel with its gradient probe on the same trilinear lattice sampler (float,
//    std::lerp's formula, then the exact quantize). Edges whose samples exceed +-2e7 um (20 lattice units, where the
//    kernel's int32 crossing arithmetic would overflow) are flagged like exact ties and recomputed on the CPU.
// gpuVolumeMeshCompact finishes with the CPU sampler, so ties and flagged edges take the CPU's own formula.
// Check: Tolerance (derived visual geometry; GPU float trilinear may differ from the CPU's in the last bit, which moves
// a gradient by a micrometre). Fixture: tests/render/compute_gpu_modeling_fixture.h, which also runs the whole GPU
// volume (GpuSdfField lattice -> this mesh) against the CPU mesh within a geometric tolerance.
#pragma once
#include "GpuSdfField.h"
#include "SdfField.h"
#include "engine/render/TerraWeaveCavernsGpuMesh.h"
#include <cmath>

namespace aiverse::modeling {

// Leading fields are the Caverns kernel parameters (GpuCaveParams layout); lattice is the volume node lattice.
struct alignas(16) GpuVolumeMeshParams {
    terraweave::caverns::GpuCaveParams cave{};
    std::array<uint32_t, 4> lattice{};   // n (cells per axis; the lattice has n + 1 nodes per axis), 0, 0, 0
};

// One chunk of a volume with n cells per axis: the whole volume (n <= 64, key 0, resolution n) or a brick
// (key = brick index, resolution 16). Same extent rules as generateCaveMeshSampled with 100 cm per cell.
inline GpuVolumeMeshParams gpuVolumeMeshParams(uint32_t n, terraweave::caverns::ChunkKey3 key, uint32_t resolution) {
    GpuVolumeMeshParams p;
    p.cave = terraweave::caverns::gpuCaveChunkParams({}, key, resolution, 100);
    p.lattice = {n, 0, 0, 0};
    return p;
}

namespace gpu_volume_mesh_detail {
inline constexpr char kFunctions[] = R"S(
// @functions
#ifdef __METAL_VERSION__
#define MDL_FIELD_ARG ,device const float* field
#define MDL_FIELD_PASS ,field
#else
#define MDL_FIELD_ARG
#define MDL_FIELD_PASS
#endif
// llround(double(v) * 1e6): v = m * 2^e exactly, m * 10^6 < 2^44, then round half away from zero.
uvec2 mdlQuantize(float v){
    uint b=floatBitsToUint(v);uint ex=(b>>23)&255u;
    if(ex==0u||ex==255u)return uvec2(0u,0u);
    uvec2 m=lMul(LU((b&0x7fffffu)|0x800000u),LU(1000000u));
    int e=int(ex)-150;
    uvec2 r;
    if(e>=0){r=m;for(int k=0;k<e&&k<19;++k)r=xAdd(r,r);}
    else{
        uint k=uint(-e);
        if(k>=45u)r=uvec2(0u,0u);
        else r=lShr(xAdd(m,xAdd(lMask(k-1u),LU(1u))),k);
    }
    return (b>>31)!=0u?xNeg(r):r;
}
float mdlLerp(float a,float b,float t){   // std::lerp (libstdc++)
    if((a<=0.0&&b>=0.0)||(a>=0.0&&b<=0.0))return t*b+(1.0-t)*a;
    if(t==1.0)return b;
    float x=a+t*(b-a);
    if((t>1.0)==(b>a))return b<x?x:b;
    return x<b?x:b;
}
float mdlNode(int x,int y,int z,int n MDL_FIELD_ARG){
    x=clamp(x,0,n);y=clamp(y,0,n);z=clamp(z,0,n);
    uint s=uint(n+1);
    return field[(uint(z)*s+uint(y))*s+uint(x)];
}
// The CPU sampler at an integer centimetre point: lattice coordinate q * 0.01, trilinear, then micrometres.
uvec2 mdlProbe(C3 q,int n MDL_FIELD_ARG){
    float fn=float(n);
    float x=clamp(float(int(q.x.x))*0.01,0.0,fn);
    float y=clamp(float(int(q.y.x))*0.01,0.0,fn);
    float z=clamp(float(int(q.z.x))*0.01,0.0,fn);
    int i=min(int(x),n-1);int j=min(int(y),n-1);int k=min(int(z),n-1);
    float tx=x-float(i);float ty=y-float(j);float tz=z-float(k);
    float r00=mdlLerp(mdlNode(i,j,k,n MDL_FIELD_PASS),mdlNode(i+1,j,k,n MDL_FIELD_PASS),tx);
    float r10=mdlLerp(mdlNode(i,j+1,k,n MDL_FIELD_PASS),mdlNode(i+1,j+1,k,n MDL_FIELD_PASS),tx);
    float r01=mdlLerp(mdlNode(i,j,k+1,n MDL_FIELD_PASS),mdlNode(i+1,j,k+1,n MDL_FIELD_PASS),tx);
    float r11=mdlLerp(mdlNode(i,j+1,k+1,n MDL_FIELD_PASS),mdlNode(i+1,j+1,k+1,n MDL_FIELD_PASS),tx);
    return mdlQuantize(mdlLerp(mdlLerp(r00,r10,ty),mdlLerp(r01,r11,ty),tz));
}
)S";
// Chunk samples ((resolution + 1)^3, x fastest) from the volume lattice.
inline constexpr char kQuantize[] = R"S(
    uint res3=p.chunk.x;uint m=res3+1u;
    if(i>=m*m*m)return;
    int n=int(p.lattice.x);
    int span=int(res3);
    int kx=int(p.origin.x)/(span*100);int ky=int(p.origin.z)/(span*100);int kz=int(p.originZ.x)/(span*100);
    int x=kx*span+int(i%m);int y=ky*span+int((i/m)%m);int z=kz*span+int(i/(m*m));
    samples[i]=mdlQuantize(mdlNode(x,y,z,n MDL_FIELD_PASS));
)S";
inline constexpr char kSmall[] = R"S(
bool mdlSmall(uvec2 v){return cavFits32(v)&&int(v.x)<=20000000&&int(v.x)>=-20000000;}
)S";
inline constexpr char kParams[] = "uvec4 info; uvec4 chance; uvec4 band; uvec4 chunk; uvec4 origin; uvec4 originZ; uvec4 lattice;";

inline std::string decl(bool edge, bool lattice) {
    using namespace terraweave::caverns::gpu_cave_detail;
    return std::string(spatial::kGpuFixedFunctions) + kGpuInt64Functions + kField + (edge ? kEdgeFunctions : "") +
           (lattice ? std::string(kFunctions) + kSmall : std::string());
}
inline bool replaceOnce(std::string& body, const std::string& from, const std::string& to) {
    const size_t at = body.find(from);
    if (at == std::string::npos || body.find(from, at + 1) != std::string::npos) return false;
    body.replace(at, from.size(), to);
    return true;
}
// The Caverns edge-vertex body with its gradient probe on the volume lattice and large samples flagged for the CPU.
// Empty when the Caverns body changed shape (refuse to build a wrong kernel).
inline std::string edgeBody() {
    std::string body = terraweave::caverns::gpu_cave_detail::kEdgeVerts;
    const bool ok =
        replaceOnce(body, "int va=int(samples[node].x),vb=int(samples[upper].x);",
                    "uvec2 mdlA=samples[node],mdlB=samples[upper];bool mdlBig=!mdlSmall(mdlA)||!mdlSmall(mdlB);\n"
                    "    int va=mdlBig?1:int(mdlA.x),vb=mdlBig?-1:int(mdlB.x);") &&
        replaceOnce(body, "C3 P;", "tie=tie||mdlBig;\n    C3 P;") &&
        replaceOnce(body, "cavField(s,Q)", "mdlProbe(Q,mdlN MDL_FIELD_PASS)");
    return ok ? "    int mdlN=int(p.lattice.x);\n" + body : std::string();
}
inline std::string src(bool metal, std::initializer_list<spatial::GpuKernelBinding> b, const std::string& body, bool edge,
                       bool lattice) {
    return spatial::gpuKernelSource(metal, b, kParams, decl(edge, lattice), body);
}
} // namespace gpu_volume_mesh_detail

// The CPU sampler of volumeCsgGeometry on a lattice of (n + 1)^3 node values (x fastest).
inline int64_t volumeMeshSample(const std::vector<float>& lattice, int n, terraweave::caverns::PointCm q) {
    return int64_t(std::llround(double(sdf_detail::trilinear(lattice, n + 1, float(q.x) * .01f, float(q.y) * .01f, float(q.z) * .01f)) * 1000000.));
}
// Edge vertices and candidate triangles from GpuVolumeMesh to the CPU mesh layout of generateCaveMeshSampled.
inline terraweave::caverns::CaveMesh gpuVolumeMeshCompact(const std::vector<float>& lattice, int n, terraweave::caverns::ChunkKey3 key,
                                                          uint32_t resolution, const std::vector<int32_t>& edges, const std::vector<int32_t>& tris,
                                                          uint32_t total, size_t* ties = nullptr) {
    return terraweave::caverns::gpuCaveCompact([&](terraweave::caverns::PointCm q) { return volumeMeshSample(lattice, n, q); }, key, resolution, 100,
                                               edges, tris, total, ties);
}

// Flow: quantize -> countTriangles + edgeMasks -> CPU gpuCavePrefix + gpuCaveEdgeTable -> edgeVertices ->
// emitTriangles -> gpuVolumeMeshCompact.
class GpuVolumeMesh {
    spatial::GpuKernelSet set_;
    enum K { Quantize, Count, EdgeMask, EdgeVerts, Emit };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_volume_mesh_detail;
        namespace cave = terraweave::caverns::gpu_cave_detail;
        const std::string edge = edgeBody();
        if (edge.empty()) return false;
        auto pair = [](std::initializer_list<spatial::GpuKernelBinding> b, const std::string& body, uint32_t n, bool e, bool l) {
            return spatial::GpuKernelSet::Source{src(true, b, body, e, l), src(false, b, body, e, l), n};
        };
        return set_.initialize(d, {
            pair({{"float", "field"}, {"uvec2", "samples", false}}, kQuantize, 2, false, true),
            pair({{"uvec2", "samples"}, {"uint", "counts", false}}, cave::kCount, 2, false, false),
            pair({{"uvec2", "samples"}, {"uint", "masks", false}}, cave::kEdgeMask, 2, false, false),
            pair({{"uvec2", "samples"}, {"uint", "ids"}, {"int", "edges", false}, {"float", "field"}}, edge, 4, true, true),
            pair({{"uvec2", "samples"}, {"uint", "offsets"}, {"uint", "table"}, {"int", "tris", false}}, cave::kEmit, 4, false, false),
        }, "GPU modeling volume mesh");
    }
    static constexpr uint32_t kEdgePassVertices = terraweave::caverns::GpuCaveMesh::kEdgePassVertices;
    static uint32_t sampleCount(const GpuVolumeMeshParams& p) { const uint32_t m = p.cave.chunk[0] + 1; return m * m * m; }
    static uint32_t cubeCount(const GpuVolumeMeshParams& p) { return p.cave.chunk[0] * p.cave.chunk[0] * p.cave.chunk[0]; }
    // field: the volume lattice, (n + 1)^3 floats (GpuSdfField values with closeBoundary); samples: int64 per chunk node.
    bool quantize(gfx::Device& d, gfx::BufferHandle field, gfx::BufferHandle samples, const GpuVolumeMeshParams& p) {
        const size_t nodes = size_t(p.lattice[0] + 1) * (p.lattice[0] + 1) * (p.lattice[0] + 1);
        if (!set_.ready(d) || !d.frameSerial() || !p.cave.chunk[0] || p.lattice[0] < 1 || !spatial::gpuBuffersDistinct({field, samples})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, field, nodes * 4) || !bufferFits(d, samples, size_t(sampleCount(p)) * 8)) return false;
        return set_.encode(d, Quantize, {field, samples}, &p, sizeof p, sampleCount(p));
    }
    bool countTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle counts, const GpuVolumeMeshParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.cave.chunk[0] || !spatial::gpuBuffersDistinct({samples, counts})) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, counts, size_t(cubeCount(p)) * 4)) return false;
        return set_.encode(d, Count, {samples, counts}, &p, sizeof p, cubeCount(p));
    }
    // masks: uint per chunk node, input of terraweave::caverns::gpuCaveEdgeTable.
    bool edgeMasks(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle masks, const GpuVolumeMeshParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.cave.chunk[0] || !spatial::gpuBuffersDistinct({samples, masks})) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, masks, size_t(sampleCount(p)) * 4)) return false;
        return set_.encode(d, EdgeMask, {samples, masks}, &p, sizeof p, sampleCount(p));
    }
    // ids: gpuCaveEdgeTable's list (edgeCount entries); edges: 8 ints per edge vertex. Writes edge vertices
    // [first, first + count) (count 0 = to the end).
    bool edgeVertices(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle ids, gfx::BufferHandle edges, gfx::BufferHandle field,
                      uint32_t edgeCount, const GpuVolumeMeshParams& p, uint32_t first = 0, uint32_t count = 0) {
        const size_t nodes = size_t(p.lattice[0] + 1) * (p.lattice[0] + 1) * (p.lattice[0] + 1);
        if (!set_.ready(d) || !d.frameSerial() || !p.cave.chunk[0] || p.lattice[0] < 1 || first >= edgeCount ||
            !spatial::gpuBuffersDistinct({samples, ids, edges, field}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, ids, size_t(edgeCount) * 4) || !bufferFits(d, edges, size_t(edgeCount) * 32) || !bufferFits(d, field, nodes * 4)) return false;
        GpuVolumeMeshParams q = p;
        q.cave.chunk[2] = first;
        q.cave.chunk[3] = count ? std::min(edgeCount, first + count) : edgeCount;
        return set_.encode(d, EdgeVerts, {samples, ids, edges, field}, &q, sizeof q, q.cave.chunk[3] - first);
    }
    // offsets: gpuCavePrefix of the counts; table: gpuCaveEdgeTable; tris: 3 ints per candidate triangle.
    bool emitTriangles(gfx::Device& d, gfx::BufferHandle samples, gfx::BufferHandle offsets, gfx::BufferHandle table,
                       gfx::BufferHandle tris, uint32_t total, const GpuVolumeMeshParams& p) {
        if (!set_.ready(d) || !d.frameSerial() || !p.cave.chunk[0] || !total || !spatial::gpuBuffersDistinct({samples, offsets, table, tris})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, table, size_t(sampleCount(p)) * 4) || !bufferFits(d, tris, size_t(total) * 12)) return false;
        return set_.encode(d, Emit, {samples, offsets, table, tris}, &p, sizeof p, cubeCount(p));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
