#pragma once
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuConvexQuery.h"
#include "libraries/include/aiverselib/algorithms/GpuConvexReference.h"
#include <cmath>

namespace aiverse::spatial::test45 {
inline void runConvex(gfx::Device& d){
    if(!GpuConvexQuery::supported(d)){std::cout<<"SPATIUM GPU convex SKIP (unsupported)\n";return;}
    using namespace lib::algorithms;
    GpuConvexQuery q;require(q.initialize(d),"compile convex kernel",d);
    Rng r(45);
    const uint32_t shapes=400,pairsN=3000;
    std::vector<std::array<float,4>> verts;std::vector<std::array<uint32_t,2>> ranges;
    std::vector<std::vector<Point3d>> hulls;
    for(uint32_t s=0;s<shapes;++s){
        const float cx=(r.unit()*2-1)*6,cy=(r.unit()*2-1)*6,cz=(r.unit()*2-1)*6;
        const float ex=0.5f+r.unit()*3,ey=0.5f+r.unit()*3,ez=0.5f+r.unit()*3;
        const uint32_t n=s%5==0?8:6+r.next()%40;
        std::vector<Point3d> pts;
        ranges.push_back({uint32_t(verts.size()),n});
        for(uint32_t k=0;k<n;++k){
            std::array<float,4> v{};
            if(s%5==0){v={cx+((k&1)?ex:-ex),cy+((k&2)?ey:-ey),cz+((k&4)?ez:-ez),0};}   // boxes
            else{
                float x=r.unit()*2-1,y=r.unit()*2-1,z=r.unit()*2-1;const float l=std::sqrt(x*x+y*y+z*z)+1e-3f;
                v={cx+ex*x/l,cy+ey*y/l,cz+ez*z/l,0};
            }
            verts.push_back(v);pts.push_back({v[0],v[1],v[2]});
        }
        hulls.push_back(pts);
    }
    std::vector<GpuConvexPair> pairs(pairsN);
    for(auto& pr:pairs){
        const uint32_t a=r.next()%shapes,b=r.next()%shapes;
        pr.info={ranges[a][0],ranges[a][1],ranges[b][0],ranges[b][1]};
    }
    Buffers b(d);
    const auto vb=b.upload(verts),pb=b.upload(pairs),rb=b.make(pairs.size()*sizeof(GpuConvexResult));
    GpuConvexParams p{};p.info={pairsN,uint32_t(verts.size()),64,64};p.tolerance={1e-5f,1e-4f,0,0};
    submit(d,[&]{return q.dispatch(d,vb,pb,rb,p);});
    const auto got=b.read<GpuConvexResult>(rb,pairsN);
    auto shapeOf=[&](uint32_t first){for(uint32_t s=0;s<shapes;++s)if(ranges[s][0]==first)return s;return 0u;};
    uint32_t sep=0,pen=0,fallback=0,touching=0;
    for(uint32_t k=0;k<pairsN;++k){
        const auto& A=hulls[shapeOf(pairs[k].info[0])];const auto& B=hulls[shapeOf(pairs[k].info[2])];
        const auto want=gpuConvexReference(A,B);
        const auto& g=got[k];
        if(g.info[0]==3){++fallback;continue;}   // host falls back to the double CPU path
        const std::string tag="pair "+std::to_string(k)+" gpu status "+std::to_string(g.info[0])+" cpu "+std::to_string(want.info[0]);
        if(g.info[0]!=want.info[0]){
            // Only touching pairs may classify differently.
            const float m=want.info[0]==1?want.a[3]:want.info[0]==2?want.a[3]:0.f;
            require(m<2e-3f,tag,d);++touching;continue;
        }
        if(g.info[0]==1){
            ++sep;
            require(std::fabs(g.a[3]-want.a[3])<=1e-3f*(1+want.a[3]),tag+" distance "+std::to_string(g.a[3])+" vs "+std::to_string(want.a[3]),d);
            const float wx=g.a[0]-g.b[0],wy=g.a[1]-g.b[1],wz=g.a[2]-g.b[2];
            require(std::fabs(std::sqrt(wx*wx+wy*wy+wz*wz)-g.a[3])<=2e-3f*(1+g.a[3]),tag+" witnesses",d);
        }else if(g.info[0]==2){
            ++pen;
            require(std::fabs(g.a[3]-want.a[3])<=2e-3f*(1+want.a[3]),tag+" depth "+std::to_string(g.a[3])+" vs "+std::to_string(want.a[3]),d);
            const float dn=g.a[0]*want.a[0]+g.a[1]*want.a[1]+g.a[2]*want.a[2];
            require(dn>0.99f||want.a[3]<1e-2f,tag+" normal",d);
        }
    }
    require(fallback*20<pairsN,"GPU convex fallbacks below 5%",d);
    q.shutdown(d);
    std::cout<<"SPATIUM GPU convex GJK/EPA parity PASS ("<<sep<<" separated, "<<pen<<" penetrating, "<<touching
             <<" touching, "<<fallback<<" CPU fallbacks of "<<pairsN<<")\n";
}
} // namespace aiverse::spatial::test45
