#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "engine/spatial/GpuCubeSphere.h"
#include "engine/spatial/GpuGeodesicSphere.h"
#include "GpuGraphSearch.h"
#include "GpuCellSearch.h"
#include "SphereNavigation.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of planet navigation (SphereNavigation.h), bit-identical:
//  - A*, HPA* and flow fields need no kernel of their own: they are GpuCellSearch's step-table kernels over the
//    tables SphereNavigation bakes. A*: Search over stepTable() with the Table heuristic heuristicTable(goal)
//    (gpuSpherePathQuery). Flow field: seeded Search (no heuristic, no goal) over reverseTable(): g = value
//    (gpuSphereFlowQuery); descent: GpuCellSearch Descent over stepTable() (step index == flowStep). HPA*: the
//    intra-cluster costs fromS / toT are seeded Searches over clusterTable(c, reverse), the abstract route is a
//    Search over SphereHpaPlan::route (Table heuristic route.heur), each refinement stretch an A* query.
//  - Great-circle line of sight, one thread per (a, b) query and one dispatch per batch (kernel LineCube or
//    LineGeodesic): n = floor(chord * kSphereLineSamplesPerStep / minStepChord) + 1 (exact 64-bit isqrt, 0 past
//    maxSamples), sample i = A (n - i) + B i mapped with SPATIUM's shader cellFromDir (gpuCubeSphereFunctions /
//    gpuGeodesicSphereFunctions, the same functions GpuCubeSphere / GpuGeodesicSphere run), each new cell entered by
//    a surface step of surfaceTable() (packed with GpuCellData at word 0). Results uvec4 (clear, stop, cost,
//    entered) == lineWalk (n past maxSamples: not clear, stop a, like lineWalk).
//    Smoothing: one batch with every candidate (i, j) of the string-pulling window gives the visibility the CPU's
//    shortcutVisible uses, so stringPullIndices on GPU results keeps the same vertices (see the fixture).

using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;

struct alignas(16) GpuSphereLineParams {
    std::array<uint32_t, 4> info{};    // queries, cube face size or geodesic cell count, minStepChord, samples per step
    std::array<uint32_t, 4> extra{};   // max samples, 0, 0, 0
};
inline GpuSphereLineParams gpuSphereLineParams(const SphereNavigation& nav, uint32_t queries) {
    GpuSphereLineParams p;
    uint32_t topo = uint32_t(nav.cellCount());
    if (const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&nav.topology())) topo = uint32_t(cube->cubeSphere().faceSize());
    p.info = {queries, topo, nav.minStepChord(), kSphereLineSamplesPerStep};
    p.extra = {kSphereLineMaxSamples, 0, 0, 0};
    return p;
}
// Cell centres as uvec4 {x, y, z, 0} (int bits).
inline std::vector<std::array<uint32_t, 4>> packGpuSphereCentres(const SphereNavigation& nav) {
    std::vector<std::array<uint32_t, 4>> c;
    for (int i = 0; i < nav.cellCount(); ++i) { const auto& x = nav.centre(i); c.push_back({uint32_t(x[0]), uint32_t(x[1]), uint32_t(x[2]), 0u}); }
    return c;
}
// A* query over a step table packed at tableAt (the heuristic table is appended to data).
inline GpuCellQuery gpuSpherePathQuery(GpuCellData& data, uint32_t tableAt, uint32_t nodes, const std::vector<uint32_t>& heur, int start, int goal,
                                       uint32_t maxSettled = 0xffffffffu) {
    GpuCellQuery q;
    q.first = tableAt; q.nodes = nodes; q.start = uint32_t(start); q.goal = uint32_t(goal); q.maxSettled = maxSettled;
    q.heuristic = uint32_t(GpuCellHeuristic::Table); q.heurArg = data.add(heur);
    return q;
}
// Multi-source Dijkstra over a (reverse) step table: g of the query == the flow field values / cluster costs.
inline GpuCellQuery gpuSphereSeedQuery(GpuCellData& data, uint32_t tableAt, uint32_t nodes, const std::vector<int>& sources) {
    std::vector<std::array<uint32_t, 2>> seeds;
    for (int s : sources) seeds.push_back({uint32_t(s), 0u});
    GpuCellQuery q;
    q.first = tableAt; q.nodes = nodes; q.start = sources.empty() ? 0u : uint32_t(sources[0]); q.goal = kGpuCellNone;
    q.seedCount = uint32_t(seeds.size()); q.seeds = data.add(seeds);
    q.heuristic = uint32_t(GpuCellHeuristic::None);
    return q;
}

namespace gpu_sphere_detail {
inline constexpr char kDecl[] = R"S(
uint sIsqrt(uvec2 v){
    uint r=0u;
    for(int bit=18;bit>=0;--bit){uint c=r|(1u<<uint(bit));if(!uLt(v,mul32(c,c)))r=c;}
    return r;
}
uint sAbs(int a){return uint(a<0?-a:a);}
)S";
// centres: uvec4 per cell; queries: uvec4 (a, b, 0, 0); data: surface step table (GpuCellData, word 0);
// results: uvec4 (clear, stop, cost, entered). CELL_FROM_DIR is the topology's SPATIUM shader function.
inline constexpr char kLineBody[] = R"S(
    if(i>=p.info.x)return;
    uvec4 q=queries[i];
    ivec3 A=ivec3(int(centres[q.x].x),int(centres[q.x].y),int(centres[q.x].z));
    ivec3 B=ivec3(int(centres[q.y].x),int(centres[q.y].y),int(centres[q.y].z));
    uint dx=sAbs(A.x-B.x),dy=sAbs(A.y-B.y),dz=sAbs(A.z-B.z);
    uint chord=sIsqrt(xAdd(xAdd(mul32(dx,dx),mul32(dy,dy)),mul32(dz,dz)));
    uint n=chord*p.info.w/p.info.z+1u;
    if(n>p.extra.x){results[i]=uvec4(0u,q.x,0u,0u);return;}
    uint cur=q.x,cost=0u,entered=0u;
    bool ok=true;
    for(uint s=0u;ok&&s<n;++s){
        int k=int(s)+1,m=int(n)-k;
        ivec3 P=A*m+B*k;
        uvec2 px=uvec2(uint(P.x),P.x<0?0xffffffffu:0u),py=uvec2(uint(P.y),P.y<0?0xffffffffu:0u),pz=uvec2(uint(P.z),P.z<0?0xffffffffu:0u);
        uint c=CELL_FROM_DIR(px,py,pz);
        if(c==cur)continue;
        uint step=0xffffffffu;
        for(uint w=data[cur];w<data[cur+1u];w+=2u)if(data[w]==c){step=data[w+1u];break;}
        if(step==0xffffffffu){ok=false;break;}
        cost+=step;entered+=1u;cur=c;
    }
    results[i]=uvec4((ok&&cur==q.y)?1u:0u,cur,cost,entered);
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 extra;";
    auto cube = [&](bool metal) {
        return gpuKernelSource(metal, {{"uvec4", "centres"}, {"uvec4", "queries"}, {"uint", "data"}, {"uvec2", "warp"}, {"uvec4", "results", false}},
                               params, std::string(spatial::kGpuFixedFunctions) + kDecl +
                                           "#define CELL_FROM_DIR(dX,dY,dZ) cubeSphereCellFromDir(CUBE_SPHERE_TABLES dX,dY,dZ,int(p.info.y))\n" +
                                           spatial::gpuCubeSphereFunctions(metal, "warp"),
                               kLineBody);
    };
    // The geodesic tables reuse the cell centres buffer (packGpuGeodesicSphere centres == packGpuSphereCentres).
    auto geodesic = [&](bool metal) {
        return gpuKernelSource(metal, {{"uvec4", "centres"}, {"uvec4", "queries"}, {"uint", "data"}, {"uvec4", "faces"}, {"uint", "first"}, {"uint", "adj"},
                                       {"uvec4", "results", false}},
                               params, std::string(spatial::kGpuFixedFunctions) + kDecl +
                                           "#define CELL_FROM_DIR(dX,dY,dZ) geodesicCellFromDir(GEODESIC_TABLES dX,dY,dZ,p.info.y)\n" +
                                           spatial::gpuGeodesicSphereFunctions(metal, "centres", "faces", "first", "adj"),
                               kLineBody);
    };
    return {GpuKernelSet::Source{cube(true), cube(false), 5}, GpuKernelSet::Source{geodesic(true), geodesic(false), 7}};
}
} // namespace gpu_sphere_detail

class GpuSphereLines {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { LineCube, LineGeodesic };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 7); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_sphere_detail::sources(), "NAV GPU sphere lines"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // Cube sphere. centres: packGpuSphereCentres; surface: surfaceTable() packed with GpuCellData at word 0;
    // warp: spatial::packGpuCubeSphereWarp; results: queries x 16 bytes.
    bool encodeCube(gfx::Device& d, gfx::BufferHandle centres, gfx::BufferHandle queries, gfx::BufferHandle surface, gfx::BufferHandle warp,
                    gfx::BufferHandle results, const GpuSphereLineParams& p) {
        if (!p.info[0] || !p.info[2] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({centres, queries, surface, warp, results})) return false;
        return set_.encode(d, LineCube, {centres, queries, surface, warp, results}, &p, sizeof p, p.info[0]);
    }
    // Geodesic sphere: faces / first / adj from spatial::packGpuGeodesicSphere (its centres are `centres`).
    bool encodeGeodesic(gfx::Device& d, gfx::BufferHandle centres, gfx::BufferHandle queries, gfx::BufferHandle surface, gfx::BufferHandle faces,
                        gfx::BufferHandle first, gfx::BufferHandle adj, gfx::BufferHandle results, const GpuSphereLineParams& p) {
        if (!p.info[0] || !p.info[2] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({centres, queries, surface, faces, first, adj, results}))
            return false;
        return set_.encode(d, LineGeodesic, {centres, queries, surface, faces, first, adj, results}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
