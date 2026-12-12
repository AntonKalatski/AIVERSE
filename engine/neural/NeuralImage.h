// SYNAPSE N5: image-to-image networks (upscale, denoise) over RGBA8 images, tiled.
//
// The model takes [1, 3, H, W] RGB in [0, 1] with dynamic H and W and returns [1, 3, sH, sW] (s = 1 for denoisers,
// 2 for tools/neural/train_upscaler.py models). The image is cut into square tiles with a halo (edge pixels
// clamped), every tile runs through one NeuralSession (CPU reference or GPU twin, SessionOptions::backend) and the
// core of each output tile is written back, so memory stays bounded for any image size. Alpha is resampled
// bilinearly. Uses: texture and screenshot upscaling in tools and bakes, video frames, render targets read back.
// Presentation data: float mode, tolerance-checked twins.
#pragma once
#include "engine/neural/NeuralSession.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::neural {

struct ImageRGBA8 {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels;   // width * height * 4
};

struct ImageFilterOptions {
    uint32_t tile = 128;   // core tile size in input pixels
    uint32_t halo = 8;     // context on each side (>= the network's receptive radius)
    SessionOptions session;   // backend / device; input shapes are set by the filter
};

class NeuralImageFilter {
public:
    bool load(const NeuralModel& model, const ImageFilterOptions& options, std::string& error);
    bool loadFile(const std::string& path, const ImageFilterOptions& options, std::string& error);
    uint32_t scale() const { return scale_; }
    bool apply(const ImageRGBA8& in, ImageRGBA8& out, std::string& error);
    uint32_t tilesRun() const { return tiles_; }

private:
    NeuralModel model_;
    ImageFilterOptions options_;
    NeuralSession session_;
    std::string input_, output_;
    uint32_t scale_ = 0, tiles_ = 0;
};

// Bilinear resample (half-pixel centres, clamped edges): baseline and alpha path.
ImageRGBA8 resizeBilinear(const ImageRGBA8& in, uint32_t width, uint32_t height);
// Peak signal-to-noise ratio over RGB, dB.
double psnrRgb(const ImageRGBA8& a, const ImageRGBA8& b);
// Binary PPM (P6, 8-bit) read / write for tests and tools.
bool readPpm(const std::vector<uint8_t>& bytes, ImageRGBA8& out);
std::vector<uint8_t> writePpm(const ImageRGBA8& image);

} // namespace aiverse::neural
