#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "VolumeNavigation.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of VolumeNavigation.h, bit-identical, one thread per query:
//  - Search: findVolumePath's A* over 26 neighbours (keys (f, g, cell), no corner cutting, link edges after the 26
//            steps with the LinkHeuristic bound over the octile-3D metric, nearest expanded cell for partial paths).
//            Results: (found, expanded, cell count, status: 2 heap overflow, 4 path overflow); the raw cell path with
//            kGpuVolumeViaLink on cells entered through a link. Smoothing is volumeLineClear on those cells.
//  - Line:   volumeLineClear in Q47.16 (quarter-cell samples, Fixed::fromRatio by 64-bit long division).
// Volume buffer (uint): blocked flag per cell, then GridLinks::gpuSection at word N.
inline constexpr uint32_t kGpuVolumeViaLink = 0x80000000u;

struct alignas(16) GpuVolumeParams {
    std::array<uint32_t, 4> dims{};    // nx, ny, nz, link section offset (N)
    std::array<uint32_t, 4> info{};    // queries, links (0 = none), scratch stride, heap capacity
    std::array<uint32_t, 4> geo{};     // origin x lo, hi, y lo, hi
    std::array<uint32_t, 4> geo2{};    // origin z lo, hi, cell lo, hi
    std::array<uint32_t, 4> extra{};   // path capacity, 0, 0, 0
};
inline uint32_t gpuVolumeScratchStride(uint32_t cells, uint32_t edges) { return 2 * cells + 2 * edges; }

namespace gpu_volume_detail {
inline constexpr char kGlslArgs[] = "#define VB\n#define VA\n#define SB\n#define SA\n#define HB\n#define HA\n";
inline constexpr char kMetalArgs[] =
    "#define VB device const uint* vox,\n#define VA vox,\n#define SB device uint* scratch,\n#define SA scratch,\n#define HB device uvec4* heap,\n#define HA heap,\n";
inline constexpr char kCommon[] = R"S(
#define INF 0xffffffffu
uint satAdd(uint a,uint b){uint s=a+b;return (s<a||s==INF)?INF:s;}
bool hLess(uvec4 a,uvec4 b){return a.x!=b.x?a.x<b.x:(a.y!=b.y?a.y<b.y:a.z<b.z);}
uint vOct(uint NX,uint NY,uint a,uint b){
    int ax=int(a%NX),ay=int((a/NX)%NY),az=int(a/(NX*NY)),bx=int(b%NX),by=int((b/NX)%NY),bz=int(b/(NX*NY));
    uint dx=uint(abs(ax-bx)),dy=uint(abs(ay-by)),dz=uint(abs(az-bz));
    uint m=max(dx,max(dy,dz)),c=min(dx,min(dy,dz)),md=dx+dy+dz-m-c;
    return 17u*c+14u*(md-c)+10u*(m-md);
}
)S";
inline constexpr char kBuffers[] = R"S(
bool vSolid(VB uint NX,uint NY,uint NZ,int x,int y,int z){
    if(x<0||y<0||z<0||uint(x)>=NX||uint(y)>=NY||uint(z)>=NZ)return true;
    return vox[uint(x)+NX*(uint(y)+NY*uint(z))]!=0u;
}
uint lkFirst(VB uint lb,uint key){
    uint n=vox[lb],b=lb+1u,lo=0u,hi=n;
    while(lo<hi){uint m=(lo+hi)/2u;if(vox[b+4u*m]<key)lo=m+1u;else hi=m;}
    return lo;
}
uvec4 lkAt(VB uint lb,uint sec,uint j){uint n=vox[lb],b=lb+1u+sec*4u*n+4u*j;return uvec4(vox[b],vox[b+1u],vox[b+2u],vox[b+3u]);}
// LinkHeuristic target mode, weights at scratch[wb..wb+E), done flags after them
void lkSolve(VB SB uint lb,uint wb,uint NX,uint NY,uint pt){
    uint E=vox[lb];
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(VA lb,2u,e);scratch[wb+e]=satAdd(x.z,vOct(NX,NY,x.y,pt));scratch[wb+E+e]=0u;}
    for(uint it=0u;it<E;++it){
        uint u=E;
        for(uint e=0u;e<E;++e)if(scratch[wb+E+e]==0u&&(u==E||scratch[wb+e]<scratch[wb+u]))u=e;
        if(u==E||scratch[wb+u]==INF)break;
        scratch[wb+E+u]=1u;
        uvec4 xu=lkAt(VA lb,2u,u);uint wu=scratch[wb+u];
        for(uint f=0u;f<E;++f){
            if(scratch[wb+E+f]!=0u)continue;
            uvec4 xf=lkAt(VA lb,2u,f);
            uint c=satAdd(satAdd(xf.z,vOct(NX,NY,xf.y,xu.x)),wu);
            if(c<scratch[wb+f])scratch[wb+f]=c;
        }
    }
}
uint lkH(VB SB uint lb,uint wb,uint NX,uint NY,uint pt,uint v){
    uint h=vOct(NX,NY,v,pt),E=vox[lb];
    for(uint e=0u;e<E;++e){uvec4 x=lkAt(VA lb,2u,e);h=min(h,satAdd(vOct(NX,NY,v,x.x),scratch[wb+e]));}
    return h;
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
)S";
// queries: uvec4 (start cell, goal cell, max expansions, 0). results: uvec4. path: uint, extra.x per query.
inline constexpr char kSearchBody[] = R"S(
    if(i>=p.info.x)return;
    uint NX=p.dims.x,NY=p.dims.y,NZ=p.dims.z,N=NX*NY*NZ,LB=p.dims.w;
    bool LK=p.info.y!=0u;
    uvec4 q=queries[i];
    uint s=q.x,t=q.y,maxE=q.z,sb=i*p.info.z,hb=i*p.info.w,cap=p.info.w,hn=0u,status=0u,expanded=0u;
    uint G=sb,P=sb+N,WB=sb+2u*N;
    for(uint c=0u;c<N;++c){scratch[G+c]=INF;scratch[P+c]=INF;}
    if(LK)lkSolve(VA SA LB,WB,NX,NY,t);
    scratch[G+s]=0u;
    uint hs=LK?lkH(VA SA LB,WB,NX,NY,t,s):vOct(NX,NY,s,t);
    hPush(HA hb,cap,hn,uvec4(hs,0u,s,0u));
    uint nearest=s,nearestH=hs;
    bool found=false;
    while(hn>0u){
        uvec4 e=hPop(HA hb,hn);
        uint u=e.z;
        if(e.y!=scratch[G+u])continue;
        if(u==t){found=true;break;}
        expanded=expanded+1u;
        if(expanded>maxE)break;
        uint hc=LK?lkH(VA SA LB,WB,NX,NY,t,u):vOct(NX,NY,u,t);
        if(hc<nearestH||(hc==nearestH&&u<nearest)){nearest=u;nearestH=hc;}
        int cx=int(u%NX),cy=int((u/NX)%NY),cz=int(u/(NX*NY));
        uint gu=scratch[G+u];
        for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            if(dx==0&&dy==0&&dz==0)continue;
            if(vSolid(VA NX,NY,NZ,cx+dx,cy+dy,cz+dz))continue;
            int axes=(dx!=0?1:0)+(dy!=0?1:0)+(dz!=0?1:0);
            if(axes>1&&((dx!=0&&vSolid(VA NX,NY,NZ,cx+dx,cy,cz))||(dy!=0&&vSolid(VA NX,NY,NZ,cx,cy+dy,cz))||(dz!=0&&vSolid(VA NX,NY,NZ,cx,cy,cz+dz))))continue;
            uint cost=gu+(axes==1?10u:(axes==2?14u:17u));
            uint ni=uint(cx+dx)+NX*(uint(cy+dy)+NY*uint(cz+dz));
            if(cost<scratch[G+ni]){
                scratch[G+ni]=cost;scratch[P+ni]=u;
                uint h=LK?lkH(VA SA LB,WB,NX,NY,t,ni):vOct(NX,NY,ni,t);
                if(!hPush(HA hb,cap,hn,uvec4(cost+h,cost,ni,0u)))status|=2u;
            }
        }
        if(LK){
            uint E=vox[LB];
            for(uint j=lkFirst(VA LB,u);j<E;++j){
                uvec4 x=lkAt(VA LB,0u,j);
                if(x.x!=u)break;
                if((x.w&0x80000000u)!=0u||x.y>=N||vox[x.y]!=0u)continue;
                uint cost=gu+x.z;
                if(cost<scratch[G+x.y]){
                    scratch[G+x.y]=cost;scratch[P+x.y]=u|0x80000000u;
                    uint h=lkH(VA SA LB,WB,NX,NY,t,x.y);
                    if(!hPush(HA hb,cap,hn,uvec4(cost+h,cost,x.y,0u)))status|=2u;
                }
            }
        }
    }
    uint end=found?t:nearest,len=0u;
    for(uint c=end;;){len=len+1u;if(c==s)break;c=scratch[P+c]&0x7fffffffu;}
    if(len>p.extra.x)status|=4u;
    else{
        uint k=len;
        for(uint c=end;;){k=k-1u;uint pr=scratch[P+c];path[i*p.extra.x+k]=c|(c!=s&&(pr&0x80000000u)!=0u?0x80000000u:0u);if(c==s)break;c=pr&0x7fffffffu;}
    }
    results[i]=uvec4(found?1u:0u,expanded,len,status);
)S";
// segments: 2 x 2 uvec4 per query (a, b as Vec3: (x, y), (z, 0)). out: uint 0 / 1.
inline constexpr char kLineFns[] = R"S(
uvec2 fxInt(uint n){return uvec2(n<<16,n>>16);}
uvec2 dot3(uvec2 ax,uvec2 ay,uvec2 az){return xAdd(xAdd(xMul(ax,ax),xMul(ay,ay)),xMul(az,az));}
// unsigned 64-bit a / b (b < 2^32), truncating
uvec2 udiv64(uvec2 a,uint b){
    uvec2 q=uvec2(0u,0u);uint r=0u;
    for(int k=63;k>=0;--k){
        uint bit=k>=32?((a.y>>uint(k-32))&1u):((a.x>>uint(k))&1u);
        bool carry=(r&0x80000000u)!=0u;
        r=(r<<1)|bit;
        if(carry||r>=b){r=r-b;if(k>=32)q.y|=1u<<uint(k-32);else q.x|=1u<<uint(k);}
    }
    return q;
}
// Fixed::toInt (truncating toward zero) of a raw value, low 32 bits
int fxTrunc(uvec2 v){
    if(xNegative(v)){uvec2 n=xNeg(v);return -int((n.x>>16)|(n.y<<16));}
    return int((v.x>>16)|(v.y<<16));
}
// Fixed::floorInt, low 32 bits (arithmetic shift)
int fxFloor(uvec2 v){return int((v.x>>16)|(v.y<<16));}
)S";
inline constexpr char kLineBody[] = R"S(
    if(i>=p.info.x)return;
    uint NX=p.dims.x,NY=p.dims.y,NZ=p.dims.z;
    uvec2 ox=p.geo.xy,oy=p.geo.zw,oz=p.geo2.xy,cell=p.geo2.zw;
    uvec4 a0=seg[4u*i],a1=seg[4u*i+1u],b0=seg[4u*i+2u],b1=seg[4u*i+3u];
    uvec2 ax=a0.xy,ay=a0.zw,az=a1.xy;
    uvec2 dx=xSub(b0.xy,ax),dy=xSub(b0.zw,ay),dz=xSub(b1.xy,az);
    uvec2 len=xSqrt(dot3(dx,dy,dz));
    uvec2 quarter=uvec2((cell.x>>2)|(cell.y<<30),cell.y>>2);   // cell / 4 (cell > 0)
    int st=fxTrunc(xDiv(len,quarter))+1;
    uint steps=uint(max(1,st));
    uint ok=1u;
    for(uint k=0u;k<=steps;++k){
        // Fixed::fromRatio(k, steps) = (k * 65536 + steps / 2) / steps
        uvec2 num=uvec2(k<<16,k>>16);
        uint add=steps/2u;uint lo=num.x+add;num=uvec2(lo,num.y+(lo<num.x?1u:0u));
        uvec2 r=udiv64(num,steps);
        uvec2 px=xAdd(ax,xMul(dx,r)),py=xAdd(ay,xMul(dy,r)),pz=xAdd(az,xMul(dz,r));
        int cx=fxFloor(xDiv(xSub(px,ox),cell)),cy=fxFloor(xDiv(xSub(py,oy),cell)),cz=fxFloor(xDiv(xSub(pz,oz),cell));
        if(cx<0||cy<0||cz<0||uint(cx)>=NX||uint(cy)>=NY||uint(cz)>=NZ||vox[uint(cx)+NX*(uint(cy)+NY*uint(cz))]!=0u){ok=0u;break;}
    }
    outv[i]=ok;
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 dims; uvec4 info; uvec4 geo; uvec4 geo2; uvec4 extra;";
    auto search = [&](bool metal) {
        const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + "// @functions\n" + kCommon + kBuffers;
        return gpuKernelSource(metal, {{"uint", "vox"}, {"uvec4", "queries"}, {"uint", "scratch", false}, {"uvec4", "heap", false}, {"uvec4", "results", false}, {"uint", "path", false}},
                               params, fn, kSearchBody);
    };
    auto line = [&](bool metal) {
        const std::string fn = std::string("// @functions\n") + spatial::kGpuFixedFunctions + kLineFns;
        return gpuKernelSource(metal, {{"uint", "vox"}, {"uvec4", "seg"}, {"uint", "outv", false}}, params, fn, kLineBody);
    };
    return {GpuKernelSet::Source{search(true), search(false), 6}, GpuKernelSet::Source{line(true), line(false), 3}};
}
} // namespace gpu_volume_detail

// Volume words: blocked flags, then the link section (if any).
inline std::vector<uint32_t> gpuVolumeWords(const VolumeGrid& g, const GridLinks* links) {
    std::vector<uint32_t> w(g.blocked.begin(), g.blocked.end());
    if (links && !links->empty()) { const auto s = links->gpuSection(); w.insert(w.end(), s.begin(), s.end()); }
    else w.push_back(0);
    return w;
}
inline GpuVolumeParams gpuVolumeParams(const VolumeGrid& g, uint32_t queries, uint32_t links, uint32_t stride, uint32_t heapCap, uint32_t pathCap) {
    GpuVolumeParams p;
    const uint32_t N = uint32_t(g.blocked.size());
    auto w = [](Fixed f) { const uint64_t r = uint64_t(f.raw); return std::array<uint32_t, 2>{uint32_t(r), uint32_t(r >> 32)}; };
    const auto ox = w(g.origin.x), oy = w(g.origin.y), oz = w(g.origin.z), c = w(g.cell);
    p.dims = {uint32_t(g.nx), uint32_t(g.ny), uint32_t(g.nz), N};
    p.info = {queries, links, stride, heapCap};
    p.geo = {ox[0], ox[1], oy[0], oy[1]};
    p.geo2 = {oz[0], oz[1], c[0], c[1]};
    p.extra = {pathCap, 0, 0, 0};
    return p;
}

class GpuVolumeNavigation {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Search, Line };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 6); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_volume_detail::sources(), "NAV GPU volume"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    bool encodeSearch(gfx::Device& d, gfx::BufferHandle vox, gfx::BufferHandle queries, gfx::BufferHandle scratch, gfx::BufferHandle heap,
                      gfx::BufferHandle results, gfx::BufferHandle path, const GpuVolumeParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({vox, queries, scratch, heap, results, path})) return false;
        return set_.encode(d, Search, {vox, queries, scratch, heap, results, path}, &p, sizeof p, p.info[0]);
    }
    bool encodeLines(gfx::Device& d, gfx::BufferHandle vox, gfx::BufferHandle segments, gfx::BufferHandle out, const GpuVolumeParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({vox, segments, out})) return false;
        return set_.encode(d, Line, {vox, segments, out}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
