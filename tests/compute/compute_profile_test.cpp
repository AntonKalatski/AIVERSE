// CTest compute_profile: twin catalog lookups and ComputeProfiler / ComputeScope / GpuComputeScope behaviour with a
// device double that implements the gfx::Device scope-timing calls (no GPU needed).
#include "engine/compute/ComputeProfile.h"
#include "engine/gfx/GpuTimingRouter.h"
#include <cstdio>
#include <thread>
#include <vector>

using namespace aiverse::compute;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

struct FakeDevice {
    struct GpuTiming { uint64_t tag = 0; double milliseconds = 0; bool valid = false; };
    aiverse::gfx::GpuScopeTimingRouter router;
    uint64_t submitted = 1, completed = 0;
    bool open = false, refuse = false;
    uint64_t openTag = 0;
    std::vector<uint64_t> finished;          // tags whose scope ended, waiting to "complete" on the GPU
    std::vector<GpuTiming> ready;
    aiverse::gfx::GpuScopeTimingRouter& gpuScopeTimingRouter() { return router; }
    uint64_t gpuSubmissionFence() const { return submitted; }
    uint64_t gpuCompletedFence() const { return completed; }
    bool beginGpuScope(uint64_t tag) {
        if (open || refuse) return false;
        open = true; openTag = tag; return true;
    }
    void endGpuScope() { open = false; finished.push_back(openTag); }
    std::vector<GpuTiming> takeGpuScopeTimings() { auto r = ready; ready.clear(); return r; }
    void complete(double ms) {                // the GPU finishes everything encoded so far
        for (uint64_t t : finished) ready.push_back({t, ms, true});
        finished.clear();
        completed = submitted++;
    }
};

int main() {
    // Catalog
    CHECK(computeTwins().size() == kComputeTwinCount);
    const int orca = computeTwinIndex("nav.orca");
    CHECK(orca >= 0);
    CHECK(findComputeTwin("nav.orca")->switchableLive());
    CHECK(!findComputeTwin("bake.lightmap")->switchableLive());
    CHECK(!findComputeTwin("grid.watershed")->hasGpu());
    CHECK(computeTwinIndex("no.such") == -1);
    CHECK(twinCheckName(TwinCheck::Conservative) == "conservative");

    // Idle profiler: scopes do nothing.
    ComputeProfiler p;
    { ComputeScope s(&p, orca, ComputePath::Cpu); CHECK(!s.armed()); }
    { ComputeScope s(nullptr, orca, ComputePath::Cpu); CHECK(!s.armed()); }
    p.endFrame(1);
    CHECK(p.frames().empty());
    CHECK(!p.start(0) && !p.start(kMaxComputeCaptureFrames + 1));

    // CPU calls from several threads are all counted in the frame they ran in.
    CHECK(p.start(3));
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t)
        workers.emplace_back([&] { for (int i = 0; i < 250; ++i) { ComputeScope s(&p, orca, ComputePath::Cpu); s.transfer(16, 4); } });
    for (auto& w : workers) w.join();
    FakeDevice dev;
    p.endFrame(dev, 10, 12.5, 7.0);
    CHECK(p.frames().size() == 1);
    CHECK(p.frames()[0].index == 10 && p.frames()[0].cpuFrameMs == 12.5 && p.frames()[0].gpuFrameMs == 7.0);
    CHECK(p.frames()[0].twins[size_t(orca)].cpuCalls == 1000);
    CHECK(p.frames()[0].twins[size_t(orca)].uploadBytes == 16000 && p.frames()[0].twins[size_t(orca)].readbackBytes == 4000);
    CHECK(p.frames()[0].twins[size_t(orca)].gpuCalls == 0);

    // GPU call in frame 11; its timestamp completes after the frame closed and lands in frame 11's record.
    const int noise = computeTwinIndex("noise.integer_noise");
    { GpuComputeScope<FakeDevice> g(&p, noise, dev); CHECK(g.timed());
      // Nested scope: the backend refuses, the call is counted untimed.
      GpuComputeScope<FakeDevice> nested(&p, noise, dev); CHECK(!nested.timed()); }
    p.endFrame(dev, 11);
    CHECK(p.frames()[1].twins[size_t(noise)].gpuCalls == 2);
    CHECK(p.frames()[1].twins[size_t(noise)].gpuUntimed == 1);
    CHECK(p.frames()[1].twins[size_t(noise)].gpuTimed == 0);
    dev.complete(0.25);

    // Frame 12: another GPU call that completes before its frame closes.
    { GpuComputeScope<FakeDevice> g(&p, noise, dev); CHECK(g.timed()); }
    dev.complete(0.5);
    p.resolveGpu(dev);                       // mid-frame resolve: frame 11 gets 0.25 ms, frame 12's waits
    CHECK(p.frames()[1].twins[size_t(noise)].gpuTimed == 1);
    CHECK(p.frames()[1].twins[size_t(noise)].gpuNs == 250000);
    p.endFrame(dev, 12);
    CHECK(p.frames().size() == 3);
    CHECK(!p.capturing() && !p.active());   // target reached
    CHECK(p.frames()[2].twins[size_t(noise)].gpuTimed == 1 && p.frames()[2].twins[size_t(noise)].gpuNs == 500000);

    // Totals and stopped capture.
    auto t = p.totals();
    CHECK(t[size_t(orca)].cpuCalls == 1000 && t[size_t(noise)].gpuCalls == 3 && t[size_t(noise)].gpuNs == 750000);
    { ComputeScope s(&p, orca, ComputePath::Cpu); CHECK(!s.armed()); }
    p.endFrame(13);
    CHECK(p.frames().size() == 3);
    CHECK(p.droppedGpuScopes() == 0);

    // Restart clears everything.
    CHECK(p.start(1));
    CHECK(p.frames().empty());
    p.endFrame(dev, 20);
    CHECK(p.frames()[0].twins[size_t(noise)].calls() == 0);

    if (failures) { std::printf("compute_profile: %d failure(s)\n", failures); return 1; }
    std::printf("compute_profile: OK (%zu catalogued algorithms)\n", kComputeTwinCount);
    return 0;
}
