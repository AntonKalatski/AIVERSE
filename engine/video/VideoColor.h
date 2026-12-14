// REEL video color conversion, the CPU reference (docs/video.md).
//
// YUV (BT.601 / BT.709, limited or full range, NV12 or I420) to RGBA8, and RGBA8 to NV12 for encoders, and the
// 2x2 box halving of RGBA8 pictures that clip recording uses to fit large frames (video.rgba_halve).
// Integer arithmetic only (coefficients in 1/16384 units, round half up, clamp), so the GPU twin in
// GpuVideoColor.h produces the same bits; it is listed as BitExact in engine/compute/ComputeTwinCatalog.h.
//
// Plane layout (shared with the twin): rows top-down; the Y plane stride and the chroma stride are given in
// bytes and are multiples of 4 for GPU buffers (yuvStride()). Chroma is sampled at 2x2 (4:2:0). Pixels past the
// right/bottom image edge (row padding, odd sizes) repeat the last column/row.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::video {

enum class YuvMatrix : uint8_t { Bt601, Bt709 };
enum class YuvRange : uint8_t { Limited, Full };
enum class YuvLayout : uint8_t { Nv12, I420 };

struct YuvColorSpace {
    YuvMatrix matrix = YuvMatrix::Bt709;
    YuvRange range = YuvRange::Limited;
    friend bool operator==(const YuvColorSpace&, const YuvColorSpace&) = default;
};

// Integer coefficients in 1/16384 units; the GPU twin receives exactly these numbers as uniforms.
struct YuvToRgbCoefficients {
    int32_t yOffset, yScale;       // Y' = (Y - yOffset) * yScale
    int32_t rv, gu, gv, bu;        // R += rv*V', G -= gu*U' + gv*V', B += bu*U' (U', V' centred on 128)
};
struct RgbToYuvCoefficients {
    int32_t yr, yg, yb, yOffset;   // Y = (yr*R + yg*G + yb*B) / 16384 + yOffset
    int32_t ur, ug, ub;            // U = (ur*R + ug*G + ub*B) / 16384 + 128
    int32_t vr, vg, vb;            // V = (vr*R + vg*G + vb*B) / 16384 + 128
};

inline constexpr int kYuvShift = 14;
inline constexpr int32_t kYuvOne = 1 << kYuvShift;

namespace color_detail {
constexpr int32_t q(double v) { return int32_t(v * double(kYuvOne) + (v < 0 ? -0.5 : 0.5)); }
struct Matrix { double kr, kb; };
constexpr Matrix matrix(YuvMatrix m) { return m == YuvMatrix::Bt601 ? Matrix{0.299, 0.114} : Matrix{0.2126, 0.0722}; }
}

constexpr YuvToRgbCoefficients yuvToRgbCoefficients(YuvColorSpace cs) {
    const auto m = color_detail::matrix(cs.matrix);
    const double kg = 1.0 - m.kr - m.kb;
    const bool limited = cs.range == YuvRange::Limited;
    const double ys = limited ? 255.0 / 219.0 : 1.0, cs255 = limited ? 255.0 / 224.0 : 1.0;
    using color_detail::q;
    return {limited ? 16 : 0, q(ys),
            q(2.0 * (1.0 - m.kr) * cs255),
            q(2.0 * (1.0 - m.kb) * m.kb / kg * cs255),
            q(2.0 * (1.0 - m.kr) * m.kr / kg * cs255),
            q(2.0 * (1.0 - m.kb) * cs255)};
}

constexpr RgbToYuvCoefficients rgbToYuvCoefficients(YuvColorSpace cs) {
    const auto m = color_detail::matrix(cs.matrix);
    const double kg = 1.0 - m.kr - m.kb;
    const bool limited = cs.range == YuvRange::Limited;
    const double ys = limited ? 219.0 / 255.0 : 1.0, c = limited ? 224.0 / 255.0 : 1.0;
    using color_detail::q;
    return {q(m.kr * ys), q(kg * ys), q(m.kb * ys), limited ? 16 : 0,
            q(-0.5 * m.kr / (1.0 - m.kb) * c), q(-0.5 * kg / (1.0 - m.kb) * c), q(0.5 * c),
            q(0.5 * c), q(-0.5 * kg / (1.0 - m.kr) * c), q(-0.5 * m.kb / (1.0 - m.kr) * c)};
}

// Byte stride rounded up to a multiple of 4 (one GPU word holds four samples).
constexpr int yuvStride(int bytesPerRow) { return (bytesPerRow + 3) & ~3; }
constexpr int chromaWidth(int width) { return (width + 1) / 2; }
constexpr int chromaHeight(int height) { return (height + 1) / 2; }

// A 4:2:0 image in CPU memory. Nv12: plane 1 holds interleaved U,V (stride >= 2*chromaWidth), plane 2 unused.
// I420: plane 1 = U, plane 2 = V (stride >= chromaWidth).
struct YuvImage {
    int width = 0, height = 0;
    YuvLayout layout = YuvLayout::Nv12;
    YuvColorSpace colorSpace{};
    int strideY = 0, strideC = 0;
    std::vector<uint8_t> y, u, v;   // Nv12 uses y and u (UV interleaved)

    bool valid() const {
        if (width <= 0 || height <= 0 || strideY < width) return false;
        const int cw = chromaWidth(width), ch = chromaHeight(height);
        if (y.size() < size_t(strideY) * size_t(height)) return false;
        if (layout == YuvLayout::Nv12) return strideC >= 2 * cw && u.size() >= size_t(strideC) * size_t(ch);
        return strideC >= cw && u.size() >= size_t(strideC) * size_t(ch) && v.size() >= size_t(strideC) * size_t(ch);
    }
    static YuvImage allocate(int w, int h, YuvLayout layout, YuvColorSpace cs) {
        YuvImage img;
        img.width = w; img.height = h; img.layout = layout; img.colorSpace = cs;
        img.strideY = yuvStride(w);
        img.strideC = yuvStride(layout == YuvLayout::Nv12 ? 2 * chromaWidth(w) : chromaWidth(w));
        img.y.assign(size_t(img.strideY) * size_t(h), 0);
        img.u.assign(size_t(img.strideC) * size_t(chromaHeight(h)), 128);
        if (layout == YuvLayout::I420) img.v.assign(img.u.size(), 128);
        return img;
    }
};

inline uint8_t clampByte(int32_t v) { return uint8_t(std::clamp(v, 0, 255)); }

// One pixel; rounding: (sum + 8192) >> 14 (arithmetic shift, identical in GLSL/MSL).
inline uint32_t yuvToRgbaPixel(int32_t y, int32_t u, int32_t v, const YuvToRgbCoefficients& k) {
    const int32_t yy = (y - k.yOffset) * k.yScale, uu = u - 128, vv = v - 128;
    const int32_t half = kYuvOne / 2;
    const uint32_t r = clampByte((yy + k.rv * vv + half) >> kYuvShift);
    const uint32_t g = clampByte((yy - k.gu * uu - k.gv * vv + half) >> kYuvShift);
    const uint32_t b = clampByte((yy + k.bu * uu + half) >> kYuvShift);
    return r | (g << 8) | (b << 16) | 0xff000000u;
}

// YUV 4:2:0 -> tightly packed RGBA8 (little-endian R,G,B,A bytes), nearest chroma sample.
inline bool yuvToRgba(const YuvImage& img, std::span<uint32_t> rgba) {
    if (!img.valid() || rgba.size() < size_t(img.width) * size_t(img.height)) return false;
    const auto k = yuvToRgbCoefficients(img.colorSpace);
    for (int py = 0; py < img.height; ++py) {
        const uint8_t* yr = img.y.data() + size_t(py) * size_t(img.strideY);
        const size_t crow = size_t(py / 2) * size_t(img.strideC);
        for (int px = 0; px < img.width; ++px) {
            int32_t u, v;
            if (img.layout == YuvLayout::Nv12) { u = img.u[crow + size_t(px / 2) * 2]; v = img.u[crow + size_t(px / 2) * 2 + 1]; }
            else { u = img.u[crow + size_t(px / 2)]; v = img.v[crow + size_t(px / 2)]; }
            rgba[size_t(py) * size_t(img.width) + size_t(px)] = yuvToRgbaPixel(yr[px], u, v, k);
        }
    }
    return true;
}

namespace color_detail {
inline uint32_t texel(std::span<const uint32_t> rgba, int w, int h, int x, int y) {
    return rgba[size_t(std::min(y, h - 1)) * size_t(w) + size_t(std::min(x, w - 1))];
}
inline int32_t lumaOf(uint32_t p, const RgbToYuvCoefficients& k) {
    const int32_t r = int32_t(p & 255u), g = int32_t((p >> 8) & 255u), b = int32_t((p >> 16) & 255u);
    return std::clamp(((k.yr * r + k.yg * g + k.yb * b + kYuvOne / 2) >> kYuvShift) + k.yOffset, 0, 255);
}
}

// RGBA8 -> NV12. Every byte of both planes is written, including row padding (edge repeat), so CPU and GPU
// outputs compare byte for byte. Chroma: sum of the 2x2 block in 1/16384 units, then (sum + 2*16384) >> 16.
inline bool rgbaToNv12(std::span<const uint32_t> rgba, int w, int h, YuvImage& out) {
    if (w <= 0 || h <= 0 || rgba.size() < size_t(w) * size_t(h)) return false;
    const YuvColorSpace cs = out.colorSpace;
    out = YuvImage::allocate(w, h, YuvLayout::Nv12, cs);
    const auto k = rgbToYuvCoefficients(cs);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < out.strideY; ++x)
            out.y[size_t(y) * size_t(out.strideY) + size_t(x)] = uint8_t(color_detail::lumaOf(color_detail::texel(rgba, w, h, x, y), k));
    const int ch = chromaHeight(h);
    for (int cy = 0; cy < ch; ++cy)
        for (int b = 0; b < out.strideC; ++b) {
            const int cx = b / 2;
            int32_t su = 0, sv = 0;
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx) {
                    const uint32_t p = color_detail::texel(rgba, w, h, cx * 2 + dx, cy * 2 + dy);
                    const int32_t r = int32_t(p & 255u), g = int32_t((p >> 8) & 255u), bl = int32_t((p >> 16) & 255u);
                    su += k.ur * r + k.ug * g + k.ub * bl;
                    sv += k.vr * r + k.vg * g + k.vb * bl;
                }
            const int32_t s = (b & 1) ? sv : su;
            out.u[size_t(cy) * size_t(out.strideC) + size_t(b)] = clampByte(((s + 2 * kYuvOne) >> (kYuvShift + 2)) + 128);
        }
    return true;
}

// RGBA8 -> half size (2x2 box, per channel (a+b+c+d+2)>>2, alpha included). The output is ceil(w/2) x ceil(h/2);
// past the right/bottom edge the last column/row repeats (odd sizes). Integer only: the twin in GpuVideoColor.h
// matches bit for bit (video.rgba_halve).
inline uint32_t halvePixel(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t out = 0;
    for (uint32_t s = 0; s < 32; s += 8) {
        const uint32_t sum = ((a >> s) & 255u) + ((b >> s) & 255u) + ((c >> s) & 255u) + ((d >> s) & 255u);
        out |= ((sum + 2u) >> 2) << s;
    }
    return out;
}
inline bool rgbaHalve(std::span<const uint32_t> rgba, int w, int h, std::vector<uint32_t>& out) {
    if (w <= 0 || h <= 0 || rgba.size() < size_t(w) * size_t(h)) return false;
    const int ow = (w + 1) / 2, oh = (h + 1) / 2;
    out.resize(size_t(ow) * size_t(oh));
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            using color_detail::texel;
            out[size_t(y) * size_t(ow) + size_t(x)] = halvePixel(texel(rgba, w, h, 2 * x, 2 * y), texel(rgba, w, h, 2 * x + 1, 2 * y),
                                                                 texel(rgba, w, h, 2 * x, 2 * y + 1), texel(rgba, w, h, 2 * x + 1, 2 * y + 1));
        }
    return true;
}

} // namespace aiverse::video
