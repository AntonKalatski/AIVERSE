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
    // GPU device for Backend::Gpu / Auto (a compute device, e.g. compute::ComputeRuntime::device()). The session opens
    // its own frame on it in run(); use encodeGpu() to record into a frame the caller already opened.
    gfx::Device* device = nullptr;
};

struct PlanIo {
    std::string name;
    Shape shape;
    DType type = DType::Float;
    uint32_t slot = 0;   // offset in A, or kSlotConst | offset in W for a constant output
    uint32_t count() const { return uint32_t(elementCount(shape)); }
};

// A planned model: constants, steps and arena size. Independent of the backend.
struct NeuralPlan {
    std::vector<float> weights;        // W
    uint32_t arenaSize = 0;            // A, in floats
    std::vector<StepParams> steps;
    std::vector<PlanIo> inputs, outputs;
    uint32_t foldedNodes = 0, fusedActivations = 0;
    uint64_t multiplyAdds = 0;         // rough cost estimate of one run
};

// Plans `model`. Returns false with a readable error (unsupported operators are listed together).
bool planModel(const NeuralModel& model, const SessionOptions& options, NeuralPlan& out, std::string& error);

class NeuralSession {
public:
    NeuralSession();
    ~NeuralSession();
    NeuralSession(const NeuralSession&) = delete;
    NeuralSession& operator=(const NeuralSession&) = delete;
    bool create(const NeuralModel& model, const SessionOptions& options, std::string& error);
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
    bool onGpu() const { return gpu_ != nullptr; }
    const std::string& lastError() const { return lastError_; }

    const NeuralPlan& plan() const { return plan_; }
    std::span<float> arena() { return arena_; }

private:
    NeuralPlan plan_;
    std::vector<float> arena_;
    bool valid_ = false;
    gfx::Device* device_ = nullptr;
    std::unique_ptr<GpuNeuralRunner> gpu_;
    std::vector<float> readback_;
    std::string lastError_;
};

}  // namespace aiverse::neural
