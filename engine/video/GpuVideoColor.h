// GPU twin of REEL color conversion (VideoColor.h): Vulkan, GLES 3.1 and Metal from one shader body.
// Integer arithmetic identical to the CPU reference, so the result is bit-identical (BitExact in
// engine/compute/ComputeTwinCatalog.h): video.yuv_to_rgb and video.rgb_to_nv12.
//
// Buffers (uint words, four samples per word, byte 0 in the low bits):
//   yuvToRgba: Y plane, chroma (NV12: interleaved UV; I420: U plane followed by V plane at vOffset bytes), RGBA out.
//   rgbaToNv12: RGBA in, Y plane out (strideY*height bytes), UV out (strideC*chromaHeight bytes).
// Large images are dispatched in slices of at most spatial::kMaxGpuQueryEntries threads (4K frames included).
#pragma once
#include "VideoColor.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <string>

namespace aiverse::video {

struct alignas(16) GpuVideoColorParams {
    std::array<int32_t, 4> dims{};   // width, height, strideY, strideC (bytes)
    std::array<int32_t, 4> a{};      // to RGB: layout (0 NV12, 1 I420), vOffset, yOffset, yScale | to YUV: yr, yg, yb, yOffset
    std::array<int32_t, 4> b{};      // to RGB: rv, gu, gv, bu | to YUV: ur, ug, ub, 0
    std::array<int32_t, 4> c{};      // to RGB: first thread, 0.. | to YUV: vr, vg, vb, first thread
};

namespace gpu_video_color_detail {
inline constexpr char kToRgb[] = R"S(
    uint t=i+uint(p.c.x);
    int w=p.dims.x,h=p.dims.y;
    if(t>=uint(w*h))return;
    int px=int(t%uint(w)),py=int(t/uint(w));
    uint yi=uint(py*p.dims.z+px);
    int Y=int((ylum[yi>>2u]>>((yi&3u)*8u))&255u);
    uint crow=uint((py/2)*p.dims.w);
    uint ui,vi;
    if(p.a.x==0){ui=crow+uint(px/2)*2u;vi=ui+1u;}
    else{ui=crow+uint(px/2);vi=ui+uint(p.a.y);}
    int U=int((chroma[ui>>2u]>>((ui&3u)*8u))&255u)-128;
    int V=int((chroma[vi>>2u]>>((vi&3u)*8u))&255u)-128;
    int yy=(Y-p.a.z)*p.a.w;
    int r=clamp((yy+p.b.x*V+8192)>>14,0,255);
    int g=clamp((yy-p.b.y*U-p.b.z*V+8192)>>14,0,255);
    int b=clamp((yy+p.b.w*U+8192)>>14,0,255);
    rgba[t]=uint(r)|(uint(g)<<8u)|(uint(b)<<16u)|0xff000000u;
)S";
// One thread per output word of the Y plane (4 luma samples).
inline constexpr char kToY[] = R"S(
    uint t=i+uint(p.c.w);
    int w=p.dims.x,h=p.dims.y,sw=p.dims.z/4;
    if(t>=uint(sw*h))return;
    int row=int(t/uint(sw)),x0=int(t%uint(sw))*4;
    uint word=0u;
    for(int k=0;k<4;++k){
        uint q=rgba[uint(min(row,h-1)*w+min(x0+k,w-1))];
        int r=int(q&255u),g=int((q>>8u)&255u),b=int((q>>16u)&255u);
        int Y=clamp(((p.a.x*r+p.a.y*g+p.a.z*b+8192)>>14)+p.a.w,0,255);
        word|=uint(Y)<<uint(8*k);
    }
    ylum[t]=word;
)S";
// One thread per output word of the UV plane (2 interleaved U,V pairs).
inline constexpr char kToUv[] = R"S(
    uint t=i+uint(p.c.w);
    int w=p.dims.x,h=p.dims.y,sw=p.dims.w/4,ch=(h+1)/2;
    if(t>=uint(sw*ch))return;
    int row=int(t/uint(sw)),b0=int(t%uint(sw))*4;
    uint word=0u;
    for(int k=0;k<4;++k){
        int cx=(b0+k)/2;
        int su=0,sv=0;
        for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){
            uint q=rgba[uint(min(row*2+dy,h-1)*w+min(cx*2+dx,w-1))];
            int r=int(q&255u),g=int((q>>8u)&255u),b=int((q>>16u)&255u);
            su+=p.b.x*r+p.b.y*g+p.b.z*b;
            sv+=p.c.x*r+p.c.y*g+p.c.z*b;
        }
        int s=((b0+k)&1)!=0?sv:su;
        int v=clamp(((s+32768)>>16)+128,0,255);
        word|=uint(v)<<uint(8*k);
    }
    chroma[t]=word;
)S";
inline constexpr char kParams[] = "ivec4 dims; ivec4 a; ivec4 b; ivec4 c;";
inline std::string toRgb(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "ylum"}, {"uint", "chroma"}, {"uint", "rgba", false}}, kParams, "", kToRgb);
}
inline std::string toY(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "rgba"}, {"uint", "ylum", false}}, kParams, "", kToY);
}
inline std::string toUv(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "rgba"}, {"uint", "chroma", false}}, kParams, "", kToUv);
}
} // namespace gpu_video_color_detail

class GpuVideoColor {
    spatial::GpuKernelSet set_;
    template<class Slice> static bool sliced(uint32_t total, Slice&& slice) {
        for (uint32_t first = 0; first < total; first += spatial::kMaxGpuQueryEntries)
            if (!slice(first, std::min<uint32_t>(spatial::kMaxGpuQueryEntries, total - first))) return false;
        return true;
    }
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_video_color_detail;
        return set_.initialize(d, {{toRgb(true), toRgb(false), 3}, {toY(true), toY(false), 2}, {toUv(true), toUv(false), 2}},
                               "REEL video color");
    }
    bool ready(const gfx::Device& d) const { return set_.ready(d); }

    // Y/chroma planes as produced by YuvImage (strides multiples of 4) -> one RGBA8 word per pixel.
    bool yuvToRgba(gfx::Device& d, gfx::BufferHandle y, gfx::BufferHandle chroma, gfx::BufferHandle rgba, int width,
                   int height, int strideY, int strideC, YuvLayout layout, YuvColorSpace cs) {
        if (!set_.ready(d) || !d.frameSerial() || width <= 0 || height <= 0 || strideY < width || (strideY & 3) ||
            (strideC & 3) || !spatial::gpuBuffersDistinct({y, chroma, rgba})) return false;
        const int ch = chromaHeight(height);
        const size_t cBytes = size_t(strideC) * size_t(ch) * (layout == YuvLayout::I420 ? 2 : 1);
        using spatial::gpu_query_detail::bufferFits;
        const uint64_t pixels = uint64_t(width) * uint64_t(height);
        if (pixels > 0x7fffffffu || !bufferFits(d, y, size_t(strideY) * size_t(height)) || !bufferFits(d, chroma, cBytes) ||
            !bufferFits(d, rgba, size_t(pixels) * 4)) return false;
        const auto k = yuvToRgbCoefficients(cs);
        GpuVideoColorParams p;
        p.dims = {width, height, strideY, strideC};
        p.a = {layout == YuvLayout::I420 ? 1 : 0, strideC * ch, k.yOffset, k.yScale};
        p.b = {k.rv, k.gu, k.gv, k.bu};
        return sliced(uint32_t(pixels), [&](uint32_t first, uint32_t n) {
            p.c = {int32_t(first), 0, 0, 0};
            return set_.encode(d, 0, {y, chroma, rgba}, &p, sizeof p, n);
        });
    }

    // RGBA8 words -> NV12 planes with strides yuvStride(width) and yuvStride(2*chromaWidth(width)).
    bool rgbaToNv12(gfx::Device& d, gfx::BufferHandle rgba, gfx::BufferHandle y, gfx::BufferHandle uv, int width,
                    int height, YuvColorSpace cs) {
        if (!set_.ready(d) || !d.frameSerial() || width <= 0 || height <= 0 || !spatial::gpuBuffersDistinct({rgba, y, uv}))
            return false;
        const int strideY = yuvStride(width), strideC = yuvStride(2 * chromaWidth(width)), ch = chromaHeight(height);
        using spatial::gpu_query_detail::bufferFits;
        const uint64_t pixels = uint64_t(width) * uint64_t(height);
        if (pixels > 0x7fffffffu || !bufferFits(d, rgba, size_t(pixels) * 4) || !bufferFits(d, y, size_t(strideY) * size_t(height)) ||
            !bufferFits(d, uv, size_t(strideC) * size_t(ch))) return false;
        const auto k = rgbToYuvCoefficients(cs);
        GpuVideoColorParams p;
        p.dims = {width, height, strideY, strideC};
        p.a = {k.yr, k.yg, k.yb, k.yOffset};
        p.b = {k.ur, k.ug, k.ub, 0};
        const bool lum = sliced(uint32_t(strideY / 4) * uint32_t(height), [&](uint32_t first, uint32_t n) {
            p.c = {k.vr, k.vg, k.vb, int32_t(first)};
            return set_.encode(d, 1, {rgba, y}, &p, sizeof p, n);
        });
        return lum && sliced(uint32_t(strideC / 4) * uint32_t(ch), [&](uint32_t first, uint32_t n) {
            p.c = {k.vr, k.vg, k.vb, int32_t(first)};
            return set_.encode(d, 2, {rgba, uv}, &p, sizeof p, n);
        });
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::video
