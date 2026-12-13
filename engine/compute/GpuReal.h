#pragma once
// Shader scalar for GPU twins of code written over `Real` (engine/core/Fixed.h): one kernel body for both numeric
// modes. A twin writes its body with the type `RT` and the r* helpers below; gpuRealFunctions(deterministic)
// supplies them for the mode:
//   deterministic  RT is a Q47.16 Fixed raw value as uvec2 (engine/compute/GpuFixedPoint.h): rAdd/rMul/rDiv/rSqrt
//                  follow Fixed's integer operations, so results match the CPU bit for bit;
//   float          RT is float; the CPU reference runs in double, so the twin is checked by a stated tolerance.
// Buffers hold reals as uint words: RT_WORDS words per value (2 or 1). Kernel bodies use the macros
//   LDR(buf, k) / STR(buf, k, v)   load / store real number k of a uint buffer,
//   CR(k)                          real number k of the uniform word array `p.c` (uvec4 c[N] in Params),
// and the helpers rZero(), rOne(), rInt(int), rAdd, rSub, rMul, rDiv, rNeg, rAbs, rSqrt, rLt, rFloorInt.
// R3 is a 3-vector of reals with mk3 / r3Add / r3Sub / r3Scale / r3Dot (BasicVec3 operation order).
// Host side: gpuRealWords(value) packs a Fixed or FloatReal into those words.
#include "engine/core/Fixed.h"
#include "engine/compute/GpuFixedPoint.h"
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace aiverse::compute {

namespace gpu_real_detail {
inline constexpr char kDeterministic[] = R"S(
#define RT uvec2
#define RT_WORDS 2u
#define LDR(buf,k) uvec2(buf[(k)*2u],buf[(k)*2u+1u])
#define STR(buf,k,v) {uvec2 st_=(v);buf[(k)*2u]=st_.x;buf[(k)*2u+1u]=st_.y;}
#define CR(k) uvec2(p.c[((k)*2u)/4u][((k)*2u)%4u],p.c[((k)*2u+1u)/4u][((k)*2u+1u)%4u])
uvec2 rZero(){return uvec2(0u,0u);}
uvec2 rOne(){return uvec2(65536u,0u);}
uvec2 rInt(int v){return uvec2(uint(v)<<16,uint(v>>16));}
uvec2 rAdd(uvec2 a,uvec2 b){return xAdd(a,b);}
uvec2 rSub(uvec2 a,uvec2 b){return xSub(a,b);}
uvec2 rMul(uvec2 a,uvec2 b){return xMul(a,b);}
uvec2 rDiv(uvec2 a,uvec2 b){return xDiv(a,b);}
uvec2 rNeg(uvec2 a){return xNeg(a);}
uvec2 rAbs(uvec2 a){return xAbs(a);}
uvec2 rSqrt(uvec2 a){return xSqrt(a);}
bool rLt(uvec2 a,uvec2 b){return xLt(a,b);}
int rFloorInt(uvec2 a){return int((a.x>>16)|(a.y<<16));}
)S";
inline constexpr char kFloat[] = R"S(
#define RT float
#define RT_WORDS 1u
#define LDR(buf,k) uintBitsToFloat(buf[k])
#define STR(buf,k,v) {buf[k]=floatBitsToUint(v);}
#define CR(k) uintBitsToFloat(p.c[(k)/4u][(k)%4u])
float rZero(){return 0.0;}
float rOne(){return 1.0;}
float rInt(int v){return float(v);}
float rAdd(float a,float b){return a+b;}
float rSub(float a,float b){return a-b;}
float rMul(float a,float b){return a*b;}
float rDiv(float a,float b){if(b==0.0)return a>=0.0?3.402823e38:-3.402823e38;return a/b;}
float rNeg(float a){return -a;}
float rAbs(float a){return a<0.0?-a:a;}
float rSqrt(float a){return a<=0.0?0.0:sqrt(a);}
bool rLt(float a,float b){return a<b;}
int rFloorInt(float a){return int(floor(a));}
)S";
inline constexpr char kVec3[] = R"S(
struct R3 { RT x; RT y; RT z; };
R3 mk3(RT a,RT b,RT c){R3 r;r.x=a;r.y=b;r.z=c;return r;}
R3 r3Add(R3 a,R3 b){return mk3(rAdd(a.x,b.x),rAdd(a.y,b.y),rAdd(a.z,b.z));}
R3 r3Sub(R3 a,R3 b){return mk3(rSub(a.x,b.x),rSub(a.y,b.y),rSub(a.z,b.z));}
R3 r3Scale(R3 a,RT s){return mk3(rMul(a.x,s),rMul(a.y,s),rMul(a.z,s));}
RT r3Dot(R3 a,R3 b){return rAdd(rAdd(rMul(a.x,b.x),rMul(a.y,b.y)),rMul(a.z,b.z));}
#define LD3(buf,i) mk3(LDR(buf,(i)*3u),LDR(buf,(i)*3u+1u),LDR(buf,(i)*3u+2u))
#define ST3(buf,i,v) {R3 s3_=(v);STR(buf,(i)*3u,s3_.x);STR(buf,(i)*3u+1u,s3_.y);STR(buf,(i)*3u+2u,s3_.z);}
)S";
} // namespace gpu_real_detail

// Declarations for gpuKernelSource: the Fixed helpers (deterministic only), the r* scalar and R3.
inline std::string gpuRealFunctions(bool deterministic) {
    std::string s;
    if (deterministic) s += spatial::kGpuFixedFunctions;
    s += deterministic ? gpu_real_detail::kDeterministic : gpu_real_detail::kFloat;
    s += gpu_real_detail::kVec3;
    return s;
}

// Words of one real in the twin's buffers for the scalar's mode.
inline void gpuRealAppend(std::vector<uint32_t>& out, Fixed v) {
    const uint64_t b = v.bits();
    out.push_back(uint32_t(b));
    out.push_back(uint32_t(b >> 32));
}
inline void gpuRealAppend(std::vector<uint32_t>& out, FloatReal v) {
    const float f = float(v.toDouble());
    uint32_t w;
    std::memcpy(&w, &f, 4);
    out.push_back(w);
}
template <class S> inline constexpr uint32_t kGpuRealWords = 2;
template <> inline constexpr uint32_t kGpuRealWords<FloatReal> = 1;
template <class S> inline constexpr bool kGpuRealDeterministic = true;
template <> inline constexpr bool kGpuRealDeterministic<FloatReal> = false;

// Reads real number k back from twin words.
inline Fixed gpuRealRead(const uint32_t* words, size_t k, Fixed) {
    const uint64_t b = uint64_t(words[k * 2]) | (uint64_t(words[k * 2 + 1]) << 32);
    return std::bit_cast<Fixed>(b);
}
inline FloatReal gpuRealRead(const uint32_t* words, size_t k, FloatReal) {
    float f;
    std::memcpy(&f, words + k, 4);
    return FloatReal::fromDouble(double(f));
}

} // namespace aiverse::compute
