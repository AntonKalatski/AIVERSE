#pragma once
#include "SphereTopology.h"
#include "GpuComputeKernel.h"
#include "GpuFixedPoint.h"

namespace aiverse::spatial {

// GPU twin of GeodesicSphere::cellFromDir (SPATIUM stage 49): one thread per direction. The direction is reduced
// exactly like GeodesicSphere::reduceDir (arithmetic shift until every component is below 2^24), the face is the
// largest exact 64-bit dot with the 20 face centroids (lowest face on ties), then the same greedy walk over the
// neighbour CSR (largest dot, lowest id on ties, at most GeodesicSphere::walkLimit steps). Cell ids equal the CPU bit
// for bit. All loops have fixed bounds and every table index is clamped (mobile drivers).
// dirs: two uvec4 per direction (packGpuCubeSphereDir layout); centres: uvec4 {x, y, z, 0} as int bits;
// faces: 20 uvec4 {centroid x, y, z, start cell}; first: cellCount + 1 uint; adj: neighbour ids; cells: one uint.
struct alignas(16) GpuGeodesicSphereParams {
    std::array<uint32_t,4> info{};          // directions, cellCount, 0, 0
};
struct GpuGeodesicSpherePacket {
    std::vector<std::array<uint32_t,4>> centres, faces;
    std::vector<uint32_t> first, adj;
};
inline GpuGeodesicSpherePacket packGpuGeodesicSphere(const GeodesicSphere& g){
    GpuGeodesicSpherePacket p;
    for(const auto& c:g.centres())p.centres.push_back({uint32_t(c[0]),uint32_t(c[1]),uint32_t(c[2]),0u});
    for(int f=0;f<20;++f){const auto& c=g.faceCentres()[size_t(f)];
        p.faces.push_back({uint32_t(c[0]),uint32_t(c[1]),uint32_t(c[2]),g.faceStarts()[size_t(f)]});}
    p.first=g.neighbourFirst();p.adj=g.neighbourList();
    return p;
}

// Reusable shader functions (for NAV and other kernels that need the geodesic cell of a direction on the GPU):
//   std::string gpuGeodesicSphereFunctions(bool metal, const std::string& centres = "centres",
//                                          const std::string& faces = "faces", const std::string& first = "first",
//                                          const std::string& adj = "adj")
// returns declarations to append after kGpuFixedFunctions and after the caller's own declarations (it contains the
// "// @functions" marker of gpuKernelSource). The kernel binds the packGpuGeodesicSphere tables (read-only) under
// those names and calls
//   uint geodesicCellFromDir(GEODESIC_TABLES uvec2 x, uvec2 y, uvec2 z, uint cellCount)
// with x, y, z the Fixed raw components as uvec2 {lo, hi}. GEODESIC_TABLES expands to the table arguments on Metal
// and to nothing on GLSL. The result equals GeodesicSphere::cellFromDir bit for bit.
namespace gpu_geodesic_sphere_detail {
inline constexpr char kDecl[]=R"S(
uvec2 geodesicMul(int a,int b){   // plain ifs, no selects (Adreno)
    uint ua=uint(a),ub=uint(b);
    if(a<0)ua=0u-ua;
    if(b<0)ub=0u-ub;
    uvec2 m=mul32(ua,ub);
    if((a<0)!=(b<0))m=xNeg(m);
    return m;
}
uvec2 geodesicDot(ivec3 a,ivec3 b){return xAdd(xAdd(geodesicMul(a.x,b.x),geodesicMul(a.y,b.y)),geodesicMul(a.z,b.z));}
uvec2 geodesicShr1(uvec2 a){return uvec2((a.x>>1)|(a.y<<31),uint(int(a.y)>>1));}
#define INF_GEODESIC 0xffffffffu
bool geodesicBig(uvec2 a){return xLe(uvec2(0x01000000u,0u),a)||xLe(a,uvec2(0xff000000u,0xffffffffu));}
// @functions
uint geodesicWalkLimit(uint cells){   // GeodesicSphere::walkLimit: isqrt(cells) / 2 + 16
    uint r=uint(sqrt(float(cells)));
    for(int k=0;k<2;++k){if(r*r>cells)r=r-1u;}
    for(int k=0;k<2;++k){if((r+1u)*(r+1u)<=cells)r=r+1u;}
    return r/2u+16u;
}
// Every loop has a fixed bound (Adreno, Galaxy A05s, lost the device in this kernel with data-dependent loop exits).
uint geodesicCellFromDir(GEODESIC_PARAMS uvec2 x,uvec2 y,uvec2 z,uint cellCount){
    for(int k=0;k<64;++k){
        bool big=geodesicBig(x)||geodesicBig(y)||geodesicBig(z);
        if(big){x=geodesicShr1(x);y=geodesicShr1(y);z=geodesicShr1(z);}
    }
    ivec3 d=ivec3(int(x.x),int(y.x),int(z.x));
    uvec4 f0=GEODESIC_FACES[0];
    uint face=0u;uvec2 best=geodesicDot(ivec3(int(f0.x),int(f0.y),int(f0.z)),d);
    for(uint f=1u;f<20u;++f){
        uvec4 fv=GEODESIC_FACES[f];
        uvec2 s=geodesicDot(ivec3(int(fv.x),int(fv.y),int(fv.z)),d);
        if(xLt(best,s)){best=s;face=f;}
    }
    uint last=cellCount-1u;
    uint cur=min(GEODESIC_FACES[face].w,last);
    uvec4 cv=GEODESIC_CENTRES[cur];uvec2 cd=geodesicDot(ivec3(int(cv.x),int(cv.y),int(cv.z)),d);
    uint limit=geodesicWalkLimit(cellCount);
    bool moving=true;
    for(uint step=0u;step<limit&&moving;++step){
        uint next=cur;uvec2 nd=cd;
        uint j0=GEODESIC_FIRST[cur],je=min(GEODESIC_FIRST[cur+1u],j0+6u);
        for(uint t=0u;t<6u;++t){
            uint j=j0+t;
            uint u=INF_GEODESIC;
            if(j<je)u=GEODESIC_ADJ[j];
            if(u>last)continue;
            uvec4 uv=GEODESIC_CENTRES[u];uvec2 s=geodesicDot(ivec3(int(uv.x),int(uv.y),int(uv.z)),d);
            if(xLt(nd,s)||(!xLt(s,nd)&&!xLt(nd,s)&&u<next)){next=u;nd=s;}
        }
        moving=next!=cur;
        cur=next;cd=nd;
    }
    return cur;
}
)S";
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    uvec4 a0=dirs[2u*i],a1=dirs[2u*i+1u];
    cells[i]=geodesicCellFromDir(GEODESIC_TABLES a0.xy,a0.zw,a1.xy,p.info.y);
)S";
} // namespace gpu_geodesic_sphere_detail
inline std::string gpuGeodesicSphereFunctions(bool metal,const std::string& centres="centres",const std::string& faces="faces",
                                              const std::string& first="first",const std::string& adj="adj"){
    std::string m;
    if(metal){
        m+="#define GEODESIC_PARAMS device const uvec4* "+centres+"_gs,device const uvec4* "+faces+"_gs,device const uint* "+
           first+"_gs,device const uint* "+adj+"_gs,\n";
        m+="#define GEODESIC_CENTRES "+centres+"_gs\n#define GEODESIC_FACES "+faces+"_gs\n#define GEODESIC_FIRST "+first+
           "_gs\n#define GEODESIC_ADJ "+adj+"_gs\n";
        m+="#define GEODESIC_TABLES "+centres+","+faces+","+first+","+adj+",\n";
    }else{
        m+="#define GEODESIC_PARAMS\n#define GEODESIC_CENTRES "+centres+"\n#define GEODESIC_FACES "+faces+"\n#define GEODESIC_FIRST "+
           first+"\n#define GEODESIC_ADJ "+adj+"\n#define GEODESIC_TABLES\n";
    }
    return m+gpu_geodesic_sphere_detail::kDecl;
}
namespace gpu_geodesic_sphere_detail {
inline std::string source(bool metal){
    return gpuKernelSource(metal,{{"uvec4","dirs"},{"uvec4","centres"},{"uvec4","faces"},{"uint","first"},{"uint","adj"},
                                  {"uint","cells",false}},"uvec4 info;",std::string(kGpuFixedFunctions)+gpuGeodesicSphereFunctions(metal),kBody);
}
} // namespace gpu_geodesic_sphere_detail

class GpuGeodesicSphere {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,6);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_geodesic_sphere_detail::source(true),gpu_geodesic_sphere_detail::source(false),6}},
                               "SPATIUM GPU geodesic sphere");
    }
    // first must hold cellCount + 1 entries; centres cellCount; adj first[cellCount] (checked by the caller's pack).
    bool cellFromDir(gfx::Device& d,gfx::BufferHandle dirs,gfx::BufferHandle centres,gfx::BufferHandle faces,
                     gfx::BufferHandle first,gfx::BufferHandle adj,gfx::BufferHandle cells,const GpuGeodesicSphereParams& p){
        using gpu_query_detail::bufferFits;
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||!gpuBuffersDistinct({dirs,centres,faces,first,adj,cells})||
           !bufferFits(d,dirs,size_t(p.info[0])*32)||!bufferFits(d,centres,size_t(p.info[1])*16)||!bufferFits(d,faces,20*16)||
           !bufferFits(d,first,(size_t(p.info[1])+1)*4)||!bufferFits(d,cells,size_t(p.info[0])*4))return false;
        return set_.encode(d,0,{dirs,centres,faces,first,adj,cells},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
