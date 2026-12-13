#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "engine/core/FixedMath.h"
#include "Flocking.h"
#include "Formations.h"
#include "MultiAgentPaths.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twins of NAV stage 2d, Q47.16 fixed point (GpuFixedPoint.h), bit-identical:
//  - Flock:     flockSteerAll (Flocking.h), one thread per agent over every other agent, obstacle push supplied.
//  - Slots:     formationOffset + formationMarchFrame + formationSlot + formationSlot3D (Formations.h), one thread per
//               member; sin / cos read the same quarter-wave table as fxSinTurns (gpuSinTable).
//  - Conflicts: mapfPairConflict (MultiAgentPaths.h) for every agent pair in parallel; the CPU picks the earliest
//               (mapfFirstConflict order). CBS / cooperative A* themselves stay sequential best-first searches on the
//               CPU; their heuristic fields are GpuGridNavigation's integration fields.
// A Vec3 is two uvec4: (x lo, x hi, y lo, y hi), (z lo, z hi, 0, 0).
inline void gpuPushVec3(Vec3 v, std::vector<std::array<uint32_t, 4>>& out) {
    const uint64_t x = uint64_t(v.x.raw), y = uint64_t(v.y.raw), z = uint64_t(v.z.raw);
    out.push_back({uint32_t(x), uint32_t(x >> 32), uint32_t(y), uint32_t(y >> 32)});
    out.push_back({uint32_t(z), uint32_t(z >> 32), 0, 0});
}
inline Vec3 gpuReadVec3(const std::array<uint32_t, 4>& a, const std::array<uint32_t, 4>& b) {
    auto f = [](uint32_t lo, uint32_t hi) { return Fixed::fromRaw(int64_t(uint64_t(lo) | (uint64_t(hi) << 32))); };
    return {f(a[0], a[1]), f(a[2], a[3]), f(b[0], b[1])};
}
inline std::array<uint32_t, 2> gpuGroupWords(Fixed v) { const uint64_t r = uint64_t(v.raw); return {uint32_t(r), uint32_t(r >> 32)}; }
// fxSinTurns' quarter-wave table (1025 Q16 entries), read back through fxSinTurns itself.
inline std::vector<uint32_t> gpuSinTable() {
    std::vector<uint32_t> t;
    for (int i = 0; i <= 1024; ++i) t.push_back(uint32_t(fxSinTurns(Fixed::fromRaw(int64_t(i) * 16)).raw));
    return t;
}

struct alignas(16) GpuGroupParams {
    std::array<uint32_t, 4> info{};   // count, 0, 0, 0
    std::array<uint32_t, 4> c0{};     // flock: neighbourRadius, separationRadius
    std::array<uint32_t, 4> c1{};     // separation, alignment
    std::array<uint32_t, 4> c2{};     // cohesion, seek
    std::array<uint32_t, 4> c3{};     // obstacle, maxAccel
    std::array<uint32_t, 4> c4{};     // 1/4, -1
};

namespace gpu_groups_detail {
inline constexpr char kVec3[] = R"S(
uvec2 fxInt(uint n){return uvec2(n<<16,n>>16);}
uvec2 dot3(uvec2 ax,uvec2 ay,uvec2 az,uvec2 bx,uvec2 by,uvec2 bz){return xAdd(xAdd(xMul(ax,bx),xMul(ay,by)),xMul(az,bz));}
uvec2 len3(uvec2 x,uvec2 y,uvec2 z){return xSqrt(dot3(x,y,z,x,y,z));}
// 64-bit raw times a small signed int (Fixed * int64)
uvec2 xMulU(uvec2 a,uint m){
    uint l0=(a.x&0xffffu)*m,l1=(a.x>>16)*m;
    uint lo=l0+(l1<<16);uint carry=lo<l0?1u:0u;
    return uvec2(lo,a.y*m+(l1>>16)+carry);
}
uvec2 xMulI(uvec2 a,int m){return m<0?xNeg(xMulU(a,uint(-m))):xMulU(a,uint(m));}
// raw / 2, truncating toward zero (Fixed / int64)
uvec2 xHalf(uvec2 a){
    if(xNegative(a)){uvec2 n=xNeg(a);return xNeg(uvec2((n.x>>1)|(n.y<<31),n.y>>1));}
    return uvec2((a.x>>1)|(a.y<<31),a.y>>1);
}
)S";
// Agents: 9 uvec4: (id lo, id hi, 0, 0), position, velocity, goal, push (2 uvec4 each). out: 2 uvec4 (acceleration).
inline constexpr char kFlockBody[] = R"S(
    if(i>=p.info.x)return;
    uint n=p.info.x;
    uvec2 NR=p.c0.xy,SR=p.c0.zw,SEP=p.c1.xy,ALI=p.c1.zw,COH=p.c2.xy,SEEK=p.c2.zw,OBS=p.c3.xy,MAXA=p.c3.zw,QUARTER=p.c4.xy,ONE=uvec2(0x10000u,0u);
    uvec4 sid=ag[9u*i];uvec2 id=sid.xy;
    uvec2 px=ag[9u*i+1u].xy,py=ag[9u*i+1u].zw,pz=ag[9u*i+2u].xy;
    uvec2 vx=ag[9u*i+3u].xy,vy=ag[9u*i+3u].zw,vz=ag[9u*i+4u].xy;
    uvec2 gx=ag[9u*i+5u].xy,gy=ag[9u*i+5u].zw,gz=ag[9u*i+6u].xy;
    uvec2 ux=ag[9u*i+7u].xy,uy=ag[9u*i+7u].zw,uz=ag[9u*i+8u].xy;
    uvec2 sx=uvec2(0u,0u),sy=sx,sz=sx,ax=sx,ay=sx,az=sx,cx=sx,cy=sx,cz=sx;
    uint cnt=0u;
    for(uint o=0u;o<n;++o){
        uvec2 oid=ag[9u*o].xy;
        if(oid.x==id.x&&oid.y==id.y)continue;
        uvec2 ox=ag[9u*o+1u].xy,oy=ag[9u*o+1u].zw,oz=ag[9u*o+2u].xy;
        uvec2 dx=xSub(px,ox),dy=xSub(py,oy),dz=xSub(pz,oz);
        uvec2 dist=len3(dx,dy,dz);
        if(xLt(NR,dist))continue;
        cnt=cnt+1u;
        ax=xAdd(ax,ag[9u*o+3u].xy);ay=xAdd(ay,ag[9u*o+3u].zw);az=xAdd(az,ag[9u*o+4u].xy);
        cx=xAdd(cx,ox);cy=xAdd(cy,oy);cz=xAdd(cz,oz);
        if(xLt(dist,SR)){
            uvec2 k=xPositive(dist)?xDiv(xSub(SR,dist),SR):ONE;
            uvec2 ex,ey,ez;
            if(xPositive(dist)){ex=xDiv(dx,dist);ey=xDiv(dy,dist);ez=xDiv(dz,dist);}
            else{ex=xLt(oid,id)?ONE:xNeg(ONE);ey=uvec2(0u,0u);ez=ey;}
            sx=xAdd(sx,xMul(ex,k));sy=xAdd(sy,xMul(ey,k));sz=xAdd(sz,xMul(ez,k));
        }
    }
    uvec2 tx=xSub(gx,px),ty=xSub(gy,py),tz=xSub(gz,pz),tl=len3(tx,ty,tz);
    if(xIsZero(tl)){tx=uvec2(0u,0u);ty=tx;tz=tx;}else{tx=xDiv(tx,tl);ty=xDiv(ty,tl);tz=xDiv(tz,tl);}
    uvec2 rx=xAdd(xAdd(xMul(sx,SEP),xMul(tx,SEEK)),xMul(ux,OBS));
    uvec2 ry=xAdd(xAdd(xMul(sy,SEP),xMul(ty,SEEK)),xMul(uy,OBS));
    uvec2 rz=xAdd(xAdd(xMul(sz,SEP),xMul(tz,SEEK)),xMul(uz,OBS));
    if(cnt>0u){
        uvec2 N=fxInt(cnt);
        ax=xDiv(ax,N);ay=xDiv(ay,N);az=xDiv(az,N);cx=xDiv(cx,N);cy=xDiv(cy,N);cz=xDiv(cz,N);
        uvec2 hx=xSub(cx,px),hy=xSub(cy,py),hz=xSub(cz,pz),hl=len3(hx,hy,hz);
        if(xIsZero(hl)){hx=uvec2(0u,0u);hy=hx;hz=hx;}else{hx=xDiv(hx,hl);hy=xDiv(hy,hl);hz=xDiv(hz,hl);}
        rx=xAdd(rx,xAdd(xMul(xMul(xSub(ax,vx),ALI),QUARTER),xMul(hx,COH)));
        ry=xAdd(ry,xAdd(xMul(xMul(xSub(ay,vy),ALI),QUARTER),xMul(hy,COH)));
        rz=xAdd(rz,xAdd(xMul(xMul(xSub(az,vz),ALI),QUARTER),xMul(hz,COH)));
    }
    uvec2 len=len3(rx,ry,rz);
    if(xLt(MAXA,len)){uvec2 s=xDiv(MAXA,len);rx=xMul(rx,s);ry=xMul(ry,s);rz=xMul(rz,s);}
    outv[2u*i]=uvec4(rx,ry);outv[2u*i+1u]=uvec4(rz,0u,0u);
)S";
// Members: 8 uvec4: (shape, index, count, 0), (spacing lo, hi, yaw lo, hi), (pitch lo, hi, 0, 0), ground delta (2),
// target (2), then leader (2) -> 9 uvec4. out: 6 uvec4 (offset, slot, slot3D).
inline constexpr char kSlotsBody[] = R"S(
    if(i>=p.info.x)return;
    uvec4 h=q[9u*i],sp=q[9u*i+1u],pt=q[9u*i+2u];
    uint shape=h.x,idx=h.y,n=h.z;
    uvec2 spacing=sp.xy,ZERO=uvec2(0u,0u),ONE=uvec2(0x10000u,0u);
    uvec2 ox,oz;
    if(shape==2u){
        uint row=0u;while((row+1u)*(row+1u)<=idx)row=row+1u;
        int inRow=int(idx-row*row);
        ox=xMulI(spacing,inRow-int(row));oz=xMulU(spacing,row);
    }else{
        uint cols=n;
        if(shape!=0u){uint c=0u;while(c*c<n)c=c+1u;cols=c>1u?c:1u;}
        if(shape==3u)spacing=xMulU(spacing,2u);
        uint r=idx/cols,c=idx%cols;
        uint left=n-r*cols;uint inRow=cols<left?cols:left;
        ox=xHalf(xMulI(spacing,int(2u*c)-(int(inRow)-1)));oz=xMulU(spacing,r);
    }
    // march frame
    uvec2 dx=q[9u*i+3u].xy,dy=q[9u*i+3u].zw,dz=q[9u*i+4u].xy,dl=len3(dx,dy,dz);
    if(xPositive(dl)){dx=xDiv(dx,dl);dy=xDiv(dy,dl);dz=xDiv(dz,dl);}else{dx=ZERO;dy=ZERO;dz=ONE;}
    uvec2 rgx=xNeg(dz),rgz=dx;
    uvec2 tx=q[9u*i+5u].xy,ty=q[9u*i+5u].zw,tz=q[9u*i+6u].xy;
    uvec2 slx=xSub(xAdd(tx,xMul(rgx,ox)),xMul(dx,oz));
    uvec2 sly=xSub(xAdd(ty,xMul(ZERO,ox)),xMul(dy,oz));
    uvec2 slz=xSub(xAdd(tz,xMul(rgz,ox)),xMul(dz,oz));
    // 3D slot: sin / cos of yaw and pitch from the quarter-wave table
    uvec2 sc[4];
    for(uint a=0u;a<4u;++a){
        uint t=(a<2u?sp.z:pt.x)+((a&1u)!=0u?0x4000u:0u);
        t=t&0xffffu;
        uint quadrant=t>>14;uint qq=t&0x3fffu;
        if((quadrant&1u)!=0u)qq=0x4000u-qq;
        uint ti=qq>>4,f=qq&15u;
        uint v=tab[ti];
        if(f!=0u)v=v+(((tab[ti+1u]-tab[ti])*f+8u)>>4);
        sc[a]=quadrant>=2u?xNeg(uvec2(v,0u)):uvec2(v,0u);
    }
    uvec2 sy=sc[0],cy=sc[1],sp2=sc[2],cp=sc[3];
    uvec2 lx=q[9u*i+7u].xy,ly=q[9u*i+7u].zw,lz=q[9u*i+8u].xy;
    // offset (x right, y up, z forward): (ox, 0, oz)
    uvec2 px=ox,py=xAdd(xMul(ZERO,cp),xMul(oz,sp2)),pz=xSub(xMul(oz,cp),xMul(ZERO,sp2));
    uvec2 wx=xAdd(lx,xAdd(xMul(px,cy),xMul(pz,sy))),wy=xAdd(ly,py),wz=xAdd(lz,xSub(xMul(pz,cy),xMul(px,sy)));
    outv[6u*i]=uvec4(ox,ZERO);outv[6u*i+1u]=uvec4(oz,0u,0u);
    outv[6u*i+2u]=uvec4(slx,sly);outv[6u*i+3u]=uvec4(slz,0u,0u);
    outv[6u*i+4u]=uvec4(wx,wy);outv[6u*i+5u]=uvec4(wz,0u,0u);
)S";
// Paths: uint buffer: first[agents + 1], then cells from first[agents]... (absolute offsets). pairs: uvec4 (a, b, 0, 0).
// out: uvec4 (kind, t, cell, cell2).
inline constexpr char kConflictsBody[] = R"S(
    if(i>=p.info.x)return;
    uint TR=0xfffffffeu;
    uvec4 pr=pairs[i];
    uint a0=pa[pr.x],la=pa[pr.x+1u]-a0,b0=pa[pr.y],lb=pa[pr.y+1u]-b0;
    uint T=la>lb?la:lb;
    uvec4 res=uvec4(0u,0u,0u,0u);
    for(uint t=0u;t<T;++t){
        uint xa=la==0u?TR:(t<la?pa[a0+t]:pa[a0+la-1u]);
        uint xb=lb==0u?TR:(t<lb?pa[b0+t]:pa[b0+lb-1u]);
        if(xa!=TR&&xa==xb){res=uvec4(1u,t,xa,0u);break;}
        if(t+1u<T){
            uint ya=la==0u?TR:(t+1u<la?pa[a0+t+1u]:pa[a0+la-1u]);
            uint yb=lb==0u?TR:(t+1u<lb?pa[b0+t+1u]:pa[b0+lb-1u]);
            if(xa!=TR&&ya!=TR&&xb!=TR&&yb!=TR&&xa!=ya&&xa==yb&&xb==ya){res=uvec4(2u,t,xa,ya);break;}
        }
    }
    outv[i]=res;
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 c0; uvec4 c1; uvec4 c2; uvec4 c3; uvec4 c4;";
    const std::string fn = std::string(spatial::kGpuFixedFunctions) + kVec3;
    auto flock = [&](bool metal) { return gpuKernelSource(metal, {{"uvec4", "ag"}, {"uvec4", "outv", false}}, params, fn, kFlockBody); };
    auto slots = [&](bool metal) { return gpuKernelSource(metal, {{"uvec4", "q"}, {"uint", "tab"}, {"uvec4", "outv", false}}, params, fn, kSlotsBody); };
    auto conf = [&](bool metal) { return gpuKernelSource(metal, {{"uint", "pa"}, {"uvec4", "pairs"}, {"uvec4", "outv", false}}, params, fn, kConflictsBody); };
    return {GpuKernelSet::Source{flock(true), flock(false), 2}, GpuKernelSet::Source{slots(true), slots(false), 3},
            GpuKernelSet::Source{conf(true), conf(false), 3}};
}
} // namespace gpu_groups_detail

inline void gpuFlockAgent(const FlockAgent& a, Vec3 goal, Vec3 push, std::vector<std::array<uint32_t, 4>>& out) {
    const uint64_t id = uint64_t(a.id);
    out.push_back({uint32_t(id), uint32_t(id >> 32), 0, 0});
    gpuPushVec3(a.position, out); gpuPushVec3(a.velocity, out); gpuPushVec3(goal, out); gpuPushVec3(push, out);
}
inline GpuGroupParams gpuFlockParams(uint32_t agents, const FlockConfig& c) {
    GpuGroupParams p;
    auto two = [](Fixed a, Fixed b) {
        const auto x = gpuGroupWords(a), y = gpuGroupWords(b);
        return std::array<uint32_t, 4>{x[0], x[1], y[0], y[1]};
    };
    p.info = {agents, 0, 0, 0};
    p.c0 = two(c.neighbourRadius, c.separationRadius); p.c1 = two(c.separation, c.alignment);
    p.c2 = two(c.cohesion, c.seek); p.c3 = two(c.obstacle, c.maxAccel); p.c4 = two(Fixed::fromRatio(1, 4), Fixed::fromInt(-1));
    return p;
}
struct GpuSlotQuery { int shape = 0, index = 0, count = 1; Fixed spacing; Vec3 groundDelta, target, leader; Fixed yawTurns, pitchTurns; };
inline void gpuSlotQuery(const GpuSlotQuery& s, std::vector<std::array<uint32_t, 4>>& out) {
    const auto sp = gpuGroupWords(s.spacing), yw = gpuGroupWords(s.yawTurns), pt = gpuGroupWords(s.pitchTurns);
    out.push_back({uint32_t(s.shape), uint32_t(s.index), uint32_t(s.count), 0});
    out.push_back({sp[0], sp[1], yw[0], yw[1]});
    out.push_back({pt[0], pt[1], 0, 0});
    gpuPushVec3(s.groundDelta, out); gpuPushVec3(s.target, out); gpuPushVec3(s.leader, out);
}
// Paths packed for the Conflicts kernel.
inline std::vector<uint32_t> gpuMapfPaths(const std::vector<MapfPath>& paths) {
    std::vector<uint32_t> out(paths.size() + 1);
    uint32_t at = uint32_t(paths.size() + 1);
    for (size_t i = 0; i < paths.size(); ++i) { out[i] = at; at += uint32_t(paths[i].cells.size()); }
    out[paths.size()] = at;
    for (const auto& p : paths) out.insert(out.end(), p.cells.begin(), p.cells.end());
    return out;
}

class GpuNavGroups {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Flock, Slots, Conflicts };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_groups_detail::sources(), "NAV GPU groups"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    bool encodeFlock(gfx::Device& d, gfx::BufferHandle agents, gfx::BufferHandle out, const GpuGroupParams& p) {
        if (!p.info[0] || p.info[0] > kMaxGpuQueryEntries || !gpuBuffersDistinct({agents, out})) return false;
        return set_.encode(d, Flock, {agents, out}, &p, sizeof p, p.info[0]);
    }
    bool encodeSlots(gfx::Device& d, gfx::BufferHandle queries, gfx::BufferHandle sinTable, gfx::BufferHandle out, uint32_t count) {
        GpuGroupParams p; p.info = {count, 0, 0, 0};
        if (!count || count > kMaxGpuQueryEntries || !gpuBuffersDistinct({queries, sinTable, out})) return false;
        return set_.encode(d, Slots, {queries, sinTable, out}, &p, sizeof p, count);
    }
    bool encodeConflicts(gfx::Device& d, gfx::BufferHandle paths, gfx::BufferHandle pairs, gfx::BufferHandle out, uint32_t pairCount) {
        GpuGroupParams p; p.info = {pairCount, 0, 0, 0};
        if (!pairCount || pairCount > kMaxGpuQueryEntries || !gpuBuffersDistinct({paths, pairs, out})) return false;
        return set_.encode(d, Conflicts, {paths, pairs, out}, &p, sizeof p, pairCount);
    }
};

} // namespace aiverse::nav
