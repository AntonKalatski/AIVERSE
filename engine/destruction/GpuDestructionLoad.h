#pragma once
// SHATTER D3: GPU twins of the area damage kernel and the load paths of engine/destruction/Load.h on Metal, Vulkan
// and GLES 3.1 compute (one shader body per pass). Pure 32-bit integer arithmetic and integer atomics (order
// independent sums, minimum-index parents), so every output is bit-identical to areaDamageReference and
// loadPathsReference in both numeric modes (catalog check BitExact).
//
//   area:  one thread per chunk, loops the requests (<= 64), writes the saturating sum of hits.
//   load:  init (level 0 for anchors, load = mass) -> one BFS pass per layer (a chunk without a level takes level L+1
//          and the lowest neighbour at level L as parent; a counter records progress) -> one accumulation pass per
//          layer, deepest first (atomicAdd of the chunk's load into its parent's; shared load: split over all its
//          supports, remainder to the lowest, the same integer expressions as loadPathsReference(g, true)); with
//          heights a neighbour above the chunk is never its support (both BFS and shared accumulation).
// Passes beyond the real depth change nothing, so `depth` may be any upper bound (the chunk count is always one).
#include "engine/destruction/Load.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/spatial/GpuQuery.h"
#include <array>
#include <initializer_list>
#include <string>

namespace aiverse::destruction {

struct alignas(16) GpuDestructionParams {
    std::array<std::uint32_t, 4> info{};  // count (chunks), requests, level, adjacency base (n + 1)
};
static_assert(sizeof(GpuDestructionParams) == 16);

// Caller-owned storage buffers, nonaliasing.
struct GpuAreaDamageBuffers {
    gfx::BufferHandle chunks;    // AreaChunk per chunk
    gfx::BufferHandle requests;  // AreaRequest per request
    gfx::BufferHandle hits;      // uint per chunk
};
struct GpuLoadBuffers {
    gfx::BufferHandle massAnchor;  // uint per chunk: mass | anchor << 31
    gfx::BufferHandle graph;       // uint: offsets[n + 1] then adjacency
    gfx::BufferHandle level, parent, load;  // uint per chunk
    gfx::BufferHandle counter;     // one uint (BFS progress, for callers that read it back)
};

namespace gpu_destruction_detail {
enum class Pass : std::uint32_t { Area, Init, Bfs, Accumulate, AccumulateShared, Total };
inline constexpr char kAreaBody[] = R"S(
    if(i>=p.info.x)return;
    ivec4 lo=chunks[i*2u],hi=chunks[i*2u+1u];
    uint total=0u;
    for(uint r=0u;r<p.info.y;++r){
        ivec4 c=requests[r*2u];
        uint amount=uint(requests[r*2u+1u].x);
        if(hi.w!=1)break;
        uint radius=uint(c.w);
        uint ex=c.x<lo.x?uint(lo.x-c.x):(c.x>hi.x?uint(c.x-hi.x):0u);
        uint ey=c.y<lo.y?uint(lo.y-c.y):(c.y>hi.y?uint(c.y-hi.y):0u);
        uint ez=c.z<lo.z?uint(lo.z-c.z):(c.z>hi.z?uint(c.z-hi.z):0u);
        if(ex>=radius||ey>=radius||ez>=radius)continue;
        uint r2=radius*radius,d2=ex*ex+ey*ey+ez*ez;
        if(d2>=r2)continue;
        uint k=r2>=65536u?uint(FIND_MSB(r2))+1u-16u:0u;
        uint w=min(65535u,((r2-d2)>>k)*65535u/(r2>>k));
        uint raw=(amount>>16)*w+(((amount&65535u)*w)>>16);
        uint armor=uint(lo.w);
        uint hit=raw>armor?raw-armor:0u;
        total=total>0xffffffffu-hit?0xffffffffu:total+hit;
    }
    hits[i]=total;
)S";
inline constexpr char kInitBody[] = R"S(
    if(i>=p.info.x)return;
    uint m=massAnchor[i];
    level[i]=(m>>31)!=0u?0u:0xffffffffu;
    parent[i]=0xffffffffu;
    load[i]=m&0x7fffffffu;
)S";
inline constexpr char kBfsBody[] = R"S(
    if(i>=p.info.x)return;
    if(level[i]!=0xffffffffu)return;
    uint base=p.info.w,L=p.info.z;
    for(uint k=graph[i];k<graph[i+1u];++k){
        uint j=graph[base+k];
        if(p.info.y!=0u&&graph[base+graph[p.info.x]+j]>graph[base+graph[p.info.x]+i])continue;
        if(level[j]==L){parent[i]=j;level[i]=L+1u;COUNT();return;}
    }
)S";
inline constexpr char kAccumulateBody[] = R"S(
    if(i>=p.info.x)return;
    if(level[i]!=p.info.z)return;
    ADD_LOAD(parent[i],LOAD_OF(i));
)S";

// Shared load: the chunk's load split over every neighbour one layer closer (load / k each, remainder to the lowest).
inline constexpr char kAccumulateSharedBody[] = R"S(
    if(i>=p.info.x)return;
    uint L=p.info.z;
    if(level[i]!=L)return;
    uint base=p.info.w,k=0u,hb=base+graph[p.info.x];
    bool dir=p.info.y!=0u;
    for(uint e=graph[i];e<graph[i+1u];++e){
        uint j=graph[base+e];
        if(level[j]+1u==L&&(!dir||graph[hb+j]<=graph[hb+i]))++k;
    }
    uint v=LOAD_OF(i),share=v/k,rest=v-share*k;
    bool first=true;
    for(uint e=graph[i];e<graph[i+1u];++e){
        uint j=graph[base+e];
        if(level[j]+1u==L&&(!dir||graph[hb+j]<=graph[hb+i])){ADD_LOAD(j,share+(first?rest:0u));first=false;}
    }
)S";

inline std::string source(Pass pass, bool metal) {
    const char* body = pass == Pass::Area ? kAreaBody : pass == Pass::Init ? kInitBody : pass == Pass::Bfs ? kBfsBody
                       : pass == Pass::Accumulate                          ? kAccumulateBody
                                                                           : kAccumulateSharedBody;
    std::string s;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define ivec4 int4
#define FIND_MSB(v) (31-int(clz(v)))
struct Params { uint4 info; };
#define COUNT() atomic_fetch_add_explicit(counter,1u,memory_order_relaxed)
#define ADD_LOAD(at,v) atomic_fetch_add_explicit(load+(at),(v),memory_order_relaxed)
#define LOAD_OF(at) atomic_load_explicit(load+(at),memory_order_relaxed)
kernel void cs_main()S");
        switch (pass) {
        case Pass::Area:
            s += "device const int4* chunks [[buffer(0)]],device const int4* requests [[buffer(1)]],device uint* hits [[buffer(2)]],";
            break;
        case Pass::Init:
            s += "device const uint* massAnchor [[buffer(0)]],device uint* level [[buffer(1)]],device uint* parent [[buffer(2)]],device uint* load [[buffer(3)]],";
            break;
        case Pass::Bfs:
            s += "device const uint* graph [[buffer(0)]],device uint* level [[buffer(1)]],device uint* parent [[buffer(2)]],device atomic_uint* counter [[buffer(3)]],";
            break;
        case Pass::AccumulateShared:
            s += "device const uint* graph [[buffer(0)]],device const uint* level [[buffer(1)]],device atomic_uint* load [[buffer(2)]],";
            break;
        default:
            s += "device const uint* level [[buffer(0)]],device const uint* parent [[buffer(1)]],device atomic_uint* load [[buffer(2)]],";
            break;
        }
        s += "constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
struct Params { uvec4 info; };
layout(std140,binding=8) uniform DestructionUniforms { Params p; };
#define FIND_MSB(v) findMSB(v)
#define COUNT() atomicAdd(counter[0],1u)
#define ADD_LOAD(at,v) atomicAdd(load[at],(v))
#define LOAD_OF(at) load[at]
)S";
        switch (pass) {
        case Pass::Area:
            s += "layout(std430,binding=0) readonly buffer C{ivec4 chunks[];};\nlayout(std430,binding=1) readonly buffer R{ivec4 requests[];};\nlayout(std430,binding=2) writeonly buffer H{uint hits[];};\n";
            break;
        case Pass::Init:
            s += "layout(std430,binding=0) readonly buffer M{uint massAnchor[];};\nlayout(std430,binding=1) writeonly buffer V{uint level[];};\nlayout(std430,binding=2) writeonly buffer P{uint parent[];};\nlayout(std430,binding=3) writeonly buffer W{uint load[];};\n";
            break;
        case Pass::Bfs:
            s += "layout(std430,binding=0) readonly buffer G{uint graph[];};\nlayout(std430,binding=1) buffer V{uint level[];};\nlayout(std430,binding=2) buffer P{uint parent[];};\nlayout(std430,binding=3) buffer N{uint counter[];};\n";
            break;
        case Pass::AccumulateShared:
            s += "layout(std430,binding=0) readonly buffer G{uint graph[];};\nlayout(std430,binding=1) readonly buffer V{uint level[];};\nlayout(std430,binding=2) buffer W{uint load[];};\n";
            break;
        default:
            s += "layout(std430,binding=0) readonly buffer V{uint level[];};\nlayout(std430,binding=1) readonly buffer P{uint parent[];};\nlayout(std430,binding=2) buffer W{uint load[];};\n";
            break;
        }
        s += "void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s += body;
    s += "}\n";
    return s;
}
}  // namespace gpu_destruction_detail

class GpuDestructionLoad {
    using Pass = gpu_destruction_detail::Pass;
    std::array<gfx::ComputeHandle, std::size_t(Pass::Total)> kernels_{};
    gfx::Device* owner_ = nullptr;
    bool encode(gfx::Device& d, Pass pass, std::initializer_list<gfx::BufferHandle> buffers,
                const GpuDestructionParams& p, std::uint32_t threads) {
        if (!d.beginCompute(kernels_[std::size_t(pass)])) return false;
        std::uint32_t slot = 0;
        for (auto h : buffers) d.setComputeBuffer(slot++, h);
        d.setComputeUniforms(&p, sizeof p);
        const bool ok = d.dispatchChecked(threads);
        d.endCompute();
        return ok;
    }
    bool ready(gfx::Device& d) const {
        if (owner_ != &d || !d.frameSerial()) return false;
        for (auto k : kernels_)
            if (!k.valid()) return false;
        return true;
    }

public:
    GpuDestructionLoad() = default;
    GpuDestructionLoad(const GpuDestructionLoad&) = delete;
    GpuDestructionLoad& operator=(const GpuDestructionLoad&) = delete;
    static bool supported(const gfx::Device& d) {
        return spatial::GpuFlatQuery::supported(d) &&
               (d.info().backend != gfx::Backend::GLES3 || d.supportsGlesComputeResources(4, 0));
    }
    bool initialize(gfx::Device& d) {
        if ((owner_ && owner_ != &d) || !supported(d)) return false;
        if (owner_ == &d && kernels_.back().valid()) return true;
        owner_ = &d;
        constexpr std::uint32_t masks[] = {7u, 15u, 15u, 7u, 7u};
        for (std::size_t i = 0; i < kernels_.size(); ++i) {
            const auto m = gpu_destruction_detail::source(Pass(i), true), g = gpu_destruction_detail::source(Pass(i), false);
            kernels_[i] = spatial::gpu_query_detail::createKernel(d, m.c_str(), g.c_str(), "SHATTER destruction load", masks[i]);
            if (!kernels_[i].valid()) {
                shutdown(d);
                return false;
            }
        }
        return true;
    }
    // hits[i] = saturating sum of areaHit(chunks[i], requests[r]). Inputs validated as for areaDamageReference.
    bool areaDamage(gfx::Device& d, const GpuAreaDamageBuffers& b, std::uint32_t chunkCount, std::uint32_t requestCount) {
        using spatial::gpu_query_detail::bufferFits;
        if (!ready(d) || !chunkCount || chunkCount > kMaxLoadChunks * 4 || requestCount > kMaxAreaRequests) return false;
        if (b.chunks == b.requests || b.chunks == b.hits || b.requests == b.hits) return false;
        if (!bufferFits(d, b.chunks, std::size_t(chunkCount) * sizeof(AreaChunk)) ||
            !bufferFits(d, b.requests, std::size_t(std::max(requestCount, 1u)) * sizeof(AreaRequest)) ||
            !bufferFits(d, b.hits, std::size_t(chunkCount) * 4))
            return false;
        GpuDestructionParams p{};
        p.info = {chunkCount, requestCount, 0, 0};
        return encode(d, Pass::Area, {b.chunks, b.requests, b.hits}, p, chunkCount);
    }
    // Encodes init, `depth` BFS passes and `depth` accumulation passes (deepest first). `graph` holds the offsets
    // (n + 1) followed by the adjacency of a valid LoadGraph; massAnchor[i] = mass | anchor << 31. With `directed`
    // the heights (n) follow the adjacency and a chunk is supported only from below (LoadGraph::height).
    bool loadPaths(gfx::Device& d, const GpuLoadBuffers& b, std::uint32_t chunkCount, std::uint32_t adjacencyCount,
                   std::uint32_t depth, bool shared = false, bool directed = false) {
        using spatial::gpu_query_detail::bufferFits;
        if (!ready(d) || !chunkCount || chunkCount > kMaxLoadChunks || depth > chunkCount) return false;
        const gfx::BufferHandle all[] = {b.massAnchor, b.graph, b.level, b.parent, b.load, b.counter};
        for (std::size_t i = 0; i < 6; ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (all[i] == all[j]) return false;
        const std::size_t n = chunkCount;
        if (!bufferFits(d, b.massAnchor, n * 4) || !bufferFits(d, b.graph, (n + 1 + adjacencyCount + (directed ? n : 0)) * 4) ||
            !bufferFits(d, b.level, n * 4) || !bufferFits(d, b.parent, n * 4) || !bufferFits(d, b.load, n * 4) ||
            !bufferFits(d, b.counter, 4))
            return false;
        GpuDestructionParams p{};
        p.info = {chunkCount, directed ? 1u : 0u, 0, chunkCount + 1};
        if (!encode(d, Pass::Init, {b.massAnchor, b.level, b.parent, b.load}, p, chunkCount)) return false;
        for (std::uint32_t level = 0; level < depth; ++level) {
            p.info[2] = level;
            if (!encode(d, Pass::Bfs, {b.graph, b.level, b.parent, b.counter}, p, chunkCount)) return false;
        }
        for (std::uint32_t level = depth; level >= 1; --level) {
            p.info[2] = level;
            if (shared ? !encode(d, Pass::AccumulateShared, {b.graph, b.level, b.load}, p, chunkCount)
                       : !encode(d, Pass::Accumulate, {b.level, b.parent, b.load}, p, chunkCount))
                return false;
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
