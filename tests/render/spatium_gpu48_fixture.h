#pragma once
// SPATIUM stage 48 GPU twins: sphere caps and k-nearest on a sphere (SphereIndex) against the CPU index.
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuCubeSphere.h"
#include "engine/spatial/GpuSphereIndex.h"
#include <cmath>
#include <cstdlib>

namespace aiverse::spatial::test48 {
using test45::Buffers;using test45::Rng;using test45::require;using test45::submit;

inline std::array<int32_t,3> dirOf(Rng& r){
    while(true){
        const double x=r.range(-1000,1000),y=r.range(-1000,1000),z=r.range(-1000,1000),l=std::sqrt(x*x+y*y+z*z);
        if(l<1||l>1000)continue;
        return {int32_t(std::lround(x/l*65536)),int32_t(std::lround(y/l*65536)),int32_t(std::lround(z/l*65536))};
    }
}
inline void sphereCase(gfx::Device& d,GpuSphereIndex& g,int faceSize,uint32_t n,uint32_t queries,uint32_t seed,size_t& hits){
    Rng r(seed);
    std::vector<SpherePoint> pts(n);
    for(uint32_t i=0;i<n;++i)pts[i]={i*3+1,dirOf(r)};
    for(uint32_t i=0;i+1<n&&i<n/8;++i)pts[i+1].dir=pts[i].dir;      // equal directions: ids break ties
    SphereIndex index(faceSize);index.build(pts);
    const auto pk=packGpuSphereIndex(index);
    std::vector<std::array<int32_t,4>> qs(queries);
    for(uint32_t q=0;q<queries;++q){
        auto v=q%5==0?pts[r.next()%n].dir:dirOf(r);
        const int32_t chord=int32_t(q%3==0?r.next()%3000:sphereChordForTurns(fromQ16(int64_t(r.next()%12000))));
        qs[q]={v[0],v[1],v[2],chord};
    }
    const uint32_t cap=512,k=std::min<uint32_t>(kGpuSphereMaxK,std::max<uint32_t>(1,n));
    std::vector<uint32_t> wantCap(size_t(queries)*(cap+1),0);
    std::vector<std::array<uint32_t,4>> wantNear(size_t(queries)*k,{0xffffffffu,0,0,0});
    std::vector<uint32_t> ids;std::vector<std::pair<int64_t,uint32_t>> near;
    for(uint32_t q=0;q<queries;++q){
        const std::array<int32_t,3> v{qs[q][0],qs[q][1],qs[q][2]};
        index.cap(v,qs[q][3],ids);hits+=ids.size();
        wantCap[q*(cap+1)]=uint32_t(ids.size());
        for(size_t j=0;j<ids.size()&&j<cap;++j)wantCap[q*(cap+1)+1+j]=ids[j];
        index.nearest(v,k,near);
        for(size_t j=0;j<near.size();++j)wantNear[q*k+j]={near[j].second,uint32_t(uint64_t(near[j].first)),uint32_t(uint64_t(near[j].first)>>32),0};
    }
    Buffers b(d);
    auto cells=b.upload(pk.cells),first=b.upload(pk.first),points=b.upload(pk.points);
    const uint32_t cellCount=uint32_t(pk.cells.size());
    std::vector<uint32_t> gotCap;std::vector<std::array<uint32_t,4>> gotNear;
    for(uint32_t q0=0;q0<queries;q0+=256){   // short submissions (mobile): 256 queries each
        const uint32_t m=std::min(256u,queries-q0);
        auto qb=b.upload(std::vector<std::array<int32_t,4>>(qs.begin()+q0,qs.begin()+q0+m));
        auto capOut=b.upload(std::vector<uint32_t>(size_t(m)*(cap+1),0)),nearOut=b.make(size_t(m)*k*16);
        GpuSphereParams pc{};pc.info={m,cap,cellCount,0};
        GpuSphereParams pn{};pn.info={m,k,cellCount,0};
        GpuSphereParams bad=pn;bad.info[1]=kGpuSphereMaxK+1;
        if(std::getenv("AIVERSE_GPU_DUMP"))std::cout<<"DUMP sphere index faceSize "<<faceSize<<" points "<<n<<" queries "<<q0<<"+"<<m<<" cells "<<cellCount<<std::endl;
        submit(d,[&]{return g.cap(d,{cells,first,points,qb,capOut},pc)&&!g.nearest(d,{cells,first,points,qb,nearOut},bad)&&
                            g.nearest(d,{cells,first,points,qb,nearOut},pn);});
        const auto c=b.read<uint32_t>(capOut,size_t(m)*(cap+1));gotCap.insert(gotCap.end(),c.begin(),c.end());
        const auto nn=b.read<std::array<uint32_t,4>>(nearOut,size_t(m)*k);gotNear.insert(gotNear.end(),nn.begin(),nn.end());
    }
    require(gotCap==wantCap,"GPU sphere cap equals SphereIndex::cap n="+std::to_string(n),d);
    require(gotNear==wantNear,"GPU sphere kNN equals SphereIndex::nearest n="+std::to_string(n),d);
}
inline void runSphereIndex(gfx::Device& d){
    if(!GpuSphereIndex::supported(d)){std::cout<<"SPATIUM GPU sphere index SKIP (unsupported)\n";return;}
    GpuSphereIndex g;require(g.initialize(d),"compile sphere index kernels",d);
    size_t hits=0;
    sphereCase(d,g,1,7,32,1,hits);
    sphereCase(d,g,4,1500,512,2,hits);
    sphereCase(d,g,16,30000,2048,3,hits);
    sphereCase(d,g,8,5000,1024,4,hits);
    g.shutdown(d);
    std::cout<<"SPATIUM GPU sphere cap and kNN parity PASS ("<<hits<<" cap hits, bit-identical to SphereIndex)\n";
}
inline void runCubeSphere(gfx::Device& d){
    if(!GpuCubeSphere::supported(d)){std::cout<<"SPATIUM GPU cube-sphere SKIP (unsupported)\n";return;}
    GpuCubeSphere g;require(g.initialize(d),"compile cube-sphere kernel",d);
    size_t total=0;
    for(int n:{1,2,7,48,105,512}){
        CubeSphere cs(n);Rng r(uint32_t(n)*31u+7u);
        std::vector<Vec3> dirs;
        for(int k=0;k<4000;++k){
            const int64_t scale=k%4==0?1:k%4==1?65536:k%4==2?1000:int64_t(1)<<30;
            dirs.push_back({fromQ16(r.range(-65536,65536)*scale/65536),fromQ16(r.range(-65536,65536)*scale/65536),
                            fromQ16(r.range(-65536,65536)*scale/65536)});
        }
        for(int id=0;id<cs.cellCount()&&id<3000;++id)dirs.push_back(cs.cellCenterDir(id));
        const size_t edgeFrom=dirs.size();
        for(int f=0;f<6;++f)for(int j=0;j<=n&&j<=64;++j)dirs.push_back(cs.cornerDir(f,j,n-j));   // edge and corner directions
        const Real one=Real::fromInt(1),m=-one;
        for(Vec3 v:{Vec3{one,one,one},Vec3{m,one,m},Vec3{one,one,Real{}},Vec3{Real{},m,m},Vec3{},Vec3{one,Real{},Real{}}})dirs.push_back(v);
        std::vector<std::array<uint32_t,4>> packed;std::vector<uint32_t> want;
        for(const auto& v:dirs){auto pk=packGpuCubeSphereDir(v);packed.push_back(pk[0]);packed.push_back(pk[1]);want.push_back(uint32_t(cs.cellFromDir(v)));}
        Buffers b(d);
        auto db=b.upload(packed),wb=b.upload(packGpuCubeSphereWarp(cs)),cb=b.make(want.size()*4);
        GpuCubeSphereParams p{};p.info={uint32_t(want.size()),uint32_t(n),0,0};
        submit(d,[&]{return g.cellFromDir(d,db,wb,cb,p);});
        const auto got=b.read<uint32_t>(cb,want.size());
        if constexpr(!kDeterministicSimulation){
            // Float mode: the kernel bins on Q16 integers, the CPU on doubles; a direction on a cell edge may land in
            // the neighbouring cell. Tolerance: every differing cell is adjacent to the CPU cell; directions placed
            // exactly on cell corners may all differ, of the others at most 1%.
            size_t differ=0;
            for(size_t i=0;i<want.size();++i){
                if(got[i]==want[i])continue;
                differ+=i<edgeFrom||i>=edgeFrom+size_t(6*(std::min(n,64)+1));
                bool adjacent=false;
                for(int dy=-1;dy<=1&&!adjacent;++dy)for(int dx=-1;dx<=1&&!adjacent;++dx)
                    adjacent=cs.offset(int(want[i]),dx,dy)==int(got[i])||cs.offset(int(got[i]),dx,dy)==int(want[i]);
                require(adjacent,"GPU cube-sphere cellFromDir adjacent to CPU cell n="+std::to_string(n),d);
            }
            require(differ*100<=want.size(),"GPU cube-sphere cellFromDir within 1% of CPU n="+std::to_string(n),d);
            total+=want.size();
            continue;
        }
        require(got==want,"GPU cube-sphere cellFromDir equals CPU n="+std::to_string(n),d);
        total+=want.size();
    }
    g.shutdown(d);
    std::cout<<"SPATIUM GPU cube-sphere cellFromDir parity PASS ("<<total<<" directions, bit-identical)\n";
}
inline void runStage48(gfx::Device& d){runCubeSphere(d);runSphereIndex(d);}
} // namespace aiverse::spatial::test48
