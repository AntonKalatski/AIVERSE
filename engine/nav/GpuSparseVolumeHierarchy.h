#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "SparseVolumeHierarchy.h"
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {
using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;

// GPU twins of SparseVolumeHierarchy.h, bit-identical with the CPU (Vulkan, OpenGL ES and Metal from one body):
//  - Costs, caps.z threads per cached cluster (dispatched in chunks, info.w = first cluster): the k x k intra-cluster cost
//    table (octile in a FreeBox, an integer Dijkstra over the 512 voxels of a Mixed brick from a node). Thread slot s of a
//    cluster computes rows s, s + caps.z, ... (caps.z = 0 or 1: one thread does every row; caps.z >= largest cluster: one
//    row per thread, the short submissions mobile GPUs need). Written to the dist buffer in the layout of
//    gpuSparseHierarchyDist (cluster order, row-major per cluster).
//  - Query, one thread per query: SparseVolumeHierarchy::findPath - start / goal rows, the abstract A* over voxel-keyed
//    nodes (node table + open-addressing hash; node ids in insertion order like the CPU, keys (f, h, id)), closed-form
//    clusters of absent bricks, off-mesh links with the LinkHeuristic bound, then refinement to the voxel path
//    (FreeBox walk, A* inside Mixed bricks). Reads the dist buffer written by Costs (or uploaded from the CPU).
// Entrance selection (which crossings each cached cluster has) stays on the CPU: the hierarchy's cluster data are
// packed once into the data buffer (gpuSparseHierarchyData), like the step tables of GpuCellSearch.h.
// Data buffer (uint): SparseNavVolume::gpuWords at 0; at hierBase: C, NN (nodes), X (crossings), then C keys (x, y, z),
// C + 1 node firsts, C kinds (1 FreeBox, 2 Mixed), C dist firsts, NN node words (local | (anchor + 1) << 9),
// NN + 1 cross firsts, X crossings (x, y, z, cost); at anchorBase: anchors (x, y, z); at linkBase: GridLinks::gpuSection.
// Queries: 2 uvec4 (sx, sy, sz, max expansions), (gx, gy, gz, inflate shift). Results: 2 uvec4 (found, expanded, voxel count,
// status), (cost, abstract node count, touched nodes, 0); status: 2 heap overflow, 4 path overflow, 8 solid end,
// 16 node table full, 32 row overflow. Path: uvec4 (x, y, z, link + 1) per voxel.
// Portability note (lavapipe / llvmpipe): both kernels touch every buffer before their first branch, and Costs keeps
// one code path for both brick kinds. Without that, llvmpipe treated buffer bindings first used inside divergent loops
// as per-lane values and dereferenced a null binding when such a block ran with no lane active (Vulkan only).
inline constexpr uint32_t kGpuSparseBrickHeap = 512u * 26u + 16u;   // pushes of one brick Dijkstra / A*

struct alignas(16) GpuSparseHierarchyParams {
    std::array<uint32_t, 4> info{};   // threads (clusters or queries), scratch stride, heap capacity, path capacity (Costs: first cluster)
    std::array<uint32_t, 4> sec{};    // hier base, anchor base, link base, links on
    std::array<uint32_t, 4> hier{};   // clusters, nodes, crossings, 0
    std::array<uint32_t, 4> caps{};   // node table capacity, hash capacity, row capacity, 0
};

struct GpuSparseHierarchyData {
    std::vector<uint32_t> words;
    uint32_t hierBase = 0, anchorBase = 0, linkBase = 0, linksOn = 0;
    uint32_t clusters = 0, nodes = 0, cross = 0, distWords = 0, maxClusterNodes = 0, edges = 0;
};

inline GpuSparseHierarchyData gpuSparseHierarchyData(const SparseVolumeHierarchy& h, const GridLinks* links) {
    GpuSparseHierarchyData d;
    d.words = h.volume().gpuWords();
    const auto& cl = h.clusters();
    d.hierBase = uint32_t(d.words.size());
    d.clusters = uint32_t(cl.size());
    for (const auto& c : cl) {
        d.nodes += uint32_t(c.nodes.size()); d.cross += uint32_t(c.cross.size()); d.distWords += uint32_t(c.dist.size());
        d.maxClusterNodes = std::max(d.maxClusterNodes, uint32_t(c.nodes.size()));
    }
    auto& w = d.words;
    w.push_back(d.clusters); w.push_back(d.nodes); w.push_back(d.cross);
    for (const auto& c : cl) for (int a = 0; a < 3; ++a) w.push_back(uint32_t(c.key[size_t(a)]));
    uint32_t nf = 0, df = 0, cf = 0;
    for (const auto& c : cl) { w.push_back(nf); nf += uint32_t(c.nodes.size()); }
    w.push_back(nf);
    for (const auto& c : cl) w.push_back(uint32_t(c.kind));
    for (const auto& c : cl) { w.push_back(df); df += uint32_t(c.dist.size()); }
    for (const auto& c : cl)
        for (size_t i = 0; i < c.nodes.size(); ++i) w.push_back(uint32_t(c.nodes[i]) | ((c.anchor[i] == kSparseNoAnchor ? 0u : c.anchor[i] + 1u) << 9));
    for (const auto& c : cl) {
        for (size_t i = 0; i < c.nodes.size(); ++i) w.push_back(cf + c.crossFirst[i]);
        cf += uint32_t(c.cross.size());
    }
    w.push_back(cf);
    for (const auto& c : cl) for (const auto& x : c.cross) { for (int a = 0; a < 3; ++a) w.push_back(uint32_t(x.to[size_t(a)])); w.push_back(x.cost); }
    d.anchorBase = uint32_t(w.size());
    for (const auto& a : h.anchors()) for (int k = 0; k < 3; ++k) w.push_back(uint32_t(a[size_t(k)]));
    d.linkBase = uint32_t(w.size());
    if (links && !links->empty()) { const auto s = links->gpuSection(); w.insert(w.end(), s.begin(), s.end()); d.linksOn = 1; d.edges = uint32_t(links->edgeCount()); }
    else w.push_back(0);
    return d;
}
// The CPU intra-cluster tables in the dist buffer layout.
inline std::vector<uint32_t> gpuSparseHierarchyDist(const SparseVolumeHierarchy& h) {
    std::vector<uint32_t> w;
    for (const auto& c : h.clusters()) w.insert(w.end(), c.dist.begin(), c.dist.end());
    if (w.empty()) w.push_back(0);
    return w;
}
inline uint32_t gpuSparseCostStride() { return 512u; }
inline uint32_t gpuSparseQueryStride(uint32_t nodeCap, uint32_t hashCap, uint32_t rowCap, uint32_t edges) {
    return 7u * nodeCap + hashCap + 2u * rowCap + 1u + 1024u + 192u + 2u * edges + nodeCap;
}
inline GpuSparseHierarchyParams gpuSparseHierarchyParams(const GpuSparseHierarchyData& d, uint32_t threads, uint32_t stride, uint32_t heapCap,
                                                         uint32_t pathCap = 0, uint32_t nodeCap = 0, uint32_t hashCap = 0, uint32_t rowCap = 0) {
    GpuSparseHierarchyParams p;
    p.info = {threads, stride, heapCap, pathCap};
    p.sec = {d.hierBase, d.anchorBase, d.linkBase, d.linksOn};
    p.hier = {d.clusters, d.nodes, d.cross, 0};
    p.caps = {nodeCap, hashCap, rowCap, 0};
    return p;
}

namespace gpu_sparse_hier_detail {
inline constexpr char kGlslArgs[] = "#define DB\n#define DA\n#define SB\n#define SA\n#define HB\n#define HA\n";
inline constexpr char kMetalArgs[] =
    "#define DB device const uint* data,\n#define DA data,\n#define SB device uint* scratch,\n#define SA scratch,\n#define HB device uvec4* heap,\n#define HA heap,\n";
inline constexpr char kCommon[] = R"S(
#define INF 0xffffffffu
bool hLess(uvec4 a,uvec4 b){return a.x!=b.x?a.x<b.x:(a.y!=b.y?a.y<b.y:a.z<b.z);}
uint satAdd(uint a,uint b){uint s=a+b;return (s<a||s==INF)?INF:s;}
int axesOf(ivec3 d){return (d.x!=0?1:0)+(d.y!=0?1:0)+(d.z!=0?1:0);}
uint sCost(int axes){return axes==1?10u:(axes==2?14u:17u);}
uint oct3(ivec3 a,ivec3 b){
    uint dx=uint(abs(a.x-b.x)),dy=uint(abs(a.y-b.y)),dz=uint(abs(a.z-b.z));
    uint m=max(dx,max(dy,dz)),c=min(dx,min(dy,dz)),md=dx+dy+dz-m-c;
    return 17u*c+14u*(md-c)+10u*(m-md);
}
bool same3(ivec3 a,ivec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
int cmp3(ivec3 a,ivec3 b){
    if(a.x!=b.x)return a.x<b.x?-1:1;
    if(a.y!=b.y)return a.y<b.y?-1:1;
    if(a.z!=b.z)return a.z<b.z?-1:1;
    return 0;
}
uint locOf(ivec3 v){return uint(v.x&7)+8u*(uint(v.y&7)+8u*uint(v.z&7));}
ivec3 voxOf(ivec3 key,uint l){return ivec3(key.x*8+int(l&7u),key.y*8+int((l>>3)&7u),key.z*8+int(l>>6));}
ivec3 brickOf(ivec3 v){return ivec3(v.x>>3,v.y>>3,v.z>>3);}
// the 26 offsets in CPU order (dz, dy, dx from -1, centre skipped)
ivec3 offOf(uint k){uint m=k<13u?k:k+1u;return ivec3(int(m%3u)-1,int((m/3u)%3u)-1,int(m/9u)-1);}
// order of two crossings of one node: local, then target voxel (= offset) lexicographic
bool pairLess(uint la,uint ka,uint lb,uint kb){
    if(la!=lb)return la<lb;
    return cmp3(offOf(ka),offOf(kb))<0;
}
uint hHash(ivec3 v,uint cap){return ((uint(v.x)*73856093u)^(uint(v.y)*19349663u)^(uint(v.z)*83492791u))%cap;}
)S";
inline constexpr char kBuffers[] = R"S(
ivec3 dVox(DB uint at){return ivec3(int(data[at]),int(data[at+1u]),int(data[at+2u]));}
bool vInside(DB ivec3 v){
    ivec3 lo=dVox(DA 0u),hi=dVox(DA 3u);
    return v.x>=lo.x&&v.y>=lo.y&&v.z>=lo.z&&v.x<hi.x&&v.y<hi.y&&v.z<hi.z;
}
int keyFind(DB uint base,uint n,ivec3 k){
    uint lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(cmp3(dVox(DA base+3u*m),k)<0)lo=m+1u;else hi=m;}
    if(lo<n&&cmp3(dVox(DA base+3u*lo),k)==0)return int(lo);
    return -1;
}
bool vSolid(DB ivec3 v){
    if(!vInside(DA v))return true;
    uint B=data[7];
    int b=keyFind(DA 8u,B,brickOf(v));
    if(b<0)return data[6]!=0u;
    uint w=data[8u+3u*B+uint(b)],st=w&3u;
    if(st!=2u)return st==1u;
    uint l=locOf(v);
    return ((data[8u+4u*B+(w>>2)+(l>>5)]>>(l&31u))&1u)!=0u;
}
bool vLegal(DB ivec3 p,ivec3 d){
    if(vSolid(DA p)||vSolid(DA p+d))return false;
    if(axesOf(d)==1)return true;
    if(d.x!=0&&vSolid(DA ivec3(p.x+d.x,p.y,p.z)))return false;
    if(d.y!=0&&vSolid(DA ivec3(p.x,p.y+d.y,p.z)))return false;
    if(d.z!=0&&vSolid(DA ivec3(p.x,p.y,p.z+d.z)))return false;
    return true;
}
// kind of a brick absent from the volume (closed-form clusters): 1 FreeBox, 0 Empty
uint absentKind(DB ivec3 key){
    if(data[6]!=0u)return 0u;
    ivec3 lo=dVox(DA 0u),hi=dVox(DA 3u);
    for(int a=0;a<3;++a){int r0=max(lo[a],key[a]*8),r1=min(hi[a],key[a]*8+8);if(r0>=r1)return 0u;}
    return 1u;
}
ivec3 closedEntrance(DB ivec3 key,ivec3 o){
    ivec3 lo=dVox(DA 0u),hi=dVox(DA 3u),a=ivec3(0,0,0);
    for(int k=0;k<3;++k){
        int r0=max(lo[k],key[k]*8),r1=min(hi[k],key[k]*8+8);
        a[k]=o[k]>0?key[k]*8+7:(o[k]<0?key[k]*8:((r0+r1-1)>>1));
    }
    return a;
}
bool hPush(HB uint base,uint cap,INOUT(uint) n,uvec4 e){
    if(n>=cap)return false;
    uint k=n;n=n+1u;
    while(k>0u){uint pa=(k-1u)/2u;if(!hLess(e,heap[base+pa]))break;heap[base+k]=heap[base+pa];k=pa;}
    heap[base+k]=e;
    return true;
}
uvec4 hPop(HB uint base,INOUT(uint) n){
    uvec4 top=heap[base];
    n=n-1u;
    uvec4 last=heap[base+n];
    uint k=0u;
    for(;;){
        uint c=2u*k+1u;
        if(c>=n)break;
        if(c+1u<n&&hLess(heap[base+c+1u],heap[base+c]))c=c+1u;
        if(!hLess(heap[base+c],last))break;
        heap[base+k]=heap[base+c];k=c;
    }
    if(n>0u)heap[base+k]=last;
    return top;
}
// Integer Dijkstra inside brick X from local src (rev: costs to src); values at scratch[G + local].
uint brickDijkstra(DB SB HB ivec3 X,uint src,bool rev,uint G,uint hb,uint cap){
    for(uint c=0u;c<512u;++c)scratch[G+c]=INF;
    uint hn=0u,st=0u;
    scratch[G+src]=0u;
    hPush(HA hb,cap,hn,uvec4(0u,src,0u,0u));
    while(hn>0u){
        uvec4 e=hPop(HA hb,hn);
        uint u=e.y;
        if(e.x!=scratch[G+u])continue;
        ivec3 pu=voxOf(X,u);
        for(uint kk=0u;kk<26u;++kk){
            ivec3 d=offOf(kk);
            ivec3 q=rev?pu-d:pu+d;
            if(!same3(brickOf(q),X))continue;
            if(rev?!vLegal(DA q,d):!vLegal(DA pu,d))continue;
            uint nd=e.x+sCost(axesOf(d)),v=locOf(q);
            if(nd<scratch[G+v]){scratch[G+v]=nd;if(!hPush(HA hb,cap,hn,uvec4(nd,v,0u,0u)))st|=2u;}
        }
    }
    return st;
}
)S";
// Costs: caps.z threads (row slots) per cached cluster.
inline constexpr char kCostsBody[] = R"S(
    uint R=max(p.caps.z,1u),slot=i%R;
    if(i/R>=p.info.x)return;
    uint HS=p.sec.x,C=p.hier.x,ci=i/R+p.info.w;
    if(ci>=C)return;
    uint KEYS=HS+3u,NF=KEYS+3u*C,KIND=NF+C+1u,DF=KIND+C,ND=DF+C;
    ivec3 X=dVox(DA KEYS+3u*ci);
    uint n0=data[NF+ci],k=data[NF+ci+1u]-n0,kind=data[KIND+ci],d0=data[DF+ci];
    uint G=i*p.info.y,hb=i*p.info.z,cap=p.info.z;
    scratch[G]=data[0];heap[hb]=uvec4(0u,0u,0u,0u);
    // One code path for both kinds (llvmpipe: lanes must not branch around the buffer accesses of the others): a
    // FreeBox runs no Dijkstra iteration and takes octile costs.
    bool mixed=kind==2u;
    for(uint a=slot;a<k;a+=R){
        uint src=data[ND+n0+a]&511u,hn=0u;
        for(uint c=0u;c<(mixed?512u:0u);++c)scratch[G+c]=INF;
        if(mixed){scratch[G+src]=0u;hPush(HA hb,cap,hn,uvec4(0u,src,0u,0u));}
        while(hn>0u){
            uvec4 e=hPop(HA hb,hn);
            uint u=e.y;
            if(e.x!=scratch[G+u])continue;
            ivec3 pu=voxOf(X,u);
            for(uint kk=0u;kk<26u;++kk){
                ivec3 d=offOf(kk),q=pu+d;
                if(!same3(brickOf(q),X))continue;
                if(!vLegal(DA pu,d))continue;
                uint nd=e.x+sCost(axesOf(d)),v=locOf(q);
                if(nd<scratch[G+v]){scratch[G+v]=nd;hPush(HA hb,cap,hn,uvec4(nd,v,0u,0u));}
            }
        }
        ivec3 va=voxOf(X,src);
        for(uint b=0u;b<k;++b){
            uint lb=data[ND+n0+b]&511u;
            dist[d0+a*k+b]=mixed?scratch[G+lb]:oct3(va,voxOf(X,lb));
        }
    }
)S";
inline constexpr char kQueryFns[] = R"S(
// closed-form node list of an absent brick at scratch[at]: count, then (local, offset index) sorted by pairLess
void closedList(DB SB ivec3 X,uint at){
    uint n=0u;
    for(uint k=0u;k<26u;++k){
        ivec3 o=offOf(k);
        bool ok=true;
        for(int sz=min(0,o.z);sz<=max(0,o.z);++sz)for(int sy=min(0,o.y);sy<=max(0,o.y);++sy)for(int sx=min(0,o.x);sx<=max(0,o.x);++sx)
            if(absentKind(DA X+ivec3(sx,sy,sz))!=1u)ok=false;
        if(!ok)continue;
        uint l=locOf(closedEntrance(DA X,o));
        uint t=n;
        while(t>0u&&pairLess(l,k,scratch[at+1u+2u*(t-1u)],scratch[at+2u+2u*(t-1u)])){
            scratch[at+1u+2u*t]=scratch[at+1u+2u*(t-1u)];scratch[at+2u+2u*t]=scratch[at+2u+2u*(t-1u)];t=t-1u;
        }
        scratch[at+1u+2u*t]=l;scratch[at+2u+2u*t]=k;
        n=n+1u;
    }
    scratch[at]=n;
}
// node index of local l in a cluster (cached: binary search; closed form: rank among distinct locals); INF if none
uint nodeIdx(DB SB int c,uint NF,uint ND,uint at,uint l){
    if(c>=0){
        uint n0=data[NF+uint(c)],lo=0u,hi=data[NF+uint(c)+1u]-n0;
        while(lo<hi){uint m=(lo+hi)/2u;if((data[ND+n0+m]&511u)<l)lo=m+1u;else hi=m;}
        if(lo<data[NF+uint(c)+1u]-n0&&(data[ND+n0+lo]&511u)==l)return lo;
        return INF;
    }
    uint cnt=scratch[at],prev=INF,j=0u;
    for(uint t=0u;t<cnt;++t){
        uint lt=scratch[at+1u+2u*t];
        if(lt==prev)continue;
        if(lt==l)return j;
        prev=lt;j=j+1u;
    }
    return INF;
}
uvec4 lkAt(DB uint lb,uint sec,uint j){uint n=data[lb],b=lb+1u+sec*4u*n+4u*j;return uvec4(data[b],data[b+1u],data[b+2u],data[b+3u]);}
uint lkFirst(DB uint lb,uint key){
    uint n=data[lb],b=lb+1u,lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(data[b+4u*m]<key)lo=m+1u;else hi=m;}
    return lo;
}
// LinkHeuristic target mode over anchor voxels: weights at scratch[wb..wb+E), done flags after them
void lkSolve(DB SB uint lb,uint ab,uint wb,ivec3 g){
    uint E=data[lb];
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(DA lb,2u,e);scratch[wb+e]=satAdd(x.z,oct3(dVox(DA ab+3u*x.y),g));scratch[wb+E+e]=0u;}
    for(uint it=0u;it<E;++it){
        uint u=E;
        for(uint e=0u;e<E;++e)if(scratch[wb+E+e]==0u&&(u==E||scratch[wb+e]<scratch[wb+u]))u=e;
        if(u==E||scratch[wb+u]==INF)break;
        scratch[wb+E+u]=1u;
        uvec4 xu=lkAt(DA lb,2u,u);uint wu=scratch[wb+u];
        for(uint f=0u;f<E;++f){
            if(scratch[wb+E+f]!=0u)continue;
            uvec4 xf=lkAt(DA lb,2u,f);
            uint c=satAdd(satAdd(xf.z,oct3(dVox(DA ab+3u*xf.y),dVox(DA ab+3u*xu.x))),wu);
            if(c<scratch[wb+f])scratch[wb+f]=c;
        }
    }
}
uint heurOf(DB SB uint lk,uint lb,uint ab,uint wb,ivec3 v,ivec3 g){
    uint h=oct3(v,g);
    if(lk==0u)return h;
    uint E=data[lb];
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(DA lb,2u,e);h=min(h,satAdd(oct3(v,dVox(DA ab+3u*x.x)),scratch[wb+e]));}
    return h;
}
ivec3 ntVox(SB uint NT,uint id){return ivec3(int(scratch[NT+7u*id]),int(scratch[NT+7u*id+1u]),int(scratch[NT+7u*id+2u]));}
// abstract relaxation: node table rows (x, y, z, g, parent, via, h); returns status bits
uint fKey(uint g,uint h,uint k){return g+h+(k!=0u?(h>>k):0u);}
uint relaxTo(DB SB HB uint NT,uint HT,uint hcap,uint ncap,INOUT(uint) nn,uint hb,uint cap,INOUT(uint) hn,
             uint lk,uint lb,uint ab,uint wb,ivec3 g,uint from,uint gu,ivec3 to,uint cst,uint via,uint infl){
    if(cst==INF)return 0u;
    uint ng=gu+cst;
    if(ng<gu||ng==INF)return 0u;
    uint slot=hHash(to,hcap),id=INF;
    for(uint t=0u;t<hcap;++t){
        uint e=scratch[HT+slot];
        if(e==0u)break;
        if(same3(ntVox(SA NT,e-1u),to)){id=e-1u;break;}
        slot=slot+1u;if(slot==hcap)slot=0u;
    }
    if(id==INF){
        if(nn>=ncap||scratch[HT+slot]!=0u)return 16u;
        id=nn;nn=nn+1u;scratch[HT+slot]=id+1u;
        uint r=NT+7u*id;
        scratch[r]=uint(to.x);scratch[r+1u]=uint(to.y);scratch[r+2u]=uint(to.z);
        scratch[r+3u]=INF;scratch[r+4u]=INF;scratch[r+5u]=0u;scratch[r+6u]=heurOf(DA SA lk,lb,ab,wb,to,g);
    }
    uint r=NT+7u*id;
    if(ng>=scratch[r+3u])return 0u;
    scratch[r+3u]=ng;scratch[r+4u]=from;scratch[r+5u]=via;
    uint h=scratch[r+6u];
    if(!hPush(HA hb,cap,hn,uvec4(fKey(ng,h,infl),h,id,0u)))return 2u;
    return 0u;
}
// A* inside brick X from a to b (keys (f, h, local)); g at G, parent at P
uint brickAStar(DB SB HB ivec3 X,ivec3 a,ivec3 b,uint G,uint P,uint hb,uint cap){
    for(uint c=0u;c<512u;++c){scratch[G+c]=INF;scratch[P+c]=INF;}
    uint hn=0u,st=0u,s=locOf(a),t=locOf(b),h0=oct3(a,b);
    scratch[G+s]=0u;
    hPush(HA hb,cap,hn,uvec4(h0,h0,s,0u));
    while(hn>0u){
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(e.x!=scratch[G+u]+e.y)continue;
        if(u==t)break;
        ivec3 pu=voxOf(X,u);
        for(uint kk=0u;kk<26u;++kk){
            ivec3 d=offOf(kk),q=pu+d;
            if(!same3(brickOf(q),X)||!vLegal(DA pu,d))continue;
            uint v=locOf(q),ng=scratch[G+u]+sCost(axesOf(d));
            if(ng>=scratch[G+v])continue;
            scratch[G+v]=ng;scratch[P+v]=u;
            uint h=oct3(q,b);
            if(!hPush(HA hb,cap,hn,uvec4(ng+h,h,v,0u)))st|=2u;
        }
    }
    return st;
}
)S";
// Query: one thread per query.
inline constexpr char kQueryBody[] = R"S(
    if(i>=p.info.x)return;
    uint HS=p.sec.x,AB=p.sec.y,LB=p.sec.z,LK=p.sec.w,C=p.hier.x,NN=p.hier.y;
    uint KEYS=HS+3u,NF=KEYS+3u*C,KIND=NF+C+1u,DF=KIND+C,ND=DF+C,CF=ND+NN,CR=CF+NN+1u;
    uint NCAP=p.caps.x,HCAP=p.caps.y,RCAP=p.caps.z,E=LK!=0u?data[LB]:0u;
    uint sb=i*p.info.y,NT=sb,HT=NT+7u*NCAP,RS=HT+HCAP,RG=RS+RCAP+1u,BG=RG+RCAP,BP=BG+512u,IM=BP+512u,LW=IM+192u,CH=LW+2u*E;
    uint hb=i*p.info.z,cap=p.info.z,PC=p.info.w,pb=i*PC;
    uvec4 q0=queries[2u*i],q1=queries[2u*i+1u];
    // Touch every buffer before any branch (llvmpipe: buffer bindings first used inside divergent loops became
    // per-lane values there and crashed when read with no lane active); the words written here are rewritten below.
    scratch[sb]=data[0]^dist[0]^q0.x;
    heap[hb]=q1;
    results[2u*i]=uvec4(0u,0u,0u,0u);
    path[pb]=q0;
    ivec3 s=ivec3(int(q0.x),int(q0.y),int(q0.z)),g=ivec3(int(q1.x),int(q1.y),int(q1.z));
    uint maxE=q0.w,infl=q1.w,status=0u,expanded=0u,nn=0u,hn=0u,len=0u,alen=0u,cost=0u;
    if(vSolid(DA s)||vSolid(DA g)){results[2u*i]=uvec4(0u,0u,0u,8u);results[2u*i+1u]=uvec4(0u,0u,0u,0u);return;}
    if(same3(s,g)){
        path[pb]=uvec4(q0.x,q0.y,q0.z,0u);
        results[2u*i]=uvec4(1u,0u,1u,0u);results[2u*i+1u]=uvec4(0u,1u,0u,0u);return;
    }
    for(uint c=0u;c<HCAP;++c)scratch[HT+c]=0u;
    ivec3 ks=brickOf(s),kg=brickOf(g);
    int cs=keyFind(DA KEYS,C,ks),cg=keyFind(DA KEYS,C,kg);
    if(cs<0)closedList(DA SA ks,IM);
    if(cg<0)closedList(DA SA kg,IM+64u);
    uint kindS=cs<0?1u:data[KIND+uint(cs)],kindG=cg<0?1u:data[KIND+uint(cg)];
    bool sameB=same3(ks,kg);
    bool gIsNode=nodeIdx(DA SA cg,NF,ND,IM+64u,locOf(g))!=INF;
    if(kindS==2u){
        status|=brickDijkstra(DA SA HA ks,locOf(s),false,BG,hb,cap);
        uint n0=data[NF+uint(cs)],k=data[NF+uint(cs)+1u]-n0;
        if(k>RCAP)status|=32u;
        else for(uint j=0u;j<k;++j)scratch[RS+j]=scratch[BG+(data[ND+n0+j]&511u)];
        scratch[RS+RCAP]=sameB?scratch[BG+locOf(g)]:INF;
    }
    if(kindG==2u){
        status|=brickDijkstra(DA SA HA kg,locOf(g),true,BG,hb,cap);
        uint n0=data[NF+uint(cg)],k=data[NF+uint(cg)+1u]-n0;
        if(k>RCAP)status|=32u;
        else for(uint j=0u;j<k;++j)scratch[RG+j]=scratch[BG+(data[ND+n0+j]&511u)];
    }
    if(LK!=0u)lkSolve(DA SA LB,AB,LW,g);
    uint goalId=INF;
    if(status==0u){
        uint h0=heurOf(DA SA LK,LB,AB,LW,s,g);
        scratch[HT+hHash(s,HCAP)]=1u;
        scratch[NT]=q0.x;scratch[NT+1u]=q0.y;scratch[NT+2u]=q0.z;scratch[NT+3u]=0u;scratch[NT+4u]=INF;scratch[NT+5u]=0u;scratch[NT+6u]=h0;
        nn=1u;
        hPush(HA hb,cap,hn,uvec4(fKey(0u,h0,infl),h0,0u,0u));
    }
    while(hn>0u){
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(e.x!=fKey(scratch[NT+7u*u+3u],e.y,infl))continue;
        ivec3 v=ntVox(SA NT,u);
        if(same3(v,g)){goalId=u;break;}
        expanded=expanded+1u;
        if(expanded>maxE)break;
        ivec3 key=brickOf(v);
        int c=keyFind(DA KEYS,C,key);
        uint im=IM+128u;
        if(c<0){if(same3(key,ks))im=IM;else if(same3(key,kg))im=IM+64u;else closedList(DA SA key,im);}
        uint li=locOf(v),ii=nodeIdx(DA SA c,NF,ND,im,li);
        bool isStart=u==0u;
        if(!isStart&&ii==INF)continue;
        uint gu=scratch[NT+7u*u+3u];
        if(c>=0){
            uint n0=data[NF+uint(c)],k=data[NF+uint(c)+1u]-n0,d0=data[DF+uint(c)];
            for(uint j=0u;j<k;++j){
                if(j==ii)continue;
                ivec3 vj=voxOf(key,data[ND+n0+j]&511u);
                uint cst=isStart?(kindS==1u?oct3(s,vj):scratch[RS+j]):dist[d0+ii*k+j];
                status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,vj,cst,0u,infl);
            }
        }else{
            uint cnt=scratch[im],prev=INF,j=0u;
            for(uint t=0u;t<cnt;++t){
                uint lt=scratch[im+1u+2u*t];
                if(lt==prev)continue;
                prev=lt;
                if(j!=ii){ivec3 vj=voxOf(key,lt);status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,vj,oct3(v,vj),0u,infl);}
                j=j+1u;
            }
        }
        if(same3(key,kg)&&!gIsNode){
            uint cst;
            if(isStart)cst=kindS==2u?scratch[RS+RCAP]:oct3(s,g);
            else cst=kindG==2u?scratch[RG+ii]:oct3(v,g);
            status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,g,cst,0u,infl);
        }
        if(ii==INF)continue;
        if(c>=0){
            uint n0=data[NF+uint(c)];
            for(uint x=data[CF+n0+ii];x<data[CF+n0+ii+1u];++x)
                status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,dVox(DA CR+4u*x),data[CR+4u*x+3u],0u,infl);
            uint an=data[ND+n0+ii]>>9;
            if(LK!=0u&&an!=0u){
                uint a=an-1u;
                for(uint jj=lkFirst(DA LB,a);jj<E;++jj){
                    uvec4 x=lkAt(DA LB,0u,jj);
                    if(x.x!=a)break;
                    if((x.w&0x80000000u)!=0u)continue;
                    ivec3 tv=dVox(DA AB+3u*x.y);
                    if(vSolid(DA tv))continue;
                    uint link=lkAt(DA LB,2u,x.w&0x7fffffffu).w;
                    status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,tv,x.z,link+1u,infl);
                }
            }
        }else{
            uint cnt=scratch[im];
            for(uint t=0u;t<cnt;++t){
                if(scratch[im+1u+2u*t]!=li)continue;
                ivec3 o=offOf(scratch[im+2u+2u*t]);
                status|=relaxTo(DA SA HA NT,HT,HCAP,NCAP,nn,hb,cap,hn,LK,LB,AB,LW,g,u,gu,v+o,sCost(axesOf(o)),0u,infl);
            }
        }
    }
    bool found=goalId!=INF;
    if(found){
        cost=scratch[NT+7u*goalId+3u];
        uint m=0u;
        for(uint id=goalId;id!=INF;id=scratch[NT+7u*id+4u]){scratch[CH+m]=id;m=m+1u;}
        alen=m;
        path[pb]=uvec4(q0.x,q0.y,q0.z,0u);
        len=1u;
        for(uint t=m-1u;t>0u;--t){
            uint ia=scratch[CH+t],ib=scratch[CH+t-1u];
            ivec3 va=ntVox(SA NT,ia),vb=ntVox(SA NT,ib);
            uint via=scratch[NT+7u*ib+5u];
            ivec3 key=brickOf(va);
            if(via!=0u||!same3(brickOf(vb),key)){
                if(len<PC)path[pb+len]=uvec4(uint(vb.x),uint(vb.y),uint(vb.z),via);
                len=len+1u;continue;
            }
            int c=keyFind(DA KEYS,C,key);
            uint kind=c<0?1u:data[KIND+uint(c)];
            if(kind==1u){
                while(!same3(va,vb)){
                    va=va+ivec3(vb.x>va.x?1:(vb.x<va.x?-1:0),vb.y>va.y?1:(vb.y<va.y?-1:0),vb.z>va.z?1:(vb.z<va.z?-1:0));
                    if(len<PC)path[pb+len]=uvec4(uint(va.x),uint(va.y),uint(va.z),0u);
                    len=len+1u;
                }
            }else{
                status|=brickAStar(DA SA HA key,va,vb,BG,BP,hb,cap);
                uint s0=locOf(va),t0=locOf(vb),cnt=0u;
                for(uint w=t0;w!=s0&&w!=INF;w=scratch[BP+w])cnt=cnt+1u;
                uint at=len+cnt;
                for(uint w=t0;w!=s0&&w!=INF;w=scratch[BP+w]){
                    at=at-1u;
                    ivec3 pv=voxOf(key,w);
                    if(at<PC)path[pb+at]=uvec4(uint(pv.x),uint(pv.y),uint(pv.z),0u);
                }
                len=len+cnt;
            }
        }
        if(len>PC)status|=4u;
    }
    results[2u*i]=uvec4(found?1u:0u,expanded,len,status);
    results[2u*i+1u]=uvec4(cost,alen,nn,0u);
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 sec; uvec4 hier; uvec4 caps;";
    auto costs = [&](bool metal) {
        const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + kCommon + "// @functions\n" + kBuffers;
        return gpuKernelSource(metal, {{"uint", "data"}, {"uint", "dist", false}, {"uint", "scratch", false}, {"uvec4", "heap", false}}, params, fn, kCostsBody);
    };
    auto query = [&](bool metal) {
        const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + kCommon + "// @functions\n" + kBuffers + kQueryFns;
        return gpuKernelSource(metal, {{"uint", "data"}, {"uint", "dist"}, {"uvec4", "queries"}, {"uint", "scratch", false}, {"uvec4", "heap", false},
                                       {"uvec4", "results", false}, {"uvec4", "path", false}}, params, fn, kQueryBody);
    };
    return {GpuKernelSet::Source{costs(true), costs(false), 4}, GpuKernelSet::Source{query(true), query(false), 7}};
}
} // namespace gpu_sparse_hier_detail

class GpuSparseVolumeHierarchy {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Costs, Query };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 7); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_sparse_hier_detail::sources(), "NAV GPU sparse hierarchy"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // p.info: clusters in this dispatch, scratch stride (>= gpuSparseCostStride), heap capacity (>= kGpuSparseBrickHeap),
    // first cluster; p.caps.z: row slots per cluster (0 = 1). Thread t computes cluster first + t / slots, rows t % slots
    // + n * slots; scratch and heap are per thread. Dispatch large hierarchies in chunks to bound the scratch and keep
    // each submission short on mobile GPUs (one row per thread: slots = gpuSparseHierarchyData::maxClusterNodes).
    bool encodeCosts(gfx::Device& d, gfx::BufferHandle data, gfx::BufferHandle dist, gfx::BufferHandle scratch, gfx::BufferHandle heap,
                     const GpuSparseHierarchyParams& p) {
        const uint64_t threads = uint64_t(p.info[0]) * std::max(p.caps[2], 1u);
        if (!p.info[0] || threads > kMaxGpuQueryEntries || p.info[1] < gpuSparseCostStride() || p.info[2] < kGpuSparseBrickHeap ||
            !gpuBuffersDistinct({data, dist, scratch, heap}))
            return false;
        return set_.encode(d, Costs, {data, dist, scratch, heap}, &p, sizeof p, uint32_t(threads));
    }
    // p.info: queries, scratch stride (gpuSparseQueryStride), heap capacity (>= kGpuSparseBrickHeap), path capacity (>= 1);
    // p.caps: node table capacity, hash capacity (> node capacity), row capacity (largest cached cluster).
    bool encodeQueries(gfx::Device& d, gfx::BufferHandle data, gfx::BufferHandle dist, gfx::BufferHandle queries, gfx::BufferHandle scratch,
                       gfx::BufferHandle heap, gfx::BufferHandle results, gfx::BufferHandle path, const GpuSparseHierarchyParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || p.info[2] < kGpuSparseBrickHeap || !p.info[3] || !p.caps[0] || p.caps[1] <= p.caps[0] ||
            !gpuBuffersDistinct({data, dist, queries, scratch, heap, results, path}))
            return false;
        return set_.encode(d, Query, {data, dist, queries, scratch, heap, results, path}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
