#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "engine/spatial/GpuCubeSphere.h"
#include "engine/spatial/GpuGeodesicSphere.h"
#include "SphereRoute.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of the smooth planet routes (SphereRoute.h), bit-identical with the CPU (Q47.16 as uvec2 with
// SPATIUM's kGpuFixedFunctions, the same operations in the same order):
//  - Sample: one thread per distance s: binary search of the piece (last start <= s), f = (s - start) / length,
//    t = t0 + (t1 - t0) f, dir = normalize(X(t)), heading as sphereRoutePose. Results 4 x uvec4 per sample:
//    {dir.x, dir.y}, {dir.z, heading.x}, {heading.y, heading.z}, {piece, end | kind << 1, 0, 0} == sampleSmoothRoute.
//  - WalkCube / WalkGeodesic: one thread per candidate chain of a SphereRoutePlan (fillet clearance walks and plain
//    legs): every piece sampled at n = floor(chord * samplesPerStep / minStepChord) + 1 parameters, the
//    unnormalised point mapped with SPATIUM's shader cellFromDir (gpuCubeSphereFunctions / gpuGeodesicSphereFunctions),
//    every new cell entered by a surfaceTable() step (GpuCellData packing at word 0). Results uvec4 (clear, stop,
//    cost, entered) == walkSmoothCandidates. assembleSmoothRoute over these flags gives smoothRouteTurns' route.
// Pieces: kGpuSphereRouteWords words each (packGpuSphereRoute): p0, p1, p2, normal (3 x Fixed each), w, t0, t1,
// start, length (Fixed), kind, corner. Walk queries follow the pieces: {first, count, startCell, endCell}.

using spatial::GpuKernelSet;
using spatial::gpuBuffersDistinct;
using spatial::gpuKernelSource;
using spatial::gpuKernelSupported;
using spatial::kMaxGpuQueryEntries;

inline constexpr uint32_t kGpuSphereRouteWords = 36;

struct alignas(16) GpuSphereRouteParams {
    std::array<uint32_t, 4> info{};    // sample: count, pieces; walk: queries, query word offset, minStepChord, samples per step
    std::array<uint32_t, 4> extra{};   // sample: total length lo, hi; walk: cube face size or geodesic cell count
};

inline void packGpuFixed(std::vector<uint32_t>& w, Real v) { const uint64_t b = uint64_t(q16(v));  /* Q16 words of the integer twin */ w.push_back(uint32_t(b)); w.push_back(uint32_t(b >> 32)); }
inline void packGpuSphereRoutePiece(std::vector<uint32_t>& w, const SphereRoutePiece& p) {
    for (const Vec3* v : {&p.p0, &p.p1, &p.p2, &p.normal}) { packGpuFixed(w, v->x); packGpuFixed(w, v->y); packGpuFixed(w, v->z); }
    for (Real f : {p.w, p.t0, p.t1, p.start, p.length}) packGpuFixed(w, f);
    w.push_back(p.kind); w.push_back(uint32_t(p.corner));
}
inline std::vector<uint32_t> packGpuSphereRoute(const std::vector<SphereRoutePiece>& pieces) {
    std::vector<uint32_t> w;
    for (const auto& p : pieces) packGpuSphereRoutePiece(w, p);
    return w;
}
inline GpuSphereRouteParams gpuSphereRouteSampleParams(const SphereSmoothRoute& r, uint32_t samples) {
    GpuSphereRouteParams p;
    const uint64_t b = uint64_t(q16(r.length));
    p.info = {samples, uint32_t(r.pieces.size()), 0, 0};
    p.extra = {uint32_t(b), uint32_t(b >> 32), 0, 0};
    return p;
}
// Pieces + one query per candidate of the plan; params for the walk kernels.
inline std::vector<uint32_t> packGpuSphereRouteWalks(const SphereNavigation& nav, const SphereRoutePlan& plan, GpuSphereRouteParams& p) {
    std::vector<uint32_t> w = packGpuSphereRoute(plan.pieces);
    const uint32_t at = uint32_t(w.size());
    for (const auto& c : plan.candidates) { w.push_back(c.first); w.push_back(c.count); w.push_back(uint32_t(c.startCell)); w.push_back(uint32_t(c.endCell)); }
    uint32_t topo = uint32_t(nav.cellCount());
    if (const auto* cube = dynamic_cast<const spatial::CubeSphereTopology*>(&nav.topology())) topo = uint32_t(cube->cubeSphere().faceSize());
    p.info = {uint32_t(plan.candidates.size()), at, nav.minStepChord(), kSphereLineSamplesPerStep};
    p.extra = {topo, 0, 0, 0};
    return w;
}

namespace gpu_sphere_route_detail {
inline constexpr char kDecl[] = R"S(
#define RW(o) uvec2(route[base+(o)],route[base+(o)+1u])
uvec2 fOne(){return uvec2(65536u,0u);}
uvec2 fInt(uint v){return uvec2(v<<16,v>>16);}
uvec2 fDot3(uvec2 ax,uvec2 ay,uvec2 az,uvec2 bx,uvec2 by,uvec2 bz){return xAdd(xAdd(xMul(ax,bx),xMul(ay,by)),xMul(az,bz));}
void fNorm3(INOUT(uvec2) x,INOUT(uvec2) y,INOUT(uvec2) z){
    uvec2 l=xSqrt(fDot3(x,y,z,x,y,z));
    if(xIsZero(l)){x=uvec2(0u,0u);y=uvec2(0u,0u);z=uvec2(0u,0u);return;}
    x=xDiv(x,l);y=xDiv(y,l);z=xDiv(z,l);
}
// sphereRoutePoint
void fPoint(uint kind,uvec2 ax,uvec2 ay,uvec2 az,uvec2 bx,uvec2 by,uvec2 bz,uvec2 cx,uvec2 cy,uvec2 cz,uvec2 w,uvec2 t,
            OUT(uvec2) x,OUT(uvec2) y,OUT(uvec2) z){
    uvec2 omt=xSub(fOne(),t);
    if(kind!=1u){x=xAdd(xMul(ax,omt),xMul(cx,t));y=xAdd(xMul(ay,omt),xMul(cy,t));z=xAdd(xMul(az,omt),xMul(cz,t));return;}
    uvec2 b0=xMul(omt,omt),b1=xMul(xMul(t,omt),w),b2=xMul(t,t);
    uvec2 b1d=xAdd(b1,b1);
    x=xAdd(xAdd(xMul(ax,b0),xMul(bx,b1d)),xMul(cx,b2));
    y=xAdd(xAdd(xMul(ay,b0),xMul(by,b1d)),xMul(cy,b2));
    z=xAdd(xAdd(xMul(az,b0),xMul(bz,b1d)),xMul(cz,b2));
}
)S";
// route: pieces (uint words); queries: uvec4 {s lo, s hi, 0, 0}; results: 4 uvec4 per sample.
inline constexpr char kSampleBody[] = R"S(
    if(i>=p.info.x)return;
    uvec2 s=uvec2(queries[i].x,queries[i].y);
    uvec2 total=uvec2(p.extra.x,p.extra.y);
    if(xNegative(s))s=uvec2(0u,0u);
    if(xLt(total,s))s=total;
    uint lo=0u,hi=p.info.y-1u;
    while(lo<hi){
        uint mid=(lo+hi+1u)/2u;
        uvec2 st=uvec2(route[mid*36u+30u],route[mid*36u+31u]);
        if(xLe(st,s))lo=mid;else hi=mid-1u;
    }
    uint base=lo*36u;
    uint kind=route[base+34u];
    uvec2 ax=RW(0u),ay=RW(2u),az=RW(4u),bx=RW(6u),by=RW(8u),bz=RW(10u),cx=RW(12u),cy=RW(14u),cz=RW(16u);
    uvec2 w=RW(24u),t0=RW(26u),t1=RW(28u),start=RW(30u),len=RW(32u);
    uvec2 f=uvec2(0u,0u);
    if(!xIsZero(len))f=xDiv(xSub(s,start),len);
    if(xLt(fOne(),f))f=fOne();
    uvec2 t=xAdd(t0,xMul(xSub(t1,t0),f));
    uvec2 dx,dy,dz;
    fPoint(kind,ax,ay,az,bx,by,bz,cx,cy,cz,w,t,dx,dy,dz);
    fNorm3(dx,dy,dz);
    uvec2 hx,hy,hz;
    if(kind!=1u){
        uvec2 nx=RW(18u),ny=RW(20u),nz=RW(22u);
        hx=xSub(xMul(ny,dz),xMul(nz,dy));hy=xSub(xMul(nz,dx),xMul(nx,dz));hz=xSub(xMul(nx,dy),xMul(ny,dx));
    }else{
        uvec2 omt=xSub(fOne(),t),k=fInt(256u);
        uvec2 wk=xMul(w,k);
        uvec2 qx=xMul(bx,wk),qy=xMul(by,wk),qz=xMul(bz,wk);
        uvec2 ex=xAdd(xMul(xSub(qx,xMul(ax,k)),omt),xMul(xSub(xMul(cx,k),qx),t));
        uvec2 ey=xAdd(xMul(xSub(qy,xMul(ay,k)),omt),xMul(xSub(xMul(cy,k),qy),t));
        uvec2 ez=xAdd(xMul(xSub(qz,xMul(az,k)),omt),xMul(xSub(xMul(cz,k),qz),t));
        uvec2 dd=fDot3(dx,dy,dz,ex,ey,ez);
        hx=xSub(ex,xMul(dx,dd));hy=xSub(ey,xMul(dy,dd));hz=xSub(ez,xMul(dz,dd));
    }
    fNorm3(hx,hy,hz);
    uint fin=xLt(s,total)?0u:1u;
    results[i*4u]=uvec4(dx,dy);
    results[i*4u+1u]=uvec4(dz,hx);
    results[i*4u+2u]=uvec4(hy,hz);
    results[i*4u+3u]=uvec4(lo,fin|(kind<<1),0u,0u);
)S";
// route: pieces then queries {first, count, startCell, endCell} at word p.info.y; data: surface step table;
// results: uvec4 (clear, stop, cost, entered). CELL_FROM_DIR is the topology's SPATIUM shader function.
inline constexpr char kWalkBody[] = R"S(
    if(i>=p.info.x)return;
    uint qa=p.info.y+i*4u;
    uint pf=route[qa],pc=route[qa+1u],cur=route[qa+2u],endc=route[qa+3u];
    uint cost=0u,entered=0u;
    bool ok=true;
    for(uint k=0u;ok&&k<pc;++k){
        uint base=(pf+k)*36u;
        uint kind=route[base+34u];
        if(kind==2u)continue;
        uvec2 ax=RW(0u),ay=RW(2u),az=RW(4u),bx=RW(6u),by=RW(8u),bz=RW(10u),cx=RW(12u),cy=RW(14u),cz=RW(16u);
        uvec2 w=RW(24u),t0=RW(26u),t1=RW(28u),len=RW(32u);
        uint n=len.x*p.info.w/p.info.z+1u;
        uvec2 dt=xSub(t1,t0);
        for(uint s=1u;s<=n;++s){
            uvec2 t=xAdd(t0,xDiv(xMul(dt,fInt(s)),fInt(n)));
            uvec2 px,py,pz;
            fPoint(kind,ax,ay,az,bx,by,bz,cx,cy,cz,w,t,px,py,pz);
            uint c=CELL_FROM_DIR(px,py,pz);
            if(c==cur)continue;
            uint step=0xffffffffu;
            for(uint q=data[cur];q<data[cur+1u];q+=2u)if(data[q]==c){step=data[q+1u];break;}
            if(step==0xffffffffu){ok=false;break;}
            cost+=step;entered+=1u;cur=c;
        }
    }
    results[i]=uvec4((ok&&cur==endc)?1u:0u,cur,cost,entered);
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 extra;";
    const std::string common = std::string(spatial::kGpuFixedFunctions) + kDecl;
    auto sample = [&](bool metal) {
        return gpuKernelSource(metal, {{"uint", "route"}, {"uvec4", "queries"}, {"uvec4", "results", false}}, params, common, kSampleBody);
    };
    auto cube = [&](bool metal) {
        return gpuKernelSource(metal, {{"uint", "route"}, {"uint", "data"}, {"uvec2", "warp"}, {"uvec4", "results", false}}, params,
                               common + "#define CELL_FROM_DIR(dX,dY,dZ) cubeSphereCellFromDir(CUBE_SPHERE_TABLES dX,dY,dZ,int(p.extra.x))\n" +
                                   spatial::gpuCubeSphereFunctions(metal, "warp"),
                               kWalkBody);
    };
    auto geodesic = [&](bool metal) {
        return gpuKernelSource(metal, {{"uvec4", "centres"}, {"uint", "route"}, {"uint", "data"}, {"uvec4", "faces"}, {"uint", "first"}, {"uint", "adj"},
                                       {"uvec4", "results", false}},
                               params,
                               common + "#define CELL_FROM_DIR(dX,dY,dZ) geodesicCellFromDir(GEODESIC_TABLES dX,dY,dZ,p.extra.x)\n" +
                                   spatial::gpuGeodesicSphereFunctions(metal, "centres", "faces", "first", "adj"),
                               kWalkBody);
    };
    return {GpuKernelSet::Source{sample(true), sample(false), 3}, GpuKernelSet::Source{cube(true), cube(false), 4},
            GpuKernelSet::Source{geodesic(true), geodesic(false), 7}};
}
} // namespace gpu_sphere_route_detail

class GpuSphereRoutes {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Sample, WalkCube, WalkGeodesic };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 7); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_sphere_route_detail::sources(), "NAV GPU sphere routes"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // route: packGpuSphereRoute(r.pieces) (at least one piece); queries: uvec4 {s lo, s hi, 0, 0}; results: 64 bytes each.
    bool encodeSample(gfx::Device& d, gfx::BufferHandle route, gfx::BufferHandle queries, gfx::BufferHandle results, const GpuSphereRouteParams& p) {
        if (!p.info[0] || !p.info[1] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({route, queries, results})) return false;
        return set_.encode(d, Sample, {route, queries, results}, &p, sizeof p, p.info[0]);
    }
    // route: packGpuSphereRouteWalks; surface: surfaceTable() packed with GpuCellData at word 0; warp:
    // spatial::packGpuCubeSphereWarp; results: candidates x 16 bytes.
    bool encodeWalkCube(gfx::Device& d, gfx::BufferHandle route, gfx::BufferHandle surface, gfx::BufferHandle warp, gfx::BufferHandle results,
                        const GpuSphereRouteParams& p) {
        if (!p.info[0] || !p.info[2] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({route, surface, warp, results})) return false;
        return set_.encode(d, WalkCube, {route, surface, warp, results}, &p, sizeof p, p.info[0]);
    }
    // Geodesic: centres (packGpuSphereCentres == packGpuGeodesicSphere centres), faces / first / adj from
    // spatial::packGpuGeodesicSphere.
    bool encodeWalkGeodesic(gfx::Device& d, gfx::BufferHandle centres, gfx::BufferHandle route, gfx::BufferHandle surface, gfx::BufferHandle faces,
                            gfx::BufferHandle first, gfx::BufferHandle adj, gfx::BufferHandle results, const GpuSphereRouteParams& p) {
        if (!p.info[0] || !p.info[2] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({centres, route, surface, faces, first, adj, results}))
            return false;
        return set_.encode(d, WalkGeodesic, {centres, route, surface, faces, first, adj, results}, &p, sizeof p, p.info[0]);
    }
};

} // namespace aiverse::nav
