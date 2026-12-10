#pragma once
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace aiverse::physics {
// Immutable asset identity/revision and scene-local Y-up translation, in metres.
struct StaticBoxAssetRef {
    std::uint64_t assetId=0, revision=0;
    std::array<double,3> translationM{};
    bool operator==(const StaticBoxAssetRef&) const = default;
};
inline bool validStaticBoxRef(const StaticBoxAssetRef& ref) {
    if(!ref.assetId||!ref.revision)return false;
    for(double x:ref.translationM)if(!std::isfinite(x)||std::abs(x)>100000)return false;
    return true;
}
// v1: five little-endian uint64 fields via the host Archive. Canonical zero,
// exact finite IEEE-754 binary64, no pointer, token or body handle fields.
// A read is transactional for the individual reference.
template<class ArchiveT>
void transferStaticBoxRef(ArchiveT& a,StaticBoxAssetRef& ref) {
    static_assert(sizeof(double)==8 && std::numeric_limits<double>::is_iec559);
    if(!a.ok())return;
    if(a.writing()&&!validStaticBoxRef(ref)){a.fail();return;}
    auto next=a.writing()?ref:StaticBoxAssetRef{};
    a(next.assetId);a(next.revision);
    for(double& x:next.translationM) {
        std::uint64_t bits=a.writing()?std::bit_cast<std::uint64_t>(x==0?0.0:x):0;
        a(bits);
        if(!a.writing()) {
            if(bits==0x8000000000000000ull){a.fail();return;} // noncanonical negative zero
            x=std::bit_cast<double>(bits);
        }
    }
    if(!a.ok()||!validStaticBoxRef(next)){a.fail();return;}
    if(!a.writing())ref=next;
}
} // namespace aiverse::physics
