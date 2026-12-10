#pragma once
#include "GpuQueryTypes.h"
#include "MortonSnapshotPolicy.h"
#include <algorithm>
#include <limits>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Stable identity of an original ordinal, not a sorted Morton index.
struct MortonOrdinalIdentity {
    uint64_t token=0, primitive=0;
    bool operator==(const MortonOrdinalIdentity&) const = default;
};

// One state per acceleration storage slot. Only publish a proposed state
// after the corresponding maintenance encoding succeeds. Invalidate it on
// GPU failure, external overwrite, or device/owner recovery.
struct MortonDeltaState {
    MortonSnapshotStamp stamp{};
    uint64_t sourceEpoch=0;
    GpuBounds domain{};
    std::vector<MortonOrdinalIdentity> identities;
    std::vector<GpuBounds> bounds;
};
struct MortonDeltaProposal {
    MortonDeltaState next;
    MortonSnapshotUpdate update{};
    std::vector<uint32_t> dirtyOrdinals;
};

inline bool mortonDomainContains(const GpuBounds& domain,const GpuBounds& b) {
    if (!validGpuBounds(domain)||!validGpuBounds(b)) return false;
    for (size_t a=0;a<3;++a)
        if (b.lo[a]<domain.lo[a]||b.hi[a]>domain.hi[a]) return false;
    return true;
}
inline bool sameMortonBounds(const GpuBounds& a,const GpuBounds& b) {
    return a.lo==b.lo && a.hi==b.hi;
}

// Pad the initial domain by 25% of each axis extent, at least one world
// unit. Retain it until an object escapes. This is a quality heuristic,
// not a visibility constraint or a measured performance threshold.
inline GpuBounds paddedMortonDomain(GpuBounds b) {
    for (size_t a=0;a<3;++a) {
        const double pad=std::max(1.0,(double(b.hi[a])-b.lo[a])*0.25);
        const double limit=kGpuCoordinateLimit;
        b.lo[a]=std::max(-kGpuCoordinateLimit,std::nextafter(
            float(std::max(-limit,double(b.lo[a])-pad)),
            -std::numeric_limits<float>::infinity()));
        b.hi[a]=std::min(kGpuCoordinateLimit,std::nextafter(
            float(std::min(limit,double(b.hi[a])+pad)),
            std::numeric_limits<float>::infinity()));
    }
    b.lo[3]=b.hi[3]=0.f;
    return b;
}

// Pure proposal: old is the last accepted snapshot of THIS storage slot,
// not the previous displayed frame. sourceEpoch must advance on source
// replacement, coordinate-frame changes or recycled owner identity.
// Scene/storage epochs are externally owned, never inferred from handles.
inline bool proposeMortonDelta(const MortonDeltaState& old,
    uint64_t scene,uint64_t storage,uint64_t sourceEpoch,
    std::span<const MortonOrdinalIdentity> identities,
    std::span<const GpuBounds> bounds,MortonDeltaProposal& out) {
    if (!scene||!storage||!sourceEpoch||bounds.empty()||bounds.size()>4096||
        bounds.size()!=identities.size()) return false;
    std::set<uint64_t> tokens;
    GpuBounds tight=bounds.front();
    for (size_t i=0;i<bounds.size();++i) {
        if (!identities[i].token||!tokens.insert(identities[i].token).second||
            !validGpuBounds(bounds[i])||bounds[i].lo[3]!=0.f||bounds[i].hi[3]!=0.f)
            return false;
        for (size_t a=0;a<3;++a) {
            tight.lo[a]=std::min(tight.lo[a],bounds[i].lo[a]);
            tight.hi[a]=std::max(tight.hi[a],bounds[i].hi[a]);
        }
    }
    const bool warm=old.stamp.valid()&&old.stamp.scene==scene&&
        old.stamp.storage==storage;
    const bool sameSource=warm&&old.sourceEpoch==sourceEpoch;
    bool sameTopology=sameSource&&old.stamp.count==bounds.size()&&
        old.identities.size()==identities.size()&&old.bounds.size()==bounds.size()&&
        std::equal(identities.begin(),identities.end(),old.identities.begin());
    if (sameTopology&&!mortonDomainContains(old.domain,tight)) sameTopology=false;
    MortonDeltaProposal p;
    p.next.sourceEpoch=sourceEpoch;
    p.next.identities.assign(identities.begin(),identities.end());
    p.next.bounds.assign(bounds.begin(),bounds.end());
    p.next.domain=sameTopology?old.domain:paddedMortonDomain(tight);
    if (!mortonDomainContains(p.next.domain,tight)) return false;
    if (sameTopology) {
        for (size_t i=0;i<bounds.size();++i)
            if (!sameMortonBounds(old.bounds[i],bounds[i])) p.dirtyOrdinals.push_back(uint32_t(i));
    }
    auto& s=p.next.stamp;
    s.scene=scene;s.storage=storage;s.count=uint32_t(bounds.size());
    if (!warm) { s.topology=1;s.geometry=1; }
    else {
        const bool changed=!sameTopology||!p.dirtyOrdinals.empty();
        if ((!sameTopology&&old.stamp.topology==UINT64_MAX)||
            (changed&&old.stamp.geometry==UINT64_MAX)) return false;
        s.topology=old.stamp.topology+uint64_t(!sameTopology);
        s.geometry=old.stamp.geometry+uint64_t(changed);
        s.previousGeometry=changed?old.stamp.geometry:old.stamp.previousGeometry;
    }
    p.update.stamp=s;
    p.update.completeDirty=sameTopology;
    p.update.dirtyCount=uint32_t(p.dirtyOrdinals.size());
    p.update.forceRebuild=!sameTopology;
    out=std::move(p);
    return true;
}

} // namespace aiverse::spatial
