#include "engine/spatial/GpuMortonMaintenanceTypes.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::spatial;
static void check(bool ok){
    if(!ok){std::cerr<<"SPATIUM Morton maintenance parity failure\n";std::exit(1);}
}
static void compare(const GpuWidePacket& a,const GpuWidePacket& b){
    check(a.roots==b.roots&&a.nodes.size()==b.nodes.size()&&a.entries.size()==b.entries.size());
    for(size_t i=0;i<a.nodes.size();++i){
        check(a.nodes[i].info==b.nodes[i].info);
        if(!a.nodes[i].info[3])for(size_t k=0;k<3;++k)
            check(a.nodes[i].bounds.lo[k]==b.nodes[i].bounds.lo[k]&&a.nodes[i].bounds.hi[k]==b.nodes[i].bounds.hi[k]);
    }
    for(size_t i=0;i<a.entries.size();++i){
        check(a.entries[i].info==b.entries[i].info);
        for(size_t k=0;k<3;++k){
            const auto eq=[](float x,float y){return x==y||(std::isnan(x)&&std::isnan(y));};
            check(eq(a.entries[i].bounds.lo[k],b.entries[i].bounds.lo[k])&&
                  eq(a.entries[i].bounds.hi[k],b.entries[i].bounds.hi[k]));
        }
    }
}
int main(){
    const GpuBounds domain{{-1024,-1024,-1024,0},{1024,1024,1024,0}};
    size_t cases=0,queries=0;
    for(uint32_t n:{1u,8u,9u,64u,65u,72u,73u,511u,512u,513u,1025u,4097u}){
        std::vector<GpuBounds> rows(n);
        for(uint32_t i=0;i<n;++i){
            float x=float(int(i%17)-8)*128.f,y=float((i/17)%11)*32.f;
            rows[i]={{x,y,-1,0},{x+2,y+2,1,0}};
        }
        auto keys=sortMortonCpu(rows,domain);
        auto inverse=mortonInverseCpu(keys);
        auto packet=buildMortonBvhCpu(rows,keys);
        const auto plan=planMortonBvh(n);
        for(uint32_t leaf=0;leaf<plan.leaves;++leaf){
            auto at=mortonLeafNode(plan,leaf);
            check(packet.nodes.at(at).info[0]==leaf*8&&packet.nodes[at].info[1]>0);
        }
        const auto before=packet;
        rows[0]={{900,900,900,0},{901,901,901,0}};
        const uint32_t first[]={0};
        const auto stats=refitMortonDirtyCpu(packet,rows,inverse,first);
        check(stats.leaves==1&&stats.roots==1&&stats.parents<=1&&!stats.fullFallback);
        compare(packet,buildMortonBvhCpu(rows,keys));
        size_t changed=0;
        for(size_t i=0;i<packet.nodes.size();++i)
            changed+=packet.nodes[i].info!=before.nodes[i].info||
                     packet.nodes[i].bounds.lo!=before.nodes[i].bounds.lo||
                     packet.nodes[i].bounds.hi!=before.nodes[i].bounds.hi;
        check(changed<=3);
        auto noOp=refitMortonDirtyCpu(packet,rows,inverse,{});
        check(!noOp.leaves&&!noOp.roots);
        if(n>=2){
            rows.back().lo[0]=std::numeric_limits<float>::quiet_NaN();
            const uint32_t duplicate[]={n-1,n-1};
            auto duplicateStats=refitMortonDirtyCpu(packet,rows,inverse,duplicate);
            check(duplicateStats.leaves==1&&duplicateStats.roots==1);
            compare(packet,buildMortonBvhCpu(rows,keys));
        }
        rows.back()={{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}};
        const uint32_t invalid[]={UINT32_MAX};
        auto fallback=refitMortonDirtyCpu(packet,rows,inverse,invalid);
        check(fallback.fullFallback&&fallback.leaves==plan.leaves&&fallback.roots==plan.roots);
        compare(packet,buildMortonBvhCpu(rows,keys));
        auto packed=quantizeTrustedWidePacket(packet);
        check(packed.nodes.size()==packet.nodes.size());
        for(int x=-1024;x<=1024;x+=128){
            GpuQueryParams p{};
            p.info[0]=n;
            p.box={{float(x),-50,-50,0},{float(x+90),300,50,0}};
            p.planes={{{1,0,0,float(-x)},{-1,0,0,float(x+90)},{0,1,0,50},
                       {0,-1,0,300},{0,0,1,50},{0,0,-1,50}}};
            for(auto mode:{QueryMode::Aabb,QueryMode::Frustum}){
                p.info[1]=uint32_t(mode);p.info[2]=mode==QueryMode::Frustum?6u:0u;
                std::vector<uint32_t> expected,actual;
                for(uint32_t i=0;i<n;++i)if(gpuQueryVisible(rows[i],p))expected.push_back(i);
                queryQuantizedBvhCpu(packed,p,actual);
                check(actual==expected);++queries;
            }
        }
        ++cases;
    }
    std::cout<<"SPATIUM Morton maintenance CPU parity PASS cases="<<cases<<" queries="<<queries<<"\n";
}
