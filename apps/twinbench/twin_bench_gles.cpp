// aiverse_twin_bench (OpenGL ES 3.1, EGL surfaceless): CPU reference vs GPU twin timings and parity. Exit 77 = no GLES 3.1.
#include "GlesHeadless.h"
#include "TwinBenchReport.h"
int main(int argc, char** argv) {
    aiverse::twinbench::BenchArgs args;
    if (!aiverse::twinbench::parseArgs(argc, argv, args)) return 2;
    aiverse::twinbench::Context context;
    if (!aiverse::twinbench::gles31Ready(context)) return 77;
    auto d = aiverse::gfx::createGLDevice(aiverse::gfx::Backend::GLES3);
    if (!d) return 1;
    auto cases = aiverse::twinbench::makeTwinBenchCases();
    return aiverse::twinbench::report(*d, aiverse::compute::runTwinBench(*d, cases, args.options), args);
}
