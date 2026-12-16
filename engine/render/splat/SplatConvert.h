#pragma once
// GPU-TWIN: exempt — one-time authoring filters and unit conversion while
// writing an asset. Clients load the saved result, never reapply these edits.
#include "SplatImport.h"

namespace aiverse::render::splat {

struct SplatConvertOptions {
    SplatBounds crop;               // inclusive, centres in engine metres before alignment
    float minOpacity = 0;
    float scale = 1;                // uniform, also changes the Gaussian standard deviations
    bool alignGround = false;       // centre X/Z and move the lowest retained centre to Y=0

    bool active() const { return crop.valid || minOpacity != 0 || scale != 1 || alignGround; }
};

// Consumes a disposable import result before writeSplatAspl. On failure
// discard this working copy. A successful edit invalidates the old chunks.
inline bool prepareSplatConversion(SplatImportResult& scan, const SplatConvertOptions& options, std::string& error) {
    auto fail = [&](const char* reason) { error = reason; return false; };
    auto& c = scan.cloud;
    if (!scan.ok || !c.count || !c.sizesConsistent()) return fail("expected a loaded scan");
    if (!options.active()) return true;
    if (!(options.minOpacity >= 0 && options.minOpacity <= 1)) return fail("minOpacity must be in [0,1]");
    if (!(options.scale > 0) || !std::isfinite(options.scale)) return fail("scale must be positive and finite");
    const auto& box = options.crop;
    if (box.valid)
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(box.lo[k]) || !std::isfinite(box.hi[k]) || box.lo[k] > box.hi[k])
                return fail("crop requires ordered finite XYZ bounds");

    scan.chunks.clear();
    for (size_t i = 0; i < c.count; ++i) {
        bool keep = c.opacity[i] >= options.minOpacity;
        if (box.valid)
            for (size_t k = 0; k < 3; ++k)
                keep = keep && c.position[i*3+k] >= box.lo[k] && c.position[i*3+k] <= box.hi[k];
        if (!keep) c.opacity[i] = 0;
    }
    scan.dropped += dropInvalidSplats(c);
    if (!c.count) return fail("crop or opacity filter removed every splat");
    if (!options.alignGround && options.scale == 1) return true;
    std::array<double, 3> pivot{};
    if (options.alignGround) {
        const auto bounds = splatBounds(c);
        for (int k : {0, 2}) pivot[k] = (double(bounds.lo[k]) + bounds.hi[k]) * 0.5;
        pivot[1] = bounds.lo[1];
    }
    for (size_t i = 0; i < c.position.size(); ++i) {
        const double pos = (double(c.position[i]) - pivot[i % 3]) * options.scale;
        const double sigma = double(c.scale[i]) * options.scale;
        if (std::abs(pos) > std::numeric_limits<float>::max() || sigma > std::numeric_limits<float>::max() ||
            !(float(sigma) > 0)) return fail("scale exceeds scan precision");
        c.position[i] = float(pos);
        c.scale[i] = float(sigma);
    }
    return true;
}

} // namespace aiverse::render::splat
