// SYNAPSE N5: tiled image filter. The network math runs in NeuralSession (NeuralOps.h, GPU twin GpuNeural.h); this
// file is tiling, format conversion and file I/O (control code), outside the GPU twin rule.
#include "engine/neural/NeuralImage.h"

#include "engine/neural/OnnxReader.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>

namespace aiverse::neural {

bool NeuralImageFilter::loadFile(const std::string& path, const ImageFilterOptions& options, std::string& error) {
    NeuralModel m;
    if (!loadOnnxFile(path, m, error)) return false;
    return load(m, options, error);
}

bool NeuralImageFilter::load(const NeuralModel& model, const ImageFilterOptions& options, std::string& error) {
    model_ = model;
    options_ = options;
    scale_ = 0;
    if (model_.inputs.size() != 1 || model_.outputs.empty()) { error = "image model needs one input and one output"; return false; }
    const Shape& in = model_.inputs[0].shape;
    if (in.size() != 4 || (in[1] != 3 && in[1] != -1)) { error = "image model input must be [1, 3, H, W]"; return false; }
    if (options_.tile == 0) { error = "tile size must be positive"; return false; }
    input_ = model_.inputs[0].name;
    output_ = model_.outputs[0].name;
    const int64_t side = options_.tile + 2 * options_.halo;
    SessionOptions so = options_.session;
    so.inputShapes = {{input_, Shape{1, 3, side, side}}};
    if (!session_.create(model_, so, error)) return false;
    const Shape* out = session_.outputShape(output_);
    if (!out || out->size() != 4 || (*out)[1] != 3 || (*out)[2] != (*out)[3] || (*out)[2] % side != 0) {
        error = "image model output must be [1, 3, s*H, s*W]";
        return false;
    }
    scale_ = uint32_t((*out)[2] / side);
    return true;
}

bool NeuralImageFilter::apply(const ImageRGBA8& in, ImageRGBA8& out, std::string& error) {
    if (!scale_) { error = "no model loaded"; return false; }
    if (in.width == 0 || in.height == 0 || in.pixels.size() != size_t(in.width) * in.height * 4) { error = "bad image"; return false; }
    const uint32_t s = scale_, T = options_.tile, H = options_.halo, side = T + 2 * H, oside = side * s;
    out = resizeBilinear(in, in.width * s, in.height * s);   // alpha (and a fallback for nothing else)
    std::span<float> x = session_.input(input_);
    const size_t plane = size_t(side) * side, oplane = size_t(oside) * oside;
    tiles_ = 0;
    for (uint32_t ty = 0; ty < in.height; ty += T) {
        for (uint32_t tx = 0; tx < in.width; tx += T) {
            for (uint32_t y = 0; y < side; ++y) {
                const int64_t sy = std::clamp<int64_t>(int64_t(ty) + y - H, 0, in.height - 1);
                for (uint32_t xx = 0; xx < side; ++xx) {
                    const int64_t sx = std::clamp<int64_t>(int64_t(tx) + xx - H, 0, in.width - 1);
                    const uint8_t* p = &in.pixels[(size_t(sy) * in.width + size_t(sx)) * 4];
                    for (int c = 0; c < 3; ++c) x[c * plane + size_t(y) * side + xx] = float(p[c]) / 255.f;
                }
            }
            if (!session_.run()) { error = session_.lastError(); return false; }
            std::span<const float> y = session_.output(output_);
            const uint32_t w = std::min(T, in.width - tx) * s, h = std::min(T, in.height - ty) * s;
            for (uint32_t oy = 0; oy < h; ++oy) {
                for (uint32_t ox = 0; ox < w; ++ox) {
                    uint8_t* q = &out.pixels[((size_t(ty) * s + oy) * out.width + size_t(tx) * s + ox) * 4];
                    const size_t src = size_t(H * s + oy) * oside + H * s + ox;
                    for (int c = 0; c < 3; ++c)
                        q[c] = uint8_t(std::lround(std::clamp(y[c * oplane + src], 0.f, 1.f) * 255.f));
                }
            }
            ++tiles_;
        }
    }
    return true;
}

ImageRGBA8 resizeBilinear(const ImageRGBA8& in, uint32_t width, uint32_t height) {
    ImageRGBA8 out;
    out.width = width;
    out.height = height;
    out.pixels.resize(size_t(width) * height * 4);
    auto axis = [](uint32_t o, uint32_t outSize, uint32_t inSize, uint32_t& i0, uint32_t& i1, float& f) {
        const float c = std::clamp((float(o) + .5f) * float(inSize) / float(outSize) - .5f, 0.f, float(inSize - 1));
        i0 = uint32_t(c);
        i1 = std::min(i0 + 1, inSize - 1);
        f = c - float(i0);
    };
    for (uint32_t y = 0; y < height; ++y) {
        uint32_t y0, y1; float fy;
        axis(y, height, in.height, y0, y1, fy);
        for (uint32_t x = 0; x < width; ++x) {
            uint32_t x0, x1; float fx;
            axis(x, width, in.width, x0, x1, fx);
            for (int c = 0; c < 4; ++c) {
                auto at = [&](uint32_t yy, uint32_t xx) { return float(in.pixels[(size_t(yy) * in.width + xx) * 4 + c]); };
                const float v = (at(y0, x0) * (1 - fx) + at(y0, x1) * fx) * (1 - fy) + (at(y1, x0) * (1 - fx) + at(y1, x1) * fx) * fy;
                out.pixels[(size_t(y) * width + x) * 4 + c] = uint8_t(std::lround(std::clamp(v, 0.f, 255.f)));
            }
        }
    }
    return out;
}

double psnrRgb(const ImageRGBA8& a, const ImageRGBA8& b) {
    if (a.width != b.width || a.height != b.height || a.pixels.empty()) return 0;
    double se = 0;
    for (size_t i = 0; i < a.pixels.size(); ++i) {
        if (i % 4 == 3) continue;
        const double d = double(a.pixels[i]) - double(b.pixels[i]);
        se += d * d;
    }
    const double mse = se / (double(a.width) * a.height * 3);
    return mse <= 0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

bool readPpm(const std::vector<uint8_t>& b, ImageRGBA8& out) {
    size_t p = 0;
    auto token = [&]() -> std::string {
        while (p < b.size()) {
            if (b[p] == '#') { while (p < b.size() && b[p] != '\n') ++p; }
            else if (std::isspace(b[p])) ++p;
            else break;
        }
        std::string t;
        while (p < b.size() && !std::isspace(b[p])) t += char(b[p++]);
        return t;
    };
    if (token() != "P6") return false;
    const long w = std::strtol(token().c_str(), nullptr, 10), h = std::strtol(token().c_str(), nullptr, 10),
               maxv = std::strtol(token().c_str(), nullptr, 10);
    ++p;   // single whitespace after maxval
    if (w <= 0 || h <= 0 || maxv != 255 || b.size() < p + size_t(w) * h * 3) return false;
    out.width = uint32_t(w);
    out.height = uint32_t(h);
    out.pixels.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        for (int c = 0; c < 3; ++c) out.pixels[i * 4 + c] = b[p + i * 3 + c];
        out.pixels[i * 4 + 3] = 255;
    }
    return true;
}

std::vector<uint8_t> writePpm(const ImageRGBA8& im) {
    const std::string head = "P6\n" + std::to_string(im.width) + " " + std::to_string(im.height) + "\n255\n";
    std::vector<uint8_t> out(head.begin(), head.end());
    for (size_t i = 0; i < size_t(im.width) * im.height; ++i)
        for (int c = 0; c < 3; ++c) out.push_back(im.pixels[i * 4 + c]);
    return out;
}

} // namespace aiverse::neural
