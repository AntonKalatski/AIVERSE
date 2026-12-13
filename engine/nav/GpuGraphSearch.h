#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "GraphSearch.h"

namespace aiverse::nav {

// GPU kernel scaffolding shared with SPATIUM (engine/spatial/GpuComputeKernel.h).
using spatial::GpuKernelBinding;
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;
namespace gpu_query_detail = spatial::gpu_query_detail;

// GPU twin of buildGraphFlow / findGraphDijkstra (GraphSearch.h, SPATIUM
// stage 45): goal-distance fields over any directed graph with positive
// integer edge costs (CSR upload, the graph contract of GraphSearch.h).
//  - Sweep: one thread per node takes min over its edges v->u of
//    values[u] + cost (the CPU addCost saturation: a sum that reaches
//    UINT32_MAX is no path) with an atomic min, counting improvements.
//    Values only decrease and always are lengths of real paths, so the
//    fixpoint is the unique shortest-distance field: bit-identical to
//    buildGraphFlow().values when its visit budget covers the graph.
//  - Next: one thread per node picks the smallest u with values[u] + cost ==
//    values[v], exactly the CPU tie rule, so next[] is bit-identical too.
// findGraphDijkstra(start, goal).cost equals values[start] of the field to
// `goal`. The host encodes sweeps in batches and stops when a batch improved
// nothing (one counter readback), as GpuGridNavigation does.
struct GpuGraphCsr {
    std::vector<uint32_t> first;                       // nodes + 1 offsets into edges
    std::vector<std::array<uint32_t,2>> edges;         // (to, cost), forward edges of passable nodes
    std::vector<uint32_t> goals;                       // passable goals
};
template<class Graph>
GpuGraphCsr packGpuGraph(const Graph& graph,const std::vector<uint32_t>& goals){
    GpuGraphCsr out;
    const size_t n=graph.size();
    if(!n||n>1048576)throw std::invalid_argument("AIVERSE GPU graph size");
    out.first.assign(n+1,0);
    std::vector<GraphEdge> edges;
    for(uint32_t v=0;v<n;++v){
        out.first[v]=uint32_t(out.edges.size());
        if(!graph.passable(v))continue;
        graph.neighbors(v,edges);
        for(const auto e:edges){
            if(e.to>=n||!e.cost)throw std::invalid_argument("AIVERSE GPU graph malformed edge");
            out.edges.push_back({e.to,e.cost});
        }
    }
    out.first[n]=uint32_t(out.edges.size());
    for(uint32_t g:goals)if(g<n&&graph.passable(g))out.goals.push_back(g);
    return out;
}
struct alignas(16) GpuGraphParams {
    std::array<uint32_t,4> info{};  // nodes, edges, goals, 0
};
struct GpuGraphBuffers {
    gfx::BufferHandle first;    // uint per node + 1
    gfx::BufferHandle edges;    // uvec2 (to, cost)
    gfx::BufferHandle goals;    // uint
    gfx::BufferHandle values;   // uint per node
    gfx::BufferHandle next;     // uint per node
    gfx::BufferHandle counter;  // uint[4]
};

namespace gpu_graph_detail {
inline constexpr char kClear[]=R"S(
    if(i<4u)counter[i]=0u;
    if(i>=p.info.x)return;
    values[i]=0xffffffffu;
)S";
inline constexpr char kSeed[]=R"S(
    if(i>=p.info.z)return;
    uint g=goals[i];
    if(g<p.info.x)values[g]=0u;
)S";
inline constexpr char kCounterReset[]=R"S(
    if(i<4u)counter[i]=0u;
)S";
inline constexpr char kSweep[]=R"S(
    if(i>=p.info.x)return;
    uint old=ATOMIC_LOAD(values,i),best=old;
    for(uint e=first[i];e<first[i+1u];++e){
        uvec2 ed=edges[e];
        uint vu=ATOMIC_LOAD(values,ed.x);
        if(vu==0xffffffffu||ed.y>=0xffffffffu-vu)continue;
        uint t=vu+ed.y;
        if(t<best)best=t;
    }
    if(best<old){ATOMIC_MIN(values,i,best);ATOMIC_ADD(counter,0u,1u);}
)S";
inline constexpr char kNext[]=R"S(
    if(i>=p.info.x)return;
    uint v=values[i],nx=0xffffffffu;
    if(v!=0xffffffffu){
        for(uint e=first[i];e<first[i+1u];++e){
            uvec2 ed=edges[e];
            uint vu=values[ed.x];
            if(vu==0xffffffffu||ed.y>=0xffffffffu-vu)continue;
            if(vu+ed.y==v&&ed.x<nx)nx=ed.x;
        }
    }
    next[i]=nx;
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info;";
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* text,uint32_t n){
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,"",text),gpuKernelSource(false,b,params,"",text),n};
    };
    return {
        both({{"uint","values",false},{"uint","counter",false}},kClear,2),
        both({{"uint","goals"},{"uint","values",false}},kSeed,2),
        both({{"uint","first"},{"uvec2","edges"},{"uint","values",false,true},{"uint","counter",false,true}},kSweep,4),
        both({{"uint","first"},{"uvec2","edges"},{"uint","values"},{"uint","next",false}},kNext,4),
        both({{"uint","counter",false}},kCounterReset,1)};
}
} // namespace gpu_graph_detail

class GpuGraphSearch {
    GpuKernelSet set_;
    enum K {Clear,Seed,Sweep,Next,CounterReset};
    static bool valid(const GpuGraphParams& p){return p.info[0]&&p.info[0]<=kMaxGpuQueryEntries;}
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_graph_detail::sources(),"SPATIUM GPU graph search");
    }
    // Clears values and the counter, seeds p.info[2] goals.
    bool encodeInit(gfx::Device& d,const GpuGraphBuffers& b,const GpuGraphParams& p){
        if(!valid(p)||!p.info[2]||!gpuBuffersDistinct({b.goals,b.values,b.counter}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.values,size_t(p.info[0])*4)||!bufferFits(d,b.goals,size_t(p.info[2])*4))return false;
        return set_.encode(d,Clear,{b.values,b.counter},&p,sizeof p,std::max(p.info[0],4u))&&
               set_.encode(d,Seed,{b.goals,b.values},&p,sizeof p,p.info[2]);
    }
    // `sweeps` relaxation passes; counter[0] = improvements in this batch (0: converged).
    bool encodeSweeps(gfx::Device& d,const GpuGraphBuffers& b,const GpuGraphParams& p,uint32_t sweeps){
        if(!valid(p)||!sweeps||!gpuBuffersDistinct({b.first,b.edges,b.values,b.counter}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.first,(size_t(p.info[0])+1)*4)||(p.info[1]&&!bufferFits(d,b.edges,size_t(p.info[1])*8)))return false;
        if(!set_.encode(d,CounterReset,{b.counter},&p,sizeof p,4))return false;
        for(uint32_t s=0;s<sweeps;++s)if(!set_.encode(d,Sweep,{b.first,b.edges,b.values,b.counter},&p,sizeof p,p.info[0]))return false;
        return true;
    }
    bool encodeNext(gfx::Device& d,const GpuGraphBuffers& b,const GpuGraphParams& p){
        if(!valid(p)||!gpuBuffersDistinct({b.first,b.edges,b.values,b.next}))return false;
        return set_.encode(d,Next,{b.first,b.edges,b.values,b.next},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::nav
