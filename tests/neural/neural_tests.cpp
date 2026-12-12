// SYNAPSE (engine/neural) CPU tests: ONNX reader, planner and CPU reference kernels against onnxruntime outputs
// recorded in tests/neural/fixtures (tools/neural/make_fixtures.py), plus reader / planner unit checks.
#include "engine/neural/NeuralSession.h"
#include "engine/neural/OnnxReader.h"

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

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/neural/fixtures";
    readerTests();
    arenaReuseTest();
    for (const char* f : {"mlp_policy", "cnn_pose", "conv1d_vocoder", "attention_block", "image_ops", "reduce_pointwise", "recurrent", "legacy_fp16"})
        runFixture(dir, f);
    runFixture(dir, "cnn_pose", false);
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
