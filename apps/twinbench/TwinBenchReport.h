// Text table and JSON of a twin bench run, shared by the per-backend aiverse_twin_bench runners.
#pragma once
#include "TwinBenchCases.h"
#include <cstdio>
#include <fstream>
#include <string>

namespace aiverse::twinbench {

inline const char* backendName(gfx::Backend b) {
    switch (b) {
        case gfx::Backend::Vulkan: return "vulkan";
        case gfx::Backend::Metal: return "metal";
        case gfx::Backend::GLES3: return "gles";
        case gfx::Backend::GL33: return "gl";
        default: return "other";
    }
}

struct BenchArgs {
    compute::TwinBenchOptions options;
    std::string only, jsonPath;
    bool requireParity = true;
};

inline bool parseArgs(int argc, char** argv, BenchArgs& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string s = argv[i];
        auto value = [&](std::string& out) { if (i + 1 >= argc) return false; out = argv[++i]; return true; };
        std::string v;
        if (s == "--only" && value(a.only)) a.options.only = a.only;
        else if (s == "--json" && value(a.jsonPath)) {}
        else if (s == "--reps" && value(v)) a.options.repetitions = uint32_t(std::stoul(v));
        else if (s == "--sizes" && value(v)) a.options.maxSizes = std::stoul(v);
        else if (s == "--no-parity-gate") a.requireParity = false;
        else {
            std::printf("usage: aiverse_twin_bench [--only <id prefix>] [--reps N] [--sizes N] [--json FILE] [--no-parity-gate]\n");
            return false;
        }
    }
    return true;
}

// Prints the table, writes JSON when asked. Returns the process exit code: 1 when a supported case failed or broke
// parity (the bench doubles as a parity check), else 0.
inline int report(gfx::Device& d, const std::vector<compute::TwinBenchResult>& results, const BenchArgs& a) {
    const auto& info = d.info();
    // GL backends do not report the execution kind: recognise the common software rasterizers by name.
    const bool software = info.executionKind == gfx::GpuExecutionKind::Software || info.name.find("llvmpipe") != std::string::npos ||
                          info.name.find("lavapipe") != std::string::npos || info.name.find("SwiftShader") != std::string::npos;
    std::printf("twin bench on %s (%s%s)\n", backendName(info.backend), info.name.c_str(), software ? ", software GPU: times are not representative" : "");
    std::printf("%-22s %-28s %9s %10s %10s %10s %10s %8s  %s\n", "twin", "variant", "elements", "cpu ms", "gpu ms", "wait ms", "read ms", "speedup", "parity");
    int rc = 0;
    for (const auto& r : results) {
        if (!r.ran) {
            std::printf("%-22s %-28s %9u  %s\n", r.twin.c_str(), r.variant.c_str(), r.elements, r.error.c_str());
            if (r.supported) rc = 1;
            continue;
        }
        char gpu[16] = "         -";   // no GPU timestamps on this backend
        if (r.gpuMs.n) std::snprintf(gpu, sizeof gpu, "%10.3f", r.gpuMs.median);
        std::printf("%-22s %-28s %9u %10.3f %s %10.3f %10.3f %7.2fx  %s (%llu/%llu)\n", r.twin.c_str(), r.variant.c_str(),
                    r.elements, r.cpuMs.median, gpu, r.gpuWallMs.median, r.readbackMs.median, r.speedup(),
                    r.parity.ok ? r.parity.note.c_str() : "MISMATCH",
                    (unsigned long long)(r.parity.compared - r.parity.mismatches), (unsigned long long)r.parity.compared);
        if (a.requireParity && !r.parity.ok) rc = 1;
    }
    if (!a.jsonPath.empty()) {
        std::ofstream f(a.jsonPath, std::ios::binary);
        f << compute::twinBenchJson(results, backendName(info.backend), info.name, software) << '\n';
        if (!f) { std::printf("cannot write the JSON report\n"); return 1; }
    }
    return rc;
}

}  // namespace aiverse::twinbench
