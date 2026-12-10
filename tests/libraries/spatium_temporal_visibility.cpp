#include "engine/spatial/TemporalVisibilityTypes.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse::spatial;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM temporal parity failure\n";std::exit(1);}}
int main(){
    size_t queries=0;
    for(uint32_t n:{0u,1u,65u,1025u,8193u}){
        std::vector<GpuBounds> rows(n);
        std::vector<uint32_t> versions(n,1);
        for(uint32_t i=0;i<n;++i){
            float x=float(int(i%101)-50);
            rows[i]={{x,-1,-1,0},{x+1,1,1,0}};
        }
        TemporalVisibilityCpu cache;
        TemporalVisibilityStamp stamp{{1,2,3,4,5,6,7},1,0};
        GpuQueryParams p{};
        p.info[0]=n;p.box={{-5,-2,-2,0},{5,2,2,0}};
        auto verify=[&](TemporalVisibilityRoute route,uint32_t tested){
            const auto stats=cache.update(rows,versions,stamp,p);
            std::vector<uint32_t> expected;
            uint32_t invalid=0;
            for(uint32_t i=0;i<n;++i){
                if(!validGpuBounds(rows[i]))++invalid;
                if(gpuQueryVisible(rows[i],p))expected.push_back(i);
            }
            check(cache.valid()&&cache.visible()==expected&&stats.route==route&&
                  stats.tested==tested&&stats.visible==expected.size()&&stats.invalid==invalid);
            ++queries;
        };
        verify(TemporalVisibilityRoute::Full,n);
        verify(TemporalVisibilityRoute::Reuse,0);
        // Padding and unused planes must not invalidate an identical AABB.
        p.box.lo[3]=std::numeric_limits<float>::quiet_NaN();p.planes[0][0]=42;
        verify(TemporalVisibilityRoute::Reuse,0);
        for(uint32_t frame=0;frame<32;++frame){
            stamp.previousRevision=stamp.revision++;
            uint32_t changed=0;
            if(n){
                uint32_t id=(frame*13)%n;
                rows[id]={{float(frame),0,0,0},{float(frame)+1,1,1,0}};
                if(frame%5==0)rows[id].lo[0]=std::numeric_limits<float>::quiet_NaN();
                ++versions[id];changed=1;
            }
            verify(TemporalVisibilityRoute::Refresh,changed);
        }
        p.box.lo[0]=-2;
        verify(TemporalVisibilityRoute::Full,n);
        p.info[1]=uint32_t(QueryMode::Frustum);p.info[2]=6;
        p.planes={{{1,0,0,2},{-1,0,0,5},{0,1,0,2},
                   {0,-1,0,2},{0,0,1,2},{0,0,-1,2}}};
        verify(TemporalVisibilityRoute::Full,n);
        p.planes[0][3]=3;
        verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.view;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.world;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.pass;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.topology;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.originEpoch;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.policyEpoch;verify(TemporalVisibilityRoute::Full,n);
        ++stamp.key.versionEpoch;std::fill(versions.begin(),versions.end(),1);
        verify(TemporalVisibilityRoute::Full,n);
        stamp.revision+=3;stamp.previousRevision=stamp.revision-1;
        verify(TemporalVisibilityRoute::Full,n);
        stamp.revision=1;stamp.previousRevision=0;
        verify(TemporalVisibilityRoute::Full,n);
        cache.invalidate();check(!cache.valid());
        verify(TemporalVisibilityRoute::Full,n);
        auto bad=stamp;bad.key.world=0;
        bool rejected=false;
        try{cache.update(rows,versions,bad,p);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected);
        verify(TemporalVisibilityRoute::Reuse,0);
    }
    std::cout<<"SPATIUM temporal CPU parity PASS queries="<<queries<<"\n";
}
