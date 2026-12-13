#pragma once
#include "CubeSphere.h"
#include "GpuComputeKernel.h"
#include "GpuFixedPoint.h"

namespace aiverse::spatial {

// GPU twin of CubeSphere::cellFromDir (SPATIUM stage 48): one thread per direction, the same face choice
// (largest |component|, ties X then Y then Z), exact Fixed dot with the face axes, Fixed division (xDiv) and
// binary search in the cell-edge warp table, so every cell id equals the CPU bit for bit. Directions are any
// Fixed vectors (zero gives the face 0 centre cell, as on the CPU).
// dirs: two uvec4 per direction {x lo, x hi, y lo, y hi}, {z lo, z hi, 0, 0}; warp: faceSize + 1 uvec2 (raw);
// cells: one uint per direction.
struct alignas(16) GpuCubeSphereParams {
    std::array<uint32_t,4> info{};          // directions, faceSize, 0, 0
};
inline std::vector<std::array<uint32_t,2>> packGpuCubeSphereWarp(const CubeSphere& cs){
    std::vector<std::array<uint32_t,2>> w;
    for(int k=0;k<=cs.faceSize();++k){const uint64_t r=uint64_t(q16(cs.edgeWarp(k)));w.push_back({uint32_t(r),uint32_t(r>>32)});}
    return w;
}
inline std::array<std::array<uint32_t,4>,2> packGpuCubeSphereDir(Vec3 d){
    auto lo=[](Real f){return uint32_t(uint64_t(q16(f)));};
    auto hi=[](Real f){return uint32_t(uint64_t(q16(f))>>32);};
    return {{{lo(d.x),hi(d.x),lo(d.y),hi(d.y)},{lo(d.z),hi(d.z),0,0}}};
}

// Reusable shader functions (for NAV and other kernels that need the cube-sphere cell of a direction on the GPU):
//   std::string gpuCubeSphereFunctions(bool metal, const std::string& warp = "warp")
// returns declarations to append after kGpuFixedFunctions and after the caller's own declarations (it contains the
// "// @functions" marker of gpuKernelSource). The kernel binds the edge-warp table (packGpuCubeSphereWarp, uvec2,
// read-only) under the name passed as `warp` and calls
//   uint cubeSphereCellFromDir(CUBE_SPHERE_TABLES uvec2 x, uvec2 y, uvec2 z, int faceSize)
// with x, y, z the Fixed raw components as uvec2 {lo, hi}. CUBE_SPHERE_TABLES expands to the table argument on
// Metal and to nothing on GLSL. The result equals CubeSphere::cellFromDir bit for bit (the zero vector gives the
// face 0 centre cell).
namespace gpu_cube_sphere_detail {
inline constexpr char kDecl[]=R"S(
void cubeSphereFaceAxes(int f,OUT(ivec3) n,OUT(ivec3) u,OUT(ivec3) v){
    if(f==0){n=ivec3(1,0,0);u=ivec3(0,0,-1);v=ivec3(0,-1,0);}
    else if(f==1){n=ivec3(-1,0,0);u=ivec3(0,0,1);v=ivec3(0,-1,0);}
    else if(f==2){n=ivec3(0,1,0);u=ivec3(1,0,0);v=ivec3(0,0,1);}
    else if(f==3){n=ivec3(0,-1,0);u=ivec3(1,0,0);v=ivec3(0,0,-1);}
    else if(f==4){n=ivec3(0,0,1);u=ivec3(1,0,0);v=ivec3(0,-1,0);}
    else{n=ivec3(0,0,-1);u=ivec3(-1,0,0);v=ivec3(0,-1,0);}
}
uvec2 cubeSphereDotAxis(uvec2 x,uvec2 y,uvec2 z,ivec3 b){
    uvec2 r=uvec2(0u,0u);
    if(b.x!=0)r=xAdd(r,b.x>0?x:xNeg(x));
    if(b.y!=0)r=xAdd(r,b.y>0?y:xNeg(y));
    if(b.z!=0)r=xAdd(r,b.z>0?z:xNeg(z));
    return r;
}
// @functions
uint cubeSphereCellFromDir(CUBE_SPHERE_PARAMS uvec2 x,uvec2 y,uvec2 z,int n){
    uvec2 ax=xAbs(x),ay=xAbs(y),az=xAbs(z);
    if(xIsZero(ax)&&xIsZero(ay)&&xIsZero(az))return uint((n/2)*n+n/2);
    int f;
    if(!xLt(ax,ay)&&!xLt(ax,az))f=xNegative(x)?1:0;
    else if(!xLt(ay,az))f=xNegative(y)?3:2;
    else f=xNegative(z)?5:4;
    ivec3 fn,fu,fv;cubeSphereFaceAxes(f,fn,fu,fv);
    uvec2 dn=cubeSphereDotAxis(x,y,z,fn);
    int cxy[2];
    for(int k=0;k<2;++k){
        uvec2 du=cubeSphereDotAxis(x,y,z,k==0?fu:fv);
        uvec2 sw=xClamp(xDiv(du,dn),CUBE_SPHERE_WARP[0],CUBE_SPHERE_WARP[n]);
        int lo=0,hi=n;
        while(hi-lo>1){int mid=(lo+hi)/2;if(xLe(CUBE_SPHERE_WARP[mid],sw))lo=mid;else hi=mid;}
        cxy[k]=lo;
    }
    return uint(f*n*n+cxy[1]*n+cxy[0]);
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uvec4 a0=dirs[2u*i],a1=dirs[2u*i+1u];
    cells[i]=cubeSphereCellFromDir(CUBE_SPHERE_TABLES a0.xy,a0.zw,a1.xy,int(p.info.y));
)S";
} // namespace gpu_cube_sphere_detail
inline std::string gpuCubeSphereFunctions(bool metal,const std::string& warp="warp"){
    const std::string macros=metal
        ?"#define CUBE_SPHERE_PARAMS device const uvec2* "+warp+"_cs,\n#define CUBE_SPHERE_WARP "+warp+"_cs\n#define CUBE_SPHERE_TABLES "+warp+",\n"
        :"#define CUBE_SPHERE_PARAMS\n#define CUBE_SPHERE_WARP "+warp+"\n#define CUBE_SPHERE_TABLES\n";
    return macros+gpu_cube_sphere_detail::kDecl;
}
namespace gpu_cube_sphere_detail {
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"uvec4","dirs"},{"uvec2","warp"},{"uint","cells",false}},"uvec4 info;",
                           std::string(kGpuFixedFunctions)+gpuCubeSphereFunctions(metal),kBody);
}
} // namespace gpu_cube_sphere_detail

class GpuCubeSphere {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,3);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_cube_sphere_detail::source(true),gpu_cube_sphere_detail::source(false),3}},"SPATIUM GPU cube-sphere");
    }
    bool cellFromDir(gfx::Device& d,gfx::BufferHandle dirs,gfx::BufferHandle warp,gfx::BufferHandle cells,const GpuCubeSphereParams& p){
        using gpu_query_detail::bufferFits;
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||!gpuBuffersDistinct({dirs,warp,cells})||
           !bufferFits(d,dirs,size_t(p.info[0])*32)||!bufferFits(d,warp,(size_t(p.info[1])+1)*8)||
           !bufferFits(d,cells,size_t(p.info[0])*4))return false;
        return set_.encode(d,0,{dirs,warp,cells},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
