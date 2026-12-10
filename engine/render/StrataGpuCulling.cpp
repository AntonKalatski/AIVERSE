#include "StrataGpuCulling.h"
#include "StrataSpatialParity.h"
#include "StrataVulkanCullingShaders.h"
#include "engine/spatial/HomogeneousClipShader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <utility>

namespace aiverse::render::strata {
namespace {
// GPU selection is diagnostic until it is proven equivalent to CPU planView.
// Metal-only first path: other RHI implementations must return false safely.
#if defined(__EMSCRIPTEN__)
// Web does not consume native Metal shader sources. Keep all SPATIUM
// diagnostic variants as empty stubs rather than constructing MSL.
const char* metalCullingShader(){return "";}
const char* metalSpatialCullingShader(){return "";}
const char* metalSpatialVerifiedCullingShader(){return "";}
constexpr const char* kMetalTemporalReset="";
constexpr const char* kMetalTemporalSafety="";
#else
const char* metalCullingShader(){
    static const std::string source=std::string(R"MSL(
#include <metal_stdlib>
using namespace metal;

struct Header {
    uint version, primitiveCount, nodeCount, rootCount;
    uint primitivesOffset, nodesOffset, rootsOffset, reserved;
};
struct Primitive {
    uint mesh, primitive, materialGroup, nodeBase;
    uint nodeCount, rootBase, rootCount, gpuFirstIndex;
};
struct Node {
    float4 lo, hi;
    uint firstChild, childCount, sourceFirstIndex, sourceIndexCount;
    uint materialGroup, resident;
    float geometricError;
    uint reserved;
};
struct Instance {
    float4 c0, c1, c2, c3;
    uint primitiveIndex, enabled, instanceToken, reserved;
};
struct Selected {
    uint instanceToken, gpuFirstIndex, indexCount, materialGroup;
    uint nodeIndex, primitiveIndex, localFirstIndex, reserved;
};
struct Params {
    float4x4 viewProjection;
    uint instanceCount, outputCapacity, width, height;
    float thresholdPixels;
    uint clipDepthZeroToOne, frustumCull, reserved;
    uint temporalNodeCount, temporalHasPrevious;
    float hysteresisFraction;
    uint temporalReserved;
};

inline float projectError(float4x4 clip, Node node, Params params) {
    float nearW = 1.0e30f, maxX = 0.0f, maxY = 0.0f;
    for (uint c = 0; c < 8; ++c) {
        float3 p = float3((c & 1) ? node.hi.x : node.lo.x,
                          (c & 2) ? node.hi.y : node.lo.y,
                          (c & 4) ? node.hi.z : node.lo.z);
        float4 q = clip * float4(p, 1.0f);
        if (!all(isfinite(q)) || q.w <= 0.0f ||
            q.z < (params.clipDepthZeroToOne ? 0.0f : -q.w))
            return 1.0e30f; // conservative near/behind camera
        nearW = min(nearW, q.w);
        maxX = max(maxX, abs(q.x));
        maxY = max(maxY, abs(q.y));
    }
    float error = node.geometricError;
    float nx = length(float3(clip[0][0], clip[1][0], clip[2][0]));
    float ny = length(float3(clip[0][1], clip[1][1], clip[2][1]));
    float nw = length(float3(clip[0][3], clip[1][3], clip[2][3]));
    float delta = nw * error;
    if (nearW <= delta) return 1.0e30f;
    float pixels = 0.5f * max(
        float(params.width) * error * (nx * nearW + maxX * nw),
        float(params.height) * error * (ny * nearW + maxY * nw)) /
        (nearW * (nearW - delta));
    return isfinite(pixels) ? pixels : 1.0e30f;
}
)MSL")+spatial::homogeneousClipShader(true)+R"MSL(
inline bool outsideFrustum(float4x4 clip, Node n) {
    return spatiumClipOutside(clip,n.lo.xyz,n.hi.xyz,false);
}
inline void markInvalid(device atomic_uint* counters) {
    atomic_fetch_or_explicit(counters + 3, 1u, memory_order_relaxed);
}
kernel void cs_main(device const uchar* metadata [[buffer(0)]],
                    device const Instance* instances [[buffer(1)]],
                    device Selected* output [[buffer(2)]],
                    device atomic_uint* counters [[buffer(3)]],
                    device const uint* previousRefined [[buffer(5)]],
                    device uint* nextRefined [[buffer(6)]],
#if defined(STRATA_SPATIAL_MASK)
                    device const uint* spatialMask [[buffer(7)]],
#endif
                    constant Params& params [[buffer(8)]],
                    uint tid [[thread_position_in_grid]]) {
    if (tid >= params.instanceCount) return;
    device const Header* header = (device const Header*)metadata;
    if (header->version != 2u || header->primitiveCount == 0 ||
        header->nodeCount == 0 || header->rootCount == 0) {
        markInvalid(counters);
        return;
    }
    const Instance inst = instances[tid];
    if (!inst.enabled) return;
    if (inst.primitiveIndex >= header->primitiveCount) {
        markInvalid(counters);
        return;
    }
    device const Primitive* primitives =
        (device const Primitive*)(metadata + header->primitivesOffset);
    device const Node* nodes =
        (device const Node*)(metadata + header->nodesOffset);
    device const uint* roots =
        (device const uint*)(metadata + header->rootsOffset);
    const Primitive primitive = primitives[inst.primitiveIndex];
    if (primitive.gpuFirstIndex == 0xffffffffu ||
        primitive.rootBase > header->rootCount ||
        primitive.rootCount > header->rootCount - primitive.rootBase ||
        primitive.nodeBase > header->nodeCount ||
        primitive.nodeCount > header->nodeCount - primitive.nodeBase) {
        markInvalid(counters);
        return;
    }
    const float4x4 objectToClip = params.viewProjection *
        float4x4(inst.c0, inst.c1, inst.c2, inst.c3);
#if defined(STRATA_SPATIAL_MASK)
#if defined(STRATA_SPATIAL_VERIFY_NEGATIVE)
    // Stateless verified variants reuse the otherwise unused previous
    // history field as the base ordinal of a shared batch mask.
    const uint maskOrdinal=params.temporalHasPrevious+tid+1u;
#else
    const uint maskOrdinal=tid+1u;
#endif
    if(spatialMask[0]==0u&&spatialMask[maskOrdinal]==0u){
#if defined(STRATA_SPATIAL_VERIFY_NEGATIVE)
        // Match the native legacy refinement-before-frustum contract.
        // Never skip a root that might refine or cannot be proven outside.
        bool proven=params.frustumCull!=0u&&params.hysteresisFraction==0.0f&&
            primitive.rootCount>0u&&primitive.rootCount<=64u;
        for(uint ri=0u;proven&&ri<primitive.rootCount;++ri){
            const uint root=roots[primitive.rootBase+ri];
            if(root<primitive.nodeBase||root>=primitive.nodeBase+primitive.nodeCount){
                proven=false;break;
            }
            const Node n=nodes[root];
            if(!n.resident||!all(isfinite(n.lo.xyz))||!all(isfinite(n.hi.xyz))||
               any(n.lo.xyz>n.hi.xyz)||
               (n.childCount!=0u&&projectError(objectToClip,n,params)>params.thresholdPixels)||
               !outsideFrustum(objectToClip,n)){
                proven=false;break;
            }
        }
        if(proven)return;
#else
        return;
#endif
    }
#endif

    // One thread traverses one material primitive instance. No shared queue
    // or unbounded recursion. Parent fallback occurs when ANY child is absent.
    for (uint ri = 0; ri < primitive.rootCount; ++ri) {
        uint stack[128];
        uint top = 0;
        const uint root = roots[primitive.rootBase + ri];
        if (root < primitive.nodeBase ||
            root >= primitive.nodeBase + primitive.nodeCount) {
            markInvalid(counters);
            return;
        }
        stack[top++] = root;
        uint visited = 0;
        while (top) {
            if (++visited > primitive.nodeCount) {
                markInvalid(counters);
                return; // corrupt graph / unexpected cycle
            }
            const uint id = stack[--top];
            if (id >= header->nodeCount) {
                markInvalid(counters);
                return;
            }
            const Node node = nodes[id];
            atomic_fetch_add_explicit(counters + 2, 1u, memory_order_relaxed);
            if (!node.resident) {
                markInvalid(counters); // parent/root residency promise broken
                return;
            }
            float threshold=params.thresholdPixels;
            if(params.hysteresisFraction>0.0f &&
               params.temporalHasPrevious!=0u &&
               id<params.temporalNodeCount){
                const bool wasFine=previousRefined[id]!=0u;
                threshold*=wasFine
                    ? (1.0f-params.hysteresisFraction)
                    : (1.0f+params.hysteresisFraction);
            }
            bool refine = node.childCount != 0 &&
                projectError(objectToClip, node, params) > threshold;
            if (refine) {
                if (node.firstChild < primitive.nodeBase ||
                    node.firstChild >= primitive.nodeBase + primitive.nodeCount ||
                    node.childCount > primitive.nodeBase +
                        primitive.nodeCount - node.firstChild) {
                    markInvalid(counters);
                    return;
                }
                for (uint c = 0; c < node.childCount; ++c)
                    if (!nodes[node.firstChild + c].resident) {
                        refine = false;
                        break;
                    }
                if (refine && top + node.childCount > 128u) {
                    markInvalid(counters); // NO truncated output may be rendered
                    return;
                }
            }
            if(params.hysteresisFraction>0.0f &&
               id<params.temporalNodeCount)
                nextRefined[id]=refine?1u:0u;
            if (refine) {
                for (uint c = node.childCount; c > 0; --c)
                    stack[top++] = node.firstChild + c - 1u;
                continue;
            }
            if (params.frustumCull &&
                outsideFrustum(objectToClip, node))
                continue;
            if (!node.sourceIndexCount ||
                primitive.gpuFirstIndex >
                    0xffffffffu - node.sourceFirstIndex) {
                markInvalid(counters);
                return;
            }
            uint at = atomic_fetch_add_explicit(
                counters, 1u, memory_order_relaxed);
            if (at >= params.outputCapacity) {
                atomic_fetch_or_explicit(counters + 1, 1u,
                                         memory_order_relaxed);
                continue;
            }
            Selected selected;
            selected.instanceToken = inst.instanceToken;
            selected.gpuFirstIndex =
                primitive.gpuFirstIndex + node.sourceFirstIndex;
            selected.indexCount = node.sourceIndexCount;
            selected.materialGroup = node.materialGroup;
            selected.nodeIndex = id;
            selected.primitiveIndex = inst.primitiveIndex;
            selected.localFirstIndex = node.sourceFirstIndex;
            selected.reserved = 0;
            output[at] = selected;
        }
    }
}
)MSL";
    return source.c_str();
}
const char* metalSpatialCullingShader(){
    static const std::string source=std::string("#define STRATA_SPATIAL_MASK 1\n")+metalCullingShader();
    return source.c_str();
}
const char* metalSpatialVerifiedCullingShader(){
    static const std::string source=std::string("#define STRATA_SPATIAL_VERIFY_NEGATIVE 1\n")+metalSpatialCullingShader();
    return source.c_str();
}
// The GPU resets ALL refined bits for the current frame; only traversed
// parent nodes are set. This is exactly CPU SelectionOutput::refinedNodes.
constexpr const char* kMetalTemporalReset=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Params { uint count; };
kernel void cs_main(device uint* state [[buffer(0)]],
                    constant Params& p [[buffer(8)]],
                    uint id [[thread_position_in_grid]]) {
    if(id<p.count)state[id]=0u;
}
)MSL";

// Restore the entire previous GPU history after invalid/capacity-overflow
// selection. Unlike CPU readback this happens in the same GPU command queue
// and never changes Renderer3D's chosen draw owner.
constexpr const char* kMetalTemporalSafety=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Params { uint count, hasPrevious; };
kernel void cs_main(device const atomic_uint* counters [[buffer(0)]],
                    device const uint* previous [[buffer(1)]],
                    device uint* next [[buffer(2)]],
                    constant Params& p [[buffer(8)]],
                    uint id [[thread_position_in_grid]]) {
    if(id>=p.count)return;
    const uint overflow=atomic_load_explicit(counters+1,memory_order_relaxed);
    const uint invalid=atomic_load_explicit(counters+3,memory_order_relaxed);
    if(overflow!=0u || invalid!=0u)
        next[id]=p.hasPrevious!=0u?previous[id]:0u;
}
)MSL";
#endif // !__EMSCRIPTEN__
} // namespace

GpuSceneInstance makeGpuSceneInstance(const mat4& objectToWorld,
                                     uint32_t primitiveIndex,
                                     uint32_t instanceToken, bool enabled) {
    GpuSceneInstance instance{};
    std::memcpy(instance.objectToWorld, objectToWorld.m,
                sizeof(instance.objectToWorld));
    instance.primitiveIndex = primitiveIndex;
    instance.instanceToken = instanceToken;
    instance.enabled = enabled ? 1u : 0u;
    return instance;
}

ViewConfig cpuReferenceView(const GpuPassConfig& pass,
                            const GpuSceneInstance& instance) {
    mat4 world{};
    std::memcpy(world.m, instance.objectToWorld, sizeof(world.m));
    ViewConfig reference{};
    reference.objectToClip = pass.viewProjection * world;
    reference.width = pass.width;
    reference.height = pass.height;
    reference.clipDepthZeroToOne = pass.clipDepthZeroToOne;
    reference.frustumCull = pass.frustumCull;
    reference.errorThresholdPixels = pass.errorThresholdPixels;
    reference.maxSelectedNodes = pass.maxOutputClusters;
    reference.hysteresisFraction=pass.hysteresisFraction;
    return reference;
}

bool compareGpuSelection(const ModelAsset& source,
                         const std::vector<GpuSceneInstance>& instances,
                         const GpuPassConfig& pass,
                         uint32_t pooledFirstIndex,
                         const GpuSelectionReadback& gpu,
                         std::string* error,
                         const std::vector<uint8_t>* previousRefined) {
    if (error) error->clear();
    auto fail = [&](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
    if (!gpu.valid() || gpu.counters.overflow || gpu.counters.invalid ||
        gpu.counters.produced != gpu.ranges.size())
        return fail("GPU range readback was incomplete, invalid or overflowed");
    if (source.primitives.empty() || instances.empty())
        return fail("empty Strata source or instance set");
    using Key = std::array<uint32_t, 7>;
    std::vector<Key> expected;
    std::vector<Key> actual;
    std::set<uint32_t> tokens;

    for (const auto& item : gpu.ranges) {
        actual.push_back({item.instanceToken, item.gpuFirstIndex,
                          item.indexCount, item.materialGroup,
                          item.nodeIndex, item.primitiveIndex,
                          item.localFirstIndex});
    }
    if(!std::isfinite(pass.hysteresisFraction) ||
       pass.hysteresisFraction<0.f || pass.hysteresisFraction>.45f)
        return fail("GPU temporal policy invalid for CPU reference");
    std::vector<uint64_t> primitiveIndexOffsets(source.primitives.size());
    std::vector<uint64_t> primitiveNodeOffsets(source.primitives.size());
    uint64_t indexCursor = 0, nodeCursor = 0;
    for (size_t i = 0; i < source.primitives.size(); ++i) {
        primitiveIndexOffsets[i] = indexCursor;
        primitiveNodeOffsets[i] = nodeCursor;
        indexCursor += source.primitives[i].geometry.indices.size();
        nodeCursor += source.primitives[i].geometry.nodes.size();
        if (indexCursor + uint64_t(pooledFirstIndex) >
                std::numeric_limits<uint32_t>::max() ||
            nodeCursor > std::numeric_limits<uint32_t>::max())
            return fail("Strata source exceeds GPU index/node address range");
    }
    if(previousRefined && previousRefined->size()!=nodeCursor)
        return fail("previous GPU temporal mask does not match source metadata nodes");
    for (const auto& instance : instances) {
        if (!instance.enabled) continue;
        if (!instance.instanceToken ||
            !tokens.insert(instance.instanceToken).second ||
            instance.primitiveIndex >= source.primitives.size())
            return fail("GPU instance token or primitive reference invalid");
        const auto& p = source.primitives[instance.primitiveIndex];
        ViewPlan cpu;
        std::string reason;
        ViewConfig cpuView=cpuReferenceView(pass,instance);
        std::vector<uint8_t> localHistory;
        if(previousRefined){
            const size_t begin=size_t(primitiveNodeOffsets[instance.primitiveIndex]);
            localHistory.assign(previousRefined->begin()+begin,
                previousRefined->begin()+begin+p.geometry.nodes.size());
            cpuView.previousRefined=&localHistory;
        }
        if (!planView(p.geometry,cpuView,cpu,&reason))
            return fail("CPU reference selection failed: " + reason);
        // CPU can decide to retain a resident parent under budget pressure.
        // GPU emits overflow instead, so those cases are not equivalent.
        if (cpu.budgetExceeded)
            return fail("CPU reference used a budget fallback; not GPU-parity comparable");
        for (const auto& range : cpu.ranges) {
            const uint64_t offset = uint64_t(pooledFirstIndex) +
                primitiveIndexOffsets[instance.primitiveIndex] + range.firstIndex;
            const uint64_t node = primitiveNodeOffsets[instance.primitiveIndex] +
                range.node;
            if (offset > std::numeric_limits<uint32_t>::max() ||
                node > std::numeric_limits<uint32_t>::max())
                return fail("CPU reference output address overflow");
            expected.push_back({
                instance.instanceToken, uint32_t(offset), range.indexCount,
                range.materialGroup, uint32_t(node), instance.primitiveIndex,
                range.firstIndex
            });
        }
    }
    std::sort(expected.begin(), expected.end());
    std::sort(actual.begin(), actual.end());
    if (expected != actual)
        return fail("Strata GPU/CPU visible cluster mismatch: expected " +
                    std::to_string(expected.size()) + " vs GPU " +
                    std::to_string(actual.size()) + " ranges");
    return true;
}

bool GpuClusterCulling::requestReadback(
    gfx::Device& dev, const GpuSelectionSubmission& submission,
    GpuSelectionReadbackFn callback) {
    if (!callback) return false;
    const auto reject = [&]() {
        GpuSelectionReadback failed;
        callback(std::move(failed));
        return false;
    };
    if ((dev.info().backend != gfx::Backend::Metal &&
         dev.info().backend != gfx::Backend::Vulkan) ||
        !submission.valid() || submission.capacity > 2048 ||
        submission.frameSerial != dev.frameSerial())
        return reject();
    const size_t frameSlot = submission.frameSerial % kFramesInFlight;
    if (epochs_[frameSlot] != submission.frameSerial ||
        submission.submission >= cursors_[frameSlot] ||
        submission.submission >= slots_[frameSlot].size())
        return reject();
    const auto& slot = slots_[frameSlot][submission.submission];
    if (submission.ranges != slot.ranges ||
        submission.counters != slot.counters)
        return reject();

    struct Pending {
        GpuSelectionReadbackFn callback;
        std::vector<uint8_t> counters;
        std::vector<uint8_t> ranges;
        bool countersReady = false, rangesReady = false, delivered = false;
    };
    auto pending = std::make_shared<Pending>();
    pending->callback = std::move(callback);
    const auto maybeComplete = [](const std::shared_ptr<Pending>& state) {
        if (!state->countersReady || !state->rangesReady ||
            state->delivered) return;
        state->delivered = true;
        GpuSelectionReadback result;
        if (state->counters.size() == sizeof(GpuSelectionCounters)) {
            std::memcpy(&result.counters, state->counters.data(),
                        sizeof(result.counters));
            const size_t produced = result.counters.produced;
            if (result.counters.invalid) {
                result.status = GpuSelectionReadback::Status::Invalid;
            } else if (result.counters.overflow ||
                       produced > state->ranges.size() /
                           sizeof(GpuSelectedCluster)) {
                result.status = GpuSelectionReadback::Status::Overflow;
            } else if (state->ranges.size() % sizeof(GpuSelectedCluster) == 0) {
                result.status = GpuSelectionReadback::Status::Valid;
                result.ranges.resize(produced);
                if (produced)
                    std::memcpy(result.ranges.data(), state->ranges.data(),
                                produced * sizeof(GpuSelectedCluster));
            }
        }
        state->callback(std::move(result));
    };
    const bool first = dev.readBufferAsync(
        slot.counters, sizeof(GpuSelectionCounters),
        [pending, maybeComplete](std::vector<uint8_t> bytes) {
            pending->counters = std::move(bytes);
            pending->countersReady = true;
            maybeComplete(pending);
        });
    const bool second = first && dev.readBufferAsync(
        slot.ranges, size_t(submission.capacity) * sizeof(GpuSelectedCluster),
        [pending, maybeComplete](std::vector<uint8_t> bytes) {
            pending->ranges = std::move(bytes);
            pending->rangesReady = true;
            maybeComplete(pending);
        });
    if (!second) {
        pending->countersReady = pending->rangesReady = true;
        pending->counters.clear();
        pending->ranges.clear();
        maybeComplete(pending);
        return false;
    }
    return true;
}

bool GpuClusterCulling::allocate(gfx::Device& dev, gfx::BufferHandle& h,
                                 size_t& bytes, size_t needed,
                                 const char* label) {
    if (h.valid() && bytes >= needed) return true;
    gfx::BufferDesc desc{};
    desc.type = gfx::BufferType::Storage;
    desc.usage = gfx::Usage::Immutable;
    desc.size = needed;
    desc.label = label;
    const gfx::BufferHandle created = dev.createBuffer(desc);
    if (!created.valid()) return false;
    if (h.valid()) dev.destroyBuffer(h);
    h = created;
    bytes = needed;
    return true;
}

// One bounded history per metadata source, original primitive,
// stable instance token, camera/pass slot and source/policy revision.
// A GPU-written mask is never overwritten until its triple-buffer frame
// slot is confirmed complete; previous and next are separate resources.
void GpuClusterCulling::expireTemporal(gfx::Device& dev,uint64_t frame) {
    const uint64_t completed=dev.completedFrameSerial();
    if(!completed)return;
    for(auto it=temporal_.begin();it!=temporal_.end();){
        const auto& record=it->second;
        const uint64_t lastUsed=std::max(
            record.lastFrame,record.lastAttemptFrame);
        bool inFlight=false;
        for(const uint64_t epoch:record.frame)
            if(epoch && epoch>completed)inFlight=true;
        if(!lastUsed || frame<=lastUsed ||
           frame-lastUsed<=120 || inFlight) {
            ++it;
            continue;
        }
        for(const auto handle:record.state)
            if(handle.valid()){
                dev.destroyBuffer(handle);
                temporalStats_.retainedBytes-=size_t(record.nodes)*sizeof(uint32_t);
            }
        ++temporalStats_.expired;
        it=temporal_.erase(it);
    }
    temporalStats_.histories=temporal_.size();
}

void GpuClusterCulling::releaseTemporal(gfx::Device& dev) {
    for(auto& [key,record]:temporal_)
        for(const auto handle:record.state)
            if(handle.valid())dev.destroyBuffer(handle);
    temporal_.clear();
    if(temporalResetPipeline_.valid())
        dev.destroyCompute(temporalResetPipeline_);
    if(temporalSafetyPipeline_.valid())
        dev.destroyCompute(temporalSafetyPipeline_);
    temporalResetPipeline_={};
    temporalSafetyPipeline_={};
    temporalStats_={};
}

bool GpuClusterCulling::prepareTemporal(
        gfx::Device& dev,gfx::BufferHandle metadata,
        const GpuSceneInstance& instance,const GpuPassConfig& config,
        uint64_t frame,gfx::BufferHandle& previous,
        gfx::BufferHandle& next,bool& warm,TemporalKey& key) {
    if(!metadata.valid() || !instance.enabled || !instance.instanceToken ||
       !config.temporalPassId || !config.temporalRevision ||
       config.temporalNodeCount==0 || config.temporalNodeCount>262144 ||
       !std::isfinite(config.hysteresisFraction) ||
       config.hysteresisFraction<=0.f ||
       config.hysteresisFraction>.45f)return false;
    expireTemporal(dev,frame);
    key={metadata.id,instance.instanceToken,instance.primitiveIndex,
         config.temporalPassId,config.temporalRevision};
    auto it=temporal_.find(key);
    const bool newlyCreated=it==temporal_.end();
    if(newlyCreated){
        if(temporal_.size()>=kMaxTemporalHistories)return false;
        TemporalRecord fresh{};
        fresh.nodes=config.temporalNodeCount;
        it=temporal_.emplace(key,fresh).first;
    }
    TemporalRecord& record=it->second;
    if(record.nodes!=config.temporalNodeCount ||
       (record.lastFrame>=frame && record.lastFrame!=0))
        return false;
    const size_t slot=size_t(frame%kFramesInFlight);
    // No retry of an attempted key in the same GPU encoder epoch: even
    // failed later passes can leave GPU commands referencing this slot.
    if(record.frame[slot]==frame)return false;
    if(record.frame[slot] && record.frame[slot]!=frame &&
       (dev.completedFrameSerial()==0 ||
        record.frame[slot]>dev.completedFrameSerial()))
        return false;
    // If no submission occurred in the previous two frame epochs, old
    // history is considered cold. This also avoids using the output slot
    // as its own previous input after a triple-buffer wrap.
    warm=record.lastFrame && frame>record.lastFrame &&
         frame-record.lastFrame<kFramesInFlight &&
         record.width==uint32_t(config.width) &&
         record.height==uint32_t(config.height) &&
         record.clipDepthZeroToOne==config.clipDepthZeroToOne &&
         record.fraction==config.hysteresisFraction;
    previous={};
    if(warm){
        const size_t previousSlot=size_t(record.lastFrame%kFramesInFlight);
        if(previousSlot==slot ||
           !record.state[previousSlot].valid() ||
           record.frame[previousSlot]!=record.lastFrame)
            warm=false;
        else previous=record.state[previousSlot];
    }
    const size_t bytes=size_t(record.nodes)*sizeof(uint32_t);
    if(!record.state[slot].valid()){
        if(bytes>kMaxTemporalBytes-temporalStats_.retainedBytes){
            if(newlyCreated)temporal_.erase(it);
            return false;
        }
        std::vector<uint32_t> zeros(record.nodes,0);
        gfx::BufferDesc desc{};
        desc.type=gfx::BufferType::Storage;
        desc.usage=gfx::Usage::Immutable;
        desc.size=bytes;
        desc.data=zeros.data();
        desc.label="STRATA GPU temporal LOD refined mask";
        record.state[slot]=dev.createBuffer(desc);
        if(!record.state[slot].valid()){
            if(newlyCreated)temporal_.erase(it);
            return false;
        }
        temporalStats_.retainedBytes+=bytes;
        temporalStats_.peakRetainedBytes=std::max(
            temporalStats_.peakRetainedBytes,temporalStats_.retainedBytes);
    }
    next=record.state[slot];
    if(!warm)previous=next; // shader does not read previous on cold start
    // Mark attempted GPU use BEFORE encoding any compute commands. A later
    // failure cannot permit this buffer to be reused by a younger frame
    // whose RHI completion fence has not reached the attempted epoch.
    record.frame[slot]=frame;
    record.lastAttemptFrame=frame;
    temporalStats_.histories=temporal_.size();
    temporalStats_.peakHistories=std::max(
        temporalStats_.peakHistories,temporalStats_.histories);
    return true;
}

bool GpuClusterCulling::dispatch(gfx::Device& dev,gfx::BufferHandle metadata,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& config,
        uint64_t frameSerial,GpuSelectionSubmission& out) {
    return dispatchImpl(dev,metadata,instances,config,frameSerial,out,false);
}
bool GpuClusterCulling::dispatchSpatialDiagnostic(gfx::Device& dev,gfx::BufferHandle metadata,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& config,
        const SpatialDiagnosticInput& input,GpuSelectionSubmission& out){
    out={};
    if(!dev.gpuHealthy()){spatialPrefilter_.invalidate();return false;}
    if(!config.frustumCull||config.hysteresisFraction!=0.f||config.maxRasterIndexCount||
       config.gpuFallbackEnabled||!input.certified||input.frameSerial!=dev.frameSerial()||
       !dev.canUpdateSharedBuffers()||!dev.gpuSubmissionFence()||!dev.gpuHealthy()||
       (input.verifyNegativeMask&&dev.info().backend!=gfx::Backend::Vulkan&&
        dev.info().backend!=gfx::Backend::Metal)||
       (dev.info().backend==gfx::Backend::Vulkan&&!dev.supportsBufferPushConstantCompute(8)))
        return false;
    return dispatchImpl(dev,metadata,instances,config,input.frameSerial,out,false,&input);
}
bool GpuClusterCulling::dispatchBatchMaskDiagnostic(gfx::Device& dev,
        gfx::BufferHandle metadata,const GpuSceneInstance& instance,
        const GpuPassConfig& config,const BatchMaskSlice& slice,GpuSelectionSubmission& out,bool production,bool guardedProbe){
    out={};
    const auto backend=dev.info().backend;
    const bool guarded=production||guardedProbe;
    if(production&&guardedProbe)return false;
    if((backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)||
       (backend==gfx::Backend::Vulkan&&!dev.supportsBufferPushConstantCompute(8))||
       !dev.gpuHealthy()||!dev.canUpdateSharedBuffers()||
       !slice.frame||slice.frame!=dev.frameSerial()||!slice.fence||
       slice.fence!=dev.gpuSubmissionFence()||slice.metadata!=metadata||
       !slice.count||slice.count>4096||slice.ordinal>=slice.count||
       slice.route==spatial::MortonSnapshotRoute::Refused||
       slice.mask==metadata||!spatial::gpu_query_detail::bufferFits(dev,slice.mask,(size_t(slice.count)+1)*4)||
       !instance.instanceToken||instance.enabled!=1||instance.reserved||
       !config.frustumCull||config.hysteresisFraction!=0.f||
       config.maxRasterIndexCount||
       (!guarded&&config.gpuFallbackEnabled)||
       (guarded&&(backend!=gfx::Backend::Vulkan||
          (production&&dev.info().executionKind!=gfx::GpuExecutionKind::Physical)||
          !dev.supportsMultiDrawIndirect()||!config.gpuFallbackEnabled||
          !config.gpuFallbackIndexCount||config.gpuFallbackIndexCount%3u||
          config.gpuFallbackBaseVertex!=config.baseVertex||
          uint64_t(config.gpuFallbackFirstIndex)+config.gpuFallbackIndexCount>UINT32_MAX)))return false;
    return dispatchImpl(dev,metadata,{instance},config,slice.frame,out,false,nullptr,&slice,production);
}

bool GpuClusterCulling::dispatchVerifiedSpatialIndirectProbe(gfx::Device& dev,
        gfx::BufferHandle metadata,const GpuSceneInstance& instance,
        const GpuPassConfig& config,const SpatialDiagnosticInput& input,
        GpuSelectionSubmission& out){
    out={};
    if(dev.info().backend!=gfx::Backend::Vulkan||!dev.gpuHealthy()||
       !dev.supportsBufferPushConstantCompute(8)||!dev.supportsMultiDrawIndirect()||
       !dev.canUpdateSharedBuffers()||!dev.gpuSubmissionFence()||
       !input.verifyNegativeMask||!input.certified||input.metadata!=metadata||
       !input.frameSerial||input.frameSerial!=dev.frameSerial()||
       instance.enabled!=1||!instance.instanceToken||instance.reserved||
       !config.frustumCull||config.hysteresisFraction!=0.f||
       !config.gpuFallbackEnabled||!config.gpuFallbackIndexCount||
       config.gpuFallbackIndexCount%3u||config.gpuFallbackBaseVertex!=config.baseVertex||
       uint64_t(config.gpuFallbackFirstIndex)+config.gpuFallbackIndexCount>UINT32_MAX)
        return false;
    return dispatchImpl(dev,metadata,{instance},config,input.frameSerial,out,false,&input);
}

bool GpuClusterCulling::requestVerifiedSpatialIndirectReadback(gfx::Device& dev,
        const GpuSelectionSubmission& s,std::function<void(std::vector<uint8_t>)> callback){
    if(!callback)return false;
    const auto reject=[&](){callback({});return false;};
    if(dev.info().backend!=gfx::Backend::Vulkan||!dev.gpuHealthy()||
       !s.valid()||!s.spatialPrefilterApplied||s.indirect.valid()||
       s.spatialMaintenance==spatial::MortonSnapshotRoute::Refused||
       s.submittedInstances!=1||s.temporalApplied||s.casterOffsets.valid()||
       s.capacity>2048||s.frameSerial!=dev.frameSerial()||!dev.gpuSubmissionFence())
        return reject();
    const auto index=size_t(s.frameSerial%kFramesInFlight);
    if(epochs_[index]!=s.frameSerial||s.submission>=cursors_[index]||
       s.submission>=slots_[index].size())return reject();
    const auto& slot=slots_[index][s.submission];
    if(slot.spatialDevice!=&dev||slot.spatialFence!=dev.gpuSubmissionFence()||
       slot.verifiedIndirectCapacity!=s.capacity||slot.verifiedIndirectRoute!=s.spatialMaintenance||
       slot.ranges!=s.ranges||slot.counters!=s.counters||!slot.indirect.valid()||
       slot.indirectBytes<size_t(s.capacity)*sizeof(gfx::DrawIndexedIndirectCommand))return reject();
    // Device readback may refuse synchronously; preserve exactly-once
    // notification even if the backend invokes the callback before returning.
    struct Delivery { bool delivered=false;std::function<void(std::vector<uint8_t>)> fn; };
    auto delivery=std::make_shared<Delivery>();
    delivery->fn=std::move(callback);
    auto complete=[delivery](std::vector<uint8_t> bytes){
        if(delivery->delivered)return;
        delivery->delivered=true;delivery->fn(std::move(bytes));
    };
    const bool accepted=dev.readBufferAsync(slot.indirect,
        size_t(s.capacity)*sizeof(gfx::DrawIndexedIndirectCommand),complete);
    if(!accepted)complete({});
    return accepted;
}

bool GpuClusterCulling::dispatchCompleteCasterFrontier(gfx::Device& dev,gfx::BufferHandle metadata,
        const GpuSceneInstance& instance,const GpuPassConfig& view,GpuSelectionSubmission& out) {
    const auto backend=dev.info().backend;
    if((backend!=gfx::Backend::Metal&&
        !(backend==gfx::Backend::Vulkan&&dev.supportsBufferPushConstantCompute(6)&&dev.supportsStorageBufferCopy()))||!dev.gpuHealthy()||
       !dev.canUpdateSharedBuffers()||!dev.frameSerial()||!dev.gpuSubmissionFence()||
       instance.enabled!=1||!instance.instanceToken||!view.maxOutputClusters||
       view.maxOutputClusters>2048)return false;
    auto config=view;
    config.frustumCull=false;config.hysteresisFraction=0.f;
    config.temporalNodeCount=0;config.temporalPassId=0;config.temporalRevision=0;
    config.gpuFallbackEnabled=false;
    return dispatchImpl(dev,metadata,{instance},config,dev.frameSerial(),out,true);
}
bool GpuClusterCulling::ownsCompleteCasterFrontier(const gfx::Device& dev,
        const GpuSelectionSubmission& s)const noexcept {
    if(!s.valid()||!s.casterOffsets.valid()||s.temporalApplied||s.indirect.valid()||
       s.submittedInstances!=1||s.frameSerial!=dev.frameSerial()||
       (dev.info().backend!=gfx::Backend::Metal&&dev.info().backend!=gfx::Backend::Vulkan)||
       !dev.gpuHealthy()||!dev.gpuSubmissionFence())return false;
    const auto frame=size_t(s.frameSerial%kFramesInFlight);
    if(epochs_[frame]!=s.frameSerial||s.submission>=cursors_[frame]||
       s.submission>=slots_[frame].size())return false;
    const auto& slot=slots_[frame][s.submission];
    return slot.casterDevice==&dev&&slot.casterFence==dev.gpuSubmissionFence()&&
           slot.casterCapacity==s.capacity&&slot.ranges==s.ranges&&
           slot.counters==s.counters&&slot.casterOffsets==s.casterOffsets;
}
bool GpuClusterCulling::dispatchImpl(gfx::Device& dev,
        gfx::BufferHandle gpuMetadataV2,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& config,uint64_t frameSerial,GpuSelectionSubmission& out,
        bool checkedCaster,const SpatialDiagnosticInput* spatialInput,const BatchMaskSlice* batchMask,bool batchProduction) {
    const bool filtered=spatialInput!=nullptr||batchMask!=nullptr;
    if((spatialInput&&batchMask)||(batchProduction&&!batchMask))return false;
    auto spatialMaintenance=batchMask?batchMask->route:spatial::MortonSnapshotRoute::Refused;
    const bool vulkan=dev.info().backend==gfx::Backend::Vulkan;
    const bool casterVk=vulkan&&checkedCaster;
    const bool indirectVk=vulkan&&!checkedCaster;
    const bool temporal=config.hysteresisFraction>0.f;
    if ((dev.info().backend != gfx::Backend::Metal && !vulkan) ||
        !std::isfinite(config.hysteresisFraction) ||
        config.hysteresisFraction<0.f || config.hysteresisFraction>.45f ||
        (temporal && (instances.size()!=1 ||
                      !config.temporalPassId ||
                      !config.temporalRevision ||
                      !config.temporalNodeCount ||
                      config.temporalNodeCount>262144 ||
                      !instances[0].enabled)) ||
        !dev.supportsCompute() || !gpuMetadataV2.valid() ||
        (config.maxRasterIndexCount&&(!vulkan||frameSerial!=dev.frameSerial()||instances.size()!=1||!instances[0].enabled||
            !config.gpuFallbackEnabled||config.maxRasterIndexCount%3u||
            config.gpuFallbackIndexCount>config.maxRasterIndexCount)) ||
        (vulkan && (config.maxOutputClusters>2048 ||
                    config.baseVertex<0 ||
                    (config.gpuFallbackEnabled &&
                     (!config.gpuFallbackIndexCount ||
                      config.gpuFallbackIndexCount%3u!=0 ||
                      config.gpuFallbackBaseVertex<0 ||
                      config.gpuFallbackBaseVertex!=config.baseVertex)))) ||
        !frameSerial || instances.empty() || instances.size() > 4096 ||
        config.maxOutputClusters == 0 || config.maxOutputClusters > 65536 ||
        config.width <= 0 || config.height <= 0 ||
        config.width > 32768 || config.height > 32768 ||
        !std::isfinite(config.errorThresholdPixels) ||
        config.errorThresholdPixels <= 0.f ||
        config.errorThresholdPixels > 10000.f)
        return false;
    for (float v : config.viewProjection.m)
        if (!std::isfinite(v)) return false;
    for (const auto& inst : instances) {
        for (float v : inst.objectToWorld)
            if (!std::isfinite(v)) return false;
    }
    // If the RHI exposes a serial, reject callers passing a different
    // epoch: otherwise a stale frame-slot could be overwritten in-flight.
    if (dev.frameSerial() != 0 && dev.frameSerial() != frameSerial)
        return false;
    const bool verifiedMask=batchMask||(spatialInput&&spatialInput->verifyNegativeMask);
    auto& selectionPipeline=filtered?(verifiedMask?spatialVerifiedPipeline_:spatialPipeline_):
        (casterVk?casterVulkanPipeline_:pipeline_);
    if (!selectionPipeline.valid()) {
        selectionPipeline = dev.createCompute({vulkan ? nullptr : (filtered?(verifiedMask?metalSpatialVerifiedCullingShader():metalSpatialCullingShader()):metalCullingShader()),
                                       casterVk?vulkanCompleteCasterCullingShader():vulkan?(filtered?(verifiedMask?vulkanSpatialVerifiedCullingShader():vulkanSpatialCullingShader()):kVulkanGpuCulling):nullptr,
                                       "Strata diagnostic GPU cluster culling",gfx::VulkanComputeLayout::BufferPushConstants});
        if (!selectionPipeline.valid()) return false;
    }
    if(temporal){
        if(!temporalResetPipeline_.valid())
            temporalResetPipeline_=dev.createCompute({
                vulkan?nullptr:kMetalTemporalReset,
                vulkan?kVulkanTemporalReset:nullptr,
                "STRATA GPU temporal refinement reset",gfx::VulkanComputeLayout::BufferPushConstants});
        if(!vulkan && !temporalSafetyPipeline_.valid())
            temporalSafetyPipeline_=dev.createCompute({
                kMetalTemporalSafety,nullptr,
                "STRATA GPU temporal invalid-selection rollback"});
        if(!temporalResetPipeline_.valid() ||
           (!vulkan && !temporalSafetyPipeline_.valid()))
            return false;
    }
    if(indirectVk){
        if(!indirectClearPipeline_.valid())
            indirectClearPipeline_=dev.createCompute({nullptr,
                kVulkanIndirectClear,"Strata Vulkan indirect clear",gfx::VulkanComputeLayout::BufferPushConstants});
        if(!indirectSafetyPipeline_.valid())
            indirectSafetyPipeline_=dev.createCompute({nullptr,
                kVulkanIndirectSafety,"Strata Vulkan indirect safety",gfx::VulkanComputeLayout::BufferPushConstants});
        if(!indirectClearPipeline_.valid() ||
           !indirectSafetyPipeline_.valid())return false;
    }
    const size_t index = frameSerial % kFramesInFlight;
    if (epochs_[index] != frameSerial) {
        // Backend must guarantee a completed frame slot before reuse, like
        // the existing GpuSceneDrawCommands 3-frame-slot implementation.
        if (epochs_[index] != 0 &&
            (dev.completedFrameSerial() == 0 ||
             dev.completedFrameSerial() < epochs_[index]))
            return false;
        // Checked caster buffers may also be consumed by scan/expansion
        // after selection. Frame-slot completion alone is not their proof.
        for(const auto& old:slots_[index]){
            if(old.casterFence&&(old.casterDevice!=&dev||
               dev.gpuCompletedFence()<old.casterFence))return false;
            if(old.spatialFence&&(old.spatialDevice!=&dev||
               dev.gpuCompletedFence()<old.spatialFence))return false;
        }
        epochs_[index] = frameSerial;
        cursors_[index] = 0;
    }
    const size_t submission = cursors_[index];
    if (submission >= kMaxSubmissionsPerFrame) return false;
    auto& pool = slots_[index];
    if (submission == pool.size()) pool.emplace_back();
    auto& slot = pool[submission];
    slot.casterDevice=nullptr;slot.casterFence=0;slot.casterCapacity=0;
    slot.spatialDevice=nullptr;slot.spatialFence=0;
    slot.verifiedIndirectCapacity=0;slot.verifiedIndirectRoute=spatial::MortonSnapshotRoute::Refused;
    slot.batchProduction=false;slot.batchMetadata={};
    slot.verifiedMetalSelection=false;slot.verifiedMetalCapacity=0;
    slot.verifiedMetalRoute=spatial::MortonSnapshotRoute::Refused;
    slot.rasterBound=0; // publish only after the guarded dispatch is encoded
    const size_t inputBytes = instances.size() * sizeof(GpuSceneInstance);
    const size_t outputBytes =
        size_t(config.maxOutputClusters) * sizeof(GpuSelectedCluster);
    if (!allocate(dev, slot.instances, slot.instancesBytes, inputBytes,
                  "Strata diagnostic GPU instances") ||
        !allocate(dev, slot.ranges, slot.rangesBytes, outputBytes,
                  "Strata diagnostic visible cluster ranges")) return false;
    if(indirectVk && (!slot.indirect.valid() ||
                  slot.indirectBytes < size_t(config.maxOutputClusters) *
                      sizeof(gfx::DrawIndexedIndirectCommand))){
        gfx::BufferDesc desc{};
        desc.type=gfx::BufferType::Indirect;
        desc.usage=gfx::Usage::Immutable;
        desc.size=size_t(config.maxOutputClusters) *
                  sizeof(gfx::DrawIndexedIndirectCommand);
        desc.label="Strata Vulkan GPU-authored indexed draws";
        const auto created=dev.createBuffer(desc);
        if(!created.valid())return false;
        if(slot.indirect.valid())dev.destroyBuffer(slot.indirect);
        slot.indirect=created;
        slot.indirectBytes=desc.size;
    }
    if (!slot.counters.valid()) {
        gfx::BufferDesc desc{};
        desc.type = gfx::BufferType::Storage;
        desc.usage = gfx::Usage::Immutable;
        desc.size = sizeof(GpuSelectionCounters);
        desc.label = "Strata diagnostic GPU counters";
        slot.counters = dev.createBuffer(desc);
        if (!slot.counters.valid()) return false;
    }
    if(checkedCaster&&!allocate(dev,slot.casterOffsets,slot.casterOffsetBytes,
            (size_t(config.maxOutputClusters)+1)*sizeof(uint32_t),
            "STRATA complete caster prefix offsets"))return false;
    gfx::BufferHandle previousTemporal{},nextTemporal{};
    TemporalKey temporalKey{};
    bool warmTemporal=false;
    if(temporal && !prepareTemporal(
        dev,gpuMetadataV2,instances.front(),config,frameSerial,
        previousTemporal,nextTemporal,warmTemporal,temporalKey)){
        ++temporalStats_.refused;
        return false; // caller uses unchanged CPU/Legacy draw route
    }
    // Stage18.3 records RHI submission overhead without GPU readbacks,
    // CPU clocks or changes to queue ordering. Count partial attempts too.
    const auto trackedBegin=[&](gfx::ComputeHandle pipeline) {
        ++temporalStats_.computeBeginAttempts;
        if(!dev.beginCompute(pipeline)){
            ++temporalStats_.computeBeginFailures;
            return false;
        }
        ++temporalStats_.computeEncodersOpened;
        return true;
    };
    const auto trackedDispatch=[&](uint32_t groups,uint64_t& stageCount) {
        ++temporalStats_.computeDispatchAttempts;
        temporalStats_.computeGroupsRequested+=groups;
        ++stageCount;
        const bool ok=dev.dispatchChecked(groups);
        if(ok)++temporalStats_.computeDispatchAccepted;
        else ++temporalStats_.computeDispatchFailures;
        return ok;
    };
    const GpuSelectionCounters zero{};
    if(checkedCaster){
        // Consume this slot before the first transfer: even a partially
        // encoded refusal cannot be overwritten by another same-frame job.
        ++cursors_[index];
        slot.casterDevice=&dev;slot.casterFence=dev.gpuSubmissionFence();
        if(!dev.updateStorageBufferChecked(slot.instances,instances.data(),inputBytes))return false;
    }else if(filtered){
        // Consume slot before any partial filtered encode. External buffers
        // remain leased by the caller, including on failure.
        const auto aliasesOutput=[&](gfx::BufferHandle h){
            return h.valid()&&(h==slot.instances||h==slot.ranges||h==slot.counters||
               h==slot.indirect||h==slot.casterOffsets);
        };
        if(batchMask){
            if(aliasesOutput(batchMask->mask))return false;
        }else for(auto h:spatialInput->handles())if(aliasesOutput(h))return false;
        ++cursors_[index];
        slot.spatialDevice=&dev;slot.spatialFence=dev.gpuSubmissionFence();
        if((spatialInput&&!spatialPrefilter_.prepare(dev,*spatialInput,uint32_t(instances.size()),gpuMetadataV2,spatialMaintenance))||
           !dev.updateStorageBufferChecked(slot.instances,instances.data(),inputBytes))return false;
    }else dev.updateBuffer(slot.instances, instances.data(), inputBytes);
    // GPU-only temporal mask reset; the previous frame's buffer is
    // strictly read-only and kept alive by the bounded triple ring.
    if(temporal){
        if(!trackedBegin(temporalResetPipeline_))return false;
        dev.setComputeBuffer(0,nextTemporal);
        const uint32_t count=config.temporalNodeCount;
        dev.setComputeUniforms(&count,sizeof(count));
        const bool cleared=trackedDispatch(count,temporalStats_.temporalResetDispatches);
        dev.endCompute();
        if(!cleared)return false;
    }
    if(checkedCaster||filtered){
        if(!dev.updateStorageBufferChecked(slot.counters,&zero,sizeof(zero)))return false;
    }else dev.updateBuffer(slot.counters, &zero, sizeof(zero));
    if(indirectVk){
        // First GPU pass clears all packet slots. It never requires
        // a CPU readback or uploads a full zero-argument array.
        if(!trackedBegin(indirectClearPipeline_))return false;
        dev.setComputeBuffer(0,slot.indirect);
        const uint32_t capacity=config.maxOutputClusters;
        dev.setComputeUniforms(&capacity,sizeof(capacity));
        const bool cleared=trackedDispatch(capacity,temporalStats_.indirectClearDispatches);
        dev.endCompute();
        if(!cleared)return false;
    }
    if (!trackedBegin(selectionPipeline)) return false;
    dev.setComputeBuffer(0, gpuMetadataV2);
    dev.setComputeBuffer(1, slot.instances);
    dev.setComputeBuffer(2, slot.ranges);
    dev.setComputeBuffer(3, slot.counters);
    if(indirectVk)dev.setComputeBuffer(4,slot.indirect);
    if(temporal){
        dev.setComputeBuffer(5,previousTemporal);
        dev.setComputeBuffer(6,nextTemporal);
    }else if(!casterVk){
        // Keep GPU shader resource slots valid on BOTH Vulkan and Metal
        // even while the optional temporal branch is disabled. The kernel
        // never touches these counters at hysteresisFraction=0.
        dev.setComputeBuffer(5,slot.counters);
        dev.setComputeBuffer(6,slot.counters);
    }
    if(filtered)dev.setComputeBuffer(7,batchMask?batchMask->mask:spatialInput->mask);
    GpuSelectionUniforms uniforms{};
    std::memcpy(uniforms.viewProjection, config.viewProjection.m,
                sizeof(uniforms.viewProjection));
    uniforms.instanceCount = uint32_t(instances.size());
    uniforms.outputCapacity = config.maxOutputClusters;
    uniforms.width = uint32_t(config.width);
    uniforms.height = uint32_t(config.height);
    uniforms.thresholdPixels = config.errorThresholdPixels;
    uniforms.clipDepthZeroToOne = config.clipDepthZeroToOne ? 1u : 0u;
    uniforms.frustumCull = config.frustumCull ? 1u : 0u;
    uniforms.reserved=uint32_t(config.baseVertex);
    uniforms.temporalNodeCount=temporal?config.temporalNodeCount:0;
    uniforms.temporalHasPrevious=batchMask?batchMask->ordinal:(warmTemporal?1u:0u);
    uniforms.hysteresisFraction=temporal?config.hysteresisFraction:0.f;
    uniforms.temporalReserved=config.maxRasterIndexCount;
    dev.setComputeUniforms(&uniforms, sizeof(uniforms));
    const bool encoded=trackedDispatch(uint32_t(instances.size()),temporalStats_.selectionDispatches);
    dev.endCompute();
    if(!encoded) return false;
    if(temporal && !vulkan){
        if(!trackedBegin(temporalSafetyPipeline_))return false;
        dev.setComputeBuffer(0,slot.counters);
        dev.setComputeBuffer(1,previousTemporal);
        dev.setComputeBuffer(2,nextTemporal);
        const uint32_t control[2]{
            config.temporalNodeCount,warmTemporal?1u:0u};
        dev.setComputeUniforms(control,sizeof(control));
        const bool safe=trackedDispatch(config.temporalNodeCount,temporalStats_.safetyDispatches);
        dev.endCompute();
        if(!safe)return false;
    }
    if(indirectVk){
        // Second GPU-only validation consumes counters from the selection
        // pass; invalid metadata/stack traversal or overflow zeroes ALL
        // GPU indirect indexCount fields. An incomplete packet can never
        // silently become partially visible geometry.
        if(!trackedBegin(indirectSafetyPipeline_))return false;
        dev.setComputeBuffer(0,slot.indirect);
        dev.setComputeBuffer(1,slot.counters);
        struct SafetyUniforms {
            uint32_t capacity=0, enableFallback=0, firstIndex=0, indexCount=0;
            int32_t baseVertex=0;
            uint32_t temporalNodeCount=0, temporalHasPrevious=0;
        } safety{};
        static_assert(sizeof(SafetyUniforms)==28);
        safety.capacity=config.maxOutputClusters;
        safety.enableFallback=config.gpuFallbackEnabled ? 1u : 0u;
        safety.firstIndex=config.gpuFallbackFirstIndex;
        safety.indexCount=config.gpuFallbackIndexCount;
        safety.baseVertex=config.gpuFallbackBaseVertex;
        safety.temporalNodeCount=temporal?config.temporalNodeCount:0;
        safety.temporalHasPrevious=warmTemporal?1u:0u;
        if(temporal){
            dev.setComputeBuffer(2,previousTemporal);
            dev.setComputeBuffer(3,nextTemporal);
        }else{
            // Statically used GLSL bindings 2/3 must remain descriptor-
            // valid, although temporalNodeCount=0 prevents any access.
            dev.setComputeBuffer(2,slot.counters);
            dev.setComputeBuffer(3,slot.counters);
        }
        dev.setComputeUniforms(&safety,sizeof(safety));
        const bool safe=trackedDispatch(std::max(
            safety.capacity,safety.temporalNodeCount),temporalStats_.safetyDispatches);
        dev.endCompute();
        if(!safe)return false;
    }
    GpuSelectionSubmission ready{};
    ready.ranges = slot.ranges;
    ready.counters = slot.counters;
    if(indirectVk&&(!filtered||batchProduction))ready.indirect=slot.indirect;
    ready.spatialPrefilterApplied=filtered;
    ready.spatialMaintenance=spatialMaintenance;
    ready.capacity = config.maxOutputClusters;
    ready.submittedInstances = uint32_t(instances.size());
    ready.frameSerial = frameSerial;
    ready.submission = submission;
    if(temporal){
        // Commit the next GPU mask only after reset, selection and GPU
        // validity rollback have all been encoded successfully.
        auto it=temporal_.find(temporalKey);
        if(it==temporal_.end())return false;
        auto& record=it->second;
        const size_t stateSlot=size_t(frameSerial%kFramesInFlight);
        record.frame[stateSlot]=frameSerial;
        record.lastFrame=frameSerial;
        record.width=uint32_t(config.width);
        record.height=uint32_t(config.height);
        record.clipDepthZeroToOne=config.clipDepthZeroToOne;
        record.fraction=config.hysteresisFraction;
        ready.temporalApplied=true;
        ready.temporalState=nextTemporal;
        ++temporalStats_.submitted;
        if(!warmTemporal)++temporalStats_.coldStarts;
    }
    if(checkedCaster){
        if(!dev.gpuHealthy())return false;
        if(slot.casterFence!=dev.gpuSubmissionFence())return false;
        slot.casterCapacity=config.maxOutputClusters;
        ready.casterOffsets=slot.casterOffsets;
    }else if(filtered){
        if(!dev.gpuHealthy()||slot.spatialFence!=dev.gpuSubmissionFence())return false;
    }else ++cursors_[index];
    if(!vulkan&&verifiedMask&&instances.size()==1&&!temporal&&
       instances[0].enabled==1&&instances[0].instanceToken&&!instances[0].reserved&&
       config.maxOutputClusters<=256){
        slot.verifiedMetalSelection=true;slot.verifiedMetalCapacity=config.maxOutputClusters;
        slot.verifiedMetalRoute=spatialMaintenance;slot.batchMetadata=gpuMetadataV2;
        slot.batchInstance=instances[0];slot.batchView=config;
    }
    if(batchProduction){
        slot.batchProduction=true;slot.batchMetadata=gpuMetadataV2;
        slot.batchInstance=instances[0];slot.batchView=config;
    }
    if(verifiedMask&&indirectVk&&instances.size()==1){
        slot.verifiedIndirectCapacity=config.maxOutputClusters;
        slot.verifiedIndirectRoute=spatialMaintenance;
    }
    if(indirectVk&&!filtered&&config.maxRasterIndexCount){
        slot.rasterDevice=&dev;slot.rasterMetadata=gpuMetadataV2;
        slot.rasterBound=config.maxRasterIndexCount;slot.rasterCapacity=config.maxOutputClusters;
        slot.rasterPrimitive=instances[0].primitiveIndex;slot.rasterToken=instances[0].instanceToken;
        slot.rasterFallbackFirst=config.gpuFallbackFirstIndex;slot.rasterFallbackCount=config.gpuFallbackIndexCount;
        slot.rasterBaseVertex=config.gpuFallbackBaseVertex;
    }
    ++temporalStats_.successfulDispatches;
    temporalStats_.peakSubmissionsPerFrameSlot=std::max(
        temporalStats_.peakSubmissionsPerFrameSlot,cursors_[index]);
    out = ready;
    return true;
}

bool GpuClusterCulling::ownsVerifiedMetalSelection(const gfx::Device& dev,
        const GpuSelectionSubmission& s,gfx::BufferHandle metadata,
        const GpuSceneInstance& instance,const GpuPassConfig& pass)const{
    const auto frame=dev.frameSerial(),fence=dev.gpuSubmissionFence();
    if(dev.info().backend!=gfx::Backend::Metal||!dev.gpuHealthy()||
       !frame||!fence||!s.valid()||s.frameSerial!=frame||
       !s.spatialPrefilterApplied||s.indirect.valid()||s.temporalApplied||
       s.temporalState.valid()||s.casterOffsets.valid()||s.submittedInstances!=1||
       s.capacity>256||s.spatialMaintenance==spatial::MortonSnapshotRoute::Refused||
       !metadata.valid())return false;
    const auto index=frame%kFramesInFlight;
    if(epochs_[index]!=frame||s.submission>=cursors_[index]||
       s.submission>=slots_[index].size())return false;
    const auto& slot=slots_[index][s.submission];const auto& a=slot.batchInstance;
    return slot.verifiedMetalSelection&&slot.spatialDevice==&dev&&slot.spatialFence==fence&&
        slot.verifiedMetalCapacity==s.capacity&&slot.verifiedMetalRoute==s.spatialMaintenance&&
        slot.batchMetadata==metadata&&slot.ranges==s.ranges&&slot.counters==s.counters&&
        a.instanceToken==instance.instanceToken&&a.primitiveIndex==instance.primitiveIndex&&
        a.enabled==instance.enabled&&a.reserved==instance.reserved&&
        std::memcmp(a.objectToWorld,instance.objectToWorld,sizeof(a.objectToWorld))==0&&
        sameSpatialParityPass(slot.batchView,pass);
}

bool GpuClusterCulling::ownsSpatialBatchIndirect(const gfx::Device& dev,gfx::BufferHandle commands,
        gfx::BufferHandle metadata,uint32_t capacity,uint32_t primitive,uint32_t token,
        uint32_t fallbackFirst,uint32_t fallbackCount,int32_t baseVertex,
        const mat4& world,const mat4& projection,int width,int height)const noexcept{
    const auto frame=dev.frameSerial(),fence=dev.gpuSubmissionFence();
    if(!frame||!fence||!dev.gpuHealthy()||!commands.valid()||!metadata.valid()||
       dev.info().backend!=gfx::Backend::Vulkan||dev.info().executionKind!=gfx::GpuExecutionKind::Physical)
        return false;
    const auto index=frame%kFramesInFlight;
    if(epochs_[index]!=frame)return false;
    for(size_t i=0;i<cursors_[index]&&i<slots_[index].size();++i){
        const auto& s=slots_[index][i];const auto& v=s.batchView;
        if(s.batchProduction&&s.spatialDevice==&dev&&s.spatialFence==fence&&
           s.indirect==commands&&s.batchMetadata==metadata&&v.maxOutputClusters==capacity&&
           s.batchInstance.primitiveIndex==primitive&&s.batchInstance.instanceToken==token&&
           v.gpuFallbackEnabled&&v.gpuFallbackFirstIndex==fallbackFirst&&
           v.gpuFallbackIndexCount==fallbackCount&&v.baseVertex==baseVertex&&
           v.gpuFallbackBaseVertex==baseVertex&&v.width==width&&v.height==height&&
           std::memcmp(s.batchInstance.objectToWorld,world.m,sizeof(world.m))==0&&
           std::memcmp(v.viewProjection.m,projection.m,sizeof(projection.m))==0)return true;
    }
    return false;
}

uint32_t GpuClusterCulling::boundedRasterIndices(const gfx::Device& dev,gfx::BufferHandle commands,
        gfx::BufferHandle metadata,uint32_t capacity,uint32_t primitive,uint32_t token,
        uint32_t fallbackFirst,uint32_t fallbackCount,int32_t baseVertex)const noexcept{
    const auto frame=dev.frameSerial();const auto index=frame%kFramesInFlight;
    if(!frame||!dev.gpuHealthy()||epochs_[index]!=frame||!commands.valid()||!metadata.valid()||
       dev.info().backend!=gfx::Backend::Vulkan)return 0;
    const auto& pool=slots_[index];
    for(size_t i=0;i<cursors_[index]&&i<pool.size();++i){
        const auto& slot=pool[i];
        if(slot.rasterBound&&slot.rasterDevice==&dev&&slot.indirect==commands&&
           slot.rasterMetadata==metadata&&slot.rasterCapacity==capacity&&
           slot.rasterPrimitive==primitive&&slot.rasterToken==token&&
           slot.rasterFallbackFirst==fallbackFirst&&slot.rasterFallbackCount==fallbackCount&&
           slot.rasterBaseVertex==baseVertex)return slot.rasterBound;
    }
    return 0;
}

void GpuClusterCulling::shutdown(gfx::Device& dev) {
    for (auto& frame : slots_) {
        for (auto& slot : frame) {
            if (slot.instances.valid()) dev.destroyBuffer(slot.instances);
            if (slot.ranges.valid()) dev.destroyBuffer(slot.ranges);
            if (slot.counters.valid()) dev.destroyBuffer(slot.counters);
            if (slot.casterOffsets.valid()) dev.destroyBuffer(slot.casterOffsets);
            if (slot.indirect.valid()) dev.destroyBuffer(slot.indirect);
        }
        frame.clear();
    }
    epochs_.fill(0);
    cursors_.fill(0);
    releaseTemporal(dev);
    if (pipeline_.valid()) dev.destroyCompute(pipeline_);
    if(casterVulkanPipeline_.valid())dev.destroyCompute(casterVulkanPipeline_);
    if(spatialPipeline_.valid())dev.destroyCompute(spatialPipeline_);
    if(spatialVerifiedPipeline_.valid())dev.destroyCompute(spatialVerifiedPipeline_);
    spatialPrefilter_.shutdown(dev);
    if (indirectClearPipeline_.valid())
        dev.destroyCompute(indirectClearPipeline_);
    if (indirectSafetyPipeline_.valid())
        dev.destroyCompute(indirectSafetyPipeline_);
    pipeline_ = {};casterVulkanPipeline_={};spatialPipeline_={};spatialVerifiedPipeline_={};
    indirectClearPipeline_ = {};
    indirectSafetyPipeline_ = {};
}
} // namespace aiverse::render::strata
