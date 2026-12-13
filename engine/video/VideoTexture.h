// REEL video texture (docs/video.md, stage V2): keeps one sampled RGBA8_sRGB texture in step with a VideoPlayer's
// current picture. The texture handle stays the same for the life of the clip (materials and in-world screens bind
// it once); only its content changes. Upload happens only when the player reports a new picture.
#pragma once
#include "VideoPlayer.h"
#include "engine/gfx/Gfx.h"

namespace aiverse::video {

class VideoTexture {
    gfx::Device* device_ = nullptr;
    gfx::TextureHandle tex_{};
    int width_ = 0, height_ = 0;
    uint64_t uploaded_ = 0;
public:
    VideoTexture() = default;
    VideoTexture(const VideoTexture&) = delete;
    VideoTexture& operator=(const VideoTexture&) = delete;
    ~VideoTexture() { release(); }

    gfx::TextureHandle texture() const { return tex_; }
    int width() const { return width_; }
    int height() const { return height_; }
    uint64_t uploadedSerial() const { return uploaded_; }

    // Uploads the player's current picture when it changed; creates or resizes the texture as needed.
    // Returns false on a device error (the previous content stays bound).
    bool sync(gfx::Device& d, const VideoPlayer& p) {
        const VideoFrame* f = p.current();
        if (!f || p.currentSerial() == uploaded_) return true;
        if (f->layout != PixelLayout::Rgba8 || f->rgba.size() < size_t(f->width) * size_t(f->height)) return false;
        if (device_ && device_ != &d) release();
        if (!tex_.valid() || width_ != f->width || height_ != f->height) {
            release();
            gfx::TextureDesc td;
            td.width = f->width; td.height = f->height;
            td.format = gfx::PixelFormat::RGBA8_sRGB;
            td.filter = gfx::Filter::Linear;
            td.data = f->rgba.data();
            td.label = "REEL video";
            tex_ = d.createTexture(td);
            if (!tex_.valid()) return false;
            device_ = &d; width_ = f->width; height_ = f->height;
        } else {
            d.updateTexture(tex_, 0, 0, f->width, f->height, f->rgba.data(), f->width * 4);
        }
        uploaded_ = p.currentSerial();
        return true;
    }
    void release() {
        if (device_ && tex_.valid()) device_->destroyTexture(tex_);
        tex_ = {}; device_ = nullptr; width_ = height_ = 0; uploaded_ = 0;
    }
};

} // namespace aiverse::video
