#pragma once
#include <string>

namespace aiverse::spatial {

// One source fragment for Metal and GLSL. Callers explicitly choose the
// historical depth convention; no change to transforms or output ABI.
// Finite checks are backend-specific; shared plane comparisons are exact.
inline constexpr char kHomogeneousClipShaderBody[]=R"CLIP(
bool spatiumClipOutside(SPATIUM_CLIP_MAT clip,SPATIUM_CLIP_VEC3 lo,
                        SPATIUM_CLIP_VEC3 hi,bool zeroToOne){
    uint mask=63u;
    for(uint c=0u;c<8u;++c){
        SPATIUM_CLIP_VEC3 p=SPATIUM_CLIP_VEC3(
            (c&1u)!=0u?hi.x:lo.x,(c&2u)!=0u?hi.y:lo.y,
            (c&4u)!=0u?hi.z:lo.z);
        SPATIUM_CLIP_VEC4 q=clip*SPATIUM_CLIP_VEC4(p,1.0f);
        if(SPATIUM_CLIP_BAD(q))return false;
        uint flags=0u;
        if(q.x< -q.w)flags|=1u;
        if(q.x>q.w)flags|=2u;
        if(q.y< -q.w)flags|=4u;
        if(q.y>q.w)flags|=8u;
        if(q.z<(zeroToOne?0.0f:-q.w))flags|=16u;
        if(q.z>q.w)flags|=32u;
        mask&=flags;
    }
    return mask!=0u;
}
#undef SPATIUM_CLIP_MAT
#undef SPATIUM_CLIP_VEC3
#undef SPATIUM_CLIP_VEC4
#undef SPATIUM_CLIP_BAD
)CLIP";

inline std::string homogeneousClipShader(bool metal){
    std::string source=metal?R"CLIP(
#define SPATIUM_CLIP_MAT float4x4
#define SPATIUM_CLIP_VEC3 float3
#define SPATIUM_CLIP_VEC4 float4
#define SPATIUM_CLIP_BAD(q) (!all(isfinite(q)))
)CLIP":R"CLIP(
#define SPATIUM_CLIP_MAT mat4
#define SPATIUM_CLIP_VEC3 vec3
#define SPATIUM_CLIP_VEC4 vec4
#define SPATIUM_CLIP_BAD(q) (any(isnan(q))||any(isinf(q)))
)CLIP";
    source+=kHomogeneousClipShaderBody;
    return source;
}

} // namespace aiverse::spatial
