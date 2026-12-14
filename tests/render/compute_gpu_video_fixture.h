#pragma once
#include "compute_gpu_common.h"
#include "engine/video/GpuVideoColor.h"

// REEL color conversion twins (engine/video/GpuVideoColor.h) against the CPU reference (VideoColor.h):
// video.yuv_to_rgb (NV12 and I420, all four color spaces), video.rgb_to_nv12 and video.rgba_halve, bit for bit, including odd
// sizes and padded strides.
namespace aiverse::computegpu::test {
namespace video_color {
using namespace aiverse::video;

inline std::vector<uint32_t> packBytes(const std::vector<uint8_t>& bytes) {
    std::vector<uint32_t> words((bytes.size() + 3) / 4, 0u);
    for (size_t i = 0; i < bytes.size(); ++i) words[i / 4] |= uint32_t(bytes[i]) << (8 * (i % 4));
    return words;
}

inline void runCase(gfx::Device& d, GpuVideoColor& gpu, int w, int h, YuvColorSpace cs, uint64_t seed) {
    Rng r(seed);
    // Random RGBA with smooth regions and noise, so chroma averaging sees real variation.
    std::vector<uint32_t> rgba(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t n = uint32_t(r.next());
            const uint32_t R = (uint32_t(x * 255 / std::max(1, w - 1)) + (n & 15u)) & 255u;
            const uint32_t G = (uint32_t(y * 255 / std::max(1, h - 1)) ^ ((n >> 8) & 31u)) & 255u;
            const uint32_t B = (n >> 16) & 255u;
            rgba[size_t(y) * size_t(w) + size_t(x)] = R | (G << 8) | (B << 16) | 0xff000000u;
        }
    // RGBA -> NV12.
    YuvImage want;
    want.colorSpace = cs;
    require(rgbaToNv12(rgba, w, h, want), "CPU rgbaToNv12", d);
    Buffers b(d);
    const auto in = b.upload(rgba);
    const auto ybuf = b.make(want.y.size()), uvbuf = b.make(want.u.size());
    submit(d, [&] { return gpu.rgbaToNv12(d, in, ybuf, uvbuf, w, h, cs); });
    const auto gy = b.read<uint32_t>(ybuf, want.y.size() / 4), guv = b.read<uint32_t>(uvbuf, want.u.size() / 4);
    const auto wy = packBytes(want.y), wuv = packBytes(want.u);
    for (size_t i = 0; i < wy.size(); ++i)
        if (gy[i] != wy[i]) require(false, "GPU rgb_to_nv12 luma word " + std::to_string(i) + " size " + std::to_string(w) + "x" + std::to_string(h), d);
    for (size_t i = 0; i < wuv.size(); ++i)
        if (guv[i] != wuv[i]) require(false, "GPU rgb_to_nv12 chroma word " + std::to_string(i) + " size " + std::to_string(w) + "x" + std::to_string(h), d);

    // RGBA -> half size (2x2 box), odd sizes repeat the last column/row.
    {
        std::vector<uint32_t> half;
        require(rgbaHalve(rgba, w, h, half), "CPU rgbaHalve", d);
        const auto hb = b.make(half.size() * 4);
        submit(d, [&] { return gpu.rgbaHalve(d, in, hb, w, h); });
        const auto got = b.read<uint32_t>(hb, half.size());
        for (size_t i = 0; i < half.size(); ++i)
            if (got[i] != half[i]) require(false, "GPU rgba_halve pixel " + std::to_string(i) + " size " + std::to_string(w) + "x" + std::to_string(h), d);
    }

    // NV12 -> RGBA, and the same picture as I420.
    for (const YuvLayout layout : {YuvLayout::Nv12, YuvLayout::I420}) {
        YuvImage src = want;
        if (layout == YuvLayout::I420) {
            src = YuvImage::allocate(w, h, YuvLayout::I420, cs);
            src.y = want.y;
            for (int cy = 0; cy < chromaHeight(h); ++cy)
                for (int cx = 0; cx < src.strideC; ++cx) {
                    const size_t from = size_t(cy) * size_t(want.strideC) + size_t(std::min(cx, chromaWidth(w) - 1)) * 2;
                    src.u[size_t(cy) * size_t(src.strideC) + size_t(cx)] = want.u[from];
                    src.v[size_t(cy) * size_t(src.strideC) + size_t(cx)] = want.u[from + 1];
                }
        }
        std::vector<uint32_t> cpu(size_t(w) * size_t(h));
        require(yuvToRgba(src, cpu), "CPU yuvToRgba", d);
        std::vector<uint8_t> chroma = src.u;
        if (layout == YuvLayout::I420) chroma.insert(chroma.end(), src.v.begin(), src.v.end());
        const auto ygpu = b.upload(packBytes(src.y)), cgpu = b.upload(packBytes(chroma)), out = b.make(cpu.size() * 4);
        submit(d, [&] { return gpu.yuvToRgba(d, ygpu, cgpu, out, w, h, src.strideY, src.strideC, layout, cs); });
        const auto got = b.read<uint32_t>(out, cpu.size());
        for (size_t i = 0; i < cpu.size(); ++i)
            if (got[i] != cpu[i])
                require(false, std::string("GPU yuv_to_rgb ") + (layout == YuvLayout::Nv12 ? "NV12" : "I420") + " pixel " + std::to_string(i) +
                                   " gpu " + std::to_string(got[i]) + " cpu " + std::to_string(cpu[i]), d);
    }
}
} // namespace video_color

inline void runVideoColor(gfx::Device& d) {
    using namespace aiverse::video;
    GpuVideoColor gpu;
    if (!gpu.initialize(d)) { std::cout << "  video color: GPU kernels unsupported, skipped\n"; return; }
    const YuvColorSpace spaces[] = {{YuvMatrix::Bt601, YuvRange::Limited}, {YuvMatrix::Bt601, YuvRange::Full},
                                    {YuvMatrix::Bt709, YuvRange::Limited}, {YuvMatrix::Bt709, YuvRange::Full}};
    const int sizes[][2] = {{1, 1}, {7, 5}, {37, 21}, {64, 64}, {321, 179}};
    uint64_t seed = 1;
    for (const auto cs : spaces)
        for (const auto& s : sizes) video_color::runCase(d, gpu, s[0], s[1], cs, seed++);
    // More pixels than one dispatch holds (spatial::kMaxGpuQueryEntries): the sliced path.
    video_color::runCase(d, gpu, 2688, 1600, {YuvMatrix::Bt709, YuvRange::Limited}, seed++);
    gpu.shutdown(d);
    std::cout << "  video color: NV12/I420 -> RGBA and RGBA -> NV12, RGBA halving, 4 color spaces x 5 sizes + one sliced 2688x1600 frame, bit-identical\n";
}
} // namespace aiverse::computegpu::test
