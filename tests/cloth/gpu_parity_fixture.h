// GPU cloth (ClothGpu.h / ClothComputeShaders.h) against the CPU XPBD solver (Cloth.cpp) on a real device.
// Cloth is presentation-only float simulation (no lockstep dependency), so the check is a stated tolerance
// (docs/cloth.md "GPU parity"). The GPU solves the constraints in graph-colour order (no two edges of one colour
// share a particle). The CPU reference runs the unchanged CPU solver on a grid whose edge list is put in that
// same order (ColoredGrid), so the comparison measures float rounding, not a different Gauss-Seidel sweep.
// Scenes start outside every collider: a cloth that begins inside a sphere is projected violently and the
// resulting motion is chaotic (CPU-vs-GPU rounding then grows to centimetres within a second). Pin jumps stay small
// for the same reason: a 0.1 m first-frame jump of a 48x48 grid amplifies rounding to ~2 cm, 0.02 m stays ~0.02 mm.
#pragma once
#include "engine/cloth/ClothGpu.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::cloth::test {

struct ParityResult { double maxError = 0, rmsError = 0, cpuStretch = 0, gpuStretch = 0; };

struct ParityCase {
    const char* name;
    Settings settings;
    int frames;
    Environment env;
    std::vector<Capsule> capsules;
    std::vector<float> windScales;   // one cloth per entry
    std::vector<Vec> pins;           // pin offset per cloth (applied before the first frame)
    double maxError, rmsError;       // metres
};

inline ParityResult runParityCase(gfx::Device& d, const ParityCase& c, bool perturb = false) {
    auto grid = std::make_shared<Grid>(c.settings);
    auto colored = std::make_shared<Grid>(c.settings);
    colored->edges = ColoredGrid(*grid).edges;   // CPU reference in the GPU's constraint order
    std::vector<Cloth> cpu, gpu;
    for (size_t i = 0; i < c.windScales.size(); ++i) {
        cpu.emplace_back(colored); gpu.emplace_back(grid);
    }
    SleepSettings awake; awake.enabled = false;   // GPU sleep status is asynchronous: keep both solvers stepping
    for (size_t i = 0; i < cpu.size(); ++i) for (auto* v : {&cpu, &gpu}) {
        auto& cl = (*v)[i];
        cl.setSleepSettings(awake); cl.windScale = c.windScales[i]; cl.movePins(c.pins[i]);
    }
    Environment env = c.env; env.capsules = c.capsules;
    Batch cpuBatch(1, false), gpuBatch(1, false);
    GpuSolver solver;
    if (!solver.init(d, gpuBatch, gpu)) throw std::runtime_error("GPU cloth init: " + solver.error());
    const float dt = 1.f / 60;
    for (int f = 0; f < c.frames; ++f) {
        cpuBatch.step(cpu, dt, env);
        d.beginFrame(8, 8);
        gpuBatch.step(gpu, perturb && f == c.frames / 2 ? dt * 1.5f : dt, env);
        d.endFrame();
        if (!solver.healthy()) throw std::runtime_error("GPU cloth step: " + solver.error() + " " + d.lastError());
    }
    if (!d.waitForSubmittedGpuWork() || !solver.download()) throw std::runtime_error("GPU cloth readback: " + d.lastError());
    solver.shutdown();
    ParityResult r;
    double sum = 0; size_t count = 0;
    for (size_t i = 0; i < cpu.size(); ++i) {
        if (!cpu[i].healthy() || !gpu[i].healthy()) throw std::runtime_error("cloth went unhealthy");
        auto a = cpu[i].positions(), b = gpu[i].positions();
        for (size_t j = 0; j < a.size(); ++j) {
            Vec e = a[j] - b[j];
            double err = std::sqrt(double(dot(e, e)));
            r.maxError = std::max(r.maxError, err); sum += err * err; ++count;
        }
        r.cpuStretch = std::max(r.cpuStretch, double(cpu[i].maxStretch()));
        r.gpuStretch = std::max(r.gpuStretch, double(gpu[i].maxStretch()));
    }
    r.rmsError = std::sqrt(sum / double(count));
    return r;
}

inline std::vector<ParityCase> parityCases() {
    std::vector<ParityCase> cases;
    Settings s; // 24 cells, 2 substeps, 4 iterations
    Environment wind; wind.gravity = {0, -9.81f, 0}; wind.wind = {0, 0, 3}; wind.floor = -3.2f;
    cases.push_back({"wind 0.5 s", s, 30, wind, {}, {1.f, 0.4f, 2.f}, {{0, 0, 0}, {0.2f, 0, 0}, {0, 0, -0.3f}}, 0, 0});
    cases.push_back({"wind into sphere 1 s", s, 60, wind, {{{1.5f, -1.5f, 0.5f}, {1.5f, -1.5f, 0.5f}, 0.3f}},
                     {1.f}, {{0, 0, 0}}, 0, 0});
    cases.push_back({"wind into capsule 1 s", s, 60, wind, {{{0.5f, -1.5f, 0.5f}, {2.5f, -1.5f, 0.5f}, 0.2f}},
                     {1.f, 1.5f}, {{0, 0, 0}, {0, 0.25f, 0}}, 0, 0});
    Settings dense = s; dense.cells = 48; dense.substeps = 3; dense.iterations = 8; dense.width = 2; dense.height = 2;
    cases.push_back({"dense 48x48 wind into sphere 1 s", dense, 60, wind, {{{0.7f, -1.3f, 0.4f}, {0.7f, -1.3f, 0.4f}, 0.25f}},
                     {1.f, 0.6f}, {{0, 0, 0}, {0.02f, 0, 0}}, 0, 0});
    return cases;
}

inline int runParity(gfx::Device& d) {
    try {
        if (!d.supportsCompute()) { std::cout << "SKIP compute unavailable\n"; return 77; }
        {   // GpuSolver runs where the backend executes its compute kernel (docs/cloth.md); skip honestly elsewhere
            Settings tiny; tiny.cells = 2; auto g = std::make_shared<Grid>(tiny);
            std::vector<Cloth> one; one.emplace_back(g); Batch b(1, false); GpuSolver probe;
            if (!probe.init(d, b, one)) { std::cout << "SKIP GPU cloth unavailable on this backend: " << probe.error() << '\n'; return 77; }
            probe.shutdown();
        }
        auto cases = parityCases();
        const double limits[][2] = {{0.005, 0.0005}, {0.005, 0.0005}, {0.005, 0.0005}, {0.005, 0.0005}};
        double worst = 0;
        for (size_t k = 0; k < cases.size(); ++k) {
            auto& c = cases[k]; c.maxError = limits[k][0]; c.rmsError = limits[k][1];
            const auto r = runParityCase(d, c);
            std::cout << "  cloth " << c.name << ": " << c.windScales.size() << " cloths, " << c.settings.cells << " cells, max "
                      << r.maxError << " rms " << r.rmsError << " m, stretch CPU " << r.cpuStretch << " GPU " << r.gpuStretch << '\n';
            if (r.maxError > c.maxError || r.rmsError > c.rmsError || std::abs(r.cpuStretch - r.gpuStretch) > 0.01)
                throw std::runtime_error(std::string("GPU cloth outside tolerance: ") + c.name);
            worst = std::max(worst, r.maxError);
        }
        {   // Sleep on the real backend: a cloth at rest (no forces) must fall asleep through the async status path.
            Settings tiny; tiny.cells = 8; auto g = std::make_shared<Grid>(tiny);
            std::vector<Cloth> calm; calm.emplace_back(g); calm.emplace_back(g);
            Environment none; none.gravity = {0, 0, 0}; none.wind = {0, 0, 0};
            Batch b(1, false); GpuSolver solver;
            if (!solver.init(d, b, calm)) throw std::runtime_error("GPU cloth init (sleep): " + solver.error());
            for (int f = 0; f < 90; ++f) { d.beginFrame(8, 8); b.step(calm, 1.f / 60, none); d.endFrame(); d.waitForSubmittedGpuWork(); }
            const bool asleep = calm[0].sleeping() && calm[1].sleeping() && b.stats().simulatedObjects == 0;
            calm[1].wake(); d.beginFrame(8, 8); b.step(calm, 1.f / 60, none); d.endFrame();
            const bool woke = !calm[1].sleeping() && b.stats().simulatedObjects == 1;
            solver.shutdown();
            std::cout << "  cloth sleep on GPU: asleep after 1.5 s " << asleep << ", wake one " << woke << '\n';
            if (!asleep || !woke) throw std::runtime_error("GPU cloth sleep status");
        }
        // The check must see a real difference: one GPU frame with 1.5x dt.
        const auto bad = runParityCase(d, cases[0], true);
        std::cout << "  negative check (one GPU frame at 1.5 dt): max " << bad.maxError << " rms " << bad.rmsError << '\n';
        if (bad.maxError <= cases[0].maxError && bad.rmsError <= cases[0].rmsError)
            throw std::runtime_error("negative check passed the tolerance");
        std::cout << "GPU cloth parity PASS (tolerance: max <= 5 mm and rms <= 0.5 mm per particle, stretch within 0.01; worst max "
                  << worst << ")\n";
        return 0;
    } catch (const std::exception& e) {
        std::cout << "GPU cloth parity FAIL: " << e.what() << '\n';
        return 1;
    }
}

}  // namespace aiverse::cloth::test
