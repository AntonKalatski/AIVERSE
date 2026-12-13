#pragma once
#include "compute_gpu_common.h"
#include "libraries/include/aiverselib/algorithms/GpuGridFields.h"

namespace aiverse::computegpu::test {
namespace gridf {
using namespace aiverse::lib;
inline std::vector<uint8_t> blobs(size_t n,size_t w,uint64_t seed,int density){
    Rng r(seed);std::vector<uint8_t> m(n);
    for(auto& v:m)v=int(r.next()%1000)<density;
    // a few solid rectangles
    for(int k=0;k<6;++k){size_t x0=r.next()%w,y0=r.next()%(n/w),ww=r.next()%(w/4+1),hh=r.next()%(n/w/4+1);
        for(size_t y=y0;y<std::min(n/w,y0+hh);++y)for(size_t x=x0;x<std::min(w,x0+ww);++x)m[y*w+x]=1;}
    return m;
}
inline std::vector<uint32_t> widen(const std::vector<uint8_t>& m){return {m.begin(),m.end()};}
inline void edt(gfx::Device& d,GpuGridFields& g,size_t w,size_t h,int density,uint64_t seed){
    auto mask=blobs(w*h,w,seed,density);
    const auto want=*gridSquaredDistance(w,h,mask);
    const auto wantS=*gridSignedSquaredDistance(w,h,mask);
    Buffers b(d);
    const auto mb=b.upload(widen(mask)),sb=b.make(w*h*4),tb=b.make(w*h*4),mid=b.make(w*h*4),ob=b.make(w*h*8),ib=b.make(w*h*8),sob=b.make(w*h*8);
    submit(d,[&]{return g.squaredDistance(d,uint32_t(w),uint32_t(h),mb,sb,tb,mid,ob);});
    require(b.read<int64_t>(ob,w*h)==want,"GPU squared distance "+std::to_string(w)+"x"+std::to_string(h),d);
    submit(d,[&]{return g.signedSquaredDistance(d,uint32_t(w),uint32_t(h),mb,sb,tb,mid,ib,sob);});
    require(b.read<int64_t>(sob,w*h)==wantS,"GPU signed squared distance "+std::to_string(w)+"x"+std::to_string(h),d);
    std::cout<<"  grid EDT "<<w<<"x"<<h<<" density "<<density<<": distance and signed distance bit-identical\n";
}
inline void propagate(gfx::Device& d,GpuGridFields& g,size_t w,size_t h,uint32_t loss,uint32_t iters,GridConnectivity mode,uint64_t seed){
    Rng r(seed);
    auto passable=blobs(w*h,w,seed,800);
    std::vector<uint32_t> source(w*h,0);
    for(int k=0;k<40;++k)source[r.next()%(w*h)]=uint32_t(r.next()%2000);
    const auto want=*gridPropagate(w,h,passable,source,loss,iters,mode);
    Buffers b(d);
    const auto pb=b.upload(widen(passable)),sb=b.upload(source),ab=b.make(w*h*4),bb=b.make(w*h*4);
    submit(d,[&]{return g.propagate(d,uint32_t(w),uint32_t(h),pb,sb,ab,bb,loss,iters,mode);});
    require(b.read<uint32_t>(GpuGridFields::propagateResultInB(iters)?bb:ab,w*h)==want,"GPU propagate",d);
    std::cout<<"  grid propagate "<<w<<"x"<<h<<" loss "<<loss<<" passes "<<iters<<(mode==GridConnectivity::Eight?" 8-conn":" 4-conn")<<": bit-identical\n";
}
// Runs relaxation passes until a pass changes nothing; returns the result buffer.
inline std::vector<int32_t> relax(gfx::Device& d,GpuGridFields& g,Buffers& b,GridVolume v,VolumeConnectivity mode,bool labels,
                                  gfx::BufferHandle mb,const std::vector<uint32_t>& seeds,uint32_t& passes){
    const size_t n=v.width*v.height*v.depth;
    const auto sb=b.upload(seeds.empty()?std::vector<uint32_t>{0}:seeds),ab=b.make(n*4),bb=b.make(n*4);
    const size_t maxPasses=n+2;
    std::vector<uint32_t> zero(maxPasses,0);const auto fb=b.upload(zero);
    submit(d,[&]{return g.volumeBegin(d,v,mb,sb,uint32_t(seeds.size()),ab,labels);});
    uint32_t pass=0;
    for(;;){
        const uint32_t batch=32;
        submit(d,[&]{for(uint32_t k=0;k<batch;++k)if(!g.volumeStep(d,v,mode,labels,pass+k,mb,ab,bb,fb))return false;return true;});
        pass+=batch;
        const auto f=b.read<uint32_t>(fb,pass);
        if(!f[pass-1])break;
        require(pass<maxPasses,"relaxation converges",d);
    }
    passes=pass;
    return b.read<int32_t>(pass%2?bb:ab,n);
}
inline void volume(gfx::Device& d,GpuGridFields& g,GridVolume v,int density,uint64_t seed){
    const size_t n=v.width*v.height*v.depth;
    Rng r(seed);
    std::vector<uint8_t> mask(n);for(auto& m:mask)m=int(r.next()%1000)<density;
    std::vector<size_t> seeds;for(int k=0;k<5;++k)seeds.push_back(r.next()%n);
    Buffers b(d);const auto mb=b.upload(widen(mask));
    for(auto mode:{VolumeConnectivity::Six,VolumeConnectivity::Eighteen,VolumeConnectivity::TwentySix}){
        const auto wantD=*volumeDistance(v,mask,seeds,mode);
        uint32_t passes=0;
        const auto gotD=relax(d,g,b,v,mode,false,mb,std::vector<uint32_t>(seeds.begin(),seeds.end()),passes);
        require(gotD==wantD,"GPU volume distance",d);
        const auto flood=*volumeFloodFill(v,mask,seeds[0],mode);
        uint32_t fp=0;
        require(gpuVolumeFloodCells(relax(d,g,b,v,mode,false,mb,{uint32_t(seeds[0])},fp))==flood,"GPU volume flood fill",d);
        const auto wantL=*volumeComponents(v,mask,mode);
        uint32_t lp=0;
        require(relax(d,g,b,v,mode,true,mb,{},lp)==wantL,"GPU volume components",d);
        std::cout<<"  volume "<<v.width<<"x"<<v.height<<"x"<<v.depth<<" conn "<<int(mode)<<": distance ("<<passes<<" passes), flood fill and components ("
                 <<lp<<" passes) bit-identical\n";
    }
    if(v.depth==1){   // gridComponents = volume of depth 1 (Six = Four, Eighteen = Eight)
        for(auto [gm,vm]:{std::pair{GridConnectivity::Four,VolumeConnectivity::Six},std::pair{GridConnectivity::Eight,VolumeConnectivity::Eighteen}}){
            uint32_t lp=0;
            require(relax(d,g,b,v,vm,true,mb,{},lp)==*gridComponents(v.width,v.height,mask,gm),"GPU grid components",d);
        }
        std::cout<<"  grid components "<<v.width<<"x"<<v.height<<": 4- and 8-connected bit-identical\n";
    }
}
} // namespace gridf

inline void runGridFields(gfx::Device& d){
    using namespace aiverse::lib;
    if(!GpuGridFields::supported(d)){std::cout<<"COMPUTE GPU grid fields SKIP\n";return;}
    GpuGridFields g;require(g.initialize(d),"compile grid field kernels",d);
    gridf::edt(d,g,1,1,500,1);
    gridf::edt(d,g,37,1,100,2);
    gridf::edt(d,g,1,53,100,3);
    gridf::edt(d,g,64,48,2,4);
    gridf::edt(d,g,257,129,30,5);
    gridf::edt(d,g,512,512,1,6);
    gridf::edt(d,g,300,200,0,7);       // no seeds: everything infinite, signed all inside? none
    gridf::edt(d,g,4096,64,5,8);
    gridf::propagate(d,g,128,96,7,40,GridConnectivity::Four,11);
    gridf::propagate(d,g,200,150,3,255,GridConnectivity::Eight,12);
    gridf::propagate(d,g,64,64,0,1,GridConnectivity::Four,13);
    gridf::propagate(d,g,33,17,50,0,GridConnectivity::Eight,14);
    gridf::volume(d,g,{24,20,16},600,21);
    gridf::volume(d,g,{64,48,1},650,22);
    gridf::volume(d,g,{9,7,30},450,23);
    g.shutdown(d);
    std::cout<<"COMPUTE GPU grid fields parity PASS\n";
}
} // namespace aiverse::computegpu::test
