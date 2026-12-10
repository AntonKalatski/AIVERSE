#pragma once
#include "MarkupPixelPicking.h"
#include "engine/gfx/Gfx.h"
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>

namespace aiverse::markup {
// Existing renderer native metadata shader outputs float4(depth, token low16,
// token high16, state). Preserve integer words; do not sample or interpolate
// this attachment. Compare to the real main opaque depth before assigning IDs.
inline std::optional<PixelOwnership> decodeOpaqueMetadata(
        FrameKey frame,std::vector<PixelOwner> owners,
        std::span<const std::uint8_t> metadata,std::span<const std::uint8_t> mainDepth,
        PixelOwnerDomain domain=PixelOwnerDomain::RuntimeEcs) {
    const auto n=std::size_t(frame.width)*frame.height;
    if(!frame.valid() || n>PixelOwnership::MaxPixels ||
       owners.size()>PixelOwnership::MaxOwners ||
       metadata.size()!=n*4*sizeof(float)||mainDepth.size()!=n*sizeof(float))return {};
    PixelOwnership out;
    out.frame=frame;out.coverage=PixelCoverage::OpaqueOnly;out.owners=std::move(owners);out.domain=domain;
    out.rgba.resize(n*4);out.depth.resize(n);
    for(std::size_t i=0;i<n;++i) {
        float m[4]{},d{};
        std::memcpy(m,metadata.data()+i*sizeof m,sizeof m);
        std::memcpy(&d,mainDepth.data()+i*sizeof d,sizeof d);
        std::uint32_t token=UINT32_MAX;
        const bool valid=std::isfinite(d)&&d>=0&&d<=1&&std::isfinite(m[0])&&
            m[0]>=0&&m[0]<=1&&std::isfinite(m[1])&&std::isfinite(m[2])&&
            m[1]>=0&&m[1]<=65535&&m[2]>=0&&m[2]<=65535&&
            std::floor(m[1])==m[1]&&std::floor(m[2])==m[2]&&m[3]==1.f;
        // Exact depth agreement at the captured native resolution. No
        // tolerance-based assignment behind a different opaque surface.
        if(valid && d==m[0] && d<1.f) {
            const auto id=std::uint32_t(m[1])|(std::uint32_t(m[2])<<16);
            if(id && id<=out.owners.size())token=id;
        }
        // Background, unbound source, malformed token or differing depth
        // remains unresolved. Later translucent/HUD passes are not covered.
        const auto bytes=encodePixelToken(token);
        std::copy(bytes.begin(),bytes.end(),out.rgba.begin()+i*4);
        out.depth[i]=token==UINT32_MAX?std::numeric_limits<float>::quiet_NaN():d;
    }
    if(!validPixelOwnership(out,frame,domain))return {};
    return out;
}

// Shared asynchronous results; the renderer keeps GPU targets through its
// submission retirement queue. No raw device or scene pointer in callbacks.
class OpaqueMetadataReadback {
public:
    using Ptr=std::shared_ptr<OpaqueMetadataReadback>;
    static Ptr schedule(gfx::Device& dev,FrameKey frame,std::vector<PixelOwner> owners,
                        gfx::TextureHandle metadata,gfx::TextureHandle actualDepth,
                        std::vector<std::uint32_t> draws={},PixelOwnerDomain domain=PixelOwnerDomain::RuntimeEcs) {
        gfx::TextureInfo m{},d{};
        const auto n=std::size_t(frame.width)*frame.height;
        if(!frame.valid()||dev.frameSerial()!=frame.serial||n>MaxCapturePixels||
           owners.empty()||owners.size()>PixelOwnership::MaxOwners||
           !dev.textureInfo(metadata,m)||!dev.textureInfo(actualDepth,d)||
           m.format!=gfx::PixelFormat::RGBA32F||d.format!=gfx::PixelFormat::Depth||
           m.width!=int(frame.width)||m.height!=int(frame.height)||
           d.width!=m.width||d.height!=m.height||m.sampleCount!=1||d.sampleCount!=1||
           !d.depthReplay)return {};
        auto s=std::make_shared<OpaqueMetadataReadback>();
        s->frame_=frame;s->owners_=std::move(owners);s->domain_=domain;
        if(draws.size()==s->owners_.size())s->draws_=std::move(draws);
        if(!dev.readTextureAsync(metadata,{},[s](gfx::TextureReadbackResult r){
            std::lock_guard lock(s->mutex_);
            if(r.format!=gfx::PixelFormat::RGBA32F||r.width!=int(s->frame_.width)||
               r.height!=int(s->frame_.height))s->failed_=true;
            else s->metadata_=std::move(r.pixels);
            s->metadataDone_=true;
        }))return {};
        if(!dev.readDepthTextureAsync(actualDepth,[s](int w,int h,std::vector<std::uint8_t> bytes){
            std::lock_guard lock(s->mutex_);
            if(w!=int(s->frame_.width)||h!=int(s->frame_.height))s->failed_=true;
            else s->depth_=std::move(bytes);
            s->depthDone_=true;
        })) {
            std::lock_guard lock(s->mutex_);s->failed_=true;s->depthDone_=true;
        }
        return s;
    }
    bool ready() const {
        std::lock_guard lock(mutex_);return metadataDone_&&depthDone_;
    }
    std::optional<PixelOwnership> take(FrameKey current,PixelOwnerDomain expected=PixelOwnerDomain::RuntimeEcs) {
        std::lock_guard lock(mutex_);
        if(consumed_||!metadataDone_||!depthDone_)return {};
        consumed_=true;
        if(failed_||current!=frame_||domain_!=expected)return {};
        auto map=decodeOpaqueMetadata(frame_,std::move(owners_),metadata_,depth_,domain_);
        if(map&&draws_.size()==map->owners.size())map->draws=std::move(draws_);
        return map;
    }
    static constexpr std::size_t MaxCapturePixels=2304000; // 1920x1200
private:
    mutable std::mutex mutex_;
    FrameKey frame_;
    PixelOwnerDomain domain_=PixelOwnerDomain::RuntimeEcs;
    std::vector<PixelOwner> owners_;
    std::vector<std::uint32_t> draws_;
    std::vector<std::uint8_t> metadata_,depth_;
    bool metadataDone_=false,depthDone_=false,failed_=false,consumed_=false;
};
} // namespace aiverse::markup
