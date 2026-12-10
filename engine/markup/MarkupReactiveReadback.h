#pragma once
// Read the already encoded PRISMA reactive attachment between passes.
// No new render or texture; the RHI owns its submitted staging copy.
#include "MarkupReactiveCoverage.h"
#include "engine/gfx/Gfx.h"

namespace aiverse::markup {
inline std::shared_ptr<ReactiveCoverage> scheduleReactiveReadback(gfx::Device& dev,FrameKey frame,
        gfx::TextureHandle mask,ReactiveDrawCounts draws) {
    gfx::TextureInfo info{};
    if(dev.info().backend!=gfx::Backend::Metal||!dev.gpuHealthy()||!frame.valid()||
       dev.frameSerial()!=frame.serial||!validUiAlphaSize(frame.width,frame.height)||
       !mask.valid()||!dev.textureInfo(mask,info)||info.format!=gfx::PixelFormat::RGBA8||
       info.sampleCount!=1||info.width!=int(frame.width)||info.height!=int(frame.height))return {};
    auto evidence=std::make_shared<ReactiveCoverage>();
    evidence->frame=frame;evidence->draws=draws;
    if(!dev.readTextureAsync(mask,{},[evidence](gfx::TextureReadbackResult result) {
        const auto f=evidence->frame;
        if(result.format==gfx::PixelFormat::RGBA8&&result.width==int(f.width)&&result.height==int(f.height)) {
            if(auto weights=decodeUnorm8Channel(f.width,f.height,result.pixels,0))evidence->weights=std::move(*weights);
        }
        evidence->done=true;
    }))return {};
    return evidence;
}
} // namespace aiverse::markup
