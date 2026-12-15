// SYNAPSE planner and CPU session, see NeuralSession.h.
// Outside the GPU twin rule: planning (shape inference, constant folding, arena layout) is control code that runs once per
// model; the kernels it schedules are in NeuralOps.h with their GPU twins in GpuNeural.h.
#include "NeuralSession.h"
#include "GpuNeural.h"
#include "engine/compute/ComputeProfile.h"
#include "engine/core/WorkerPool.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstring>
#include <optional>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace aiverse::neural {
namespace {

struct PlanError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// A shape depends on run-time data and no input values were given to plan with.
struct NeedsData : PlanError {
    using PlanError::PlanError;
};

[[noreturn]] void fail(const std::string& s) { throw PlanError(s); }

// CPU execution of one step: convolutions and matrix products one output row at a time (bit-identical to the per-element reference),
// large steps split over the host's worker pool (elements are independent).
void runStepCpu(const StepParams& p, const StepMemory<float>& m, WorkerPool* pool) {
    const Kernel k = Kernel(p.kernel);
    const bool parallel = pool && pool->lanes() > 1;
    if (k == Kernel::Conv && p.i[10] == 1) {   // stride 1 along W: register-blocked, four output channels per task
        const uint32_t N = uint32_t(p.i[0]), M = uint32_t(p.i[4]), OH = uint32_t(p.i[5]), G = uint32_t(p.i[15]);
        const uint32_t Mg = M / G, blocks = (Mg + 3) / 4, tasks = N * OH * G * blocks;
        auto body = [&](size_t b, size_t e) {
            for (size_t t = b; t < e; ++t) {
                const uint32_t blk = uint32_t(t % blocks), g = uint32_t(t / blocks % G), oh = uint32_t(t / (blocks * G) % OH);
                const uint32_t n = uint32_t(t / (blocks * G * OH));
                const uint32_t mo0 = g * Mg + blk * 4;
                const uint32_t mc = std::min<uint32_t>(4, g * Mg + Mg - mo0);
                convRowBlock(p, m, n, oh, mo0, mc);
            }
        };
        if (parallel && p.count >= 4096 && tasks > 1) pool->parallelForRanges(tasks, std::max<size_t>(1, tasks / (pool->lanes() * 8)), body);
        else body(0, tasks);
        return;
    }
    if (k == Kernel::Conv || k == Kernel::ConvTranspose) {
        const uint32_t ow = uint32_t(std::max(1, p.i[6])), rows = p.count / ow;
        auto body = [&](size_t b, size_t e) {
            std::vector<float> acc(ow);
            for (size_t r = b; r < e; ++r) convRow(p, m, uint32_t(r), acc.data(), k == Kernel::ConvTranspose);
        };
        if (parallel && p.count >= 4096 && rows > 1) pool->parallelForRanges(rows, std::max<size_t>(1, rows / (pool->lanes() * 4)), body);
        else body(0, rows);
        return;
    }
    if (k == Kernel::Pointwise && p.i[1] > 0 && p.i[8 + p.i[1] - 1] >= 8) {
        const uint32_t len = uint32_t(p.i[8 + p.i[1] - 1]), runs = p.count / len;
        auto body = [&](size_t b, size_t e) {
            for (size_t r = b; r < e; ++r) pointwiseRun(p, m, uint32_t(r) * len, len);
        };
        if (parallel && p.count >= 16384 && runs > 1) pool->parallelForRanges(runs, std::max<size_t>(1, runs / (pool->lanes() * 4)), body);
        else body(0, runs);
        return;
    }
    if (k == Kernel::MatMul && p.i[1] >= 8) {
        const uint32_t n = uint32_t(p.i[1]), rows = p.count / n;
        auto body = [&](size_t b, size_t e) {
            std::vector<float> acc(n);
            for (size_t r = b; r < e; ++r) matMulRow(p, m, uint32_t(r), acc.data());
        };
        if (parallel && p.count >= 4096 && rows > 1) pool->parallelForRanges(rows, std::max<size_t>(1, rows / (pool->lanes() * 4)), body);
        else body(0, rows);
        return;
    }
    if (parallel && p.count >= 16384) {
        pool->parallelForRanges(p.count, std::max<size_t>(1024, p.count / (pool->lanes() * 4)), [&](size_t b, size_t e) {
            for (size_t i = b; i < e; ++i) runElement(p, m, uint32_t(i));
        });
        return;
    }
    runStep(p, m);
}

int64_t normAxis(int64_t a, size_t rank) {
    const int64_t r = int64_t(rank);
    if (a < 0) a += r;
    if (a < 0 || a > r) fail("axis out of range");
    return a;
}

std::vector<int64_t> contiguousStrides(const Shape& s) {
    std::vector<int64_t> st(s.size());
    int64_t k = 1;
    for (size_t d = s.size(); d-- > 0;) { st[d] = k; k *= s[d]; }
    return st;
}

Shape broadcastShapes(const Shape& a, const Shape& b) {
    const size_t r = std::max(a.size(), b.size());
    Shape out(r);
    for (size_t i = 0; i < r; ++i) {
        const int64_t da = i < r - a.size() ? 1 : a[i - (r - a.size())];
        const int64_t db = i < r - b.size() ? 1 : b[i - (r - b.size())];
        if (da != db && da != 1 && db != 1) fail("shapes cannot broadcast");
        out[i] = da == 1 ? db : da;
    }
    return out;
}

// Strides to read `in` while iterating `out` (right-aligned broadcast, 0 for broadcast dimensions).
std::vector<int64_t> broadcastStrides(const Shape& in, const Shape& out) {
    std::vector<int64_t> st(out.size(), 0);
    const auto cs = contiguousStrides(in);
    const size_t off = out.size() - in.size();
    for (size_t i = 0; i < in.size(); ++i) st[off + i] = in[i] == 1 ? 0 : cs[i];
    return st;
}

std::string shapeText(const Shape& s) {
    std::string t = "[";
    for (size_t i = 0; i < s.size(); ++i) t += (i ? "," : "") + std::to_string(s[i]);
    return t + "]";
}

struct SlotRef {
    enum Kind : uint8_t { None, Const, Buffer, Fold } kind = None;
    uint32_t id = 0;       // weights offset (Const), buffer id (Buffer), fold arena offset (Fold)
    uint32_t offset = 0;   // extra offset inside a buffer
    SlotRef at(uint32_t extra) const { SlotRef r = *this; r.offset += extra; return r; }
};

struct Value {
    Shape shape;
    bool isInt = false;
    bool isConst = false;
    const TensorData* init = nullptr;   // constant from the model
    std::vector<double> data;           // folded constant
    int64_t weightOffset = -1;          // materialized constant in W
    int buffer = -1;                    // runtime tensor
    uint32_t bufferOffset = 0;          // offset inside the buffer (aliases of a slice are not used; always 0)
    int64_t count() const { return elementCount(shape); }
    double at(size_t i) const { return init ? init->at(i) : data[i]; }
    bool bitsInt = false;               // data are int32 values stored bit for bit in W (multipliers, int32 bias)
    bool qUnsigned = false;             // quantized tensor holds uint8 values
};

struct Buffer {
    uint32_t size = 0;
    int first = INT_MAX, last = -2;
    bool pinnedStart = false, pinnedEnd = false;
    uint32_t offset = 0;
};

class Planner {
public:
    Planner(const NeuralModel& m, const SessionOptions& o, NeuralPlan& p, const std::vector<std::vector<float>>* probe = nullptr)
        : m_(m), opt_(o), plan_(p) { probe_ = probe; }

    void run() {
        for (const TensorData& t : m_.initializers) {
            Value v;
            v.shape = t.shape;
            v.isInt = t.isInt();
            v.isConst = true;
            v.init = &t;
            values_[t.name] = std::move(v);
        }
        for (const ValueInfo& vi : m_.inputs) {
            Shape s = vi.shape;
            for (const auto& [name, given] : opt_.inputShapes)
                if (name == vi.name) {
                    if (!s.empty() && given.size() != s.size())
                        fail("input '" + vi.name + "' has rank " + std::to_string(s.size()) + ", given " + shapeText(given));
                    for (size_t i = 0; i < s.size(); ++i)
                        if (s[i] >= 0 && s[i] != given[i]) fail("input '" + vi.name + "' dimension " + std::to_string(i) + " is fixed to " + std::to_string(s[i]));
                    s = given;
                }
            for (int64_t& d : s)
                if (d < 0) d = opt_.defaultDim;
            Value v;
            v.shape = s;
            v.isInt = isIntegerType(vi.type);
            v.buffer = newBuffer(uint32_t(elementCount(s)));
            bufs_[size_t(v.buffer)].pinnedStart = true;
            bufs_[size_t(v.buffer)].pinnedEnd = true;   // inputs stay intact between runs
            values_[vi.name] = v;
            inputs_.push_back({vi.name, s, vi.type, 0});
            inputBuffers_.push_back(v.buffer);
        }
        // Unsupported operators are collected first so that one error lists all of them.
        std::vector<std::string> unsupported;
        for (const Node& n : m_.nodes)
            if (!supported(n.opType) && std::find(unsupported.begin(), unsupported.end(), n.opType) == unsupported.end())
                unsupported.push_back(n.opType);
        if (!unsupported.empty()) {
            std::string list;
            for (const std::string& s : unsupported) list += (list.empty() ? "" : ", ") + s;
            fail("unsupported operators: " + list);
        }
        if (opt_.deterministic) {
            std::vector<std::string> inexact;
            for (const Node& n : m_.nodes)
                if (!exact(n) && std::find(inexact.begin(), inexact.end(), n.opType) == inexact.end()) inexact.push_back(n.opType);
            if (!inexact.empty()) {
                std::string list;
                for (const std::string& s : inexact) list += (list.empty() ? "" : ", ") + s;
                fail("deterministic mode accepts only bit-exact operators; quantize the model (tools/neural/train_policy.py --quantize) or remove: " + list);
            }
        }
        consumers_.clear();
        for (const Node& n : m_.nodes)
            for (const std::string& s : n.inputs) ++consumers_[s];
        for (const ValueInfo& o : m_.outputs) ++consumers_[o.name];
        for (size_t k = 0; k < m_.nodes.size(); ++k) {
            const Node& n = m_.nodes[k];
            if (skipped(k)) continue;
            try {
                node(n, k);
            } catch (const NeedsData&) {
                throw;
            } catch (const PlanError& e) {
                fail(n.opType + " '" + (n.name.empty() ? (n.outputs.empty() ? std::string("?") : n.outputs[0]) : n.name) + "': " + e.what());
            }
        }
        for (const ValueInfo& o : m_.outputs) {
            auto it = values_.find(o.name);
            if (it == values_.end()) fail("graph output '" + o.name + "' is never produced");
            Value& v = it->second;
            PlanIo io{o.name, v.shape, v.isInt ? DType::Int64 : DType::Float, 0};
            if (v.isConst) io.slot = kSlotConst | materialize(v);
            else bufs_[size_t(v.buffer)].pinnedEnd = true;
            outputs_.push_back({io, v.isConst ? -1 : v.buffer});
        }
        allocate();
        for (size_t s = 0; s < plan_.steps.size(); ++s)
            for (int k = 0; k < 8; ++k) plan_.steps[s].slot[size_t(k)] = resolve(refs_[s][size_t(k)]);
        for (size_t i = 0; i < inputs_.size(); ++i) {
            inputs_[i].slot = bufs_[size_t(inputBuffers_[i])].offset;
            plan_.inputs.push_back(inputs_[i]);
        }
        for (auto& [io, b] : outputs_) {
            if (b >= 0) io.slot = bufs_[size_t(b)].offset;
            plan_.outputs.push_back(io);
        }
        for (const auto& g : guards_) plan_.guards.push_back({g.step, bufs_[size_t(g.buffer)].offset, g.values});
    }

private:
    // ---- data-dependent shapes ------------------------------------------------------------------------------------
    struct Guard {
        uint32_t step = 0;
        int buffer = -1;
        std::vector<float> values;
    };
    const std::vector<std::vector<float>>* probe_ = nullptr;
    std::vector<Guard> guards_;

    // Values of run-time tensor `name` for the probe inputs: the steps planned so far run on the CPU; the value is
    // guarded (checked before the next step at run time) and becomes a constant for the rest of the plan.
    std::vector<double> runtimeValues(const std::string& name) {
        Value& v = val(name);
        if (!probe_) throw NeedsData("'" + name + "' decides a shape at run time");
        if (v.buffer < 0) fail("internal: run-time value without storage");
        const int b = v.buffer;
        const uint32_t count = uint32_t(v.count()), off = v.bufferOffset;
        if (off) fail("internal: guarded value inside a buffer");
        // Guarded buffers live to the end, next to the outputs (the GPU reads them back with the outputs prefix).
        bufs_[size_t(b)].pinnedEnd = true;
        // Probe arena: every buffer gets its own place (no reuse), so each probe only runs the steps planned since
        // the previous one.
        for (size_t id = probeOff_.size(); id < bufs_.size(); ++id) {
            probeOff_.push_back(uint32_t(probeA_.size()));
            probeA_.resize(probeA_.size() + ((bufs_[id].size + 3u) & ~3u), 0.f);
        }
        if (!probeLoaded_) {
            for (size_t i = 0; i < inputs_.size() && i < probe_->size(); ++i) {
                const auto& src = (*probe_)[i];
                const size_t ib = size_t(inputBuffers_[i]);
                std::copy_n(src.begin(), std::min<size_t>(src.size(), bufs_[ib].size), probeA_.begin() + probeOff_[ib]);
            }
            probeLoaded_ = true;
        }
        const StepMemory<float> mem{plan_.weights.data(), probeA_.data()};
        for (; probeDone_ < plan_.steps.size(); ++probeDone_) {
            StepParams p = plan_.steps[probeDone_];
            for (int k = 0; k < 8; ++k) {
                const SlotRef& r = refs_[probeDone_][size_t(k)];
                p.slot[size_t(k)] = r.kind == SlotRef::Buffer ? probeOff_[r.id] + r.offset : resolve(r);
            }
            runStepCpu(p, mem, opt_.workers);
        }
        const uint32_t at = probeOff_[size_t(b)];
        std::vector<float> got(probeA_.begin() + at, probeA_.begin() + at + count);
        guards_.push_back({uint32_t(plan_.steps.size()), b, got});
        std::vector<double> data(got.begin(), got.end());
        v.isConst = true;
        v.data = data;
        v.buffer = -1;
        ++probes_;
        return data;
    }
    uint32_t probes_ = 0;
    std::vector<float> probeA_;
    std::vector<uint32_t> probeOff_;
    size_t probeDone_ = 0;
    bool probeLoaded_ = false;

    const NeuralModel& m_;
    const SessionOptions& opt_;
    NeuralPlan& plan_;
    std::unordered_map<std::string, Value> values_;
    std::unordered_map<std::string, int> consumers_;
    std::vector<Buffer> bufs_;
    std::vector<std::array<SlotRef, 8>> refs_;
    std::vector<PlanIo> inputs_;
    std::vector<int> inputBuffers_;
    std::vector<std::pair<PlanIo, int>> outputs_;
    // constant folding
    bool folding_ = false;
    std::vector<double> foldA_;

    // ---- operator table -----------------------------------------------------------------------------------------
    static bool supported(const std::string& op) {
        static const char* kOps[] = {
            "Add", "Sub", "Mul", "Div", "Pow", "Max", "Min", "Sum", "Mean", "PRelu", "Equal", "Less", "Greater",
            "LessOrEqual", "GreaterOrEqual", "And", "Or", "Mod", "Where", "Relu", "LeakyRelu", "Sigmoid", "Tanh", "Gelu",
            "Elu", "Selu", "HardSigmoid", "HardSwish", "Clip", "Sqrt", "Exp", "Log", "Neg", "Abs", "Reciprocal", "Erf",
            "Softplus", "Not", "Floor", "Ceil", "Round", "Sin", "Cos", "Atan", "Sign", "Mish", "Softsign", "Identity", "Dropout",
            "Cast", "CastLike", "BatchNormalization", "InstanceNormalization", "LayerNormalization", "Softmax", "LogSoftmax",
            "Gemm", "MatMul", "Conv", "ConvTranspose", "MaxPool", "AveragePool", "LpPool", "GlobalAveragePool",
            "GlobalMaxPool", "ReduceMean", "ReduceSum", "ReduceMax", "ReduceMin", "ReduceProd", "ReduceSumSquare",
            "ReduceL1", "ReduceL2", "ReduceLogSumExp", "ArgMax", "ArgMin", "Reshape", "Flatten", "Squeeze", "Unsqueeze",
            "Transpose", "Concat", "Split", "Slice", "Gather", "Expand", "Tile", "Pad", "Resize", "Upsample",
            "DepthToSpace", "SpaceToDepth", "Shape", "Size", "Constant", "ConstantOfShape", "Range", "LSTM", "GRU",
            "QuantizeLinear", "DequantizeLinear", "QLinearMatMul", "QLinearConv", "GatherElements", "GatherND", "ScatterND",
            "CumSum", "NonZero", "STFT", "RandomNormal", "RandomNormalLike", "RandomUniform", "RandomUniformLike"};
        for (const char* k : kOps)
            if (op == k) return true;
        return false;
    }

    // Operators whose results are bit-identical on every CPU and GPU (integer arithmetic, exact comparisons and data
    // movement). Constant-only nodes are folded at plan time on the planning machine and are allowed too.
    bool exact(const Node& n) const {
        static const char* kExact[] = {
            "QuantizeLinear", "DequantizeLinear", "QLinearMatMul", "QLinearConv", "Reshape", "Flatten", "Squeeze", "Unsqueeze",
            "Transpose", "Concat", "Split", "Slice", "Gather", "Expand", "Tile", "DepthToSpace", "SpaceToDepth", "Identity",
            "Dropout", "Cast", "ArgMax", "ArgMin", "Relu", "Clip", "Max", "Min", "Equal", "Less", "Greater", "LessOrEqual",
            "GreaterOrEqual", "And", "Or", "Not", "Where", "Neg", "Abs", "Sign", "Floor", "Ceil", "Round", "MaxPool",
            "GlobalMaxPool", "ReduceMax", "ReduceMin", "Pad", "Shape", "Size", "Constant", "ConstantOfShape", "Range",
            "GatherElements", "GatherND", "NonZero"};
        for (const char* k : kExact)
            if (n.opType == k) return true;
        if (n.opType == "ScatterND") {   // pure data movement unless it accumulates
            const std::string r = n.attrString("reduction", "none");
            return r == "none" || r == "max" || r == "min";
        }
        return false;
    }

    // ---- values / buffers -----------------------------------------------------------------------------------------
    int newBuffer(uint32_t size) {
        Buffer b;
        b.size = std::max<uint32_t>(size, 1);
        bufs_.push_back(b);
        return int(bufs_.size() - 1);
    }

    Value& val(const std::string& name) {
        auto it = values_.find(name);
        if (it == values_.end()) fail("input '" + name + "' is not defined before use");
        return it->second;
    }
    bool has(const Node& n, size_t k) const { return n.hasInput(k); }

    uint32_t materialize(Value& v) {
        if (v.weightOffset < 0) {
            while (plan_.weights.size() % 4) plan_.weights.push_back(0);   // 16-byte alignment
            v.weightOffset = int64_t(plan_.weights.size());
            const size_t n = size_t(v.count());
            if (v.init && !v.init->isInt()) plan_.weights.insert(plan_.weights.end(), v.init->floats.begin(), v.init->floats.end());
            else if (v.bitsInt) for (size_t i = 0; i < n; ++i) plan_.weights.push_back(fromBitsI(int32_t(std::llround(v.at(i)))));
            else for (size_t i = 0; i < n; ++i) plan_.weights.push_back(float(v.at(i)));
            if (n == 0) plan_.weights.push_back(0);
        }
        return uint32_t(v.weightOffset);
    }

    SlotRef in(const std::string& name) {
        Value& v = val(name);
        if (folding_) {
            if (!v.isConst) fail("internal: folding a runtime value");
            // An intermediate of this node (Cast to bool, Sum / Mean chains) is still in the fold arena.
            for (const auto& [pending, off] : pendingFold_)
                if (pending == name) return {SlotRef::Fold, off, 0};
            SlotRef r{SlotRef::Fold, uint32_t(foldA_.size()), 0};
            for (int64_t i = 0; i < v.count(); ++i) foldA_.push_back(v.at(size_t(i)));
            if (v.count() == 0) foldA_.push_back(0);
            return r;
        }
        if (v.isConst) return {SlotRef::Const, materialize(v), 0};
        return {SlotRef::Buffer, uint32_t(v.buffer), v.bufferOffset};
    }

    SlotRef scratch(uint32_t size) {
        if (folding_) {
            SlotRef r{SlotRef::Fold, uint32_t(foldA_.size()), 0};
            foldA_.resize(foldA_.size() + std::max<uint32_t>(size, 1), 0.0);
            return r;
        }
        return {SlotRef::Buffer, uint32_t(newBuffer(size)), 0};
    }

    // Defines output `name`; returns where to write it.
    SlotRef out(const std::string& name, const Shape& shape, bool isInt) {
        for (int64_t d : shape)
            if (d < 0) fail("negative dimension in " + shapeText(shape));
        const SlotRef r = scratch(uint32_t(elementCount(shape)));
        Value v;
        v.shape = shape;
        v.isInt = isInt;
        if (folding_) {
            v.isConst = true;
            pendingFold_.push_back({name, r.id});
        } else v.buffer = int(r.id);
        values_[name] = std::move(v);
        return r;
    }
    std::vector<std::pair<std::string, uint32_t>> pendingFold_;

    // Output that shares the input's storage with a new shape (Reshape, Flatten, Squeeze, Unsqueeze, Identity).
    void alias(const std::string& outName, const std::string& inName, const Shape& shape) {
        Value v = val(inName);
        if (v.count() != elementCount(shape)) fail("element count changes from " + shapeText(v.shape) + " to " + shapeText(shape));
        v.shape = shape;
        values_[outName] = std::move(v);
    }

    void constant(const std::string& name, const Shape& shape, std::vector<double> data, bool isInt) {
        Value v;
        v.shape = shape;
        v.isInt = isInt;
        v.isConst = true;
        v.data = std::move(data);
        values_[name] = std::move(v);
    }

    void emit(StepParams p, std::array<SlotRef, 8> r) {
        if (p.count == 0) return;
        if (folding_) {
            for (int k = 0; k < 8; ++k) p.slot[size_t(k)] = r[size_t(k)].kind == SlotRef::Fold ? r[size_t(k)].id + r[size_t(k)].offset : 0;
            runStep(p, StepMemory<double>{nullptr, foldA_.data()});
            return;
        }
        const int s = int(plan_.steps.size());
        for (const SlotRef& x : r)
            if (x.kind == SlotRef::Buffer) {
                Buffer& b = bufs_[x.id];
                b.first = std::min(b.first, s);
                b.last = std::max(b.last, s);
            }
        plan_.steps.push_back(p);
        refs_.push_back(r);
    }

    uint32_t resolve(const SlotRef& r) const {
        switch (r.kind) {
        case SlotRef::Const: return kSlotConst | (r.id + r.offset);
        case SlotRef::Buffer: return bufs_[r.id].offset + r.offset;
        default: return 0;
        }
    }

    void allocate() {
        const int end = int(plan_.steps.size());
        std::vector<int> order;
        for (size_t i = 0; i < bufs_.size(); ++i) {
            Buffer& b = bufs_[i];
            if (b.pinnedStart) b.first = -1;
            if (b.pinnedEnd) b.last = end;
            if (b.first == INT_MAX) { b.first = -1; b.last = b.pinnedEnd ? end : -1; }   // never used by a step
            if (b.last < b.first) b.last = b.first;
            order.push_back(int(i));
        }
        // Graph outputs first (lowest offsets, so a GPU read-back of the arena prefix covers them), then by size.
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            const Buffer &x = bufs_[size_t(a)], &y = bufs_[size_t(b)];
            const bool ox = x.pinnedEnd && !x.pinnedStart, oy = y.pinnedEnd && !y.pinnedStart;
            if (ox != oy) return ox;
            return x.size > y.size;
        });
        std::vector<int> placed;
        uint32_t top = 0;
        for (int id : order) {
            Buffer& b = bufs_[size_t(id)];
            const uint32_t need = (b.size + 3u) & ~3u;
            std::vector<std::pair<uint32_t, uint32_t>> busy;
            for (int q : placed) {
                const Buffer& o = bufs_[size_t(q)];
                if (o.first <= b.last && b.first <= o.last) busy.push_back({o.offset, o.offset + ((o.size + 3u) & ~3u)});
            }
            std::sort(busy.begin(), busy.end());
            uint32_t at = 0;
            for (const auto& [s, e] : busy) {
                if (at + need <= s) break;
                at = std::max(at, e);
            }
            b.offset = at;
            top = std::max(top, at + need);
            placed.push_back(id);
        }
        plan_.arenaSize = std::max<uint32_t>(top, 4);
    }

    // ---- node dispatch ------------------------------------------------------------------------------------------
    void node(const Node& n, size_t index) {
        const std::string& op = n.opType;
        // Pure shape / constant operators.
        if (op == "Constant") return opConstant(n);
        if (op == "Shape") {
            const Value& v = val(n.inputs[0]);
            int64_t r = int64_t(v.shape.size());
            int64_t s = n.attrInt("start", 0), e = n.attrInt("end", r);
            if (s < 0) s += r;
            if (e < 0) e += r;
            s = std::clamp<int64_t>(s, 0, r);
            e = std::clamp<int64_t>(e, s, r);
            std::vector<double> d;
            for (int64_t i = s; i < e; ++i) d.push_back(double(v.shape[size_t(i)]));
            return constant(n.outputs[0], {e - s}, std::move(d), true);
        }
        if (op == "Size") return constant(n.outputs[0], {}, {double(val(n.inputs[0]).count())}, true);
        bool allConst = true;
        for (size_t k = 0; k < n.inputs.size(); ++k)
            if (has(n, k) && !val(n.inputs[k]).isConst) allConst = false;
        folding_ = allConst;
        foldA_.clear();
        pendingFold_.clear();
        dispatch(n, index);
        if (folding_) {
            for (auto& [name, off] : pendingFold_) {
                Value& v = values_[name];
                v.data.assign(foldA_.begin() + off, foldA_.begin() + off + v.count());
            }
            ++plan_.foldedNodes;
        }
        folding_ = false;
        foldA_.clear();
        pendingFold_.clear();
    }

    void dispatch(const Node& n, size_t index) {
        const std::string& op = n.opType;
        // binary / variadic pointwise
        static const std::map<std::string, PwOp> kBinary = {
            {"Add", PwOp::Add}, {"Sub", PwOp::Sub}, {"Mul", PwOp::Mul}, {"Div", PwOp::Div}, {"Pow", PwOp::Pow},
            {"Max", PwOp::Max}, {"Min", PwOp::Min}, {"Sum", PwOp::Add}, {"PRelu", PwOp::PRelu}, {"Equal", PwOp::Equal},
            {"Less", PwOp::Less}, {"Greater", PwOp::Greater}, {"LessOrEqual", PwOp::LessOrEqual},
            {"GreaterOrEqual", PwOp::GreaterOrEqual}, {"And", PwOp::And}, {"Or", PwOp::Or}, {"Mod", PwOp::Mod}};
        static const std::map<std::string, PwOp> kUnary = {
            {"Relu", PwOp::Relu}, {"Sigmoid", PwOp::Sigmoid}, {"Tanh", PwOp::Tanh}, {"HardSwish", PwOp::HardSwish},
            {"Sqrt", PwOp::Sqrt}, {"Exp", PwOp::Exp}, {"Log", PwOp::Log}, {"Neg", PwOp::Neg}, {"Abs", PwOp::Abs},
            {"Reciprocal", PwOp::Reciprocal}, {"Erf", PwOp::Erf}, {"Softplus", PwOp::Softplus}, {"Not", PwOp::Not},
            {"Floor", PwOp::Floor}, {"Ceil", PwOp::Ceil}, {"Round", PwOp::Round}, {"Sin", PwOp::Sin}, {"Cos", PwOp::Cos}, {"Atan", PwOp::Atan},
            {"Sign", PwOp::Sign}, {"Mish", PwOp::Mish}, {"Softsign", PwOp::Softsign}};
        if (auto it = kBinary.find(op); it != kBinary.end()) {
            std::vector<std::string> ins;
            for (size_t k = 0; k < n.inputs.size(); ++k)
                if (has(n, k)) ins.push_back(n.inputs[k]);
            if (ins.empty()) fail("no inputs");
            PwOp pw = it->second;
            const bool isInt = val(ins[0]).isInt;
            const bool cmp = pw == PwOp::Equal || pw == PwOp::Less || pw == PwOp::Greater || pw == PwOp::LessOrEqual ||
                             pw == PwOp::GreaterOrEqual || pw == PwOp::And || pw == PwOp::Or;
            if (pw == PwOp::Div && isInt && val(ins.size() > 1 ? ins[1] : ins[0]).isInt) pw = PwOp::DivInt;
            float alpha = 0;
            if (pw == PwOp::Mod) alpha = float(n.attrInt("fmod", 0));
            if (ins.size() == 1) return pointwise(PwOp::Identity, {ins[0]}, n.outputs[0], isInt);
            std::string acc = ins[0];
            for (size_t k = 1; k < ins.size(); ++k) {
                const std::string o = k + 1 == ins.size() ? n.outputs[0] : n.outputs[0] + "#acc" + std::to_string(k);
                pointwise(pw, {acc, ins[k]}, o, cmp || isInt, alpha);
                acc = o;
            }
            return;
        }
        if (op == "Mean") {
            std::vector<std::string> ins;
            for (size_t k = 0; k < n.inputs.size(); ++k)
                if (has(n, k)) ins.push_back(n.inputs[k]);
            std::string acc = ins[0];
            for (size_t k = 1; k < ins.size(); ++k) {
                const std::string o = n.outputs[0] + "#sum" + std::to_string(k);
                pointwise(PwOp::Add, {acc, ins[k]}, o, false);
                acc = o;
            }
            const std::string cn = n.outputs[0] + "#count";
            constant(cn, {}, {double(ins.size())}, false);
            return pointwise(PwOp::Div, {acc, cn}, n.outputs[0], false);
        }
        if (auto it = kUnary.find(op); it != kUnary.end()) {
            const bool isInt = op == "Not" || (val(n.inputs[0]).isInt && (op == "Neg" || op == "Abs" || op == "Sign"));
            return pointwise(it->second, {n.inputs[0]}, n.outputs[0], isInt);
        }
        if (op == "LeakyRelu") return pointwise(PwOp::LeakyRelu, {n.inputs[0]}, n.outputs[0], false, n.attrFloat("alpha", 0.01f));
        if (op == "Elu") return pointwise(PwOp::Elu, {n.inputs[0]}, n.outputs[0], false, n.attrFloat("alpha", 1.f));
        if (op == "Selu")
            return pointwise(PwOp::Selu, {n.inputs[0]}, n.outputs[0], false, n.attrFloat("alpha", 1.67326319217681884765625f),
                             n.attrFloat("gamma", 1.05070102214813232421875f));
        if (op == "HardSigmoid") return pointwise(PwOp::HardSigmoid, {n.inputs[0]}, n.outputs[0], false, n.attrFloat("alpha", 0.2f), n.attrFloat("beta", 0.5f));
        if (op == "Gelu") return pointwise(n.attrString("approximate", "none") == "tanh" ? PwOp::GeluTanh : PwOp::Gelu, {n.inputs[0]}, n.outputs[0], false);
        if (op == "Clip") return opClip(n);
        if (op == "Where") return pointwise(PwOp::Where, {n.inputs[0], n.inputs[1], n.inputs[2]}, n.outputs[0], val(n.inputs[1]).isInt);
        if (op == "Identity" || op == "Dropout") {
            if (op == "Dropout" && n.outputs.size() > 1 && !n.outputs[1].empty()) fail("Dropout mask output is not supported");
            return alias(n.outputs[0], n.inputs[0], val(n.inputs[0]).shape);
        }
        if (op == "Cast" || op == "CastLike") {
            const Value& x = val(n.inputs[0]);
            const bool toInt = op == "Cast" ? isIntegerType(DType(n.attrInt("to", 1))) : val(n.inputs[1]).isInt;
            if (toInt && !x.isInt) return pointwise(n.attrInt("to", 1) == int64_t(DType::Bool) ? PwOp::Not : PwOp::Trunc, {n.inputs[0]}, n.outputs[0], true, 0, 0, n.attrInt("to", 1) == int64_t(DType::Bool));
            Value v = x;
            v.isInt = toInt;
            values_[n.outputs[0]] = v;
            return;
        }
        if (op == "BatchNormalization") return opBatchNorm(n);
        if (op == "InstanceNormalization") return opInstanceNorm(n);
        if (op == "LayerNormalization") return opLayerNorm(n);
        if (op == "Softmax" || op == "LogSoftmax") return opSoftmax(n, op == "LogSoftmax");
        if (op == "Gemm") return opGemm(n, index);
        if (op == "MatMul") return opMatMul(n, index);
        if (op == "Conv") return opConv(n, index, false);
        if (op == "ConvTranspose") return opConv(n, index, true);
        if (op == "MaxPool" || op == "AveragePool" || op == "LpPool") return opPool(n, false);
        if (op == "GlobalAveragePool" || op == "GlobalMaxPool") return opPool(n, true);
        if (op.rfind("Reduce", 0) == 0) return opReduce(n);
        if (op == "ArgMax" || op == "ArgMin") return opArg(n);
        if (op == "Reshape") return opReshape(n);
        if (op == "Flatten") {
            const Shape& s = val(n.inputs[0]).shape;
            const int64_t ax = normAxis(n.attrInt("axis", 1), s.size());
            return alias(n.outputs[0], n.inputs[0], {elementCount(std::span(s).first(size_t(ax))), elementCount(std::span(s).subspan(size_t(ax)))});
        }
        if (op == "Squeeze" || op == "Unsqueeze") return opSqueeze(n, op == "Unsqueeze");
        if (op == "Transpose") return opTranspose(n);
        if (op == "Concat") return opConcat(n);
        if (op == "Split") return opSplit(n);
        if (op == "Slice") return opSlice(n);
        if (op == "Gather") return opGather(n);
        if (op == "Expand") return opExpand(n);
        if (op == "Tile") return opTile(n);
        if (op == "Pad") return opPad(n);
        if (op == "Resize" || op == "Upsample") return opResize(n);
        if (op == "DepthToSpace" || op == "SpaceToDepth") return opDepthSpace(n, op == "DepthToSpace");
        if (op == "ConstantOfShape") return opConstantOfShape(n);
        if (op == "Range") return opRange(n);
        if (op == "LSTM" || op == "GRU") return opRecurrent(n, op == "GRU");
        if (op == "QuantizeLinear" || op == "DequantizeLinear") return opQuantize(n, op == "DequantizeLinear");
        if (op == "QLinearMatMul") return opQMatMul(n);
        if (op == "QLinearConv") return opQConv(n);
        if (op == "GatherElements") return opGatherElements(n);
        if (op == "GatherND") return opGatherND(n);
        if (op == "ScatterND") return opScatterND(n);
        if (op == "CumSum") return opCumSum(n);
        if (op == "STFT") return opStft(n, index);
        if (op == "NonZero") return opNonZero(n);
        if (op == "RandomNormal" || op == "RandomNormalLike" || op == "RandomUniform" || op == "RandomUniformLike") return opRandom(n, index);
        fail("operator not implemented");
    }

    // ---- helpers for constant inputs --------------------------------------------------------------------------
    std::vector<int64_t> constInts(const std::string& name) {
        const Value& v = val(name);
        if (!v.isConst) runtimeValues(name);
        if (v.init && v.init->isInt()) return v.init->ints;
        std::vector<int64_t> out(size_t(v.count()));
        for (size_t i = 0; i < out.size(); ++i) {   // folded values are doubles: INT64_MAX ("to the end") rounds above range
            const double d = v.at(i);
            out[i] = d >= 9.2e18 ? INT64_MAX : d <= -9.2e18 ? INT64_MIN : int64_t(std::llround(d));
        }
        return out;
    }
    std::vector<double> constValues(const std::string& name) {
        const Value& v = val(name);
        if (!v.isConst) runtimeValues(name);
        std::vector<double> out(size_t(v.count()));
        for (size_t i = 0; i < out.size(); ++i) out[i] = v.at(i);
        return out;
    }
    // Axes from attribute (older opsets) or optional input k (newer).
    std::vector<int64_t> axesOf(const Node& n, size_t k, const char* attr = "axes") {
        if (has(n, k)) return constInts(n.inputs[k]);
        return n.attrInts(attr);
    }

    static void checkRank(const Shape& s) {
        if (s.size() > size_t(kMaxRank)) fail("rank " + std::to_string(s.size()) + " is above " + std::to_string(kMaxRank));
    }

    // ---- kernels ------------------------------------------------------------------------------------------------
    void pointwise(PwOp op, std::vector<std::string> ins, const std::string& outName, bool outInt, float alpha = 0, float beta = 0,
                   bool notThenNot = false) {
        Shape os = val(ins[0]).shape;
        for (size_t k = 1; k < ins.size(); ++k) os = broadcastShapes(os, val(ins[k]).shape);
        checkRank(os);
        StepParams p;
        p.kernel = uint32_t(Kernel::Pointwise);
        p.count = uint32_t(elementCount(os));
        p.i[0] = int32_t(op);
        p.i[1] = int32_t(os.size());
        p.i[2] = int32_t(ins.size());
        for (size_t d = 0; d < os.size(); ++d) p.i[8 + d] = int32_t(os[d]);
        std::array<SlotRef, 8> r{};
        for (size_t k = 0; k < ins.size(); ++k) {
            const auto st = broadcastStrides(val(ins[k]).shape, os);
            for (size_t d = 0; d < os.size(); ++d) p.i[16 + 8 * k + d] = int32_t(st[d]);
            r[k] = in(ins[k]);
        }
        p.f[0] = alpha;
        p.f[1] = beta;
        if (notThenNot) {   // Cast to bool: x != 0 -> Not(Not(x))
            const std::string tmp = outName + "#not";
            r[7] = out(tmp, os, true);
            emit(p, r);
            return pointwise(PwOp::Not, {tmp}, outName, true);
        }
        r[7] = out(outName, os, outInt);
        emit(p, r);
    }

    void opConstant(const Node& n) {
        for (const Attribute& a : n.attributes) {
            if (a.name == "value" && !a.tensor.empty()) {
                const TensorData& t = a.tensor[0];
                std::vector<double> d(size_t(t.count()));
                for (size_t i = 0; i < d.size(); ++i) d[i] = t.at(i);
                return constant(n.outputs[0], t.shape, std::move(d), t.isInt());
            }
            if (a.name == "value_float") return constant(n.outputs[0], {}, {double(a.f)}, false);
            if (a.name == "value_int") return constant(n.outputs[0], {}, {double(a.i)}, true);
            if (a.name == "value_floats") return constant(n.outputs[0], {int64_t(a.floats.size())}, std::vector<double>(a.floats.begin(), a.floats.end()), false);
            if (a.name == "value_ints") return constant(n.outputs[0], {int64_t(a.ints.size())}, std::vector<double>(a.ints.begin(), a.ints.end()), true);
        }
        fail("Constant without a supported value attribute");
    }

    void opConstantOfShape(const Node& n) {
        const auto shape = constInts(n.inputs[0]);
        double v = 0;
        bool isInt = false;
        if (const Attribute* a = n.attr("value"); a && !a->tensor.empty()) { v = a->tensor[0].at(0); isInt = a->tensor[0].isInt(); }
        constant(n.outputs[0], Shape(shape.begin(), shape.end()), std::vector<double>(size_t(elementCount(shape)), v), isInt);
    }

    void opRange(const Node& n) {
        const double s = constValues(n.inputs[0])[0], l = constValues(n.inputs[1])[0], d = constValues(n.inputs[2])[0];
        const int64_t cnt = std::max<int64_t>(0, int64_t(std::ceil((l - s) / d)));
        std::vector<double> seq(static_cast<size_t>(cnt));
        for (int64_t i = 0; i < cnt; ++i) seq[size_t(i)] = s + double(i) * d;
        constant(n.outputs[0], {cnt}, std::move(seq), val(n.inputs[0]).isInt);
    }

    void opGatherElements(const Node& n) {
        const Shape ds = val(n.inputs[0]).shape, is = val(n.inputs[1]).shape;
        checkRank(ds);
        if (ds.size() != is.size()) fail("data and indices must have the same rank");
        const int64_t ax = normAxis(n.attrInt("axis", 0), ds.size());
        if (size_t(ax) >= ds.size()) fail("axis out of range");
        const auto st = contiguousStrides(ds);
        StepParams p;
        p.kernel = uint32_t(Kernel::GatherElements);
        p.count = uint32_t(elementCount(is));
        p.i[0] = int32_t(ds.size());
        p.i[1] = int32_t(ax);
        p.i[2] = int32_t(ds[size_t(ax)]);
        for (size_t d = 0; d < ds.size(); ++d) {
            if (int64_t(d) != ax && is[d] > ds[d]) fail("indices dimension " + std::to_string(d) + " is larger than the data");
            p.i[8 + d] = int32_t(is[d]);
            p.i[16 + d] = int32_t(st[d]);
        }
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[1]);
        r[7] = out(n.outputs[0], is, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    // Shared layout of GatherND / ScatterND: batch dims b, index depth k = indices.shape[-1].
    struct NdLayout {
        int64_t batch = 1, rows = 1, inner = 1, depth = 0, perBatch = 1;
        Shape idxLead;   // indices.shape[:-1]
    };
    NdLayout ndLayout(const Shape& ds, const Shape& is, int64_t b) {
        if (is.empty()) fail("indices must have rank >= 1");
        NdLayout L;
        L.depth = is.back();
        if (b < 0 || size_t(b) >= is.size() || size_t(b + L.depth) > ds.size()) fail("index depth does not fit the data rank");
        if (L.depth > 8) fail("index depth above 8");
        for (int64_t d = 0; d < b; ++d) {
            if (is[size_t(d)] != ds[size_t(d)]) fail("batch dimensions differ");
            L.batch *= ds[size_t(d)];
        }
        for (size_t d = size_t(b); d + 1 < is.size(); ++d) L.rows *= is[d];
        for (size_t d = size_t(b + L.depth); d < ds.size(); ++d) L.inner *= ds[d];
        for (size_t d = size_t(b); d < ds.size(); ++d) L.perBatch *= ds[d];
        L.idxLead.assign(is.begin(), is.end() - 1);
        return L;
    }

    void opGatherND(const Node& n) {
        const Shape ds = val(n.inputs[0]).shape, is = val(n.inputs[1]).shape;
        const int64_t b = n.attrInt("batch_dims", 0);
        const NdLayout L = ndLayout(ds, is, b);
        Shape os = L.idxLead;
        os.insert(os.end(), ds.begin() + b + L.depth, ds.end());
        StepParams p;
        p.kernel = uint32_t(Kernel::GatherND);
        p.count = uint32_t(elementCount(os));
        p.i[0] = int32_t(L.depth);
        p.i[1] = int32_t(L.inner);
        p.i[2] = int32_t(L.rows);
        p.i[3] = int32_t(L.perBatch);
        int64_t stride = L.inner;
        for (int64_t t = L.depth - 1; t >= 0; --t) {
            p.i[8 + size_t(t)] = int32_t(ds[size_t(b + t)]);
            p.i[16 + size_t(t)] = int32_t(stride);
            stride *= ds[size_t(b + t)];
        }
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[1]);
        r[7] = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    void opScatterND(const Node& n) {
        const Shape ds = val(n.inputs[0]).shape, is = val(n.inputs[1]).shape, us = val(n.inputs[2]).shape;
        const NdLayout L = ndLayout(ds, is, 0);
        Shape expect = L.idxLead;
        expect.insert(expect.end(), ds.begin() + L.depth, ds.end());
        if (us != expect) fail("updates shape " + shapeText(us) + ", expected " + shapeText(expect));
        const std::string red = n.attrString("reduction", "none");
        int mode = 0;
        if (red == "add") mode = 1;
        else if (red == "mul") mode = 2;
        else if (red == "max") mode = 3;
        else if (red == "min") mode = 4;
        else if (red != "none") fail("reduction '" + red + "' is not supported");
        StepParams p;
        p.kernel = uint32_t(Kernel::ScatterND);
        p.count = uint32_t(elementCount(ds));
        p.i[0] = int32_t(L.depth);
        p.i[1] = int32_t(L.inner);
        p.i[2] = int32_t(L.rows);
        p.i[3] = mode;
        int64_t stride = 1;
        for (int64_t t = L.depth - 1; t >= 0; --t) {
            p.i[8 + size_t(t)] = int32_t(ds[size_t(t)]);
            p.i[16 + size_t(t)] = int32_t(stride);
            stride *= ds[size_t(t)];
        }
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[1]);
        r[2] = in(n.inputs[2]);
        r[7] = out(n.outputs[0], ds, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    void opCumSum(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.empty()) fail("CumSum needs rank >= 1");
        const int64_t ax = normAxis(constInts(n.inputs[1]).at(0), xs.size());
        if (size_t(ax) >= xs.size()) fail("axis out of range");
        StepParams p;
        p.kernel = uint32_t(Kernel::CumSum);
        p.count = uint32_t(elementCount(xs));
        p.i[0] = int32_t(xs[size_t(ax)]);
        p.i[1] = int32_t(elementCount(std::span(xs).subspan(size_t(ax) + 1)));
        p.i[2] = int32_t(n.attrInt("exclusive", 0) != 0);
        p.i[3] = int32_t(n.attrInt("reverse", 0) != 0);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[7] = out(n.outputs[0], xs, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    // STFT (real signal): frames are gathered with one strided copy, then multiplied by a constant windowed DFT basis
    // [frame_length, bins * 2] (real, imaginary interleaved), so the GPU twin is the existing Copy + MatMul kernels.
    void opStft(const Node& n, size_t index) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() == 3 && xs[2] == 2) fail("complex STFT input is not supported");
        if (xs.size() != 2 && !(xs.size() == 3 && xs[2] == 1)) fail("signal must be [batch, length] or [batch, length, 1], got " + shapeText(xs));
        const auto stepV = constInts(n.inputs[1]);
        if (stepV.size() != 1 || stepV[0] <= 0) fail("frame_step must be a positive constant");
        const int64_t hop = stepV[0];
        std::vector<double> win;
        if (has(n, 2)) win = constValues(n.inputs[2]);
        int64_t N = win.empty() ? 0 : int64_t(win.size());
        if (has(n, 3)) {
            const auto fl = constInts(n.inputs[3]);
            if (fl.size() != 1 || fl[0] <= 0 || (N && fl[0] != N)) fail("frame_length does not match the window");
            N = fl[0];
        }
        if (N <= 0) fail("STFT needs a window or a frame_length");
        if (win.empty()) win.assign(size_t(N), 1.0);
        const int64_t B = xs[0], L = xs[1];
        if (L < N) fail("signal is shorter than one frame");
        const int64_t T = (L - N) / hop + 1;
        const int64_t bins = n.attrInt("onesided", 1) ? N / 2 + 1 : N;
        const std::string frames = n.outputs[0] + "#frames", basis = n.outputs[0] + "#basis", prod = n.outputs[0] + "#dft";
        const SlotRef s = in(n.inputs[0]);
        const SlotRef d = out(frames, {B, T, N}, false);
        copy(s, d, {B, T, N}, {L, hop, 1}, contiguousStrides(Shape{B, T, N}), 0, 0);
        std::vector<double> w(size_t(N * bins * 2));
        const double kTwoPi = 6.283185307179586476925;
        for (int64_t t = 0; t < N; ++t)
            for (int64_t k = 0; k < bins; ++k) {
                // Quarter turns are exact (sin(pi) is 1.2e-16 in double): a DC / Nyquist imaginary part must be exactly 0,
                // or its phase flips between +pi and -pi from frame to frame (Kokoro then buzzes at sample rate / hop).
                const int64_t r = (k * t) % N;
                double c, sn;
                if ((4 * r) % N == 0) {
                    static constexpr double kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
                    c = kC[(4 * r) / N];
                    sn = kS[(4 * r) / N];
                } else {
                    const double a = kTwoPi * double(r) / double(N);
                    c = std::cos(a);
                    sn = std::sin(a);
                }
                w[size_t(t * bins * 2 + k * 2)] = win[size_t(t)] * c;
                w[size_t(t * bins * 2 + k * 2 + 1)] = sn == 0 ? 0.0 : -win[size_t(t)] * sn;
            }
        constant(basis, {N, bins * 2}, std::move(w), false);
        matmul(frames, basis, {}, false, false, 1.f, 0.f, prod, index, false);
        alias(n.outputs[0], prod, {B, T, bins, 2});
    }

    void opNonZero(const Node& n) {
        const Value& x = val(n.inputs[0]);
        checkRank(x.shape);
        int64_t count = 0;
        if (x.isConst) {
            for (int64_t i = 0; i < x.count(); ++i) count += x.at(size_t(i)) != 0;
        } else {
            count = runtimeNonZeroCount(n.inputs[0]);
        }
        const int64_t rank = int64_t(x.shape.size());
        StepParams p;
        p.kernel = uint32_t(Kernel::NonZero);
        p.count = uint32_t(rank * count);
        p.i[0] = int32_t(rank);
        p.i[1] = int32_t(x.count());
        p.i[2] = int32_t(count);
        for (size_t d = 0; d < x.shape.size(); ++d) p.i[8 + d] = int32_t(x.shape[d]);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[7] = out(n.outputs[0], {rank, count}, true);
        if (p.count == 0) return;
        emit(p, r);
    }

    // Number of non-zero elements of a run-time tensor (a data-dependent shape): zeros counted by Not + ReduceSum,
    // guarded.
    int64_t runtimeNonZeroCount(const std::string& name) {
        const int64_t n = val(name).count();
        const std::string zeros = name + "#zeros", count = name + "#zeroCount";
        pointwise(PwOp::Not, {name}, zeros, true);
        reduce(zeros, count, 0, {}, false, false, true);
        return n - int64_t(std::llround(runtimeValues(count).at(0)));
    }

    void opRandom(const Node& n, size_t index) {
        const bool like = n.opType == "RandomNormalLike" || n.opType == "RandomUniformLike";
        const bool normal = n.opType == "RandomNormal" || n.opType == "RandomNormalLike";
        Shape os;
        if (like) os = val(n.inputs[0]).shape;
        else for (int64_t d : n.attrInts("shape")) os.push_back(d);
        uint32_t seed = opt_.seed * 0x9e3779b9u + uint32_t(index) * 0x85ebca6bu;
        if (n.attr("seed")) {
            const float f = n.attrFloat("seed", 0.f);
            uint32_t bits;
            std::memcpy(&bits, &f, 4);
            seed = bits ^ (opt_.seed * 0x9e3779b9u);
        }
        StepParams p;
        p.kernel = uint32_t(Kernel::Random);
        p.count = uint32_t(elementCount(os));
        p.i[0] = normal ? 0 : 1;
        p.i[1] = int32_t(seed);
        p.f[0] = normal ? n.attrFloat("mean", 0.f) : n.attrFloat("low", 0.f);
        p.f[1] = normal ? n.attrFloat("scale", 1.f) : n.attrFloat("high", 1.f);
        std::array<SlotRef, 8> r{};
        r[7] = out(n.outputs[0], os, false);
        emit(p, r);
    }

    void opClip(const Node& n) {
        float lo = -std::numeric_limits<float>::infinity(), hi = std::numeric_limits<float>::infinity();
        if (m_.opset < 11 && m_.opset > 0) {
            lo = n.attrFloat("min", lo);
            hi = n.attrFloat("max", hi);
        } else {
            if (has(n, 1)) lo = float(constValues(n.inputs[1])[0]);
            if (has(n, 2)) hi = float(constValues(n.inputs[2])[0]);
        }
        pointwise(PwOp::Clip, {n.inputs[0]}, n.outputs[0], val(n.inputs[0]).isInt, lo, hi);
    }

    void opBatchNorm(const Node& n) {
        if (n.outputs.size() > 1) {
            for (size_t k = 1; k < n.outputs.size(); ++k)
                if (!n.outputs[k].empty()) fail("training-mode outputs are not supported");
        }
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() < 2) fail("input rank below 2");
        const auto scale = constValues(n.inputs[1]), bias = constValues(n.inputs[2]), mean = constValues(n.inputs[3]),
                   var = constValues(n.inputs[4]);
        const double eps = n.attrFloat("epsilon", 1e-5f);
        const size_t C = size_t(xs[1]);
        std::vector<double> s(C), t(C);
        for (size_t c = 0; c < C; ++c) {
            s[c] = scale[c] / std::sqrt(var[c] + eps);
            t[c] = bias[c] - mean[c] * s[c];
        }
        Shape cs(xs.size() - 1, 1);
        cs[0] = int64_t(C);
        const std::string sn = n.outputs[0] + "#bn_scale", tn = n.outputs[0] + "#bn_shift";
        constant(sn, cs, std::move(s), false);
        constant(tn, cs, std::move(t), false);
        pointwise(PwOp::MulAdd, {n.inputs[0], sn, tn}, n.outputs[0], false);
    }

    void rowNorm(const std::string& x, const std::string& outName, int mode, uint32_t rows, uint32_t len, uint32_t inner,
                 const std::string& scale, const std::string& bias, uint32_t channels, float eps) {
        const Shape xs = val(x).shape;
        StepParams st;
        st.kernel = uint32_t(Kernel::RowStats);
        st.count = rows;
        st.i[0] = mode >= 2 ? 1 : 0;
        st.i[1] = int32_t(len);
        st.i[2] = int32_t(inner);
        st.f[0] = eps;
        const SlotRef xr = in(x);
        const SlotRef stats = scratch(rows * 2);
        emit(st, {xr, {}, {}, {}, {}, {}, {}, stats});
        StepParams ap;
        ap.kernel = uint32_t(Kernel::RowApply);
        ap.count = uint32_t(elementCount(xs));
        ap.i[0] = mode;
        ap.i[1] = int32_t(len);
        ap.i[2] = int32_t(inner);
        ap.i[3] = bias.empty() ? 0 : 1;
        ap.i[4] = int32_t(channels);
        std::array<SlotRef, 8> r{};
        r[0] = in(x);
        r[1] = stats;
        if (mode >= 2) r[2] = in(scale);
        if (!bias.empty()) r[3] = in(bias);
        r[7] = out(outName, xs, false);
        emit(ap, r);
    }

    void opInstanceNorm(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() < 3) fail("input rank below 3");
        const uint32_t N = uint32_t(xs[0]), C = uint32_t(xs[1]), len = uint32_t(elementCount(std::span(xs).subspan(2)));
        rowNorm(n.inputs[0], n.outputs[0], 3, N * C, len, 1, n.inputs[1], n.inputs[2], C, n.attrFloat("epsilon", 1e-5f));
    }

    void opLayerNorm(const Node& n) {
        for (size_t k = 1; k < n.outputs.size(); ++k)
            if (!n.outputs[k].empty() && consumers_[n.outputs[k]] > 0) fail("mean / inverse std outputs are not supported");
        const Shape xs = val(n.inputs[0]).shape;
        const int64_t ax = normAxis(n.attrInt("axis", -1), xs.size());
        const uint32_t rows = uint32_t(elementCount(std::span(xs).first(size_t(ax))));
        const uint32_t len = uint32_t(elementCount(std::span(xs).subspan(size_t(ax))));
        auto full = [&](const std::string& name) -> std::string {   // expand scale / bias to the normalized size
            if (name.empty()) return name;
            if (val(name).count() == int64_t(len)) return name;
            Shape ns(xs.begin() + ax, xs.end());
            const std::string e = name + "#ln_full" + std::to_string(len);
            if (!values_.count(e)) {
                const auto shape = ns;
                std::vector<double> d(len);
                const Value& v = val(name);
                if (!v.isConst) fail("broadcast scale must be constant");
                const auto st = broadcastStrides(v.shape, shape);
                for (uint32_t i = 0; i < len; ++i) {
                    uint32_t rem = i, off = 0;
                    for (size_t dd = shape.size(); dd-- > 0;) { off += uint32_t((rem % shape[dd]) * st[dd]); rem /= uint32_t(shape[dd]); }
                    d[i] = v.at(off);
                }
                constant(e, shape, std::move(d), false);
            }
            return e;
        };
        rowNorm(n.inputs[0], n.outputs[0], 2, rows, len, 1, full(n.inputs[1]), has(n, 2) ? full(n.inputs[2]) : std::string(), 0,
                n.attrFloat("epsilon", 1e-5f));
    }

    void opSoftmax(const Node& n, bool log) {
        const Shape xs = val(n.inputs[0]).shape;
        const bool legacy = m_.opset > 0 && m_.opset < 13;
        const int64_t ax = normAxis(n.attrInt("axis", legacy ? 1 : -1), xs.size());
        uint32_t outer = uint32_t(elementCount(std::span(xs).first(size_t(ax)))), len, inner;
        if (legacy) { len = uint32_t(elementCount(std::span(xs).subspan(size_t(ax)))); inner = 1; }
        else { len = uint32_t(xs[size_t(ax)]); inner = uint32_t(elementCount(std::span(xs).subspan(size_t(ax) + 1))); }
        rowNorm(n.inputs[0], n.outputs[0], log ? 1 : 0, outer * inner, len, inner, {}, {}, 0, 0);
    }

    // Activation that directly follows `index` and is the only consumer of its output: fused into MatMul / Conv.
    bool fusable(size_t index, const std::string& produced, PwOp& op, float& a, float& b, std::string& outName) {
        if (!opt_.fuseActivations || folding_ || index + 1 >= m_.nodes.size()) return false;
        while (skipped(index + 1) && index + 2 < m_.nodes.size()) ++index;   // past a folded BatchNormalization
        const Node& nx = m_.nodes[index + 1];
        if (nx.inputs.empty() || nx.inputs[0] != produced || consumers_[produced] != 1) return false;
        for (const ValueInfo& o : m_.outputs)
            if (o.name == produced) return false;
        a = b = 0;
        if (nx.opType == "Relu") op = PwOp::Relu;
        else if (nx.opType == "Sigmoid") op = PwOp::Sigmoid;
        else if (nx.opType == "Tanh") op = PwOp::Tanh;
        else if (nx.opType == "HardSwish") op = PwOp::HardSwish;
        else if (nx.opType == "LeakyRelu") { op = PwOp::LeakyRelu; a = nx.attrFloat("alpha", 0.01f); }
        else if (nx.opType == "Elu") { op = PwOp::Elu; a = nx.attrFloat("alpha", 1.f); }
        else if (nx.opType == "HardSigmoid") { op = PwOp::HardSigmoid; a = nx.attrFloat("alpha", 0.2f); b = nx.attrFloat("beta", 0.5f); }
        else if (nx.opType == "Gelu") op = nx.attrString("approximate", "none") == "tanh" ? PwOp::GeluTanh : PwOp::Gelu;
        else if (nx.opType == "Clip" && (m_.opset >= 11 || m_.opset == 0)) {
            op = PwOp::Clip;
            a = nx.hasInput(1) && val(nx.inputs[1]).isConst ? float(constValues(nx.inputs[1])[0]) : -std::numeric_limits<float>::infinity();
            b = nx.hasInput(2) && val(nx.inputs[2]).isConst ? float(constValues(nx.inputs[2])[0]) : std::numeric_limits<float>::infinity();
            if ((nx.hasInput(1) && !val(nx.inputs[1]).isConst) || (nx.hasInput(2) && !val(nx.inputs[2]).isConst)) return false;
        } else return false;
        outName = nx.outputs[0];
        skip_.push_back(index + 1);
        return true;
    }
    std::vector<size_t> skip_;
public:
    bool skipped(size_t index) const { return std::find(skip_.begin(), skip_.end(), index) != skip_.end(); }
private:

    void matmul(const std::string& A, const std::string& B, const std::string& C, bool ta, bool tb, float alpha, float beta,
                const std::string& outName, size_t index, bool gemm) {
        Shape as = val(A).shape, bs = val(B).shape;
        bool squeezeM = false, squeezeN = false;
        if (as.size() == 1) { as.insert(as.begin(), 1); squeezeM = true; }
        if (bs.size() == 1) { bs.push_back(1); squeezeN = true; }
        if (gemm && (as.size() != 2 || bs.size() != 2)) fail("Gemm inputs must be 2-D");
        const int64_t M = ta ? as[as.size() - 1] : as[as.size() - 2], Ka = ta ? as[as.size() - 2] : as[as.size() - 1];
        const int64_t Kb = tb ? bs[bs.size() - 1] : bs[bs.size() - 2], N = tb ? bs[bs.size() - 2] : bs[bs.size() - 1];
        if (Ka != Kb) fail("inner dimensions differ: " + shapeText(val(A).shape) + " x " + shapeText(val(B).shape));
        const Shape ab(as.begin(), as.end() - 2), bb(bs.begin(), bs.end() - 2);
        const Shape batch = broadcastShapes(ab, bb);
        if (batch.size() > 6) fail("batch rank above 6");
        Shape os = batch;
        if (!squeezeM) os.push_back(M);
        if (!squeezeN) os.push_back(N);
        StepParams p;
        p.kernel = uint32_t(Kernel::MatMul);
        p.count = uint32_t(elementCount(batch) * M * N);
        p.i[0] = int32_t(M);
        p.i[1] = int32_t(N);
        p.i[2] = int32_t(Ka);
        p.i[3] = int32_t(batch.size());
        p.i[4] = ta;
        p.i[5] = tb;
        const auto sa = broadcastStrides(ab, batch), sb = broadcastStrides(bb, batch);
        for (size_t d = 0; d < batch.size(); ++d) {
            p.i[8 + d] = int32_t(batch[d]);
            p.i[16 + d] = int32_t(sa[d] * M * Ka);
            p.i[24 + d] = int32_t(sb[d] * Ka * N);
        }
        p.f[0] = alpha;
        p.f[1] = beta;
        std::array<SlotRef, 8> r{};
        r[0] = in(A);
        r[1] = in(B);
        if (!C.empty() && beta != 0.f) {
            const Shape cs = val(C).shape;
            const auto st = broadcastStrides(cs, {M, N});
            p.i[6] = 1;
            p.i[30] = int32_t(st[0]);
            p.i[31] = int32_t(st[1]);
            r[2] = in(C);
        }
        std::string target = outName;
        PwOp post = PwOp::Identity;
        float pa = 0, pb = 0;
        if (fusable(index, outName, post, pa, pb, target)) ++plan_.fusedActivations;
        p.i[7] = int32_t(post);
        p.f[2] = pa;
        p.f[3] = pb;
        plan_.multiplyAdds += uint64_t(p.count) * uint64_t(Ka);
        r[7] = out(target, os, false);
        emit(p, r);
    }

    void opGemm(const Node& n, size_t index) {
        matmul(n.inputs[0], n.inputs[1], has(n, 2) ? n.inputs[2] : std::string(), n.attrInt("transA", 0) != 0,
               n.attrInt("transB", 0) != 0, n.attrFloat("alpha", 1.f), n.attrFloat("beta", 1.f), n.outputs[0], index, true);
    }
    void opMatMul(const Node& n, size_t index) { matmul(n.inputs[0], n.inputs[1], {}, false, false, 1.f, 0.f, n.outputs[0], index, false); }

    struct Window { int64_t kH = 1, kW = 1, sH = 1, sW = 1, dH = 1, dW = 1, pT = 0, pL = 0, pB = 0, pR = 0; };

    // Kernel window attributes for 1-D / 2-D ops; 1-D maps to H = 1.
    Window window(const Node& n, size_t spatial, const Shape& xs, const std::vector<int64_t>& kernel, bool transpose) {
        if (spatial < 1 || spatial > 2) fail("only 1-D and 2-D windows are supported (got " + std::to_string(spatial) + "-D)");
        auto st = n.attrInts("strides", std::vector<int64_t>(spatial, 1));
        auto di = n.attrInts("dilations", std::vector<int64_t>(spatial, 1));
        auto pads = n.attrInts("pads", std::vector<int64_t>(spatial * 2, 0));
        const std::string autoPad = n.attrString("auto_pad", "NOTSET");
        Window w;
        auto pick = [&](const std::vector<int64_t>& v, size_t i2d, int64_t def) {   // i2d: 0 = H, 1 = W
            if (spatial == 1) return i2d == 0 ? def : v[0];
            return v[i2d];
        };
        w.kH = pick(kernel, 0, 1); w.kW = pick(kernel, 1, 1);
        w.sH = pick(st, 0, 1); w.sW = pick(st, 1, 1);
        w.dH = pick(di, 0, 1); w.dW = pick(di, 1, 1);
        if (spatial == 1) { w.pL = pads[0]; w.pR = pads[1]; }
        else { w.pT = pads[0]; w.pL = pads[1]; w.pB = pads[2]; w.pR = pads[3]; }
        if (autoPad == "SAME_UPPER" || autoPad == "SAME_LOWER") {
            if (transpose) fail("auto_pad SAME on ConvTranspose is not supported");
            auto same = [&](int64_t in, int64_t k, int64_t s, int64_t d, int64_t& lo, int64_t& hi) {
                const int64_t outLen = (in + s - 1) / s;
                const int64_t total = std::max<int64_t>(0, (outLen - 1) * s + (k - 1) * d + 1 - in);
                lo = autoPad == "SAME_UPPER" ? total / 2 : total - total / 2;
                hi = total - lo;
            };
            const int64_t H = spatial == 1 ? 1 : xs[2], W = xs[xs.size() - 1];
            if (spatial == 2) same(H, w.kH, w.sH, w.dH, w.pT, w.pB);
            same(W, w.kW, w.sW, w.dW, w.pL, w.pR);
        } else if (autoPad == "VALID") {
            w.pT = w.pL = w.pB = w.pR = 0;
        } else if (autoPad != "NOTSET" && !autoPad.empty()) fail("auto_pad " + autoPad + " is not supported");
        return w;
    }

    // Conv followed by its only consumer BatchNormalization with constant weights: scale the weights and bias at plan
    // time (w' = w s, b' = (b - mean) s + beta, s = scale / sqrt(var + eps)). `target` becomes the BN output.
    bool foldBatchNorm(const Node& n, size_t index, int64_t M, std::string& target) {
        if (folding_ || index + 1 >= m_.nodes.size() || consumers_[n.outputs[0]] != 1) return false;
        const Node& bn = m_.nodes[index + 1];
        if (bn.opType != "BatchNormalization" || bn.inputs.empty() || bn.inputs[0] != n.outputs[0]) return false;
        for (size_t k = 1; k < bn.outputs.size(); ++k)
            if (!bn.outputs[k].empty()) return false;
        for (size_t k = 1; k < 5; ++k)
            if (!bn.hasInput(k) || !val(bn.inputs[k]).isConst) return false;
        if (!val(n.inputs[1]).isConst || (has(n, 2) && !val(n.inputs[2]).isConst)) return false;
        for (const ValueInfo& o : m_.outputs)
            if (o.name == n.outputs[0]) return false;
        const auto scale = constValues(bn.inputs[1]), beta = constValues(bn.inputs[2]), mean = constValues(bn.inputs[3]),
                   var = constValues(bn.inputs[4]);
        auto w = constValues(n.inputs[1]);
        std::vector<double> b = has(n, 2) ? constValues(n.inputs[2]) : std::vector<double>(size_t(M), 0.0);
        const double eps = bn.attrFloat("epsilon", 1e-5f);
        const size_t per = w.size() / size_t(M);
        for (size_t m = 0; m < size_t(M); ++m) {
            const double s = scale[m] / std::sqrt(var[m] + eps);
            for (size_t k = 0; k < per; ++k) w[m * per + k] *= s;
            b[m] = (b[m] - mean[m]) * s + beta[m];
        }
        target = bn.outputs[0];
        constant(target + "#bn_w", val(n.inputs[1]).shape, std::move(w), false);
        constant(target + "#bn_b", {M}, std::move(b), false);
        skip_.push_back(index + 1);
        ++plan_.foldedNodes;
        return true;
    }

    void opConv(const Node& n, size_t index, bool transpose) {
        const Shape xs = val(n.inputs[0]).shape, ws = val(n.inputs[1]).shape;
        if (xs.size() < 3 || xs.size() > 4) fail("input must be [N, C, W] or [N, C, H, W], got " + shapeText(xs));
        const size_t spatial = xs.size() - 2;
        std::vector<int64_t> kernel = n.attrInts("kernel_shape", std::vector<int64_t>(ws.begin() + 2, ws.end()));
        const Window w = window(n, spatial, xs, kernel, transpose);
        const int64_t N = xs[0], C = xs[1], H = spatial == 1 ? 1 : xs[2], W = xs[xs.size() - 1];
        const int64_t G = n.attrInt("group", 1);
        int64_t M, OH, OW;
        if (!transpose) {
            M = ws[0];
            if (ws[1] * G != C) fail("weight " + shapeText(ws) + " does not match " + std::to_string(C) + " channels / group " + std::to_string(G));
            OH = (H + w.pT + w.pB - (w.dH * (w.kH - 1) + 1)) / w.sH + 1;
            OW = (W + w.pL + w.pR - (w.dW * (w.kW - 1) + 1)) / w.sW + 1;
        } else {
            if (ws[0] != C) fail("weight " + shapeText(ws) + " does not match " + std::to_string(C) + " channels");
            M = ws[1] * G;
            if (n.attr("output_shape")) fail("output_shape attribute is not supported (use pads / output_padding)");
            const auto op = n.attrInts("output_padding", std::vector<int64_t>(spatial, 0));
            const int64_t opH = spatial == 1 ? 0 : op[0], opW = op[spatial - 1];
            OH = w.sH * (H - 1) + opH + ((w.kH - 1) * w.dH + 1) - w.pT - w.pB;
            OW = w.sW * (W - 1) + opW + ((w.kW - 1) * w.dW + 1) - w.pL - w.pR;
        }
        if (OH <= 0 || OW <= 0) fail("output is empty");
        StepParams p;
        p.kernel = uint32_t(transpose ? Kernel::ConvTranspose : Kernel::Conv);
        p.count = uint32_t(N * M * OH * OW);
        const int64_t v[] = {N, C, H, W, M, OH, OW, w.kH, w.kW, w.sH, w.sW, w.pT, w.pL, w.dH, w.dW, G};
        for (int k = 0; k < 16; ++k) p.i[size_t(k)] = int32_t(v[k]);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        std::string target = n.outputs[0];
        std::string produced = n.outputs[0];
        if (!transpose && foldBatchNorm(n, index, M, target)) {
            produced = target;
            r[1] = in(target + "#bn_w");
            r[2] = in(target + "#bn_b");
            p.i[16] = 1;
        } else {
            r[1] = in(n.inputs[1]);
            if (has(n, 2)) { p.i[16] = 1; r[2] = in(n.inputs[2]); }
        }
        PwOp post = PwOp::Identity;
        float pa = 0, pb = 0;
        if (fusable(index, produced, post, pa, pb, target)) ++plan_.fusedActivations;
        p.i[17] = int32_t(post);
        p.f[2] = pa;
        p.f[3] = pb;
        plan_.multiplyAdds += uint64_t(p.count) * uint64_t(C / G * w.kH * w.kW);
        const Shape os = spatial == 1 ? Shape{N, M, OW} : Shape{N, M, OH, OW};
        r[7] = out(target, os, false);
        emit(p, r);
    }

    void opPool(const Node& n, bool global) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() < 3 || xs.size() > 4) fail("input must be [N, C, W] or [N, C, H, W], got " + shapeText(xs));
        if (n.outputs.size() > 1 && !n.outputs[1].empty()) fail("MaxPool indices output is not supported");
        const size_t spatial = xs.size() - 2;
        const int64_t H = spatial == 1 ? 1 : xs[2], W = xs[xs.size() - 1];
        Window w;
        int mode = 0;
        if (global) {
            w.kH = H;
            w.kW = W;
            mode = n.opType == "GlobalMaxPool" ? 0 : 1;
        } else {
            w = window(n, spatial, xs, n.attrInts("kernel_shape"), false);
            if (n.opType == "AveragePool") mode = n.attrInt("count_include_pad", 0) ? 2 : 1;
            else if (n.opType == "LpPool") mode = 3;
        }
        auto outLen = [&](int64_t in, int64_t k, int64_t s, int64_t d, int64_t lo, int64_t hi) {
            const int64_t span = in + lo + hi - ((k - 1) * d + 1);
            if (n.attrInt("ceil_mode", 0)) {
                int64_t o = (span + s - 1) / s + 1;
                if ((o - 1) * s >= in + lo) --o;
                return o;
            }
            return span / s + 1;
        };
        const int64_t OH = outLen(H, w.kH, w.sH, w.dH, w.pT, w.pB), OW = outLen(W, w.kW, w.sW, w.dW, w.pL, w.pR);
        StepParams p;
        p.kernel = uint32_t(Kernel::Pool);
        p.count = uint32_t(xs[0] * xs[1] * OH * OW);
        p.i[0] = int32_t(xs[0] * xs[1]);
        p.i[2] = int32_t(H); p.i[3] = int32_t(W); p.i[5] = int32_t(OH); p.i[6] = int32_t(OW);
        p.i[7] = int32_t(w.kH); p.i[8] = int32_t(w.kW); p.i[9] = int32_t(w.sH); p.i[10] = int32_t(w.sW);
        p.i[11] = int32_t(w.pT); p.i[12] = int32_t(w.pL); p.i[13] = int32_t(w.dH); p.i[14] = int32_t(w.dW);
        p.i[15] = mode; p.i[16] = int32_t(w.pB); p.i[17] = int32_t(w.pR);
        p.f[0] = float(n.attrInt("p", 2));
        const Shape os = spatial == 1 ? Shape{xs[0], xs[1], OW} : Shape{xs[0], xs[1], OH, OW};
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[7] = out(n.outputs[0], os, false);
        emit(p, r);
    }

    void reduce(const std::string& x, const std::string& outName, int mode, std::vector<int64_t> axes, bool keep, bool selectLast,
                bool outInt) {
        const Shape xs = val(x).shape;
        checkRank(xs);
        std::vector<int> flag(xs.size(), 0);
        if (axes.empty()) std::fill(flag.begin(), flag.end(), 1);
        for (int64_t a : axes) flag[size_t(normAxis(a, xs.size()))] = 1;
        Shape os;
        int64_t total = 1;
        for (size_t d = 0; d < xs.size(); ++d) {
            if (flag[d]) { total *= xs[d]; if (keep) os.push_back(1); }
            else os.push_back(xs[d]);
        }
        StepParams p;
        p.kernel = uint32_t(Kernel::Reduce);
        p.count = uint32_t(elementCount(os));
        p.i[0] = mode;
        p.i[1] = int32_t(xs.size());
        p.i[2] = int32_t(total);
        p.i[3] = selectLast;
        for (size_t d = 0; d < xs.size(); ++d) { p.i[8 + d] = int32_t(xs[d]); p.i[16 + d] = flag[d]; }
        std::array<SlotRef, 8> r{};
        r[0] = in(x);
        r[7] = out(outName, os, outInt);
        emit(p, r);
    }

    void opReduce(const Node& n) {
        static const std::map<std::string, int> kModes = {{"ReduceSum", 0}, {"ReduceMean", 1}, {"ReduceMax", 2}, {"ReduceMin", 3},
                                                          {"ReduceProd", 4}, {"ReduceSumSquare", 5}, {"ReduceL1", 6},
                                                          {"ReduceL2", 7}, {"ReduceLogSumExp", 8}};
        auto it = kModes.find(n.opType);
        if (it == kModes.end()) fail("unknown reduction");
        auto axes = axesOf(n, 1);
        if (axes.empty() && n.attrInt("noop_with_empty_axes", 0)) return alias(n.outputs[0], n.inputs[0], val(n.inputs[0]).shape);
        reduce(n.inputs[0], n.outputs[0], it->second, axes, n.attrInt("keepdims", 1) != 0, false, val(n.inputs[0]).isInt && it->second != 1);
    }

    void opArg(const Node& n) {
        reduce(n.inputs[0], n.outputs[0], n.opType == "ArgMax" ? 9 : 10, {n.attrInt("axis", 0)}, n.attrInt("keepdims", 1) != 0,
               n.attrInt("select_last_index", 0) != 0, true);
    }

    void opReshape(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        std::vector<int64_t> s;
        if (has(n, 1)) s = constInts(n.inputs[1]);
        else s = n.attrInts("shape");
        const bool allowZero = n.attrInt("allowzero", 0) != 0;
        int64_t known = 1, infer = -1;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == 0 && !allowZero) s[i] = i < xs.size() ? xs[i] : 1;
            if (s[i] == -1) infer = int64_t(i);
            else known *= s[i];
        }
        if (infer >= 0) s[size_t(infer)] = known ? elementCount(xs) / known : 0;
        alias(n.outputs[0], n.inputs[0], Shape(s.begin(), s.end()));
    }

    void opSqueeze(const Node& n, bool unsqueeze) {
        const Shape xs = val(n.inputs[0]).shape;
        auto axes = axesOf(n, 1);
        Shape os;
        if (unsqueeze) {
            const size_t r = xs.size() + axes.size();
            std::vector<int> ins(r, 0);
            for (int64_t a : axes) { int64_t b = a < 0 ? a + int64_t(r) : a; if (b < 0 || b >= int64_t(r)) fail("axis out of range"); ins[size_t(b)] = 1; }
            size_t k = 0;
            for (size_t i = 0; i < r; ++i) os.push_back(ins[i] ? 1 : xs[k++]);
        } else {
            std::vector<int> drop(xs.size(), 0);
            if (axes.empty())
                for (size_t i = 0; i < xs.size(); ++i) drop[i] = xs[i] == 1;
            for (int64_t a : axes) drop[size_t(normAxis(a, xs.size()))] = 1;
            for (size_t i = 0; i < xs.size(); ++i)
                if (!drop[i]) os.push_back(xs[i]);
        }
        alias(n.outputs[0], n.inputs[0], os);
    }

    // Region copy: iterate `region`, read src at srcOff + sum(k * srcStride), write dst at dstOff + sum(k * dstStride).
    void copy(const SlotRef& src, const SlotRef& dst, const Shape& region, const std::vector<int64_t>& srcStride,
              const std::vector<int64_t>& dstStride, int64_t srcOff, int64_t dstOff) {
        checkRank(region);
        StepParams p;
        p.kernel = uint32_t(Kernel::Copy);
        p.count = uint32_t(elementCount(region));
        p.i[0] = int32_t(region.size());
        p.i[1] = int32_t(srcOff);
        p.i[2] = int32_t(dstOff);
        for (size_t d = 0; d < region.size(); ++d) {
            p.i[8 + d] = int32_t(region[d]);
            p.i[16 + d] = int32_t(srcStride[d]);
            p.i[24 + d] = int32_t(dstStride[d]);
        }
        emit(p, {src, {}, {}, {}, {}, {}, {}, dst});
    }

    void opTranspose(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        auto perm = n.attrInts("perm");
        if (perm.empty())
            for (size_t i = xs.size(); i-- > 0;) perm.push_back(int64_t(i));
        Shape os(xs.size());
        const auto st = contiguousStrides(xs);
        std::vector<int64_t> ss(xs.size());
        for (size_t i = 0; i < xs.size(); ++i) { os[i] = xs[size_t(perm[i])]; ss[i] = st[size_t(perm[i])]; }
        const SlotRef s = in(n.inputs[0]);
        const SlotRef d = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        copy(s, d, os, ss, contiguousStrides(os), 0, 0);
    }

    void opConcat(const Node& n) {
        Shape os = val(n.inputs[0]).shape;
        const int64_t ax = normAxis(n.attrInt("axis", 0), os.size());
        int64_t total = 0;
        std::vector<std::string> ins;
        for (size_t k = 0; k < n.inputs.size(); ++k)
            if (has(n, k)) { ins.push_back(n.inputs[k]); total += val(n.inputs[k]).shape[size_t(ax)]; }
        os[size_t(ax)] = total;
        const bool isInt = val(ins[0]).isInt;
        const SlotRef d = out(n.outputs[0], os, isInt);
        const auto ds = contiguousStrides(os);
        int64_t at = 0;
        for (const std::string& x : ins) {
            const Shape xs = val(x).shape;
            if (elementCount(xs) > 0) copy(in(x), d, xs, contiguousStrides(xs), ds, 0, at * ds[size_t(ax)]);
            at += xs[size_t(ax)];
        }
    }

    void opSplit(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        const int64_t ax = normAxis(n.attrInt("axis", 0), xs.size());
        std::vector<int64_t> parts;
        if (has(n, 1)) parts = constInts(n.inputs[1]);
        else parts = n.attrInts("split");
        const size_t outs = n.outputs.size();
        if (parts.empty()) {
            const int64_t L = xs[size_t(ax)];
            const int64_t num = n.attrInt("num_outputs", int64_t(outs));
            const int64_t each = (L + num - 1) / num;
            for (int64_t k = 0; k < num; ++k) parts.push_back(std::min(each, L - each * k));
        }
        const auto ss = contiguousStrides(xs);
        int64_t at = 0;
        const SlotRef s = in(n.inputs[0]);
        for (size_t k = 0; k < outs && k < parts.size(); ++k) {
            Shape os = xs;
            os[size_t(ax)] = parts[k];
            if (!n.outputs[k].empty()) {
                const SlotRef d = out(n.outputs[k], os, val(n.inputs[0]).isInt);
                copy(s, d, os, ss, contiguousStrides(os), at * ss[size_t(ax)], 0);
            }
            at += parts[k];
        }
    }

    void opSlice(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        std::vector<int64_t> starts, ends, axes, steps;
        if (m_.opset > 0 && m_.opset < 10) {
            starts = n.attrInts("starts");
            ends = n.attrInts("ends");
            axes = n.attrInts("axes");
        } else {
            starts = constInts(n.inputs[1]);
            ends = constInts(n.inputs[2]);
            if (has(n, 3)) axes = constInts(n.inputs[3]);
            if (has(n, 4)) steps = constInts(n.inputs[4]);
        }
        if (axes.empty())
            for (size_t i = 0; i < starts.size(); ++i) axes.push_back(int64_t(i));
        if (steps.empty()) steps.assign(starts.size(), 1);
        Shape os = xs;
        const auto st = contiguousStrides(xs);
        std::vector<int64_t> ss = st;
        int64_t off = 0;
        for (size_t i = 0; i < axes.size(); ++i) {
            const size_t a = size_t(normAxis(axes[i], xs.size()));
            const int64_t L = xs[a], step = steps[i];
            if (step == 0) fail("step 0");
            int64_t s = starts[i], e = ends[i];
            if (s < 0) s += L;
            if (e < 0) e += L;
            if (step > 0) { s = std::clamp<int64_t>(s, 0, L); e = std::clamp<int64_t>(e, 0, L); }
            else { s = std::clamp<int64_t>(s, 0, L - 1); e = std::clamp<int64_t>(e, -1, L - 1); }
            const int64_t cnt = step > 0 ? std::max<int64_t>(0, (e - s + step - 1) / step) : std::max<int64_t>(0, (s - e + (-step) - 1) / (-step));
            os[a] = cnt;
            off += s * st[a];
            ss[a] = st[a] * step;
        }
        const SlotRef sr = in(n.inputs[0]);
        const SlotRef d = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        copy(sr, d, os, ss, contiguousStrides(os), off, 0);
    }

    void opGather(const Node& n) {
        const Shape ds = val(n.inputs[0]).shape, is = val(n.inputs[1]).shape;
        const int64_t ax = normAxis(n.attrInt("axis", 0), ds.size());
        Shape os(ds.begin(), ds.begin() + ax);
        os.insert(os.end(), is.begin(), is.end());
        os.insert(os.end(), ds.begin() + ax + 1, ds.end());
        StepParams p;
        p.kernel = uint32_t(Kernel::Gather);
        p.count = uint32_t(elementCount(os));
        p.i[0] = int32_t(ds[size_t(ax)]);
        p.i[1] = int32_t(elementCount(std::span(ds).subspan(size_t(ax) + 1)));
        p.i[2] = int32_t(elementCount(is));
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[1]);
        r[7] = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    void opExpand(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        const auto s = constInts(n.inputs[1]);
        const Shape os = broadcastShapes(xs, Shape(s.begin(), s.end()));
        const SlotRef sr = in(n.inputs[0]);
        const SlotRef d = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        copy(sr, d, os, broadcastStrides(xs, os), contiguousStrides(os), 0, 0);
    }

    void opTile(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        const auto rep = constInts(n.inputs[1]);
        if (xs.size() * 2 > size_t(kMaxRank)) fail("Tile supports rank up to 4");
        Shape os(xs.size()), region;
        std::vector<int64_t> ss, dsr;
        for (size_t i = 0; i < xs.size(); ++i) os[i] = xs[i] * rep[i];
        const auto xst = contiguousStrides(xs), ost = contiguousStrides(os);
        for (size_t i = 0; i < xs.size(); ++i) {
            region.push_back(rep[i]); ss.push_back(0); dsr.push_back(xs[i] * ost[i]);
            region.push_back(xs[i]); ss.push_back(xst[i]); dsr.push_back(ost[i]);
        }
        const SlotRef sr = in(n.inputs[0]);
        const SlotRef d = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        copy(sr, d, region, ss, dsr, 0, 0);
    }

    void opPad(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        checkRank(xs);
        std::vector<int64_t> pads;
        float value = 0;
        if (m_.opset > 0 && m_.opset < 11) { pads = n.attrInts("pads"); value = n.attrFloat("value", 0); }
        else {
            pads = constInts(n.inputs[1]);
            if (has(n, 2)) value = float(constValues(n.inputs[2])[0]);
        }
        std::vector<int64_t> axes;
        if (has(n, 3)) axes = constInts(n.inputs[3]);
        std::vector<int64_t> begin(xs.size(), 0), end(xs.size(), 0);
        if (axes.empty()) {
            if (pads.size() != xs.size() * 2) fail("pads must have 2 x rank values");
            for (size_t i = 0; i < xs.size(); ++i) { begin[i] = pads[i]; end[i] = pads[i + xs.size()]; }
        } else {
            for (size_t i = 0; i < axes.size(); ++i) {
                const size_t a = size_t(normAxis(axes[i], xs.size()));
                begin[a] = pads[i];
                end[a] = pads[i + axes.size()];
            }
        }
        const std::string mode = n.attrString("mode", "constant");
        Shape os(xs.size());
        for (size_t i = 0; i < xs.size(); ++i) {
            if (begin[i] < 0 || end[i] < 0) fail("negative pads are not supported");
            os[i] = xs[i] + begin[i] + end[i];
        }
        StepParams p;
        p.kernel = uint32_t(Kernel::Pad);
        p.count = uint32_t(elementCount(os));
        p.i[0] = int32_t(xs.size());
        p.i[1] = mode == "reflect" ? 1 : mode == "edge" ? 2 : mode == "wrap" ? 3 : 0;
        for (size_t d = 0; d < xs.size(); ++d) { p.i[8 + d] = int32_t(os[d]); p.i[16 + d] = int32_t(xs[d]); p.i[24 + d] = int32_t(begin[d]); }
        p.f[0] = value;
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[7] = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        emit(p, r);
    }

    void opResize(const Node& n) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() < 3 || xs.size() > 4) fail("input must be rank 3 or 4, got " + shapeText(xs));
        std::vector<double> scales;
        std::vector<int64_t> sizes;
        const bool upsample = n.opType == "Upsample";
        if (upsample || (m_.opset > 0 && m_.opset < 11)) {
            if (has(n, 1)) scales = constValues(n.inputs[1]);
            else for (float f : n.attrFloats("scales")) scales.push_back(f);
        } else {
            if (has(n, 2) && val(n.inputs[2]).count() > 0) scales = constValues(n.inputs[2]);
            if (has(n, 3) && val(n.inputs[3]).count() > 0) sizes = constInts(n.inputs[3]);
        }
        if (n.attr("axes")) fail("axes attribute is not supported");
        Shape os = xs;
        std::vector<double> sc(xs.size(), 1.0);
        for (size_t i = 0; i < xs.size(); ++i) {
            if (!sizes.empty()) { os[i] = sizes[i]; sc[i] = double(sizes[i]) / double(xs[i]); }
            else if (!scales.empty()) { sc[i] = scales[i]; os[i] = int64_t(std::floor(double(xs[i]) * scales[i])); }
        }
        for (size_t i = 0; i + 2 < xs.size(); ++i)
            if (os[i] != xs[i]) fail("only the last two axes may be resized");
        const std::string mode = n.attrString("mode", "nearest");
        std::string coord = n.attrString("coordinate_transformation_mode", upsample || (m_.opset > 0 && m_.opset < 11) ? "asymmetric" : "half_pixel");
        std::string nearest = n.attrString("nearest_mode", upsample || (m_.opset > 0 && m_.opset < 11) ? "floor" : "round_prefer_floor");
        StepParams p;
        p.kernel = uint32_t(Kernel::Resize);
        p.count = uint32_t(elementCount(os));
        if (mode == "nearest") p.i[0] = 0;
        else if (mode == "linear" || mode == "bilinear") p.i[0] = 1;
        else fail("resize mode " + mode + " is not supported");
        static const std::map<std::string, int> kCoord = {{"half_pixel", 0}, {"asymmetric", 1}, {"align_corners", 2},
                                                          {"pytorch_half_pixel", 3}, {"tf_half_pixel_for_nn", 4}};
        static const std::map<std::string, int> kNearest = {{"round_prefer_floor", 0}, {"round_prefer_ceil", 1}, {"floor", 2}, {"ceil", 3}};
        auto c = kCoord.find(coord);
        if (c == kCoord.end()) fail("coordinate_transformation_mode " + coord + " is not supported");
        auto nm = kNearest.find(nearest);
        if (nm == kNearest.end()) fail("nearest_mode " + nearest + " is not supported");
        p.i[1] = c->second;
        p.i[2] = nm->second;
        const bool oneD = xs.size() == 3;
        p.i[4] = oneD ? 1 : int32_t(xs[2]);
        p.i[5] = int32_t(xs.back());
        p.i[6] = oneD ? 1 : int32_t(os[2]);
        p.i[7] = int32_t(os.back());
        p.f[0] = oneD ? 1.f : float(sc[2]);
        p.f[1] = float(sc.back());
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[7] = out(n.outputs[0], os, false);
        emit(p, r);
    }

    void opDepthSpace(const Node& n, bool toSpace) {
        const Shape xs = val(n.inputs[0]).shape;
        if (xs.size() != 4) fail("input must be rank 4");
        const int64_t b = n.attrInt("blocksize", 0);
        if (b <= 0) fail("blocksize missing");
        const int64_t N = xs[0], C = xs[1], H = xs[2], W = xs[3];
        Shape os, region;
        std::vector<int64_t> ss;
        if (toSpace) {
            const int64_t c = C / (b * b);
            os = {N, c, H * b, W * b};
            // output viewed as [N, c, H, b1, W, b2] (contiguous); source index for each
            region = {N, c, H, b, W, b};
            const bool crd = n.attrString("mode", "DCR") == "CRD";
            // input element (n, ch, h, w) with ch = DCR: (b1 * b + b2) * c + cc ; CRD: cc * b * b + b1 * b + b2
            const int64_t sN = C * H * W, sC = H * W, sH = W;
            if (crd) ss = {sN, b * b * sC, sH, b * sC, 1, sC};
            else ss = {sN, sC, sH, b * c * sC, 1, c * sC};
        } else {
            os = {N, C * b * b, H / b, W / b};
            // output viewed as [N, b1, b2, C, H/b, W/b]; input (n, c, h * b + b1, w * b + b2)
            region = {N, b, b, C, H / b, W / b};
            ss = {C * H * W, W, 1, H * W, b * W, b};
        }
        const SlotRef s = in(n.inputs[0]);
        const SlotRef d = out(n.outputs[0], os, val(n.inputs[0]).isInt);
        copy(s, d, region, ss, contiguousStrides(region), 0, 0);
    }

    // ---- quantized operators (NeuralQuant.h) ----------------------------------------------------------------------
    // Constant int32 values stored bit for bit in W.
    std::string bitsConst(const std::string& name, std::vector<int32_t> v) {
        Value c;
        c.shape = {int64_t(v.size())};
        c.isInt = true;
        c.isConst = true;
        c.bitsInt = true;
        c.data.assign(v.begin(), v.end());
        values_[name] = std::move(c);
        return name;
    }
    bool zpUnsigned(const Node& n, size_t k) const {
        if (!n.hasInput(k)) return true;   // no zero point: uint8
        auto it = values_.find(n.inputs[k]);
        if (it == values_.end()) return true;
        if (it->second.init) return it->second.init->type == DType::UInt8;
        return it->second.qUnsigned;
    }

    void opQuantize(const Node& n, bool dequantize) {
        if (folding_) fail("constant quantized tensors must be stored quantized");
        const Value& x = val(n.inputs[0]);
        const Shape xs = x.shape;
        const auto scale = constValues(n.inputs[1]);
        std::vector<double> zp = has(n, 2) ? constValues(n.inputs[2]) : std::vector<double>(scale.size(), 0.0);
        int64_t ax = scale.size() > 1 ? normAxis(n.attrInt("axis", 1), xs.size()) : 0;
        StepParams p;
        p.kernel = uint32_t(Kernel::Quantize);
        p.count = uint32_t(elementCount(xs));
        p.i[0] = dequantize ? 1 : 0;
        p.i[1] = int32_t(scale.size());
        p.i[2] = scale.size() > 1 ? int32_t(elementCount(std::span(xs).subspan(size_t(ax) + 1))) : 1;
        const bool uns = dequantize ? (x.qUnsigned || (x.init && x.init->type == DType::UInt8)) : zpUnsigned(n, 2);
        p.i[3] = uns ? 1 : 0;
        std::vector<double> s2(scale.size());
        for (size_t i = 0; i < scale.size(); ++i) s2[i] = dequantize ? double(float(scale[i])) : double(float(1.0 / scale[i]));
        const std::string sn = n.outputs[0] + "#qscale", zn = n.outputs[0] + "#qzp";
        const int64_t channels = int64_t(s2.size());   // not inside the calls below: argument order is unspecified
        constant(sn, {channels}, std::move(s2), false);
        constant(zn, {channels}, std::move(zp), true);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(sn);
        r[2] = in(zn);
        r[7] = out(n.outputs[0], xs, !dequantize);
        values_[n.outputs[0]].qUnsigned = !dequantize && uns;
        emit(p, r);
    }

    // Multipliers / shifts for a * b / y scales (per column / channel when b is per channel).
    void multipliers(const std::string& base, double sa, const std::vector<double>& sb, double sy) {
        std::vector<int32_t> ms, ns;
        for (double b : sb) {
            const QuantMultiplier q = quantizeMultiplier(sa * b / sy);
            ms.push_back(q.m);
            ns.push_back(q.n);
        }
        bitsConst(base + "#qm", ms);
        bitsConst(base + "#qn", ns);
    }

    void opQMatMul(const Node& n) {
        // inputs: a, a_scale, a_zp, b, b_scale, b_zp, y_scale, y_zp
        const Shape as = val(n.inputs[0]).shape, bs = val(n.inputs[3]).shape;
        if (as.size() < 2 || bs.size() < 2) fail("inputs must be at least 2-D");
        const int64_t M = as[as.size() - 2], K = as.back(), N = bs.back();
        if (bs[bs.size() - 2] != K) fail("inner dimensions differ");
        const Shape ab(as.begin(), as.end() - 2), bb(bs.begin(), bs.end() - 2);
        const Shape batch = broadcastShapes(ab, bb);
        if (batch.size() > 6) fail("batch rank above 6");
        const double sa = constValues(n.inputs[1])[0], sy = constValues(n.inputs[6])[0];
        const auto sb = constValues(n.inputs[4]);
        const int32_t za = int32_t(constValues(n.inputs[2])[0]), zy = int32_t(constValues(n.inputs[7])[0]);
        auto zb = constValues(n.inputs[5]);
        if (sb.size() != 1 && int64_t(sb.size()) != N) fail("b_scale must be a scalar or one value per column");
        if (zb.size() != sb.size()) zb.assign(sb.size(), zb.empty() ? 0.0 : zb[0]);
        Shape os = batch;
        os.push_back(M);
        os.push_back(N);
        StepParams p;
        p.kernel = uint32_t(Kernel::QMatMul);
        p.count = uint32_t(elementCount(os));
        p.i[0] = int32_t(M); p.i[1] = int32_t(N); p.i[2] = int32_t(K); p.i[3] = int32_t(batch.size());
        p.i[4] = za; p.i[5] = zy; p.i[6] = zpUnsigned(n, 7) ? 1 : 0; p.i[7] = sb.size() > 1 ? 1 : 0;
        const auto sta = broadcastStrides(ab, batch), stb = broadcastStrides(bb, batch);
        for (size_t d = 0; d < batch.size(); ++d) {
            p.i[8 + d] = int32_t(batch[d]);
            p.i[16 + d] = int32_t(sta[d] * M * K);
            p.i[24 + d] = int32_t(stb[d] * K * N);
        }
        const std::string base = n.outputs[0];
        multipliers(base, sa, sb, sy);
        const std::string zbn = base + "#qzb";
        constant(zbn, {int64_t(zb.size())}, zb, true);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[3]);
        r[2] = in(zbn);
        r[3] = in(base + "#qm");
        r[4] = in(base + "#qn");
        plan_.multiplyAdds += uint64_t(p.count) * uint64_t(K);
        r[7] = out(n.outputs[0], os, true);
        values_[n.outputs[0]].qUnsigned = p.i[6] != 0;
        emit(p, r);
    }

    void opQConv(const Node& n) {
        // inputs: x, x_scale, x_zp, w, w_scale, w_zp, y_scale, y_zp, B (int32)
        const Shape xs = val(n.inputs[0]).shape, ws = val(n.inputs[3]).shape;
        if (xs.size() < 3 || xs.size() > 4) fail("input must be [N, C, W] or [N, C, H, W]");
        const size_t spatial = xs.size() - 2;
        const Window w = window(n, spatial, xs, n.attrInts("kernel_shape", std::vector<int64_t>(ws.begin() + 2, ws.end())), false);
        const int64_t N = xs[0], C = xs[1], H = spatial == 1 ? 1 : xs[2], W = xs.back(), G = n.attrInt("group", 1), M = ws[0];
        if (ws[1] * G != C) fail("weight does not match the channels / group");
        const int64_t OH = (H + w.pT + w.pB - (w.dH * (w.kH - 1) + 1)) / w.sH + 1;
        const int64_t OW = (W + w.pL + w.pR - (w.dW * (w.kW - 1) + 1)) / w.sW + 1;
        const double sx = constValues(n.inputs[1])[0], sy = constValues(n.inputs[6])[0];
        const auto sw = constValues(n.inputs[4]);
        auto zw = constValues(n.inputs[5]);
        if (sw.size() != 1 && int64_t(sw.size()) != M) fail("w_scale must be a scalar or one value per output channel");
        if (zw.size() != sw.size()) zw.assign(sw.size(), zw.empty() ? 0.0 : zw[0]);
        StepParams p;
        p.kernel = uint32_t(Kernel::QConv);
        p.count = uint32_t(N * M * OH * OW);
        const int64_t v[] = {N, C, H, W, M, OH, OW, w.kH, w.kW, w.sH, w.sW, w.pT, w.pL, w.dH, w.dW, G};
        for (int k = 0; k < 16; ++k) p.i[size_t(k)] = int32_t(v[k]);
        p.i[17] = int32_t(constValues(n.inputs[2])[0]);
        p.i[18] = int32_t(constValues(n.inputs[7])[0]);
        p.i[19] = zpUnsigned(n, 7) ? 1 : 0;
        p.i[20] = sw.size() > 1 ? 1 : 0;
        const std::string base = n.outputs[0];
        multipliers(base, sx, sw, sy);
        const std::string zwn = base + "#qzw";
        constant(zwn, {int64_t(zw.size())}, zw, true);
        std::array<SlotRef, 8> r{};
        r[0] = in(n.inputs[0]);
        r[1] = in(n.inputs[3]);
        if (has(n, 8)) {
            const auto b = constInts(n.inputs[8]);
            std::vector<int32_t> bi(b.begin(), b.end());
            r[2] = in(bitsConst(base + "#qbias", bi));
            p.i[16] = 1;
        }
        r[3] = in(base + "#qm");
        r[4] = in(base + "#qn");
        r[5] = in(zwn);
        plan_.multiplyAdds += uint64_t(p.count) * uint64_t(C / G * w.kH * w.kW);
        r[7] = out(n.outputs[0], spatial == 1 ? Shape{N, M, OW} : Shape{N, M, OH, OW}, true);
        values_[n.outputs[0]].qUnsigned = p.i[19] != 0;
        emit(p, r);
    }

    void opRecurrent(const Node& n, bool gru) {
        if (n.attrInt("layout", 0) != 0) fail("layout 1 is not supported");
        if (n.attr("activations")) {
            const auto& acts = n.attr("activations")->strings;
            const std::vector<std::string> def = gru ? std::vector<std::string>{"Sigmoid", "Tanh"} : std::vector<std::string>{"Sigmoid", "Tanh", "Tanh"};
            for (size_t i = 0; i < acts.size(); ++i)
                if (acts[i] != def[i % def.size()]) fail("custom activations are not supported");
        }
        if (!gru && has(n, 7)) fail("peephole weights are not supported");
        if (has(n, 4)) {
            const Value& sl = val(n.inputs[4]);
            if (!sl.isConst) fail("sequence_lens must be constant");
        }
        const Shape xs = val(n.inputs[0]).shape, ws = val(n.inputs[1]).shape;
        const int64_t T = xs[0], B = xs[1], I = xs[2], D = ws[0], H = n.attrInt("hidden_size", ws[1] / (gru ? 3 : 4));
        const std::string dir = n.attrString("direction", "forward");
        if ((dir == "bidirectional") != (D == 2)) fail("direction does not match the weight shape");
        if (has(n, 4))
            for (int64_t L : constInts(n.inputs[4]))
                if (L != T) fail("sequence_lens shorter than the sequence are not supported");
        const SlotRef X = in(n.inputs[0]), W = in(n.inputs[1]), R = in(n.inputs[2]);
        SlotRef Bias{};
        if (has(n, 3)) Bias = in(n.inputs[3]);
        const std::string yName = n.outputs.size() > 0 && !n.outputs[0].empty() ? n.outputs[0] : n.name + "#Y";
        const SlotRef Y = out(yName, {T, D, B, H}, false);
        const uint32_t BH = uint32_t(B * H);
        const uint32_t stateSize = gru ? BH : 2 * BH;
        std::vector<SlotRef> finalState;
        for (int64_t d = 0; d < D; ++d) {
            SlotRef S[2] = {scratch(stateSize), scratch(stateSize)};
            const SlotRef resetScratch = gru ? scratch(BH) : SlotRef{};
            // initial h (and c)
            auto init = [&](size_t input, uint32_t at) {
                if (has(n, input)) copy(in(n.inputs[input]), S[0].at(at), {int64_t(BH)}, {1}, {1}, d * int64_t(BH), 0);
                else {
                    const std::string zn = n.name + "#zero";
                    if (!values_.count(zn)) constant(zn, {}, {0.0}, false);
                    copy(in(zn), S[0].at(at), {int64_t(BH)}, {0}, {1}, 0, 0);
                }
            };
            init(5, 0);
            if (!gru) init(6, BH);
            const bool reverse = dir == "reverse" || (dir == "bidirectional" && d == 1);
            int cur = 0;
            for (int64_t s = 0; s < T; ++s) {
                const int64_t t = reverse ? T - 1 - s : s;
                StepParams p;
                p.kernel = uint32_t(gru ? Kernel::GruStep : Kernel::LstmStep);
                p.count = BH;
                p.i[0] = int32_t(t); p.i[1] = int32_t(B); p.i[2] = int32_t(I); p.i[3] = int32_t(H);
                p.i[4] = int32_t(d); p.i[5] = int32_t(D); p.i[6] = has(n, 3) ? 1 : 0;
                p.i[7] = gru ? int32_t(n.attrInt("linear_before_reset", 0)) : int32_t(n.attrInt("input_forget", 0));
                p.f[0] = n.attrFloat("clip", 0.f);
                std::array<SlotRef, 8> r{};
                r[0] = X; r[1] = W; r[2] = R; r[3] = Bias;
                r[4] = S[cur];
                r[5] = gru ? resetScratch : S[cur].at(BH);
                r[6] = S[1 - cur];
                r[7] = Y;
                if (gru && !p.i[7]) {   // phase 0: r (.) h_prev into the scratch
                    StepParams p0 = p;
                    p0.i[8] = 0;
                    emit(p0, r);
                }
                p.i[8] = 1;
                emit(p, r);
                plan_.multiplyAdds += uint64_t(BH) * uint64_t((gru ? 3 : 4) * (I + H));
                cur = 1 - cur;
            }
            finalState.push_back(S[cur]);
        }
        auto stateOut = [&](size_t k, uint32_t at) {
            if (n.outputs.size() <= k || n.outputs[k].empty()) return;
            const SlotRef o = out(n.outputs[k], {D, B, H}, false);
            for (int64_t d = 0; d < D; ++d) copy(finalState[size_t(d)].at(at), o, {int64_t(BH)}, {1}, {1}, 0, d * int64_t(BH));
        };
        stateOut(1, 0);
        if (!gru) stateOut(2, BH);
    }
};

}  // namespace

bool planModel(const NeuralModel& model, const SessionOptions& options, NeuralPlan& out, std::string& error, bool* dataDependent) {
    out = NeuralPlan{};
    if (dataDependent) *dataDependent = false;
    try {
        auto planner = std::make_unique<Planner>(model, options, out);
        planner->run();
    } catch (const NeedsData& e) {
        if (dataDependent) *dataDependent = true;
        error = std::string("SYNAPSE: shapes depend on input values (") + e.what() + "); plan with planModelFor or run a session";
        out = NeuralPlan{};
        return false;
    } catch (const std::exception& e) {
        error = std::string("SYNAPSE: ") + e.what();
        out = NeuralPlan{};
        return false;
    }
    return true;
}

bool planModelFor(const NeuralModel& model, const SessionOptions& options, const std::vector<std::vector<float>>& inputs,
                  NeuralPlan& out, std::string& error) {
    out = NeuralPlan{};
    try {
        auto planner = std::make_unique<Planner>(model, options, out, &inputs);
        planner->run();
    } catch (const std::exception& e) {
        error = std::string("SYNAPSE: ") + e.what();
        out = NeuralPlan{};
        return false;
    }
    return true;
}

NeuralSession::NeuralSession() = default;
NeuralSession::~NeuralSession() {
    if (device_) device_->waitForSubmittedGpuWork();
    gpu_.reset();
    cache_.clear();
}

namespace {
std::vector<NeuralSession::StepGroup> groupsOf(const NeuralPlan& plan) {
    std::vector<NeuralSession::StepGroup> groups;
    for (uint32_t i = 0; i < plan.steps.size(); ++i) {
        const char* id = kernelTwinId(Kernel(plan.steps[i].kernel));
        const int twin = *id ? compute::computeTwinIndex(id) : -1;
        if (groups.empty() || groups.back().twin != twin) groups.push_back({i, i + 1, twin});
        else groups.back().end = i + 1;
    }
    return groups;
}

uint64_t ioBytes(const std::vector<PlanIo>& ios) {
    uint64_t bytes = 0;
    for (const PlanIo& io : ios)
        if (!(io.slot & kSlotConst)) bytes += uint64_t(io.count()) * sizeof(float);
    return bytes;
}

bool sameBits(const float* a, const std::vector<float>& b) { return std::memcmp(a, b.data(), b.size() * sizeof(float)) == 0; }
}  // namespace

bool NeuralSession::adopt(NeuralPlan&& plan, std::string& error) {
    gpu_.reset();
    plan_ = std::move(plan);
    arena_.assign(plan_.arenaSize, 0.f);
    groups_ = groupsOf(plan_);
    if (options_.backend != Backend::Cpu) {
        if (options_.device && GpuNeuralKernels::supported(*options_.device)) {
            auto runner = std::make_unique<GpuNeuralRunner>();
            if (runner->initialize(*options_.device, plan_)) {
                gpu_ = std::move(runner);
                device_ = options_.device;
            }
        }
        if (!gpu_ && options_.backend == Backend::Gpu) {
            error = options_.device ? "SYNAPSE: the GPU kernels could not be created on this device: " + options_.device->lastError()
                                    : "SYNAPSE: Backend::Gpu needs SessionOptions::device";
            return false;
        }
    }
    return true;
}

bool NeuralSession::create(const NeuralModel& model, const SessionOptions& options, std::string& error) {
    return createShared(model, nullptr, options, error);
}

bool NeuralSession::create(std::shared_ptr<const NeuralModel> model, const SessionOptions& options, std::string& error) {
    if (!model) { error = "SYNAPSE: no model"; return false; }
    const NeuralModel& m = *model;
    return createShared(m, std::move(model), options, error);
}

bool NeuralSession::createShared(const NeuralModel& model, std::shared_ptr<const NeuralModel> shared, const SessionOptions& options,
                                 std::string& error) {
    if (device_) device_->waitForSubmittedGpuWork();
    valid_ = false;
    gpu_.reset();
    cache_.clear();
    device_ = nullptr;
    groups_.clear();
    plan_ = NeuralPlan{};
    arena_.clear();
    dynamic_ = false;
    plansMade_ = 0;
    model_.reset();
    stage_.clear();
    stageIo_.clear();
    options_ = options;
    profiler_ = options.profiler;
    NeuralPlan plan;
    bool dataDependent = false;
    if (!planModel(model, options, plan, error, &dataDependent)) {
        if (!dataDependent) return false;
        // Shapes depend on values: plan at run() for the actual inputs. Input shapes are known now.
        error.clear();
        dynamic_ = true;
        model_ = shared ? std::move(shared) : std::make_shared<NeuralModel>(model);
        for (const ValueInfo& vi : model.inputs) {
            Shape s = vi.shape;
            for (const auto& [name, given] : options.inputShapes)
                if (name == vi.name) s = given;
            for (int64_t& d : s)
                if (d < 0) d = options.defaultDim;
            stageIo_.push_back({vi.name, s, vi.type, 0});
            stage_.emplace_back(size_t(elementCount(s)), 0.f);
        }
        if (options.backend != Backend::Cpu) {
            if (options.device && GpuNeuralKernels::supported(*options.device)) device_ = options.device;
            else if (options.backend == Backend::Gpu) {
                error = options.device ? "SYNAPSE: the GPU kernels are not supported on this device" : "SYNAPSE: Backend::Gpu needs SessionOptions::device";
                return false;
            }
        }
        valid_ = true;
        return true;
    }
    if (!adopt(std::move(plan), error)) return false;
    valid_ = true;
    return true;
}

// CPU run of the current plan with its guards. 1 done, 0 a guard did not hold.
static int runPlanCpu(const NeuralPlan& plan, std::vector<float>& arena, const std::vector<NeuralSession::StepGroup>& groups,
                      compute::ComputeProfiler* profiler, WorkerPool* pool) {
    const StepMemory<float> mem{plan.weights.data(), arena.data()};
    size_t g = 0;
    auto guardsHold = [&](uint32_t step) {
        for (; g < plan.guards.size() && plan.guards[g].step <= step; ++g)
            if (!sameBits(arena.data() + plan.guards[g].slot, plan.guards[g].values)) return false;
        return true;
    };
    const bool profiled = profiler && profiler->active();
    if (plan.guards.empty() && !profiled) {
        for (const StepParams& p : plan.steps) runStepCpu(p, mem, pool);
        return 1;
    }
    for (const NeuralSession::StepGroup& grp : groups) {
        std::optional<compute::ComputeScope> scope;
        if (profiled && grp.twin >= 0) scope.emplace(profiler, grp.twin, compute::ComputePath::Cpu);
        for (uint32_t i = grp.first; i < grp.end; ++i) {
            if (!guardsHold(i)) return 0;
            runStepCpu(plan.steps[i], mem, pool);
        }
    }
    return guardsHold(uint32_t(plan.steps.size())) ? 1 : 0;
}

bool NeuralSession::runCpu() {
    if (!valid_) return false;
    if (dynamic_) {
        auto keep = std::move(gpu_);   // plan and run on the CPU for this call
        Backend saved = options_.backend;
        options_.backend = Backend::Cpu;
        const bool ok = runDynamic();
        options_.backend = saved;
        if (!gpu_) gpu_ = std::move(keep);
        return ok;
    }
    return runPlanCpu(plan_, arena_, groups_, profiler_, options_.workers) == 1;
}

bool NeuralSession::encodeGpu() {
    if (!valid_ || !gpu_ || !device_) return false;
    if (!plan_.guards.empty() || dynamic_) { lastError_ = "SYNAPSE: shapes of this model depend on data; use run()"; return false; }
    for (const PlanIo& io : plan_.inputs) gpu_->writeInput(*device_, io.slot, arena_.data() + io.slot, io.count());
    bool ok = true;
    if (!profiler_ || !profiler_->active()) {
        ok = gpu_->encode(*device_, plan_);
    } else {
        // One host + GPU timestamp scope per kernel family run; the input upload is counted on the first one.
        bool first = true;
        for (const StepGroup& g : groups_) {
            if (g.twin < 0) { ok = gpu_->encode(*device_, plan_, g.first, g.end); }
            else {
                compute::GpuComputeScope<gfx::Device> scope(profiler_, g.twin, *device_);
                if (first) scope.transfer(ioBytes(plan_.inputs), 0);
                first = false;
                ok = gpu_->encode(*device_, plan_, g.first, g.end);
            }
            if (!ok) break;
        }
    }
    if (!ok) { lastError_ = "SYNAPSE: GPU encode failed: " + device_->lastError(); return false; }
    return true;
}

bool NeuralSession::fetchGpu() {
    if (!valid_ || !gpu_ || !device_) return false;
    if (!gpu_->readOutputs(*device_, readback_)) { lastError_ = "SYNAPSE: GPU read-back failed: " + device_->lastError(); return false; }
    if (profiler_ && profiler_->active() && !groups_.empty() && groups_.back().twin >= 0)
        profiler_->addTransfer(groups_.back().twin, 0, uint64_t(readback_.size()) * sizeof(float));
    for (const PlanIo& io : plan_.outputs)
        if (!(io.slot & kSlotConst)) std::copy_n(readback_.data() + io.slot, io.count(), arena_.data() + io.slot);
    return true;
}

// Current plan on the chosen backend, checking its guards. GPU: one frame per stretch between guard steps, the guards
// are read back with the outputs prefix (guarded buffers are placed there).
int NeuralSession::execute() {
    if (!gpu_ || options_.backend == Backend::Cpu) return runPlanCpu(plan_, arena_, groups_, profiler_, options_.workers);
    std::vector<uint32_t> cuts;
    for (const PlanGuard& g : plan_.guards)
        if (cuts.empty() || cuts.back() != g.step) cuts.push_back(g.step);
    cuts.push_back(uint32_t(plan_.steps.size()));
    uint32_t from = 0;
    size_t gi = 0;
    for (uint32_t cut : cuts) {
        device_->beginFrame(8, 8);
        if (from == 0)
            for (const PlanIo& io : plan_.inputs) gpu_->writeInput(*device_, io.slot, arena_.data() + io.slot, io.count());
        const bool encoded = gpu_->encode(*device_, plan_, from, cut);
        device_->endFrame();
        if (!encoded || !device_->waitForSubmittedGpuWork() || !device_->gpuHealthy()) {
            lastError_ = "SYNAPSE: GPU work failed: " + device_->lastError();
            return -1;
        }
        if (!gpu_->readOutputs(*device_, readback_)) { lastError_ = "SYNAPSE: GPU read-back failed: " + device_->lastError(); return -1; }
        for (; gi < plan_.guards.size() && plan_.guards[gi].step <= cut; ++gi) {
            const PlanGuard& g = plan_.guards[gi];
            if (g.slot + g.values.size() > readback_.size() || !sameBits(readback_.data() + g.slot, g.values)) return 0;
        }
        from = cut;
    }
    for (const PlanIo& io : plan_.outputs)
        if (!(io.slot & kSlotConst)) std::copy_n(readback_.data() + io.slot, io.count(), arena_.data() + io.slot);
    return 1;
}

void NeuralSession::swapCurrent(Planned& p) {
    std::swap(plan_, p.plan);
    std::swap(arena_, p.arena);
    std::swap(gpu_, p.gpu);
    std::swap(groups_, p.groups);
}

bool NeuralSession::runDynamic() {
    auto load = [&] {
        for (size_t i = 0; i < plan_.inputs.size() && i < stage_.size(); ++i)
            std::copy_n(stage_[i].begin(), std::min<size_t>(stage_[i].size(), plan_.inputs[i].count()), arena_.begin() + plan_.inputs[i].slot);
    };
    const bool cpu = options_.backend == Backend::Cpu;
    auto attempt = [&]() -> int {
        if (cpu) return runPlanCpu(plan_, arena_, groups_, profiler_, options_.workers);
        return execute();
    };
    if (plansMade_ > 0) {
        load();
        int r = attempt();
        if (r < 0) return false;
        if (r == 1) return true;
        for (Planned& c : cache_) {
            swapCurrent(c);
            load();
            r = attempt();
            if (r < 0) return false;
            if (r == 1) return true;
        }
    }
    NeuralPlan plan;
    std::string error;
    if (!planModelFor(*model_, options_, stage_, plan, error)) { lastError_ = error; return false; }
    if (plansMade_ > 0) {
        cache_.insert(cache_.begin(), Planned{});
        swapCurrent(cache_.front());
        if (cache_.size() + 1 > std::max<uint32_t>(options_.maxPlans, 1)) cache_.resize(std::max<uint32_t>(options_.maxPlans, 1) - 1);
    }
    if (!adopt(std::move(plan), error)) { lastError_ = error; return false; }
    ++plansMade_;
    load();
    const int r = attempt();
    if (r == 1) return true;
    if (r == 0 && !cpu && runPlanCpu(plan_, arena_, groups_, profiler_, options_.workers) == 1) return true;   // GPU rounding moved a guarded value
    if (r == 0) lastError_ = "SYNAPSE: a data-dependent value changed between planning and running";
    return false;
}

bool NeuralSession::run() {
    if (!valid_) return false;
    if (dynamic_) return runDynamic();
    if (!gpu_) return runCpu();
    device_->beginFrame(8, 8);
    const bool encoded = encodeGpu();
    device_->endFrame();
    // A synchronous run blocks the caller while it waits and reads back: count that on the last family's row.
    const bool timed = profiler_ && profiler_->active() && !groups_.empty() && groups_.back().twin >= 0;
    const auto start = std::chrono::steady_clock::now();
    if (!device_->waitForSubmittedGpuWork() || !device_->gpuHealthy()) { lastError_ = "SYNAPSE: GPU work failed: " + device_->lastError(); return false; }
    const bool fetched = encoded && fetchGpu();
    if (timed)
        profiler_->addHostTime(groups_.back().twin, compute::ComputePath::Gpu,
                               uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()));
    return fetched;
}

std::span<float> NeuralSession::input(std::string_view name) {
    if (dynamic_) {
        for (size_t i = 0; i < stageIo_.size(); ++i)
            if (stageIo_[i].name == name) return stage_[i];
        return {};
    }
    for (const PlanIo& io : plan_.inputs)
        if (io.name == name) return std::span<float>(arena_).subspan(io.slot, io.count());
    return {};
}

std::span<const float> NeuralSession::output(std::string_view name) const {
    for (const PlanIo& io : plan_.outputs)
        if (io.name == name) {
            if (io.slot & kSlotConst) return std::span<const float>(plan_.weights).subspan(io.slot & ~kSlotConst, io.count());
            return std::span<const float>(arena_).subspan(io.slot, io.count());
        }
    return {};
}

const Shape* NeuralSession::inputShape(std::string_view name) const {
    for (const PlanIo& io : dynamic_ ? stageIo_ : plan_.inputs)
        if (io.name == name) return &io.shape;
    return nullptr;
}

const Shape* NeuralSession::outputShape(std::string_view name) const {
    for (const PlanIo& io : plan_.outputs)
        if (io.name == name) return &io.shape;
    return nullptr;
}

}  // namespace aiverse::neural
