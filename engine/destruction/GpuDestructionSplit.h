#pragma once
// SHATTER D5: GPU twin of the runtime Voronoi split (engine/destruction/Split.h) on Metal, Vulkan and GLES 3.1 compute
// from one shader body per pass. Pass 1 labels every grid sample with its nearest site; pass 2 accumulates the cell
// statistics with integer atomics (count, min/max sample index, bottom flag, shared faces). Integer arithmetic and
// order independent atomics, so labels, cells and contacts are bit-identical to splitReference (catalog BitExact).
#include "engine/destruction/Split.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/spatial/GpuQuery.h"
#include <array>
#include <string>

namespace aiverse::destruction {

struct alignas(16) GpuSplitParams {
    std::array<std::uint32_t, 4> info{};   // grid, site count, 0, 0
    std::array<std::int32_t, 4> weight{};  // x, y, z weights (1..256), 0
};
static_assert(sizeof(GpuSplitParams) == 32);

// Caller-owned storage buffers, nonaliasing. `cells` must start as the reference's initial value (count 0, lo
// 0xffffffff, hi 0, bottom 0 per cell) and `contacts` as zeros; split() does not clear them.
struct GpuSplitBuffers {
    gfx::BufferHandle sites;     // int4 per site
    gfx::BufferHandle labels;    // uint per sample
    gfx::BufferHandle cells;     // kSplitCellWords uint per site
    gfx::BufferHandle contacts;  // sites^2 uint
};

namespace gpu_split_detail {
inline constexpr char kLabelBody[] = R"S(
    uint g=p.info.x;
    if(i>=g*g*g)return;
    int pi=int(i%g)*32+16,pj=int((i/g)%g)*32+16,pk=int(i/(g*g))*32+16;
    uint best=0u,bestD=0xffffffffu;
    for(uint s=0u;s<p.info.y;++s){
        ivec4 q=sites[s];
        int tx=((pi-q.x)*p.weight.x)/16,ty=((pj-q.y)*p.weight.y)/16,tz=((pk-q.z)*p.weight.z)/16;
        uint d=uint(tx*tx)+uint(ty*ty)+uint(tz*tz);
        if(d<bestD){bestD=d;best=s;}
    }
    labels[i]=best;
)S";
inline constexpr char kStatsBody[] = R"S(
    uint g=p.info.x,sc=p.info.y;
    if(i>=g*g*g)return;
    uint x=i%g,y=(i/g)%g,z=i/(g*g);
    uint l=labels[i];
    uint c=l*8u;
    ADD(cells,c,1u);
    MIN(cells,c+1u,x);MIN(cells,c+2u,y);MIN(cells,c+3u,z);
    MAX(cells,c+4u,x);MAX(cells,c+5u,y);MAX(cells,c+6u,z);
    if(y==0u)MAX(cells,c+7u,1u);
    if(x+1u<g){uint o=labels[i+1u];if(o!=l)ADD(contacts,min(l,o)*sc+max(l,o),1u);}
    if(y+1u<g){uint o=labels[i+g];if(o!=l)ADD(contacts,min(l,o)*sc+max(l,o),1u);}
    if(z+1u<g){uint o=labels[i+g*g];if(o!=l)ADD(contacts,min(l,o)*sc+max(l,o),1u);}
)S";

inline std::string source(bool stats, bool metal) {
    std::string s;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define ivec4 int4
struct Params { uint4 info; int4 weight; };
#define ADD(b,at,v) atomic_fetch_add_explicit((b)+(at),(v),memory_order_relaxed)
#define MIN(b,at,v) atomic_fetch_min_explicit((b)+(at),(v),memory_order_relaxed)
#define MAX(b,at,v) atomic_fetch_max_explicit((b)+(at),(v),memory_order_relaxed)
kernel void cs_main()S");
        s += stats ? "device const uint* labels [[buffer(0)]],device atomic_uint* cells [[buffer(1)]],device atomic_uint* contacts [[buffer(2)]],"
                   : "device const int4* sites [[buffer(0)]],device uint* labels [[buffer(1)]],";
        s += "constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
struct Params { uvec4 info; ivec4 weight; };
layout(std140,binding=8) uniform SplitUniforms { Params p; };
#define ADD(b,at,v) atomicAdd(b[at],(v))
#define MIN(b,at,v) atomicMin(b[at],(v))
#define MAX(b,at,v) atomicMax(b[at],(v))
)S";
        s += stats ? "layout(std430,binding=0) readonly buffer L{uint labels[];};\nlayout(std430,binding=1) buffer C{uint cells[];};\nlayout(std430,binding=2) buffer K{uint contacts[];};\n"
                   : "layout(std430,binding=0) readonly buffer S{ivec4 sites[];};\nlayout(std430,binding=1) writeonly buffer L{uint labels[];};\n";
        s += "void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s += stats ? kStatsBody : kLabelBody;
    s += "}\n";
    return s;
}
}  // namespace gpu_split_detail

class GpuDestructionSplit {
    std::array<gfx::ComputeHandle, 2> kernels_{};
    gfx::Device* owner_ = nullptr;

public:
    GpuDestructionSplit() = default;
    GpuDestructionSplit(const GpuDestructionSplit&) = delete;
    GpuDestructionSplit& operator=(const GpuDestructionSplit&) = delete;
    static bool supported(const gfx::Device& d) {
        return spatial::GpuFlatQuery::supported(d) &&
               (d.info().backend != gfx::Backend::GLES3 || d.supportsGlesComputeResources(3, 0));
    }
    bool initialize(gfx::Device& d) {
        if ((owner_ && owner_ != &d) || !supported(d)) return false;
        if (owner_ == &d && kernels_[1].valid()) return true;
        owner_ = &d;
        constexpr std::uint32_t masks[] = {3u, 7u};
        for (int k = 0; k < 2; ++k) {
            const auto m = gpu_split_detail::source(k == 1, true), g = gpu_split_detail::source(k == 1, false);
            kernels_[k] = spatial::gpu_query_detail::createKernel(d, m.c_str(), g.c_str(), "SHATTER split", masks[k]);
            if (!kernels_[k].valid()) {
                shutdown(d);
                return false;
            }
        }
        return true;
    }
    bool split(gfx::Device& d, const GpuSplitBuffers& b, const SplitInput& in) {
        using spatial::gpu_query_detail::bufferFits;
        if (owner_ != &d || !d.frameSerial() || !kernels_[1].valid() || !validSplitInput(in)) return false;
        const gfx::BufferHandle all[] = {b.sites, b.labels, b.cells, b.contacts};
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < i; ++j)
                if (all[i] == all[j]) return false;
        const std::uint32_t n = in.grid * in.grid * in.grid, sc = static_cast<std::uint32_t>(in.sites.size());
        if (!bufferFits(d, b.sites, std::size_t(sc) * 16) || !bufferFits(d, b.labels, std::size_t(n) * 4) ||
            !bufferFits(d, b.cells, std::size_t(sc) * kSplitCellWords * 4) || !bufferFits(d, b.contacts, std::size_t(sc) * sc * 4))
            return false;
        GpuSplitParams p{};
        p.info = {in.grid, sc, 0, 0};
        p.weight = {in.weight[0], in.weight[1], in.weight[2], 0};
        for (int k = 0; k < 2; ++k) {
            if (!d.beginCompute(kernels_[k])) return false;
            if (k == 0) {
                d.setComputeBuffer(0, b.sites);
                d.setComputeBuffer(1, b.labels);
            } else {
                d.setComputeBuffer(0, b.labels);
                d.setComputeBuffer(1, b.cells);
                d.setComputeBuffer(2, b.contacts);
            }
            d.setComputeUniforms(&p, sizeof p);
            const bool ok = d.dispatchChecked(n);
            d.endCompute();
            if (!ok) return false;
        }
        return true;
    }
    void shutdown(gfx::Device& d) {
        if (owner_ != &d) return;
        for (auto& k : kernels_) {
            if (k.valid()) d.destroyCompute(k);
            k = {};
        }
        owner_ = nullptr;
    }
};

}  // namespace aiverse::destruction
