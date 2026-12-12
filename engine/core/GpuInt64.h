// Signed 64-bit integer helpers for GPU compute kernels (GLSL / MSL from one body), on uvec2 (lo, hi) with
// 32-bit operations only, so the same text runs on Vulkan, GLES 3.1 and Metal without 64-bit shader types.
// Emit after spatial::kGpuFixedFunctions (engine/spatial/GpuFixedPoint.h): these use xAdd, xNegative, mul32
// and xDivMod from it. Every function matches the C++ int64_t operation it names bit for bit:
//   L(int)            sign-extend          lMul      a * b (low 64 bits, wraps like uint64)
//   lAsr(a, k)        a >> k (arithmetic)  lShr      uint64 a >> k
//   lDivP2(a, k)      a / 2^k (truncates)  lDiv/lMod a / b, a % b (truncate toward zero, C++)
// Users: lib Noise.h twin (libraries/.../GpuNoise.h), map generator noise twin (engine/game/gen/GpuGenNoise.h).
#pragma once

namespace aiverse {

inline constexpr char kGpuInt64Functions[] = R"S(
uvec2 L(int v){return uvec2(uint(v),v<0?0xffffffffu:0u);}
uvec2 LU(uint v){return uvec2(v,0u);}
// Low 64 bits of a * b. The cross terms go through mul32 (16-bit partial products) instead of a native 32-bit
// multiply: Adreno (Galaxy A05s, Vulkan) returned a wrong high word for q.y + a.x*b.y + a.y*b.x with a
// negative operand (noise simplex scale, gen noise gradient3). A sign/magnitude form fixed those but broke
// fractal noise on the same device, so this keeps the original branch-free shape.
uvec2 lMul(uvec2 a,uvec2 b){uvec2 q=mul32(a.x,b.x);return uvec2(q.x,q.y+mul32(a.x,b.y).x+mul32(a.y,b.x).x);}
uvec2 lXor(uvec2 a,uvec2 b){return uvec2(a.x^b.x,a.y^b.y);}
bool lEq(uvec2 a,uvec2 b){return a.x==b.x&&a.y==b.y;}
uvec2 lShr(uvec2 a,uint k){
    if(k==0u)return a;
    if(k>=32u)return uvec2(a.y>>(k-32u),0u);
    return uvec2((a.x>>k)|(a.y<<(32u-k)),a.y>>k);
}
uvec2 lAsr(uvec2 a,uint k){
    if(k==0u)return a;
    uint s=xNegative(a)?0xffffffffu:0u;
    if(k>=32u){uint m=k-32u;return uvec2(m==0u?a.y:((a.y>>m)|(s<<(32u-m))),s);}
    return uvec2((a.x>>k)|(a.y<<(32u-k)),(a.y>>k)|(s<<(32u-k)));
}
uvec2 lMask(uint k){return k>=32u?uvec2(0xffffffffu,(1u<<(k-32u))-1u):uvec2((1u<<k)-1u,0u);}
// C++ a / 2^k (truncation toward zero), 0 < k <= 32.
uvec2 lDivP2(uvec2 a,uint k){if(xNegative(a))a=xAdd(a,lMask(k));return lAsr(a,k);}
uvec2 lDiv(uvec2 a,uvec2 b){uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);xDivMod(a,b,q,r);return q;}
uvec2 lMod(uvec2 a,uvec2 b){uvec2 q=uvec2(0u,0u),r=uvec2(0u,0u);xDivMod(a,b,q,r);return r;}
)S";

} // namespace aiverse
