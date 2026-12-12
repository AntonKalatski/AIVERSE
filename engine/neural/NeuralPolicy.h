// SYNAPSE N4: trained policies as ECS state.
//
//   NeuralPolicy        component: observation in, action out, model by project-relative path.
//   installNeuralPolicy registers the component (persistent "neural.policy" v1) and adds the batched system
//                       "neural.policy" (plus "neural.record" when a recorder is given) at the current end of the
//                       system list: install it after the systems that write observations and before the systems
//                       that read actions.
//   NeuralDataset       rows (tick, entity, episode, reward, observation, action) in the SYNDS1 file format that
//                       tools/neural/train_policy.py reads.
//
// The component knows nothing about what an observation means: game code (or a library) fills `observation` and
// reads `action` / `choice`. Any genre uses the same pieces: bots trained on matches, steering, timing, animation
// selection.
//
// Numeric mode: in the deterministic mode the system runs models only through the integer path
// (SessionOptions::deterministic), so the action is the same on every machine; quantize a float policy with
// `tools/neural/train_policy.py --quantize`. A project that does not need cross-machine identity may set
// NeuralPolicyConfig::deterministic = false. Observation Real values are converted to float exactly (Real -> double
// -> float, IEEE rounding); actions come back through FloatReal::toFixed in the deterministic mode.
#pragma once
#include "engine/core/Archive.h"
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"
#include "engine/core/NumericMode.h"
#include "engine/neural/NeuralSession.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse {
class Simulation;
}

namespace aiverse::neural {

enum class PolicyMode : uint8_t {
    Infer = 0,     // the system writes action from the model
    Teacher = 1,   // game code writes action itself (scripted bot, player, replay); only recorded
    Off = 2,
};

struct NeuralPolicy {
    std::string model;               // project-relative .onnx path (resolved by NeuralPolicyConfig::resolve)
    std::vector<Real> observation;   // written by game systems before "neural.policy"
    std::vector<Real> action;        // written by "neural.policy" (Infer) or by game code (Teacher)
    int32_t choice = -1;             // index of the largest action value (discrete policies), -1 before the first run
    uint32_t period = 1;             // run every `period` ticks
    uint32_t phase = 0;              // runs when (tick + phase) % period == 0 (spread entities over ticks)
    PolicyMode mode = PolicyMode::Infer;
    bool record = false;             // include in the dataset recorder
    uint32_t episode = 0;            // dataset episode id (game code bumps it on reset)
    Real reward{};                   // reward since the last decision, written by game code (dataset only)

    bool due(uint32_t tick) const { return period <= 1 || (uint64_t(tick) + phase) % period == 0; }
};

inline void io(Archive& a, NeuralPolicy& p) {
    uint8_t mode = uint8_t(p.mode), record = p.record ? 1 : 0;
    a(p.model, p.observation, p.action, p.choice, p.period, p.phase, mode, record, p.episode, p.reward);
    if (!a.writing()) {
        p.mode = mode <= uint8_t(PolicyMode::Off) ? PolicyMode(mode) : PolicyMode::Off;
        p.record = record != 0;
    }
}

// Exact conversions between the simulation scalar and the float tensors of a model.
inline float policyFloat(Real v) { return float(v.toDouble()); }
inline Real policyReal(float f) {
#if AIVERSE_NUMERIC_FLOAT
    return Real::fromDouble(double(f));
#else
    return FloatReal::fromDouble(double(f)).toFixed();
#endif
}

// ---- dataset ---------------------------------------------------------------------------------------------------

// SYNDS1 file: 8-byte magic "SYNDS1\0\0", uint32 observation size, uint32 action size, then rows of
// uint32 tick, uint32 entity index, uint32 episode, float32 reward, float32 observation[], float32 action[]
// (little endian). numpy: np.dtype([("tick","<u4"),("entity","<u4"),("episode","<u4"),("reward","<f4"),
// ("obs","<f4",(O,)),("act","<f4",(A,))]) after the 16-byte header.
class NeuralDataset {
public:
    // First row fixes the sizes; a row with other sizes is refused (false).
    bool add(uint32_t tick, uint32_t entity, uint32_t episode, float reward, const std::vector<float>& obs,
             const std::vector<float>& act);
    size_t rows() const { return rows_; }
    uint32_t observationSize() const { return obs_; }
    uint32_t actionSize() const { return act_; }
    std::vector<uint8_t> bytes() const;
    bool save(const std::string& path, std::string& error) const;
    static bool load(const std::vector<uint8_t>& bytes, NeuralDataset& out, std::string& error);
    // Row access (tests, tools).
    uint32_t tick(size_t row) const;
    const float* observation(size_t row) const;
    const float* action(size_t row) const;
    void clear() { data_.clear(); rows_ = 0; obs_ = act_ = 0; }

private:
    std::vector<float> data_;   // per row: tick, entity, episode as bit-cast floats, reward, obs, act
    size_t rows_ = 0;
    uint32_t obs_ = 0, act_ = 0;
    size_t stride() const { return 4 + obs_ + act_; }
};

// ---- runtime ---------------------------------------------------------------------------------------------------

struct NeuralPolicyConfig {
    bool deterministic = kDeterministicSimulation;   // integer path only (bit-identical actions on every machine)
    Backend backend = Backend::Cpu;                   // Gpu / Auto need `device` (float mode, large batches)
    gfx::Device* device = nullptr;
    uint32_t maxBatch = 64;                           // rows per model run (models with a dynamic batch dimension)
    // Model path -> file path (project root etc.); identity when empty.
    std::function<std::string(const std::string&)> resolve;
    std::shared_ptr<NeuralDataset> recorder;          // adds "neural.record" when set
};

struct NeuralPolicyStats {
    uint64_t runs = 0;    // model executions
    uint64_t rows = 0;    // entity decisions
    uint64_t recorded = 0;
};

// Derived, non-authoritative cache of loaded models and sessions shared by the system of one Simulation. Not saved:
// sessions are rebuilt from the component's model path after a load.
class NeuralPolicyRuntime {
public:
    explicit NeuralPolicyRuntime(NeuralPolicyConfig config) : config_(std::move(config)) {}
    // One tick: every due Infer policy, grouped by model, in entity index order.
    void step(World& world, uint32_t tick);
    void record(World& world, uint32_t tick);
    // Model problems (load, refused operators, size mismatch), one line per model.
    const std::map<std::string, std::string>& errors() const { return errors_; }
    const NeuralPolicyStats& stats() const { return stats_; }
    const NeuralPolicyConfig& config() const { return config_; }
    // Observation / action sizes of a model (0 when it cannot be used).
    bool describe(const std::string& model, uint32_t& observation, uint32_t& action);

private:
    struct Model {
        NeuralModel graph;
        bool ok = false, dynamicBatch = false;
        uint32_t obs = 0, act = 0;
        std::map<uint32_t, std::unique_ptr<NeuralSession>> sessions;   // by batch size
    };
    Model* model(const std::string& path);
    NeuralSession* session(const std::string& path, Model& m, uint32_t batch);
    NeuralPolicyConfig config_;
    std::map<std::string, Model> models_;
    std::map<std::string, std::string> errors_;
    NeuralPolicyStats stats_;
};

// Registers "neural.policy" (persistent v1), adds the systems, returns the runtime (owned by the systems too).
std::shared_ptr<NeuralPolicyRuntime> installNeuralPolicy(Simulation& sim, NeuralPolicyConfig config = {});

} // namespace aiverse::neural
