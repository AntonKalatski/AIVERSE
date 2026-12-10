#pragma once

namespace aiverse::spatial {

// Portable GLSL/MSL fragment. The owner defines uvec2 (uint2 on Metal).
// Source ordinals are unique, including invalid-key sentinels. Both runs
// are sorted by (key, ordinal). The caller validates count, width, buffer
// extents and nonaliasing; count <= 4,000,000 keeps all rank math bounded.
// This deliberately does not define centroid quantization, BVH layout,
// scatter, RHI binding, ownership or publication.
inline constexpr char kMortonKeyMergeShader[]=R"MORTON(
uint spreadMorton(uint x){
    x&=1023u;
    x=(x|(x<<16u))&0x030000ffu;
    x=(x|(x<<8u))&0x0300f00fu;
    x=(x|(x<<4u))&0x030c30c3u;
    return (x|(x<<2u))&0x09249249u;
}
bool lessMorton(uvec2 a,uvec2 b){
    return a.x<b.x||(a.x==b.x&&a.y<b.y);
}

// Preprocessor expansion keeps buffer address-space qualifiers in the
// caller, so the same merge works for GLSL SSBOs and Metal device pointers.
// Input/output offsets are absolute element bases (zero for flat buffers).
#define SPATIUM_MORTON_MERGE(INDEX,COUNT,WIDTH,INPUT,OUTPUT,INBASE,OUTBASE) \
{ \
    uint smBase=((INDEX)/(2u*(WIDTH)))*(2u*(WIDTH)); \
    uint smMid=min(smBase+(WIDTH),(COUNT)),smEnd=min(smBase+2u*(WIDTH),(COUNT)); \
    bool smLeft=(INDEX)<smMid; \
    uint smLo=smLeft?smMid:smBase,smHi=smLeft?smEnd:smMid,smOther=smLo; \
    uvec2 smKey=INPUT[(INBASE)+(INDEX)]; \
    while(smLo<smHi){ \
        uint smM=smLo+(smHi-smLo)/2u; \
        if(lessMorton(INPUT[(INBASE)+smM],smKey))smLo=smM+1u;else smHi=smM; \
    } \
    uint smRank=((INDEX)-(smLeft?smBase:smMid))+(smLo-smOther); \
    OUTPUT[(OUTBASE)+smBase+smRank]=smKey; \
}
)MORTON";

} // namespace aiverse::spatial
