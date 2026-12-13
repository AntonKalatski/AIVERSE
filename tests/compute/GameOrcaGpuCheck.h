// Game-level check of the runtime CPU/GPU switch for ORCA ("nav.orca"): a crowd of walkers crossing through a field
// of static colliders is played three times, on the CPU, on the GPU twin and with the path flipped every few ticks,
// and every per-tick checksum must match (the twin is bit-exact, so the choice never reaches simulation state).
// Shared by the Vulkan / GLES / Metal runners; returns a process exit code (77 = the device cannot run the twin).
#pragma once
#include "engine/compute/ComputePolicy.h"
#include "engine/compute/ComputeReport.h"
#include "engine/game/GameCore.h"
#include "engine/nav/GpuOrca.h"
#include "engine/sim/Simulation.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::compute_check {

inline const char* kCrowdRules = R"J({
  "victory": "noUnits",
  "types": {
    "walker": {"health": {"max": 50}, "move": {"speed": 3, "radius": 0.35}, "sight": 4},
    "post":   {"health": {"max": 1000}, "invulnerable": true, "move": {"speed": 0, "radius": 0.45, "mass": 10000}, "collider": true}
  }
})J";

inline std::string crowdMap(int perSide) {
    const int w = 48, h = 32;
    std::string rows, ents;
    for (int y = 0; y < h; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    auto add = [&](const char* type, int owner, double x, double y) {
        ents += std::string(ents.empty() ? "" : ",") + "{\"type\":\"" + type + "\",\"owner\":" + std::to_string(owner) +
                ",\"pos\":[" + std::to_string(x) + "," + std::to_string(y) + "]}";
    };
    for (int i = 0; i < perSide; ++i) {
        add("walker", 1, 3.5 + (i % 6) * 0.9, 4.5 + (i / 6) * 0.9);
        add("walker", 2, 44.5 - (i % 6) * 0.9, 4.5 + (i / 6) * 0.9);
    }
    for (int i = 0; i < 24; ++i) add("post", 0, 18.5 + (i % 6) * 2.0, 6.5 + (i / 6) * 4.0);
    return "{\"size\":[" + std::to_string(w) + "," + std::to_string(h) + "],\"players\":[{\"name\":\"A\",\"team\":1},{\"name\":\"B\",\"team\":2}]," +
           "\"terrain\":{\"rows\":[" + rows + "]},\"entities\":[" + ents + "]}";
}

enum class Run { Cpu, Gpu, Flip };

struct RunResult {
    std::vector<uint64_t> checksums;
    uint64_t gpuCalls = 0, cpuCalls = 0;
};

inline RunResult playCrowd(gfx::Device* device, Run mode, int perSide, uint32_t ticks) {
    RunResult r;
    SimConfig cfg;
    cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(kCrowdRules), Json::parse(crowdMap(perSide)));
    auto& core = static_cast<game::GameCore&>(sim->module());
    compute::ComputeProfiler profiler;
    compute::ComputePolicy policy;
    profiler.setMonitoring(true);
    const int twin = compute::computeTwinIndex("nav.orca");
    core.setCompute({&profiler, &policy}, mode == Run::Cpu ? nullptr : device);   // CPU run: profiled, no device
    if (mode != Run::Cpu) policy.setMode(twin, compute::ComputeMode::Gpu);
    // every walker of each side marches to the other side, through the posts and the opposite crowd
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Fixed::fromInt(p == 1 ? 44 : 4), Fixed{}, Fixed::fromInt(10)};
        sim->submit(c);
    }
    for (uint32_t t = 0; t < ticks; ++t) {
        if (mode == Run::Flip) policy.setMode(twin, (t / 7) % 2 ? compute::ComputeMode::Cpu : compute::ComputeMode::Gpu);
        sim->step();
        profiler.endFrame(t, 0.0, 0.0);
        const auto& s = profiler.lastFrame().twins[size_t(twin)];
        r.gpuCalls += s.gpuCalls;
        r.cpuCalls += s.cpuCalls;
        r.checksums.push_back(sim->checksum());
    }
    core.setCompute({}, nullptr);
    return r;
}

// The host path: a ComputeRuntime owns the compute device (from `factory`), starts in Auto, and the Studio action
// "mode nav.orca gpu" arrives halfway. Checksums must still match `reference`; the report must show the switch.
inline bool runtimeRun(const compute::ComputeRuntime::DeviceFactory& factory, int perSide, uint32_t ticks,
                       const std::vector<uint64_t>& reference) {
    SimConfig cfg;
    cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(kCrowdRules), Json::parse(crowdMap(perSide)));
    auto& core = static_cast<game::GameCore&>(sim->module());
    compute::ComputeRuntime rt(factory, compute::ComputeMode::Auto);
    core.setCompute(rt.context(), rt.device());
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Fixed::fromInt(p == 1 ? 44 : 4), Fixed{}, Fixed::fromInt(10)};
        sim->submit(c);
    }
    bool ok = rt.device() != nullptr;
    if (!ok) std::printf("FAIL runtime has no compute device\n");
    for (uint32_t t = 0; t < ticks && ok; ++t) {
        if (t == ticks / 2) compute::applyComputeAction(rt, "mode", "nav.orca", "gpu", 0);
        if (t == ticks / 2 + 10) compute::applyComputeAction(rt, "capture", "", "", 30);
        const auto t0 = std::chrono::steady_clock::now();
        sim->step();
        rt.frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), 0.0);
        if (sim->checksum() != reference[t]) { std::printf("FAIL runtime run checksum differs at tick %u\n", t); ok = false; }
    }
    core.setCompute({}, nullptr);
    const Json report = compute::computeReportJson(&rt);
    const int orca = compute::computeTwinIndex("nav.orca");
    const Json& row = report["twins"][size_t(orca)];
    const Json& cap = row["captured"];
    bool switched = false;
    for (const auto& e : report["switches"].items())
        switched = switched || (e.getStr("twin") == "nav.orca" && e.getStr("to") == "gpu" && e.getStr("reason") == "mode");
    const bool reportOk = report["available"].boolean() && row.getStr("id") == "nav.orca" && row["live"].boolean() &&
                          row.getStr("path") == "gpu" && row.getStr("mode") == "gpu" && row["gpuAvailable"].boolean() &&
                          switched && report["capture"]["frames"].toDouble() == 30 && cap["gpuCalls"].toDouble() == 30 &&
                          report["history"].size() == compute::ComputeRuntime::kHistory && row["avgGpuMs"].toDouble() > 0 &&
                          cap["gpuHostMs"].toDouble() > 0;
    std::printf("runtime run: device %s, %zu switch(es), nav.orca path %s, captured %g GPU calls (%g ms GPU host)\n",
                report["device"].isString() ? report.getStr("device").c_str() : "none", report["switches"].size(),
                row.getStr("path").c_str(), cap["gpuCalls"].toDouble(), cap["gpuHostMs"].toDouble());
    if (!reportOk) std::printf("FAIL compute report: %s\n", row.dump().c_str());
    if (const char* out = std::getenv("AIVERSE_COMPUTE_REPORT_OUT")) {   // evidence: the report as Studio receives it
        Json evidence = report;
        evidence.set("epoch", Json::string("1"));
        evidence.set("controllable", Json::fromBool(true));
        std::ofstream(out, std::ios::binary) << evidence.dump() << '\n';
    }
    return ok && reportOk;
}

inline int runGameOrcaGpuCheck(gfx::Device& device, const char* backend, const compute::ComputeRuntime::DeviceFactory& factory = {}) {
    if (!nav::GpuOrca::supported(device)) { std::printf("SKIP %s: no GPU ORCA on this device\n", backend); return 77; }
    const int perSide = 48;
    const uint32_t ticks = 240;
    const RunResult cpu = playCrowd(nullptr, Run::Cpu, perSide, ticks);
    const RunResult gpu = playCrowd(&device, Run::Gpu, perSide, ticks);
    const RunResult flip = playCrowd(&device, Run::Flip, perSide, ticks);
    auto firstDiff = [&](const RunResult& x) {
        for (size_t i = 0; i < cpu.checksums.size(); ++i)
            if (i >= x.checksums.size() || x.checksums[i] != cpu.checksums[i]) return int(i);
        return -1;
    };
    const int dg = firstDiff(gpu), df = firstDiff(flip);
    std::printf("game ORCA on %s: %u ticks, %d walkers, cpu run %llu cpu solves; gpu run %llu gpu / %llu cpu batches; flip run %llu gpu / %llu cpu\n",
                backend, ticks, 2 * perSide, (unsigned long long)cpu.cpuCalls, (unsigned long long)gpu.gpuCalls,
                (unsigned long long)gpu.cpuCalls, (unsigned long long)flip.gpuCalls, (unsigned long long)flip.cpuCalls);
    bool ok = true;
    if (dg >= 0) { std::printf("FAIL gpu run checksum differs at tick %d\n", dg); ok = false; }
    if (df >= 0) { std::printf("FAIL flip run checksum differs at tick %d\n", df); ok = false; }
    if (!gpu.gpuCalls || gpu.cpuCalls) { std::printf("FAIL gpu run did not solve on the GPU every tick\n"); ok = false; }
    if (!flip.gpuCalls || !flip.cpuCalls) { std::printf("FAIL flip run did not use both paths\n"); ok = false; }
    if (!cpu.cpuCalls) { std::printf("FAIL no ORCA solves in the scene\n"); ok = false; }
    if (factory && !runtimeRun(factory, perSide, ticks, cpu.checksums)) ok = false;
    if (ok) std::printf("OK checksums identical on CPU, GPU and alternating paths (final %016llx)\n", (unsigned long long)cpu.checksums.back());
    return ok ? 0 : 1;
}

}  // namespace aiverse::compute_check
