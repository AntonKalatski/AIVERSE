// AIVERSE compute policy: which path (CPU reference or GPU twin) each catalogued algorithm takes, per device.
//
// Modes per algorithm: Cpu, Gpu, or Auto. Auto follows the device's current load: every frame the host passes the
// measured CPU and GPU frame times; the policy estimates each algorithm's cost on both paths (measured while it runs,
// started from the twin bench on this device) and keeps the path that makes the frame shortest. A GPU-bound frame
// therefore moves work to the CPU and a CPU-bound frame moves it to the GPU.
//
// Safety of a switch:
//   - BitExact twins return the CPU's bits, so the path may change between any two calls, in both numeric modes, and
//     each machine may choose differently (the choice is local and never part of simulation state or checksums).
//   - Tolerance / Conservative twins change path only at a safe point the call site names (new request, rebuild,
//     load); until then the current path stays, so a result never jumps visibly in the middle of a sequence.
//   - A call whose result feeds simulation state in the deterministic numeric mode runs on the GPU only when its twin
//     is BitExact.
// Against flapping: a switch needs a clear gain (kMinGainMs and kMinGainRatio of the algorithm's cost) for kConfirmFrames frames in a row and at least kDwellFrames
// frames on the current path. When the other path's cost is unknown, a bit-exact twin probes it once every
// kProbeFrames frames (results are identical, so a probe is invisible).
//
// Owned by the host next to its ComputeProfiler; not a global. choose() is thread-safe (atomic reads); endFrame() and
// the setters run on the host thread.
#pragma once
#include "ComputeProfile.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <span>
#include <string_view>

namespace aiverse::compute {

enum class ComputeMode : uint8_t { Auto, Cpu, Gpu };
enum class SwitchReason : uint8_t { Mode, GpuUnavailable, GpuBound, CpuBound, Faster, Probe, ProbeDone, Thermal };

inline constexpr std::string_view computeModeName(ComputeMode m) {
    return m == ComputeMode::Cpu ? "cpu" : m == ComputeMode::Gpu ? "gpu" : "auto";
}
inline constexpr std::string_view switchReasonName(SwitchReason r) {
    switch (r) {
        case SwitchReason::Mode: return "mode";
        case SwitchReason::GpuUnavailable: return "gpu-unavailable";
        case SwitchReason::GpuBound: return "gpu-bound";
        case SwitchReason::CpuBound: return "cpu-bound";
        case SwitchReason::Faster: return "faster";
        case SwitchReason::Probe: return "probe";
        case SwitchReason::ProbeDone: return "probe-done";
        case SwitchReason::Thermal: return "thermal";
    }
    return "mode";
}

// Host-measured load of the frame that just ended. budgetMs: the frame time the host aims for (e.g. 16.7).
struct ComputeLoad {
    double cpuFrameMs = 0, gpuFrameMs = 0, budgetMs = 16.7;
    bool thermalThrottled = false;   // platform thermal state serious/critical: GPU costs are weighted up
};

// What a call site knows about this call.
struct ComputeCall {
    uint32_t elements = 0;           // input size (points, cells, agents...), for cost scaling; 0 = typical
    bool safePoint = false;          // a Tolerance/Conservative twin may change path here
    bool feedsSimulation = false;    // result enters simulation state
};

struct ComputeSwitch {
    uint64_t frame = 0;
    uint16_t twin = 0;
    ComputePath from = ComputePath::Cpu, to = ComputePath::Cpu;
    SwitchReason reason = SwitchReason::Mode;
    float cpuMs = 0, gpuMs = 0;      // estimated per-call costs at the decision (GPU = max of GPU timeline and host wait)
};

class ComputePolicy {
public:
    static constexpr double kMinGainMs = 0.25, kMinGainRatio = 0.05;   // of the algorithm's CPU + GPU cost
    static constexpr uint32_t kConfirmFrames = 8, kDwellFrames = 60, kProbeFrames = 600;
    static constexpr double kThermalGpuWeight = 1.5;
    static constexpr size_t kLogSize = 64;

    ComputePolicy() {
        for (auto& t : twins_) t.path.store(uint8_t(ComputePath::Cpu), std::memory_order_relaxed);
    }
    ComputePolicy(const ComputePolicy&) = delete;
    ComputePolicy& operator=(const ComputePolicy&) = delete;

    // Host setup. A twin is GPU-capable only after the host confirmed its kernels run on this device.
    void setGpuAvailable(int twin, bool available) {
        if (!valid(twin)) return;
        const TwinInfo& info = computeTwins()[size_t(twin)];
        twins_[size_t(twin)].gpuAvailable = available && info.hasGpu();
        apply(twin);
    }
    void setMode(int twin, ComputeMode mode) {
        if (!valid(twin)) return;
        twins_[size_t(twin)].mode = mode;
        apply(twin);
    }
    void setAllModes(ComputeMode mode) { for (int i = 0; i < int(kComputeTwinCount); ++i) setMode(i, mode); }
    void setDeterministic(bool on) { deterministic_ = on; }

    // Start-up estimate on this device, e.g. from runTwinBench: per-call costs at `elements`.
    void seed(int twin, uint32_t elements, double cpuMs, double gpuMs) {
        if (!valid(twin) || elements == 0) return;
        Twin& t = twins_[size_t(twin)];
        if (cpuMs > 0) t.cpu = {cpuMs / elements, true};
        if (gpuMs > 0) t.gpu = {gpuMs / elements, true};
        uint32_t none = 0;   // until a call reports its size, decide at the seeded size
        t.lastElements.compare_exchange_strong(none, elements, std::memory_order_relaxed);
    }

    ComputeMode mode(int twin) const { return valid(twin) ? twins_[size_t(twin)].mode : ComputeMode::Cpu; }
    bool gpuAvailable(int twin) const { return valid(twin) && twins_[size_t(twin)].gpuAvailable; }
    ComputePath current(int twin) const {
        return valid(twin) ? ComputePath(twins_[size_t(twin)].path.load(std::memory_order_relaxed)) : ComputePath::Cpu;
    }
    // Estimated per-element costs (ms), 0 when unknown.
    double cpuCostPerElement(int twin) const { return valid(twin) ? twins_[size_t(twin)].cpu.perElementMs : 0; }
    double gpuCostPerElement(int twin) const { return valid(twin) ? twins_[size_t(twin)].gpu.perElementMs : 0; }
    // Input size of the last call (or the seeded size), 0 when the algorithm was never called nor seeded.
    uint32_t lastElements(int twin) const { return valid(twin) ? twins_[size_t(twin)].lastElements.load(std::memory_order_relaxed) : 0; }

    // Path for one call (any thread). Applies the switch-safety rules to the path the policy wants.
    ComputePath choose(int twin, const ComputeCall& call = {}) {
        if (!valid(twin)) return ComputePath::Cpu;
        Twin& t = twins_[size_t(twin)];
        const TwinInfo& info = computeTwins()[size_t(twin)];
        if (call.feedsSimulation && deterministic_ && info.check != TwinCheck::BitExact) return ComputePath::Cpu;
        if (call.elements) t.lastElements.store(call.elements, std::memory_order_relaxed);
        const auto want = ComputePath(t.path.load(std::memory_order_relaxed));
        const auto running = ComputePath(t.running.load(std::memory_order_relaxed));
        if (want == running) return running;
        if (info.switchableLive() || call.safePoint || t.mode != ComputeMode::Auto) {
            t.running.store(uint8_t(want), std::memory_order_relaxed);
            return want;
        }
        return running;   // wait for a safe point
    }
    // The path the last choose() call actually used (differs from current() while a switch waits for a safe point).
    ComputePath running(int twin) const {
        return valid(twin) ? ComputePath(twins_[size_t(twin)].running.load(std::memory_order_relaxed)) : ComputePath::Cpu;
    }

    // Host thread, once per frame, after profiler.endFrame(): learns costs from the profiler's last frame and its
    // resolved GPU samples, then re-decides every Auto algorithm. The profiler must be monitoring (setMonitoring).
    void endFrame(ComputeProfiler& profiler, const ComputeLoad& load) {
        const ComputeFrame& f = profiler.lastFrame();
        const auto gpu = profiler.takeGpuSamples();
        ++frame_;
        for (size_t i = 0; i < kComputeTwinCount; ++i) learn(i, f.twins[i], gpu[i]);
        for (size_t i = 0; i < kComputeTwinCount; ++i) decide(int(i), load);
    }

    // Last switches, oldest first.
    std::vector<ComputeSwitch> switches() const {
        std::vector<ComputeSwitch> out;
        const size_t n = std::min(logCount_, kLogSize);
        for (size_t k = 0; k < n; ++k) out.push_back(log_[(logCount_ - n + k) % kLogSize]);
        return out;
    }
    uint64_t frame() const { return frame_; }

private:
    struct Cost { double perElementMs = 0; bool known = false; };
    struct Twin {
        ComputeMode mode = ComputeMode::Auto;
        bool gpuAvailable = false;
        std::atomic<uint8_t> path{0}, running{0};
        std::atomic<uint32_t> lastElements{0};
        Cost cpu, gpu, gpuHost;
        uint32_t confirm = 0;
        uint64_t sinceSwitch = 0, sinceProbe = 0;
        bool probing = false;
        ComputePath probeReturn = ComputePath::Cpu;
    };
    static bool valid(int twin) { return twin >= 0 && size_t(twin) < kComputeTwinCount; }

    static void blend(Cost& c, double perElementMs) {
        if (!(perElementMs > 0) || !std::isfinite(perElementMs)) return;
        c.perElementMs = c.known ? c.perElementMs * 0.8 + perElementMs * 0.2 : perElementMs;
        c.known = true;
    }

    void learn(size_t i, const TwinFrameStats& s, const TwinFrameStats& g) {
        Twin& t = twins_[i];
        const double e = double(std::max<uint32_t>(1, t.lastElements.load(std::memory_order_relaxed)));
        if (s.cpuCalls) blend(t.cpu, double(s.cpuNs) * 1e-6 / s.cpuCalls / e);
        if (s.gpuCalls) blend(t.gpuHost, double(s.gpuHostNs) * 1e-6 / s.gpuCalls / e);
        if (g.gpuTimed) blend(t.gpu, double(g.gpuNs) * 1e-6 / g.gpuTimed / e);
    }

    void record(int twin, ComputePath from, ComputePath to, SwitchReason why, double cpuMs, double gpuMs) {
        log_[logCount_ % kLogSize] = {frame_, uint16_t(twin), from, to, why, float(cpuMs), float(gpuMs)};
        ++logCount_;
    }

    void setPath(int twin, ComputePath to, SwitchReason why, double cpuMs = 0, double gpuMs = 0) {
        Twin& t = twins_[size_t(twin)];
        const auto from = ComputePath(t.path.load(std::memory_order_relaxed));
        if (from == to) return;
        t.path.store(uint8_t(to), std::memory_order_relaxed);
        t.sinceSwitch = 0;
        t.confirm = 0;
        record(twin, from, to, why, cpuMs, gpuMs);
    }

    // Forced modes and availability.
    void apply(int twin) {
        Twin& t = twins_[size_t(twin)];
        // the log keeps the current estimates at the call size, so a manual switch can be compared afterwards
        const double e = double(t.lastElements.load(std::memory_order_relaxed));
        const double cpu = t.cpu.perElementMs * e, gpu = std::max(t.gpu.perElementMs, t.gpuHost.perElementMs) * e;
        if (t.mode == ComputeMode::Cpu) setPath(twin, ComputePath::Cpu, SwitchReason::Mode, cpu, gpu);
        else if (t.mode == ComputeMode::Gpu)
            setPath(twin, t.gpuAvailable ? ComputePath::Gpu : ComputePath::Cpu,
                    t.gpuAvailable ? SwitchReason::Mode : SwitchReason::GpuUnavailable, cpu, gpu);
        else if (!t.gpuAvailable) setPath(twin, ComputePath::Cpu, SwitchReason::GpuUnavailable, cpu, gpu);
    }

    void decide(int twin, const ComputeLoad& load) {
        Twin& t = twins_[size_t(twin)];
        ++t.sinceSwitch;
        ++t.sinceProbe;
        if (t.mode != ComputeMode::Auto || !t.gpuAvailable) return;
        const auto cur = ComputePath(t.path.load(std::memory_order_relaxed));
        const TwinInfo& info = computeTwins()[size_t(twin)];
        if (t.probing) {   // one frame on the other path was enough to measure it
            t.probing = false;
            setPath(twin, t.probeReturn, SwitchReason::ProbeDone);
            return;
        }
        const double e = double(std::max<uint32_t>(1, t.lastElements.load(std::memory_order_relaxed)));
        if (!t.cpu.known || !(t.gpu.known || t.gpuHost.known)) {
            if (info.switchableLive() && t.sinceProbe >= kProbeFrames && t.sinceSwitch >= kDwellFrames) {
                t.sinceProbe = 0;
                t.probing = true;
                t.probeReturn = cur;
                setPath(twin, cur == ComputePath::Cpu ? ComputePath::Gpu : ComputePath::Cpu, SwitchReason::Probe);
            }
            return;
        }
        const double gpuWeight = load.thermalThrottled ? kThermalGpuWeight : 1.0;
        const double cpuCost = t.cpu.perElementMs * e;
        const double gpuTimeline = (t.gpu.known ? t.gpu.perElementMs : t.gpuHost.perElementMs) * e * gpuWeight;
        const double gpuHost = t.gpuHost.known ? t.gpuHost.perElementMs * e : 0.0;
        // Remove this algorithm's current share from the measured frame, then add each candidate's share.
        const double cpuBase = std::max(0.0, load.cpuFrameMs - (cur == ComputePath::Cpu ? cpuCost : gpuHost));
        const double gpuBase = std::max(0.0, load.gpuFrameMs - (cur == ComputePath::Gpu ? gpuTimeline : 0.0));
        const double ifCpu = std::max(cpuBase + cpuCost, gpuBase);
        const double ifGpu = std::max(cpuBase + gpuHost, gpuBase + gpuTimeline);
        const ComputePath better = ifGpu < ifCpu ? ComputePath::Gpu : ComputePath::Cpu;
        const double gain = std::abs(ifCpu - ifGpu);
        // The gain must be clear against both noise floors: an absolute one and a share of the algorithm's own cost.
        if (better == cur || gain < std::max(kMinGainMs, kMinGainRatio * (cpuCost + gpuTimeline))) {
            t.confirm = 0;
            return;
        }
        if (++t.confirm < kConfirmFrames || t.sinceSwitch < kDwellFrames) return;
        SwitchReason why = SwitchReason::Faster;
        if (load.thermalThrottled && better == ComputePath::Cpu) why = SwitchReason::Thermal;
        else if (gpuBase > cpuBase && better == ComputePath::Cpu) why = SwitchReason::GpuBound;
        else if (cpuBase > gpuBase && better == ComputePath::Gpu) why = SwitchReason::CpuBound;
        setPath(twin, better, why, cpuCost, std::max(gpuTimeline, gpuHost));
    }

    std::array<Twin, kComputeTwinCount> twins_{};
    bool deterministic_ = false;
    uint64_t frame_ = 0;
    std::array<ComputeSwitch, kLogSize> log_{};
    size_t logCount_ = 0;
};

// What a host hands to its call sites: both may be null (then every call runs the CPU reference, unmeasured).
struct ComputeContext {
    ComputeProfiler* profiler = nullptr;
    ComputePolicy* policy = nullptr;
    ComputePath choose(int twin, const ComputeCall& call = {}) const {
        return policy ? policy->choose(twin, call) : ComputePath::Cpu;
    }
};

}  // namespace aiverse::compute
