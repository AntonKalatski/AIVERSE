#pragma once
#include "compute_gpu_common.h"
#include "engine/render/TextureBcGpu.h"

namespace aiverse::computegpu::test {
namespace bc {
using namespace aiverse::render::bc_encode;
inline std::vector<uint8_t> image(int w,int h,uint64_t seed,bool opaque){
    Rng r(seed);std::vector<uint8_t> px(size_t(w)*h*4);
    const int style=int(r.next()%3);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        auto* p=&px[(size_t(y)*w+x)*4];
        for(int c=0;c<4;++c){
            int v=style==0?int(r.next()&255):style==1?(x*7+y*3+c*50)&255:((x/5+y/3)%2?220:30)+int(r.next()%9);
            p[c]=uint8_t(std::clamp(v,0,255));
        }
        if(opaque)p[3]=255;
    }
    return px;
}
} // namespace bc

inline void runBc(gfx::Device& d){
    using namespace aiverse::render::bc_encode;
    if(!GpuBcEncoder::supported(d)){std::cout<<"COMPUTE GPU BC SKIP\n";return;}
    GpuBcEncoder enc;require(enc.initialize(d),"compile BC kernels",d);
    size_t blocks=0;
    const std::pair<int,int> sizes[]={{1,1},{3,2},{4,4},{5,7},{64,64},{130,33},{17,256},{512,512},{1024,8}};
    uint64_t seed=1;
    for(auto [w,h]:sizes)for(auto f:{Format::BC1,Format::BC3,Format::BC4,Format::BC5}){
        const auto px=bc::image(w,h,seed++,f==Format::BC1);
        const auto want=encodeLevel(px,w,h,f);
        Buffers b(d);
        const auto pb=b.upload(gpuBcPackPixels(px)),ob=b.make(want.size());
        submit(d,[&]{return enc.encode(d,w,h,f,pb,ob);});
        const auto got=b.read<uint8_t>(ob,want.size());
        require(got==want,"GPU BC blocks "+std::to_string(w)+"x"+std::to_string(h)+" format "+std::to_string(int(f)),d);
        blocks+=want.size()/bytes(f);
    }
    std::cout<<"  BC1/BC3/BC4/BC5 encodeLevel: "<<blocks<<" blocks bit-identical over 9 sizes\n";
    // nextMip: float filter, tolerance-verified (GPU-TWIN exempt: baked texture output).
    int worst=0;size_t pixels=0,exact=0;double sq=0;
    for(auto [w,h]:sizes){
        if(w==1&&h==1)continue;
        for(int kind=0;kind<3;++kind){
            const auto px=bc::image(w,h,seed++,false);
            const auto want=nextMip(px,w,h,kind==1,kind==2);
            const int nw=std::max(1,w/2),nh=std::max(1,h/2);
            Buffers b(d);
            const auto pb=b.upload(gpuBcPackPixels(px)),ob=b.make(size_t(nw)*nh*4);
            submit(d,[&]{return enc.downsample(d,w,h,kind==1,kind==2,pb,ob);});
            const auto got=b.read<uint8_t>(ob,want.size());
            for(size_t k=0;k<want.size();++k){const int e=std::abs(int(got[k])-int(want[k]));worst=std::max(worst,e);sq+=double(e)*e;exact+=e==0;}
            pixels+=want.size()/4;
        }
    }
    const double mse=sq/double(pixels*4),psnr=mse>0?10*std::log10(255.0*255.0/mse):99.0;
    require(worst<=2&&psnr>=50,"GPU BC mip within tolerance (max "+std::to_string(worst)+", PSNR "+std::to_string(psnr)+")",d);
    std::cout<<"  nextMip (tolerance, max error 2, PSNR >= 50 dB): "<<pixels<<" pixels, max error "<<worst<<", "<<exact<<"/"<<pixels*4
             <<" channels exact, PSNR "<<(mse>0?std::to_string(psnr):std::string("inf"))<<" dB\n";
    enc.shutdown(d);
    std::cout<<"COMPUTE GPU BC encoder parity PASS\n";
}
} // namespace aiverse::computegpu::test
