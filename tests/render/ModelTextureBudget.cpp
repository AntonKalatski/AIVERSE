// Model texture budget (engine/render/ModelTextureBudget.h, issue #484): RGBA8 images are halved before upload
// until the estimate fits, compressed images are kept and reported, the colour of a flat image is preserved.
#include "engine/render/ModelTextureBudget.h"
#include <cassert>
#include <cstdio>

using namespace aiverse::render;

static Image rgba(const char* name, int w, int h, uint8_t value) {
    Image img; img.name = name; img.width = w; img.height = h;
    img.rgba.assign(size_t(w) * size_t(h) * 4u, value);
    return img;
}

int main() {
    Model m;
    m.images.push_back(rgba("albedo.png", 2048, 2048, 200));
    m.images.push_back(rgba("normal.png", 1024, 512, 128));
    m.images.push_back(rgba("mask.png", 64, 64, 255));
    Image blocks; blocks.name = "rock_bc7.ktx2"; blocks.width = 1024; blocks.height = 1024;
    blocks.compressed = std::make_shared<CompressedImage>();
    blocks.compressed->levels.push_back(std::vector<uint8_t>(1024 * 1024));
    m.images.push_back(blocks);

    // Measure only.
    const auto measured = applyModelTextureBudget({&m}, 0);
    auto mipped = [](uint64_t w, uint64_t h) { const uint64_t b = w * h * 4; return b + b / 3; };
    const uint64_t before = mipped(2048, 2048) + mipped(1024, 512) + mipped(64, 64) + 1024 * 1024;
    assert(measured.estimatedBytesBefore == before && measured.estimatedBytesAfter == before);
    assert(measured.reduced == 0 && measured.compressedKept == 1 && measured.reason.empty());
    assert(measured.largest.front().name == "albedo.png");

    // 8 MiB: the 2048 image must come down; the compressed 1 MiB stays.
    const auto r = applyModelTextureBudget({&m}, 8ull << 20);
    assert(r.estimatedBytesAfter <= 8ull << 20);
    assert(r.reduced >= 1 && r.maxDimension > 0 && r.maxDimension < 2048);
    assert(m.images[0].width <= r.maxDimension && m.images[0].rgba.size() == size_t(m.images[0].width) * m.images[0].height * 4);
    assert(m.images[0].rgba[0] == 200 && m.images[0].rgba.back() == 200);   // a flat colour stays the same
    assert(m.images[2].width == 64);                                         // small images untouched
    assert(m.images[3].compressed && m.images[3].width == 1024);
    assert(r.largest.front().sourceWidth >= r.largest.front().width);

    // Impossible budget: reduced down to 64 px, still over (compressed image), and says so.
    const auto tight = applyModelTextureBudget({&m}, 1);
    assert(tight.maxDimension == 64 && tight.reason.find("over budget") == 0);

    // Odd sizes halve with edge repeat.
    int w = 0, h = 0;
    const auto half = halveRgba8(std::vector<uint8_t>(3 * 3 * 4, 10), 3, 3, w, h);
    assert(w == 2 && h == 2 && half.size() == 16 && half[0] == 10);
    std::puts("model texture budget passed");
    return 0;
}
