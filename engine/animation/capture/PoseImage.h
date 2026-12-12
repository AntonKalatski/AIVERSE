#pragma once
// MIMIC (video mocap) — image side of top-down pose estimation: the person crop, the model input tensor and the
// decoding of the model output back to image pixels. Model independent (no neural runtime here); the network itself
// runs in SYNAPSE (NeuralPoseEstimator.h).
//
//   cropToTensor   crop box (display pixels, any rotation of the stored picture) → NCHW float tensor, bilinear,
//                  pixels outside the picture are 0 before normalisation, (v - mean) / std per channel, RGB or BGR.
//   decodeHeatmaps (K, H, W) heatmaps → argmax per keypoint (first maximum), quarter-pixel step toward the larger
//                  neighbour (HRNet / ViTPose convention), score = peak value.
//   decodeSimcc    (K, Wx) + (K, Hy) 1D classifications (RTMPose / RTMW) → argmax / split ratio, score = the
//                  smaller of the two peaks.
//   boxFromKeypoints  next frame's crop from this frame's confident keypoints (tracking without a detector).
// Coordinates: display pixels, rows top-down (as estimators report them); toCaptureFrame flips Y for image tracks.
// Pixel centres are at integer coordinates; tensor pixel u has its centre at display x = cx - w / 2 + (u + 0.5) * w / W.
//
// GPU twins: GpuPoseImage.h (crop, both decoders; tolerance / exact argmax).
#include "CaptureSkeleton.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aiverse::animation::capture {

// One picture as the decoder delivers it: RGBA8 words (R in the low byte), rows top-down, plus the display rotation
// (clockwise degrees: 0, 90, 180, 270) that turns the stored picture upright.
struct ImageView {
    const uint32_t* rgba = nullptr;
    int width = 0, height = 0;   // stored size
    int rotation = 0;
    int64_t ptsUs = 0;
    int displayWidth() const { return rotation == 90 || rotation == 270 ? height : width; }
    int displayHeight() const { return rotation == 90 || rotation == 270 ? width : height; }
};

struct CropBox {
    float cx = 0, cy = 0, w = 0, h = 0;   // display pixels
    bool valid() const { return w > 0 && h > 0; }
};

struct TensorSpec {
    int width = 192, height = 256;                        // model input (W, H)
    std::array<float, 3> mean{123.675f, 116.28f, 103.53f}; // ImageNet in 0..255 (mmpose / RTMPose)
    std::array<float, 3> stdev{58.395f, 57.12f, 57.375f};
    bool bgr = false;                                      // channel 0 = blue
};

// Grows the box to the tensor aspect (W / H) and scales it by `padding` (mmpose top-down: 1.25).
inline CropBox fitAspect(CropBox b, float aspect, float padding = 1.f) {
    if (b.w > b.h * aspect) b.h = b.w / aspect;
    else b.w = b.h * aspect;
    b.w *= padding; b.h *= padding;
    return b;
}
inline CropBox fullFrameBox(const ImageView& img, const TensorSpec& t) {
    const CropBox b{0.5f * float(img.displayWidth()) - 0.5f, 0.5f * float(img.displayHeight()) - 0.5f, float(img.displayWidth()),
                    float(img.displayHeight())};
    return fitAspect(b, float(t.width) / float(t.height), 1.f);
}

// Bounding box of the keypoints with confidence >= minConfidence, fitted and padded; invalid with fewer than minPoints.
inline CropBox boxFromKeypoints(const std::vector<float3>& points, const std::vector<float>& confidence, float minConfidence,
                                int minPoints, const TensorSpec& t, float padding = 1.25f) {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    int n = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        if (i >= confidence.size() || confidence[i] < minConfidence) continue;
        x0 = std::min(x0, points[i].x); x1 = std::max(x1, points[i].x);
        y0 = std::min(y0, points[i].y); y1 = std::max(y1, points[i].y);
        ++n;
    }
    if (n < minPoints || x1 <= x0 || y1 <= y0) return {};
    return fitAspect({0.5f * (x0 + x1), 0.5f * (y0 + y1), x1 - x0, y1 - y0}, float(t.width) / float(t.height), padding);
}

// Stored pixel coordinates of display pixel (xd, yd).
inline void displayToStored(const ImageView& img, float xd, float yd, float& xs, float& ys) {
    switch (img.rotation) {
    case 90: xs = yd; ys = float(img.height - 1) - xd; break;
    case 180: xs = float(img.width - 1) - xd; ys = float(img.height - 1) - yd; break;
    case 270: xs = float(img.width - 1) - yd; ys = xd; break;
    default: xs = xd; ys = yd; break;
    }
}

inline float pixelChannel(const ImageView& img, int x, int y, int c) {
    if (x < 0 || y < 0 || x >= img.width || y >= img.height) return 0.f;
    return float((img.rgba[size_t(y) * size_t(img.width) + size_t(x)] >> (8 * c)) & 0xffu);
}

// Bilinear sample of channel c (0 = R) at display coordinates; outside the picture = 0.
inline float sampleDisplay(const ImageView& img, float xd, float yd, int c) {
    float xs, ys;
    displayToStored(img, xd, yd, xs, ys);
    const float fx0 = std::floor(xs), fy0 = std::floor(ys);
    const int x0 = int(fx0), y0 = int(fy0);
    const float ax = xs - fx0, ay = ys - fy0;
    const float a = pixelChannel(img, x0, y0, c), b = pixelChannel(img, x0 + 1, y0, c);
    const float d = pixelChannel(img, x0, y0 + 1, c), e = pixelChannel(img, x0 + 1, y0 + 1, c);
    const float top = a + (b - a) * ax, bot = d + (e - d) * ax;
    return top + (bot - top) * ay;
}

// Tensor pixel (u, v) → display pixel.
inline float tensorToDisplayX(const CropBox& b, const TensorSpec& t, float u) { return b.cx - 0.5f * b.w + (u + 0.5f) * b.w / float(t.width); }
inline float tensorToDisplayY(const CropBox& b, const TensorSpec& t, float v) { return b.cy - 0.5f * b.h + (v + 0.5f) * b.h / float(t.height); }

// NCHW tensor (3 x H x W floats) of the crop.
inline void cropToTensor(const ImageView& img, const CropBox& box, const TensorSpec& t, float* out) {
    const size_t plane = size_t(t.width) * size_t(t.height);
    for (int v = 0; v < t.height; ++v)
        for (int u = 0; u < t.width; ++u) {
            const float xd = tensorToDisplayX(box, t, float(u)), yd = tensorToDisplayY(box, t, float(v));
            for (int c = 0; c < 3; ++c) {
                const int src = t.bgr ? 2 - c : c;
                out[size_t(c) * plane + size_t(v) * size_t(t.width) + size_t(u)] =
                    (sampleDisplay(img, xd, yd, src) - t.mean[size_t(src)]) / t.stdev[size_t(src)];
            }
        }
}

struct DecodedKeypoint { float u = 0, v = 0, score = 0; };   // tensor pixels

inline std::vector<DecodedKeypoint> decodeHeatmaps(const float* hm, int K, int H, int W, const TensorSpec& t) {
    std::vector<DecodedKeypoint> out(size_t(std::max(K, 0)));
    const size_t plane = size_t(W) * size_t(H);
    for (int k = 0; k < K; ++k) {
        const float* m = hm + size_t(k) * plane;
        size_t best = 0;
        for (size_t i = 1; i < plane; ++i) if (m[i] > m[best]) best = i;
        const int x = int(best % size_t(W)), y = int(best / size_t(W));
        float fx = float(x), fy = float(y);
        if (x > 0 && x < W - 1) { const float d = m[best + 1] - m[best - 1]; fx += d > 0 ? 0.25f : (d < 0 ? -0.25f : 0.f); }
        if (y > 0 && y < H - 1) { const float d = m[best + size_t(W)] - m[best - size_t(W)]; fy += d > 0 ? 0.25f : (d < 0 ? -0.25f : 0.f); }
        out[size_t(k)] = {(fx + 0.5f) * float(t.width) / float(W) - 0.5f, (fy + 0.5f) * float(t.height) / float(H) - 0.5f, m[best]};
    }
    return out;
}

inline std::vector<DecodedKeypoint> decodeSimcc(const float* sx, const float* sy, int K, int Wx, int Hy, float ratio) {
    std::vector<DecodedKeypoint> out(size_t(std::max(K, 0)));
    for (int k = 0; k < K; ++k) {
        const float* a = sx + size_t(k) * size_t(Wx);
        const float* b = sy + size_t(k) * size_t(Hy);
        int bx = 0, by = 0;
        for (int i = 1; i < Wx; ++i) if (a[i] > a[bx]) bx = i;
        for (int i = 1; i < Hy; ++i) if (b[i] > b[by]) by = i;
        out[size_t(k)] = {float(bx) / ratio, float(by) / ratio, std::min(a[bx], b[by])};
    }
    return out;
}

} // namespace aiverse::animation::capture
