// Streamed virtual base colour for ordinary glTF model materials (any project, any game).
//
// One VT domain per scene: an immutable page archive with up to 16 equal-sized layers, one per
// streamed material (looked up by Material::name). The archive is packed once from the material's
// source image with the engine writer (gfx::VirtualTexturePageArchiveWriter) and cached by content
// hash, so later launches only read its manifest. At load the full-size base colour of those
// materials is replaced by a small fallback (configureModelVirtualFallback) before upload; at run
// time the rigid model feedback pass (VirtualTextureModelFeedback) reports visible pages, the file
// streamer reads them from disk on its worker and publishes them, and Renderer3D samples the
// physical atlas through the model VT resolver. Unresident pages fall back to the coarse pinned
// page and then to the small texture: never a missing surface.
//
// Reuses: VirtualTextureFileStreamer, VirtualTextureFeedbackPass, VirtualTextureModelFeedback,
// ModelVirtualTextureFallback, the archive writer and manifest importer. No second page format,
// sampler or feedback shader. Normal/ORM maps stay ordinary textures (the model VT binding is a
// single base-colour atlas).
#pragma once
#include "VirtualTextureModelFeedback.h"
#include "engine/core/HashPrimitives.h"
#include "ModelVirtualTextureFallback.h"
#include "Model.h"
#include "../gfx/VirtualTextureArchiveManifest.h"
#include "../gfx/VirtualTextureFeedbackPass.h"
#include "../gfx/VirtualTextureFileStreamer.h"
#include "../gfx/VirtualTexturePageArchiveWriter.h"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace aiverse::render {

struct ModelVirtualTextureSource {
    std::string material;   // Material::name whose base colour streams
    std::string image;      // content path of its full-resolution base colour (PNG/JPEG/...)
};

struct ModelVirtualTextureSettings {
    int pageSize = 128;                 // physical page incl. gutters
    int gutter = 4;
    int physicalPages = 256;            // resident page budget: 256 x 128^2 x 4 B = 16 MiB
    int fallbackMaxDimension = 128;     // resident small base colour per streamed image
    int feedbackWidth = 320, feedbackHeight = 180;
    size_t pagesPerFrame = 8;           // GPU page uploads per frame
};

// CPU, any thread. Finds the cached archive of these sources under cacheRoot or packs it.
// read(path, bytes) returns a content file. Every source image must have the same size.
inline bool prepareModelVirtualTextureArchive(
    const std::filesystem::path& cacheRoot,
    const std::vector<ModelVirtualTextureSource>& sources,
    const std::function<bool(const std::string&, std::string&)>& read,
    const ModelVirtualTextureSettings& settings,
    gfx::VirtualTextureArchiveVersion& out, std::string& error) {
    out = {};
    error.clear();
    if (sources.empty() || sources.size() > 16 || !read) {
        error = "1..16 VT sources required";
        return false;
    }
    std::vector<std::string> bytes(sources.size());
    uint64_t rev = kFnv64Offset;
    auto mix = [&rev](uint64_t v) { rev = fnv1a64Le(rev, v); };
    for (size_t i = 0; i < sources.size(); ++i) {
        if (!read(sources[i].image, bytes[i]) || bytes[i].empty()) {
            error = "cannot read VT source " + sources[i].image;
            return false;
        }
        for (unsigned char c : bytes[i]) { rev ^= c; rev *= 1099511628211ULL; }
        mix(bytes[i].size());
    }
    mix(uint64_t(settings.pageSize));
    mix(uint64_t(settings.gutter));
    rev &= 0x7fffffffffffffffULL;   // stays a JSON unsigned integer
    std::error_code ec;
    const std::string prefix = "v" + std::to_string(rev) + "-";
    if (std::filesystem::is_directory(cacheRoot, ec))
        for (const auto& entry : std::filesystem::directory_iterator(cacheRoot, ec)) {
            const auto name = entry.path().filename().string();
            if (name.rfind(prefix, 0) == 0 &&
                gfx::loadVirtualTextureArchiveManifest(entry.path(), out, error))
                return true;
        }
    out = {};
    error.clear();
    std::vector<std::vector<uint8_t>> pixels(sources.size());
    std::vector<gfx::VirtualTextureArchiveLayer> layers(sources.size());
    for (size_t i = 0; i < sources.size(); ++i) {
        Image image;
        if (!decodeImage(bytes[i], image) || image.rgba.empty()) {
            error = "cannot decode VT source " + sources[i].image;
            return false;
        }
        const int interior = settings.pageSize - 2 * settings.gutter;
        if (interior < 1 || image.width % interior || image.height % interior) {
            // The model VT sampler maps uv over whole pages: a partial last page column/row would be sampled
            // past the image (clamped gutter streaks). Pick pageSize = 2 x gutter + a divisor of the size.
            error = "VT source " + sources[i].image + " is not a multiple of the page interior (pageSize - 2 x gutter)";
            return false;
        }
        pixels[i] = std::move(image.rgba);
        layers[i] = {image.width, image.height, std::span<const uint8_t>(pixels[i].data(), pixels[i].size())};
        bytes[i] = {};
    }
    gfx::VirtualTextureArchivePackConfig pack;
    pack.pageSize = settings.pageSize;
    pack.gutter = settings.gutter;
    pack.maxSourceBytes = size_t(256) << 20;
    pack.maxArchiveBytes = size_t(1) << 30;
    std::filesystem::create_directories(cacheRoot, ec);
    return gfx::VirtualTexturePageArchiveWriter::pack(
        cacheRoot, rev, std::span<const gfx::VirtualTextureArchiveLayer>(layers.data(), layers.size()),
        pack, out, error);
}

class ModelVirtualTextureStreaming {
public:
    ModelVirtualTextureStreaming() = default;
    ModelVirtualTextureStreaming(const ModelVirtualTextureStreaming&) = delete;
    ModelVirtualTextureStreaming& operator=(const ModelVirtualTextureStreaming&) = delete;
    ~ModelVirtualTextureStreaming() { shutdown(); }

    // CPU, before uploadModel (worker-safe): streamed base colours upload only a small fallback.
    // Returns the number of images switched; images shared with non-streamed roles are left alone.
    static size_t applyFallbacks(Model& model, const gfx::VirtualTextureArchiveVersion& archive,
                                 const std::vector<std::string>& materials, int maxDimension) {
        size_t n = 0;
        for (const auto& m : model.materials) {
            if (m.baseTex < 0 || !layerOf(materials, m.name, archive)) continue;
            VirtualFallbackSavings saved;
            if (configureModelVirtualFallback(model, size_t(m.baseTex), archive, maxDimension, &saved)) ++n;
        }
        return n;
    }

    // Device thread. materials[i] streams from archive layer i.
    bool initialize(gfx::Device& device, Renderer3D& renderer,
                    const gfx::VirtualTextureArchiveVersion& archive,
                    std::vector<std::string> materials,
                    const ModelVirtualTextureSettings& settings = {}) {
        shutdown();
        if (!archive.valid() || materials.empty() || int(materials.size()) > archive.virtualLayers) {
            error_ = "invalid VT archive or material list";
            return false;
        }
        settings_ = settings;
        archive_ = archive;
        materials_ = std::move(materials);
        streamer_ = std::make_unique<gfx::VirtualTextureFileStreamer>(device);
        // Linear RGBA8 atlas holding the source bytes, like the model's base colour texture: the model shader
        // decodes base colour itself (an sRGB atlas decoded it twice: terra-4, dark red teak).
        auto atlas = archive.streamConfig(settings.physicalPages);
        if (!streamer_->initialize(atlas, archive.diskConfig(), 16)) return fail(streamer_->lastError());
        for (int layer = 0; layer < archive.virtualLayers; ++layer)   // coarse fallback stays resident
            if (!streamer_->requestPage({archive.mipLevels - 1, 0, 0, layer}, true).valid())
                return fail(streamer_->lastError());
        gfx::VirtualTextureFeedbackConfig fb;
        gfx::VirtualTexturePrefetchConfig pf;
        fb.tilesX = pf.tilesX = archive.baseTilesX;
        fb.tilesY = pf.tilesY = archive.baseTilesY;
        fb.mipLevels = pf.mipLevels = archive.mipLevels;
        fb.virtualLayers = pf.virtualLayers = archive.virtualLayers;
        pass_ = std::make_unique<gfx::VirtualTextureFeedbackPass>();
        if (!pass_->initialize(device, settings.feedbackWidth, settings.feedbackHeight, fb, pf, 8, true))
            return fail(pass_->lastError());
        if (!feedback_.initialize(device, true)) return fail("VT model feedback programs failed");
        renderer_ = &renderer;
        if (!feedback_.connect(renderer, [this](const Model&, const Material& m, VirtualTextureMaterialMapping& map) {
                return mapping(m, map);
            })) return fail("VT model feedback connect failed");
        renderer.setVirtualTextureFeedback(pass_.get(), {}, {});
        renderer.setModelVirtualTextureResolver(
            [this](const Model&, const Material& m, ModelVirtualTextureBinding& b) {
                b = {};
                const int layer = layerOf(materials_, m.name, archive_) - 1;
                if (layer < 0 || !streamer_ || !streamer_->ready()) return false;
                b.physicalAtlas = streamer_->physicalAtlas();
                b.pageTable = streamer_->pageTableTexture();
                b.layer = layer;
                b.gutterPixels = float(archive_.gutter);
                b.addressU = archive_.addressU;
                b.addressV = archive_.addressV;
                return b.valid();
            });
        return true;
    }

    // Scene viewport width in pixels: the feedback target is smaller, so its page requests are
    // biased to the mip the full-resolution frame samples.
    void setViewportWidth(int width) {
        mipBias_ = width > 0 ? -std::log2(float(width) / float(settings_.feedbackWidth)) : 0.0f;
    }

    // Device thread, once per frame after Device::beginFrame (readback callbacks delivered).
    void update() {
        if (!pass_ || !streamer_) return;
        const auto r = pass_->updateStreaming(*streamer_, settings_.pagesPerFrame);
        stagedPages_ += r.stagedGpuPages;
    }

    // Before destroying Renderer3D, the device or this object.
    void shutdown() {
        if (renderer_) {
            renderer_->clearModelVirtualTextureResolver();
            renderer_->clearVirtualTextureFeedback();
        }
        feedback_.shutdown();
        if (pass_) pass_->shutdown();
        pass_.reset();
        streamer_.reset();
        renderer_ = nullptr;
    }

    bool ready() const { return streamer_ && streamer_->ready() && pass_ && pass_->ready(); }
    const gfx::VirtualTextureArchiveVersion& archive() const { return archive_; }
    size_t stagedPages() const { return stagedPages_; }
    const std::string& lastError() const { return error_; }

private:
    // 1-based layer of a streamed material, 0 when the material does not stream.
    static int layerOf(const std::vector<std::string>& materials, const std::string& name,
                       const gfx::VirtualTextureArchiveVersion& archive) {
        for (size_t i = 0; i < materials.size(); ++i)
            if (!name.empty() && materials[i] == name && int(i) < archive.virtualLayers) return int(i) + 1;
        return 0;
    }
    bool mapping(const Material& m, VirtualTextureMaterialMapping& map) const {
        const int layer = layerOf(materials_, m.name, archive_) - 1;
        if (layer < 0 || std::fabs(m.uvRotation) > 1e-6f) return false;
        map = {};
        map.baseTilesX = archive_.baseTilesX;
        map.baseTilesY = archive_.baseTilesY;
        map.layer = layer;
        map.mipLevels = archive_.mipLevels;
        map.texelWidth = float(archive_.width);
        map.texelHeight = float(archive_.height);
        map.mipBias = mipBias_;
        map.uvScaleX = m.uvScale.x;
        map.uvScaleY = m.uvScale.y;
        map.uvOffsetX = m.uvOffset.x;
        map.uvOffsetY = m.uvOffset.y;
        map.addressU = archive_.addressU;
        map.addressV = archive_.addressV;
        return true;
    }
    bool fail(const std::string& why) {
        error_ = why;
        shutdown();
        return false;
    }

    ModelVirtualTextureSettings settings_;
    gfx::VirtualTextureArchiveVersion archive_;
    std::vector<std::string> materials_;
    std::unique_ptr<gfx::VirtualTextureFileStreamer> streamer_;
    std::unique_ptr<gfx::VirtualTextureFeedbackPass> pass_;
    VirtualTextureModelFeedback feedback_;
    Renderer3D* renderer_ = nullptr;   // non-owning
    float mipBias_ = 0.0f;
    size_t stagedPages_ = 0;
    std::string error_;
};

}  // namespace aiverse::render
