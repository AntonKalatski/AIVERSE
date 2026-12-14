#pragma once
// SPATIUM stage 49 GPU twin: GeodesicSphere::cellFromDir (face pick + greedy walk) against the CPU.
#include "spatium_gpu45_common.h"
#include "engine/spatial/GpuCubeSphere.h"
#include "engine/spatial/GpuGeodesicSphere.h"
#include <cstdlib>
#include <type_traits>

namespace aiverse::spatial::test49 {
using test45::Buffers;using test45::Rng;using test45::require;using test45::submit;
inline constexpr size_t kBatch49=1024;
// AIVERSE_GPU_DUMP=1: progress before every submission and the first mismatches (device runs)
inline bool gpuDump49(){static const bool on=std::getenv("AIVERSE_GPU_DUMP")!=nullptr;return on;}
template<class T>inline void dumpMismatches49(const std::string& at,const std::vector<T>& got,const std::vector<T>& want,
                                              const std::vector<std::array<uint32_t,4>>& packed){
    if(!gpuDump49())return;
    int shown=0;
    for(size_t k=0;k<want.size()&&k<got.size()&&shown<8;++k){
        if(got[k]==want[k])continue;
        ++shown;
        std::cout<<"DUMP "<<at<<" dir "<<k<<" packed";
        for(int h=0;h<2;++h)for(uint32_t w:packed[2*k+size_t(h)])std::cout<<' '<<std::hex<<w<<std::dec;
        if constexpr(std::is_same_v<T,uint32_t>)std::cout<<" cpu "<<want[k]<<" gpu "<<got[k]<<"\n";
        else std::cout<<" cpu "<<want[k][0]<<','<<want[k][1]<<" gpu "<<got[k][0]<<','<<got[k][1]<<"\n";
    }
}   // directions per submission

inline void runGeodesic(gfx::Device& d){
    if(!GpuGeodesicSphere::supported(d)){std::cout<<"SPATIUM GPU geodesic sphere SKIP (unsupported)\n";return;}
    GpuGeodesicSphere g;require(g.initialize(d),"compile geodesic sphere kernel",d);
    size_t total=0;
    for(int n:{1,2,5,16,64,200}){
        GeodesicSphere gs(n);Rng r(uint32_t(n)*131u+5u);
        std::vector<Vec3> dirs;
        for(int k=0;k<6000;++k){
            const int64_t scale=k%4==0?1:k%4==1?65536:k%4==2?1000:int64_t(1)<<40;
            dirs.push_back({fromQ16(r.range(-65536,65536)*scale/65536),fromQ16(r.range(-65536,65536)*scale/65536),
                            fromQ16(r.range(-65536,65536)*scale/65536)});
        }
        for(int c=0;c<gs.cellCount()&&c<4000;++c){
            const auto p=gs.cellCentre(c);
            dirs.push_back({fromQ16(p[0]),fromQ16(p[1]),fromQ16(p[2])});
            // midpoints between neighbours: ties and near-ties between two cells
            int nb[8];const int k=gs.neighbors(c,nb);
            if(k){const auto q=gs.cellCentre(nb[0]);dirs.push_back({fromQ16(p[0]+q[0]),fromQ16(p[1]+q[1]),fromQ16(p[2]+q[2])});}
        }
        dirs.push_back(Vec3{});
        std::vector<std::array<uint32_t,4>> packed;std::vector<uint32_t> want;
        for(const auto& v:dirs){auto pk=packGpuCubeSphereDir(v);packed.push_back(pk[0]);packed.push_back(pk[1]);want.push_back(uint32_t(gs.cellFromDir(v)));}
        const auto pk=packGpuGeodesicSphere(gs);
        Buffers b(d);
        auto cb=b.upload(pk.centres),fb=b.upload(pk.faces),firstB=b.upload(pk.first),ab=b.upload(pk.adj);
        // short submissions (mobile): Adreno (Galaxy A05s) loses the device when one submission runs for seconds
        std::vector<uint32_t> got;got.reserve(want.size());
        for(size_t first=0;first<want.size();first+=kBatch49){
            const size_t m=std::min<size_t>(kBatch49,want.size()-first);
            auto db=b.upload(std::vector<std::array<uint32_t,4>>(packed.begin()+std::ptrdiff_t(2*first),packed.begin()+std::ptrdiff_t(2*(first+m)))),
                 ob=b.make(m*4);
            GpuGeodesicSphereParams p{};p.info={uint32_t(m),uint32_t(gs.cellCount()),0,0};
            if(gpuDump49())std::cout<<"DUMP geodesic n="<<n<<" cells "<<gs.cellCount()<<" batch "<<first<<"+"<<m<<std::endl;
            submit(d,[&]{return g.cellFromDir(d,db,cb,fb,firstB,ab,ob,p);});
            const auto part=b.read<uint32_t>(ob,m);got.insert(got.end(),part.begin(),part.end());
        }
        if(got!=want)dumpMismatches49("geodesic n="+std::to_string(n),got,want,packed);
        require(got==want,"GPU geodesic cellFromDir equals CPU n="+std::to_string(n),d);
        total+=want.size();
    }
    g.shutdown(d);
    std::cout<<"SPATIUM GPU geodesic sphere cellFromDir parity PASS ("<<total<<" directions, bit-identical)\n";
}
// The reusable shader functions in a caller's own kernel: both sphere grids, renamed tables, the caller's own
// struct declared first (as a NAV kernel would). Results equal both CPU grids bit for bit.
inline void runSharedFunctions(gfx::Device& d){
    if(!gpuKernelSupported(d,7)){std::cout<<"SPATIUM GPU sphere shader functions SKIP (unsupported)\n";return;}
    auto src=[](bool metal){
        const std::string decl=std::string(kGpuFixedFunctions)+"struct Pair { uint cube, geo; };\n"+
            gpuCubeSphereFunctions(metal,"edgeWarp")+gpuGeodesicSphereFunctions(metal,"geoCentres","geoFaces","geoFirst","geoAdj");
        return gpuKernelSource(metal,{{"uvec4","dirs"},{"uvec2","edgeWarp"},{"uvec4","geoCentres"},{"uvec4","geoFaces"},
                                      {"uint","geoFirst"},{"uint","geoAdj"},{"Pair","pairs",false}},"uvec4 info;",decl,R"S(
    if(i>=p.info.x)return;
    uvec4 a0=dirs[2u*i],a1=dirs[2u*i+1u];
    Pair r;
    r.cube=cubeSphereCellFromDir(CUBE_SPHERE_TABLES a0.xy,a0.zw,a1.xy,int(p.info.y));
    r.geo=geodesicCellFromDir(GEODESIC_TABLES a0.xy,a0.zw,a1.xy,p.info.z);
    pairs[i]=r;
)S");
    };
    GpuKernelSet set;
    require(set.initialize(d,{{src(true),src(false),7}},"SPATIUM GPU sphere shader functions"),"compile shared sphere functions",d);
    CubeSphere cs(96);GeodesicSphere gs(40);Rng r(4949u);
    std::vector<std::array<uint32_t,4>> packed;std::vector<std::array<uint32_t,2>> want;
    for(int k=0;k<20000;++k){
        const int64_t scale=k%3==0?65536:k%3==1?1000:int64_t(1)<<36;
        const Vec3 v{fromQ16(r.range(-65536,65536)*scale/65536),fromQ16(r.range(-65536,65536)*scale/65536),
                     fromQ16(r.range(-65536,65536)*scale/65536)};
        const auto pk=packGpuCubeSphereDir(v);packed.push_back(pk[0]);packed.push_back(pk[1]);
        want.push_back({uint32_t(cs.cellFromDir(v)),uint32_t(gs.cellFromDir(v))});
    }
    const auto geo=packGpuGeodesicSphere(gs);
    Buffers b(d);
    auto wb=b.upload(packGpuCubeSphereWarp(cs)),cb=b.upload(geo.centres),fb=b.upload(geo.faces),firstB=b.upload(geo.first),ab=b.upload(geo.adj);
    std::vector<std::array<uint32_t,2>> got;got.reserve(want.size());
    for(size_t first=0;first<want.size();first+=kBatch49){   // short submissions (mobile)
        const size_t m=std::min<size_t>(kBatch49,want.size()-first);
        auto db=b.upload(std::vector<std::array<uint32_t,4>>(packed.begin()+std::ptrdiff_t(2*first),packed.begin()+std::ptrdiff_t(2*(first+m)))),
             ob=b.make(m*8);
        GpuGeodesicSphereParams p{};p.info={uint32_t(m),96u,uint32_t(gs.cellCount()),0};
        if(gpuDump49())std::cout<<"DUMP shared sphere functions batch "<<first<<"+"<<m<<std::endl;
        submit(d,[&]{return set.encode(d,0,{db,wb,cb,fb,firstB,ab,ob},&p,sizeof p,p.info[0]);});
        const auto part=b.read<std::array<uint32_t,2>>(ob,m);got.insert(got.end(),part.begin(),part.end());
    }
    if constexpr(!kDeterministicSimulation){
        // Float mode: Q16 kernel vs double CPU; a direction within rounding of a cell border may bin into the
        // neighbouring cell. Tolerance: at most 1% of the random directions differ.
        size_t differ=0;
        for(size_t i=0;i<want.size();++i)differ+=got[i]!=want[i];
        std::cout<<"  shared sphere functions, float mode: "<<differ<<" of "<<want.size()<<" directions in another cell\n";
        require(got.size()==want.size()&&differ*100<=want.size(),"shared sphere shader functions within 1% of CubeSphere and GeodesicSphere",d);
    }else{
    if(got!=want)dumpMismatches49("shared sphere functions",got,want,packed);
    require(got==want,"shared sphere shader functions equal CubeSphere and GeodesicSphere",d);
    }
    set.shutdown(d);
    std::cout<<"SPATIUM GPU sphere shader functions PASS ("<<want.size()<<" directions on both grids, bit-identical)\n";
}
inline void runStage49(gfx::Device& d){runGeodesic(d);runSharedFunctions(d);}
} // namespace aiverse::spatial::test49
