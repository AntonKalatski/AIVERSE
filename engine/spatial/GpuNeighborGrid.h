#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GpuRadixSort.h"
#include "NeighborDistance.h"
#include <bit>
#include <cstdlib>
#include <map>
#include <vector>

namespace aiverse::spatial {

// GPU fixed-radius neighbour lists over integer points (SPATIUM stage 40f).
// Build: hash each point to a clamped uniform cell, stable radix sort of
// (cell, index), per-cell [begin,end) ranges, then one thread per point walks
// the 27 surrounding cells in z,y,x order. Integer coordinates and a per-axis
// pre-check keep the squared distance exact in 32 bits, so the GPU and the CPU
// reference below agree bit for bit, including truncation order.
//
// Output row i (stride maxNeighbors+1): [count, n0, n1, ...]. `count` is the
// full neighbour count; the first maxNeighbors indices follow, unused slots 0.
struct alignas(16) GpuNeighborParams {
    std::array<int32_t,4> origin{};       // xyz origin, w = mode (0 clamped grid, 1 hashed unbounded)
    std::array<uint32_t,4> dims{};        // clamped: cell counts xyz, w = total; hashed: {table,1,1,table}, table = 2^k
    std::array<uint32_t,4> info{};        // count, cellSize, radius, maxNeighbors
};
static_assert(sizeof(GpuNeighborParams)==48);
struct GpuNeighborBuffers {
    gfx::BufferHandle points;              // int4 per point (xyz, w unused)
    gfx::BufferHandle pairsA,pairsB;       // uint2 per point
    gfx::BufferHandle radixScratch;        // gpuRadixScratchBytes(count)
    gfx::BufferHandle ranges;              // uint2 per cell
    gfx::BufferHandle neighbors;           // count*(maxNeighbors+1) uints
};
inline constexpr int32_t kGpuNeighborMaxRadius=32767;
inline constexpr uint32_t kGpuNeighborMaxCells=kMaxGpuQueryEntries;
inline constexpr int32_t kGpuNeighborCoordLimit=1<<30;
inline bool validGpuNeighborParams(const GpuNeighborParams& p){
    if(p.origin[3]!=0&&p.origin[3]!=1)return false;
    if(p.origin[3]==1&&(p.dims[1]!=1||p.dims[2]!=1||!p.dims[0]||(p.dims[0]&(p.dims[0]-1))))return false;
    const uint64_t cells=uint64_t(p.dims[0])*p.dims[1]*p.dims[2];
    return p.info[0]&&p.info[0]<=kMaxGpuQueryEntries&&p.info[2]&&p.info[2]<=uint32_t(kGpuNeighborMaxRadius)&&
           p.info[1]>=p.info[2]&&p.info[1]<=uint32_t(kGpuNeighborCoordLimit)&&p.dims[0]&&p.dims[1]&&p.dims[2]&&
           cells<=kGpuNeighborMaxCells&&p.dims[3]==cells&&p.info[3]<=4096&&
           uint64_t(p.info[0])*(p.info[3]+1)<=0xffffffffull&&
           std::abs(int64_t(p.origin[0]))<=kGpuNeighborCoordLimit&&std::abs(int64_t(p.origin[1]))<=kGpuNeighborCoordLimit&&
           std::abs(int64_t(p.origin[2]))<=kGpuNeighborCoordLimit;
}
inline uint32_t gpuNeighborKeyBits(const GpuNeighborParams& p){
    uint32_t bits=0;while(bits<32&&(uint64_t(1)<<bits)<p.dims[3])++bits;
    return (std::max<uint32_t>(bits,4)+3u)/4u*4u;
}
// Points must lie within +-2^30 on every axis.
// nearest=true: each row keeps the maxNeighbors (<= kGpuNeighborMaxNearest)
// closest neighbours sorted by (squared distance, index); count stays the
// full number within the radius.
inline constexpr uint32_t kGpuNeighborMaxNearest=16;
// Owned by the caller. Scratch is derived, never part of a solver snapshot.
struct GpuNeighborScratch {
    std::vector<uint32_t> offsets, ids;
    neighbor_detail::Axes axes;
    std::vector<std::pair<uint32_t,uint32_t>> row;
    GpuNeighborScratch() = default;
    GpuNeighborScratch(const GpuNeighborScratch&) {}
    GpuNeighborScratch& operator=(const GpuNeighborScratch&) { return *this; }
    GpuNeighborScratch(GpuNeighborScratch&&) = default;
    GpuNeighborScratch& operator=(GpuNeighborScratch&&) = default;
};
inline void gpuNeighborReferenceInto(const std::vector<neighbor_detail::Point>& points,
        const GpuNeighborParams& p, std::vector<uint32_t>& out, GpuNeighborScratch& scratch,
        bool nearest=false, simd::SimdBackend backend=simd::SimdBackend::Auto) {
    if(!validGpuNeighborParams(p)||points.size()!=p.info[0]||(nearest&&p.info[3]>kGpuNeighborMaxNearest)){
        out.clear();
        return;
    }
    auto& row=scratch.row;
    row.clear();
    auto flush=[&](uint32_t i){
        const uint32_t stride=p.info[3]+1;
        if(!nearest)return;
        std::sort(row.begin(),row.end());
        for(uint32_t k=0;k<row.size()&&k<p.info[3];++k)out[size_t(i)*stride+1+k]=row[k].second;
        out[size_t(i)*stride]=uint32_t(row.size());
        row.clear();
    };
    const uint32_t stride=p.info[3]+1;
    out.assign(size_t(p.info[0])*stride,0);
    const uint32_t r=p.info[2];
    auto consider=[&](uint32_t i,uint32_t j){
        if(i==j)return;
        uint32_t sum=0;
        for(int k=0;k<3;++k){
            const auto delta=uint32_t(points[i][k])-uint32_t(points[j][k]);
            sum+=delta*delta;
        }
        if(sum>r*r)return;
        if(nearest){row.emplace_back(sum,j);return;}
        auto* dst=out.data()+size_t(i)*stride;
        if(++dst[0]<=p.info[3])dst[dst[0]]=j;
    };
    if(p.origin[3]==1){
        // Unbounded cells; iteration order = neighbour cell (z,y,x) then index.
        auto fdiv=[&](int32_t v){const int32_t s=int32_t(p.info[1]);return v>=0?v/s:-((-v+s-1)/s);};
        std::map<std::array<int32_t,3>,std::vector<uint32_t>> cells;
        for(uint32_t i=0;i<p.info[0];++i)cells[{fdiv(points[i][0]),fdiv(points[i][1]),fdiv(points[i][2])}].push_back(i);
        for(uint32_t i=0;i<p.info[0];++i){
            const std::array<int32_t,3> c{fdiv(points[i][0]),fdiv(points[i][1]),fdiv(points[i][2])};
            for(int z=-1;z<=1;++z)for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
                const auto it=cells.find({c[0]+x,c[1]+y,c[2]+z});
                if(it==cells.end())continue;
                for(uint32_t j:it->second)if(neighbor_detail::inside(points[i],points[j],r))consider(i,j);
            }
            flush(i);
        }
        return;
    }
    using simd::SimdBackend;
    backend=simd::simdResolve(backend);
    auto cellOf=[&](const neighbor_detail::Point& q,int axis){
        const int64_t d=int64_t(q[axis])-p.origin[axis];
        return d<0?0u:std::min<uint32_t>(uint32_t(d)/p.info[1],p.dims[axis]-1);
    };
    auto key=[&](const neighbor_detail::Point& q){
        return cellOf(q,0)+p.dims[0]*(cellOf(q,1)+p.dims[1]*cellOf(q,2));
    };
    auto& offsets=scratch.offsets;
    auto& ids=scratch.ids;
    auto& axes=scratch.axes;
    offsets.assign(size_t(p.dims[3])+1,0);
    ids.resize(points.size());
    if(backend!=SimdBackend::Scalar)for(auto& axis:axes)axis.resize(points.size());
    // SIMD: exempt — histogram scatter, dependent prefix sums and stable reverse scatter.
    for(const auto& q:points)++offsets[key(q)];
    for(size_t k=1;k<offsets.size();++k)offsets[k]+=offsets[k-1];
    for(uint32_t i=p.info[0];i>0;--i){
        const auto& q=points[i-1];
        const uint32_t slot=--offsets[key(q)];
        ids[slot]=i-1;
        if(backend!=SimdBackend::Scalar)for(int k=0;k<3;++k)axes[k][slot]=q[k];
    }
    for(uint32_t i=0;i<p.info[0];++i){
        const auto& q=points[i];
        const uint32_t cx=cellOf(q,0),cy=cellOf(q,1),cz=cellOf(q,2);
        // All x cells in this row form one contiguous ordered candidate span.
        for(uint32_t z=cz?cz-1:0;z<=std::min(cz+1,p.dims[2]-1);++z)
        for(uint32_t y=cy?cy-1:0;y<=std::min(cy+1,p.dims[1]-1);++y){
            const auto base=p.dims[0]*(y+p.dims[1]*z);
            uint32_t pos=offsets[base+(cx?cx-1:0)];
            const auto end=offsets[base+std::min(cx+2,p.dims[0])];
            // SIMD: exempt — compact surviving indices in the exact GPU traversal order.
            [[maybe_unused]] auto emit=[&](unsigned mask){
                while(mask){
                    consider(i,ids[pos+std::countr_zero(mask)]);
                    mask&=mask-1;
                }
            };
#if defined(AIVERSE_SIMD_AVX2)
            if(backend==SimdBackend::Avx2)
                for(;end-pos>=8;pos+=8)emit(neighbor_detail::cube8(q,axes,pos,r));
#endif
#if defined(AIVERSE_SIMD_SSE2) || defined(AIVERSE_SIMD_NEON) || defined(AIVERSE_SIMD_WASM128)
            if(backend!=SimdBackend::Scalar)
                for(;end-pos>=4;pos+=4)emit(neighbor_detail::cube4(q,axes,pos,r));
#endif
            for(;pos<end;++pos)
                if(neighbor_detail::inside(q,points[ids[pos]],r))consider(i,ids[pos]);
        }
        flush(i);
    }
}

inline std::vector<uint32_t> gpuNeighborReference(const std::vector<neighbor_detail::Point>& points,
                                                  const GpuNeighborParams& p,bool nearest=false){
    GpuNeighborScratch scratch;
    std::vector<uint32_t> out;
    gpuNeighborReferenceInto(points,p,out,scratch,nearest);
    return out;
}

namespace gpu_neighbor_detail {
enum class Pass:uint32_t{Hash,Clear,Ranges,Query,Nearest,Total};
inline constexpr char kCell[]=R"S(
uint axisCell(int v,int o,uint dim){
    int d=v-o;
    return d<0?0u:min(uint(d)/p.info.y,dim-1u);
}
int floorCell(int v,uint s){int si=int(s);return v>=0?v/si:-((-v+si-1)/si);}
uint hashCell(int x,int y,int z,uint mask){return ((uint(x)*73856093u)^(uint(y)*19349663u)^(uint(z)*83492791u))&mask;}
)S";
inline constexpr char kHashBody[]=R"S(
    if(i>=p.info.x)return;
    ivec4 q=points[i];
    uint key;
    if(p.origin.w!=0)key=hashCell(floorCell(q.x,p.info.y),floorCell(q.y,p.info.y),floorCell(q.z,p.info.y),p.dims.x-1u);
    else key=axisCell(q.x,p.origin.x,p.dims.x)+p.dims.x*(axisCell(q.y,p.origin.y,p.dims.y)+p.dims.y*axisCell(q.z,p.origin.z,p.dims.z));
    pairs[i]=uvec2(key,i);
)S";
inline constexpr char kClearBody[]=R"S(
    if(i>=p.dims.w)return;
    ranges[i]=uvec2(0u,0u);
)S";
inline constexpr char kRangesBody[]=R"S(
    if(i>=p.info.x)return;
    uint k=pairs[i].x;
    if(i==0u||pairs[i-1u].x!=k)ranges[k].x=i;
    if(i+1u==p.info.x||pairs[i+1u].x!=k)ranges[k].y=i+1u;
)S";
inline constexpr char kQueryTest[]=R"S(
            if(j==i)continue;
            ivec4 o=points[j];
            uint dx=uint(abs(q.x-o.x)),dy=uint(abs(q.y-o.y)),dz=uint(abs(q.z-o.z));
            if(dx>r||dy>r||dz>r)continue;
            if(dx*dx+dy*dy+dz*dz>r*r)continue;
            if(n<p.info.w)outRows[i*stride+1u+n]=j;
            n+=1u;
)S";
inline std::string queryBody(bool nearest=false){
    std::string test=kQueryTest;
    if(nearest)test=gpu_radix_detail::replaceAll(test,"            if(n<p.info.w)outRows[i*stride+1u+n]=j;\n            n+=1u;\n",R"S(            uint d2=dx*dx+dy*dy+dz*dz;
            uint m=min(n,p.info.w);
            n+=1u;
            if(m<p.info.w||d2<bestD[m-1u]||(d2==bestD[m-1u]&&j<bestI[m-1u])){
                uint at=min(m,p.info.w-1u);
                while(at>0u&&(bestD[at-1u]>d2||(bestD[at-1u]==d2&&bestI[at-1u]>j))){bestD[at]=bestD[at-1u];bestI[at]=bestI[at-1u];--at;}
                bestD[at]=d2;bestI[at]=j;
            }
)S");
    std::string out=std::string(R"S(
    if(i>=p.info.x)return;
    ivec4 q=points[i];
    uint r=p.info.z,stride=p.info.w+1u,n=0u;
    uint bestD[16],bestI[16];
    if(p.origin.w!=0){
        int hx=floorCell(q.x,p.info.y),hy=floorCell(q.y,p.info.y),hz=floorCell(q.z,p.info.y);
        for(int z=hz-1;z<=hz+1;++z)
        for(int y=hy-1;y<=hy+1;++y)
        for(int x=hx-1;x<=hx+1;++x){
            uvec2 range=ranges[hashCell(x,y,z,p.dims.x-1u)];
            for(uint s=range.x;s<range.y;++s){
                uint j=pairs[s].y;
                ivec4 c=points[j];
                if(floorCell(c.x,p.info.y)!=x||floorCell(c.y,p.info.y)!=y||floorCell(c.z,p.info.y)!=z)continue;
)S")+test+R"S(            }
        }
    }else{
    uint cx=axisCell(q.x,p.origin.x,p.dims.x),cy=axisCell(q.y,p.origin.y,p.dims.y),cz=axisCell(q.z,p.origin.z,p.dims.z);
    uint z1=min(cz+1u,p.dims.z-1u),y1=min(cy+1u,p.dims.y-1u),x1=min(cx+1u,p.dims.x-1u);
    for(uint z=cz>0u?cz-1u:0u;z<=z1;++z)
    for(uint y=cy>0u?cy-1u:0u;y<=y1;++y)
    for(uint x=cx>0u?cx-1u:0u;x<=x1;++x){
        uvec2 range=ranges[x+p.dims.x*(y+p.dims.y*z)];
        for(uint s=range.x;s<range.y;++s){
            uint j=pairs[s].y;
)S"+test+R"S(        }
    }
    }
)S";
    if(nearest)out+="    for(uint k=0u;k<min(n,p.info.w);++k)outRows[i*stride+1u+k]=bestI[k];\n";
    out+="    for(uint k=min(n,p.info.w);k<p.info.w;++k)outRows[i*stride+1u+k]=0u;\n    outRows[i*stride]=n;\n";
    return out;
}
inline std::string source(Pass pass,bool metal){
    const std::string query=queryBody(pass==Pass::Nearest);
    const char* body=pass==Pass::Hash?kHashBody:pass==Pass::Clear?kClearBody:pass==Pass::Ranges?kRangesBody:query.c_str();
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec2 uint2
#define uvec4 uint4
#define ivec4 int4
struct Params { int4 origin; uint4 dims,info; };
)S");
        s+=gpu_radix_detail::replaceAll(kCell,"p.info.y","cellSize");
        s+="kernel void cs_main(";
        switch(pass){
        case Pass::Hash:s+="device const int4* points [[buffer(0)]],device uint2* pairs [[buffer(1)]],";break;
        case Pass::Clear:s+="device uint2* ranges [[buffer(0)]],";break;
        case Pass::Ranges:s+="device const uint2* pairs [[buffer(0)]],device uint* rangeWords [[buffer(1)]],";break;
        default:s+="device const int4* points [[buffer(0)]],device const uint2* pairs [[buffer(1)]],device const uint2* ranges [[buffer(2)]],device uint* outRows [[buffer(3)]],";break;
        }
        s+="constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n    uint cellSize=p.info.y;\n";
        std::string b=body;
        if(pass==Pass::Ranges){
            b=gpu_radix_detail::replaceAll(b,"ranges[k].x","rangeWords[k*2u]");
            b=gpu_radix_detail::replaceAll(b,"ranges[k].y","rangeWords[k*2u+1u]");
        }
        // Metal has no uint(abs(int)) overload ambiguity issues, but abs of
        // INT_MIN differences cannot occur: coordinates are within +-2^30.
        s+=b;
        s=gpu_radix_detail::replaceAll(s,"axisCell(q.","axisCell(cellSize,q.");
        s=gpu_radix_detail::replaceAll(s,"uint axisCell(int v","uint axisCell(uint cellSize,int v");
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
struct Params { ivec4 origin; uvec4 dims,info; };
layout(std140,binding=8) uniform NeighborUniforms { Params p; };
)S";
        switch(pass){
        case Pass::Hash:s+="layout(std430,binding=0) readonly buffer P{ivec4 points[];};\nlayout(std430,binding=1) writeonly buffer K{uvec2 pairs[];};\n";break;
        case Pass::Clear:s+="layout(std430,binding=0) writeonly buffer R{uvec2 ranges[];};\n";break;
        case Pass::Ranges:s+="layout(std430,binding=0) readonly buffer K{uvec2 pairs[];};\nlayout(std430,binding=1) writeonly buffer R{uint rangeWords[];};\n";break;
        default:s+="layout(std430,binding=0) readonly buffer P{ivec4 points[];};\nlayout(std430,binding=1) readonly buffer K{uvec2 pairs[];};\nlayout(std430,binding=2) readonly buffer R{uvec2 ranges[];};\nlayout(std430,binding=3) writeonly buffer O{uint outRows[];};\n";break;
        }
        s+=kCell;
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
        std::string b=body;
        if(pass==Pass::Ranges){
            b=gpu_radix_detail::replaceAll(b,"ranges[k].x","rangeWords[k*2u]");
            b=gpu_radix_detail::replaceAll(b,"ranges[k].y","rangeWords[k*2u+1u]");
        }
        s+=b;
    }
    s+="}\n";
    return s;
}
} // namespace gpu_neighbor_detail

class GpuNeighborGrid {
    using Pass=gpu_neighbor_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Total)> kernels_{};
    GpuRadixSort radix_;
    gfx::Device* owner_=nullptr;
    bool encode(gfx::Device& d,Pass pass,std::initializer_list<gfx::BufferHandle> buffers,
                const GpuNeighborParams& p,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
public:
    GpuNeighborGrid()=default;
    GpuNeighborGrid(const GpuNeighborGrid&)=delete;
    GpuNeighborGrid& operator=(const GpuNeighborGrid&)=delete;
    static bool supported(const gfx::Device& d){
        if(!GpuRadixSort::supported(d))return false;
        return d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(4,0);
    }
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        if(!radix_.initialize(d)){shutdown(d);return false;}
        constexpr uint32_t masks[]={3u,1u,3u,15u,15u};
        for(size_t i=0;i<kernels_.size();++i){
            const auto m=gpu_neighbor_detail::source(Pass(i),true),g=gpu_neighbor_detail::source(Pass(i),false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU neighbour grid",masks[i]);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        return true;
    }
    // Encodes the whole build + query (no completion). Points must lie within
    // +-2^30 on every axis. False: nothing usable was written.
    // nearest=true: rows hold the maxNeighbors (<= 16) closest, sorted by
    // (squared distance, index), as gpuNeighborReference(...,true).
    bool build(gfx::Device& d,const GpuNeighborBuffers& b,const GpuNeighborParams& p,bool nearest=false){
        if(owner_!=&d||!validGpuNeighborParams(p)||!d.frameSerial()||(nearest&&(!p.info[3]||p.info[3]>kGpuNeighborMaxNearest)))return false;
        for(auto k:kernels_)if(!k.valid())return false;
        const uint32_t n=p.info[0];
        const gfx::BufferHandle all[]={b.points,b.pairsA,b.pairsB,b.radixScratch,b.ranges,b.neighbors};
        for(size_t i=0;i<6;++i)for(size_t j=i+1;j<6;++j)if(all[i]==all[j])return false;
        if(!gpu_query_detail::bufferFits(d,b.points,size_t(n)*16)||
           !gpu_query_detail::bufferFits(d,b.ranges,size_t(p.dims[3])*8)||
           !gpu_query_detail::bufferFits(d,b.neighbors,size_t(n)*(p.info[3]+1)*4))return false;
        if(!encode(d,Pass::Hash,{b.points,b.pairsA},p,n))return false;
        gfx::BufferHandle sorted;
        if(!radix_.sort(d,b.pairsA,b.pairsB,b.radixScratch,n,gpuNeighborKeyBits(p),sorted))return false;
        if(!encode(d,Pass::Clear,{b.ranges},p,p.dims[3]))return false;
        if(!encode(d,Pass::Ranges,{sorted,b.ranges},p,n))return false;
        return encode(d,nearest?Pass::Nearest:Pass::Query,{b.points,sorted,b.ranges,b.neighbors},p,n);
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& k:kernels_){if(k.valid())d.destroyCompute(k);k={};}
        radix_.shutdown(d);
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
