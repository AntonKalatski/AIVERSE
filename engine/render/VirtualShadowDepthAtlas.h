// Projection-independent persistent depth-page atlas. The same owner
// serves directional clipmaps or local-light maps via their page policy.
// No projection, light selection, shader sampling or caster traversal here.
#pragma once
#include "VirtualShadowPageCache.h"
#include "engine/gfx/VirtualTexturePageTable.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace aiverse::render {
struct VirtualShadowAtlasLayout {
    int capacity = 0, columns = 0, rows = 0;
    static VirtualShadowAtlasLayout make(int count) {
        if (count < 1 || count > kVirtualShadowMaxPhysicalPages) return {};
        int columns = 1;
        while (columns * columns < count) ++columns;
        return {count, columns, (count + columns - 1) / columns};
    }
    bool valid() const {
        return capacity > 0 && capacity <= kVirtualShadowMaxPhysicalPages &&
            columns > 0 && columns <= 64 && rows > 0 && rows <= 64 &&
            columns * rows >= capacity;
    }
    int width() const { return valid() ? columns * kVirtualShadowPageTexels : 0; }
    int height() const { return valid() ? rows * kVirtualShadowPageTexels : 0; }
    // Conservative D32 estimate; not a query of native allocator overhead.
    size_t depthBytes() const { return size_t(width()) * size_t(height()) * 4; }
    gfx::Rect pageRect(int slot) const {
        if (!valid() || slot < 0 || slot >= capacity) return {};
        // RHI pixel rectangles are always top-left based. The shader must
        // translate this into the sampled render target orientation.
        return {(slot % columns) * kVirtualShadowPageTexels,
                (slot / columns) * kVirtualShadowPageTexels,
                kVirtualShadowPageTexels, kVirtualShadowPageTexels};
    }
};

template<class Bounds>
struct VirtualShadowCasterChange {
    Bounds oldBounds, newBounds;
};
template<class Page,class Bounds>
struct VirtualShadowRasterPage {
    Page page;
    Bounds lightPlane;
    gfx::Rect rect;
};
template<class Frame>
struct VirtualShadowDepthBinding {
    gfx::TextureHandle atlas, table;
    VirtualShadowAtlasLayout layout;
    Frame frame;
    uint64_t frameFence = 0;
    bool renderTargetFlipY = false;
    // Optional independently fenced dynamic layer, with exactly the same
    // physical layout and virtual frame. Only pairDepthBindings may attach it.
    gfx::TextureHandle dynamicAtlas{},dynamicTable{};
    bool split()const{return dynamicAtlas.valid()&&dynamicTable.valid();}
    bool valid() const {
        return atlas.valid() && table.valid() && layout.valid() &&
            frame.valid() && frameFence != 0 &&
            dynamicAtlas.valid()==dynamicTable.valid() &&
            (!split()||(atlas.id!=dynamicAtlas.id&&table.id!=dynamicTable.id));
    }
};
struct VirtualShadowDepthStats {
    size_t poolCapacity = 0, residentPages = 0, pendingPages = 0;
    size_t depthBytesEstimate = 0, tableBytes = 0, chargedBytes = 0;
    size_t requests = 0, requestMisses = 0, jobsScheduled = 0;
    size_t pagesRendered = 0, pagesFailed = 0, pagesPublished = 0;
    size_t deferred = 0, omitted = 0, invalidRequests = 0, tableUploadBytes = 0;
    size_t excludedRequests = 0; // raw requests blocked by missing-source coverage
    uint64_t evictions = 0, frameFence = 0;
    bool tableReady = false, sampleable = false;
    // The sample is asynchronous and belongs to the reported fence, not
    // necessarily to the current frame. No sample is not a zero-ms result.
    bool gpuTimingValid = false;
    uint64_t gpuTimingFence = 0;
    double gpuMs = 0.0;
};

namespace virtual_shadow_detail {
// A clipped full-page triangle at depth 1.0, with an explicit ALWAYS write
// pipeline. Unlike attachment clear, this preserves every adjacent tile.
inline constexpr float clearVertices[] = {-1,-1, 3,-1, -1,3};
inline constexpr uint16_t clearIndices[] = {0,1,2};
inline constexpr char clearVs[] = R"(
layout(location=0) in vec2 a_pos;
void main() { gl_Position=vec4(a_pos,1.0,1.0); }
)";
inline constexpr char clearFs[] = R"(
void main() {}
)";
inline constexpr char clearMsl[] = R"(
#include <metal_stdlib>
using namespace metal;
struct In { float2 p [[attribute(0)]]; };
vertex float4 vs_main(In v [[stage_in]]) { return float4(v.p,1.0,1.0); }
)";
} // namespace virtual_shadow_detail

template<class Policy>
class VirtualShadowDepthAtlas {
public:
    using Frame=typename Policy::Frame;
    using Bounds=typename Policy::Bounds;
    using Page=typename Policy::Page;
    using Request=typename Policy::Request;
    using Job=VirtualShadowPageJob<Page>;
    using Binding=VirtualShadowDepthBinding<Frame>;
    using Change=VirtualShadowCasterChange<Bounds>;
    using RasterPage=VirtualShadowRasterPage<Page,Bounds>;
    static constexpr size_t tableBytes=size_t(Policy::tilesX)*Policy::tilesY*Policy::layers*4;
    // The callback is invoked inside a checked depth-only render pass.
    // It must encode ALL relevant casters with the stable light basis and
    // depth interval of frame.spaceRevision, honoring the supplied page rect.
    // It must not open another pass, clear an attachment, or sample this atlas.
    // Return false for any incomplete/unverified caster draw, even when some
    // commands were already encoded. The tile then remains unavailable.
    using DrawPage = std::function<bool(gfx::Device&, const RasterPage&)>;

    VirtualShadowDepthAtlas() = default;
    VirtualShadowDepthAtlas(const VirtualShadowDepthAtlas&) = delete;
    VirtualShadowDepthAtlas& operator=(const VirtualShadowDepthAtlas&) = delete;
    VirtualShadowDepthAtlas(VirtualShadowDepthAtlas&&) = delete;
    VirtualShadowDepthAtlas& operator=(VirtualShadowDepthAtlas&&) = delete;

    // Outside encoders, on the device owner thread. Fixed size until release.
    // Allocation failure is sticky for this owner; partially allocated
    // resources stay owned until the host's explicit GPU-idle shutdown.
    bool initialize(gfx::Device& gpu, int physicalPages) {
        if (device_) return false;
        const auto layout = VirtualShadowAtlasLayout::make(physicalPages);
        if (!layout.valid() || !gpu.gpuHealthy() ||
            !gpu.supportsPersistentDepthAtlas() || !gpu.supportsRenderTargetPasses() ||
            !gpu.supportsTextureDimension(gfx::TextureDimension::Texture2DArray))
            return false;
        auto budget = gpu.acquireGpuAllocationBudget();
        const size_t bytes = layout.depthBytes() + tableBytes +
            sizeof(virtual_shadow_detail::clearVertices) + sizeof(virtual_shadow_detail::clearIndices);
        if (!budget || !budget->reserve(bytes)) return false;
        device_ = &gpu;
        budget_ = std::move(budget);
        chargedBytes_ = bytes;
        layout_ = layout;
        if (!cache_.initialize(physicalPages) ||
            !table_.initialize(Policy::tilesX,Policy::tilesY,1,Policy::layers))
            return false;
        jobs_.reserve(size_t(physicalPages));
        pending_.reserve(size_t(physicalPages));
        gfx::TextureDesc depth;
        depth.width = layout.width();
        depth.height = layout.height();
        depth.format = gfx::PixelFormat::Depth;
        depth.renderTarget = true;
        depth.filter = gfx::Filter::Nearest;
        depth.mipLevels = 1;
        depth.label = "virtual shadow depth atlas";
        atlas_ = gpu.createTexture(depth);
        if (!atlas_.valid()) return false;
        // Initialize all array layers explicitly through the existing table
        // uploader. Until every row is uploaded, no binding can escape.
        tableGpu_ = table_.createGpuTexture(gpu, true);
        if (!tableGpu_.valid()) return false;
        gfx::ShaderDesc shader;
        shader.glslVertex = virtual_shadow_detail::clearVs;
        shader.glslFragment = virtual_shadow_detail::clearFs;
        shader.msl = virtual_shadow_detail::clearMsl;
        shader.uniformSlots = 0;
        shader.requireLinkedProgram = true;
        shader.label = "virtual shadow page clear";
        clearShader_ = gpu.createShader(shader);
        if (!clearShader_.valid()) return false;
        gfx::PipelineDesc pipe;
        pipe.shader = clearShader_;
        pipe.attrs[0] = {0,gfx::VertexFormat::Float2,0};
        pipe.attrCount = 1;
        pipe.stride = 2 * sizeof(float);
        pipe.depthOnly = true;
        pipe.colorWrite = false;
        pipe.depthTest = pipe.depthWrite = pipe.depthAlwaysWrite = true;
        pipe.cull = gfx::CullMode::None;
        pipe.label = "virtual shadow page depth overwrite";
        clearPipe_ = gpu.createPipeline(pipe);
        if (!clearPipe_.valid()) return false;
        clearVB_ = gpu.createBuffer({gfx::BufferType::Vertex,gfx::Usage::Immutable,
            sizeof(virtual_shadow_detail::clearVertices),virtual_shadow_detail::clearVertices,"virtual shadow clear vertices"});
        clearIB_ = gpu.createBuffer({gfx::BufferType::Index,gfx::Usage::Immutable,
            sizeof(virtual_shadow_detail::clearIndices),virtual_shadow_detail::clearIndices,"virtual shadow clear indices"});
        ready_ = clearVB_.valid() && clearIB_.valid();
        snapshotStats();
        return ready_;
    }

    bool ready() const { return ready_; }
    const VirtualShadowDepthStats& stats() const { return stats_; }

    // One update per GPU frame, outside render/compute passes, BEFORE any
    // sampling of this owner in the frame. Metal/Vulkan order atlas writes
    // and page-table transfers on the same graphics queue. Publication also
    // waits for the actual page-writing fence, not elapsed frame counts.
    // Caller must supply a complete invalidation stream; use invalidateAll
    // on any unprovable geometry/caster/light/depth change. A missing page
    // always uses the existing conventional shadow fallback in the consumer.
    Binding update(const Frame& frame,
            std::span<const Request> requests, size_t pageBudget,
            std::span<const Change> changes, bool invalidateAll,
            const DrawPage& draw,std::span<const Bounds> excluded={}) {
        if (!ready_ || !device_ || !device_->gpuHealthy() || !frame.valid())
            return {};
        auto& gpu = *device_;
        const uint64_t fence = gpu.gpuSubmissionFence();
        if (!fence || fence <= lastUpdateFence_) return {};
        lastUpdateFence_ = fence;
        const auto previousTiming = stats_;
        stats_ = {};
        stats_.frameFence = fence;
        stats_.gpuTimingValid = previousTiming.gpuTimingValid;
        stats_.gpuTimingFence = previousTiming.gpuTimingFence;
        stats_.gpuMs = previousTiming.gpuMs;
        collectTiming();
        if (!cache_.setFrame(frame)) { snapshotStats(); return {}; }
        if (invalidateAll) cache_.invalidateAll();
        else for (const auto& change : changes)
            cache_.invalidateCaster(change.oldBounds, change.newBounds);

        // Mark missing-source footprints before accepting even already-completed writes.
        if(!cache_.setExcludedBounds(excluded)) { snapshotStats(); return {}; }

        // Mark stale writes before accepting completions from the old view.
        const uint64_t completed = gpu.gpuCompletedFence();
        size_t keep = 0;
        for (const auto& p : pending_) {
            if (p.fence > completed) { pending_[keep++] = p; continue; }
            if (cache_.finish(p.job,p.encoded)) ++stats_.pagesPublished;
        }
        pending_.resize(keep);

        cache_.plan(requests,draw ? pageBudget : 0,jobs_);
        const auto& plan = cache_.planStats();
        stats_.requests = plan.requested;
        stats_.requestMisses = plan.missingBeforePlan; // requested pages, not per-pixel misses
        stats_.jobsScheduled = plan.scheduled;
        stats_.deferred = plan.deferred;
        stats_.omitted = plan.omitted;
        stats_.invalidRequests = plan.invalid;
        stats_.excludedRequests = plan.excluded;

        if (!jobs_.empty()) encodePages(fence,draw);
        // Even when encoding failed, old evicted mappings must disappear.
        // Partial table flush is never sampleable.
        table_.rebuild(cache_.residency());
        if (table_.pendingRows())
            stats_.tableUploadBytes = table_.flush(gpu,tableGpu_,tableBytes);
        snapshotStats();
        stats_.tableReady = table_.pendingRows() == 0 && gpu.gpuHealthy();
        stats_.sampleable = stats_.tableReady && atlasInitialized_ && stats_.residentPages > 0;
        if (!stats_.sampleable) return {};
        return {atlas_,tableGpu_,layout_,frame,fence,gpu.info().renderTargetFlipY};
    }

    // Diagnostic-only: never bind this raw handle for shading. The normal
    // sample path must use the valid binding returned by update().
    gfx::TextureHandle depthForReadback() const { return atlasInitialized_ ? atlas_ : gfx::TextureHandle{}; }

    // Caller MUST have already established the renderer's device-idle
    // barrier, including pending readback/timing callbacks. No hidden waits.
    void releaseAfterIdle() {
        if (!device_) return;
        auto& gpu = *device_;
        if (timingTag_) gpu.gpuScopeTimingRouter().cancel(timingTag_);
        if (clearPipe_.valid()) gpu.destroyPipeline(clearPipe_);
        if (clearShader_.valid()) gpu.destroyShader(clearShader_);
        if (clearVB_.valid()) gpu.destroyBuffer(clearVB_);
        if (clearIB_.valid()) gpu.destroyBuffer(clearIB_);
        if (atlas_.valid()) gpu.destroyTexture(atlas_);
        if (tableGpu_.valid()) gpu.destroyTexture(tableGpu_);
        if (budget_ && chargedBytes_) budget_->retire(chargedBytes_,0);
        budget_.reset();
        chargedBytes_ = 0;
        cache_.resetAfterGpuRetired();
        table_.clear();
        jobs_.clear();
        pending_.clear();
        clearPipe_ = {}; clearShader_ = {}; clearVB_ = {}; clearIB_ = {};
        atlas_ = {}; tableGpu_ = {}; layout_ = {};
        timingTag_ = timingFence_ = lastUpdateFence_ = 0;
        atlasInitialized_ = ready_ = false;
        stats_ = {};
        device_ = nullptr;
    }

private:
    struct Pending {
        Job job;
        uint64_t fence = 0;
        bool encoded = false;
    };
    void snapshotStats() {
        const auto s = cache_.stats();
        stats_.poolCapacity = s.capacity;
        stats_.residentPages = s.resident;
        stats_.pendingPages = s.pending;
        stats_.evictions = s.evictions;
        stats_.depthBytesEstimate = layout_.depthBytes();
        stats_.tableBytes = tableGpu_.valid() ? tableBytes : 0;
        stats_.chargedBytes = chargedBytes_;
    }
    void collectTiming() {
        if (!timingTag_) return;
        auto& router = device_->gpuScopeTimingRouter();
        router.poll(*device_);
        if (auto sample = router.take(timingTag_)) {
            stats_.gpuTimingValid = sample->valid &&
                std::isfinite(sample->milliseconds) && sample->milliseconds >= 0;
            stats_.gpuTimingFence = timingFence_;
            stats_.gpuMs = stats_.gpuTimingValid ? sample->milliseconds : 0;
            timingTag_ = timingFence_ = 0;
        } else {
            const auto completed = device_->gpuCompletedFence();
            if (completed > timingFence_ && completed - timingFence_ > 240) {
                router.cancel(timingTag_);
                timingTag_ = timingFence_ = 0;
            }
        }
    }
    bool clearTile(const gfx::Rect& rect) {
        auto& gpu = *device_;
        gpu.setViewport(rect);
        gpu.setScissor(rect);
        if (!gpu.setPipelineChecked(clearPipe_)) return false;
        gpu.setVertexBuffer(clearVB_);
        gpu.setIndexBuffer(clearIB_);
        return gpu.drawIndexedChecked(3,0,0,1,true);
    }
    void encodePages(uint64_t fence, const DrawPage& draw) {
        auto& gpu = *device_;
        gfx::RenderTargetPassDesc pass;
        pass.depth.texture = atlas_;
        pass.depth.clear = !atlasInitialized_;
        pass.clearDepth = 1;
        pass.requireLinkedPrograms = true;
        bool timed = false;
        if (!timingTag_) {
            timingTag_ = gpu.gpuScopeTimingRouter().begin(gpu);
            timed = timingTag_ != 0;
            if (timed) timingFence_ = fence;
        }
        if (!gpu.beginRenderTargets(pass)) {
            if (timed) { gpu.endGpuScope(); gpu.gpuScopeTimingRouter().cancel(timingTag_); timingTag_ = timingFence_ = 0; }
            for (const auto& job : jobs_) { cache_.finish(job,false); ++stats_.pagesFailed; }
            return;
        }
        // A whole-atlas clear is needed once, only before any resident
        // pages exist. Every later batch loads existing depth and clears
        // precisely the tiles that it will overwrite.
        const bool initial = !atlasInitialized_;
        atlasInitialized_ = true;
        for (const auto& job : jobs_) {
            const auto rect = layout_.pageRect(job.allocation.physicalSlice);
            bool encoded = rect.w > 0 && gpu.gpuHealthy();
            try {
                if (encoded) {
                    if (initial) { gpu.setViewport(rect); gpu.setScissor(rect); }
                    else encoded = clearTile(rect);
                }
                if (encoded) encoded = draw(gpu,{job.page,Policy::rasterBounds(job.page),rect});
            } catch (...) { encoded = false; }
            // Even a rejected callback may have recorded a partial write.
            // Retain its pending ownership until the same fence completes.
            pending_.push_back({job,fence,encoded});
            if (encoded) ++stats_.pagesRendered;
            else ++stats_.pagesFailed;
        }
        gpu.setScissor({});
        gpu.endPass();
        if (timed) gpu.endGpuScope();
    }
    gfx::Device* device_ = nullptr;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    size_t chargedBytes_ = 0;
    VirtualShadowAtlasLayout layout_;
    VirtualShadowPageCache<Policy> cache_;
    gfx::VirtualTexturePageTable table_;
    gfx::TextureHandle atlas_,tableGpu_;
    gfx::ShaderHandle clearShader_;
    gfx::PipelineHandle clearPipe_;
    gfx::BufferHandle clearVB_,clearIB_;
    std::vector<Job> jobs_;
    std::vector<Pending> pending_;
    VirtualShadowDepthStats stats_;
    uint64_t timingTag_ = 0,timingFence_ = 0,lastUpdateFence_ = 0;
    bool ready_ = false,atlasInitialized_ = false;
};
} // namespace aiverse::render
