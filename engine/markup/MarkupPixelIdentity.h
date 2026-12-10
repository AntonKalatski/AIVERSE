#pragma once
// Portable ownership identity and attachment validation, shared by runtime and authoring.
#include "MarkupFrameKey.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::markup {

// A renderer-owned ID pass assigns dense tokens, not truncated ECS IDs.
// 0 = proven non-ECS pixel, UINT32_MAX = unresolved coverage. The map is
// top-down, unfiltered linear RGBA8, one texel per captured output pixel.
enum class PixelCoverage { Partial, OpaqueOnly, Complete };
// AuthoredScene uses capture-local document tokens, never packed ECS refs.
enum class PixelOwnerDomain { RuntimeEcs, AuthoredScene };
struct PixelOwner {
    std::uint64_t world{}, entity{};
    friend bool operator==(const PixelOwner&,const PixelOwner&)=default;
    friend bool operator<(const PixelOwner& a,const PixelOwner& b) {
        return a.world<b.world || (a.world==b.world && a.entity<b.entity);
    }
};
struct PixelOwnership {
    FrameKey frame;
    PixelCoverage coverage=PixelCoverage::Partial;
    std::vector<PixelOwner> owners; // token N maps to owners[N-1]
    std::vector<std::uint8_t> rgba;
    std::vector<float> depth; // optional native [0,1] device depth, not metres
    // Optional: replayed opaque draw commands per owner token (same frame);
    // empty when the producer did not count them.
    std::vector<std::uint32_t> draws;
    PixelOwnerDomain domain=PixelOwnerDomain::RuntimeEcs;
    static constexpr std::size_t MaxPixels=8388608,MaxOwners=65535;
};
inline std::uint32_t pixelToken(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|
           (std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);
}
inline std::array<std::uint8_t,4> encodePixelToken(std::uint32_t id) noexcept {
    return {std::uint8_t(id),std::uint8_t(id>>8),std::uint8_t(id>>16),std::uint8_t(id>>24)};
}
inline bool validPixelOwnership(const PixelOwnership& m,FrameKey frame,
                                PixelOwnerDomain expected=PixelOwnerDomain::RuntimeEcs) noexcept {
    const auto n=std::size_t(frame.width)*frame.height;
    if(expected!=PixelOwnerDomain::RuntimeEcs&&expected!=PixelOwnerDomain::AuthoredScene)return false;
    if(!frame.valid() || m.frame!=frame || m.domain!=expected || n>PixelOwnership::MaxPixels ||
       m.rgba.size()!=n*4 || (!m.depth.empty() && m.depth.size()!=n) ||
       m.owners.size()>PixelOwnership::MaxOwners) return false;
    switch(m.coverage) {
    case PixelCoverage::Partial:case PixelCoverage::OpaqueOnly:case PixelCoverage::Complete:break;
    default:return false;
    }
    for(const auto& owner:m.owners)
        if(!owner.world || std::uint32_t(owner.entity)==UINT32_MAX ||
           (expected==PixelOwnerDomain::AuthoredScene&&(owner.world!=frame.epoch||!owner.entity||owner.entity>UINT32_MAX-1))) return false;
    return true;
}
} // namespace aiverse::markup
