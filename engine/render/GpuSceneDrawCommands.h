#pragma once
#include "engine/gfx/MetalShaderSource.h"
// Metal and Vulkan GPU-authored indexed draw arguments.
// A compute pass writes a 20-byte indexed command per eligible opaque model.
// Render pass consumes the generated arguments with no CPU readback.
// This is NOT multi-draw: each eligible model still has one API draw submission.
#include "engine/gfx/Gfx.h"
#include "GpuOwnedMemory.h"
#include "GpuSceneDrawCommandsVulkan.h"
#include "GpuLodRuns.h"
#include "Math3D.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <span>

namespace aiverse::render {

// A shared sequence of coarser levels. The base range stays in command.
// Binding 3 starts with the compact draw count, followed by this std430 array.
struct GpuLodLevel {
    uint32_t firstIndex, indexCount;
    float maxPixels;
};
static_assert(sizeof(GpuLodLevel)==12);

struct GpuPrimitiveDrawRecord {
    float world[16] = {};
    float boundsMin[4] = {};
    float boundsMax[4] = {};
    gfx::DrawIndexedIndirectCommand command{};
    uint32_t enabled = 0;
    uint32_t lodFirst = 0, lodCount = 0;
    // Optional compatible two-level LOD: command stores near detail and
    // alternate stores far detail, selected entirely by the GPU when enabled.
    gfx::DrawIndexedIndirectCommand lodAlternate{};
    float lodMaxPixels = 0, lodError = 0;
    uint32_t lodEnabled = 0;
    // Same 176-byte ABI. A pair shares bounds and projection, each record
    // selects a complementary portion of the existing 4x4 dither pattern.
    float lodFadeWidth = 0;
    uint32_t lodPart = 0; // 0: hard selection, 1: near, 2: far
    float lodScale = 1, lodShadowPixels = 0;
};
static_assert(sizeof(GpuPrimitiveDrawRecord) == 176,
    "GpuPrimitiveDrawRecord must match Metal compute layout");
// Dense output record keeps the original model index; GPU ICB encoding will
// consume it in a later, separately validated backend stage.
struct GpuCompactedDrawRecord {
    gfx::DrawIndexedIndirectCommand command{};
    uint32_t sourceIndex = 0;
};
static_assert(sizeof(GpuCompactedDrawRecord) == 24);

// Read once per process. Unknown non-empty values fail closed, preserving
// the historical "1" switches and accepting an explicit "off" or "0".
struct GpuDrawPolicy {
    bool authored=true, lod=true, hiZ=true, explicitAuthored=false;
    static bool requested(const char* value) {
        return value && (!std::strcmp(value,"1") || !std::strcmp(value,"on"));
    }
    static bool enabled(const char* value) {
        return !value || !*value || !std::strcmp(value,"auto") ||
               requested(value);
    }
    static const GpuDrawPolicy& current() {
        static const GpuDrawPolicy p{
            enabled(std::getenv("AIVERSE_GPU_AUTHORED_DRAWS")),
            enabled(std::getenv("AIVERSE_GPU_ICB_LOD")),
            enabled(std::getenv("AIVERSE_GPU_TWO_PASS_HIZ")),
            requested(std::getenv("AIVERSE_GPU_AUTHORED_DRAWS"))};
        return p;
    }
    bool available(const gfx::Device& d) const {
        // WebGPU (W6): the Vulkan kernel through the WGSL pack, resident compute only. Opt-in until real-device
        // checks: AIVERSE_GPU_AUTHORED_DRAWS=1 (web: ?env AIVERSE_GPU_AUTHORED_DRAWS=1 or the host's setenv).
        if (d.info().backend==gfx::Backend::WebGPU)
            return authored && explicitAuthored && d.supportsResidentCompute() &&
                   d.supportsGpuAuthoredIndirectDraw() && d.gpuHealthy();
        return authored && (d.info().backend==gfx::Backend::Metal || d.info().backend==gfx::Backend::Vulkan) &&
               d.supportsCompute() && d.supportsGpuAuthoredIndirectDraw() && d.gpuHealthy();
    }
};

class GpuSceneDrawCommands {
public:
    static constexpr const char* metalSource() { return kMetalSource; }
    struct UploadStats { uint32_t records = 0, ranges = 0; size_t bytes = 0; };
    GpuSceneDrawCommands() = default;
    GpuSceneDrawCommands(const GpuSceneDrawCommands&) = delete;
    GpuSceneDrawCommands& operator=(const GpuSceneDrawCommands&) = delete;

    bool prepare(gfx::Device& device, const std::vector<GpuPrimitiveDrawRecord>& records,
                 const mat4& viewProjection, uint64_t frameSerial,
                 size_t* submissionOut = nullptr,
                 uint32_t viewportWidth = 0, uint32_t viewportHeight = 0,
                 std::span<const GpuLodLevel> levels = {}) {
        if (levels.size() > (UINT32_MAX-sizeof(uint32_t))/sizeof(GpuLodLevel)) return false;
        for (const auto& r : records)
            if (r.lodCount && (r.lodFirst >= levels.size() ||
                               r.lodCount > levels.size()-r.lodFirst)) return false;
        // WebGPU runs the Vulkan kernel (same compute ABI) on resident compute.
        const bool vulkan=device.info().backend==gfx::Backend::Vulkan ||
                          device.info().backend==gfx::Backend::WebGPU;
        if ((!vulkan && device.info().backend != gfx::Backend::Metal) ||
            (vulkan && !device.supportsGpuAuthoredIndirectDraw()) ||
            !device.supportsResidentCompute() || !frameSerial || records.empty() ||
            records.size() > UINT32_MAX) return false;
        if (!pipeline_.valid()) {
            gfx::ComputeDesc desc{kMetalSource, kGpuSceneDrawVulkan, "GPU indexed draw command generator"};
            if (vulkan) desc.vulkanLayout=gfx::VulkanComputeLayout::BufferPushConstants;
            pipeline_=device.createCompute(desc);
            if (!pipeline_.valid()) return false;
        }
        const size_t frameSlot = frameSerial % slots_.size();
        if (frameEpoch_[frameSlot] != frameSerial) {
            // Three slots cover both the Metal semaphore and Vulkan frame fences.
            // Multiple Scene/Game render() calls in the SAME frame must never
            // overwrite buffers referenced by earlier encoded GPU draws.
            frameEpoch_[frameSlot] = frameSerial;
            frameCursor_[frameSlot] = 0;
        }
        const size_t submission = frameCursor_[frameSlot]++;
        auto& pool = slots_[frameSlot];
        if (submission == pool.size()) pool.emplace_back();
        Slot& slot = pool[submission];
        slot.runs.reset();
        slot.commandCount=0;
        slot.compactionActive=false;
        const size_t inputBytes = records.size() * sizeof(GpuPrimitiveDrawRecord);
        const size_t outputBytes = records.size() * sizeof(gfx::DrawIndexedIndirectCommand);
        static const bool compact = [] {
            const char* value = std::getenv("AIVERSE_GPU_COMPACT_DRAW_RECORDS");
            return value && std::strcmp(value, "1") == 0;
        }();
        const bool resizedInput = !slot.input.valid() || slot.inputCapacity < inputBytes;
        if (!allocate(device, slot.input, slot.inputCapacity, inputBytes,
                      "GPU draw record input") ||
            !allocate(device, slot.output, slot.outputCapacity, outputBytes,
                      "GPU authored draw arguments")) return false;
        // A recycled frame-slot retains its last CPU/GPU records. Upload only
        // changed consecutive ranges; camera changes still rerun compute.
        // Keep the comparison independent per frame slot for in-flight safety.
        slot.upload = {};
        if (resizedInput) slot.lastRecords.clear();
        const size_t oldCount = slot.lastRecords.size();
        slot.lastRecords.resize(records.size());
        bool uploaded=true;
        size_t begin = records.size();
        auto flush = [&](size_t end) {
            if (begin == records.size()) return;
            const size_t length = end - begin;
            const size_t bytes = length * sizeof(GpuPrimitiveDrawRecord);
            const size_t offset=begin*sizeof(GpuPrimitiveDrawRecord);
            if (vulkan) {
                if (!device.updateStorageBufferChecked(slot.input,records.data()+begin,bytes,offset))
                    uploaded=false;
            } else device.updateBuffer(slot.input,records.data()+begin,bytes,offset);
            slot.upload.ranges++;
            slot.upload.records += uint32_t(length);
            slot.upload.bytes += bytes;
            begin = records.size();
        };
        // A camera-only change usually preserves the entire stable slot
        // sequence. Use one vectorized comparison before locating dirty spans.
        const bool unchanged=oldCount==records.size() &&
            std::memcmp(slot.lastRecords.data(),records.data(),inputBytes)==0;
        for (size_t i = 0; !unchanged && i < records.size(); ++i) {
            const bool dirty = i >= oldCount ||
                std::memcmp(&slot.lastRecords[i], &records[i],
                            sizeof(GpuPrimitiveDrawRecord)) != 0;
            if (dirty) {
                slot.lastRecords[i] = records[i];
                if (begin == records.size()) begin = i;
            } else flush(i);
        }
        flush(records.size());
        // A rejected upload must not poison the per-slot dirty comparison.
        if (!uploaded) { slot.lastRecords.clear(); return false; }
        // Bind all declared compute resources even when compaction is off:
        // Metal validates kernel argument buffers before executing branches.
        // Invalidate before attempting growth. A failed allocation can keep
        // the old buffer alive, but it must never certify a future replacement.
        if (!slot.visibleCount.valid() ||
            slot.visibleCountCapacity<sizeof(uint32_t)+std::max(levels.size_bytes(),sizeof(GpuLodLevel)))
            slot.lastLevels.clear();
        if (!allocate(device, slot.compacted, slot.compactedCapacity,
                      compact ? records.size() * sizeof(GpuCompactedDrawRecord)
                              : sizeof(GpuCompactedDrawRecord),
                      "GPU dense visible draw records") ||
            // At least one LodLevel: WebGPU validates the binding against the shader's minimum size (the
            // counter plus one runtime-array element), even when no LOD range is read.
            !allocate(device, slot.visibleCount, slot.visibleCountCapacity,
                      sizeof(uint32_t)+std::max(levels.size_bytes(),sizeof(GpuLodLevel)),
                      "GPU visible draw count and LOD ranges")) return false;
        // Same frame / view lifetime as the indirect commands. Updating the
        // counter never overwrites the ranges used by this dispatch.
        if (!levels.empty() && (slot.lastLevels.size()!=levels.size() ||
            std::memcmp(slot.lastLevels.data(),levels.data(),levels.size_bytes())!=0)) {
            if (!device.updateStorageBufferChecked(slot.visibleCount,levels.data(),
                                                    levels.size_bytes(),sizeof(uint32_t))) {
                slot.lastLevels.clear();
                return false;
            }
            slot.lastLevels.assign(levels.begin(),levels.end());
            ++slot.upload.ranges;
            slot.upload.bytes+=levels.size_bytes();
        }
        if (compact) {
            const uint32_t zero = 0;
            if (vulkan) {
                if (!device.updateStorageBufferChecked(slot.visibleCount,&zero,sizeof(zero))) return false;
            } else device.updateBuffer(slot.visibleCount,&zero,sizeof(zero));
        }
        slot.compactionActive = false;
        if (!device.beginCompute(pipeline_)) return false;
        device.setComputeBuffer(0, slot.input);
        device.setComputeBuffer(1, slot.output);
        device.setComputeBuffer(2, slot.compacted);
        device.setComputeBuffer(3, slot.visibleCount);
        struct alignas(16) Uniforms {
            float viewProjection[16];
            uint32_t count = 0;
            uint32_t padding[3] = {};
            uint32_t viewportWidth = 0, viewportHeight = 0;
            uint32_t unused[2] = {};
        } params{};
        std::memcpy(params.viewProjection, viewProjection.m, sizeof(params.viewProjection));
        params.count = uint32_t(records.size());
        params.padding[0] = compact ? 1u : 0u;
        params.viewportWidth = viewportWidth;
        params.viewportHeight = viewportHeight;
        device.setComputeUniforms(&params, sizeof(params));
        static_assert(sizeof(params)==96);
        const bool dispatched=device.dispatchChecked(params.count);
        device.endCompute();
        if (!dispatched) return false;
        slot.commandCount = params.count;
        slot.compactionActive = compact;
        if (submissionOut) *submissionOut = submission;
        return true;
    }

    GpuLodRuns* lodRuns(uint64_t frame,size_t submission) {
        if (!find(frame,submission))return nullptr;
        return &slots_[frame%slots_.size()][submission].runs;
    }
    bool compactedReady(uint64_t frameSerial, size_t submission = 0) const {
        const Slot* slot = find(frameSerial, submission);
        return slot && slot->compactionActive && slot->commandCount > 0 &&
               slot->compacted.valid() && slot->visibleCount.valid();
    }
    gfx::BufferHandle compacted(uint64_t frameSerial, size_t submission = 0) const {
        const Slot* slot = find(frameSerial, submission);
        return slot ? slot->compacted : gfx::BufferHandle{};
    }
    gfx::BufferHandle visibleCount(uint64_t frameSerial, size_t submission = 0) const {
        const Slot* slot = find(frameSerial, submission);
        return slot ? slot->visibleCount : gfx::BufferHandle{};
    }
    UploadStats uploadStats(uint64_t frameSerial, size_t submission = 0) const {
        const Slot* slot = find(frameSerial, submission);
        return slot ? slot->upload : UploadStats{};
    }
    gfx::BufferHandle input(uint64_t frameSerial, size_t submission, size_t count) const {
        const Slot* slot = find(frameSerial, submission);
        return slot && slot->commandCount==count ? slot->input : gfx::BufferHandle{};
    }
    gfx::BufferHandle output(uint64_t frameSerial, size_t submission = 0) const {
        const Slot* slot = find(frameSerial, submission);
        return slot && slot->commandCount ? slot->output : gfx::BufferHandle{};
    }
    // All submissions in all three in-flight frame slots are owned by
    // this pool; count input/output/compacted/visible-count once each.
    // CPU lastRecords and backend-owned shader/compute pipeline excluded.
    GpuOwnedMemoryStats ownedGpuMemoryStats(const gfx::Device& dev) const {
        GpuOwnedMemoryCounter counter(dev);
        for (const auto& pool : slots_)
            for (const auto& slot : pool) {
                counter.buffer(slot.input);
                counter.buffer(slot.output);
                counter.buffer(slot.compacted);
                counter.buffer(slot.visibleCount);
            }
        return counter.stats();
    }
    void release(gfx::Device& device) {
        for (auto& pool : slots_) {
            for (Slot& slot : pool) {
                if (slot.runs.pipeline.valid()) device.destroyCompute(slot.runs.pipeline);
                if (slot.input.valid()) device.destroyBuffer(slot.input);
                if (slot.output.valid()) device.destroyBuffer(slot.output);
                if (slot.compacted.valid()) device.destroyBuffer(slot.compacted);
                if (slot.visibleCount.valid()) device.destroyBuffer(slot.visibleCount);
            }
            pool.clear();
        }
        frameEpoch_.fill(0);
        frameCursor_.fill(0);
        if (pipeline_.valid()) device.destroyCompute(pipeline_);
        pipeline_ = {};
    }
private:
    struct Slot {
        gfx::BufferHandle input{}, output{}, compacted{}, visibleCount{};
        size_t inputCapacity = 0, outputCapacity = 0;
        size_t compactedCapacity = 0, visibleCountCapacity = 0;
        uint32_t commandCount = 0;
        std::vector<GpuPrimitiveDrawRecord> lastRecords;
        std::vector<GpuLodLevel> lastLevels;
        GpuLodRuns runs;
        UploadStats upload{};
        bool compactionActive = false;
    };
    std::array<std::vector<Slot>, 3> slots_{};
    std::array<uint64_t, 3> frameEpoch_{};
    std::array<size_t, 3> frameCursor_{};
    gfx::ComputeHandle pipeline_{};
    const Slot* find(uint64_t frame, size_t submission) const {
        const size_t frameSlot = frame % slots_.size();
        if (!frame || frameEpoch_[frameSlot] != frame ||
            submission >= frameCursor_[frameSlot] ||
            submission >= slots_[frameSlot].size()) return nullptr;
        return &slots_[frameSlot][submission];
    }

    static bool allocate(gfx::Device& device, gfx::BufferHandle& handle,
                         size_t& capacity, size_t required, const char* label) {
        if (handle.valid() && capacity >= required) return true;
        gfx::BufferDesc desc{};
        desc.type = gfx::BufferType::Storage;
        desc.usage = gfx::Usage::Immutable;
        desc.size = required;
        desc.label = label;
        const gfx::BufferHandle replacement = device.createBuffer(desc);
        if (!replacement.valid()) return false;
        if (handle.valid()) device.destroyBuffer(handle);
        handle = replacement;
        capacity = required;
        return true;
    }

    static constexpr const char* kMetalSource = AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
struct DrawArgs {
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int baseVertex;
    uint firstInstance;
};
struct LodLevel { uint firstIndex, indexCount; float maxPixels; };
struct alignas(16) Record {
    float4 c0, c1, c2, c3;
    float4 lo, hi;
    DrawArgs draw;
    uint enabled;
    uint lodFirst, lodCount;
    DrawArgs lodAlternate;
    float lodMaxPixels;
    float lodError;
    uint lodEnabled;
    float lodFadeWidth;
    uint lodPart;
    float lodScale, lodShadowPixels;
};
struct Params {
    float4x4 viewProjection;
    uint count;
    uint compactEnabled, pad1, pad2;
    uint viewportWidth, viewportHeight, unused0, unused1;
};
struct CompactedDraw {
    DrawArgs args;
    uint sourceIndex;
};
kernel void cs_main(device const Record* records [[buffer(0)]],
                    device DrawArgs* output [[buffer(1)]],
                    device CompactedDraw* dense [[buffer(2)]],
                    device atomic_uint* visibleCount [[buffer(3)]],
                    constant Params& params [[buffer(8)]],
                    uint idx [[thread_position_in_grid]]) {
    if (idx >= params.count) return;
    Record r = records[idx];
    DrawArgs args = r.draw;
    if (r.enabled == 0 || args.indexCount == 0) {
        args.instanceCount = 0;
        output[idx] = args;
        return;
    }
    const float4x4 clip = params.viewProjection *
        float4x4(r.c0, r.c1, r.c2, r.c3);
    uint allOutside = 63;
    for (uint corner = 0; corner < 8; ++corner) {
        const float3 p = float3(
            (corner & 1) ? r.hi.x : r.lo.x,
            (corner & 2) ? r.hi.y : r.lo.y,
            (corner & 4) ? r.hi.z : r.lo.z);
        const float4 v = clip * float4(p, 1.0);
        uint outside = 0;
        if (v.x < -v.w) outside |= 1;
        if (v.x > v.w) outside |= 2;
        if (v.y < -v.w) outside |= 4;
        if (v.y > v.w) outside |= 8;
        if (v.z < 0.0) outside |= 16;
        if (v.z > v.w) outside |= 32;
        allOutside &= outside;
    }
    // Match the CPU geometryErrorPixels projection metric for the strict
    // rigid, single-primitive LOD chain. Any near-plane crossing,
    // invalid denominator or projected-size uncertainty keeps full detail.
    float selectedPixels = INFINITY;
    if (r.lodEnabled != 0 && params.viewportWidth != 0 &&
        params.viewportHeight != 0 && r.lodMaxPixels > 0 &&
        allOutside == 0) {
        float minW = 1.0e30f, maxAbsX = 0.0f, maxAbsY = 0.0f;
        bool safe = true;
        for (uint corner = 0; corner < 8; ++corner) {
            const float3 p = float3(
                (corner & 1) ? r.hi.x : r.lo.x,
                (corner & 2) ? r.hi.y : r.lo.y,
                (corner & 4) ? r.hi.z : r.lo.z);
            const float4 q = clip * float4(p, 1.0);
            if (!all(isfinite(q)) || q.w <= 0.0f || q.z < 0.0f) {
                safe = false;
                break;
            }
            minW = min(minW, q.w);
            maxAbsX = max(maxAbsX, abs(q.x));
            maxAbsY = max(maxAbsY, abs(q.y));
        }
        const float xNorm = length(float3(clip[0][0], clip[1][0], clip[2][0]));
        const float yNorm = length(float3(clip[0][1], clip[1][1], clip[2][1]));
        const float wNorm = length(float3(clip[0][3], clip[1][3], clip[2][3]));
        const float deltaW = wNorm * r.lodError;
        if (safe && minW > deltaW) {
            const float pixels = 0.5f * max(
                float(params.viewportWidth) * r.lodError *
                    (xNorm * minW + maxAbsX * wNorm),
                float(params.viewportHeight) * r.lodError *
                    (yNorm * minW + maxAbsY * wNorm)) /
                    (minW * (minW - deltaW));
            if (isfinite(pixels) && isfinite(r.lodScale) && r.lodScale > 0.0f &&
                isfinite(r.lodShadowPixels))
                selectedPixels = max(pixels*r.lodScale, r.lodShadowPixels);
        }
    }
    // Midpoints partition the chain into adjacent pairs, matching
    // selectModelLod even when neighboring fade intervals overlap.
    float upperCap=INFINITY, lowerCap=0.0;
    if (r.lodEnabled!=0u && r.lodCount!=0u) {
        device const LodLevel* levels=reinterpret_cast<device const LodLevel*>(visibleCount+1);
        uint lo=0u, hi=r.lodCount-1u;
        while (lo<hi) {
            uint mid=lo+(hi-lo)/2u;
            uint j=r.lodFirst+mid;
            float boundary=(levels[j].maxPixels+levels[j+1u].maxPixels)*0.5;
            if (selectedPixels<boundary) lo=mid+1u;
            else hi=mid;
        }
        uint i=r.lodFirst+lo;
        LodLevel coarse=levels[i];
        r.lodMaxPixels=coarse.maxPixels;
        r.lodAlternate=args;
        r.lodAlternate.firstIndex=coarse.firstIndex;
        r.lodAlternate.indexCount=coarse.indexCount;
        if (lo!=0u) {
            LodLevel fine=levels[i-1u];
            args.firstIndex=fine.firstIndex;
            args.indexCount=fine.indexCount;
            upperCap=(fine.maxPixels+coarse.maxPixels)*0.5;
        }
        if (lo+1u<r.lodCount)
            lowerCap=(levels[i+1u].maxPixels+coarse.maxPixels)*0.5;
    }
    if (r.lodEnabled != 0 && r.lodPart != 0) {
        const float width = clamp(r.lodFadeWidth, 0.0f, 0.49f);
        const float upper = min(upperCap,r.lodMaxPixels * (1.0f + width));
        const float lower = max(lowerCap,r.lodMaxPixels * (1.0f - width));
        float progress = selectedPixels < r.lodMaxPixels ? 1.0f : 0.0f;
        if (isfinite(selectedPixels) && isfinite(upper) && upper > lower)
            progress = saturate((upper - selectedPixels) / (upper - lower));
        // Number of ranks whose (rank + .5) / 16 is strictly below progress.
        // Low six bits encode the dither. The upper bits identify an optional
        // shared uniform row. Ordinary instance indices are always below 256.
        const uint coverage = uint(clamp(ceil(progress*16.0f - 0.5f), 0.0f, 16.0f));
        const bool farPart = r.lodPart == 2;
        if (farPart) args = r.lodAlternate;
        if (farPart ? coverage == 0 : coverage == 16) args.instanceCount = 0;
        args.firstInstance = r.draw.firstInstance + (farPart ? 18u : 1u) + coverage;
    } else if (r.lodEnabled != 0 && selectedPixels < r.lodMaxPixels) {
        args = r.lodAlternate;
    }
    args.instanceCount = (allOutside == 0) ? args.instanceCount : 0;
    output[idx] = args;
    if (params.compactEnabled != 0 && args.instanceCount != 0) {
        const uint position = atomic_fetch_add_explicit(
            visibleCount, 1u, memory_order_relaxed);
        CompactedDraw packed{};
        packed.args = args;
        packed.sourceIndex = idx;
        dense[position] = packed;
    }
}
)MSL");
};

} // namespace aiverse::render
