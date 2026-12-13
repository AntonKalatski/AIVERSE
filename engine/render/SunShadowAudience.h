#pragma once
#include <cstdint>

namespace aiverse::render {
// Exact identity, never a lossy hash or a camera pointer. Legacy callers
// use the anonymous unrestricted scope. Explicit scopes are owner-issued.
// A restricted audience needs a distinct complete source certificate;
// merely supplying this identity does NOT grant restricted admission.
struct SunVsmAudience {
    uint64_t audience=0,view=0,policyRevision=0;
    uint32_t layers=UINT32_MAX,viewer=0;
    bool operator==(const SunVsmAudience&)const=default;
    bool valid()const noexcept{
        return (!audience&&!view&&!policyRevision&&!viewer&&layers==UINT32_MAX)||
            (audience&&view&&policyRevision);
    }
    bool unrestricted()const noexcept{
        return valid()&&!viewer&&layers==UINT32_MAX;
    }
    bool sameAudience(const SunVsmAudience& b)const noexcept{
        return valid()&&b.valid()&&audience&&audience==b.audience&&
            policyRevision==b.policyRevision&&layers==b.layers&&viewer==b.viewer;
    }
};
// Future cross-view page borrowing must match the exact owner publication
// and audience, not just camera position or matching world epoch. Feedback
// itself remains per camera. This predicate alone never binds GPU pages.
inline bool sunVsmMayShareCasterPublication(const SunVsmAudience& a,
        const SunVsmAudience& b,uint64_t ownerPublicationA,uint64_t ownerPublicationB,
        uint64_t worldEpochA,uint64_t worldEpochB)noexcept{
    return a.unrestricted()&&b.unrestricted()&&a.sameAudience(b)&&
        ownerPublicationA&&ownerPublicationA==ownerPublicationB&&
        worldEpochA&&worldEpochA==worldEpochB;
}
} // namespace aiverse::render
