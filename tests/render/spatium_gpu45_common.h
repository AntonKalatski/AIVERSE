#pragma once
#include "engine/spatial/GpuComputeKernel.h"
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// Shared helpers for the SPATIUM stage 45 GPU twin fixtures.
namespace aiverse::spatial::test45 {
inline void require(bool ok,const std::string& why,const gfx::Device& d){
    if(!ok)throw std::runtime_error(why+": "+d.lastError());
}
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed):s(seed*2654435761u+1u){}
    uint32_t next(){s=s*1664525u+1013904223u;return s>>8;}
    int32_t range(int32_t lo,int32_t hi){return lo+int32_t(next()%uint32_t(hi-lo+1));}
    float unit(){return float(next()&0xffff)/65535.f;}
};
// Owns the buffers of one fixture case; destroyed at scope exit.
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
// Runs `encode` inside one frame and waits for completion.
template<class F> void submit(gfx::Device& d,F&& encode){
    d.beginFrame(8,8);
    const bool ok=encode();
    d.endFrame();
    require(ok,"encode",d);
    require(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
}
} // namespace aiverse::spatial::test45
