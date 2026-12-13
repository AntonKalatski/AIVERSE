#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// Shared helpers for the compute GPU twin fixtures (integer noise, grid fields,
// texture encoding, map generation, ...). Every fixture compares the GPU
// result with the unchanged CPU reference.
namespace aiverse::computegpu::test {
inline void require(bool ok,const std::string& why,const gfx::Device& d){
    if(!ok)throw std::runtime_error(why+": "+d.lastError());
}
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed):s(seed*0x9e3779b97f4a7c15ull+1u){}
    uint64_t next(){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
    int64_t range(int64_t lo,int64_t hi){return lo+int64_t(next()%uint64_t(hi-lo+1));}
};
struct Buffers {
    gfx::Device& d;
    std::vector<gfx::BufferHandle> all;
    explicit Buffers(gfx::Device& dev):d(dev){}
    ~Buffers(){for(auto h:all)d.destroyBuffer(h);}
    gfx::BufferHandle make(size_t bytes,const void* data=nullptr){
        gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=std::max<size_t>(bytes,16);
        std::vector<uint8_t> pad;
        if(data&&bytes<bd.size){pad.assign(bd.size,0);std::memcpy(pad.data(),data,bytes);data=pad.data();}
        bd.data=data;
        auto h=d.createBuffer(bd);require(h.valid(),"allocate buffer",d);all.push_back(h);return h;
    }
    template<class T> gfx::BufferHandle upload(const std::vector<T>& v){return make(v.size()*sizeof(T),v.data());}
    template<class T> std::vector<T> read(gfx::BufferHandle h,size_t count){
        std::vector<T> v(count);
        require(d.readBuffer(h,v.data(),count*sizeof(T)),"read buffer",d);
        return v;
    }
};
template<class F> void submit(gfx::Device& d,F&& encode){
    d.beginFrame(8,8);
    const bool ok=encode();
    d.endFrame();
    require(ok,"encode",d);
    require(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
}
} // namespace aiverse::computegpu::test
