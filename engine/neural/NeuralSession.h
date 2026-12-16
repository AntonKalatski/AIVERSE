// SYNAPSE (engine/neural): plan a model for fixed input shapes and run it.
//
//   neural::NeuralModel model;  neural::loadOnnxFile(path, model, error);
//   neural::NeuralSession s;    s.create(model, {}, error);
//   std::ranges::copy(obs, s.input("obs").begin());
//   s.run();
//   auto y = s.output("actions");
//
// Planning resolves every shape once (unknown input dimensions take SessionOptions::inputShapes or defaultDim),
// folds constant subgraphs (shape arithmetic, weight transposes, batch norm into scale / shift), fuses activations
// into the preceding MatMul / Conv and assigns every intermediate tensor a place in one activation arena with
// lifetime-based reuse. run() then performs no allocation.
//
// Backends: the CPU path runs NeuralOps.h; the GPU path (GpuNeural.h, stage N2) runs the same steps from one kernel
// body on Vulkan / OpenGL ES 3.1 / Metal and keeps every intermediate tensor on the GPU.
#pragma once
#include "NeuralModel.h"
#include "NeuralOps.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <memory>
#include <vector>

namespace aiverse::gfx { class Device; }
namespace aiverse::compute { class ComputeProfiler; }
namespace aiverse { class WorkerPool; }

namespace aiverse::neural {

class GpuNeuralRunner;

enum class Backend : uint8_t { Auto, Cpu, Gpu };

struct SessionOptions {
    Backend backend = Backend::Cpu;
    // Concrete shapes for graph inputs (replace unknown dimensions; must match known ones).
    std::vector<std::pair<std::string, Shape>> inputShapes;
    int64_t defaultDim = 1;   // value for unknown dimensions not given above (batch = 1)
    bool fuseActivations = true;
    // Deterministic numeric mode: only operators whose CPU and GPU results are bit-identical on every machine are
    // accepted (quantized QLinearMatMul / QLinearConv, Quantize / DequantizeLinear, data movement, max pooling,
    // comparisons, ReLU / Clip / ArgMax); any float arithmetic operator is refused with a list. Quantize a float policy
    // with tools/neural/train_policy.py --quantize (calibrated int8 QLinearConv layers).
    bool deterministic = false;
    // Seed of the random operators (RandomNormal / RandomUniform and their *Like forms): same seed, same numbers on
    // every run and backend (counter-based, per element). Mixed with the node's own "seed" attribute when it has one.
    uint32_t seed = 0;
    // Models whose shapes depend on data (NonZero, Range / Reshape / Expand / ConstantOfShape with run-time limits,
    // e.g. speech length from predicted durations): the session plans at the first run() for the actual inputs and
    // guards every data-dependent value it planned with; a run whose values differ is planned again. Up to `maxPlans`
    // plans are kept and tried before planning again.
    uint32_t maxPlans = 4;
    // Host worker pool for the CPU path (null = the calling thread only). Elements of one step are independent, so the
    // results are identical for any number of lanes.
    WorkerPool* workers = nullptr;
    // GPU device for Backend::Gpu / Auto (a compute device, e.g. compute::ComputeRuntime::device()). The session opens
    // its own frame on it in run(); use encodeGpu() to record into a frame the caller already opened.
    gfx::Device* device = nullptr;
    // Compute Profiler of the host (null = off): every run of consecutive steps of one kernel family is counted as one
    // call of its catalog row (neural.gemm, neural.conv, ...) on the path that ran it, with input upload / output
    // read-back bytes. GPU runs add timestamp scopes while the profiler captures. Can be changed with setProfiler().
    compute::ComputeProfiler* profiler = nullptr;
};

struct PlanIo {
    std::string name;
    Shape shape;
    DType type = DType::Float;
    uint32_t slot = 0;   // offset in A, or kSlotConst | offset in W for a constant output
    uint32_t count() const { return uint32_t(elementCount(shape)); }
};

// A data-dependent value the plan was made for: before step `step` runs, A[slot, slot + values.size()) must hold
// `values` exactly (counts, lengths, shape tensors); otherwise the plan does not fit these inputs.
struct PlanGuard {
    uint32_t step = 0;
    uint32_t slot = 0;
    std::vector<float> values;
};

// A planned model: constants, steps and arena size. Independent of the backend.
struct NeuralPlan {
    std::vector<float> weights;        // W
    uint32_t arenaSize = 0;            // A, in floats
    std::vector<StepParams> steps;
    std::vector<PlanIo> inputs, outputs;
    std::vector<PlanGuard> guards;     // in step order; empty for a model with static shapes
    uint32_t foldedNodes = 0, fusedActivations = 0;
    uint64_t multiplyAdds = 0;         // rough cost estimate of one run
};

// Plans `model`. Returns false with a readable error (unsupported operators are listed together). A model whose
// shapes depend on data cannot be planned without input values: `dataDependent` (when given) is set and false returned.
bool planModel(const NeuralModel& model, const SessionOptions& options, NeuralPlan& out, std::string& error,
               bool* dataDependent = nullptr);
// Plans for these input values (one vector per model input, in model order), guarding the data-dependent values.
bool planModelFor(const NeuralModel& model, const SessionOptions& options, const std::vector<std::vector<float>>& inputs,
                  NeuralPlan& out, std::string& error);

class NeuralSession {
public:
    NeuralSession();
    ~NeuralSession();
    NeuralSession(const NeuralSession&) = delete;
    NeuralSession& operator=(const NeuralSession&) = delete;
    bool create(const NeuralModel& model, const SessionOptions& options, std::string& error);
    // Same, sharing the model instead of copying it when its shapes depend on data (the session keeps it to plan at
    // run()): several sessions of one large model (e.g. one per input length) hold a single copy.
    bool create(std::shared_ptr<const NeuralModel> model, const SessionOptions& options, std::string& error);
    bool valid() const { return valid_; }

    // Writable input tensor (float; integer inputs take their values as floats). Empty span for unknown names.
    std::span<float> input(std::string_view name);
    std::span<const float> output(std::string_view name) const;
    const Shape* inputShape(std::string_view name) const;
    const Shape* outputShape(std::string_view name) const;

    // Runs the model on the chosen backend (inputs written through input(), outputs read through output()).
    // GPU: uploads the inputs, opens one frame on the device, waits for it and reads the outputs back.
    bool run();
    // CPU reference run regardless of the backend.
    bool runCpu();
    // GPU only, inside a frame the caller opened: upload inputs and record every step. After the caller's frame
    // completed (waitForSubmittedGpuWork), fetchGpu() reads the outputs back.
    bool encodeGpu();
    bool fetchGpu();
    bool onGpu() const { return gpu_ != nullptr || (dynamic_ && device_ != nullptr && options_.backend != Backend::Cpu); }
    const std::string& lastError() const { return lastError_; }

    const NeuralPlan& plan() const { return plan_; }
    std::span<float> arena() { return arena_; }
    // Shapes depend on data: planned at run() for the actual inputs (see SessionOptions::maxPlans).
    bool dataDependent() const { return dynamic_; }
    uint32_t plansMade() const { return plansMade_; }   // data-dependent: plans made so far (cache misses)
    void setProfiler(compute::ComputeProfiler* profiler) { profiler_ = profiler; }
    compute::ComputeProfiler* profiler() const { return profiler_; }

    // Consecutive steps of one kernel family: [first, end) and its Compute Profiler catalog row.
    struct StepGroup {
        uint32_t first = 0, end = 0;
        int twin = -1;
    };
    const std::vector<StepGroup>& stepGroups() const { return groups_; }

private:
    NeuralPlan plan_;
    std::vector<float> arena_;
    bool valid_ = false;
    gfx::Device* device_ = nullptr;
    std::unique_ptr<GpuNeuralRunner> gpu_;
    std::vector<float> readback_;
    std::string lastError_;
    compute::ComputeProfiler* profiler_ = nullptr;
    std::vector<StepGroup> groups_;

    // Data-dependent models: staged inputs, the model and options to plan again, previous plans (most recent first).
    struct Planned {
        NeuralPlan plan;
        std::vector<float> arena;
        std::unique_ptr<GpuNeuralRunner> gpu;
        std::vector<StepGroup> groups;
    };
    bool dynamic_ = false;
    uint32_t plansMade_ = 0;
    std::shared_ptr<const NeuralModel> model_;
    SessionOptions options_;
    std::vector<PlanIo> stageIo_;
    std::vector<std::vector<float>> stage_;
    std::vector<Planned> cache_;
    bool adopt(NeuralPlan&& plan, std::string& error);
    bool createShared(const NeuralModel& model, std::shared_ptr<const NeuralModel> shared, const SessionOptions& options,
                      std::string& error);
    void swapCurrent(Planned& p);
    int execute();   // 1 done, 0 a guard did not hold, -1 error
    bool runDynamic();
};

}  // namespace aiverse::neural
