// Dependency check for the catalogue additions shared with Compute Profiler.
// The profiler has no LIQUA-specific state. Test through its public API.
#include "engine/compute/ComputeProfile.h"
#include <cstdio>

int main() {
    using namespace aiverse::compute;
    const char* ids[] = {"fluid.liqua_substep","fluid.liqua_lattice","fluid.liqua_smoke",
                         "fluid.liqua_flip","fluid.liqua_apic","fluid.liqua_flood","fluid.liqua_mesh"};
    ComputeProfiler profiler;
    if (!profiler.start(1)) return 1;
    unsigned n = 0;
    for (auto id : ids) {
        const auto* entry = findComputeTwin(id);
        const auto index = computeTwinIndex(id);
        const bool mesh = std::string_view(id) == "fluid.liqua_mesh";
        if (!entry || index < 0 || entry->area != "fluid" || !entry->hasGpu() ||
            entry->check != (mesh ? TwinCheck::Tolerance : TwinCheck::BitExact) ||
            entry->switchableLive() != !mesh) return 2;
        ComputeScope scope(&profiler,index,ComputePath::Cpu);
        if (!scope.armed()) return 3;
        ++n;
        scope.transfer(16*n,4*n);
    }
    profiler.endFrame(42);
    if (profiler.frames().size()!=1 || profiler.frames()[0].index!=42) return 4;
    n = 0;
    for (auto id : ids) {
        const auto& stats = profiler.frames()[0].twins[size_t(computeTwinIndex(id))];
        ++n;
        if (stats.cpuCalls!=1 || stats.gpuCalls || stats.uploadBytes!=16*n || stats.readbackBytes!=4*n) return 5;
    }
    std::printf("LIQUA Compute Profiler PASS %u independent catalogue counters, mesh tolerance, six exact twins\n",n);
}
