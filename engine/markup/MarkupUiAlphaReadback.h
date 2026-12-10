#pragma once
// Debug-only caller: read the real linear RmlUi layer between passes.
// Generic RHI readTextureAsync guarantees top-down bytes and owns the
// submitted staging copy independently of subsequent parent destruction.
#include "MarkupUiCoverage.h"
#include "engine/gfx/Gfx.h"

namespace aiverse::markup {
inline std::shared_ptr<UiAlphaEvidence> scheduleUiAlphaReadback(gfx::Device& dev,FrameKey frame,gfx::TextureHandle layer) {
    gfx::TextureInfo info{};
    // First native route is Metal only; other backends keep bounds evidence.
    if(dev.info().backend!=gfx::Backend::Metal||!dev.gpuHealthy()||!frame.valid()||
       dev.frameSerial()!=frame.serial||!validUiAlphaSize(frame.width,frame.height)||
       !layer.valid()||!dev.textureInfo(layer,info)||info.format!=gfx::PixelFormat::RGBA8_sRGB||
       info.sampleCount!=1||info.width!=int(frame.width)||info.height!=int(frame.height))return {};
    auto evidence=std::make_shared<UiAlphaEvidence>();
    evidence->frame=frame;
    if(!dev.readTextureAsync(layer,{},[evidence](gfx::TextureReadbackResult result) {
        const auto f=evidence->frame;
        if(result.format==gfx::PixelFormat::RGBA8_sRGB&&result.width==int(f.width)&&result.height==int(f.height)) {
            if(auto alpha=decodeUiAlpha(f.width,f.height,result.pixels))evidence->alpha=std::move(*alpha);
        }
        evidence->done=true;
    }))return {};
    return evidence;
}
} // namespace aiverse::markup
