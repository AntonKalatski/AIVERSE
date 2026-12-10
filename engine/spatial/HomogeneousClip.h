#pragma once
#include <cmath>
#include <cstdint>

namespace aiverse::spatial {

enum class ClipDepth { MinusOneToOne, ZeroToOne };

// Corner returns the existing caller's transformed homogeneous float4.
// Preserve its matrix arithmetic, strict comparisons and fail-open policy.
// Do not divide by W or return early on an empty intersection mask: invalid
// corners must never become grounds for rejection.
template<class Corner>
bool homogeneousBoxOutside(Corner&& corner,ClipDepth depth){
    uint32_t mask=63u;
    for(unsigned c=0;c<8;++c){
        const auto q=corner(c);
        if(!std::isfinite(q.x)||!std::isfinite(q.y)||
           !std::isfinite(q.z)||!std::isfinite(q.w))return false;
        uint32_t flags=0;
        if(q.x< -q.w)flags|=1u;
        if(q.x>q.w)flags|=2u;
        if(q.y< -q.w)flags|=4u;
        if(q.y>q.w)flags|=8u;
        if(q.z<(depth==ClipDepth::ZeroToOne?0.f:-q.w))flags|=16u;
        if(q.z>q.w)flags|=32u;
        mask&=flags;
    }
    return mask!=0;
}

} // namespace aiverse::spatial
