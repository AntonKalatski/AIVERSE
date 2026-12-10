#include "engine/spatial/GpuCandidateMaskTypes.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
using namespace aiverse::spatial;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM candidate mask parity failure\n";std::exit(1);}}
int main(int argc,char** argv){
    if(argc==2&&std::string_view(argv[1])=="--glsl"){
        auto s=candidate_mask_detail::markSource(false);
        s.replace(0,s.find('\n'),"#version 310 es\nprecision highp float;\nprecision highp int;");
        std::cout<<s;return 0;
    }
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    size_t cases=0,ordinals=0;
    for(uint32_t n:{1u,2u,63u,64u,65u,1024u,4096u}){
        std::vector<uint32_t> ids(n);
        for(uint32_t i=0;i<n;++i)ids[i]=i;
        for(int frame=0;frame<32;++frame){
            for(uint32_t i=n-1;i>0;--i)std::swap(ids[i],ids[random()%(i+1)]);
            uint32_t produced=random()%(n+1);
            if(frame==0)produced=0;
            if(frame==1)produced=n;
            GpuQueryCounters c{produced,0,0,n};
            auto mask=candidateMaskCpu(n,ids,c);
            check(mask.size()==size_t(n)+1&&mask[0]==0);
            std::vector<bool> expected(n,false);
            for(uint32_t i=0;i<produced;++i)expected[ids[i]]=true;
            for(uint32_t i=0;i<n;++i){
                check(candidateMaskRetains(mask,i)==expected[i]);++ordinals;
            }
            check(candidateMaskRetains(mask,n));
            ++cases;
        }
        auto bad=[&](std::span<const uint32_t> list,GpuQueryCounters c){
            const auto mask=candidateMaskCpu(n,list,c);
            check(mask.size()==size_t(n)+1&&mask[0]!=0);
            for(uint32_t i=0;i<n;++i){check(candidateMaskRetains(mask,i));++ordinals;}
            ++cases;
        };
        bad(ids,{n+1,0,0,n});
        bad(ids,{0,0,1,n});
        bad(ids,{0,1,0,n});
        bad(std::span<const uint32_t>{},{1,0,0,n});
        auto invalid=ids;invalid[0]=n;
        bad(invalid,{1,0,0,n});
        if(n>1){invalid=ids;invalid[1]=invalid[0];bad(invalid,{2,0,0,n});}
    }
    check(candidateMaskCpu(kMaxGpuQueryEntries+1,{},{}).empty());
    check(candidateMaskRetains({},0));
    check(candidateMaskRetains(candidateMaskCpu(0,{},{}),0));
    std::cout<<"SPATIUM candidate mask CPU parity PASS cases="<<cases<<" ordinals="<<ordinals<<"\n";
}
