#pragma once
#include "ConvexDecomposition.h"
#include "GpuComputeKernel.h"

namespace aiverse::spatial {

// GPU twin of voxelizeSolid (SPATIUM stage 45): one thread per (x, y) column
// gathers the triangles whose projection owns the column centre (same exact
// integer orientation and top-left rule, 64-bit barycentric numerators via
// the I64 helpers), then sets every voxel of the column by the parity of the
// crossings above its centre. Bit-identical to the CPU grid. A column with
// more than kGpuVoxelizeMaxCrossings crossings sets flag bit 1 (the host
// voxelizes that column on the CPU; never happens for ordinary meshes).
inline constexpr uint32_t kGpuVoxelizeMaxCrossings=64;
struct alignas(16) GpuVoxelizeParams {
    std::array<uint32_t,4> info{}; // nx, ny, nz, triangles
};

namespace gpu_voxelize_detail {
inline constexpr char kBody[]=R"S(
    uint nx=p.info.x,ny=p.info.y,nz=p.info.z;
    if(i>=nx*ny)return;
    int px=2*int(i%nx)+1,py=2*int(i/nx)+1;
    I64 nums[64];int areas[64];uint cnt=0u;bool over=false;
    for(uint t=0u;t<p.info.w;++t){
        uvec4 tr=tris[t];
        ivec4 A=verts[tr.x],B=verts[tr.y],C=verts[tr.z];
        int w0=(C.x-B.x)*(py-B.y)-(C.y-B.y)*(px-B.x);
        int w1=(A.x-C.x)*(py-C.y)-(A.y-C.y)*(px-C.x);
        int w2=(B.x-A.x)*(py-A.y)-(B.y-A.y)*(px-A.x);
        int area=w0+w1+w2;
        if(area==0)continue;
        ivec4 V0=A,V1=B,V2=C;
        if(area<0){w0=-w0;w1=-w1;w2=-w2;area=-area;V1=C;V2=B;int s=w1;w1=w2;w2=s;}
        bool ok=true;
        if(w0<0||w1<0||w2<0)ok=false;
        if(ok&&w0==0){int dx=V2.x-V1.x,dy=V2.y-V1.y;if(!(dy>0||(dy==0&&dx<0)))ok=false;}
        if(ok&&w1==0){int dx=V0.x-V2.x,dy=V0.y-V2.y;if(!(dy>0||(dy==0&&dx<0)))ok=false;}
        if(ok&&w2==0){int dx=V1.x-V0.x,dy=V1.y-V0.y;if(!(dy>0||(dy==0&&dx<0)))ok=false;}
        if(!ok)continue;
        if(cnt>=64u){over=true;break;}
        nums[cnt]=i64add(i64add(i64mul(w0,V0.z),i64mul(w1,V1.z)),i64mul(w2,V2.z));
        areas[cnt]=area;++cnt;
    }
    if(over){flags[i]=2u;return;}
    flags[i]=0u;
    for(uint z=0u;z<nz;++z){
        int pz=2*int(z)+1;
        uint c=0u;
        for(uint k=0u;k<cnt;++k)if(i64cmp(nums[k],i64mul(pz,areas[k]))>0)++c;
        solid[(z*ny+i/nx)*nx+i%nx]=c&1u;
    }
)S";
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"ivec4","verts"},{"uvec4","tris"},{"uint","solid",false},{"uint","flags",false}},"uvec4 info;","",kBody);
}
} // namespace gpu_voxelize_detail

class GpuMeshVoxelizer {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_voxelize_detail::source(true),gpu_voxelize_detail::source(false),4}},"SPATIUM GPU solid voxelizer");
    }
    // verts: int4 snapped lattice vertices (|x| <= 4096); tris: uvec4; solid: uint per voxel; flags: uint per column.
    bool dispatch(gfx::Device& d,gfx::BufferHandle verts,gfx::BufferHandle tris,gfx::BufferHandle solid,gfx::BufferHandle flags,const GpuVoxelizeParams& p){
        const uint64_t cols=uint64_t(p.info[0])*p.info[1];
        if(!set_.ready(d)||!d.frameSerial()||!cols||!p.info[2]||!p.info[3]||p.info[0]>kVoxelizeMaxResolution||p.info[1]>kVoxelizeMaxResolution||
           p.info[2]>kVoxelizeMaxResolution||cols>kMaxGpuQueryEntries||!gpuBuffersDistinct({verts,tris,solid,flags}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,tris,size_t(p.info[3])*16)||!bufferFits(d,solid,size_t(cols)*p.info[2]*4)||!bufferFits(d,flags,size_t(cols)*4))return false;
        return set_.encode(d,0,{verts,tris,solid,flags},&p,sizeof p,uint32_t(cols));
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
