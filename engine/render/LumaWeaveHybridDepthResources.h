#pragma once
#include "LumaWeaveHybridAtlas.h"
#include "LumaWeaveTextureRetirement.h"
#include "../gfx/Gfx.h"
#include <array>
namespace aiverse::render::hybrid {
// One instance per view. Owner must retire resources after GPU completion.
// No implicit destruction: device lifetime and fence are controlled by host.
class DepthResources {
    std::array<gfx::TextureHandle,15> textures_{};
    ViewResourceKey key_{};
    uint32_t count_{};
    uint64_t bytes_{};
    bool farOnly_{};
    bool tiled_{};
public:
    DepthResources()=default;
    DepthResources(const DepthResources&)=delete;
    DepthResources& operator=(const DepthResources&)=delete;
    bool matches(const ViewResourceKey& key) const noexcept {
        return count_ && key_==key;
    }
    const ViewResourceKey& sourceKey() const noexcept {return key_;}
    uint32_t count() const noexcept {return count_;}
    uint64_t bytes() const noexcept {return bytes_;}
    gfx::TextureHandle level(uint32_t i) const noexcept {
        return i<count_?textures_[i]:gfx::TextureHandle{};
    }
    // Call only with an empty owner; resize requires retiring the old owner.
    bool allocate(gfx::Device& dev,const ViewResourceKey& key,uint64_t budget,bool farOnly=false,bool tiled=false) {
        // Tiled resources represent farthest depth in 4x4 source blocks.
        // Preserve exact source dimensions in the view key for odd-sized edges.
        if(tiled&&!farOnly)return false;
        if(count_) return matches(key)&&bytes_<=budget&&farOnly_==farOnly&&tiled_==tiled;
        tiled_=tiled;
        farOnly_=farOnly;
        if(!key.width||!key.height||key.width>16384||key.height>16384||
           !dev.gpuHealthy()||!dev.supportsResidentCompute()) return false;
        auto next=[tiled](uint32_t dim){return tiled?(dim+3)/4:(dim+1)/2;};
        const uint32_t baseW=tiled?next(key.width):key.width;
        const uint32_t baseH=tiled?next(key.height):key.height;
        uint32_t w=baseW,h=baseH,n=0;
        uint64_t total=0;
        for(;;) {
            total+=uint64_t(w)*h*(farOnly?4:8);
            ++n;
            if((w==1&&h==1)||(farOnly&&n==(tiled?4u:8u))) break;
            w=next(w);h=next(h);
        }
        if(n>textures_.size()||total>budget) return false;
        w=baseW;h=baseH;
        for(uint32_t i=0;i<n;++i) {
            gfx::TextureDesc td;
            td.width=w;td.height=h;td.format=farOnly?gfx::PixelFormat::R32F:gfx::PixelFormat::RG32F;
            td.filter=gfx::Filter::Nearest;td.storage=true;
            td.label="LumaWeave hybrid depth level";
            textures_[i]=dev.createTexture(td);
            if(!textures_[i].valid()) {
                // These allocations have not been submitted to the GPU.
                releaseAfterCompletion(dev);return false;
            }
            ++count_;
            w=next(w);h=next(h);
        }
        key_=key;bytes_=total;return true;
    }
    // Call after the final consumer has been submitted. Zero fence quarantines.
    bool retire(LumaWeaveTextureRetirement& queue,uint64_t lastUseFence) {
        if(!queue.prepare(count_)) return false;
        for(uint32_t i=0;i<count_;++i) queue.retire(textures_[i],lastUseFence);
        count_=0;bytes_=0;key_={};return true;
    }
    // Host must establish completion of all uses on this same device.
    void releaseAfterCompletion(gfx::Device& dev) {
        for(uint32_t i=0;i<count_;++i) {
            dev.destroyTexture(textures_[i]);textures_[i]={};
        }
        count_=0;bytes_=0;key_={};
    }
};
}
