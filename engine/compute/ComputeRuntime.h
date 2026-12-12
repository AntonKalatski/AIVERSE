// Host bundle for runtime CPU/GPU selection: one ComputeProfiler, one ComputePolicy and a dedicated compute device,
// owned by a game host (GameClient, a server, a tool) - never global. The host calls frame() once per frame with its
// measured CPU and GPU frame times; call sites receive context() and device() (e.g. GameCore::setCompute).
//
// The compute device is separate from the window's render device because GPU twins open their own GPU frame and wait
// for it (the render frame must never be interrupted). It is created on first need by the factory the host supplies
// (headless Vulkan / Metal); a factory that returns null, or ComputeMode::Cpu everywhere, keeps every algorithm on
// the CPU. Destroy users of the device (simulations) before this object.
#pragma once
#include "ComputePolicy.h"
#include "engine/gfx/Gfx.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::compute {

// "auto" / "cpu" / "gpu" (case-sensitive); anything else = fallback.
inline ComputeMode parseComputeMode(std::string_view s, ComputeMode fallback = ComputeMode::Auto) {
    if (s == "auto") return ComputeMode::Auto;
    if (s == "cpu" || s == "off") return ComputeMode::Cpu;
    if (s == "gpu") return ComputeMode::Gpu;
    return fallback;
}

class ComputeRuntime {
public:
    using DeviceFactory = std::function<std::unique_ptr<gfx::Device>()>;
    explicit ComputeRuntime(DeviceFactory factory = {}, ComputeMode mode = ComputeMode::Auto) : factory_(std::move(factory)) {
        profiler_.setMonitoring(true);   // the policy learns from every frame; the cost is a few relaxed atomics per call
        policy_.setAllModes(mode);
    }
    ComputeRuntime(const ComputeRuntime&) = delete;
    ComputeRuntime& operator=(const ComputeRuntime&) = delete;
    ~ComputeRuntime() { shutdown(); }

    ComputeContext context() { return {&profiler_, &policy_}; }
    ComputeProfiler& profiler() { return profiler_; }
    ComputePolicy& policy() { return policy_; }
    // The compute device, created on first call (null when the factory has none or creation failed once).
    gfx::Device* device() {
        if (!device_ && !tried_ && factory_) {
            tried_ = true;
            try { device_ = factory_(); } catch (...) { device_.reset(); }
            if (device_ && !device_->gpuHealthy()) device_.reset();
        }
        return device_.get();
    }
    bool deviceCreated() const { return device_ != nullptr; }
    // Host thread, once per frame after the simulation stepped: resolve GPU timings, close the profiler frame and let
    // the policy re-decide paths from the current device load.
    void frame(double cpuFrameMs, double gpuFrameMs, bool thermalThrottled = false) {
        if (device_) profiler_.endFrame(*device_, frame_, cpuFrameMs, gpuFrameMs);
        else profiler_.endFrame(frame_, cpuFrameMs, gpuFrameMs);
        ComputeLoad load;
        load.cpuFrameMs = cpuFrameMs;
        load.gpuFrameMs = gpuFrameMs;
        load.thermalThrottled = thermalThrottled;
        policy_.endFrame(profiler_, load);
        // Studio view: per-algorithm cost per frame (EWMA), whether it ever ran here, and a short frame history.
        const ComputeFrame& f = profiler_.lastFrame();
        HistoryFrame h{float(cpuFrameMs), float(gpuFrameMs), 0, 0};
        for (size_t i = 0; i < kComputeTwinCount; ++i) {
            const TwinFrameStats& s = f.twins[i];
            if (s.calls()) seen_[i] = true;
            const double cpu = double(s.cpuNs) / 1e6, gpu = double(s.gpuNs ? s.gpuNs : s.gpuHostNs) / 1e6;
            h.computeCpuMs += float(cpu);
            h.computeGpuMs += float(gpu);
            if (seen_[i]) {
                avgCpuMs_[i] += (cpu - avgCpuMs_[i]) * kAverage;
                avgGpuMs_[i] += (gpu - avgGpuMs_[i]) * kAverage;
            }
        }
        history_[size_t(frame_ % kHistory)] = h;
        ++frame_;
    }
    // Studio / MCP view.
    static constexpr size_t kHistory = 120;
    static constexpr double kAverage = 0.1;   // EWMA weight of the newest frame
    struct HistoryFrame { float cpuFrameMs, gpuFrameMs, computeCpuMs, computeGpuMs; };
    // Oldest first, at most kHistory frames.
    std::vector<HistoryFrame> history() const {
        std::vector<HistoryFrame> out;
        const uint64_t n = std::min<uint64_t>(frame_, kHistory);
        for (uint64_t k = frame_ - n; k < frame_; ++k) out.push_back(history_[size_t(k % kHistory)]);
        return out;
    }
    bool seen(int twin) const { return twin >= 0 && size_t(twin) < kComputeTwinCount && seen_[size_t(twin)]; }
    double averageCpuMs(int twin) const { return seen(twin) ? avgCpuMs_[size_t(twin)] : 0; }
    double averageGpuMs(int twin) const { return seen(twin) ? avgGpuMs_[size_t(twin)] : 0; }
    uint64_t frames() const { return frame_; }
    void shutdown() {
        if (device_) device_->waitForSubmittedGpuWork();
        device_.reset();
    }

private:
    DeviceFactory factory_;
    ComputeProfiler profiler_;
    ComputePolicy policy_;
    std::unique_ptr<gfx::Device> device_;
    bool tried_ = false;
    uint64_t frame_ = 0;
    std::array<bool, kComputeTwinCount> seen_{};
    std::array<double, kComputeTwinCount> avgCpuMs_{}, avgGpuMs_{};
    std::array<HistoryFrame, kHistory> history_{};
};

}  // namespace aiverse::compute
