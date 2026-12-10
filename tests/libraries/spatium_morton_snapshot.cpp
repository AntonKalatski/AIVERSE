#include "engine/spatial/MortonSnapshotPolicy.h"
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace aiverse::spatial;
using R=MortonSnapshotRoute;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM snapshot policy failure\n";std::exit(1);}}
int main(){
    size_t cases=0;
    auto verify=[&](bool warm,const MortonSnapshotStamp& old,const MortonSnapshotUpdate& next,R expected){
        check(chooseMortonSnapshotRoute(warm,old,next)==expected);++cases;
    };
    for(uint32_t n:{1u,7u,8u,65u,1024u,4096u}){
        MortonSnapshotStamp old{1,2,3,10,9,n};
        MortonSnapshotUpdate next{old,0,false,false};
        verify(false,old,next,R::Rebuild);
        verify(true,old,next,R::Reuse);
        next.dirtyCount=1;verify(true,old,next,R::Refused);
        next.stamp.previousGeometry=10;next.stamp.geometry=11;
        verify(true,old,next,R::FullRefit);
        next.completeDirty=true;
        for(uint32_t dirty=0;dirty<=n;++dirty){
            next.dirtyCount=dirty;
            verify(true,old,next,dirty==0?R::Reuse:dirty<=n/8?R::DirtyRefit:R::FullRefit);
        }
        next.dirtyCount=n+1;verify(true,old,next,R::Refused);
        next.dirtyCount=0;next.stamp.previousGeometry=11;next.stamp.geometry=12;
        verify(true,old,next,R::FullRefit);
        next.stamp.previousGeometry=1;next.stamp.geometry=2;
        verify(true,old,next,R::Rebuild);
        next.stamp=old;
        next.forceRebuild=true;verify(true,old,next,R::Rebuild);next.forceRebuild=false;
        ++next.stamp.scene;verify(true,old,next,R::Rebuild);next.stamp=old;
        ++next.stamp.storage;verify(true,old,next,R::Rebuild);next.stamp=old;
        ++next.stamp.topology;verify(true,old,next,R::Rebuild);next.stamp=old;
        ++next.stamp.count;verify(true,old,next,R::Rebuild);next.stamp=old;
        next.stamp.geometry=0;verify(true,old,next,R::Refused);next.stamp=old;
        next.stamp.storage=0;verify(true,old,next,R::Refused);next.stamp=old;
        next.stamp.previousGeometry=next.stamp.geometry;verify(true,old,next,R::Refused);
    }
    constexpr auto max=std::numeric_limits<uint64_t>::max();
    check(mortonSnapshotFenceReady(0,0));
    check(!mortonSnapshotFenceReady(1,0));
    check(!mortonSnapshotFenceReady(100,99));
    check(mortonSnapshotFenceReady(100,100));
    check(mortonSnapshotFenceReady(100,101));
    check(!mortonSnapshotFenceReady(max,max-1));
    check(mortonSnapshotFenceReady(max,max));
    std::cout<<"SPATIUM Morton snapshot policy PASS cases="<<cases<<" fenceChecks=7\n";
}
