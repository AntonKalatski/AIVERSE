#pragma once
#include "GpuGridNavigation.h"
#include "SparseVolumeFlowField.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twin of SparseVolumeFlowField.h (NAV stage 3b), bit-identical, one shader body for Vulkan / GLES / Metal.
//  - Slots: the candidate bricks of the region (sparseFlowCandidateBricks: every allowed brick that is not entirely
//    solid, sorted). Voxel thread i = slot * 512 + local; the global voxel index has the same form on the CPU side
//    of the comparison (gpuSparseFlowIndex). Voxels of other bricks are solid, as on the CPU (region = wall).
//  - Integration field: in-place parallel Bellman-Ford. A sweep pulls value(v) = min(value(v), value(n) + step cost)
//    over the legal forward steps v -> n (26 neighbours, 10 / 14 / 17, no corner cutting) and, one thread per link
//    edge, value(from) = min(value(from), value(to) + cost). Values only decrease and are always costs of real walks,
//    so the fixed point is the shortest-distance field: equal to the CPU Dijkstra. The host encodes sweeps in short
//    batches and stops when a batch improved nothing (counter[0]). Reads within a dispatch may see older values (still
//    costs of real walks); a batch that improved nothing started after a barrier, so it proves the fixed point. Plain
//    loads like GpuGridNavigation (the earlier atomicAdd(v, 0) loads and private array lost the device on Adreno).
//  - Directions: the CPU codes (k in 0..25 in kSparseFlowSteps order, kSparseFlowLink + edge, kSparseFlowNone), the
//    same order and strict-less tie break; links from a binary search over the out-list sorted by (voxel, edge).
//  Limits: slots * 512 + link edges <= kMaxGpuQueryEntries (about 8191 bricks); values must stay below 2^31.
//
// Words buffer (gpuSparseFlowWords):
//   [0] S slots, [1] E link edges, [2] neighbour table base, [3] edge base, [4] out-list base, [5] out-list count,
//   [6..7] 0, [8 + 16 s] the slot's 16-word solid mask (bounds included),
//   [nbr + 27 s + (bx+1) + 3 (by+1) + 9 (bz+1)] slot of the neighbour brick or 0xffffffff,
//   [edge + 4 e] (from voxel, to voxel, cost, edge | disabled << 31) in GridLinks edge order (voxel 0xffffffff:
//   the end is not a free voxel of a slot), [out + 4 j] the same entries with both ends resolved, sorted by
//   (from voxel, edge).
struct alignas(16) GpuSparseFlowParams {
    std::array<uint32_t, 4> info{};   // voxel threads (S * 512), link edges, goals, 0
};

// Global voxel index of v among the slots (0xffffffff when v is not in a slot or is solid there).
inline uint32_t gpuSparseFlowIndex(const SparseNavVolume& vol, const std::vector<NavVoxel>& slots, NavVoxel v) {
    const NavVoxel k = navBrickOf(v);
    const auto it = std::lower_bound(slots.begin(), slots.end(), k);
    if (it == slots.end() || *it != k || vol.solid(v)) return kSparseFlowInfinity;
    return uint32_t(it - slots.begin()) * kNavBrickVoxels + navLocalIndex(v);
}
inline std::vector<uint32_t> gpuSparseFlowWords(const SparseNavVolume& vol, const std::vector<NavVoxel>& slots, const SparseFlowLinks& links = {}) {
    const uint32_t S = uint32_t(slots.size());
    const bool lk = links.active() && links.links->nodes() == links.voxels.size();
    const uint32_t E = lk ? uint32_t(links.links->edgeCount()) : 0u;
    std::vector<uint32_t> w(8, 0);
    w[0] = S; w[1] = E;
    for (const auto& k : slots) { const auto m = sparse_flow_detail::brickMask(vol, k); w.insert(w.end(), m.begin(), m.end()); }
    w[2] = uint32_t(w.size());
    for (const auto& k : slots)
        for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            const NavVoxel n{k[0] + x, k[1] + y, k[2] + z};
            const auto it = std::lower_bound(slots.begin(), slots.end(), n);
            w.push_back(it != slots.end() && *it == n ? uint32_t(it - slots.begin()) : kSparseFlowInfinity);
        }
    w[3] = uint32_t(w.size());
    std::vector<std::array<uint32_t, 4>> out;
    for (uint32_t e = 0; e < E; ++e) {
        const auto& x = links.links->edge(e);
        const uint32_t f = gpuSparseFlowIndex(vol, slots, links.voxels[x.from]), t = gpuSparseFlowIndex(vol, slots, links.voxels[x.to]);
        const std::array<uint32_t, 4> entry{f, t, x.cost, e | (links.links->enabled(e) ? 0u : 0x80000000u)};
        w.insert(w.end(), entry.begin(), entry.end());
        if (f != kSparseFlowInfinity && t != kSparseFlowInfinity) out.push_back(entry);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a[0] != b[0] ? a[0] < b[0] : (a[3] & 0x7fffffffu) < (b[3] & 0x7fffffffu); });
    w[4] = uint32_t(w.size()); w[5] = uint32_t(out.size());
    for (const auto& o : out) w.insert(w.end(), o.begin(), o.end());
    return w;
}
// Goal voxel indices (goals outside the slots or solid are dropped, as the CPU seeds nothing for them).
inline std::vector<uint32_t> gpuSparseFlowGoals(const SparseNavVolume& vol, const std::vector<NavVoxel>& slots, std::span<const NavVoxel> goals) {
    std::vector<uint32_t> g;
    for (const auto& v : goals) { const uint32_t i = gpuSparseFlowIndex(vol, slots, v); if (i != kSparseFlowInfinity) g.push_back(i); }
    return g;
}
inline GpuSparseFlowParams gpuSparseFlowParams(const std::vector<uint32_t>& words, uint32_t goals) {
    GpuSparseFlowParams p;
    p.info = {words[0] * kNavBrickVoxels, words[1], goals, 0};
    return p;
}

namespace gpu_sparse_flow_detail {
inline constexpr char kGlslArgs[] = "#define WB\n#define WA\n#define VLOAD(at) ATOMIC_LOAD(values,at)\n";
inline constexpr char kMetalArgs[] = "#define WB device const uint* words,\n#define WA words,\n#define VLOAD(at) ATOMIC_LOAD(values,at)\n";
inline constexpr char kFunctions[] = R"S(
#define INF 0xffffffffu
// Plain ifs instead of nested selects: Adreno (Galaxy A05s) evaluated k < a ? x : (k < b ? x : y) as y.
int brickStep(int v){int r=0;if(v<0)r=-1;if(v>7)r=1;return r;}   // -1, 0, 1: the neighbour brick along one axis
uint stepCost(int axes){uint c=17u;if(axes==1)c=10u;if(axes==2)c=14u;return c;}
// global index of local voxel (x, y, z) in -1..8 of slot s, INF when solid or not in a slot
uint fAt(WB uint s,int x,int y,int z){
    int bx=brickStep(x),by=brickStep(y),bz=brickStep(z);
    uint ns=words[words[2]+27u*s+uint((bx+1)+3*((by+1)+3*(bz+1)))];
    if(ns==INF)return INF;
    uint l=uint(x-8*bx)+8u*(uint(y-8*by)+8u*uint(z-8*bz));
    if(((words[8u+16u*ns+(l>>5u)]>>(l&31u))&1u)!=0u)return INF;
    return ns*512u+l;
}
// no corner cutting: every axis neighbour of a diagonal step is free (computed directly, no private neighbour array:
// the kernel with a dynamically indexed array of 27 lost the device on Adreno, Galaxy A05s)
bool stepClear(WB uint s,int x,int y,int z,int dx,int dy,int dz){
    return !((dx!=0&&fAt(WA s,x+dx,y,z)==INF)||(dy!=0&&fAt(WA s,x,y+dy,z)==INF)||(dz!=0&&fAt(WA s,x,y,z+dz)==INF));
}
uint outFirst(WB uint v){
    uint ob=words[4],n=words[5],lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(words[ob+4u*m]<v)lo=m+1u;else hi=m;}
    return lo;
}
)S";
inline constexpr char kClear[] = R"S(
    if(i<4u)counter[i]=0u;
    if(i>=p.info.x)return;
    values[i]=0xffffffffu;
)S";
inline constexpr char kSeed[] = R"S(
    if(i>=p.info.z)return;
    uint g=goals[i];
    if(g<p.info.x)values[g]=0u;
)S";
inline constexpr char kCounterReset[] = R"S(
    if(i<4u)counter[i]=0u;
)S";
inline constexpr char kSweep[] = R"S(
    uint VT=p.info.x;
    if(i>=VT+p.info.y)return;
    if(i>=VT){
        uint b=words[3]+4u*(i-VT);
        uint f=words[b],t=words[b+1u];
        if((words[b+3u]&0x80000000u)!=0u||f==INF||t==INF)return;
        uint vt=VLOAD(t);
        if(vt==INF)return;
        uint c=vt+words[b+2u];
        if(c<VLOAD(f)){ATOMIC_MIN(values,f,c);ATOMIC_ADD(counter,0u,1u);}
        return;
    }
    uint s=i>>9u,l=i&511u;
    if(((words[8u+16u*s+(l>>5u)]>>(l&31u))&1u)!=0u)return;
    int x=int(l&7u),y=int((l>>3u)&7u),z=int(l>>6u);
    uint old=VLOAD(i),best=old;
    for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
        if(dx==0&&dy==0&&dz==0)continue;
        uint n=fAt(WA s,x+dx,y+dy,z+dz);
        if(n==INF)continue;
        int axes=abs(dx)+abs(dy)+abs(dz);
        if(axes>1&&!stepClear(WA s,x,y,z,dx,dy,dz))continue;
        uint vn=VLOAD(n);
        if(vn==INF)continue;
        uint t=vn+stepCost(axes);
        if(t<best)best=t;
    }
    if(best<old){ATOMIC_MIN(values,i,best);ATOMIC_ADD(counter,0u,1u);}
)S";
inline constexpr char kDirs[] = R"S(
    if(i>=p.info.x)return;
    uint s=i>>9u,l=i&511u;
    uint d=INF,vx=values[i];
    if(((words[8u+16u*s+(l>>5u)]>>(l&31u))&1u)==0u&&vx!=0u&&vx!=INF){
        int x=int(l&7u),y=int((l>>3u)&7u),z=int(l>>6u);
        uint best=INF,code=0u;
        for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            if(dx==0&&dy==0&&dz==0)continue;
            uint k=code;code=code+1u;
            uint n=fAt(WA s,x+dx,y+dy,z+dz);
            if(n==INF)continue;
            int axes=abs(dx)+abs(dy)+abs(dz);
            if(axes>1&&!stepClear(WA s,x,y,z,dx,dy,dz))continue;
            uint vn=values[n];
            if(vn==INF)continue;
            uint t=vn+stepCost(axes);
            if(t<best){best=t;d=k;}
        }
        uint ob=words[4],n=words[5];
        for(uint j=outFirst(WA i);j<n;++j){
            uint b=ob+4u*j;
            if(words[b]!=i)break;
            if((words[b+3u]&0x80000000u)!=0u)continue;
            uint vt=values[words[b+1u]];
            if(vt==INF)continue;
            uint t=vt+words[b+2u];
            if(t<best){best=t;d=26u+(words[b+3u]&0x7fffffffu);}
        }
    }
    dirs[i]=d;
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info;";
    auto both = [&](std::initializer_list<GpuKernelBinding> b, const char* body, uint32_t n, bool fns) {
        auto fn = [&](bool metal) { return fns ? std::string(metal ? kMetalArgs : kGlslArgs) + "// @functions\n" + kFunctions : std::string(); };
        return GpuKernelSet::Source{gpuKernelSource(true, b, params, fn(true), body), gpuKernelSource(false, b, params, fn(false), body), n};
    };
    return {
        both({{"uint", "values", false}, {"uint", "counter", false}}, kClear, 2, false),
        both({{"uint", "goals"}, {"uint", "values", false}}, kSeed, 2, false),
        both({{"uint", "words"}, {"uint", "values", false, true}, {"uint", "counter", false, true}}, kSweep, 3, true),
        both({{"uint", "words"}, {"uint", "values"}, {"uint", "dirs", false}}, kDirs, 3, true),
        both({{"uint", "counter", false}}, kCounterReset, 1, false)};
}
} // namespace gpu_sparse_flow_detail

class GpuSparseVolumeFlowField {
    GpuKernelSet set_;
    enum K : uint32_t { Clear, Seed, Sweep, Dirs, CounterReset };
    static bool valid(const GpuSparseFlowParams& p) {
        return p.info[0] && uint64_t(p.info[0]) + p.info[1] <= kMaxGpuQueryEntries;
    }
public:
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_sparse_flow_detail::sources(), "NAV GPU sparse flow field"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // values = INF, counter = 0, goals seeded with 0 (p.info[2] goal indices; none is allowed).
    bool encodeInit(gfx::Device& d, gfx::BufferHandle goals, gfx::BufferHandle values, gfx::BufferHandle counter, const GpuSparseFlowParams& p) {
        if (!valid(p) || !gpuBuffersDistinct({goals, values, counter})) return false;
        if (!set_.encode(d, Clear, {values, counter}, &p, sizeof p, p.info[0])) return false;
        return !p.info[2] || set_.encode(d, Seed, {goals, values}, &p, sizeof p, p.info[2]);
    }
    // Resets the counter, then `sweeps` relaxation sweeps (voxels and link edges); counter[0] = improvements.
    bool encodeSweeps(gfx::Device& d, gfx::BufferHandle words, gfx::BufferHandle values, gfx::BufferHandle counter, const GpuSparseFlowParams& p,
                      uint32_t sweeps) {
        if (!valid(p) || !sweeps || !gpuBuffersDistinct({words, values, counter}) || !set_.encode(d, CounterReset, {counter}, &p, sizeof p, 4)) return false;
        for (uint32_t s = 0; s < sweeps; ++s)
            if (!set_.encode(d, Sweep, {words, values, counter}, &p, sizeof p, p.info[0] + p.info[1])) return false;
        return true;
    }
    bool encodeDirections(gfx::Device& d, gfx::BufferHandle words, gfx::BufferHandle values, gfx::BufferHandle dirs, const GpuSparseFlowParams& p) {
        return valid(p) && gpuBuffersDistinct({words, values, dirs}) && set_.encode(d, Dirs, {words, values, dirs}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
