#pragma once
#include "GridFields.h"
#include "GridVolume.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include <optional>

namespace aiverse::lib {

// GPU twins of the exact grid fields (Vulkan, GLES 3.1, Metal), bit-identical to
// the CPU references:
//  - gridSquaredDistance / gridSignedSquaredDistance: the same separable lower
//    envelope, one thread per row, then one thread per column. Every finite
//    value is at most 2 * 4096^2, so the line transform runs in exact 32-bit
//    integers; the boundary division is the CPU's ceiling division.
//  - gridPropagate: the same Jacobi passes (max of attenuated neighbours). The
//    CPU stops early when a pass changes nothing; further passes are then the
//    identity, so running all passes gives the same field.
//  - volumeDistance, volumeFloodFill, volumeComponents (and gridComponents, a
//    volume of depth 1): BFS hop distance and component labels are unique
//    (shortest hop count; the CPU labels a component with its smallest cell
//    index), so min-relaxation passes until nothing changes reproduce them.
// GPU-TWIN: exempt — gridWatershed: its key (bottleneck, hops, label) is not
// monotone under extension (a smaller bottleneck can carry more hops), so only
// the priority order of the CPU flood defines the result; an exact parallel
// version needs one round per distinct key. It stays on the CPU.

namespace gpu_grid_detail {
inline constexpr char kEdtRows[]=R"S(
    uint w=p.info.x,h=p.info.y,invert=p.info.z;
    if(i>=h)return;
    uint row=i*w;
    int count=0;
    for(uint q=0u;q<w;++q){
        bool seed=(seeds[row+q]!=0u)!=(invert!=0u);
        if(!seed)continue;                       // f[q] infinite
        int boundary=0;
        while(count>0){
            int pp=sites[row+uint(count-1)];
            int x=int(q),y=pp;
            int num=x*x-y*y,den=2*(x-y);         // f[q] = f[p] = 0 on the first pass
            boundary=num>=0?(num+den-1)/den:-((-num)/den);
            if(boundary>starts[row+uint(count-1)])break;
            --count;
        }
        if(count==0)boundary=0;
        if(boundary>=int(w))continue;
        sites[row+uint(count)]=int(q);starts[row+uint(count)]=boundary;++count;
    }
    int k=0;
    for(uint x=0u;x<w;++x){
        if(count==0){mid[row+x]=-1;continue;}
        while(k+1<count&&starts[row+uint(k+1)]<=int(x))++k;
        int delta=int(x)-sites[row+uint(k)];
        mid[row+x]=delta*delta;
    }
)S";
// Column pass: f = row result (-1 infinite), output int64 (infinite = INT64_MAX).
inline constexpr char kEdtCols[]=R"S(
    uint w=p.info.x,h=p.info.y;
    if(i>=w)return;
    uint col=i*h;                                // scratch line of this column
    int count=0;
    for(uint q=0u;q<h;++q){
        int fq=mid[q*w+i];
        if(fq<0)continue;
        int boundary=0;
        while(count>0){
            int pp=sites[col+uint(count-1)];
            int x=int(q),y=pp;
            int num=fq+x*x-mid[uint(pp)*w+i]-y*y,den=2*(x-y);
            boundary=num>=0?(num+den-1)/den:-((-num)/den);
            if(boundary>starts[col+uint(count-1)])break;
            --count;
        }
        if(count==0)boundary=0;
        if(boundary>=int(h))continue;
        sites[col+uint(count)]=int(q);starts[col+uint(count)]=boundary;++count;
    }
    int k=0;
    for(uint y=0u;y<h;++y){
        if(count==0){res[y*w+i]=uvec2(0xffffffffu,0x7fffffffu);continue;}
        while(k+1<count&&starts[col+uint(k+1)]<=int(y))++k;
        int delta=int(y)-sites[col+uint(k)];
        res[y*w+i]=uvec2(uint(mid[uint(sites[col+uint(k)])*w+i]+delta*delta),0u);
    }
)S";
// Signed field: inside cells take the negated distance to the outside.
inline constexpr char kSigned[]=R"S(
    if(i>=p.info.x)return;
    if(seeds[i]!=0u)outside[i]=xNeg(inside[i]);
)S";
inline constexpr char kPropagateInit[]=R"S(
    if(i>=p.info.x*p.info.y)return;
    a[i]=passable[i]!=0u?source[i]:0u;
)S";
inline constexpr char kPropagate[]=R"S(
    uint w=p.info.x,h=p.info.y,loss=p.info.z,eight=p.info.w;
    if(i>=w*h)return;
    uint v=a[i];
    if(passable[i]!=0u){
        int x=int(i%w),y=int(i/w);
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            if((dx==0&&dy==0)||(eight==0u&&dx!=0&&dy!=0))continue;
            int nx=x+dx,ny=y+dy;
            if(nx<0||ny<0||nx>=int(w)||ny>=int(h))continue;
            uint s=a[uint(ny)*w+uint(nx)];
            v=max(v,s>loss?s-loss:0u);
        }
    }
    b[i]=v;
)S";
// Volume relaxation. mode: 0 distance (min of d+1), 1 labels (min label).
inline constexpr char kVolume[]=R"S(
    uint w=p.info.x,h=p.info.y,dd=p.info.z,n=w*h*dd;
    uint conn=p.extra.x,mode=p.extra.y,pass=p.extra.z;
    if(i>=n)return;
    int cur=a[i];
    if(mask[i]!=0u){
        int x=int(i%w),y=int((i/w)%h),z=int(i/(w*h));
        for(int dz=-1;dz<=1;++dz)for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            int axes=(dx!=0?1:0)+(dy!=0?1:0)+(dz!=0?1:0);
            if(axes==0||(conn==0u&&axes>1)||(conn==1u&&axes>2))continue;
            int ax=x+dx,by=y+dy,cz=z+dz;
            if(ax<0||by<0||cz<0||ax>=int(w)||by>=int(h)||cz>=int(dd))continue;
            int s=a[(uint(cz)*h+uint(by))*w+uint(ax)];
            if(s<0)continue;
            int c=mode==0u?s+1:s;
            if(cur<0||c<cur)cur=c;
        }
    }
    b[i]=cur;
    if(cur!=a[i])ATOMIC_MAX(flags,pass,1u);
)S";
inline constexpr char kVolumeInit[]=R"S(
    uint n=p.info.x*p.info.y*p.info.z;
    if(i>=n)return;
    a[i]=p.extra.y==1u&&mask[i]!=0u?int(i):-1;
)S";
inline constexpr char kVolumeSeeds[]=R"S(
    if(i>=p.extra.w)return;
    uint s=seeds[i];
    if(mask[s]!=0u)a[s]=0;
)S";
inline constexpr char kParams[]="uvec4 info; uvec4 extra;";
inline std::string src(bool metal,std::initializer_list<spatial::GpuKernelBinding> b,const char* body,bool fixed=false){
    return spatial::gpuKernelSource(metal,b,kParams,fixed?spatial::kGpuFixedFunctions:"",body);
}
} // namespace gpu_grid_detail

struct alignas(16) GpuGridParams {
    std::array<uint32_t,4> info{};   // width, height, depth / invert / loss, connectivity
    std::array<uint32_t,4> extra{};  // volume: connectivity, mode, pass, seed count
};

// Buffers are uint32 per cell for masks/seeds/sources (0 / nonzero), int32 for
// distances and labels, int64 for squared distances.
class GpuGridFields {
    spatial::GpuKernelSet set_;
    enum K {EdtRows,EdtCols,Signed,PropInit,Prop,VolInit,VolSeeds,Vol};
public:
    static bool supported(const gfx::Device& d){return spatial::gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        using namespace gpu_grid_detail;
        auto pair=[](std::initializer_list<spatial::GpuKernelBinding> b,const char* body,uint32_t n,bool fixed=false){
            return spatial::GpuKernelSet::Source{src(true,b,body,fixed),src(false,b,body,fixed),n};
        };
        return set_.initialize(d,{
            pair({{"uint","seeds"},{"int","sites",false},{"int","starts",false},{"int","mid",false}},kEdtRows,4),
            pair({{"int","mid"},{"int","sites",false},{"int","starts",false},{"uvec2","res",false}},kEdtCols,4),
            pair({{"uint","seeds"},{"uvec2","inside"},{"uvec2","outside",false}},kSigned,3,true),
            pair({{"uint","passable"},{"uint","source"},{"uint","a",false}},kPropagateInit,3),
            pair({{"uint","passable"},{"uint","a"},{"uint","b",false}},kPropagate,3),
            pair({{"uint","mask"},{"int","a",false}},kVolumeInit,2),
            pair({{"uint","mask"},{"uint","seeds"},{"int","a",false}},kVolumeSeeds,3),
            pair({{"uint","mask"},{"int","a"},{"int","b",false},{"uint","flags",false,true}},kVolume,4),
        },"GPU grid fields");
    }
    bool ready(const gfx::Device& d)const{return set_.ready(d);}
    // Squared distance to the nearest seed (invert: to the nearest non-seed).
    // sites/starts: int scratch of width*height each; mid: int per cell; out: int64 per cell.
    bool squaredDistance(gfx::Device& d,uint32_t w,uint32_t h,gfx::BufferHandle seeds,gfx::BufferHandle sites,gfx::BufferHandle starts,
                         gfx::BufferHandle mid,gfx::BufferHandle out,bool invert=false){
        if(!validGrid(w,h,size_t(w)*h)||!spatial::gpuBuffersDistinct({seeds,sites,starts,mid,out}))return false;
        GpuGridParams p{};p.info={w,h,invert?1u:0u,0};
        return set_.encode(d,EdtRows,{seeds,sites,starts,mid},&p,sizeof p,h)&&
               set_.encode(d,EdtCols,{mid,sites,starts,out},&p,sizeof p,w);
    }
    // Signed: outside = distance to the mask, inside = minus the distance to the
    // complement. `outside` receives the result; `inside` is int64 scratch.
    bool signedSquaredDistance(gfx::Device& d,uint32_t w,uint32_t h,gfx::BufferHandle mask,gfx::BufferHandle sites,gfx::BufferHandle starts,
                               gfx::BufferHandle mid,gfx::BufferHandle inside,gfx::BufferHandle outside){
        if(!spatial::gpuBuffersDistinct({mask,sites,starts,mid,inside,outside}))return false;
        GpuGridParams p{};p.info={w*h,0,0,0};
        return squaredDistance(d,w,h,mask,sites,starts,mid,outside,false)&&
               squaredDistance(d,w,h,mask,sites,starts,mid,inside,true)&&
               set_.encode(d,Signed,{mask,inside,outside},&p,sizeof p,w*h);
    }
    // gridPropagate: result in `a` when iterations is even, else in `b`
    // (gpuPropagateResultInB). iterations <= 256 as on the CPU.
    bool propagate(gfx::Device& d,uint32_t w,uint32_t h,gfx::BufferHandle passable,gfx::BufferHandle source,gfx::BufferHandle a,gfx::BufferHandle b,
                   uint32_t loss,uint32_t iterations,GridConnectivity mode=GridConnectivity::Four){
        if(!validGrid(w,h,size_t(w)*h)||iterations>256||!spatial::gpuBuffersDistinct({passable,source,a,b}))return false;
        GpuGridParams p{};p.info={w,h,loss,mode==GridConnectivity::Eight?1u:0u};
        if(!set_.encode(d,PropInit,{passable,source,a},&p,sizeof p,w*h))return false;
        for(uint32_t pass=0;pass<iterations;++pass)
            if(!set_.encode(d,Prop,{passable,pass%2?b:a,pass%2?a:b},&p,sizeof p,w*h))return false;
        return true;
    }
    static bool propagateResultInB(uint32_t iterations){return iterations%2==1;}
    // Volume relaxation. labels=false: distance from seeds (int32 seed indices,
    // validated by the caller: each < cells); labels=true: component labels.
    // Call begin once, then step(pass) in order; pass p reads buffer p%2 and
    // writes the other, and sets flags[p] when anything changed.
    bool volumeBegin(gfx::Device& d,GridVolume g,gfx::BufferHandle mask,gfx::BufferHandle seeds,uint32_t seedCount,gfx::BufferHandle a,bool labels){
        if(!g.valid(g.width*g.height*g.depth))return false;
        GpuGridParams p{};p.info={uint32_t(g.width),uint32_t(g.height),uint32_t(g.depth),0};p.extra={0,labels?1u:0u,0,seedCount};
        const uint32_t n=uint32_t(g.width*g.height*g.depth);
        if(!set_.encode(d,VolInit,{mask,a},&p,sizeof p,n))return false;
        return labels||!seedCount||set_.encode(d,VolSeeds,{mask,seeds,a},&p,sizeof p,seedCount);
    }
    bool volumeStep(gfx::Device& d,GridVolume g,VolumeConnectivity mode,bool labels,uint32_t pass,gfx::BufferHandle mask,
                    gfx::BufferHandle a,gfx::BufferHandle b,gfx::BufferHandle flags){
        GpuGridParams p{};p.info={uint32_t(g.width),uint32_t(g.height),uint32_t(g.depth),0};
        p.extra={uint32_t(mode),labels?1u:0u,pass,0};
        const uint32_t n=uint32_t(g.width*g.height*g.depth);
        return set_.encode(d,Vol,{mask,pass%2?b:a,pass%2?a:b,flags},&p,sizeof p,n);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

// Host decode of the int64 squared-distance buffer (already in CPU layout).
inline std::vector<int64_t> gpuGridDistanceDecode(std::span<const int64_t> raw){return {raw.begin(),raw.end()};}
// volumeFloodFill from a GPU distance field: the cells with a distance, ascending.
inline std::vector<size_t> gpuVolumeFloodCells(std::span<const int32_t> distance){
    std::vector<size_t> out;for(size_t i=0;i<distance.size();++i)if(distance[i]>=0)out.push_back(i);return out;
}

} // namespace aiverse::lib
