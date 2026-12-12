// SYNAPSE N4: NeuralPolicy system and SYNDS1 dataset. The per-element math runs in NeuralSession (CPU reference or
// GPU twin of NeuralOps.h); this file is scheduling, batching and file I/O, outside the GPU twin rule.
#include "engine/neural/NeuralPolicy.h"

#include "engine/neural/OnnxReader.h"
#include "engine/sim/Simulation.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>

namespace aiverse::neural {

// ---- dataset ---------------------------------------------------------------------------------------------------

static constexpr char kMagic[8] = {'S', 'Y', 'N', 'D', 'S', '1', 0, 0};

bool NeuralDataset::add(uint32_t tick, uint32_t entity, uint32_t episode, float reward, const std::vector<float>& obs,
                        const std::vector<float>& act) {
    if (obs.empty() || act.empty()) return false;
    if (rows_ == 0) { obs_ = uint32_t(obs.size()); act_ = uint32_t(act.size()); }
    if (obs.size() != obs_ || act.size() != act_) return false;
    data_.push_back(std::bit_cast<float>(tick));
    data_.push_back(std::bit_cast<float>(entity));
    data_.push_back(std::bit_cast<float>(episode));
    data_.push_back(reward);
    data_.insert(data_.end(), obs.begin(), obs.end());
    data_.insert(data_.end(), act.begin(), act.end());
    ++rows_;
    return true;
}

static void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}
static uint32_t getU32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

std::vector<uint8_t> NeuralDataset::bytes() const {
    std::vector<uint8_t> out(kMagic, kMagic + 8);
    putU32(out, obs_);
    putU32(out, act_);
    out.reserve(out.size() + data_.size() * 4);
    for (float f : data_) putU32(out, std::bit_cast<uint32_t>(f));
    return out;
}

bool NeuralDataset::save(const std::string& path, std::string& error) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) { error = "cannot write dataset file"; return false; }
    const std::vector<uint8_t> b = bytes();
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    if (!f) { error = "dataset write failed"; return false; }
    return true;
}

bool NeuralDataset::load(const std::vector<uint8_t>& b, NeuralDataset& out, std::string& error) {
    out.clear();
    if (b.size() < 16 || std::memcmp(b.data(), kMagic, 8) != 0) { error = "not a SYNDS1 dataset"; return false; }
    const uint32_t o = getU32(b.data() + 8), a = getU32(b.data() + 12);
    const size_t stride = 4 + size_t(o) + a, body = (b.size() - 16) / 4;
    if ((b.size() - 16) % 4 != 0 || (body != 0 && (o == 0 || a == 0)) || (body != 0 && body % stride != 0)) {
        error = "truncated SYNDS1 dataset";
        return false;
    }
    out.obs_ = body ? o : 0;
    out.act_ = body ? a : 0;
    out.data_.resize(body);
    for (size_t i = 0; i < body; ++i) out.data_[i] = std::bit_cast<float>(getU32(b.data() + 16 + 4 * i));
    out.rows_ = body ? body / stride : 0;
    return true;
}

uint32_t NeuralDataset::tick(size_t row) const { return std::bit_cast<uint32_t>(data_[row * stride()]); }
const float* NeuralDataset::observation(size_t row) const { return data_.data() + row * stride() + 4; }
const float* NeuralDataset::action(size_t row) const { return data_.data() + row * stride() + 4 + obs_; }

// ---- runtime ---------------------------------------------------------------------------------------------------

NeuralPolicyRuntime::Model* NeuralPolicyRuntime::model(const std::string& path) {
    auto it = models_.find(path);
    if (it != models_.end()) return it->second.ok ? &it->second : nullptr;
    Model& m = models_[path];
    std::string error;
    const std::string file = config_.resolve ? config_.resolve(path) : path;
    if (!loadOnnxFile(file, m.graph, error)) { errors_[path] = "load: " + error; return nullptr; }
    if (m.graph.inputs.size() != 1 || m.graph.outputs.empty()) {
        errors_[path] = "a policy model needs exactly one input and at least one output";
        return nullptr;
    }
    const Shape& in = m.graph.inputs[0].shape;
    if (in.empty() || in.back() <= 0) { errors_[path] = "input needs a known last (observation) dimension"; return nullptr; }
    m.obs = uint32_t(in.back());
    m.dynamicBatch = in.size() >= 2 && in[0] < 0;
    NeuralSession* s = session(path, m, 1);
    if (!s) return nullptr;
    const Shape* out = s->outputShape(m.graph.outputs[0].name);
    if (!out || out->empty()) { errors_[path] = "output has no shape"; return nullptr; }
    m.act = uint32_t(out->back());
    if (elementCount(*out) != m.act) { errors_[path] = "output must hold one action row per batch row"; return nullptr; }
    m.ok = true;
    return &m;
}

NeuralSession* NeuralPolicyRuntime::session(const std::string& path, Model& m, uint32_t batch) {
    auto it = m.sessions.find(batch);
    if (it != m.sessions.end()) return it->second.get();
    SessionOptions opt;
    opt.backend = config_.backend;
    opt.device = config_.device;
    opt.deterministic = config_.deterministic;
    if (m.dynamicBatch) {
        Shape in = m.graph.inputs[0].shape;
        in[0] = batch;
        opt.inputShapes.push_back({m.graph.inputs[0].name, in});
    }
    auto s = std::make_unique<NeuralSession>();
    std::string error;
    if (!s->create(m.graph, opt, error)) {
        errors_[path] = config_.deterministic
            ? error + " (deterministic mode runs only quantized models: tools/neural/train_policy.py --quantize)"
            : error;
        return nullptr;
    }
    return (m.sessions[batch] = std::move(s)).get();
}

bool NeuralPolicyRuntime::describe(const std::string& path, uint32_t& observation, uint32_t& action) {
    Model* m = model(path);
    observation = m ? m->obs : 0;
    action = m ? m->act : 0;
    return m != nullptr;
}

void NeuralPolicyRuntime::step(World& world, uint32_t tick) {
    struct Row { Entity e; NeuralPolicy* p; };
    std::map<std::string, std::vector<Row>> groups;
    world.each<NeuralPolicy>([&](Entity e, NeuralPolicy& p) {
        if (p.mode == PolicyMode::Infer && !p.model.empty() && p.due(tick)) groups[p.model].push_back({e, &p});
    });
    for (auto& [path, rows] : groups) {
        Model* m = model(path);
        if (!m) continue;
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.e.index < b.e.index; });
        const uint32_t cap = m->dynamicBatch ? std::max<uint32_t>(1, config_.maxBatch) : 1;
        for (size_t begin = 0; begin < rows.size(); begin += cap) {
            const uint32_t n = uint32_t(std::min<size_t>(cap, rows.size() - begin));
            uint32_t batch = 1;
            while (batch < n) batch <<= 1;
            if (!m->dynamicBatch) batch = 1;
            NeuralSession* s = session(path, *m, batch);
            if (!s) break;
            std::span<float> in = s->input(m->graph.inputs[0].name);
            std::fill(in.begin(), in.end(), 0.0f);
            for (uint32_t r = 0; r < n; ++r) {
                const std::vector<Real>& obs = rows[begin + r].p->observation;
                if (obs.size() != m->obs && !errors_.count(path))
                    errors_[path] = "observation size " + std::to_string(obs.size()) + " != model input " + std::to_string(m->obs);
                const size_t k = std::min<size_t>(obs.size(), m->obs);
                for (size_t i = 0; i < k; ++i) in[size_t(r) * m->obs + i] = policyFloat(obs[i]);
            }
            if (!s->run()) { errors_[path] = "run: " + s->lastError(); break; }
            std::span<const float> out = s->output(m->graph.outputs[0].name);
            for (uint32_t r = 0; r < n; ++r) {
                NeuralPolicy& p = *rows[begin + r].p;
                p.action.resize(m->act);
                int32_t best = -1;
                float bestValue = 0.0f;
                for (uint32_t i = 0; i < m->act; ++i) {
                    const float v = out[size_t(r) * m->act + i];
                    p.action[i] = policyReal(v);
                    if (best < 0 || v > bestValue) { best = int32_t(i); bestValue = v; }
                }
                p.choice = best;
            }
            ++stats_.runs;
            stats_.rows += n;
        }
    }
}

void NeuralPolicyRuntime::record(World& world, uint32_t tick) {
    if (!config_.recorder) return;
    std::vector<std::pair<Entity, NeuralPolicy*>> rows;
    world.each<NeuralPolicy>([&](Entity e, NeuralPolicy& p) {
        if (p.record && p.mode != PolicyMode::Off && p.due(tick) && !p.observation.empty() && !p.action.empty())
            rows.push_back({e, &p});
    });
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first.index < b.first.index; });
    std::vector<float> obs, act;
    for (auto& [e, p] : rows) {
        obs.clear();
        act.clear();
        for (Real v : p->observation) obs.push_back(policyFloat(v));
        for (Real v : p->action) act.push_back(policyFloat(v));
        if (config_.recorder->add(tick, e.index, p->episode, policyFloat(p->reward), obs, act)) ++stats_.recorded;
        else errors_["<recorder>"] = "rows of one dataset need the same observation and action sizes";
    }
}

std::shared_ptr<NeuralPolicyRuntime> installNeuralPolicy(Simulation& sim, NeuralPolicyConfig config) {
    auto runtime = std::make_shared<NeuralPolicyRuntime>(std::move(config));
    sim.registerPersistentComponent<NeuralPolicy>("neural.policy", 1);
    sim.addSystem("neural.policy", [runtime](Simulation& s) { runtime->step(s.world(), s.tick()); });
    if (runtime->config().recorder)
        sim.addSystem("neural.record", [runtime](Simulation& s) { runtime->record(s.world(), s.tick()); });
    return runtime;
}

} // namespace aiverse::neural
