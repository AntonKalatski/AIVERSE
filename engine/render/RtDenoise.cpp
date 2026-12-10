// RT reflections stage 5: denoiser pass (RtDenoise.h), kernels in RtDenoiseShaders.h.
#include "RtDenoise.h"

#include "RtDenoiseShaders.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aiverse::render {

std::string rtDenoiseTemporalGlsl() { return rtdn::dnGlsl(rtdn::kDnTemporal, rtdn::kTemporalIo); }
std::string rtDenoiseAtrousGlsl() { return rtdn::dnGlsl(rtdn::kDnAtrous, rtdn::kAtrousIo); }
std::string rtDenoiseUpsampleGlsl() { return rtdn::dnGlsl(rtdn::kDnUpsample, rtdn::kUpsampleIo); }
std::string rtDenoiseTemporalMsl() { return rtdn::dnMsl(rtdn::kDnTemporal, rtdn::kTemporalIo); }
std::string rtDenoiseAtrousMsl() { return rtdn::dnMsl(rtdn::kDnAtrous, rtdn::kAtrousIo); }
std::string rtDenoiseUpsampleMsl() { return rtdn::dnMsl(rtdn::kDnUpsample, rtdn::kUpsampleIo); }

bool RtDenoisePass::init(gfx::Device& dev) {
    if (dev_ == &dev && (ready() || failed_)) return ready();
    shutdown();
    dev_ = &dev;
    const auto fail = [&](std::string why) { error_ = std::move(why); failed_ = true; return false; };
#if defined(__EMSCRIPTEN__)
    return fail("RT compute denoiser unavailable in WebGL2");
#else
    if (!dev.supportsCompute()) return fail("device has no compute");
    const auto make = [&](const std::string& glsl, const std::string& msl, const char* label, gfx::ComputeHandle& out) {
        gfx::ComputeDesc cd;
        cd.glsl = glsl.c_str();
        cd.msl = msl.c_str();
        cd.label = label;
        cd.vulkanLayout = gfx::VulkanComputeLayout::TextureResources;
        out = dev.createCompute(cd);
        if (!out.valid()) error_ = std::string("denoiser unavailable (") + label + "): " + dev.lastError();
        return out.valid();
    };
    if (!make(rtDenoiseTemporalGlsl(), rtDenoiseTemporalMsl(), "RT denoise temporal", temporal_) ||
        !make(rtDenoiseAtrousGlsl(), rtDenoiseAtrousMsl(), "RT denoise a-trous", atrous_) ||
        !make(rtDenoiseUpsampleGlsl(), rtDenoiseUpsampleMsl(), "RT denoise upsample", upsample_)) {
        const std::string why = error_;
        shutdown();
        return fail(why);
    }
    error_.clear();
    return true;
#endif
}

void RtDenoisePass::shutdown() {
    if (dev_) for (gfx::ComputeHandle* k : {&temporal_, &atrous_, &upsample_}) if (k->valid()) dev_->destroyCompute(*k);
    temporal_ = atrous_ = upsample_ = {};
    failed_ = false;
}

bool RtDenoisePass::matches(const RtDenoiseImages& im, int width, int height, int sceneWidth, int sceneHeight) {
    const bool needFull = sceneWidth != width || sceneHeight != height;
    return im.color[0].valid() && im.width == width && im.height == height &&
           (!needFull || (im.full.valid() && im.fullWidth == sceneWidth && im.fullHeight == sceneHeight)) &&
           (needFull || !im.full.valid());
}

bool RtDenoisePass::ensure(RtDenoiseImages& im, int width, int height, int sceneWidth, int sceneHeight) {
    if (!dev_) { error_ = "denoiser not initialized"; return false; }
    const auto make = [&](gfx::TextureHandle& t, int w, int h, const char* label) {
        if (t.valid()) return true;
        gfx::TextureDesc td;
        td.width = w; td.height = h;
        td.format = gfx::PixelFormat::RGBA16F;
        td.filter = gfx::Filter::Nearest;
        td.storage = true;
        td.label = label;
        t = dev_->createTexture(td);
        return t.valid();
    };
    bool ok = make(im.color[0], width, height, "RT denoise colour 0") && make(im.color[1], width, height, "RT denoise colour 1") &&
              make(im.moments[0], width, height, "RT denoise moments 0") && make(im.moments[1], width, height, "RT denoise moments 1") &&
              make(im.geometry[0], width, height, "RT denoise geometry 0") && make(im.geometry[1], width, height, "RT denoise geometry 1") &&
              make(im.scratch[0], width, height, "RT denoise a-trous 0") && make(im.scratch[1], width, height, "RT denoise a-trous 1") &&
              make(im.variance[0], width, height, "RT denoise variance 0") && make(im.variance[1], width, height, "RT denoise variance 1");
    if (ok && (sceneWidth != width || sceneHeight != height)) ok = make(im.full, sceneWidth, sceneHeight, "RT denoise output");
    if (!ok) { error_ = "denoiser image allocation failed: " + dev_->lastError(); return false; }
    im.width = width; im.height = height;
    im.fullWidth = sceneWidth; im.fullHeight = sceneHeight;
    return true;
}

bool RtDenoisePass::dispatch(gfx::ComputeHandle k, const void* u, size_t size, std::initializer_list<gfx::TextureHandle> outputs,
                             std::initializer_list<gfx::TextureHandle> inputs, int w, int h) {
    // Metal shares one texture index space: sampled slot k is bound at 4 + k (RtDenoiseShaders.h).
    const int sampledBase = dev_->info().backend == gfx::Backend::Metal ? 4 : 0;
    if (!dev_->beginCompute(k)) { error_ = "beginCompute: " + dev_->lastError(); return false; }
    bool ok = true;
    int slot = 0;
    for (const auto& t : outputs) ok = ok && dev_->bindComputeStorageTexture(slot++, t);
    slot = 0;
    for (const auto& t : inputs) dev_->setComputeTexture(sampledBase + slot++, t);
    dev_->setComputeUniforms(u, size);
    if (ok) ok = dev_->dispatchChecked(uint32_t(w), uint32_t(h));
    if (!ok) error_ = "denoiser dispatch: " + dev_->lastError();
    dev_->endCompute();
    return ok;
}

bool RtDenoisePass::run(const RtDenoiseView& v, const RtDenoiseInputs& in, RtDenoiseImages& im, RtDenoiseResult& out) {
    out = {};
    if (!dev_ || !ready()) { error_ = "denoiser not initialized"; return false; }
    if (!in.reflection.valid() || !in.aux.valid() || !in.depth.valid() || !in.surfaceGbuffer.valid() ||
        !matches(im, v.width, v.height, v.sceneWidth, v.sceneHeight)) { error_ = "denoiser inputs unavailable"; return false; }
    rtdn::Uniforms u{};
    std::memcpy(u.invViewProj, v.invViewProj, sizeof u.invViewProj);
    std::memcpy(u.prevViewProj, v.prevViewProj, sizeof u.prevViewProj);
    std::memcpy(u.prevInvViewProj, v.prevInvViewProj, sizeof u.prevInvViewProj);
    for (int i = 0; i < 3; ++i) { u.eye[i] = v.eye[i]; u.prevEye[i] = v.prevEye[i]; }
    u.eye[3] = v.flipY ? 1.0f : 0.0f;
    u.prevEye[3] = v.historyValid && v.temporal ? 1.0f : 0.0f;
    u.size[0] = float(v.width); u.size[1] = float(v.height); u.size[2] = float(v.sceneWidth); u.size[3] = float(v.sceneHeight);
    u.p0[0] = v.zeroToOne ? 1.0f : 0.0f;
    u.p0[1] = std::clamp(v.historyFrames, 1.0f, 256.0f);
    u.p0[2] = std::max(v.fireflyClamp, 0.0f);
    u.p0[3] = v.temporal ? 1.0f : 0.0f;
    u.p1[1] = v.maxRoughness; u.p1[2] = v.mirrorRoughness; u.p1[3] = std::max(v.maxRadius, 1.0f);
    u.p2[0] = v.sigmaLuminance; u.p2[1] = v.normalPower; u.p2[2] = std::max(v.planeTolerance, 0.01f);
    u.p2[3] = std::max(v.sigmaRoughness, 1e-3f);
    u.p3[0] = v.clipGamma;
    const int prev = im.current, next = 1 - im.current;
    if (!dispatch(temporal_, &u, sizeof u, {im.color[next], im.moments[next], im.geometry[next], im.variance[0]},
                  {in.reflection, in.aux, in.surfaceGbuffer, im.color[prev], im.moments[prev], im.geometry[prev]},
                  v.width, v.height)) return false;
    ++out.passes;
    im.current = next;
    gfx::TextureHandle color = im.color[next];
    int varIn = 0, scratch = 0;
    for (int i = 0; i < std::clamp(v.iterations, 0, 5); ++i) {
        u.p1[0] = float(1 << i);
        const gfx::TextureHandle dst = im.scratch[scratch];
        if (!dispatch(atrous_, &u, sizeof u, {dst, im.variance[1 - varIn]},
                      {color, im.variance[varIn], im.geometry[next], im.moments[next]}, v.width, v.height)) return false;
        ++out.passes;
        color = dst;
        scratch = 1 - scratch;
        varIn = 1 - varIn;
    }
    if (v.sceneWidth != v.width || v.sceneHeight != v.height) {
        if (!dispatch(upsample_, &u, sizeof u, {im.full}, {color, im.geometry[next], in.depth, in.surfaceGbuffer},
                      v.sceneWidth, v.sceneHeight)) return false;
        ++out.passes;
        out.output = im.full;
    } else {
        out.output = color;
    }
    out.sceneResolution = true;
    return true;
}

} // namespace aiverse::render
