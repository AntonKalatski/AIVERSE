// RtDeform: GPU pose buffers for deforming geometry in the ray tracing scene (RtScene).
//
// The raster path deforms in the vertex shader (SKINNED / BAKED / MORPH permutations of
// ModelShaders.h); a BLAS needs the deformed positions in a buffer. RtDeform owns one pose buffer
// per deforming object (full 60-byte ModelVertex stream, model-relative vertex indices, exactly the
// layout of Model::vb) and fills it with a compute pass that reproduces the vertex-shader
// deformation: morph targets (deltas in Model::morphTex), then linear blend skinning from a joint
// palette (paletteMatrices, model space) or from baked clips (Model::baked.tex, rows A/B + mix).
// Compute vertex streams (ModelDraw::vertexOverride, VIVID) are copied (mode Copy) so the BLAS and
// the hit-shading vertices are the same pose even when the stream advances between refits.
//
// Jobs are collected while Renderer3D::drawModel runs (only while the RT scene is on: zero cost
// otherwise) and dispatched lazily by RtScene's pose updater, i.e. only for objects selected for a
// BLAS build or refit this frame. Positions, normals and tangents are deformed; uv, colour, joints
// and weights are copied, so hit shading (normals / UV / tangents) matches the traced pose.
//
// Backends: Vulkan uses buffer device addresses for ordinary RT vertex buffers, or an explicit
// storage-bindable source without RT. Metal binds the source at [[buffer(2)]] on compute devices.
// No game / module checks.
#pragma once
#include "../gfx/Gfx.h"
#include "PrismaGpuRetirement.h"
#include <cstdint>
#include <string>
#include <span>
#include <unordered_map>
#include <vector>

namespace aiverse::render {

struct Model;

enum RtDeformMode : uint32_t {
    kRtDeformCopy = 0,
    kRtDeformSkin = 1u << 0,    // joint palette (3 vec4 rows per joint) in the params buffer
    kRtDeformBaked = 1u << 1,   // baked clip rows in Model::baked.tex, palette slot -> joint in params
    kRtDeformMorph = 1u << 2,   // sparse morph weights / channels in params, deltas in Model::morphTex
};

struct RtDeformJob {
    uint64_t poseKey = 0;               // pose buffer identity (one per drawn object)
    const Model* model = nullptr;
    gfx::BufferHandle source;           // Model::vb (or a compute vertex stream)
    uint64_t sourceOffset = 0;          // bytes of vertex 0 (GlobalGeometryPool base vertex)
    uint32_t bufferVertices = 0;        // pose buffer size in vertices (model-relative)
    uint32_t firstVertex = 0, vertexCount = 0;   // range written by this job
    uint32_t mode = kRtDeformCopy;
    uint32_t params = 0;                // first vec4 of the joint rows / baked palette in the frame params
    uint32_t morphParams = 0;           // first vec4 of 16 weight + 16 channel vec4s (kRtDeformMorph)
    // Baked clips.
    gfx::TextureHandle bakedTex;
    float bakedRowA = 0, bakedRowB = 0, bakedMix = 0;
    // Morphs (ModelShaders.h U4 semantics).
    gfx::TextureHandle morphTex;
    uint32_t morphActive = 0, morphTexel = 0, morphFirstVertex = 0, morphVertexCount = 0, morphTargets = 0, morphTexWidth = 0;
    bool sourceStorageBindable = false; // Vulkan storage path, no device address required
};

struct RtDeformStats {
    uint32_t jobs = 0, dispatches = 0, failed = 0;
    uint32_t buffers = 0;
    size_t bufferBytes = 0;
    uint64_t totalDispatches = 0;
};

// The checked visibility route is explicit and independent of hardware RT.
// It uses one reusable model-relative scratch pose and the same deformation
// kernel, with checked Metal/Vulkan bounds/status handling. Do not mix purposes.
enum class RtDeformPurpose : uint8_t { HardwareRt, CheckedVisibility };
inline constexpr uint32_t kRtDeformVisibilityMaxVertices=262144;

class RtDeform {
public:
    explicit RtDeform(RtDeformPurpose purpose=RtDeformPurpose::HardwareRt):purpose_(purpose){}
    RtDeform(const RtDeform&)=delete;
    RtDeform& operator=(const RtDeform&)=delete;
    ~RtDeform();
    // Frame: clear the jobs (Renderer3D::beginScene), then add while drawing.
    void beginFrame();
    // Appends the job's parameter vec4s (joint rows, palette, morph weights) and returns their offset.
    uint32_t addParams(const float* vec4s, uint32_t count);
    uint32_t addJob(const RtDeformJob& job);
    const RtDeformJob* job(uint32_t index) const { return index < jobs_.size() ? &jobs_[index] : nullptr; }
    // The pose buffer of a key, created / resized on demand (Storage: compute write, BLAS build
    // input and hit-shading device address on ray tracing devices). Charged to the device's
    // GpuAllocationBudget; invalid when refused.
    gfx::BufferHandle poseBuffer(gfx::Device& dev, uint64_t poseKey, uint32_t vertices);
    // The pose buffer if it already exists with that size (marks it used), else invalid.
    gfx::BufferHandle existingPose(uint64_t poseKey, uint32_t vertices);
    // Encodes the job (inside a frame, outside passes). False = unsupported / refused.
    bool dispatch(gfx::Device& dev, uint32_t jobIndex, bool checkedUpload = false);
    // Encode one checked primitive into the existing owner's single scratch
    // pose, then consume it immediately in the SAME ordered GPU submission
    // before another pose dispatch. Status is caller-owned, initialized once
    // for the whole candidate; invalid GPU input ORs its error bit.
    // Success means encoded, NOT complete or valid for shading.
    gfx::BufferHandle dispatchVisibilityPose(gfx::Device& dev,const RtDeformJob& job,
        std::span<const float> params,uint32_t paletteCount,gfx::BufferHandle status,
        gfx::BufferHandle excludedDestination={});
    RtDeformPurpose purpose()const noexcept{return purpose_;}
    // Checked-only resources may be released only after the actual GPU fence.
    bool visibilityReleaseReady(const gfx::Device& dev)const noexcept;
    bool visibilityCompatible(const gfx::Device& dev)const noexcept;
    // Include retired scratch capacities, which must not become live source aliases.
    bool visibilityUsesBuffer(gfx::BufferHandle h)const noexcept;
    // Drops pose buffers unused for `frames` frames (retired through the GPU fence).
    void collect(gfx::Device& dev, uint64_t frame, uint32_t frames);
    void releaseAll(gfx::Device& dev);
    bool supported(const gfx::Device& dev, bool storageSource = false) const;
    const RtDeformStats& stats() const { return stats_; }
    const std::string& lastError() const { return error_; }
    uint64_t frame() const { return frame_; }

private:
    struct Pose {
        gfx::BufferHandle buffer;
        uint32_t vertices = 0;
        size_t charged = 0;
        uint64_t lastUsed = 0;
    };
    bool ensurePipeline(gfx::Device& dev, bool storageSource=false);
    bool uploadParams(gfx::Device& dev, bool checkedUpload=false);
    bool encodeJob(gfx::Device& dev,const RtDeformJob& job,gfx::BufferHandle pose,
                   gfx::BufferHandle status={},uint32_t paletteCount=0);
    RtDeformPurpose purpose_=RtDeformPurpose::HardwareRt;
    gfx::Device* visibilityDevice_=nullptr; // borrowed; explicit idle release
    uint64_t visibilityFence_=0;
    static constexpr uint64_t kVisibilityScratchKey=1;
    void retire(gfx::Device& dev, Pose& p);
    std::vector<RtDeformJob> jobs_;
    std::vector<float> params_;
    bool paramsUploaded_ = false, paramsUploadChecked_ = false;
    std::unordered_map<uint64_t, Pose> poses_;
    PrismaGpuRetirementQueue<gfx::BufferHandle> retired_;
    gfx::ComputeHandle compute_, storageCompute_;
    gfx::BufferHandle paramsBuffer_;
    size_t paramsCapacity_ = 0;
    gfx::TextureHandle dummy_;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    bool pipelineFailed_ = false, storagePipelineFailed_ = false;
    uint64_t frame_ = 0;
    RtDeformStats stats_;
    std::string error_;
};

// Shader sources (exposed for the shader compile test).
const char* rtDeformKernelGlsl();
const char* rtDeformKernelMsl();
const char* rtDeformStorageKernelGlsl();
const char* rtDeformVisibilityKernelMsl();
const char* rtDeformVisibilityKernelGlsl();

} // namespace aiverse::render
