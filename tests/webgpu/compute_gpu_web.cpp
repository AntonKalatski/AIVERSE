// GPU twins in the browser (docs/webgpu.md, W4): the native compute twin fixtures (tests/render/compute_gpu_*)
// run on the WebGPU backend against their unchanged CPU references. Built with -sASYNCIFY so the fixtures'
// blocking readbacks can wait for WebGPU by yielding to the browser, and with exceptions for their checks.
// Every family is reported on its own line ("TWIN <name> PASS|FAIL <why>"), then "TWINS <passed>/<total>".
// tools/webgpu/record_misses.mjs --page compute-gpu-web.html serves it, records missing kernels and prints the lines.
#include "../render/compute_gpu_fixture.h"
#include "../render/nav_gpu_orca_fixture.h"   // game ORCA twin (W6d: pipelined avoidance on WebGPU)
#include "engine/gfx/webgpu/WebGPU.h"
#include <emscripten/emscripten.h>
#include <cstdio>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

using namespace aiverse;

int main() {
    std::unique_ptr<gfx::Device> device;
    std::string error;
    bool answered = false;
    if (!gfx::requestWebGPUDevice("#canvas", [&](std::unique_ptr<gfx::Device> d, const std::string& e) {
            device = std::move(d); error = e; answered = true;
        })) {
        std::printf("TWINS SKIP: no WebGPU in this browser\n");
        return 77;
    }
    while (!answered) emscripten_sleep(10);
    if (!device) { std::printf("TWINS SKIP: %s\n", error.c_str()); return 77; }
    std::printf("TWINS device: %s\n", device->info().name.c_str());
    namespace t = computegpu::test;
    struct Family { const char* name; void (*run)(gfx::Device&); };
    const Family families[] = {
        {"noise", t::runNoise}, {"grid-fields", t::runGridFields}, {"bc", t::runBc}, {"gen", t::runGen},
        {"bake-sdf", t::runBakeSdf}, {"vision", t::runVision}, {"caves", t::runCaves},
        {"modeling-sdf", t::runModelingSdf}, {"modeling-bake", t::runModelingBake},
        {"terrain-brush", t::runTerrainBrush}, {"modeling-image", t::runModelingImage},
        {"fx-evolution", t::runFxEvolution}, {"video-color", t::runVideoColor}, {"speech", t::runSpeech},
        {"audio-notes", t::runAudioNotes}, {"neural", t::runNeural}, {"destruction", t::runDestruction},
        {"voice-denoise", t::runVoiceDenoise}, {"liqua", t::runLiqua}, {"gi", t::runGi}, {"orca", aiverse::nav::test::runOrca},
    };
    // A family that finds its twin unsupported prints "... SKIP" and returns: captured per family so a
    // skip is never counted as a pass.
    // ?only=noise,liqua runs a subset (recording a family's programs needs one run per missing kernel).
    char only[256] = {};
    EM_ASM({ var v = new URLSearchParams(location.search).get("only") || ""; stringToUTF8(v, $0, $1); }, only, int(sizeof only));
    const std::string filter = std::string(",") + only + ",";
    // ?log=1 also prints a passing family's own measurements (errors, sizes) for reports.
    const bool logAll = EM_ASM_INT({ return new URLSearchParams(location.search).get("log") === "1" ? 1 : 0; }) != 0;
    int passed = 0, skipped = 0, total = 0;
    for (const Family& f : families) {
        if (only[0] && filter.find(std::string(",") + f.name + ",") == std::string::npos) continue;
        ++total;
        std::ostringstream log;
        std::streambuf* old = std::cout.rdbuf(log.rdbuf());
        const double start = emscripten_get_now();
        std::string failure;
        try { f.run(*device); } catch (const std::exception& e) { failure = e.what(); }
        std::cout.rdbuf(old);
        const double ms = emscripten_get_now() - start;
        if (!failure.empty()) {
            std::printf("TWIN %s FAIL %s\n", f.name, failure.c_str());
            std::istringstream lines(log.str());   // the family's own measurements, for the report
            for (std::string l; std::getline(lines, l);) std::printf("TWIN %s   %s\n", f.name, l.c_str());
        }
        else if (log.str().find("SKIP") != std::string::npos) { ++skipped; std::printf("TWIN %s SKIP\n", f.name); }
        else {
            ++passed;
            std::printf("TWIN %s PASS %.0f ms\n", f.name, ms);
            std::istringstream lines(log.str());
            if (logAll) for (std::string l; std::getline(lines, l);) std::printf("TWIN %s   %s\n", f.name, l.c_str());
        }
        std::fflush(stdout);
    }
    std::printf("TWINS %d/%d passed, %d skipped\n", passed, total, skipped);
    return passed == total ? 0 : 1;
}
