#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include "CircleNavigation.h"
#include "GpuGraphSearch.h"
#include <array>
#include <string>
#include <vector>

namespace aiverse::nav {

// GPU twin of the circles algorithm (CircleNavigation.h), Q47.16 fixed point (GpuFixedPoint.h), bit-identical
// to buildCircleTables: the tangent visibility graph is built on the GPU, one thread per table slot.
//  - Nodes:  tangent points (pair and point candidates) and free points: position, angle (CORDIC atan2 in
//            turns, the FixedMath.h table), circle, valid (not inside another grown circle).
//  - Segs:   straight candidates (bitangents, point tangents, point-point): cost when no circle cuts them.
//  - Blocks: the two angles on circle i where circle j crosses it, per ordered pair.
//  - Arcs:   per node, the next node counter-clockwise on its circle by (angle, slot) and the arc cost
//            (0 when another circle crosses the arc or covers its middle).
// The search runs on the tables read back (CircleNavigation::route) or on the GPU graph twin
// (GpuGraphSearch.h) over the packed graph with the off-mesh links (withLinks).
// Buffers: inp uvec4 (2 per circle: centre, (r lo, r hi); then one per free point), nodes uvec4 (2 per slot:
// pos, (angle as int, circle, valid, 0)), seg uint, blk uvec4 per ordered pair (valid, angle 0, angle 1, 0),
// arcs uint (2 per slot: next, cost).
struct alignas(16) GpuCircleParams {
    std::array<uint32_t, 4> info{};   // circles, points, node slots, straight candidates
    std::array<uint32_t, 4> more{};   // skin lo, skin hi, 0, 0
};
struct GpuCircleBuffers { gfx::BufferHandle inp, nodes, seg, blk, arcs; };

namespace gpu_circle_detail {
inline constexpr char kGlslHead[] =
    "#define CB\n#define CA\n"
    "const int CIRCLE_ATAN[31]=int[31](134217728,79233351,41864727,21251189,10666833,5338616,2669960,1335061,667541,"
    "333772,166886,83443,41722,20861,10430,5215,2608,1304,652,326,163,81,41,20,10,5,3,1,1,0,0);\n";
inline constexpr char kMetalHead[] =
    "#define CB device const uvec4* inp,\n#define CA inp,\n"
    "constant int CIRCLE_ATAN[31]={134217728,79233351,41864727,21251189,10666833,5338616,2669960,1335061,667541,"
    "333772,166886,83443,41722,20861,10430,5215,2608,1304,652,326,163,81,41,20,10,5,3,1,1,0,0};\n";
inline constexpr char kFunctions[] = R"S(
#define NONE 0xffffffffu
uvec2 iX(int v){return uvec2(uint(v),v<0?0xffffffffu:0u);}
uvec2 xSar(uvec2 a,uint s){if(s==0u)return a;return uvec2((a.x>>s)|(a.y<<(32u-s)),uint(int(a.y)>>int(s)));}
uvec2 xShl1(uvec2 a){return uvec2(a.x<<1,(a.y<<1)|(a.x>>31));}
// fxAtan2Turns (FixedMath.cpp): CORDIC vectoring, Q30 turns, rounded to Q16 in (-0.5, 0.5]
int cAtan2(uvec2 y,uvec2 x){
    if(xIsZero(x)&&xIsZero(y))return 0;
    uvec2 X=x,Y=y;int ang=0;
    if(xNegative(X)){
        if(!xNegative(Y)){uvec2 t=X;X=Y;Y=xNeg(t);ang=1<<28;}
        else{uvec2 t=X;X=xNeg(Y);Y=t;ang=-(1<<28);}
    }
    for(uint g=0u;g<64u;++g){uvec2 ax=xAbs(X),ay=xAbs(Y);if(ax.y>=0x200u||ay.y>=0x200u){X=xSar(X,1u);Y=xSar(Y,1u);}else break;}
    for(uint g=0u;g<64u;++g){uvec2 ax=xAbs(X),ay=xAbs(Y);if(ax.y<0x100u&&ay.y<0x100u){X=xShl1(X);Y=xShl1(Y);}else break;}
    for(uint k=0u;k<31u;++k){
        uvec2 dx=xSar(X,k),dy=xSar(Y,k);
        if(xPositive(Y)){X=xAdd(X,dy);Y=xSub(Y,dx);ang+=CIRCLE_ATAN[k];}
        else if(xNegative(Y)){X=xSub(X,dy);Y=xAdd(Y,dx);ang-=CIRCLE_ATAN[k];}
        else break;
    }
    int r=(ang+(1<<13))>>14;
    if(r<=-(1<<15))r+=1<<16;
    if(r>(1<<15))r-=1<<16;
    return r;
}
uvec4 cPerp(uvec4 u){return v2(xNeg(vY(u)),vX(u));}
uint cCost(uvec2 len){
    if(xNegative(len))return 1u;
    uvec2 v=xAdd(len,uvec2(255u,0u));
    uint c=(v.x>>8)|(v.y<<24);
    return (v.y>>8)==0u&&c==0u?1u:c;
}
uvec4 cC(CB uint i){return inp[2u*i];}
uvec2 cR(CB uint i){return vX(inp[2u*i+1u]);}
bool cInside(CB uint n,uvec4 q,uvec2 skin){
    for(uint c=0u;c<n;++c){
        uvec2 rr=xSub(cR(CA c),skin);
        if(xPositive(rr)&&xLt(vLenSq(vSub(q,cC(CA c))),xMul(rr,rr)))return true;
    }
    return false;
}
bool cClear(CB uint n,uvec4 a,uvec4 b,uvec2 skin){
    uvec2 ONE=uvec2(0x10000u,0u);
    uvec4 d=vSub(b,a);uvec2 dd=vLenSq(d);
    for(uint c=0u;c<n;++c){
        uvec2 rr=xSub(cR(CA c),skin);
        if(!xPositive(rr))continue;
        uvec4 cc=cC(CA c);
        uvec2 t=uvec2(0u,0u);
        if(xPositive(dd))t=xClamp(xDiv(vDot(vSub(cc,a),d),dd),uvec2(0u,0u),ONE);
        uvec4 q=vAdd(a,vScale(d,t));
        if(xLt(vLenSq(vSub(cc,q)),xMul(rr,rr)))return false;
    }
    return true;
}
bool cTangent(uvec4 u,uvec2 d,uvec2 k,bool neg,INOUT(uvec4) nrm){
    if(!xLt(xAbs(k),d))return false;
    uvec2 ONE=uvec2(0x10000u,0u);
    uvec2 cs=xDiv(k,d);
    uvec2 sn=xSqrt(xSub(ONE,xMul(cs,cs)));
    uvec4 a=vScale(u,cs),b=vScale(cPerp(u),sn);
    nrm=neg?vSub(a,b):vAdd(a,b);
    return true;
}
uint cPairIndex(uint i,uint j,uint n){return i*n-i*(i+1u)/2u+(j-i-1u);}
)S";
inline constexpr char kNodes[] = R"S(
    if(i>=p.info.z)return;
    uint n=p.info.x;
    uvec2 skin=uvec2(p.more.x,p.more.y);
    uint P=n*(n-1u)/2u,pnb=8u*P,fb=pnb+2u*n*p.info.y;
    uvec4 pos=uvec4(0u,0u,0u,0u),nrm=uvec4(0u,0u,0u,0u);
    int ang=0;uint circ=NONE,valid=0u;
    bool set=false;
    if(i<pnb){
        uint c=i/2u,side=i&1u,pi=c/4u,k=c%4u,a=0u,rem=pi;
        while(rem>=n-1u-a){rem-=n-1u-a;a=a+1u;}
        uint b=a+1u+rem;
        uvec4 dv=vSub(cC(CA b),cC(CA a));
        uvec2 d=vLen(dv);
        if(xPositive(d)){
            bool inner=k>=2u;
            uvec2 kk=inner?xAdd(cR(CA a),cR(CA b)):xSub(cR(CA a),cR(CA b));
            if(cTangent(vDivS(dv,d),d,kk,(k&1u)!=0u,nrm)){
                circ=side==0u?a:b;
                if(side==1u&&inner)nrm=vSub(uvec4(0u,0u,0u,0u),nrm);
                set=true;
            }
        }
    }else if(i<fb){
        uint t=i-pnb,k=t&1u,pc=t>>1u,pp=pc/n,ci=pc%n;
        uvec4 dv=vSub(inp[2u*n+pp],cC(CA ci));
        uvec2 d=vLen(dv);
        if(xPositive(d)&&cTangent(vDivS(dv,d),d,cR(CA ci),k!=0u,nrm)){circ=ci;set=true;}
    }else{
        pos=inp[2u*n+(i-fb)];
        valid=cInside(CA n,pos,skin)?0u:1u;
    }
    if(set){
        uvec4 cc=cC(CA circ);
        pos=vAdd(cc,vScale(nrm,cR(CA circ)));
        ang=cAtan2(xSub(vY(pos),vY(cc)),xSub(vX(pos),vX(cc)));
        valid=cInside(CA n,pos,skin)?0u:1u;
    }
    nodes[2u*i]=pos;
    nodes[2u*i+1u]=uvec4(uint(ang),circ,valid,0u);
)S";
inline constexpr char kSegs[] = R"S(
    if(i>=p.info.w)return;
    uint n=p.info.x,m=p.info.y;
    uvec2 skin=uvec2(p.more.x,p.more.y);
    uint P=n*(n-1u)/2u,pnb=8u*P,fb=pnb+2u*n*m,psb=4u*P,fsb=psb+2u*n*m;
    uint cost=0u;
    uvec4 a,b;bool ok;
    if(i<psb){
        a=nodes[4u*i];b=nodes[4u*i+2u];
        ok=nodes[4u*i+1u].z!=0u&&nodes[4u*i+3u].z!=0u;
    }else if(i<fsb){
        uint t=i-psb,s=pnb+t,fp=fb+t/2u/n;
        a=nodes[2u*fp];b=nodes[2u*s];
        ok=nodes[2u*s+1u].z!=0u&&nodes[2u*fp+1u].z!=0u;
    }else{
        uint rem=i-fsb,pp=0u;
        while(rem>=m-1u-pp){rem-=m-1u-pp;pp=pp+1u;}
        uint qq=pp+1u+rem;
        a=nodes[2u*(fb+pp)];b=nodes[2u*(fb+qq)];
        ok=nodes[2u*(fb+pp)+1u].z!=0u&&nodes[2u*(fb+qq)+1u].z!=0u;
    }
    if(ok&&cClear(CA n,a,b,skin))cost=cCost(vLen(vSub(b,a)));
    seg[i]=cost;
)S";
inline constexpr char kBlocks[] = R"S(
    uint n=p.info.x;
    if(i>=n*n)return;
    uint ci=i/n,cj=i%n;
    uvec4 res=uvec4(0u,0u,0u,0u);
    if(ci!=cj){
        uvec2 ri=cR(CA ci),rj=cR(CA cj);
        uvec4 dv=vSub(cC(CA cj),cC(CA ci));
        uvec2 d=vLen(dv);
        if(xPositive(d)&&xLt(d,xAdd(ri,rj))&&xLt(xAbs(xSub(ri,rj)),d)){
            uvec4 u=vDivS(dv,d);
            uvec2 a=xDiv(xSub(xAdd(xMul(d,d),xMul(ri,ri)),xMul(rj,rj)),xAdd(d,d));
            uvec2 h=xSqrt(xSub(xMul(ri,ri),xMul(a,a)));
            uvec4 ua=vScale(u,a),ph=vScale(cPerp(u),h);
            uvec4 q0=vAdd(ua,ph),q1=vSub(ua,ph);
            res=uvec4(1u,uint(cAtan2(vY(q0),vX(q0))),uint(cAtan2(vY(q1),vX(q1))),0u);
        }
    }
    blk[i]=res;
)S";
inline constexpr char kArcs[] = R"S(
    if(i>=p.info.z)return;
    uint n=p.info.x,m=p.info.y;
    uvec2 skin=uvec2(p.more.x,p.more.y);
    uint P=n*(n-1u)/2u,pnb=8u*P;
    uvec4 me=nodes[2u*i+1u];
    uint nx=NONE,cost=0u;
    if(me.z!=0u&&me.y!=NONE){
        uint ci=me.y;
        int a0=int(me.x);
        uint up=NONE,lo=NONE;int upA=0,loA=0;
        uint total=(n-1u)*4u+2u*m;
        for(uint e=0u;e<total;++e){
            uint o;
            if(e<(n-1u)*4u){
                uint j=e/4u,kind=e%4u;
                if(j>=ci)j=j+1u;
                uint x=min(ci,j),y=max(ci,j);
                o=2u*(cPairIndex(x,y,n)*4u+kind)+(ci==x?0u:1u);
            }else{
                uint t=e-(n-1u)*4u;
                o=pnb+((t>>1u)*n+ci)*2u+(t&1u);
            }
            uvec4 h=nodes[2u*o+1u];
            if(h.z==0u||h.y!=ci||o==i)continue;
            int ao=int(h.x);
            if(lo==NONE||ao<loA||(ao==loA&&o<lo)){lo=o;loA=ao;}
            if((ao>a0||(ao==a0&&o>i))&&(up==NONE||ao<upA||(ao==upA&&o<up))){up=o;upA=ao;}
        }
        if(lo!=NONE){
            int delta;
            if(up!=NONE){nx=up;delta=upA-a0;}else{nx=lo;delta=loA-a0+65536;}
            bool ok=true;
            for(uint j=0u;j<n&&ok;++j){
                if(j==ci)continue;
                uvec4 b=blk[ci*n+j];
                if(b.x==0u)continue;
                for(uint s=0u;s<2u;++s){
                    int x=int(s==0u?b.y:b.z)-a0;
                    if(x<0)x+=65536;
                    if(x>0&&x<delta)ok=false;
                }
            }
            uvec4 cc=cC(CA ci);uvec2 r=cR(CA ci);
            if(ok){
                uvec4 ra=vSub(nodes[2u*i],cc),rb=vSub(nodes[2u*nx],cc);
                uvec4 mid=vAdd(ra,rb);
                if(delta==32768||xIsZero(vLenSq(mid)))mid=cPerp(ra);
                else if(delta>32768)mid=vSub(uvec4(0u,0u,0u,0u),mid);
                uvec2 ml=vLen(mid);
                if(xPositive(ml)){
                    uvec4 mp=vAdd(cc,vScale(mid,xDiv(r,ml)));
                    if(cInside(CA n,mp,skin))ok=false;
                }
            }
            if(ok)cost=cCost(xMul(xMul(r,iX(delta)),uvec2(411775u,0u)));
        }
    }
    arcs[2u*i]=nx;arcs[2u*i+1u]=cost;
)S";
inline std::vector<GpuKernelSet::Source> sources() {
    const std::string params = "uvec4 info; uvec4 more;";
    auto fn = [](bool metal) { return std::string(metal ? kMetalHead : kGlslHead) + "// @functions\n" + spatial::kGpuFixedFunctions + kFunctions; };
    auto make = [&](std::initializer_list<GpuKernelBinding> b, const char* body) {
        return GpuKernelSet::Source{gpuKernelSource(true, b, params, fn(true), body), gpuKernelSource(false, b, params, fn(false), body), uint32_t(b.size())};
    };
    return {make({{"uvec4", "inp"}, {"uvec4", "nodes", false}}, kNodes),
            make({{"uvec4", "inp"}, {"uvec4", "nodes"}, {"uint", "seg", false}}, kSegs),
            make({{"uvec4", "inp"}, {"uvec4", "blk", false}}, kBlocks),
            make({{"uvec4", "inp"}, {"uvec4", "nodes"}, {"uvec4", "blk"}, {"uint", "arcs", false}}, kArcs)};
}
inline std::array<uint32_t, 4> fx2(Fixed a, Fixed b) {
    const uint64_t x = uint64_t(a.raw), y = uint64_t(b.raw);
    return {uint32_t(x), uint32_t(x >> 32), uint32_t(y), uint32_t(y >> 32)};
}
inline Fixed fxRead(uint32_t lo, uint32_t hi) { return Fixed::fromRaw(int64_t(uint64_t(lo) | (uint64_t(hi) << 32))); }
} // namespace gpu_circle_detail

class GpuCircleNavigation {
    GpuKernelSet set_;
public:
    enum Kernel : uint32_t { Nodes, Segs, Blocks, Arcs };
    static bool supported(const gfx::Device& d) { return gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) { return supported(d) && set_.initialize(d, gpu_circle_detail::sources(), "NAV GPU circles"); }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
    // Input words of T (circles already grown, free points: link ends then path ends) and the parameters.
    static std::vector<std::array<uint32_t, 4>> inputWords(const CircleTables& T) {
        std::vector<std::array<uint32_t, 4>> w;
        for (const auto& c : T.circles) { w.push_back(gpu_circle_detail::fx2(c.c.x, c.c.y)); w.push_back(gpu_circle_detail::fx2(c.r, Fixed{})); }
        for (const auto& p : T.points) w.push_back(gpu_circle_detail::fx2(p.x, p.y));
        if (w.empty()) w.push_back({0, 0, 0, 0});
        return w;
    }
    static GpuCircleParams params(const CircleTables& T, const CircleNavConfig& cfg) {
        GpuCircleParams p;
        p.info = {T.n, T.m, T.nodeCount(), T.segCount()};
        const uint64_t s = uint64_t(cfg.skin.raw);
        p.more = {uint32_t(s), uint32_t(s >> 32), 0, 0};
        return p;
    }
    // Buffer sizes in bytes: nodes 32 per slot, seg 4 per candidate, blk 16 per ordered pair, arcs 8 per slot.
    static std::array<size_t, 4> bytes(const CircleTables& T) {
        return {size_t(T.nodeCount()) * 32, size_t(T.segCount()) * 4, size_t(T.n) * T.n * 16, size_t(T.nodeCount()) * 8};
    }
    // Nodes, then segments and blocks, then arcs (one submit; dispatches are ordered).
    bool encode(gfx::Device& d, const GpuCircleBuffers& b, const GpuCircleParams& p) {
        const uint32_t n = p.info[0], nodes = p.info[2], segs = p.info[3];
        if (n > kCircleMaxCircles || p.info[1] > kCircleMaxPoints || !nodes || nodes > kMaxGpuQueryEntries || !gpuBuffersDistinct({b.inp, b.nodes, b.seg, b.blk, b.arcs})) return false;
        if (!set_.encode(d, Nodes, {b.inp, b.nodes}, &p, sizeof p, nodes)) return false;
        if (segs && !set_.encode(d, Segs, {b.inp, b.nodes, b.seg}, &p, sizeof p, segs)) return false;
        if (n && !set_.encode(d, Blocks, {b.inp, b.blk}, &p, sizeof p, n * n)) return false;
        return set_.encode(d, Arcs, {b.inp, b.nodes, b.blk, b.arcs}, &p, sizeof p, nodes);
    }
    // Fills the derived tables of T (n, m, circles, points set) from the read-back buffers.
    static void readTables(CircleTables& T, const std::vector<std::array<uint32_t, 4>>& nodes, const std::vector<uint32_t>& seg,
                           const std::vector<std::array<uint32_t, 4>>& blk, const std::vector<uint32_t>& arcs) {
        using gpu_circle_detail::fxRead;
        const uint32_t N = T.nodeCount(), n = T.n;
        T.pos.assign(N, Vec2{}); T.angle.assign(N, Fixed{}); T.circle.assign(N, kCircleNone); T.valid.assign(N, 0);
        T.arcNext.assign(N, kCircleNone); T.arcCost.assign(N, 0);
        for (uint32_t s = 0; s < N; ++s) {
            const auto& a = nodes[2 * s];
            const auto& h = nodes[2 * s + 1];
            T.pos[s] = {fxRead(a[0], a[1]), fxRead(a[2], a[3])};
            T.angle[s] = Fixed::fromRaw(int64_t(int32_t(h[0])));
            T.circle[s] = h[1]; T.valid[s] = uint8_t(h[2]);
            T.arcNext[s] = arcs[2 * s]; T.arcCost[s] = arcs[2 * s + 1];
        }
        T.segCost.assign(seg.begin(), seg.begin() + T.segCount());
        T.block.assign(size_t(n) * n * 2, Fixed{}); T.blockValid.assign(size_t(n) * n, 0);
        for (size_t k = 0; k < size_t(n) * n; ++k) {
            T.blockValid[k] = uint8_t(blk[k][0]);
            T.block[2 * k] = Fixed::fromRaw(int64_t(int32_t(blk[k][1])));
            T.block[2 * k + 1] = Fixed::fromRaw(int64_t(int32_t(blk[k][2])));
        }
    }
};

} // namespace aiverse::nav
