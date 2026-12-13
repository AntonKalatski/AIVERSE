// GPU twins of the map generator's integer algorithms (Vulkan, GLES 3.1, Metal from one body), bit-identical
// to the CPU references:
//  - GpuGenNoise: GenNoise.h valueNoise2, gradNoise2, gradNoise3, fbm2, fbm3 (octaves, gain, ridged mix,
//    domain warp, value basis) for a batch of points. Every int64 product and arithmetic shift of the CPU
//    code is done on (lo, hi) pairs with 32-bit operations (engine/core/GpuInt64.h), so the result is the
//    same int32 on every backend. Limits (checked by gpuGenNoiseParams / gpuGenNoiseFits): octaves 0..30,
//    gain <= 65536, |coordinate| < 2^32 (Q16, i.e. 65536 lattice cells); the generator stays far inside.
//  - GpuGenDistance: distanceToSources (GenDistance.h), the capped 8-neighbour water distance. The BFS
//    result is the unique min(cap, chessboard distance to a source), which cap Jacobi passes of
//    d = min(d, neighbour + 1) reproduce exactly.
// The generator itself still runs on the CPU at match start (lockstep needs the same map everywhere, and a
// map is generated once); the twins let tools and previews fill large fields on the GPU with the same values.
#pragma once
#include "GenDistance.h"
#include "GenNoise.h"
#include "engine/core/GpuInt64.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::gen {

enum class GpuGenNoiseKind : uint32_t { Value2 = 0, Gradient2 = 1, Gradient3 = 2, Fbm2 = 3, Fbm3 = 4 };

struct GpuGenNoiseRequest {
    GpuGenNoiseKind kind = GpuGenNoiseKind::Fbm2;
    uint32_t seed = 1;
    Fbm fbm{};                 // used by Fbm2 / Fbm3
};

struct alignas(16) GpuGenNoiseParams {
    std::array<uint32_t, 4> info{};    // count, kind, octaves, value basis
    std::array<uint32_t, 4> seeds{};   // seed
    std::array<int32_t, 4> shape{};    // gain, ridged, warp
};

inline std::optional<GpuGenNoiseParams> gpuGenNoiseParams(const GpuGenNoiseRequest& r, uint32_t count) {
    if (!count || count > spatial::kMaxGpuQueryEntries || uint32_t(r.kind) > 4) return std::nullopt;
    if (r.fbm.octaves < 0 || r.fbm.octaves > 30 || r.fbm.gain > kOne) return std::nullopt;
    GpuGenNoiseParams p;
    p.info = {count, uint32_t(r.kind), uint32_t(r.fbm.octaves), r.fbm.value ? 1u : 0u};
    p.seeds = {r.seed, 0, 0, 0};
    p.shape = {r.fbm.gain, r.fbm.ridged, r.fbm.warp, 0};
    return p;
}

constexpr int64_t kGpuGenCoordinateLimit = int64_t(1) << 32;
inline bool gpuGenNoiseFits(int64_t x, int64_t y, int64_t z) {
    auto ok = [](int64_t v) { return v > -kGpuGenCoordinateLimit && v < kGpuGenCoordinateLimit; };
    return ok(x) && ok(y) && ok(z);
}

inline int32_t gpuGenNoiseReference(const GpuGenNoiseRequest& r, int64_t x, int64_t y, int64_t z) {
    switch (r.kind) {
        case GpuGenNoiseKind::Value2: return valueNoise2(x, y, r.seed);
        case GpuGenNoiseKind::Gradient2: return gradNoise2(x, y, r.seed);
        case GpuGenNoiseKind::Gradient3: return gradNoise3(x, y, z, r.seed);
        case GpuGenNoiseKind::Fbm2: return fbm2(x, y, r.seed, r.fbm);
        default: return fbm3(x, y, z, r.seed, r.fbm);
    }
}

namespace gpu_gen_detail {
// GenNoise.cpp, in the order of its source.
inline constexpr char kNoise[] = R"S(
uint genHash32(uint a){
    a^=a>>16u;a*=0x7feb352du;a^=a>>15u;a*=0x846ca68bu;a^=a>>16u;
    return a;
}
uint genHashCoords(int x,int y,int z,uint seed){
    uint h=genHash32(seed^0x9e3779b9u);
    h=genHash32(h^(uint(x)*0x27d4eb2du));
    h=genHash32(h^(uint(y)*0x165667b1u));
    h=genHash32(h^(uint(z)*0xd3a2646cu));
    return h;
}
uvec2 genFade(uvec2 t){
    uvec2 t3=lAsr(lMul(lAsr(lMul(t,t),16u),t),16u);
    uvec2 inner=xAdd(lAsr(lMul(t,xSub(lMul(L(6),t),L(15*65536))),16u),L(10*65536));
    return lAsr(lMul(t3,inner),16u);
}
uvec2 genLerp(uvec2 a,uvec2 b,uvec2 t){return xAdd(a,lAsr(lMul(xSub(b,a),t),16u));}
int genClampQ(uvec2 v){
    if(xLt(v,L(-65536)))return -65536;
    if(xLt(L(65536),v))return 65536;
    return int(v.x);
}
uvec2 genDiag(uvec2 v){return lAsr(lMul(v,L(46341)),16u);}
uvec2 genGrad2(uint h,uvec2 x,uvec2 y){
    uint k=h&7u;
    if(k==0u)return x;
    if(k==1u)return xNeg(x);
    if(k==2u)return y;
    if(k==3u)return xNeg(y);
    if(k==4u)return genDiag(xAdd(x,y));
    if(k==5u)return genDiag(xAdd(xNeg(x),y));
    if(k==6u)return genDiag(xSub(x,y));
    return genDiag(xSub(xNeg(x),y));
}
uvec2 genBlend(uvec2 a,uvec2 b,uint useB){uint m=0u-useB;return uvec2((a.x&~m)|(b.x&m),(a.y&~m)|(b.y&m));}
// (v*c)>>16 with floor semantics, computed on the magnitude: Adreno returns a wrong high word for
// lMul of a negative operand by a constant. floor(-M/2^16) = -ceil(M/2^16).
uvec2 genScaleQ(uvec2 v,uint c){
    uint n=v.y>>31u; uvec2 a=genBlend(v,xNeg(v),n);
    uvec2 q=mul32(a.x,c); uvec2 m=uvec2(q.x,q.y+mul32(a.y,c).x);
    uvec2 up=lShr(xAdd(m,uvec2(65535u,0u)),16u),dn=lShr(m,16u);
    return genBlend(dn,xNeg(up),n);
}
uvec2 genGrad3(uint h,uvec2 x,uvec2 y,uvec2 z){
    // CPU switch on h%12: k<4 -> (x, y), k<8 -> (x, z), else (y, z); s=k&3 picks the signs.
    // Adreno (Galaxy A05s, Vulkan) got some corners wrong with selects / ifs here (gen noise gradient3), so
    // k comes from a multiply-high (h/12 = (h*0xAAAAAAAB)>>35, exact for all uint) and the axes and signs from
    // bit masks, with no data-dependent select.
    uint q=mul32(h,0xAAAAAAABu).y>>3u;
    uint k=h-q*12u;
    uvec2 a=genBlend(x,y,uint(k>=8u)),b=genBlend(z,y,uint(k<4u));
    uint s=k&3u;
    uvec2 sa=genBlend(a,xNeg(a),s&1u);
    uvec2 sb=genBlend(b,xNeg(b),s>>1);
    return genDiag(xAdd(sa,sb));
}
uvec2 genFrac(uvec2 v){return uvec2(v.x&0xffffu,0u);}
int genCell(uvec2 v){return int(lAsr(v,16u).x);}
int genValueNoise2(uvec2 x,uvec2 y,uint seed){
    int ix=genCell(x),iy=genCell(y);
    uvec2 u=genFade(genFrac(x)),v=genFade(genFrac(y));
    uvec2 v00=L(int(genHashCoords(ix,iy,0,seed)>>15u)-65536);
    uvec2 v10=L(int(genHashCoords(ix+1,iy,0,seed)>>15u)-65536);
    uvec2 v01=L(int(genHashCoords(ix,iy+1,0,seed)>>15u)-65536);
    uvec2 v11=L(int(genHashCoords(ix+1,iy+1,0,seed)>>15u)-65536);
    return genClampQ(genLerp(genLerp(v00,v10,u),genLerp(v01,v11,u),v));
}
int genGradNoise2(uvec2 x,uvec2 y,uint seed){
    int ix=genCell(x),iy=genCell(y);
    uvec2 fx=genFrac(x),fy=genFrac(y);
    uvec2 u=genFade(fx),v=genFade(fy);
    uvec2 one=L(65536);
    uvec2 n00=genGrad2(genHashCoords(ix,iy,0,seed),fx,fy);
    uvec2 n10=genGrad2(genHashCoords(ix+1,iy,0,seed),xSub(fx,one),fy);
    uvec2 n01=genGrad2(genHashCoords(ix,iy+1,0,seed),fx,xSub(fy,one));
    uvec2 n11=genGrad2(genHashCoords(ix+1,iy+1,0,seed),xSub(fx,one),xSub(fy,one));
    uvec2 r=genLerp(genLerp(n00,n10,u),genLerp(n01,n11,u),v);
    return genClampQ(lAsr(lMul(r,L(92682)),16u));
}
int genGradNoise3(uvec2 x,uvec2 y,uvec2 z,uint seed){
    int ix=genCell(x),iy=genCell(y),iz=genCell(z);
    uvec2 fx=genFrac(x),fy=genFrac(y),fz=genFrac(z);
    uvec2 u=genFade(fx),v=genFade(fy),w=genFade(fz);
    uvec2 c[8];
    for(int dz=0;dz<2;++dz)
        for(int dy=0;dy<2;++dy)
            for(int dx=0;dx<2;++dx)
                c[dz*4+dy*2+dx]=genGrad3(genHashCoords(ix+dx,iy+dy,iz+dz,seed),
                    xSub(fx,L(dx*65536)),xSub(fy,L(dy*65536)),xSub(fz,L(dz*65536)));
    uvec2 a=genLerp(genLerp(c[0],c[1],u),genLerp(c[2],c[3],u),v);
    uvec2 b=genLerp(genLerp(c[4],c[5],u),genLerp(c[6],c[7],u),v);
    return genClampQ(genScaleQ(genLerp(a,b,w),80000u));
}
uvec2 genRidge(uvec2 n,int mixQ){
    if(mixQ<=0)return n;
    uvec2 r=xSub(L(65536),xAbs(n));
    r=xSub(xAdd(lAsr(lMul(r,r),16u),lAsr(lMul(r,r),16u)),L(65536));
    return xAdd(n,lAsr(lMul(xSub(r,n),L(mixQ)),16u));
}
// fbm2 / fbm3 without the warp step; dims 2 ignores z.
int genFbmCore(int dims,uvec2 x,uvec2 y,uvec2 z,uint seed,uint octaves,int gain,int ridged,bool valueBasis){
    uvec2 sum=uvec2(0u,0u),amp=L(65536),norm=uvec2(0u,0u);
    for(uint o=0u;o<octaves;++o){
        uint s=seed+o*0x9e3779b9u;
        int base=dims==2?(valueBasis?genValueNoise2(x,y,s):genGradNoise2(x,y,s)):genGradNoise3(x,y,z,s);
        uvec2 n=genRidge(L(base),ridged);
        sum=xAdd(sum,lAsr(lMul(n,amp),16u));norm=xAdd(norm,amp);
        amp=lAsr(lMul(amp,L(gain)),16u);
        x=xAdd(x,x);y=xAdd(y,y);z=xAdd(z,z);
        if(!xPositive(amp))break;
    }
    return genClampQ(xPositive(norm)?lDiv(lMul(sum,L(65536)),norm):uvec2(0u,0u));
}
// The warp offsets: fbm with the CPU's inner Fbm q (3 octaves, gain 32768 = exact halving, ridged 0), as its own
// function with no gain / ridged parameters. Metal (Mac gate 2026-12-12) produced the warped result as if these
// calls had received the outer gain when they shared genFbmCore with it; Vulkan / GLES were bit-identical either way.
int genFbmWarp(int dims,uvec2 x,uvec2 y,uvec2 z,uint seed,bool valueBasis){
    uvec2 sum=uvec2(0u,0u),norm=uvec2(0u,0u);
    uint amp=65536u;
    for(uint o=0u;o<3u;++o){
        uint s=seed+o*0x9e3779b9u;
        int base=dims==2?(valueBasis?genValueNoise2(x,y,s):genGradNoise2(x,y,s)):genGradNoise3(x,y,z,s);
        sum=xAdd(sum,lAsr(lMul(L(base),LU(amp)),16u));norm=xAdd(norm,LU(amp));
        amp=amp>>1u;
        x=xAdd(x,x);y=xAdd(y,y);z=xAdd(z,z);
    }
    return genClampQ(lDiv(lMul(sum,L(65536)),norm));
}
int genFbm(int dims,uvec2 x,uvec2 y,uvec2 z,uint seed,uint octaves,int gain,int ridged,int warp,bool valueBasis){
    if(warp>0){
        bool qv=dims==2&&valueBasis;
        if(dims==2){
            uvec2 wx=L(genFbmWarp(2,xAdd(x,L(340787)),xAdd(y,L(85197)),z,seed^0x51ed27u,qv));
            uvec2 wy=L(genFbmWarp(2,xAdd(x,L(128451)),xAdd(y,L(612399)),z,seed^0x2c1b3cu,qv));
            x=xAdd(x,lAsr(lMul(wx,L(warp)),16u));y=xAdd(y,lAsr(lMul(wy,L(warp)),16u));
        }else{
            uvec2 wx=L(genFbmWarp(3,xAdd(x,L(340787)),xAdd(y,L(85197)),xAdd(z,L(22113)),seed^0x51ed27u,false));
            uvec2 wy=L(genFbmWarp(3,xAdd(x,L(128451)),xAdd(y,L(612399)),xAdd(z,L(90001)),seed^0x2c1b3cu,false));
            uvec2 wz=L(genFbmWarp(3,xAdd(x,L(777013)),xAdd(y,L(31337)),xAdd(z,L(450071)),seed^0x7a11u,false));
            x=xAdd(x,lAsr(lMul(wx,L(warp)),16u));y=xAdd(y,lAsr(lMul(wy,L(warp)),16u));z=xAdd(z,lAsr(lMul(wz,L(warp)),16u));
        }
    }
    return genFbmCore(dims,x,y,z,seed,octaves,gain,ridged,valueBasis);
}
)S";

inline constexpr char kNoiseBody[] = R"S(
    if(i>=p.info.x)return;
    uvec2 x=pts[i*3u],y=pts[i*3u+1u],z=pts[i*3u+2u];
    uint kind=p.info.y,seed=p.seeds.x;
    int v=0;
    if(kind==0u)v=genValueNoise2(x,y,seed);
    else if(kind==1u)v=genGradNoise2(x,y,seed);
    else if(kind==2u)v=genGradNoise3(x,y,z,seed);
    else v=genFbm(kind==3u?2:3,x,y,z,seed,p.info.z,p.shape.x,p.shape.y,p.shape.z,p.info.w!=0u);
    res[i]=v;
)S";

inline std::string noiseSource(bool metal) {
    const std::string decl = std::string(spatial::kGpuFixedFunctions) + kGpuInt64Functions + kNoise;
    return spatial::gpuKernelSource(metal, {{"uvec2", "pts"}, {"int", "res", false}},
                                    "uvec4 info; uvec4 seeds; ivec4 shape;", decl, kNoiseBody);
}

inline constexpr char kDistParams[] = "uvec4 info;";   // w, h, cap
inline constexpr char kDistInit[] = R"S(
    if(i>=p.info.x*p.info.y)return;
    a[i]=src[i]!=0u?0:int(p.info.z);
)S";
inline constexpr char kDistPass[] = R"S(
    uint w=p.info.x,h=p.info.y;
    if(i>=w*h)return;
    int x=int(i%w),y=int(i/w);
    int d=a[i];
    for(int dy=-1;dy<=1;++dy)
        for(int dx=-1;dx<=1;++dx){
            int nx=x+dx,ny=y+dy;
            if(nx<0||ny<0||nx>=int(w)||ny>=int(h))continue;
            d=min(d,a[uint(ny)*w+uint(nx)]+1);
        }
    b[i]=d;
)S";
} // namespace gpu_gen_detail

// points: 3 x int64 per point (x, y, z; z ignored by the 2D kinds); out: int32 per point.
class GpuGenNoise {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 2); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_gen_detail;
        return set_.initialize(d, {{noiseSource(true), noiseSource(false), 2}}, "GPU map generator noise");
    }
    bool dispatch(gfx::Device& d, gfx::BufferHandle points, gfx::BufferHandle out, const GpuGenNoiseParams& p) {
        const uint32_t n = p.info[0];
        if (!set_.ready(d) || !d.frameSerial() || !n || n > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({points, out})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, points, size_t(n) * 24) || !bufferFits(d, out, size_t(n) * 4)) return false;
        return set_.encode(d, 0, {points, out}, &p, sizeof p, n);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

struct alignas(16) GpuGenDistanceParams { std::array<uint32_t, 4> info{}; };

// src: uint32 per cell (0 / nonzero); a, b: int32 per cell. After run() the result is in b when cap is odd
// (resultInB), otherwise in a.
class GpuGenDistance {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_gen_detail;
        auto pair = [](std::initializer_list<spatial::GpuKernelBinding> b, const char* body, uint32_t n) {
            return spatial::GpuKernelSet::Source{spatial::gpuKernelSource(true, b, kDistParams, "", body),
                                                 spatial::gpuKernelSource(false, b, kDistParams, "", body), n};
        };
        return set_.initialize(d, {pair({{"uint", "src"}, {"int", "a", false}}, kDistInit, 2),
                                   pair({{"int", "a"}, {"int", "b", false}}, kDistPass, 2)},
                               "GPU map generator distance");
    }
    static bool resultInB(int cap) { return cap % 2 == 1; }
    bool run(gfx::Device& d, int w, int h, int cap, gfx::BufferHandle src, gfx::BufferHandle a, gfx::BufferHandle b) {
        if (!set_.ready(d) || !d.frameSerial() || w <= 0 || h <= 0 || cap < 0 || cap > 4096) return false;
        const uint64_t n = uint64_t(w) * uint64_t(h);
        if (n > spatial::kMaxGpuQueryEntries || !spatial::gpuBuffersDistinct({src, a, b})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, src, n * 4) || !bufferFits(d, a, n * 4) || !bufferFits(d, b, n * 4)) return false;
        GpuGenDistanceParams p;
        p.info = {uint32_t(w), uint32_t(h), uint32_t(cap), 0};
        if (!set_.encode(d, 0, {src, a}, &p, sizeof p, uint32_t(n))) return false;
        for (int pass = 0; pass < cap; ++pass)
            if (!set_.encode(d, 1, {pass % 2 ? b : a, pass % 2 ? a : b}, &p, sizeof p, uint32_t(n))) return false;
        return true;
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::gen
