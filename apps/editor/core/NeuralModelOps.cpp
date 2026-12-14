// SYNAPSE (engine/neural) for agents and Studio. All operations are read-only on the project:
//   neural_model_list     .onnx models and .synds datasets in the game (project-relative paths)
//   neural_model_info     graph inputs / outputs, operators, parameters, plan (steps, arena, cost), whether the
//                         deterministic numeric mode accepts it, locomotion sidecar if present
//   neural_run            one run on given (or zero) inputs, CPU reference; outputs (first 4096 values each)
//   neural_benchmark      average run time over N runs (CPU; GPU when the host has a compute device)
//   neural_dataset_info   SYNDS1 dataset: rows, sizes, per-column min / max / mean (first 64 columns)
// Paths are project-relative files (.onnx, .synds) inside the open game.
#include "NeuralModelOps.h"

#include "engine/compute/ComputeProfile.h"
#include "engine/neural/NeuralDataset.h"
#include "engine/neural/NeuralSession.h"
#include "engine/neural/OnnxReader.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace aiverse::editor {
namespace {
namespace nn = aiverse::neural;
namespace fs = std::filesystem;

fs::path projectFile(const Workspace& ws, const std::string& rel, const char* what) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
    if (rel.empty()) throw std::runtime_error(std::string(what) + ": path is missing");
    const fs::path p(rel);
    if (p.is_absolute() || rel.find("..") != std::string::npos)
        throw std::runtime_error(std::string(what) + ": use a path relative to the game folder");
    const fs::path full = fs::path(ws.project.dir) / p;
    if (!fs::is_regular_file(full)) throw std::runtime_error(std::string(what) + ": '" + rel + "' not found in the game");
    return full;
}

nn::NeuralModel loadModel(const Workspace& ws, const Json& p) {
    nn::NeuralModel m;
    std::string error;
    if (!nn::loadOnnxFile(projectFile(ws, p.getStr("model"), "model").string(), m, error)) throw std::runtime_error(error);
    return m;
}

Json shapeJson(const nn::Shape& s, const std::vector<std::string>* names = nullptr) {
    Json a = Json::array();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] < 0 && names && i < names->size() && !(*names)[i].empty()) a.push(Json::string((*names)[i]));
        else a.push(Json::number(int64_t(s[i])));
    }
    return a;
}

const char* dtypeName(nn::DType t) {
    switch (t) {
    case nn::DType::Float: return "float";
    default: return "integer";
    }
}

nn::SessionOptions options(const Json& p) {
    nn::SessionOptions o;
    o.defaultDim = p.has("batch") ? std::max<int64_t>(1, p.getInt("batch")) : 1;
    for (const auto& [name, shape] : p["shapes"].members()) {
        nn::Shape s;
        for (const Json& d : shape.items()) s.push_back(d.integer());
        o.inputShapes.push_back({name, s});
    }
    return o;
}

Json numbers(std::span<const float> v, size_t limit = 4096) {
    Json a = Json::array();
    for (size_t i = 0; i < v.size() && i < limit; ++i) a.push(Json::number(double(v[i]), 6));
    return a;
}

} // namespace

void registerNeuralModelOps(Workspace& ws) {
    Workspace* w = &ws;
    auto add = [&ws](const char* name, const char* desc, const char* schema, Workspace::OpFn fn) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), false});
    };
    const char* shapeProps =
        R"J("batch":{"type":"integer","minimum":1,"description":"value for unknown dimensions, default 1"},)J"
        R"J("shapes":{"type":"object","description":"input name -> concrete shape, e.g. {\"image\":[1,3,64,64]}"})J";
    add("neural_model_list",
        "List the neural network models (.onnx) and training datasets (.synds) in the open game, project-relative, with "
        "file sizes; hidden folders and build outputs are skipped. Read-only.",
        R"({"properties":{},"additionalProperties":false})", [w](const Json&) {
            if (w->project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
            const fs::path root(w->project.dir);
            Json models = Json::array(), datasets = Json::array();
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator() && models.size() + datasets.size() < 500; it.increment(ec)) {
                if (ec) break;
                const std::string name = it->path().filename().string();
                if (it->is_directory() && (name.empty() || name[0] == '.' || name == "build" || name == "node_modules")) {
                    it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_regular_file()) continue;
                const std::string ext = it->path().extension().string();
                if (ext != ".onnx" && ext != ".synds") continue;
                Json e = Json::object();
                e.set("path", Json::string(fs::relative(it->path(), root).generic_string()));
                e.set("bytes", Json::number(int64_t(it->file_size())));
                (ext == ".onnx" ? models : datasets).push(std::move(e));
            }
            Json r = Json::object();
            r.set("models", models);
            r.set("datasets", datasets);
            r.set("summary", Json::string(std::to_string(models.size()) + " model(s), " + std::to_string(datasets.size()) + " dataset(s)"));
            return r;
        });
    static const std::string infoSchema = std::string(R"({"properties":{"model":{"type":"string","description":"project-relative .onnx"},)") +
                                          shapeProps + R"(},"required":["model"],"additionalProperties":false})";
    add("neural_model_info",
        "Describe an ONNX model with the engine's SYNAPSE runtime: inputs / outputs with shapes (symbolic names kept), "
        "operator types, parameter count, the execution plan (steps, arena floats, folded nodes, fused activations, "
        "multiply-adds per run) or the list of unsupported operators, and whether the deterministic numeric mode "
        "accepts it (only quantized integer models). Read-only.",
        infoSchema.c_str(), [w](const Json& p) {
            const nn::NeuralModel m = loadModel(*w, p);
            Json r = Json::object();
            r.set("model", Json::string(p.getStr("model")));
            r.set("producer", Json::string(m.producer));
            r.set("opset", Json::number(int64_t(m.opset)));
            Json ins = Json::array(), outs = Json::array(), ops = Json::array();
            for (const auto& v : m.inputs) {
                Json i = Json::object();
                i.set("name", Json::string(v.name));
                i.set("shape", shapeJson(v.shape, &v.dimNames));
                i.set("type", Json::string(dtypeName(v.type)));
                ins.push(std::move(i));
            }
            for (const auto& v : m.outputs) {
                Json o = Json::object();
                o.set("name", Json::string(v.name));
                o.set("shape", shapeJson(v.shape, &v.dimNames));
                outs.push(std::move(o));
            }
            for (const auto& t : nn::operatorTypes(m)) ops.push(Json::string(t));
            r.set("inputs", ins);
            r.set("outputs", outs);
            r.set("operators", ops);
            r.set("parameters", Json::number(int64_t(m.parameterCount())));
            nn::NeuralPlan plan;
            std::string error;
            const nn::SessionOptions so = options(p);
            const bool ok = nn::planModel(m, so, plan, error);
            r.set("supported", Json::fromBool(ok));
            if (ok) {
                Json pl = Json::object();
                pl.set("steps", Json::number(int64_t(plan.steps.size())));
                pl.set("arenaFloats", Json::number(int64_t(plan.arenaSize)));
                pl.set("weightFloats", Json::number(int64_t(plan.weights.size())));
                pl.set("foldedNodes", Json::number(int64_t(plan.foldedNodes)));
                pl.set("fusedActivations", Json::number(int64_t(plan.fusedActivations)));
                pl.set("multiplyAdds", Json::number(int64_t(plan.multiplyAdds)));
                Json po = Json::array();
                for (const auto& o : plan.outputs) {
                    Json e = Json::object();
                    e.set("name", Json::string(o.name));
                    e.set("shape", shapeJson(o.shape));
                    po.push(std::move(e));
                }
                pl.set("outputs", po);
                r.set("plan", pl);
            } else {
                r.set("error", Json::string(error));
            }
            nn::SessionOptions det = so;
            det.deterministic = true;
            nn::NeuralPlan dplan;
            std::string derr;
            const bool detOk = nn::planModel(m, det, dplan, derr);
            r.set("deterministic", Json::fromBool(detOk));
            if (!detOk && ok) r.set("deterministicError", Json::string(derr));
            const fs::path side = projectFile(*w, p.getStr("model"), "model").string() + ".json";
            if (fs::is_regular_file(side)) {
                try { r.set("sidecar", Json::parseFile(side.string())); } catch (const std::exception&) {}
            }
            r.set("summary", Json::string(ok ? std::to_string(plan.steps.size()) + " steps, " + std::to_string(m.parameterCount()) +
                                                   " parameters" + (detOk ? ", deterministic-ready" : "")
                                             : "not supported: " + error));
            return r;
        });

    static const std::string runSchema = std::string(R"({"properties":{"model":{"type":"string"},)"
        R"("inputs":{"type":"object","description":"input name -> flat array of numbers (row-major); missing inputs are zeros"},)") +
        shapeProps + R"(},"required":["model"],"additionalProperties":false})";
    add("neural_run",
        "Run an ONNX model once on the CPU reference of the SYNAPSE runtime (the GPU twins compute the same within the "
        "stated tolerance, bit for bit for integer models). Inputs are flat number arrays; outputs come back with "
        "shapes, the first 4096 values each, and the run time. Read-only.",
        runSchema.c_str(), [w](const Json& p) {
            const nn::NeuralModel m = loadModel(*w, p);
            nn::NeuralSession s;
            std::string error;
            if (!s.create(m, options(p), error)) throw std::runtime_error(error);
            for (const auto& [name, values] : p["inputs"].members()) {
                std::span<float> in = s.input(name);
                if (in.empty()) throw std::runtime_error("unknown input '" + name + "'");
                if (values.size() != in.size())
                    throw std::runtime_error("input '" + name + "' needs " + std::to_string(in.size()) + " values, got " +
                                             std::to_string(values.size()));
                for (size_t i = 0; i < in.size(); ++i) in[i] = float(values[i].toDouble());
            }
            const auto t0 = std::chrono::steady_clock::now();
            if (!s.runCpu()) throw std::runtime_error(s.lastError());
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            Json outs = Json::object();
            for (const auto& o : m.outputs) {
                const nn::Shape* shape = s.outputShape(o.name);
                Json e = Json::object();
                e.set("shape", shape ? shapeJson(*shape) : Json::array());
                const auto v = s.output(o.name);
                e.set("values", numbers(v));
                e.set("truncated", Json::fromBool(v.size() > 4096));
                outs.set(o.name, std::move(e));
            }
            Json r = Json::object();
            r.set("outputs", outs);
            r.set("ms", Json::number(ms, 3));
            r.set("summary", Json::string(std::to_string(m.outputs.size()) + " output(s) in " + std::to_string(ms) + " ms"));
            return r;
        });

    static const std::string benchSchema = std::string(R"({"properties":{"model":{"type":"string"},)"
        R"("runs":{"type":"integer","minimum":1,"maximum":10000},)") + shapeProps +
        R"(},"required":["model"],"additionalProperties":false})";
    add("neural_benchmark",
        "Average CPU run time of a model over 'runs' runs (default 20) after one warm-up, with its multiply-add count and "
        "the resulting throughput, and 'profile': the time per Compute Profiler row (neural.gemm, neural.conv, ...). GPU timing needs a host with a compute device (Studio, profiler); this headless "
        "operation reports it as unavailable. Read-only.",
        benchSchema.c_str(), [w](const Json& p) {
            const nn::NeuralModel m = loadModel(*w, p);
            nn::NeuralSession s;
            std::string error;
            if (!s.create(m, options(p), error)) throw std::runtime_error(error);
            const int runs = int(p.has("runs") ? p.getInt("runs") : 20);
            if (!s.runCpu()) throw std::runtime_error(s.lastError());
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < runs; ++i) s.runCpu();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / runs;
            Json r = Json::object();
            r.set("runs", Json::number(int64_t(runs)));
            r.set("cpuMs", Json::number(ms, 4));
            r.set("multiplyAdds", Json::number(int64_t(s.plan().multiplyAdds)));
            r.set("cpuGmacs", Json::number(ms > 0 ? double(s.plan().multiplyAdds) / (ms * 1e6) : 0.0, 3));
            r.set("gpu", Json::string("unavailable in a headless host"));
            // Where the time goes: the same runs again through a Compute Profiler (one frame per run), per catalog row.
            aiverse::compute::ComputeProfiler profiler;
            s.setProfiler(&profiler);
            const uint32_t frames = uint32_t(std::clamp(runs, 1, int(aiverse::compute::kMaxComputeCaptureFrames)));
            profiler.start(frames);
            for (uint32_t i = 0; i < frames; ++i) {
                s.runCpu();
                profiler.endFrame(i + 1);
            }
            s.setProfiler(nullptr);
            const auto twins = aiverse::compute::computeTwins();
            std::vector<uint64_t> ns(twins.size(), 0), calls(twins.size(), 0);
            uint64_t total = 0;
            for (const auto& fr : profiler.frames())
                for (size_t t = 0; t < twins.size(); ++t) {
                    ns[t] += fr.twins[t].cpuNs;
                    calls[t] += fr.twins[t].cpuCalls;
                    total += fr.twins[t].cpuNs;
                }
            Json rows = Json::array();
            for (size_t t = 0; t < twins.size(); ++t) {
                if (!calls[t]) continue;
                Json row = Json::object();
                row.set("row", Json::string(std::string(twins[t].id)));
                row.set("callsPerRun", Json::number(double(calls[t]) / frames, 2));
                row.set("cpuMs", Json::number(double(ns[t]) / 1e6 / frames, 4));
                row.set("share", Json::number(total ? double(ns[t]) / double(total) : 0.0, 3));
                rows.push(row);
            }
            r.set("profile", rows);
            r.set("summary", Json::string(std::to_string(ms) + " ms per CPU run"));
            return r;
        });

    add("neural_dataset_info",
        "Summarize a SYNDS1 training dataset (written by the NeuralPolicy recorder or locomotionDataset): rows, observation "
        "and action sizes, tick range and per-column min / max / mean for the first 64 observation and action "
        "columns. Read-only.",
        R"({"properties":{"path":{"type":"string","description":"project-relative .synds"}},"required":["path"],"additionalProperties":false})",
        [w](const Json& p) {
            std::ifstream f(projectFile(*w, p.getStr("path"), "path"), std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
            nn::NeuralDataset d;
            std::string error;
            if (!nn::NeuralDataset::load(bytes, d, error)) throw std::runtime_error(error);
            auto columns = [&](uint32_t n, bool obs) {
                Json a = Json::array();
                for (uint32_t c = 0; c < n && c < 64; ++c) {
                    double lo = 1e300, hi = -1e300, sum = 0;
                    for (size_t r = 0; r < d.rows(); ++r) {
                        const double v = (obs ? d.observation(r) : d.action(r))[c];
                        lo = std::min(lo, v); hi = std::max(hi, v); sum += v;
                    }
                    Json e = Json::object();
                    e.set("min", Json::number(d.rows() ? lo : 0.0, 5));
                    e.set("max", Json::number(d.rows() ? hi : 0.0, 5));
                    e.set("mean", Json::number(d.rows() ? sum / double(d.rows()) : 0.0, 5));
                    a.push(std::move(e));
                }
                return a;
            };
            uint32_t tmin = UINT32_MAX, tmax = 0;
            for (size_t r = 0; r < d.rows(); ++r) { tmin = std::min(tmin, d.tick(r)); tmax = std::max(tmax, d.tick(r)); }
            Json r = Json::object();
            r.set("rows", Json::number(int64_t(d.rows())));
            r.set("observation", Json::number(int64_t(d.observationSize())));
            r.set("action", Json::number(int64_t(d.actionSize())));
            r.set("ticks", d.rows() ? Json::parse("[" + std::to_string(tmin) + "," + std::to_string(tmax) + "]") : Json::array());
            r.set("observationColumns", columns(d.observationSize(), true));
            r.set("actionColumns", columns(d.actionSize(), false));
            r.set("summary", Json::string(std::to_string(d.rows()) + " rows, observation " + std::to_string(d.observationSize()) +
                                          ", action " + std::to_string(d.actionSize())));
            return r;
        });
}

} // namespace aiverse::editor
