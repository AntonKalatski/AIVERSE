#pragma once
#include "Noise.h"
#include "NoiseBatch.h"
#include "engine/core/GpuInt64.h"
#include "engine/spatial/GpuComputeKernel.h"
#include "engine/spatial/GpuFixedPoint.h"
#include <cstring>
#include <optional>
#include <span>

namespace aiverse::lib::algorithms {

// GPU twin of the integer noise in Noise.h (Vulkan, GLES 3.1, Metal). One
// thread per point. Every int64 of the CPU code is a uvec2 (low, high, two's
// complement) built from 32-bit integer operations only: wrapping 64-bit
// multiply, C++ truncating division (exact long division, or shifts for
// powers of two), arithmetic shifts for noiseFloor. The CPU code has no float,
// so the GPU result is bit-identical to the CPU reference for every point,
// including the "invalid" answer (std::nullopt) of out-of-range coordinates.
// The kernel follows the CPU operation order line by line; see the matching
// function names in Noise.h.
//
// Kinds: the six NoiseScalarKind values of NoiseBatch.h plus cellular F1/F2,
// curl and vector noise. Options are validated on the CPU with the same rules
// as NoiseBatch (gpuNoiseParams returns nullopt for options the CPU rejects).
enum class GpuNoiseKind : uint32_t { Value, Gradient, Simplex, SimplexSkew, Fractal, DomainWarp, Cellular, Curl, Vector };

struct GpuNoiseRequest {
    GpuNoiseKind kind=GpuNoiseKind::Fractal;
    uint32_t dimensions=2;              // 2 or 3
    uint64_t seed=0;
    std::array<int32_t,3> period{};     // first `dimensions` used
    NoiseFractalOptions fractal{};      // Fractal, Curl, Vector
    NoiseWarpOptions warp{};            // DomainWarp
};

// One result per point, the GPU output layout (5 x int64):
//   ok      - the CPU function returned a value;
//   value   - sample value (Cellular: F1 squared, Curl/Vector: 0);
//   v[0..2] - derivative (Cellular: v[0] = F2 squared; Curl: curl vector;
//             Vector: the component values).
struct GpuNoiseResult {
    bool ok=false;
    int64_t value=0;
    std::array<int64_t,3> v{};
    bool operator==(const GpuNoiseResult&) const=default;
};

struct alignas(16) GpuNoiseParams {
    std::array<uint32_t,4> info{};      // count, kind, -, -
    std::array<uint32_t,4> seed{};      // seed low, high
    std::array<int32_t,4> period{};
    std::array<uint32_t,4> carrier{};   // octaves, lacunarity, gainQ16, basis | mode << 8
    std::array<uint32_t,4> carrierLimit{}; // (2^46 / lacunarity) low, high
    std::array<uint32_t,4> displacement{};
    std::array<uint32_t,4> displacementLimit{};
    std::array<int32_t,4> warp{};       // strengthQ16
};

namespace gpu_noise_detail {
inline bool validFractal(uint32_t n,std::array<int32_t,3> period,NoiseFractalOptions o){
    return n==2?noise_batch_detail::validFractal<2>({period[0],period[1]},o)
               :noise_batch_detail::validFractal<3>(period,o);
}
inline void packFractal(const NoiseFractalOptions& o,std::array<uint32_t,4>& opts,std::array<uint32_t,4>& limit){
    opts={o.octaves,o.lacunarity,uint32_t(o.gainQ16),uint32_t(o.basis)|(uint32_t(o.mode)<<8)};
    const int64_t l=(int64_t(1)<<46)/int64_t(o.lacunarity?o.lacunarity:1);
    limit={uint32_t(uint64_t(l)),uint32_t(uint64_t(l)>>32),0,0};
}
} // namespace gpu_noise_detail

// Dispatch parameters, or nullopt when the CPU rejects the options for every
// point (NoiseBatch InvalidOptions).
inline std::optional<GpuNoiseParams> gpuNoiseParams(const GpuNoiseRequest& r,uint32_t count){
    using namespace gpu_noise_detail;
    if(r.dimensions!=2&&r.dimensions!=3)return {};
    auto period=r.period;
    if(r.dimensions==2)period[2]=0;
    for(uint32_t j=0;j<r.dimensions;++j)if(period[j]<0||period[j]>100000000)return {};
    bool ok=false;
    switch(r.kind){
        case GpuNoiseKind::Value: case GpuNoiseKind::Gradient: case GpuNoiseKind::SimplexSkew: case GpuNoiseKind::Cellular:
            ok=true;break;
        case GpuNoiseKind::Simplex:
            ok=period[0]==0&&period[1]==0&&period[2]==0;break;
        case GpuNoiseKind::Fractal: case GpuNoiseKind::Curl: case GpuNoiseKind::Vector:
            ok=validFractal(r.dimensions,period,r.fractal);break;
        case GpuNoiseKind::DomainWarp:
            ok=r.warp.strengthQ16>=-8*noiseOne&&r.warp.strengthQ16<=8*noiseOne&&validFractal(r.dimensions,period,r.warp.carrier)&&
               (r.warp.strengthQ16==0||validFractal(r.dimensions,period,r.warp.displacement));
            break;
        default: return {};
    }
    if(!ok)return {};
    GpuNoiseParams p{};
    p.info={count,uint32_t(r.kind),0,0};
    p.seed={uint32_t(r.seed),uint32_t(r.seed>>32),0,0};
    p.period={period[0],period[1],period[2],0};
    const auto& carrier=r.kind==GpuNoiseKind::DomainWarp?r.warp.carrier:r.fractal;
    packFractal(carrier,p.carrier,p.carrierLimit);
    packFractal(r.warp.displacement,p.displacement,p.displacementLimit);
    p.warp={r.warp.strengthQ16,0,0,0};
    return p;
}

// CPU reference in the GPU result layout (Noise.h functions, unchanged).
template<std::size_t N> inline GpuNoiseResult gpuNoiseReference(const GpuNoiseRequest& r,std::array<int64_t,N> p){
    static_assert(N==2||N==3);
    std::array<int32_t,N> period{};for(std::size_t j=0;j<N;++j)period[j]=r.period[j];
    GpuNoiseResult out{};
    auto sample=[&](const std::optional<NoiseSample<N>>& s){
        if(!s)return;
        out.ok=true;out.value=s->value;
        for(std::size_t j=0;j<N;++j)out.v[j]=s->derivative[j];
    };
    switch(r.kind){
        case GpuNoiseKind::Value: sample(periodicValueNoiseSample(p,r.seed,period));break;
        case GpuNoiseKind::Gradient: sample(periodicGradientNoiseSample(p,r.seed,period));break;
        case GpuNoiseKind::Simplex: sample(simplexNoiseSample(p,r.seed));break;
        case GpuNoiseKind::SimplexSkew: sample(simplexSkewNoiseSample(p,r.seed,period));break;
        case GpuNoiseKind::Fractal: sample(fractalNoiseSample(p,r.seed,period,r.fractal));break;
        case GpuNoiseKind::DomainWarp: sample(domainWarpNoiseSample(p,r.seed,period,r.warp));break;
        case GpuNoiseKind::Cellular:
            if(auto c=cellularNoise(p,r.seed,period)){out.ok=true;out.value=c->firstSquared;out.v[0]=c->secondSquared;}
            break;
        case GpuNoiseKind::Curl:
            if(auto c=curlNoise(p,r.seed,period,r.fractal)){out.ok=true;for(std::size_t j=0;j<N;++j)out.v[j]=(*c)[j];}
            break;
        case GpuNoiseKind::Vector:
            if(auto c=vectorNoise(p,r.seed,period,r.fractal)){out.ok=true;for(std::size_t j=0;j<N;++j)out.v[j]=(*c)[j];}
            break;
    }
    return out;
}

// Points are uploaded as 3 x int64 per point (unused axes zero); results are
// read back as 5 x int64 per point.
template<std::size_t N> inline std::vector<int64_t> gpuNoisePackPoints(std::span<const std::array<int64_t,N>> points){
    std::vector<int64_t> out(points.size()*3,0);
    for(std::size_t i=0;i<points.size();++i)for(std::size_t j=0;j<N;++j)out[i*3+j]=points[i][j];
    return out;
}
inline std::vector<GpuNoiseResult> gpuNoiseDecode(std::span<const int64_t> raw){
    std::vector<GpuNoiseResult> out(raw.size()/5);
    for(std::size_t i=0;i<out.size();++i){
        out[i].ok=(raw[i*5]&1)!=0;
        out[i].value=raw[i*5+1];
        out[i].v={raw[i*5+2],raw[i*5+3],raw[i*5+4]};
    }
    return out;
}

namespace gpu_noise_detail {
// 64-bit helpers on top of SPATIUM's fixed-point helpers (xAdd, xSub, xNeg,
// xNegative, xLt, mul32, xDivMod). All values are two's complement uvec2.
// Generic int64 helpers live in engine/core/GpuInt64.h (shared with the map generator noise twin).
inline constexpr char kInt64[]=R"S(
uvec2 randomMix(uvec2 x){
    x=lMul(lXor(x,lShr(x,30u)),uvec2(0x1ce4e5b9u,0xbf58476du));
    x=lMul(lXor(x,lShr(x,27u)),uvec2(0x133111ebu,0x94d049bbu));
    return lXor(x,lShr(x,31u));
}
uvec2 deriveSeed(uvec2 root,uvec2 domain,uint key){
    return randomMix(lXor(lXor(randomMix(xAdd(root,uvec2(0x7f4a7c15u,0x9e3779b9u))),randomMix(domain)),
                          randomMix(xAdd(LU(key),uvec2(0xd192ed03u,0xd1b54a32u)))));
}
)S";

// Noise.h, in the order of its source. NDIM is 2 or 3 (one kernel each).
inline constexpr char kNoise[]=R"S(
struct P { uvec2 c[3]; };
struct S { uvec2 v; uvec2 d[3]; bool ok; };
struct FO { uint octaves; uint lac; uint gain; uint basis; uint mode; uvec2 limit; };
uvec2 noiseOneL(){return uvec2(65536u,0u);}
S sZero(){S s;s.v=uvec2(0u,0u);s.d[0]=s.v;s.d[1]=s.v;s.d[2]=s.v;s.ok=false;return s;}
uvec2 noiseHash(uvec2 x,uvec2 y,uvec2 z,uvec2 seed){
    return randomMix(lXor(lXor(lXor(randomMix(seed),randomMix(xAdd(x,uvec2(0x7f4a7c15u,0x9e3779b9u)))),
        randomMix(xAdd(y,uvec2(0xd192ed03u,0xd1b54a32u)))),randomMix(xAdd(z,uvec2(0x133111ebu,0x94d049bbu)))));
}
uvec2 noiseFloor(uvec2 x){return lAsr(x,16u);}
uvec2 noiseWrap(uvec2 x,int period){
    if(period==0)return x;
    uvec2 r=lMod(x,L(period));
    return xNegative(r)?xAdd(r,L(period)):r;
}
uvec2 noiseFade(uvec2 t){
    uvec2 t2=lDivP2(lMul(t,t),16u);
    return lDivP2(lMul(t2,xSub(L(3*65536),xAdd(t,t))),16u);
}
uvec2 noiseLerp(uvec2 a,uvec2 b,uvec2 t){return xAdd(a,lDivP2(lMul(xSub(b,a),t),16u));}
bool noiseValid(P p,ivec4 period){
    for(int i=0;i<NDIM;++i){
        if(xLt(p.c[i],uvec2(0u,0xffffc000u))||xLt(uvec2(0u,0x4000u),p.c[i]))return false;
        if(period[i]<0||period[i]>100000000)return false;
    }
    return true;
}
// gradient<N>(hash): components as small ints.
ivec3 gradientOf(uvec2 h){
    int one=65536,diag=46341;
    ivec3 g=ivec3(0,0,0);
    if(NDIM==2){
        uint k=h.x&7u;
        if(k<4u){int s=(k&1u)!=0u?-one:one;if(k/2u==0u)g.x=s;else g.y=s;}
        else{g.x=(k&1u)!=0u?-diag:diag;g.y=(k&2u)!=0u?-diag:diag;}
    }else{
        uint k=((h.y%12u)*4u+(h.x%12u))%12u;
        uint axis=k/4u;
        int a=(k&1u)!=0u?-diag:diag,b=(k&2u)!=0u?-diag:diag;
        if(axis==0u){g.x=a;g.y=b;}else if(axis==1u){g.y=a;g.z=b;}else{g.z=a;g.x=b;}
    }
    return g;
}
int gAt(ivec3 g,int j){return j==0?g.x:(j==1?g.y:g.z);}
// noise_detail::sample (value / gradient lattice), basis 0 value, 1 gradient.
S latticeSample(P p,uvec2 seed,ivec4 period,uint basis){
    S acc=sZero();
    if(!noiseValid(p,period))return acc;
    uvec2 cell[3],fraction[3],fade[3],slope[3];
    for(int j=0;j<3;++j){cell[j]=uvec2(0u,0u);fraction[j]=cell[j];fade[j]=cell[j];slope[j]=cell[j];}
    for(int j=0;j<NDIM;++j){
        cell[j]=noiseFloor(p.c[j]);
        fraction[j]=xSub(p.c[j],lMul(cell[j],noiseOneL()));
        fade[j]=noiseFade(fraction[j]);
        slope[j]=lDivP2(lMul(lMul(L(6),fraction[j]),xSub(noiseOneL(),fraction[j])),16u);
    }
    S c[8];
    int corners=1<<NDIM;
    for(int i=0;i<corners;++i){
        uvec2 h[3];h[0]=uvec2(0u,0u);h[1]=h[0];h[2]=h[0];
        for(int j=0;j<NDIM;++j)h[j]=noiseWrap(xAdd(cell[j],L((i>>j)&1)),period[j]);
        uvec2 key=noiseHash(h[0],h[1],h[2],seed);
        c[i]=sZero();
        if(basis==0u){
            c[i].v=xSub(lShr(key,47u),noiseOneL());
        }else{
            ivec3 g=gradientOf(key);
            uvec2 dp=uvec2(0u,0u);
            for(int j=0;j<NDIM;++j){
                c[i].d[j]=L(gAt(g,j));
                dp=xAdd(dp,lMul(c[i].d[j],xSub(fraction[j],lMul(L((i>>j)&1),noiseOneL()))));
            }
            c[i].v=lDivP2(dp,16u);
        }
    }
    for(int j=0;j<NDIM;++j){
        int stride=1<<j;
        for(int i=0;i<corners;i+=2*stride){
            S a=c[i],b=c[i+stride];
            c[i].v=noiseLerp(a.v,b.v,fade[j]);
            for(int k=0;k<NDIM;++k)c[i].d[k]=noiseLerp(a.d[k],b.d[k],fade[j]);
            c[i].d[j]=xAdd(c[i].d[j],lDivP2(lMul(xSub(b.v,a.v),slope[j]),16u));
        }
    }
    acc=c[0];acc.ok=true;
    return acc;
}
uvec2 simplexNumerator(){return NDIM==2?uvec2(23988u,0u):uvec2(1u,0u);}
uvec2 simplexInverseDenominator(){return NDIM==2?uvec2(65536u+2u*23988u,0u):uvec2(6u,0u);}
// C++ (a * 48) / 2^14 (truncation toward zero), on the magnitude. Adreno (A05s, Vulkan) returned a wrong
// high word for lMul(negative, L(48)) here (e.g. -4947265 -> -12335261 instead of -14493) while every
// intermediate matched; multiplying the non-negative magnitude keeps the high word at zero.
uvec2 simplexScale(uvec2 a){
    bool n=xNegative(a);
    uvec2 m=lAsr(lMul(xAbs(a),L(48)),14u);
    return n?xNeg(m):m;
}
S simplexKernel(P skew,uvec2 seed,ivec4 period){
    uvec2 radiusSquared=uvec2(32760u*65536u,0u);
    uvec2 cell[3],fraction[3];
    int offset[3],order[3];
    uvec2 sum=uvec2(0u,0u);
    for(int j=0;j<3;++j){cell[j]=uvec2(0u,0u);fraction[j]=cell[j];offset[j]=0;order[j]=0;}
    for(int j=0;j<NDIM;++j){
        cell[j]=noiseFloor(skew.c[j]);
        fraction[j]=xSub(skew.c[j],lMul(cell[j],noiseOneL()));
        sum=xAdd(sum,fraction[j]);
    }
    // Position of each axis in the stable descending order of the fractions (the CPU insertion sort):
    // larger first, ties keep axis order. Counted with constant indices only; Adreno miscompiles the
    // insertion sort's dynamically indexed local arrays.
    for(int j=0;j<NDIM;++j)
        for(int k=0;k<NDIM;++k)
            if(xLt(fraction[j],fraction[k])||(k<j&&!xLt(fraction[k],fraction[j])))order[j]+=1;
    S acc=sZero();
    for(int corner=0;corner<=NDIM;++corner){
        uvec2 unskew=lDiv(lMul(xSub(sum,lMul(L(corner),noiseOneL())),simplexNumerator()),simplexInverseDenominator());
        uvec2 d[3],h[3];
        for(int j=0;j<3;++j){d[j]=uvec2(0u,0u);h[j]=d[j];}
        uvec2 r2=uvec2(0u,0u);
        for(int j=0;j<NDIM;++j){
            d[j]=xSub(xSub(fraction[j],lMul(L(offset[j]),noiseOneL())),unskew);
            r2=xAdd(r2,lMul(d[j],d[j]));
            h[j]=noiseWrap(xAdd(cell[j],L(offset[j])),period[j]);
        }
        if(xLt(r2,radiusSquared)){
            ivec3 g=gradientOf(noiseHash(h[0],h[1],h[2],seed));
            uvec2 dp=uvec2(0u,0u);
            for(int j=0;j<NDIM;++j)dp=xAdd(dp,lMul(L(gAt(g,j)),d[j]));
            uvec2 t=lDivP2(xSub(radiusSquared,r2),2u);
            uvec2 t2=lDivP2(lMul(t,t),30u),t3=lDivP2(lMul(t2,t),30u),t4=lDivP2(lMul(t3,t),30u);
            acc.v=xAdd(acc.v,lDivP2(lMul(t4,dp),32u));
            for(int j=0;j<NDIM;++j){
                uvec2 dotD=lDivP2(lMul(dp,d[j]),16u);
                acc.d[j]=xAdd(acc.d[j],xSub(lDivP2(lMul(t4,L(gAt(g,j))),16u),lMul(L(8),lDivP2(lMul(t3,dotD),32u))));
            }
        }
        for(int j=0;j<NDIM;++j)if(order[j]==corner)offset[j]=1;
    }
    acc.v=simplexScale(acc.v);
    for(int j=0;j<NDIM;++j)acc.d[j]=simplexScale(acc.d[j]);
    acc.ok=true;
    return acc;
}
S simplexSample(P p,uvec2 seed){
    ivec4 none=ivec4(0,0,0,0);
    if(!noiseValid(p,none))return sZero();
    uvec2 sum=uvec2(0u,0u);
    for(int j=0;j<NDIM;++j)sum=xAdd(sum,p.c[j]);
    uvec2 product=lMul(sum,simplexNumerator());
    uvec2 shift;
    if(NDIM==2)shift=noiseFloor(product);
    else{
        uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);xDivMod(product,uvec2(3u,0u),q,r);
        shift=xNegative(r)?xSub(q,uvec2(1u,0u)):q;
    }
    for(int j=0;j<NDIM;++j)p.c[j]=xAdd(p.c[j],shift);
    return simplexKernel(p,seed,none);
}
S simplexSkewSample(P skew,uvec2 seed,ivec4 period){
    if(!noiseValid(skew,period))return sZero();
    S acc=simplexKernel(skew,seed,period);
    uvec2 sum=uvec2(0u,0u);
    for(int j=0;j<NDIM;++j)sum=xAdd(sum,acc.d[j]);
    uvec2 correction=lDiv(lMul(sum,simplexNumerator()),simplexInverseDenominator());
    for(int j=0;j<NDIM;++j)acc.d[j]=xSub(acc.d[j],correction);
    return acc;
}
S cellular(P p,uvec2 seed,ivec4 period){
    S acc=sZero();
    if(!noiseValid(p,period))return acc;
    uvec2 base[3];base[0]=uvec2(0u,0u);base[1]=base[0];base[2]=base[0];
    for(int i=0;i<NDIM;++i)base[i]=noiseFloor(p.c[i]);
    uvec2 first=uvec2(0xffffffffu,0x7fffffffu),second=first;
    int total=NDIM==2?49:343;
    for(int idx=0;idx<total;++idx){
        int o[3];o[0]=idx%7-3;o[1]=(idx/7)%7-3;o[2]=(idx/49)%7-3;
        uvec2 c[3],h[3];
        for(int i=0;i<3;++i){c[i]=uvec2(0u,0u);h[i]=c[i];}
        for(int i=0;i<NDIM;++i){c[i]=xAdd(base[i],L(o[i]));h[i]=noiseWrap(c[i],period[i]);}
        uvec2 key=noiseHash(h[0],h[1],h[2],seed);
        uvec2 d=uvec2(0u,0u);
        for(int i=0;i<NDIM;++i){
            uint bits=i==0?(key.x&65535u):(i==1?(key.x>>16):(key.y&65535u));
            uvec2 x=xSub(xAdd(lMul(c[i],noiseOneL()),LU(bits)),p.c[i]);
            d=xAdd(d,lMul(x,x));
        }
        if(xLt(d,first)){second=first;first=d;}else if(xLt(d,second))second=d;
    }
    acc.v=first;acc.d[0]=second;acc.ok=true;
    return acc;
}
uvec2 lNegIf(uvec2 v,bool neg){return neg?xNeg(v):v;}
// fractalNoiseSample; options were validated on the CPU.
S fractal(P p,uvec2 seed,ivec4 period,FO o){
    S acc=sZero();
    if(!noiseValid(p,period))return acc;
    uvec2 total=uvec2(0u,0u),weight=noiseOneL(),frequency=uvec2(1u,0u);
    uvec2 lac=LU(o.lac);
    for(uint i=0u;i<o.octaves;++i){
        uvec2 octaveSeed=i!=0u?deriveSeed(seed,uvec2(0x4546424du,0x4e4f4953u),i):seed;
        S s=o.basis==0u?latticeSample(p,octaveSeed,period,0u):
            (o.basis==1u?latticeSample(p,octaveSeed,period,1u):simplexSample(p,octaveSeed));
        if(!s.ok)return sZero();
        if(o.mode!=0u){
            // sign = (v > 0) - (v < 0): zero clears the derivative
            bool neg=xNegative(s.v),zero=xIsZero(s.v);
            s.v=lNegIf(s.v,neg);
            for(int j=0;j<NDIM;++j)s.d[j]=zero?uvec2(0u,0u):lNegIf(s.d[j],neg);
            if(o.mode==3u){
                s.v=xSub(xAdd(s.v,s.v),noiseOneL());
                for(int j=0;j<NDIM;++j)s.d[j]=xAdd(s.d[j],s.d[j]);
            }else if(o.mode==2u){
                if(!xLt(s.v,noiseOneL())){
                    s.v=uvec2(0u,0u);
                    for(int j=0;j<NDIM;++j)s.d[j]=uvec2(0u,0u);
                }else{
                    s.v=xSub(noiseOneL(),s.v);
                    for(int j=0;j<NDIM;++j)s.d[j]=xNeg(s.d[j]);
                }
            }
        }
        acc.v=xAdd(acc.v,lMul(s.v,weight));
        for(int j=0;j<NDIM;++j)acc.d[j]=xAdd(acc.d[j],lMul(lMul(s.d[j],frequency),weight));
        total=xAdd(total,weight);
        if(i+1u==o.octaves)break;
        frequency=lMul(frequency,lac);
        for(int j=0;j<NDIM;++j){
            if(xLt(o.limit,p.c[j])||xLt(p.c[j],xNeg(o.limit)))return sZero();
            p.c[j]=lMul(p.c[j],lac);
            period[j]=period[j]*int(o.lac);
        }
        weight=lDivP2(lMul(weight,LU(o.gain)),16u);
    }
    acc.v=lDiv(acc.v,total);
    for(int j=0;j<NDIM;++j)acc.d[j]=lDiv(acc.d[j],total);
    acc.ok=true;
    return acc;
}
// chainProduct: |a|,|b| <= 2^38, else nullopt (ok = false).
uvec2 chainProduct(uvec2 a,uvec2 b,INOUT(bool) ok){
    uvec2 bound=uvec2(0u,64u),nb=xNeg(uvec2(0u,64u));
    if(xLt(a,nb)||xLt(bound,a)||xLt(b,nb)||xLt(bound,b)){ok=false;return uvec2(0u,0u);}
    uvec2 q=lDivP2(a,16u);
    uvec2 r=xSub(a,lMul(q,noiseOneL()));
    return xAdd(lMul(q,b),lDivP2(lMul(r,b),16u));
}
)S";

// Kernel body: dispatch on the kind.
inline constexpr char kBody[]=R"S(
    uint n=p.info.x;
    if(i>=n)return;
    P pt;
    for(int j=0;j<3;++j)pt.c[j]=j<NDIM?pts[i*3u+uint(j)]:uvec2(0u,0u);
    uvec2 seed=uvec2(p.seed.x,p.seed.y);
    ivec4 period=p.period;
    FO carrier;carrier.octaves=p.carrier.x;carrier.lac=p.carrier.y;carrier.gain=p.carrier.z;
    carrier.basis=p.carrier.w&255u;carrier.mode=p.carrier.w>>8;carrier.limit=p.carrierLimit.xy;
    FO disp;disp.octaves=p.displacement.x;disp.lac=p.displacement.y;disp.gain=p.displacement.z;
    disp.basis=p.displacement.w&255u;disp.mode=p.displacement.w>>8;disp.limit=p.displacementLimit.xy;
    uint kind=p.info.y;
    S r=sZero();
    if(kind==0u)r=latticeSample(pt,seed,period,0u);
    else if(kind==1u)r=latticeSample(pt,seed,period,1u);
    else if(kind==2u)r=simplexSample(pt,seed);
    else if(kind==3u)r=simplexSkewSample(pt,seed,period);
    else if(kind==4u)r=fractal(pt,seed,period,carrier);
    else if(kind==6u)r=cellular(pt,seed,period);
    else if(kind==7u&&NDIM==2){
        S s=fractal(pt,seed,period,carrier);
        r=sZero();
        if(s.ok){r.ok=true;r.d[0]=s.d[1];r.d[1]=xNeg(s.d[0]);}
    }else if(kind==7u||kind==8u){
        // vectorNoiseSample: component k uses deriveSeed(seed, "NOISEVEC", k).
        S a[3];bool ok=true;
        for(int k=0;k<3;++k)a[k]=sZero();
        for(int k=0;k<NDIM&&ok;++k){a[k]=fractal(pt,deriveSeed(seed,uvec2(0x45564543u,0x4e4f4953u),uint(k)),period,carrier);ok=a[k].ok;}
        r=sZero();
        if(ok){
            r.ok=true;
            if(kind==8u){for(int k=0;k<NDIM;++k)r.d[k]=a[k].v;}
            else{
                r.d[0]=xSub(a[2].d[1],a[1].d[2]);
                r.d[1]=xSub(a[0].d[2],a[2].d[0]);
                r.d[2]=xSub(a[1].d[0],a[0].d[1]);
            }
        }
    }else if(kind==5u){
        int strength=p.warp.x;
        if(!noiseValid(pt,period))r=sZero();
        else if(strength==0)r=fractal(pt,seed,period,carrier);
        else{
            uvec2 dseed=deriveSeed(seed,uvec2(0x45574152u,0x4e4f4953u),0u);
            S a[3];bool ok=true;
            for(int k=0;k<3;++k)a[k]=sZero();
            for(int k=0;k<NDIM&&ok;++k){a[k]=fractal(pt,deriveSeed(dseed,uvec2(0x45564543u,0x4e4f4953u),uint(k)),period,disp);ok=a[k].ok;}
            P q=pt;
            uvec2 jac[9];
            for(int k=0;k<9;++k)jac[k]=uvec2(0u,0u);
            for(int k=0;k<NDIM&&ok;++k){
                uvec2 lim=uvec2(8u*65536u,0u);
                if(xLt(a[k].v,xNeg(lim))||xLt(lim,a[k].v)){ok=false;break;}
                q.c[k]=xAdd(q.c[k],lDivP2(lMul(a[k].v,L(strength)),16u));
                for(int j=0;j<NDIM&&ok;++j){
                    uvec2 t=chainProduct(a[k].d[j],L(strength),ok);
                    jac[k*3+j]=xAdd(t,k==j?noiseOneL():uvec2(0u,0u));
                }
            }
            r=sZero();
            if(ok){
                S c=fractal(q,seed,period,carrier);
                if(c.ok){
                    r.v=c.v;r.ok=true;
                    for(int j=0;j<NDIM&&r.ok;++j)
                        for(int k=0;k<NDIM&&r.ok;++k){
                            bool okc=true;
                            uvec2 t=chainProduct(c.d[k],jac[k*3+j],okc);
                            if(!okc){r=sZero();}else r.d[j]=xAdd(r.d[j],t);
                        }
                }
            }
        }
    }
    uint o=i*5u;
    res[o]=uvec2(r.ok?1u:0u,0u);
    res[o+1u]=r.ok?r.v:uvec2(0u,0u);
    for(int j=0;j<3;++j)res[o+2u+uint(j)]=r.ok?r.d[j]:uvec2(0u,0u);
)S";

inline std::string source(bool metal,int dims){
    const std::string decl=std::string("#define NDIM ")+std::to_string(dims)+"\n"+spatial::kGpuFixedFunctions+kGpuInt64Functions+kInt64+kNoise;
    return spatial::gpuKernelSource(metal,{{"uvec2","pts"},{"uvec2","res",false}},
        "uvec4 info; uvec4 seed; ivec4 period; uvec4 carrier; uvec4 carrierLimit; uvec4 displacement; uvec4 displacementLimit; ivec4 warp;",
        decl,kBody);
}
} // namespace gpu_noise_detail

class GpuNoise {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return spatial::gpuKernelSupported(d,2);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        using namespace gpu_noise_detail;
        return set_.initialize(d,{{source(true,2),source(false,2),2},{source(true,3),source(false,3),2}},"GPU integer noise");
    }
    // points: 3 x int64 per point (gpuNoisePackPoints); out: 5 x int64 per point.
    bool dispatch(gfx::Device& d,uint32_t dimensions,gfx::BufferHandle points,gfx::BufferHandle out,const GpuNoiseParams& p){
        const uint32_t n=p.info[0];
        if(!set_.ready(d)||!d.frameSerial()||(dimensions!=2&&dimensions!=3)||!n||n>spatial::kMaxGpuQueryEntries||
           !spatial::gpuBuffersDistinct({points,out}))return false;
        using spatial::gpu_query_detail::bufferFits;
        if(!bufferFits(d,points,size_t(n)*24)||!bufferFits(d,out,size_t(n)*40))return false;
        return set_.encode(d,dimensions==2?0:1,{points,out},&p,sizeof p,n);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::lib::algorithms
