// SYNAPSE (engine/neural) CPU tests: ONNX reader, planner and CPU reference kernels against onnxruntime outputs
// recorded in tests/neural/fixtures (tools/neural/make_fixtures.py), plus reader / planner unit checks.
#include "engine/neural/NeuralSession.h"
#include "engine/neural/OnnxReader.h"
#include "engine/compute/ComputeProfile.h"
#include "engine/core/WorkerPool.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace aiverse::neural;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::cout << "FAIL: " << what << '\n'; }
}

struct RefTensor { uint32_t kind; std::string name; Shape shape; std::vector<float> data; };

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

std::vector<RefTensor> readRef(const std::string& path) {
    const auto b = readFile(path);
    size_t p = 0;
    auto u32 = [&] { uint32_t v; std::memcpy(&v, b.data() + p, 4); p += 4; return v; };
    auto i64 = [&] { int64_t v; std::memcpy(&v, b.data() + p, 8); p += 8; return v; };
    std::vector<RefTensor> out(u32());
    for (RefTensor& t : out) {
        t.kind = u32();
        const uint32_t n = u32();
        t.name.assign(reinterpret_cast<const char*>(b.data() + p), n);
        p += n;
        const uint32_t r = u32();
        for (uint32_t i = 0; i < r; ++i) t.shape.push_back(i64());
        t.data.resize(size_t(elementCount(t.shape)));
        std::memcpy(t.data.data(), b.data() + p, t.data.size() * 4);
        p += t.data.size() * 4;
    }
    return out;
}

// |cpu - ort| <= atol + rtol |ort|; ORT uses exact erf / fused kernels, SYNAPSE its own fixed-order float math.
constexpr float kAtol = 2e-5f, kRtol = 2e-4f;

// Per-output absolute tolerance override (quantized outputs: onnxruntime requantizes with a float multiplier, SYNAPSE with
// an integer one, so one 8-bit step of difference is allowed).
std::map<std::string, double> gAtol;
size_t gMismatchAllowed = 0;

void runFixture(const std::string& dir, const std::string& name, bool fuse = true, bool deterministic = false) {
    NeuralModel model;
    std::string error;
    if (!loadOnnx(readFile(dir + "/" + name + ".onnx"), model, error)) { check(false, name + ": " + error); return; }
    const auto ref = readRef(dir + "/" + name + ".ref");
    SessionOptions opt;
    opt.fuseActivations = fuse;
    opt.deterministic = deterministic;
    for (const RefTensor& t : ref)
        if (t.kind == 0) opt.inputShapes.push_back({t.name, t.shape});
    NeuralSession s;
    if (!s.create(model, opt, error)) { check(false, name + ": " + error); return; }
    for (const RefTensor& t : ref)
        if (t.kind == 0) {
            auto in = s.input(t.name);
            check(in.size() == t.data.size(), name + ": input size " + t.name);
            std::copy(t.data.begin(), t.data.end(), in.begin());
        }
    s.run();
    double worst = 0;
    for (const RefTensor& t : ref) {
        if (t.kind != 1) continue;
        const Shape* shape = s.outputShape(t.name);
        if (!shape) { check(false, name + ": missing output " + t.name); continue; }
        check(*shape == t.shape, name + ": shape of " + t.name);
        const auto out = s.output(t.name);
        if (out.size() != t.data.size()) continue;
        const auto ov = gAtol.find(t.name);
        size_t mismatches = 0;
        for (size_t i = 0; i < out.size(); ++i) {
            const double err = std::fabs(double(out[i]) - double(t.data[i]));
            worst = std::max(worst, err);
            const bool ok = ov != gAtol.end() ? err <= ov->second : err <= kAtol + kRtol * std::fabs(t.data[i]);
            if (!ok && ++mismatches <= gMismatchAllowed) continue;
            if (!ok) {
                check(false, name + ": " + t.name + "[" + std::to_string(i) + "] = " + std::to_string(out[i]) + ", onnxruntime " + std::to_string(t.data[i]));
                break;
            }
        }
    }
    const NeuralPlan& p = s.plan();
    std::printf("  %-18s steps %4zu  arena %7u floats  weights %7zu  folded %2u  fused %u  max err %.2e%s\n", name.c_str(), p.steps.size(),
                p.arenaSize, p.weights.size(), p.foldedNodes, p.fusedActivations, worst, fuse ? "" : "  (no fusion)");
}

void readerTests() {
    // build a model in code, save, load back, run
    NeuralModel m;
    m.opset = 17;
    m.inputs.push_back({"x", DType::Float, {-1, 3}, {"batch", ""}});
    m.outputs.push_back({"y", DType::Float, {-1, 2}, {}});
    TensorData w;
    w.name = "w";
    w.shape = {3, 2};
    w.floats = {1, 2, 3, 4, 5, 6};
    m.initializers.push_back(w);
    Node mm;
    mm.opType = "MatMul";
    mm.inputs = {"x", "w"};
    mm.outputs = {"t"};
    Node relu;
    relu.opType = "Relu";
    relu.inputs = {"t"};
    relu.outputs = {"y"};
    m.nodes = {mm, relu};
    const auto bytes = saveOnnx(m);
    NeuralModel back;
    std::string error;
    check(loadOnnx(bytes, back, error), "round trip load: " + error);
    check(back.nodes.size() == 2 && back.initializers.size() == 1 && back.inputs.size() == 1, "round trip structure");
    check(back.inputs[0].shape == Shape({-1, 3}) && back.inputs[0].dimNames[0] == "batch", "round trip symbolic dim");
    SessionOptions opt;
    opt.inputShapes = {{"x", {2, 3}}};
    NeuralSession s;
    check(s.create(back, opt, error), "round trip plan: " + error);
    const float x[] = {1, 0, -1, -1, -1, -1};
    std::copy(x, x + 6, s.input("x").begin());
    s.run();
    const auto y = s.output("y");
    // [1,0,-1] x w = [1-5, 2-6] = [-4,-4] -> relu 0 ; [-1,-1,-1] x w = [-9,-12] -> 0
    check(y.size() == 4 && y[0] == 0 && y[1] == 0 && y[2] == 0 && y[3] == 0, "round trip values");
    check(s.plan().fusedActivations == 1 && s.plan().steps.size() == 1, "Relu fused into MatMul");
    // unsupported operators are listed together
    NeuralModel bad = m;
    Node a, b2;
    a.opType = "NonMaxSuppression"; a.inputs = {"x"}; a.outputs = {"q"};
    b2.opType = "Einsum"; b2.inputs = {"x"}; b2.outputs = {"r"};
    bad.nodes.push_back(a);
    bad.nodes.push_back(b2);
    NeuralSession s2;
    check(!s2.create(bad, opt, error) && error.find("NonMaxSuppression") != std::string::npos && error.find("Einsum") != std::string::npos,
          "unsupported list: " + error);
    // garbage is refused, not crashed on
    const std::vector<uint8_t> junk = {0x0a, 0xff, 0xff, 0xff, 0xff, 0x0f, 1, 2};
    NeuralModel j;
    check(!loadOnnx(junk, j, error), "junk refused");
    // wrong fixed dimension is refused
    NeuralSession s3;
    SessionOptions wrong;
    wrong.inputShapes = {{"x", {2, 4}}};
    check(!s3.create(back, wrong, error), "fixed dimension mismatch refused");
}

void arenaReuseTest() {
    // a chain of 6 pointwise ops on [1024]: intermediate tensors must reuse the arena
    NeuralModel m;
    m.opset = 17;
    m.inputs.push_back({"x", DType::Float, {1024}, {}});
    std::string prev = "x";
    for (int i = 0; i < 6; ++i) {
        Node n;
        n.opType = i % 2 ? "Sigmoid" : "Tanh";
        n.inputs = {prev};
        n.outputs = {"v" + std::to_string(i)};
        prev = n.outputs[0];
        m.nodes.push_back(n);
    }
    m.outputs.push_back({prev, DType::Float, {1024}, {}});
    NeuralSession s;
    std::string error;
    check(s.create(m, {}, error), "chain plan: " + error);
    check(s.plan().arenaSize <= 4 * 1024, "arena reuse: " + std::to_string(s.plan().arenaSize) + " floats for a 6-op chain");
    std::fill(s.input("x").begin(), s.input("x").end(), 0.5f);
    s.run();
    float v = 0.5f;
    for (int i = 0; i < 6; ++i) v = i % 2 ? 1.f / (1.f + std::exp(-v)) : std::tanh(v);
    check(std::fabs(s.output(prev)[1023] - v) < 1e-6f, "chain value");
    check(std::fabs(s.input("x")[0] - 0.5f) < 1e-9f, "input not overwritten");
}

// saveOnnx keeps integer element types: a quantized model written back is about as small as the original, its
// initializers have the same types and values, and it runs to the same bits.
void quantRoundTrip(const std::string& dir) {
    const auto orig = readFile(dir + "/quant_policy.onnx");
    NeuralModel a, b;
    std::string error;
    check(loadOnnx(orig, a, error), "quant_policy: " + error);
    const auto saved = saveOnnx(a);
    check(loadOnnx(saved, b, error), "quant_policy saved: " + error);
    check(a.initializers.size() == b.initializers.size(), "initializer count");
    size_t int8s = 0;
    for (size_t i = 0; i < a.initializers.size() && i < b.initializers.size(); ++i) {
        const TensorData &x = a.initializers[i], &y = b.initializers[i];
        check(x.type == y.type && x.shape == y.shape && x.ints == y.ints && x.floats == y.floats, "initializer " + x.name + " changed");
        int8s += (x.type == DType::Int8 || x.type == DType::UInt8) ? size_t(x.count()) : 0;
    }
    check(int8s > 0, "quant_policy has 8-bit weights");
    check(saved.size() < orig.size() + orig.size() / 4, "saved quantized model " + std::to_string(saved.size()) + " bytes, original " +
                                                            std::to_string(orig.size()));
    SessionOptions o;
    o.deterministic = true;
    NeuralSession sa, sb;
    check(sa.create(a, o, error) && sb.create(b, o, error), "plan: " + error);
    for (const PlanIo& io : sa.plan().inputs) {
        auto x = sa.input(io.name), y = sb.input(io.name);
        for (size_t i = 0; i < x.size(); ++i) x[i] = y[i] = float(int(i % 11) - 5) / 5.f;
    }
    sa.run();
    sb.run();
    for (const PlanIo& io : sa.plan().outputs)
        check(std::memcmp(sa.output(io.name).data(), sb.output(io.name).data(), sa.output(io.name).size() * 4) == 0,
              "saved model output " + io.name);
    std::cout << "  saveOnnx int types " << int8s << " 8-bit weights kept, " << saved.size() << " bytes (original " << orig.size() << ")\n";
}

// Data-dependent shapes: one session, inputs a (T = 14) then b (T = 20) then a again. Each output matches onnxruntime;
// the second a comes from the plan cache (two plans made).
void dynamicTest(const std::string& dir) {
    NeuralModel m;
    std::string error;
    check(loadOnnx(readFile(dir + "/dyn_len_a.onnx"), m, error), "dyn_len: " + error);
    NeuralPlan plain;
    bool dd = false;
    check(!planModel(m, {}, plain, error, &dd) && dd, "dyn_len is reported as data-dependent: " + error);
    NeuralSession s;
    check(s.create(m, {}, error) && s.dataDependent(), "dyn_len session: " + error);
    for (const char* set : {"a", "b", "a"}) {
        const auto ref = readRef(dir + "/dyn_len_" + set + ".ref");
        for (const RefTensor& t : ref)
            if (t.kind == 0) {
                auto in = s.input(t.name);
                check(in.size() == t.data.size(), std::string("dyn_len input ") + t.name);
                std::copy(t.data.begin(), t.data.end(), in.begin());
            }
        check(s.run(), std::string("dyn_len ") + set + " run: " + s.lastError());
        double worst = 0;
        for (const RefTensor& t : ref) {
            if (t.kind != 1) continue;
            const Shape* shape = s.outputShape(t.name);
            check(shape && *shape == t.shape, std::string("dyn_len ") + set + " shape of " + t.name);
            const auto out = s.output(t.name);
            if (out.size() != t.data.size()) continue;
            for (size_t i = 0; i < out.size(); ++i) {
                const double err = std::fabs(double(out[i]) - double(t.data[i]));
                worst = std::max(worst, err);
                if (err > kAtol + kRtol * std::fabs(t.data[i])) {
                    check(false, std::string("dyn_len ") + set + ": " + t.name + "[" + std::to_string(i) + "]");
                    break;
                }
            }
        }
        std::printf("  dyn_len_%s          T %3lld  guards %zu  plans made %u  max err %.2e\n", set,
                    (long long)(s.outputShape("y") ? (*s.outputShape("y"))[2] : -1), s.plan().guards.size(), s.plansMade(), worst);
    }
    check(s.plansMade() == 2, "the third run reuses the first plan, plans made " + std::to_string(s.plansMade()));
}

// CPU fast paths (convolution rows and channel blocks, matrix rows, pointwise runs, worker pool) against the per-element reference loop: bit-identical outputs.
void fastPathTest(const std::string& dir) {
    aiverse::WorkerPool pool(aiverse::WorkerPool::recommendedWorkers(3));   // none on WebAssembly
    for (const char* name : {"cnn_pose", "conv1d_vocoder", "image_ops", "attention_block", "reduce_pointwise", "stft_atan"}) {
        NeuralModel m;
        std::string error;
        check(loadOnnx(readFile(dir + "/" + name + ".onnx"), m, error), name + error);
        const auto ref = readRef(dir + "/" + std::string(name) + ".ref");
        SessionOptions o;
        o.workers = &pool;
        for (const RefTensor& t : ref)
            if (t.kind == 0) o.inputShapes.push_back({t.name, t.shape});
        NeuralSession s;
        check(s.create(m, o, error), name + error);
        for (const RefTensor& t : ref)
            if (t.kind == 0) std::copy(t.data.begin(), t.data.end(), s.input(t.name).begin());
        std::vector<float> a(s.arena().begin(), s.arena().end());
        s.run();
        const StepMemory<float> mem{s.plan().weights.data(), a.data()};
        for (const StepParams& p : s.plan().steps) runStep(p, mem);
        for (const PlanIo& io : s.plan().outputs)
            if (!(io.slot & kSlotConst))
                check(std::memcmp(a.data() + io.slot, s.output(io.name).data(), io.count() * 4) == 0,
                      std::string(name) + ": fast path differs from the reference on " + io.name);
    }
    std::printf("  fast CPU path       conv / matmul / pointwise rows + %zu lanes bit-identical to the per-element reference\n", pool.lanes());
}

// RandomNormalLike / RandomUniformLike: counter-based, same numbers on every run for one seed, other numbers for
// another seed, right moments.
// STFT of a real signal: the DC and Nyquist imaginary parts are exactly 0 as in an FFT (Kokoro's phase, torch.angle,
// tells +0 from a tiny negative number; sin(pi) in double is 1.2e-16 and once made the vocoder buzz at 4.8 kHz).
void stftExactTest() {
    NeuralModel m;
    m.opset = 17;
    m.inputs.push_back({"x", DType::Float, {2, 125}, {}});
    TensorData step{"step", DType::Int64, {}, {}, {5}};
    TensorData win{"win", DType::Float, {20}, {}, {}};
    for (int i = 0; i < 20; ++i) win.floats.push_back(0.5f - 0.5f * std::cos(6.2831853f * float(i) / 20.f));
    m.initializers = {step, win};
    Node n;
    n.opType = "STFT";
    n.inputs = {"x", "step", "win"};
    n.outputs = {"y"};
    m.nodes = {n};
    m.outputs.push_back({"y", DType::Float, {}, {}});
    std::string error;
    NeuralSession s;
    check(s.create(m, SessionOptions{}, error), "stft exact: " + error);
    auto in = s.input("x");
    for (size_t i = 0; i < in.size(); ++i) in[i] = std::sin(float(i) * 0.37f) + 0.25f * std::cos(float(i) * 2.9f) + 0.1f;
    s.run();
    const auto y = s.output("y");   // [2, 22, 11, 2]
    size_t bad = 0;
    for (size_t f = 0; f < y.size() / 22; ++f) bad += (y[f * 22 + 1] != 0.f) + (y[f * 22 + 21] != 0.f);
    check(y.size() == 2 * 22 * 22 && bad == 0, "stft exact: DC / Nyquist imaginary parts not exactly 0 (" + std::to_string(bad) + ")");
}

void randomTest() {
    auto make = [](const char* op) {
        NeuralModel m;
        m.opset = 17;
        m.inputs.push_back({"x", DType::Float, {100, 200}, {}});
        Node r;
        r.opType = op;
        r.inputs = {"x"};
        r.outputs = {"y"};
        Attribute a;
        a.name = std::string(op) == "RandomNormalLike" ? "scale" : "high";
        a.kind = Attribute::Kind::Float;
        a.f = 2.f;
        r.attributes.push_back(a);
        m.nodes = {r};
        m.outputs.push_back({"y", DType::Float, {}, {}});
        return m;
    };
    for (const char* op : {"RandomNormalLike", "RandomUniformLike"}) {
        const NeuralModel m = make(op);
        std::string error;
        SessionOptions o;
        NeuralSession a, b, c;
        check(a.create(m, o, error) && b.create(m, o, error), std::string(op) + ": " + error);
        o.seed = 7;
        check(c.create(m, o, error), error);
        a.run(); b.run(); c.run();
        const auto ya = a.output("y"), yb = b.output("y"), yc = c.output("y");
        double sum = 0, sq = 0;
        size_t same = 0;
        for (size_t i = 0; i < ya.size(); ++i) { sum += ya[i]; sq += double(ya[i]) * ya[i]; same += ya[i] == yc[i]; }
        const double mean = sum / double(ya.size()), var = sq / double(ya.size()) - mean * mean;
        check(std::memcmp(ya.data(), yb.data(), ya.size() * 4) == 0, std::string(op) + ": two runs differ");
        check(same < ya.size() / 100, std::string(op) + ": another seed gives the same numbers");
        const bool normal = std::string(op) == "RandomNormalLike";
        const double wantMean = normal ? 0.0 : 1.0, wantVar = normal ? 4.0 : 4.0 / 12.0;
        check(std::fabs(mean - wantMean) < 0.05 && std::fabs(var - wantVar) < 0.05 * wantVar,
              std::string(op) + ": mean " + std::to_string(mean) + " variance " + std::to_string(var));
        std::printf("  %-18s 20000 samples  mean %.4f  variance %.4f (expected %.4f, %.4f)\n", op, mean, var, wantMean, wantVar);
    }
}

// Compute Profiler rows on the CPU path: one call per run of consecutive steps of one kernel family, same results.
void profilerTest(const std::string& dir) {
    NeuralModel m;
    std::string error;
    check(loadOnnx(readFile(dir + "/attention_block.onnx"), m, error), "attention_block: " + error);
    aiverse::compute::ComputeProfiler profiler;
    SessionOptions o;
    NeuralSession plain, profiled;
    check(plain.create(m, o, error), "plan: " + error);
    o.profiler = &profiler;
    check(profiled.create(m, o, error), "plan: " + error);
    for (const PlanIo& io : plain.plan().inputs) {
        auto a = plain.input(io.name), b = profiled.input(io.name);
        for (size_t i = 0; i < a.size(); ++i) a[i] = b[i] = float(int(i % 13) - 6) / 6.f;
    }
    profiled.run();   // idle profiler: nothing is counted
    check(profiler.start(2), "profiler start");
    for (uint64_t f = 1; f <= 2; ++f) {
        plain.run();
        profiled.run();
        profiler.endFrame(f);
    }
    for (const PlanIo& io : plain.plan().outputs)
        check(std::memcmp(plain.output(io.name).data(), profiled.output(io.name).data(), plain.output(io.name).size() * 4) == 0,
              "profiled run changed " + io.name);
    std::map<int, uint32_t> expected;
    for (const auto& g : profiled.stepGroups())
        if (g.twin >= 0) ++expected[g.twin];
    check(expected.size() >= 2, "attention_block uses several kernel families");
    check(profiler.frames().size() == 2, "two captured frames");
    for (const auto& fr : profiler.frames())
        for (const auto& [twin, calls] : expected)
            check(fr.twins[size_t(twin)].cpuCalls == calls && fr.twins[size_t(twin)].gpuCalls == 0,
                  std::string("profiler row ") + std::string(aiverse::compute::computeTwins()[size_t(twin)].id) + " calls " +
                      std::to_string(fr.twins[size_t(twin)].cpuCalls) + ", expected " + std::to_string(calls));
    std::cout << "  profiler           " << profiled.stepGroups().size() << " family runs, " << expected.size()
              << " catalog rows counted on the CPU path\n";
}

}  // namespace

// --compare <model.onnx> <reference.ref>: one model against onnxruntime outputs written by
// tools/neural/compare_with_onnxruntime.py (any model, also ones that are not in the repository, e.g. a speech voice).
// AIVERSE_NEURAL_DUMP=<prefix> also writes each output as raw float32 to <prefix>.<n>.
int compareMain(const std::string& modelPath, const std::string& refPath) {
    NeuralModel m;
    std::string error;
    if (!loadOnnxFile(modelPath, m, error)) { std::cout << error << "\n"; return 1; }
    const auto ref = readRef(refPath);
    aiverse::WorkerPool pool(aiverse::WorkerPool::recommendedWorkers());
    SessionOptions o;
    o.workers = &pool;
    for (const RefTensor& t : ref)
        if (t.kind == 0) o.inputShapes.push_back({t.name, t.shape});
    NeuralSession s;
    if (!s.create(m, o, error)) { std::cout << error << "\n"; return 1; }
    for (const RefTensor& t : ref)
        if (t.kind == 0) std::copy(t.data.begin(), t.data.end(), s.input(t.name).begin());
    for (int k = 0; k < 2; ++k) {
        const auto a = std::chrono::steady_clock::now();
        if (!s.run()) { std::cout << s.lastError() << "\n"; return 1; }
        std::printf("run %d: %.3f s (%zu lanes, %s, plans made %u)\n", k,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count(), pool.lanes(),
                    s.dataDependent() ? "data-dependent shapes" : "static shapes", s.plansMade());
    }
    int bad = 0;
    for (const RefTensor& t : ref) {
        if (t.kind != 1) continue;
        const Shape* shape = s.outputShape(t.name);
        const auto out = s.output(t.name);
        if (!shape || *shape != t.shape || out.size() != t.data.size()) { std::printf("%s: shape differs\n", t.name.c_str()); ++bad; continue; }
        double worst = 0, sig = 0, noise = 0;
        for (size_t i = 0; i < out.size(); ++i) {
            const double d = double(out[i]) - double(t.data[i]);
            worst = std::max(worst, std::fabs(d));
            sig += double(t.data[i]) * t.data[i];
            noise += d * d;
        }
        const double snr = noise > 0 ? 10.0 * std::log10(sig / noise) : 999.0;
        std::printf("%s: %zu values, max err %.3e, SNR %.1f dB\n", t.name.c_str(), out.size(), worst, snr);
        if (const char* dump = std::getenv("AIVERSE_NEURAL_DUMP")) {   // raw float32 of every output: <dump>.<index>
            static int dumped = 0;
            if (FILE* f = std::fopen((std::string(dump) + "." + std::to_string(dumped++)).c_str(), "wb")) {
                std::fwrite(out.data(), sizeof(float), out.size(), f);
                std::fclose(f);
            }
        }
        if (snr < 60.0) ++bad;
    }
    std::printf("%s\n", bad ? "COMPARE FAIL" : "COMPARE PASS");
    return bad ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc > 3 && std::string(argv[1]) == "--compare") return compareMain(argv[2], argv[3]);
    const std::string dir = argc > 1 ? argv[1] : "tests/neural/fixtures";
    readerTests();
    arenaReuseTest();
    for (const char* f : {"mlp_policy", "cnn_pose", "conv1d_vocoder", "attention_block", "image_ops", "reduce_pointwise", "recurrent", "legacy_fp16", "scatter_scan", "stft_atan"})
        runFixture(dir, f);
    runFixture(dir, "cnn_pose", false);
    profilerTest(dir);
    randomTest();
    stftExactTest();
    dynamicTest(dir);
    fastPathTest(dir);
    quantRoundTrip(dir);
    // quantized model: one 8-bit step against onnxruntime (float requantization); the argmax may flip where two
    // logits are one step apart, at most one sample of the batch.
    gAtol = {{"yq", 1.0}, {"c", 1.0}, {"logits", 0.2 + 1e-6}, {"sig", 0.03}, {"act", 4.0}};
    runFixture(dir, "quant_policy", true, true);
    gAtol.clear();
    {   // deterministic mode refuses float arithmetic and lists it
        NeuralModel m;
        std::string error;
        loadOnnx(readFile(dir + "/mlp_policy.onnx"), m, error);
        SessionOptions o;
        o.deterministic = true;
        NeuralSession s;
        check(!s.create(m, o, error) && error.find("Gemm") != std::string::npos && error.find("Softmax") != std::string::npos,
              "deterministic mode refuses float operators: " + error);
    }
    {   // integer multiplier: r = M / 2^n within 2^-31 relative
        for (double r : {0.75, 1e-3, 3.2e-5, 1.0 / 3.0, 0.0123456789}) {
            const QuantMultiplier q = quantizeMultiplier(r);
            check(std::fabs(double(q.m) / std::ldexp(1.0, q.n) - r) <= r * 1e-9, "quantizeMultiplier " + std::to_string(r));
        }
        check(requantize(1000, 1 << 30, 31) == 500 && requantize(-1001, 1 << 30, 31) == -500 && requantize(3, 1 << 30, 31) == 2,
              "requantize rounds half up");
    }
    if (failures) { std::cout << "SYNAPSE neural tests: " << failures << " failure(s)\n"; return 1; }
    std::cout << "SYNAPSE neural tests PASS\n";
    return 0;
}
