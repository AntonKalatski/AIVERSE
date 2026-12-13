#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuRadixSort.h"
#include "GridPathfinding.h"

namespace aiverse::nav {

// GPU kernel scaffolding shared with SPATIUM (engine/spatial/GpuComputeKernel.h).
using spatial::GpuKernelBinding;
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;
namespace gpu_query_detail = spatial::gpu_query_detail;
namespace gpu_radix_detail = spatial::gpu_radix_detail;

// GPU twins of GridPathfinding.h (SPATIUM stage 45).
//  - Integration field: parallel in-place Bellman-Ford. Every sweep, each cell
//    takes min(value, value[n] + step(x->n)) with an atomic min and counts the
//    cells that improved. Values only decrease and always are lengths of real
//    paths, so the fixpoint is the unique shortest-distance field: equal bit
//    for bit to gridIntegrationField. The host encodes sweeps in batches and
//    stops when a batch improved nothing (readback of one counter).
//  - Flow directions: gridFlowDirections, one thread per cell (0xff = none).
//  - HPA* intra-cluster tables: the same relaxation restricted to one cluster
//    per source entrance (forward costs, cells outside the cluster are walls);
//    gpuHpaTables() reads the node-to-node tables that GridHpa::setIntraTable
//    accepts, equal to the CPU GridHpa::intraTable.
//  - Off-mesh links (GridLinks.h, NAV stage 2): GridLinks::gpuSection()
//    appended to the cost buffer at extra.y with extra.z = 1. Sweeps also
//    take value[to] + cost over the enabled links leaving a cell; directions
//    are then the codes of gridFlowDirectionsLinked (k, 8 + edge, 0xffffffff).
//    HPA* tables need no change: link ends are ordinary sources.
// Cost grid: one uint per cell (0 blocked, 1..255).
struct alignas(16) GpuNavParams {
    std::array<uint32_t,4> info{};  // width, height, cells, goals | sources
    std::array<uint32_t,4> extra{}; // cluster size (HPA), link section offset, links present, 0
};
struct GpuNavBuffers {
    gfx::BufferHandle cost;      // uint per cell
    gfx::BufferHandle goals;     // uint goal cells | uvec4 HPA sources (cell, x0, y0, w | h << 16)
    gfx::BufferHandle values;    // uint per cell | per (source, local cell) for HPA
    gfx::BufferHandle counter;   // uint[4]
    gfx::BufferHandle dirs;      // uint per cell (flow directions)
};

namespace gpu_nav_detail {
inline constexpr char kDecl[]=R"S(
// @functions
int stepTo(uint w,uint h,uint u,int k,OUT(uint) c,COSTPARAM){
    int dxs[8]=DXS;int dys[8]=DYS;
    int x=int(u%w),y=int(u/w),nx=x+dxs[k],ny=y+dys[k];
    if(nx<0||ny<0||nx>=int(w)||ny>=int(h))return -1;
    uint v=uint(ny)*w+uint(nx);
    if(cost[v]==0u)return -1;
    if(k>=4&&(cost[uint(y)*w+uint(nx)]==0u||cost[uint(ny)*w+uint(x)]==0u))return -1;
    c=(k>=4?14u:10u)*cost[v];
    return int(v);
}
uint linkFirst(uint lb,uint u,COSTPARAM){
    uint n=cost[lb],lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(cost[lb+1u+4u*m]<u)lo=m+1u;else hi=m;}
    return lo;
}
)S";
inline constexpr char kClear[]=R"S(
    if(i<4u)counter[i]=0u;
    if(i>=p.info.z)return;
    values[i]=0xffffffffu;
)S";
inline constexpr char kSeed[]=R"S(
    if(i>=p.info.w)return;
    uint g=goals[i];
    if(g<p.info.z&&cost[g]!=0u)values[g]=0u;
)S";
inline constexpr char kCounterReset[]=R"S(
    if(i<4u)counter[i]=0u;
)S";
inline constexpr char kSweep[]=R"S(
    if(i>=p.info.z||cost[i]==0u)return;
    uint old=ATOMIC_LOAD(values,i),best=old;
    for(int k=0;k<8;++k){
        uint c;int n=stepTo(p.info.x,p.info.y,i,k,c,COSTARG);
        if(n<0)continue;
        uint vn=ATOMIC_LOAD(values,uint(n));
        if(vn==0xffffffffu)continue;
        uint t=vn+c;
        if(t<best)best=t;
    }
    if(p.extra.z!=0u){
        uint lb=p.extra.y,n=cost[lb];
        for(uint j=linkFirst(lb,i,COSTARG);j<n;++j){
            uint b=lb+1u+4u*j;
            if(cost[b]!=i)break;
            uint to=cost[b+1u];
            if((cost[b+3u]&0x80000000u)!=0u||cost[to]==0u)continue;
            uint vn=ATOMIC_LOAD(values,to);
            if(vn==0xffffffffu)continue;
            uint t=vn+cost[b+2u];
            if(t<best)best=t;
        }
    }
    if(best<old){ATOMIC_MIN(values,i,best);ATOMIC_ADD(counter,0u,1u);}
)S";
inline constexpr char kDirs[]=R"S(
    if(i>=p.info.z)return;
    bool lk=p.extra.z!=0u;
    uint d=lk?0xffffffffu:0xffu;
    uint vx=values[i];
    if(cost[i]!=0u&&vx!=0u&&vx!=0xffffffffu){
        uint best=0xffffffffu;
        for(int k=0;k<8;++k){
            uint c;int n=stepTo(p.info.x,p.info.y,i,k,c,COSTARG);
            if(n<0||values[uint(n)]==0xffffffffu)continue;
            uint t=values[uint(n)]+c;
            if(t<best){best=t;d=uint(k);}
        }
        if(lk){
            uint lb=p.extra.y,n=cost[lb];
            for(uint j=linkFirst(lb,i,COSTARG);j<n;++j){
                uint b=lb+1u+4u*j;
                if(cost[b]!=i)break;
                uint to=cost[b+1u];
                if((cost[b+3u]&0x80000000u)!=0u||cost[to]==0u||values[to]==0xffffffffu)continue;
                uint t=values[to]+cost[b+2u];
                if(t<best){best=t;d=8u+(cost[b+3u]&0x7fffffffu);}
            }
        }
    }
    dirs[i]=d;
)S";
// HPA: thread = source * K*K + local cell; forward costs inside the cluster.
inline constexpr char kHpaClear[]=R"S(
    uint kk=p.extra.x*p.extra.x;
    if(i<4u)counter[i]=0u;
    if(i>=p.info.w*kk)return;
    uvec4 s=sources[i/kk];
    uint l=i%kk,lx=l%p.extra.x,ly=l/p.extra.x;
    uint cell=(s.z+ly)*p.info.x+s.y+lx;
    values[i]=cell==s.x?0u:0xffffffffu;
)S";
inline constexpr char kHpaSweep[]=R"S(
    uint K=p.extra.x,kk=K*K;
    if(i>=p.info.w*kk)return;
    uvec4 s=sources[i/kk];
    uint cw=s.w&0xffffu,ch=s.w>>16u;
    uint l=i%kk,lx=l%K,ly=l/K;
    if(lx>=cw||ly>=ch)return;
    uint v=(s.z+ly)*p.info.x+s.y+lx;
    if(cost[v]==0u)return;
    uint base=(i/kk)*kk;
    uint old=ATOMIC_LOAD(values,i),best=old;
    for(int k=0;k<8;++k){
        uint c;int u=stepTo(p.info.x,p.info.y,v,k,c,COSTARG);   // neighbour u of v
        if(u<0)continue;
        uint ux=uint(u)%p.info.x,uy=uint(u)/p.info.x;
        if(ux<s.y||uy<s.z||ux>=s.y+cw||uy>=s.z+ch)continue;
        uint vu=ATOMIC_LOAD(values,base+(uy-s.z)*K+(ux-s.y));
        if(vu==0xffffffffu)continue;
        uint t=vu+(k>=4?14u:10u)*cost[v];                         // step u -> v enters v
        if(t<best)best=t;
    }
    if(best<old){ATOMIC_MIN(values,i,best);ATOMIC_ADD(counter,0u,1u);}
)S";
inline std::string decl(bool metal){
    std::string s=kDecl;
    s=gpu_radix_detail::replaceAll(s,"DXS",metal?"{1,-1,0,0,1,-1,1,-1}":"int[8](1,-1,0,0,1,-1,1,-1)");
    s=gpu_radix_detail::replaceAll(s,"DYS",metal?"{0,0,1,-1,1,1,-1,-1}":"int[8](0,0,1,-1,1,1,-1,-1)");
    return gpu_radix_detail::replaceAll(s,"COSTPARAM",metal?"device const uint* cost":"int unusedCost");
}
inline std::string body(const char* b,bool metal){return gpu_radix_detail::replaceAll(b,"COSTARG",metal?"cost":"0");}
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 info; uvec4 extra;";
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* text,uint32_t n){
        const bool steps=std::string(text).find("stepTo")!=std::string::npos;
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,steps?decl(true):"",body(text,true)),
                                    gpuKernelSource(false,b,params,steps?decl(false):"",body(text,false)),n};
    };
    return {
        both({{"uint","cost"},{"uint","values",false},{"uint","counter",false}},kClear,3),
        both({{"uint","cost"},{"uint","goals"},{"uint","values",false}},kSeed,3),
        both({{"uint","cost"},{"uint","values",false,true},{"uint","counter",false,true}},kSweep,3),
        both({{"uint","cost"},{"uint","values"},{"uint","dirs",false}},kDirs,3),
        both({{"uint","cost"},{"uvec4","sources"},{"uint","values",false},{"uint","counter",false}},kHpaClear,4),
        both({{"uint","cost"},{"uvec4","sources"},{"uint","values",false,true},{"uint","counter",false,true}},kHpaSweep,4),
        both({{"uint","counter",false}},kCounterReset,1)};
}
} // namespace gpu_nav_detail

class GpuGridNavigation {
    GpuKernelSet set_;
    enum K {Clear,Seed,Sweep,Dirs,HpaClear,HpaSweep,CounterReset};
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_nav_detail::sources(),"SPATIUM GPU grid navigation");
    }
    static bool validGrid(const GpuNavParams& p){return p.info[0]&&p.info[1]&&uint64_t(p.info[0])*p.info[1]==p.info[2]&&p.info[2]<=kMaxGpuQueryEntries;}
    // Clears the field and the counter, seeds goals (p.info[3] goal cells).
    bool encodeFieldInit(gfx::Device& d,const GpuNavBuffers& b,const GpuNavParams& p){
        if(!validGrid(p)||!p.info[3]||!gpuBuffersDistinct({b.cost,b.goals,b.values,b.counter}))return false;
        return set_.encode(d,Clear,{b.cost,b.values,b.counter},&p,sizeof p,p.info[2])&&
               set_.encode(d,Seed,{b.cost,b.goals,b.values},&p,sizeof p,p.info[3]);
    }
    // Resets the counter, then `sweeps` relaxation sweeps; counter[0] = improvements.
    bool encodeFieldSweeps(gfx::Device& d,const GpuNavBuffers& b,const GpuNavParams& p,uint32_t sweeps){
        if(!validGrid(p)||!sweeps||!set_.encode(d,CounterReset,{b.counter},&p,sizeof p,4))return false;
        for(uint32_t s=0;s<sweeps;++s)if(!set_.encode(d,Sweep,{b.cost,b.values,b.counter},&p,sizeof p,p.info[2]))return false;
        return true;
    }
    bool encodeDirections(gfx::Device& d,const GpuNavBuffers& b,const GpuNavParams& p){
        return validGrid(p)&&gpuBuffersDistinct({b.cost,b.values,b.dirs})&&set_.encode(d,Dirs,{b.cost,b.values,b.dirs},&p,sizeof p,p.info[2]);
    }
    // HPA tables: p.info[3] sources (uvec4 per source), p.extra[0] = cluster size K;
    // values: sources*K*K uints.
    bool encodeHpaInit(gfx::Device& d,const GpuNavBuffers& b,const GpuNavParams& p){
        const uint64_t n=uint64_t(p.info[3])*p.extra[0]*p.extra[0];
        if(!validGrid(p)||!p.info[3]||!p.extra[0]||n>kMaxGpuQueryEntries)return false;
        return set_.encode(d,HpaClear,{b.cost,b.goals,b.values,b.counter},&p,sizeof p,uint32_t(n));
    }
    bool encodeHpaSweeps(gfx::Device& d,const GpuNavBuffers& b,const GpuNavParams& p,uint32_t sweeps){
        const uint64_t n=uint64_t(p.info[3])*p.extra[0]*p.extra[0];
        if(!validGrid(p)||!sweeps||!n||n>kMaxGpuQueryEntries||!set_.encode(d,CounterReset,{b.counter},&p,sizeof p,4))return false;
        for(uint32_t s=0;s<sweeps;++s)if(!set_.encode(d,HpaSweep,{b.cost,b.goals,b.values,b.counter},&p,sizeof p,uint32_t(n)))return false;
        return true;
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};
// One uvec4 per HPA node (cluster order, then node order): the sources of the GPU table build.
inline std::vector<std::array<uint32_t,4>> gpuHpaSources(const GridHpa& hpa,const NavGrid& g){
    std::vector<std::array<uint32_t,4>> out;
    const uint32_t K=hpa.clusterSize();
    for(uint32_t c=0;c<hpa.clusterNodes().size();++c){
        const uint32_t x0=(c%hpa.clustersX())*K,y0=(c/hpa.clustersX())*K;
        const uint32_t w=std::min(K,g.width-x0),h=std::min(K,g.height-y0);
        for(uint32_t n:hpa.clusterNodes()[c])out.push_back({hpa.nodes()[n].cell,x0,y0,w|(h<<16)});
    }
    return out;
}
// Node-to-node tables per cluster from the GPU fields (row-major, as GridHpa::intraTable).
inline std::vector<std::vector<uint32_t>> gpuHpaTables(const GridHpa& hpa,const NavGrid& g,const std::vector<uint32_t>& fields){
    std::vector<std::vector<uint32_t>> out;
    const uint32_t K=hpa.clusterSize();
    size_t source=0;
    for(uint32_t c=0;c<hpa.clusterNodes().size();++c){
        const auto& list=hpa.clusterNodes()[c];
        const uint32_t x0=(c%hpa.clustersX())*K,y0=(c/hpa.clustersX())*K;
        std::vector<uint32_t> t(list.size()*list.size());
        for(size_t a=0;a<list.size();++a,++source)for(size_t b=0;b<list.size();++b){
            const uint32_t cell=hpa.nodes()[list[b]].cell,lx=cell%g.width-x0,ly=cell/g.width-y0;
            t[a*list.size()+b]=fields[source*K*K+ly*K+lx];
        }
        out.push_back(std::move(t));
    }
    return out;
}

} // namespace aiverse::nav
