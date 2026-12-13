#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "PathCorridor.h"
#include "Steering.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of NAV stage 2c (PathCorridor.h, Steering.h), Q47.16 fixed point (GpuFixedPoint.h), bit-identical:
//  - Ray:    Mesh::raycast / Mesh::moveAlongSurface, one thread per query; visited rectangles and the portal used
//            to enter each are written as (rect, via) pairs (what PathCorridor merges).
//  - Smooth: smoothPath, one thread per path (Chaikin cuts checked by the same raycast).
//  - Steer:  steerAgents, one thread per agent (corner direction, arrival, separation over CSR neighbours,
//            acceleration limit, integration), reading the previous state of all agents.
// Mesh buffer (gpuCorridorMesh): 3 uvec4 per rectangle (min x z, max x z, first portal, portal count), then
// 2 uvec4 per portal (side, target rectangle; lo, hi) from portal base.
// Vec2 = uvec4 (x lo, x hi, z lo, z hi).
inline std::array<uint32_t, 4> gpuVec2(Vec2 v) {
    const uint64_t x = uint64_t(v.x.raw), y = uint64_t(v.y.raw);
    return {uint32_t(x), uint32_t(x >> 32), uint32_t(y), uint32_t(y >> 32)};
}
inline Vec2 gpuVec2Read(const std::array<uint32_t, 4>& w) {
    return {Fixed::fromRaw(int64_t(uint64_t(w[0]) | (uint64_t(w[1]) << 32))), Fixed::fromRaw(int64_t(uint64_t(w[2]) | (uint64_t(w[3]) << 32)))};
}
inline std::array<uint32_t, 4> gpuFx2(Fixed a, Fixed b) { return gpuVec2({a, b}); }
// Packs the mesh; portalBase receives the uvec4 index of the first portal.
inline std::vector<std::array<uint32_t, 4>> gpuCorridorMesh(const Mesh& m, uint32_t& portalBase) {
    std::vector<std::array<uint32_t, 4>> rects, ports;
    uint32_t first = 0;
    for (uint32_t id = 0; id < m.rectCount(); ++id) {
        const auto b = m.rectBounds(id);
        const auto& ps = m.portals(id);
        rects.push_back(gpuFx2(b[0], b[1]));
        rects.push_back(gpuFx2(b[2], b[3]));
        rects.push_back({first, uint32_t(ps.size()), 0, 0});
        for (const Portal& p : ps) {
            ports.push_back({p.side, m.idOf(p.tile, p.rect), 0, 0});
            ports.push_back(gpuFx2(p.lo, p.hi));
        }
        first += uint32_t(ps.size());
    }
    portalBase = uint32_t(rects.size());
    rects.insert(rects.end(), ports.begin(), ports.end());
    if (rects.empty()) rects.push_back({0, 0, 0, 0});
    return rects;
}
// Ray queries: 3 uvec4 each: (start rect, mode 0 ray / 1 move, visited capacity, visited base), from, to.
// Results: 3 uvec4: (reached, end rect, visited count, side | overflow << 8), (t lo, t hi, 0, 0), moved point.
struct alignas(16) GpuCorridorParams {
    std::array<uint32_t, 4> info{};   // queries | paths | agents, portal base, max ray steps, iterations
    std::array<uint32_t, 4> more{};   // point base (smooth), path capacity, dt lo, dt hi (steer)
    std::array<uint32_t, 4> eps{};    // steer: 1/1000 lo, hi, neighbour list base, 0
};

namespace gpu_corridor_detail {
inline constexpr char kGlslArgs[] = "#define MB\n#define MA\n#define VB\n#define VA\n";
inline constexpr char kMetalArgs[] = "#define MB device const uvec4* mesh,\n#define MA mesh,\n#define VB device uint* vis,\n#define VA vis,\n";
inline constexpr char kRay[] = R"S(
#define NONE 0xffffffffu
bool rayWalk(MB VB uint start,uvec4 from,uvec4 to,uint pbase,uint maxSteps,bool rec,uint vbase,uint cap,
             INOUT(uvec2) tOut,INOUT(uint) rectOut,INOUT(uint) sideOut,INOUT(uint) cnt,INOUT(uint) overflow){
    uvec2 ONE=uvec2(0x10000u,0u),TWO=uvec2(0x20000u,0u);
    uvec2 dx=xSub(vX(to),vX(from)),dz=xSub(vY(to),vY(from));
    uint cur=start;
    cnt=1u;
    if(rec){if(cap>0u){vis[vbase]=start;vis[vbase+1u]=NONE;}else overflow=1u;}
    for(uint step=0u;step<maxSteps;++step){
        uvec4 b0=mesh[3u*cur],b1=mesh[3u*cur+1u],pr=mesh[3u*cur+2u];
        uvec2 tx=ONE,tz=ONE;uint sx=0u,sz=2u;
        if(xPositive(dx)){tx=xDiv(xSub(vX(b1),vX(from)),dx);sx=1u;}
        else if(xNegative(dx)){tx=xDiv(xSub(vX(b0),vX(from)),dx);sx=0u;}
        if(xPositive(dz)){tz=xDiv(xSub(vY(b1),vY(from)),dz);sz=3u;}
        else if(xNegative(dz)){tz=xDiv(xSub(vY(b0),vY(from)),dz);sz=2u;}
        if(xIsZero(dx))tx=TWO;
        if(xIsZero(dz))tz=TWO;
        uvec2 te=xMax(uvec2(0u,0u),xMin(tx,tz));
        rectOut=cur;
        if(!xLt(te,ONE)){tOut=ONE;return true;}
        uvec2 ex=xAdd(vX(from),xMul(dx,te)),ez=xAdd(vY(from),xMul(dz,te));
        uint next=NONE,pi=NONE;
        bool corner=all(equal(tx,tz));
        for(uint pass=0u;pass<2u&&next==NONE;++pass){
            bool useX=pass==0u?!xLt(tz,tx):xLt(tz,tx);
            if(pass==1u&&!corner)break;
            uint side=useX?sx:sz;
            uvec2 along=side<2u?xMin(vY(b1),xMax(vY(b0),ez)):xMin(vX(b1),xMax(vX(b0),ex));
            for(uint k=0u;k<pr.y;++k){
                uvec4 pa=mesh[pbase+2u*(pr.x+k)],pb=mesh[pbase+2u*(pr.x+k)+1u];
                if(pa.x==side&&xLe(vX(pb),along)&&xLe(along,vY(pb))){next=pa.y;pi=k;sideOut=side;break;}
            }
            if(next==NONE)sideOut=side;
        }
        if(next==NONE){tOut=te;return false;}
        cur=next;
        if(rec){if(cnt<cap){vis[vbase+2u*cnt]=cur;vis[vbase+2u*cnt+1u]=pi;}else overflow=1u;}
        cnt=cnt+1u;
    }
    tOut=uvec2(0u,0u);
    return false;
}
)S";
inline constexpr char kRayBody[] = R"S(
    if(i>=p.info.x)return;
    uvec4 q=inp[3u*i],from=inp[3u*i+1u],to=inp[3u*i+2u];
    uvec2 t=uvec2(0u,0u);uint rect=q.x,side=0u,cnt=0u,overflow=0u;
    bool reached=rayWalk(MA VA q.x,from,to,p.info.y,p.info.z,true,q.w,q.z,t,rect,side,cnt,overflow);
    uvec4 res=to;
    if(!reached){
        uvec4 b0=mesh[3u*rect],b1=mesh[3u*rect+1u];
        res=v2(xClamp(vX(to),vX(b0),vX(b1)),xClamp(vY(to),vY(b0),vY(b1)));
    }
    outv[3u*i]=uvec4(reached?1u:0u,rect,cnt,side|(overflow<<8));
    outv[3u*i+1u]=uvec4(t.x,t.y,0u,0u);
    outv[3u*i+2u]=res;
)S";
// Paths: inp[i] = (start rect, first input point, count, output base); points inp[point base + k].
// Output: two regions of `capacity` points from the base (ping-pong); vis[4i..] = (count, region, ok, overflow).
inline constexpr char kSmoothBody[] = R"S(
    if(i>=p.info.x)return;
    uvec4 h=inp[i];
    uint cap=p.more.y,A=h.w,B=h.w+cap,n=h.z,over=0u;
    uvec2 FOUR=uvec2(0x40000u,0u);
    if(n>cap){vis[4u*i]=0u;vis[4u*i+1u]=0u;vis[4u*i+2u]=0u;vis[4u*i+3u]=1u;return;}
    for(uint k=0u;k<n;++k)outv[A+k]=inp[p.more.x+h.y+k];
    uint src=A,dst=B;
    for(uint it=0u;it<p.info.w&&n>2u;++it){
        uint m=0u;outv[dst]=outv[src];m=1u;
        uint rect=h.x;bool ok=true;
        for(uint k=1u;k+1u<n&&ok;++k){
            uvec4 pt=outv[src+k];
            uvec4 a=vAdd(pt,vDivS(vSub(outv[src+k-1u],pt),FOUR)),b=vAdd(pt,vDivS(vSub(outv[src+k+1u],pt),FOUR));
            uint keep=rect;
            uvec2 t=uvec2(0u,0u);uint r=0u,sd=0u,c=0u,ov=0u;
            if(rayWalk(MA VA rect,outv[dst+m-1u],a,p.info.y,p.info.z,false,0u,0u,t,r,sd,c,ov)){
                rect=r;
                if(m+2u>cap){over=1u;ok=false;break;}
                outv[dst+m]=a;m=m+1u;
                if(rayWalk(MA VA rect,a,b,p.info.y,p.info.z,false,0u,0u,t,r,sd,c,ov)){rect=r;outv[dst+m]=b;m=m+1u;continue;}
                m=m-1u;
            }
            rect=keep;
            if(rayWalk(MA VA rect,outv[dst+m-1u],pt,p.info.y,p.info.z,false,0u,0u,t,r,sd,c,ov))rect=r;else ok=false;
            if(m+1u>cap){over=1u;ok=false;break;}
            outv[dst+m]=pt;m=m+1u;
        }
        if(!ok)break;
        uvec2 lt=uvec2(0u,0u);uint lr=0u,lsd=0u,lc=0u,lov=0u;
        if(!rayWalk(MA VA rect,outv[dst+m-1u],outv[src+n-1u],p.info.y,p.info.z,false,0u,0u,lt,lr,lsd,lc,lov))break;
        if(m+1u>cap){over=1u;break;}
        outv[dst+m]=outv[src+n-1u];m=m+1u;
        uint s=src;src=dst;dst=s;n=m;
    }
    vis[4u*i]=n;vis[4u*i+1u]=src==A?0u:1u;vis[4u*i+2u]=1u;vis[4u*i+3u]=over;
)S";
// Agents: 8 uvec4 each: pos, vel, corner 0, corner 1, (corners, last is end, 0, 0), (maxSpeed, maxAccel),
// (slowRadius, separationDist), (separationWeight, 0). nb: first[agents + 1], then the list from eps.z.
// out: 2 uvec4 per agent (pos, vel).
inline constexpr char kSteerBody[] = R"S(
    if(i>=p.info.x)return;
    uvec2 ONE=uvec2(0x10000u,0u),TWO=uvec2(0x20000u,0u),EPS=uvec2(p.eps.x,p.eps.y),dt=uvec2(p.more.z,p.more.w);
    uvec4 pos=ag[8u*i],vel=ag[8u*i+1u],c0=ag[8u*i+2u],c1=ag[8u*i+3u],fl=ag[8u*i+4u],p0=ag[8u*i+5u],p1=ag[8u*i+6u],p2=ag[8u*i+7u];
    uvec2 maxSpeed=vX(p0),maxAccel=vY(p0),slow=vX(p1),sepD=vY(p1),sepW=vX(p2);
    // corner direction
    uvec4 dir=uvec4(0u,0u,0u,0u);
    if(fl.x>0u){
        uvec4 d0=vSub(c0,pos);
        if(fl.x==1u){uvec2 l=vLen(d0);if(xPositive(l))dir=vDivS(d0,l);}
        else{
            uvec4 d1=vSub(c1,pos);
            uvec2 len0=vLen(d0),len1=vLen(d1);
            if(xLt(EPS,len1))d1=vDivS(d1,len1);
            uvec4 v=vSub(d0,vScale(d1,xDiv(len0,TWO)));
            uvec2 l=vLen(v);
            if(xPositive(l))dir=vDivS(v,l);
        }
    }
    uvec2 speed=maxSpeed;
    if(fl.x>0u&&fl.y!=0u&&xPositive(slow)){
        uvec4 last=fl.x==2u?c1:c0;
        uvec2 dist=vLen(vSub(last,pos));
        if(xLt(dist,slow))speed=xMul(maxSpeed,xDiv(dist,slow));
    }
    uvec4 desired=vScale(dir,speed);
    // separation
    if(xPositive(sepD)&&xPositive(sepW)){
        uvec4 disp=uvec4(0u,0u,0u,0u);uvec2 w=uvec2(0u,0u);
        uvec2 sd2=xMul(sepD,sepD);
        for(uint k=nb[i];k<nb[i+1u];++k){
            uint o=nb[p.eps.z+k];
            uvec4 diff=vSub(pos,ag[8u*o]);
            uvec2 d2=vLenSq(diff);
            if(!xPositive(d2)||xLt(sd2,d2))continue;
            uvec2 dist=xSqrt(d2);
            uvec2 r=xDiv(dist,sepD);
            uvec2 weight=xMul(sepW,xSub(ONE,xMul(r,r)));
            disp=vAdd(disp,vScale(diff,xDiv(weight,dist)));
            w=xAdd(w,ONE);
        }
        if(!xIsZero(w)){
            uvec4 v=vAdd(desired,vDivS(disp,w));
            uvec2 s2=vLenSq(v),ds2=xMul(maxSpeed,maxSpeed);
            if(xLt(ds2,s2)&&xPositive(s2))v=vScale(v,xDiv(ds2,s2));
            desired=v;
        }
    }
    // integrate
    uvec4 dv=vSub(desired,vel);
    uvec2 ds=vLen(dv),maxDelta=xMul(maxAccel,dt);
    if(xLt(maxDelta,ds)&&xPositive(ds))dv=vScale(dv,xDiv(maxDelta,ds));
    vel=vAdd(vel,dv);
    pos=vAdd(pos,vScale(vel,dt));
    outv[2u*i]=pos;outv[2u*i+1u]=vel;
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 more; uvec4 eps;";
    auto corridor = [&](const char* body) {
        auto one = [&](bool metal) {
            const std::string fn = std::string(metal ? kMetalArgs : kGlslArgs) + "// @functions\n" + spatial::kGpuFixedFunctions + kRay;
            return gpuKernelSource(metal, {{"uvec4", "mesh"}, {"uvec4", "inp"}, {"uvec4", "outv", false}, {"uint", "vis", false}}, params, fn, body);
        };
        return GpuKernelSet::Source{one(true), one(false), 4};
    };
    auto steer = [&](bool metal) {
        const std::string fn = std::string("// @functions\n") + spatial::kGpuFixedFunctions;
        return gpuKernelSource(metal, {{"uvec4", "ag"}, {"uint", "nb"}, {"uvec4", "outv", false}}, params, fn, kSteerBody);
    };
    return {corridor(kRayBody), corridor(kSmoothBody), GpuKernelSet::Source{steer(true), steer(false), 3}};
}
} // namespace gpu_corridor_detail

inline void gpuSteerAgent(const SteerAgent& a, std::vector<std::array<uint32_t, 4>>& out) {
    out.push_back(gpuVec2(a.pos)); out.push_back(gpuVec2(a.vel));
    out.push_back(gpuVec2(a.corner[0])); out.push_back(gpuVec2(a.corner[1]));
    out.push_back({a.corners, a.lastIsEnd ? 1u : 0u, 0, 0});
    out.push_back(gpuFx2(a.p.maxSpeed, a.p.maxAccel));
    out.push_back(gpuFx2(a.p.slowRadius, a.p.separationDist));
    out.push_back(gpuFx2(a.p.separationWeight, Fixed{}));
}

class GpuNavCorridor {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Ray, Smooth, Steer };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_corridor_detail::sources(), "NAV GPU corridor"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // mesh, queries (3 uvec4 each), results (3 uvec4 each), visited (uint pairs). p.info = (queries, portal base, max steps, 0).
    bool encodeRays(gfx::Device& d, gfx::BufferHandle mesh, gfx::BufferHandle queries, gfx::BufferHandle results, gfx::BufferHandle visited, const GpuCorridorParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({mesh, queries, results, visited})) return false;
        return set_.encode(d, Ray, {mesh, queries, results, visited}, &p, sizeof p, p.info[0]);
    }
    // p.info = (paths, portal base, max steps, iterations), p.more = (point base, capacity, 0, 0).
    bool encodeSmooth(gfx::Device& d, gfx::BufferHandle mesh, gfx::BufferHandle paths, gfx::BufferHandle points, gfx::BufferHandle results, const GpuCorridorParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({mesh, paths, points, results})) return false;
        return set_.encode(d, Smooth, {mesh, paths, points, results}, &p, sizeof p, p.info[0]);
    }
    // p.info.x agents, p.more.zw dt, p.eps = (1/1000 lo, hi, neighbour list base, 0).
    bool encodeSteer(gfx::Device& d, gfx::BufferHandle agents, gfx::BufferHandle nb, gfx::BufferHandle out, const GpuCorridorParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({agents, nb, out})) return false;
        return set_.encode(d, Steer, {agents, nb, out}, &p, sizeof p, p.info[0]);
    }
    static GpuCorridorParams steerParams(uint32_t agents, uint32_t nbBase, Fixed dt) {
        GpuCorridorParams p;
        p.info = {agents, 0, 0, 0};
        const uint64_t r = uint64_t(dt.raw), e = uint64_t(Fixed::fromRatio(1, 1000).raw);
        p.more = {0, 0, uint32_t(r), uint32_t(r >> 32)};
        p.eps = {uint32_t(e), uint32_t(e >> 32), nbBase, 0};
        return p;
    }
};

} // namespace aiverse::nav
