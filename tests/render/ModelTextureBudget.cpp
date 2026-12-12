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
    // Shared ledger: main model first, then an addition; the cap only goes down and later models start from it.
    Model main; main.images.push_back(rgba("hall.png", 2048, 2048, 50));
    Model extra; extra.images.push_back(rgba("crate.png", 2048, 2048, 60)); extra.images.push_back(rgba("tiny.png", 32, 32, 1));
    ModelTextureBudgetLedger ledger; ledger.budgetBytes = 12ull << 20;
    const auto a = ledger.apply(main, "main");
    assert(a.reduced == 1 && main.images[0].width == 1024);                 // 21.3 MiB -> 5.3 MiB fits 12
    const auto b = ledger.apply(extra, "extra");
    const auto totals = ledger.totals();
    assert(totals.models.size() == 2 && totals.images == 3);
    assert(b.reduced == 1 && extra.images[0].width <= 1024 && extra.images[1].width == 32);   // starts at the cap
    assert(totals.used <= 12ull << 20 && !totals.overBudget && totals.cap <= 1024);
    // A ledger whose budget fits after reduction: the cap carries to the next model.
    Model m1; m1.images.push_back(rgba("a.png", 1024, 1024, 9));
    Model m2; m2.images.push_back(rgba("b.png", 1024, 1024, 9));
    ModelTextureBudgetLedger fair; fair.budgetBytes = 2ull << 20;
    fair.apply(m1, "a"); fair.apply(m2, "b");
    assert(m1.images[0].width <= 512 && m2.images[0].width <= m1.images[0].width);
    assert(fair.totals().used <= 2ull << 20 && !fair.totals().overBudget);
    // Measure-only ledger changes nothing.
    Model m3; m3.images.push_back(rgba("c.png", 1024, 1024, 9));
    ModelTextureBudgetLedger measure; measure.apply(m3, "c");
    assert(m3.images[0].width == 1024 && measure.totals().reduced == 0);
    // Automatic web budget.
    assert(autoTextureBudgetMiB(2, false) == 128 && autoTextureBudgetMiB(4, true) == 256 && autoTextureBudgetMiB(8, false) == 0);
    assert(autoTextureBudgetMiB(0, true) == 256 && autoTextureBudgetMiB(0, false) == 0);
    std::puts("model texture budget passed");
    return 0;
}
