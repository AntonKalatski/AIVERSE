#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "JumpFlood.h"
#include "GpuQuery.h"
#include <string>

namespace aiverse::spatial {

// GPU Jump Flooding (SPATIUM stage 44): the passes of jumpFloodReference on
// Metal/Vulkan/GLES 3.1 compute, ping-ponging two id buffers.
//   clear (ids = none) -> seed (one thread per seed, atomicMin of its id in
//   its cell) -> one step pass per jumpFloodSteps(...) -> distance pass.
// Integer distances and the total (dist2, id) order make the GPU ids and
// dist2 bit-identical to jumpFloodReference on every backend.
struct alignas(16) GpuJumpFloodParams {
    std::array<uint32_t,4> dims{}; // nx, ny, nz, cells
    std::array<uint32_t,4> info{}; // seeds, step, 0, 0
};
static_assert(sizeof(GpuJumpFloodParams)==32);
struct GpuJumpFloodBuffers {
    gfx::BufferHandle seeds;      // GpuJumpFloodSeed per seed
    gfx::BufferHandle idsA,idsB;  // uint per cell (ping-pong)
    gfx::BufferHandle dist2;      // uint per cell
};

namespace gpu_jfa_detail {
enum class Pass:uint32_t{Clear,Seed,Step,Dist,Total};
inline constexpr char kClearBody[]=R"S(
    if(i>=p.dims.w)return;
    ids[i]=0xffffffffu;
)S";
inline constexpr char kStepBody[]=R"S(
    if(i>=p.dims.w)return;
    uint nx=p.dims.x,ny=p.dims.y,nz=p.dims.z;
    uint x=i%nx,y=(i/nx)%ny,z=i/(nx*ny);
    int k=int(p.info.y);
    uint best=0xffffffffu,bestD=0xffffffffu;
    for(int dz=-1;dz<=1;++dz){
        int qz=int(z)+dz*k;
        if(qz<0||qz>=int(nz))continue;
        for(int dy=-1;dy<=1;++dy){
            int qy=int(y)+dy*k;
            if(qy<0||qy>=int(ny))continue;
            for(int dx=-1;dx<=1;++dx){
                int qx=int(x)+dx*k;
                if(qx<0||qx>=int(nx))continue;
                uint s=idsIn[uint(qx)+nx*(uint(qy)+ny*uint(qz))];
                if(s==0xffffffffu)continue;
                uvec4 c=seeds[s];
                uint ex=x>c.x?x-c.x:c.x-x,ey=y>c.y?y-c.y:c.y-y,ez=z>c.z?z-c.z:c.z-z;
                uint d=ex*ex+ey*ey+ez*ez;
                if(d<bestD||(d==bestD&&s<best)){best=s;bestD=d;}
            }
        }
    }
    idsOut[i]=best;
)S";
inline constexpr char kDistBody[]=R"S(
    if(i>=p.dims.w)return;
    uint s=ids[i];
    if(s==0xffffffffu){dist2[i]=0xffffffffu;return;}
    uint nx=p.dims.x,ny=p.dims.y;
    uint x=i%nx,y=(i/nx)%ny,z=i/(nx*ny);
    uvec4 c=seeds[s];
    uint ex=x>c.x?x-c.x:c.x-x,ey=y>c.y?y-c.y:c.y-y,ez=z>c.z?z-c.z:c.z-z;
    dist2[i]=ex*ex+ey*ey+ez*ez;
)S";
// Seeds outside the grid are ignored, as in jumpFloodReference.
inline constexpr char kSeedBody[]=R"S(
    if(i>=p.info.x)return;
    uvec4 c=seeds[i];
    if(c.x>=p.dims.x||c.y>=p.dims.y||c.z>=p.dims.z)return;
    ATOMIC_MIN(c.x+p.dims.x*(c.y+p.dims.y*c.z),i);
)S";
inline std::string source(Pass pass,bool metal){
    const char* body=pass==Pass::Clear?kClearBody:pass==Pass::Seed?kSeedBody:pass==Pass::Step?kStepBody:kDistBody;
    std::string s;
    if(metal){
        s=AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define uvec4 uint4
struct Params { uint4 dims,info; };
#define ATOMIC_MIN(at,v) atomic_fetch_min_explicit(ids+(at),(v),memory_order_relaxed)
kernel void cs_main()S");
        switch(pass){
        case Pass::Clear:s+="device uint* ids [[buffer(0)]],";break;
        case Pass::Seed:s+="device const uint4* seeds [[buffer(0)]],device atomic_uint* ids [[buffer(1)]],";break;
        case Pass::Step:s+="device const uint4* seeds [[buffer(0)]],device const uint* idsIn [[buffer(1)]],device uint* idsOut [[buffer(2)]],";break;
        default:s+="device const uint4* seeds [[buffer(0)]],device const uint* ids [[buffer(1)]],device uint* dist2 [[buffer(2)]],";break;
        }
        s+="constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){\n";
    }else{
        s=R"S(#version 450
layout(local_size_x=64) in;
struct Params { uvec4 dims,info; };
layout(std140,binding=8) uniform JumpFloodUniforms { Params p; };
#define ATOMIC_MIN(at,v) atomicMin(ids[at],(v))
)S";
        switch(pass){
        case Pass::Clear:s+="layout(std430,binding=0) writeonly buffer I{uint ids[];};\n";break;
        case Pass::Seed:s+="layout(std430,binding=0) readonly buffer S{uvec4 seeds[];};\nlayout(std430,binding=1) buffer I{uint ids[];};\n";break;
        case Pass::Step:s+="layout(std430,binding=0) readonly buffer S{uvec4 seeds[];};\nlayout(std430,binding=1) readonly buffer A{uint idsIn[];};\nlayout(std430,binding=2) writeonly buffer B{uint idsOut[];};\n";break;
        default:s+="layout(std430,binding=0) readonly buffer S{uvec4 seeds[];};\nlayout(std430,binding=1) readonly buffer I{uint ids[];};\nlayout(std430,binding=2) writeonly buffer D{uint dist2[];};\n";break;
        }
        s+="void main(){\n    uint i=gl_GlobalInvocationID.x;\n";
    }
    s+=body;
    s+="}\n";
    return s;
}
} // namespace gpu_jfa_detail

class GpuJumpFlood {
    using Pass=gpu_jfa_detail::Pass;
    std::array<gfx::ComputeHandle,size_t(Pass::Total)> kernels_{};
    gfx::Device* owner_=nullptr;
    bool encode(gfx::Device& d,Pass pass,std::initializer_list<gfx::BufferHandle> buffers,
                const GpuJumpFloodParams& p,uint32_t threads){
        if(!d.beginCompute(kernels_[size_t(pass)]))return false;
        uint32_t slot=0;for(auto h:buffers)d.setComputeBuffer(slot++,h);
        d.setComputeUniforms(&p,sizeof p);
        const bool ok=d.dispatchChecked(threads);d.endCompute();return ok;
    }
public:
    GpuJumpFlood()=default;
    GpuJumpFlood(const GpuJumpFlood&)=delete;
    GpuJumpFlood& operator=(const GpuJumpFlood&)=delete;
    static bool supported(const gfx::Device& d){
        return GpuFlatQuery::supported(d)&&(d.info().backend!=gfx::Backend::GLES3||d.supportsGlesComputeResources(3,0));
    }
    bool initialize(gfx::Device& d){
        if((owner_&&owner_!=&d)||!supported(d))return false;
        if(owner_==&d&&kernels_.back().valid())return true;
        owner_=&d;
        constexpr uint32_t masks[]={1u,3u,7u,7u};
        for(size_t i=0;i<kernels_.size();++i){
            const auto m=gpu_jfa_detail::source(Pass(i),true),g=gpu_jfa_detail::source(Pass(i),false);
            kernels_[i]=gpu_query_detail::createKernel(d,m.c_str(),g.c_str(),"SPATIUM GPU jump flood",masks[i]);
            if(!kernels_[i].valid()){shutdown(d);return false;}
        }
        return true;
    }
    // Encodes clear, seed, every step and the distance pass (no completion).
    // `ids` receives idsA or idsB, whichever holds the final nearest-seed ids;
    // b.dist2 holds the squared distances. seedCount >= 1.
    bool run(gfx::Device& d,const GpuJumpFloodBuffers& b,const JumpFloodGrid& g,uint32_t seedCount,
             JumpFloodVariant variant,gfx::BufferHandle& ids){
        ids={};
        if(owner_!=&d||!validJumpFloodGrid(g)||!seedCount||seedCount>kMaxGpuQueryEntries||!d.frameSerial())return false;
        for(auto k:kernels_)if(!k.valid())return false;
        const gfx::BufferHandle all[]={b.seeds,b.idsA,b.idsB,b.dist2};
        for(size_t i=0;i<4;++i)for(size_t j=0;j<i;++j)if(all[i]==all[j])return false;
        const uint32_t cells=g.cells();
        if(!gpu_query_detail::bufferFits(d,b.seeds,size_t(seedCount)*sizeof(GpuJumpFloodSeed))||
           !gpu_query_detail::bufferFits(d,b.idsA,size_t(cells)*4)||
           !gpu_query_detail::bufferFits(d,b.idsB,size_t(cells)*4)||
           !gpu_query_detail::bufferFits(d,b.dist2,size_t(cells)*4))return false;
        GpuJumpFloodParams p{};
        p.dims={g.nx,g.ny,g.nz,cells};p.info={seedCount,0,0,0};
        if(!encode(d,Pass::Clear,{b.idsA},p,cells))return false;
        if(!encode(d,Pass::Seed,{b.seeds,b.idsA},p,seedCount))return false;
        auto in=b.idsA,out=b.idsB;
        for(uint32_t k:jumpFloodSteps(g,variant)){
            p.info[1]=k;
            if(!encode(d,Pass::Step,{b.seeds,in,out},p,cells))return false;
            std::swap(in,out);
        }
        if(!encode(d,Pass::Dist,{b.seeds,in,b.dist2},p,cells))return false;
        ids=in;return true;
    }
    void shutdown(gfx::Device& d){
        if(owner_!=&d)return;
        for(auto& k:kernels_){if(k.valid())d.destroyCompute(k);k={};}
        owner_=nullptr;
    }
};

} // namespace aiverse::spatial
