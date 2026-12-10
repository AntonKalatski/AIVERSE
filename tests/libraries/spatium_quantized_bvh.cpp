#include "engine/spatial/GpuQuantizedBvhTypes.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace aiverse::spatial;
static void check(bool ok) {
    if(!ok){std::cerr<<"SPATIUM quantized BVH parity failure\n";std::exit(1);}
}
static void verify(const std::vector<GpuBounds>& rows,GpuGridConfig config) {
    for(uint32_t width:{4u,8u}){
        auto wide=buildGpuWideBvh(rows,width,config);
        auto packed=buildGpuQuantizedBvh(rows,width,config);
        check(wide.nodes.size()==packed.nodes.size()&&wide.roots==packed.roots);
        check(packed.entries.size()==rows.size());
        for(uint32_t r=0;r<packed.roots;++r){
            const auto info=quantizedRootInfo(packed.nodes[r]);
            const auto frame=quantizedRootBounds(packed.nodes[r]);
            check(info==wide.nodes[r].info);
            for(uint32_t i=info[0];i<info[2];++i){
                const auto n=decodeQuantizedNode(packed.nodes[i],frame);
                const auto& original=wide.nodes[i];
                for(size_t k=0;k<3;++k)check(n.info[k]==original.info[k]);
                if(original.info[3])check(n.info[3]==1);
                if(!n.info[3])for(size_t k=0;k<3;++k)
                    check(n.bounds.lo[k]<=original.bounds.lo[k]&&n.bounds.hi[k]>=original.bounds.hi[k]);
            }
        }
        size_t minTested=rows.size();
        for(int q=-32;q<=32;++q){
            const float x=float(q)*128.f;
            GpuQueryParams p{};
            p.info[0]=uint32_t(rows.size());
            p.box={{x,-1,-50,0},{x+60,250,50,0}};
            p.planes={{{1,0,0,-x},{-1,0,0,x+60},{0,1,0,1},
                       {0,-1,0,250},{0,0,1,50},{0,0,-1,50}}};
            for(auto mode:{QueryMode::Aabb,QueryMode::Frustum}){
                p.info[1]=uint32_t(mode);p.info[2]=mode==QueryMode::Frustum?6u:0u;
                std::vector<uint32_t> expected,actual;
                for(uint32_t i=0;i<rows.size();++i){
                    bool visible=gpuQueryVisible(rows[i],p);
                    check(visible==spatialVisibleSimd(rows[i],p));
                    if(visible)expected.push_back(i);
                }
                auto stats=queryQuantizedBvhCpu(packed,p,actual);
                check(actual==expected&&stats.testedEntries<=rows.size());
                minTested=std::min(minTested,stats.testedEntries);
            }
        }
        if(!rows.empty()){
            auto bad=packed;bad.nodes[0].b[2]=0;
            GpuQueryParams p{};p.info[0]=uint32_t(rows.size());
            std::vector<uint32_t> out{12345};
            bool rejected=false;
            try{queryQuantizedBvhCpu(bad,p,out);}catch(const std::invalid_argument&){rejected=true;}
            check(rejected&&out==std::vector<uint32_t>{12345});
        }
        std::cout<<"width="<<width<<" entries="<<rows.size()<<" nodes="<<packed.nodes.size()
                 <<" plainBytes="<<wide.nodes.size()*sizeof(GpuWideNode)
                 <<" compactBytes="<<packed.nodes.size()*sizeof(GpuQuantizedNode)
                 <<" minTested="<<minTested<<"\n";
    }
}
int main(){
    std::vector<GpuBounds> rows;
    for(uint32_t i=0;i<2049;++i){
        float x=float(int(i%65)-32)*128.f,y=float(i/65)*128.f,e=float(1u<<(i%7));
        rows.push_back({{x,y,-e,0},{x+e,y+e,e,0}});
    }
    for(uint32_t i=0;i<130;++i)rows.push_back({{0,0,0,0},{1,1,1,0}});
    rows.push_back({{2,0,0,0},{1,0,0,0}});
    rows.push_back({{std::numeric_limits<float>::quiet_NaN(),0,0,0},{1,1,1,0}});
    rows.push_back({{-1e15f,-1e15f,-1e15f,0},{1e15f,1e15f,1e15f,0}});
    verify(rows,{8,12});
    std::vector<GpuBounds> degenerate;
    const float tiny=std::numeric_limits<float>::denorm_min();
    for(float x:{-1e15f,-1.f,-tiny,0.f,tiny,1.f,1e15f}){
        const float y=std::nextafter(x,std::numeric_limits<float>::infinity());
        degenerate.push_back({{x,x,x,0},{x,x,x,0}});
        if(y<=kGpuCoordinateLimit)degenerate.push_back({{x,x,x,0},{y,y,y,0}});
    }
    verify(degenerate,{1e-6,32});
    verify({},{8,12});
    std::cout<<"SPATIUM quantized BVH CPU parity PASS SIMD="
             <<int(spatialSimdBackend())<<"\n";
}
