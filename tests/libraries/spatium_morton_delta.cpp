#include "engine/spatial/MortonSnapshotDelta.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::spatial;
static void check(bool ok) { if (!ok) std::abort(); }
int main() {
    std::vector<MortonOrdinalIdentity> ids;
    std::vector<GpuBounds> bounds;
    for (uint32_t i=0;i<16;++i) {
        ids.push_back({i+1,0});
        GpuBounds b{};
        b.lo={float(i),0,0,0}; b.hi={float(i)+0.5f,1,1,0};
        bounds.push_back(b);
    }
    MortonDeltaState old;
    MortonDeltaProposal p;
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(chooseMortonSnapshotRoute(false,old.stamp,p.update)==MortonSnapshotRoute::Rebuild);
    old=p.next;
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(chooseMortonSnapshotRoute(true,old.stamp,p.update)==MortonSnapshotRoute::Reuse);
    bounds[3].lo[0]+=0.125f;
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(p.dirtyOrdinals==std::vector<uint32_t>{3});
    check(sameMortonBounds(old.domain,p.next.domain));
    check(chooseMortonSnapshotRoute(true,old.stamp,p.update)==MortonSnapshotRoute::DirtyRefit);
    old=p.next;
    for (size_t i=0;i<3;++i) bounds[i].hi[1]+=0.125f;
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(p.dirtyOrdinals.size()==3);
    check(chooseMortonSnapshotRoute(true,old.stamp,p.update)==MortonSnapshotRoute::FullRefit);
    old=p.next;
    bounds[0].lo[0]=-100.f;
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(chooseMortonSnapshotRoute(true,old.stamp,p.update)==MortonSnapshotRoute::Rebuild);
    old=p.next;
    std::swap(ids[0],ids[1]);
    check(proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(p.update.forceRebuild);
    check(proposeMortonDelta(old,1,2,1,ids,bounds,p));
    check(p.update.forceRebuild);
    check(proposeMortonDelta(old,1,1,2,ids,bounds,p));
    check(p.update.forceRebuild);
    const auto prior=p.update.stamp;
    ids[0]=ids[1];
    check(!proposeMortonDelta(old,1,1,1,ids,bounds,p));
    check(p.update.stamp.storage==prior.storage && p.update.stamp.geometry==prior.geometry);
    std::cout << "SPATIUM Morton delta PASS\n";
}
