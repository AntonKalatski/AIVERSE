// REEL platform codec backends (docs/video.md, stage V3): factory declarations and the shared plane copy every
// backend uses to turn a system decoder's output buffer into a VideoFrame.
//
// One file per platform, compiled only there (CMake): engine/video/apple/VideoCodecApple.cpp (VideoToolbox +
// AudioToolbox), engine/video/android/VideoCodecAndroid.cpp (NDK AMediaCodec), engine/video/windows/
// VideoCodecWindows.cpp (Media Foundation), engine/video/web/VideoCodecWeb.cpp (WebCodecs); the encoders (stage V4)
// next to them in VideoEncoder<Platform>.cpp. VideoCodec.cpp lists the backends of the build in priority order.
//
// GPU-TWIN: exempt — plane copies between system buffers and frames (I/O); the per-pixel colour conversion that
// follows runs in VideoColor.h / GpuVideoColor.h.
#pragma once
#include "VideoCodec.h"
#include <algorithm>
#include <cstring>

namespace aiverse::video {

// Copies an 8-bit NV12 (or NV21 with `swapUv`) picture with arbitrary source strides into an NV12 frame.
inline VideoFrame nv12Frame(int w, int h, YuvColorSpace cs, const uint8_t* yPlane, size_t yStride,
                            const uint8_t* uvPlane, size_t uvStride, int64_t ptsUs, bool swapUv = false) {
    VideoFrame f;
    f.width = w; f.height = h; f.ptsUs = ptsUs;
    f.layout = PixelLayout::Nv12;
    f.yuv = YuvImage::allocate(w, h, YuvLayout::Nv12, cs);
    for (int y = 0; y < h; ++y) std::memcpy(&f.yuv.y[size_t(y) * size_t(f.yuv.strideY)], yPlane + size_t(y) * yStride, size_t(w));
    const int cw = chromaWidth(w), ch = chromaHeight(h);
    for (int y = 0; y < ch; ++y) {
        uint8_t* dst = &f.yuv.u[size_t(y) * size_t(f.yuv.strideC)];
        const uint8_t* src = uvPlane + size_t(y) * uvStride;
        if (!swapUv) std::memcpy(dst, src, size_t(2 * cw));
        else for (int x = 0; x < cw; ++x) { dst[2 * x] = src[2 * x + 1]; dst[2 * x + 1] = src[2 * x]; }
    }
    return f;
}

// 16-bit little-endian semi-planar (P010 / P016: the sample in the high bits) -> 8-bit NV12 (rounded).
inline VideoFrame p010Frame(int w, int h, YuvColorSpace cs, const uint8_t* yPlane, size_t yStride,
                            const uint8_t* uvPlane, size_t uvStride, int64_t ptsUs) {
    VideoFrame f;
    f.width = w; f.height = h; f.ptsUs = ptsUs;
    f.layout = PixelLayout::Nv12;
    f.yuv = YuvImage::allocate(w, h, YuvLayout::Nv12, cs);
    auto to8 = [](const uint8_t* p) { const unsigned v = unsigned(p[0]) | unsigned(p[1]) << 8; return uint8_t(std::min(255u, (v + 128u) >> 8)); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) f.yuv.y[size_t(y) * size_t(f.yuv.strideY) + size_t(x)] = to8(yPlane + size_t(y) * yStride + size_t(x) * 2);
    const int cw = chromaWidth(w), ch = chromaHeight(h);
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < 2 * cw; ++x) f.yuv.u[size_t(y) * size_t(f.yuv.strideC) + size_t(x)] = to8(uvPlane + size_t(y) * uvStride + size_t(x) * 2);
    return f;
}

// Planar I420 with arbitrary strides -> NV12 frame.
inline VideoFrame i420Frame(int w, int h, YuvColorSpace cs, const uint8_t* yPlane, size_t yStride, const uint8_t* uPlane,
                            size_t uStride, const uint8_t* vPlane, size_t vStride, int64_t ptsUs) {
    VideoFrame f;
    f.width = w; f.height = h; f.ptsUs = ptsUs;
    f.layout = PixelLayout::Nv12;
    f.yuv = YuvImage::allocate(w, h, YuvLayout::Nv12, cs);
    for (int y = 0; y < h; ++y) std::memcpy(&f.yuv.y[size_t(y) * size_t(f.yuv.strideY)], yPlane + size_t(y) * yStride, size_t(w));
    const int cw = chromaWidth(w), ch = chromaHeight(h);
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            f.yuv.u[size_t(y) * size_t(f.yuv.strideC) + size_t(2 * x)] = uPlane[size_t(y) * uStride + size_t(x)];
            f.yuv.u[size_t(y) * size_t(f.yuv.strideC) + size_t(2 * x) + 1] = vPlane[size_t(y) * vStride + size_t(x)];
        }
    return f;
}

// Packed YUYV 4:2:2 (webcams) -> NV12 frame (chroma of each row pair averaged).
inline VideoFrame yuyvFrame(int w, int h, YuvColorSpace cs, const uint8_t* data, size_t stride, int64_t ptsUs) {
    VideoFrame f;
    f.width = w; f.height = h; f.ptsUs = ptsUs;
    f.layout = PixelLayout::Nv12;
    f.yuv = YuvImage::allocate(w, h, YuvLayout::Nv12, cs);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = data + size_t(y) * stride;
        for (int x = 0; x < w; ++x) f.yuv.y[size_t(y) * size_t(f.yuv.strideY) + size_t(x)] = row[size_t(x) * 2];
    }
    const int cw = chromaWidth(w), ch = chromaHeight(h);
    for (int cy = 0; cy < ch; ++cy) {
        const uint8_t* r0 = data + size_t(std::min(2 * cy, h - 1)) * stride;
        const uint8_t* r1 = data + size_t(std::min(2 * cy + 1, h - 1)) * stride;
        for (int cx = 0; cx < cw; ++cx) {
            const size_t px = size_t(std::min(2 * cx, w - 1)) / 2 * 4;   // macropixel Y0 U Y1 V
            f.yuv.u[size_t(cy) * size_t(f.yuv.strideC) + size_t(2 * cx)] = uint8_t((r0[px + 1] + r1[px + 1] + 1) / 2);
            f.yuv.u[size_t(cy) * size_t(f.yuv.strideC) + size_t(2 * cx) + 1] = uint8_t((r0[px + 3] + r1[px + 3] + 1) / 2);
        }
    }
    return f;
}

#if defined(__APPLE__) && defined(AIVERSE_VIDEO_APPLE)
std::unique_ptr<VideoDecoder> appleVideoDecoder(const Track& track);
std::unique_ptr<AudioDecoder> appleAudioDecoder(const Track& track);
std::unique_ptr<VideoEncoder> appleVideoEncoder(Codec codec);           // asynchronous (VideoEncoder::collect)
std::unique_ptr<AudioEncoder> appleAudioEncoder(Codec codec);
#endif
#if defined(__ANDROID__) && defined(AIVERSE_VIDEO_ANDROID)
std::unique_ptr<VideoDecoder> androidVideoDecoder(const Track& track);
std::unique_ptr<AudioDecoder> androidAudioDecoder(const Track& track);
std::unique_ptr<VideoEncoder> androidVideoEncoder(Codec codec);
std::unique_ptr<AudioEncoder> androidAudioEncoder(Codec codec);
#endif
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_VIDEO_WEB)
std::unique_ptr<VideoDecoder> webVideoDecoder(const Track& track);   // asynchronous (VideoDecoder::collect)
std::unique_ptr<VideoEncoder> webVideoEncoder(Codec codec);           // asynchronous (VideoEncoder::collect)
std::unique_ptr<AudioEncoder> webAudioEncoder(Codec codec);
#endif
#if defined(_WIN32) && defined(AIVERSE_VIDEO_WINDOWS)
std::unique_ptr<VideoDecoder> windowsVideoDecoder(const Track& track);
std::unique_ptr<AudioDecoder> windowsAudioDecoder(const Track& track);
std::unique_ptr<VideoEncoder> windowsVideoEncoder(Codec codec);
std::unique_ptr<AudioEncoder> windowsAudioEncoder(Codec codec);
#endif

} // namespace aiverse::video
