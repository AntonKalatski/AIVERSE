// REEL full-screen video (docs/video.md, stage V5): an intro or a cutscene over the whole screen. The picture is an
// entity's video (VideoSource + VideoPlayback + VideoFullscreen, played by VideoSystem); the host draws it last in
// the frame with VideoOverlay and gives the input to the Video.Skip action (VideoInput.h) while it shows.
//
//   pickFullscreenVideo(world, system)   the entity to show: VideoFullscreen, not ended, not skipped (the newest)
//   skipFullscreenVideo(world, e)        Video.Skip on a skippable one: skipped, playing = false, ended = true
//   VideoOverlay::draw(dev, texture, w, h, rotation, fit)   black screen + the picture (contain / cover), own pass
//
// Drawn with the splash pipeline's textured-quad shaders (engine/splash/SplashShaders.h): one quad, any GPU.
// No GPU twin: presentation and control, under the exemption video.media_clock (VideoClock.h); the colour
// conversion of the picture runs in VideoColor.h / GpuVideoColor.h like every video texture.
#pragma once
#include "VideoComponents.h"
#include "VideoSystem.h"
#include "engine/gfx/Gfx.h"
#include "engine/splash/SplashShaders.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aiverse::video {

struct FullscreenVideo {
    Entity entity;
    const VideoSystem::Instance* instance = nullptr;   // null until the system opened it (show black meanwhile)
    VideoFullscreen settings;
};

// The full-screen video to show now, if any: the newest entity with VideoFullscreen + VideoPlayback that has not
// ended and was not skipped. Before its first picture the screen is black (no flash of the game behind it).
inline bool pickFullscreenVideo(World& world, const VideoSystem& system, FullscreenVideo& out) {
    bool found = false;
    world.each<VideoFullscreen, VideoPlayback>([&](Entity e, VideoFullscreen& f, VideoPlayback& p) {
        if (p.ended || f.skipped) return;
        if (found && e.packed() < out.entity.packed()) return;
        out.entity = e;
        out.instance = system.instance(e);
        out.settings = f;
        found = true;
    });
    return found;
}

// Video.Skip: ends a skippable full-screen video. False when it cannot be skipped.
inline bool skipFullscreenVideo(World& world, Entity e) {
    auto* f = world.tryGet<VideoFullscreen>(e);
    auto* p = world.tryGet<VideoPlayback>(e);
    if (!f || !p || !f->skippable) return false;
    f->skipped = true;
    p->playing = false;
    p->ended = true;
    return true;
}

// Where the picture goes on a W x H screen (pixels, centre and size before rotation): contain shows the whole
// picture with black bars, cover fills the screen and crops. rotation: the clip's display rotation (clockwise).
inline void fullscreenRect(float W, float H, int picW, int picH, int rotation, VideoFit fit, float& w, float& h) {
    float pw = float(std::max(1, picW)), ph = float(std::max(1, picH));
    const bool sideways = rotation == 90 || rotation == 270;
    const float shownW = sideways ? ph : pw, shownH = sideways ? pw : ph;
    const float s = fit == VideoFit::Cover ? std::max(W / shownW, H / shownH) : std::min(W / shownW, H / shownH);
    w = pw * s;
    h = ph * s;
}

class VideoOverlay {
public:
    VideoOverlay() = default;
    VideoOverlay(const VideoOverlay&) = delete;
    VideoOverlay& operator=(const VideoOverlay&) = delete;
    ~VideoOverlay() { release(); }

    bool init(gfx::Device& dev) {
        if (pipe_.valid() && dev_ == &dev) return true;
        release();
        dev_ = &dev;
        gfx::ShaderDesc sd;
        sd.glslVertex = splash::shaders::kSplashVS;
        sd.glslFragment = splash::shaders::kSplashFS;
        sd.msl = splash::shaders::kSplashMSL;
        sd.textureSlots = 1;
        sd.uniformSlots = 1;
        sd.label = "video fullscreen";
        shader_ = dev.createShader(sd);
        if (!shader_.valid()) return false;
        gfx::PipelineDesc pd;
        pd.shader = shader_;
        pd.attrs[0] = {0, gfx::VertexFormat::Float2, 0};
        pd.attrs[1] = {1, gfx::VertexFormat::Float2, 8};
        pd.attrs[2] = {2, gfx::VertexFormat::UByte4N, 16};
        pd.attrCount = 3;
        pd.stride = sizeof(Vtx);
        pd.indexType = gfx::IndexType::None;
        pd.cull = gfx::CullMode::None;
        pd.blend = gfx::BlendMode::Opaque;
        pd.depthTest = false;
        pd.depthWrite = false;
        pd.label = "video fullscreen";
        pipe_ = dev.createPipeline(pd);
        gfx::BufferDesc bd;
        bd.type = gfx::BufferType::Vertex;
        bd.usage = gfx::Usage::Dynamic;
        bd.size = sizeof(Vtx) * 12;
        bd.label = "video fullscreen";
        vb_ = dev.createBuffer(bd);
        const uint32_t white = 0xffffffffu;
        gfx::TextureDesc td;
        td.width = td.height = 1;
        td.data = &white;
        td.label = "video fullscreen white";
        white_ = dev.createTexture(td);
        return pipe_.valid() && vb_.valid() && white_.valid();
    }

    // Black over the whole screen, then the picture (when `texture` is valid). Its own pass over what was drawn.
    void draw(gfx::Device& dev, gfx::TextureHandle texture, int picW, int picH, int rotation, VideoFit fit) {
        const float W = float(dev.framebufferWidth()), H = float(dev.framebufferHeight());
        if (W <= 0 || H <= 0 || !init(dev)) return;
        Vtx v[12];
        quad(v, W * 0.5f, H * 0.5f, W, H, 0, 0xff000000u);
        float w = 0, h = 0;
        const bool picture = texture.valid() && picW > 0 && picH > 0;
        if (picture) {
            fullscreenRect(W, H, picW, picH, rotation, fit, w, h);
            quad(v + 6, W * 0.5f, H * 0.5f, w, h, float(rotation) * 3.14159265f / 180.0f, 0xffffffffu);
        }
        gfx::PassDesc pass;
        pass.clearColorEnabled = false;
        pass.clearDepthEnabled = false;
        dev.beginPass(pass);
        dev.updateBuffer(vb_, v, sizeof(Vtx) * (picture ? 12 : 6));
        dev.setViewport({0, 0, int(W), int(H)});
        dev.setPipeline(pipe_);
        dev.setVertexBuffer(vb_);
        const float target[4] = {W, H, 0, 0};
        dev.setUniforms(0, target, sizeof target);
        dev.setTexture(0, white_);
        dev.draw(6, 0);
        if (picture) {
            dev.setTexture(0, texture);
            dev.draw(6, 6);
        }
        dev.endPass();
    }

    void release() {
        if (dev_) {
            if (white_.valid()) dev_->destroyTexture(white_);
            if (vb_.valid()) dev_->destroyBuffer(vb_);
            if (pipe_.valid()) dev_->destroyPipeline(pipe_);
            if (shader_.valid()) dev_->destroyShader(shader_);
        }
        white_ = {}; vb_ = {}; pipe_ = {}; shader_ = {};
        dev_ = nullptr;
    }

private:
    struct Vtx { float x, y, u, v; uint32_t c; };
    static void quad(Vtx* o, float cx, float cy, float w, float h, float rot, uint32_t color) {
        const float c = std::cos(rot), s = std::sin(rot), hw = w * 0.5f, hh = h * 0.5f;
        auto P = [&](float x, float y, float u, float v) { return Vtx{cx + x * c - y * s, cy + x * s + y * c, u, v, color}; };
        const Vtx a = P(-hw, -hh, 0, 0), b = P(hw, -hh, 1, 0), d = P(hw, hh, 1, 1), e = P(-hw, hh, 0, 1);
        o[0] = a; o[1] = b; o[2] = d; o[3] = a; o[4] = d; o[5] = e;
    }

    gfx::Device* dev_ = nullptr;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    gfx::BufferHandle vb_;
    gfx::TextureHandle white_;
};

} // namespace aiverse::video
