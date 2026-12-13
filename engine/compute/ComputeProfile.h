// AIVERSE compute profiler: where each catalogued compute algorithm ran (CPU reference or GPU twin) and what it
// cost, per frame, for a bounded capture window. Read by Studio (Compute Profiler panel), MCP and the CPU/GPU
// execution policy.
//
// - Owned by a host (game runtime, tool, bench); never a global. Call sites receive a ComputeProfiler* (null = off).
// - Off by default: a scope then costs one pointer test and one relaxed atomic load, and allocates nothing.
// - While capturing, counters are lock-free atomics indexed by catalog row, so CPU paths on worker threads are
//   counted without locks or allocation. GPU timestamp scopes are begun and resolved on the device's render owner
//   thread through the device's own gfx::GpuScopeTimingRouter (no new GPU timer, no readback stall).
// - Measurements never enter ECS or simulation state; a profile cannot change a result.
#pragma once
#include "ComputeTwinCatalog.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <type_traits>
#include <cstdint>
#include <vector>

namespace aiverse::compute {

enum class ComputePath : uint8_t { Cpu, Gpu };

inline constexpr size_t kComputeTwinCount = std::size(detail::kTwins);
inline constexpr uint32_t kMaxComputeCaptureFrames = 600;

// One algorithm in one frame. `gpuNs` is the GPU timeline of the timed GPU scopes (it arrives a few frames late and
// is written back into the frame that issued it); `gpuHostNs` is the CPU time spent encoding / waiting on the GPU path.
struct TwinFrameStats {
    uint32_t cpuCalls = 0, gpuCalls = 0, gpuTimed = 0, gpuUntimed = 0;
    uint64_t cpuNs = 0, gpuHostNs = 0, gpuNs = 0;
    uint64_t uploadBytes = 0, readbackBytes = 0;
    uint32_t calls() const { return cpuCalls + gpuCalls; }
};

struct ComputeFrame {
    uint64_t index = 0;               // host frame/tick number given to endFrame
    double cpuFrameMs = 0, gpuFrameMs = 0;   // host-measured whole-frame times (0 = unknown)
    std::array<TwinFrameStats, kComputeTwinCount> twins{};
};

class ComputeProfiler {
public:
    ComputeProfiler() { pendingGpu_.reserve(kMaxPendingGpu); }
    ComputeProfiler(const ComputeProfiler&) = delete;
    ComputeProfiler& operator=(const ComputeProfiler&) = delete;

    // Counting is on while a capture runs or monitoring is enabled (the automatic CPU/GPU policy monitors).
    bool active() const { return capturing() || monitoring(); }
    bool capturing() const { return capturing_.load(std::memory_order_relaxed); }
    bool monitoring() const { return monitoring_.load(std::memory_order_relaxed); }
    uint32_t target() const { return target_; }
    const std::vector<ComputeFrame>& frames() const { return frames_; }
    // The most recently closed frame (while active), captured or not.
    const ComputeFrame& lastFrame() const { return last_; }
    uint64_t droppedGpuScopes() const { return droppedGpu_; }

    // Continuous per-frame counting without keeping a capture (no allocation). Used by ComputePolicy.
    void setMonitoring(bool on) {
        if (on && !active()) resetLive();
        monitoring_.store(on, std::memory_order_relaxed);
    }

    // Starts a capture of `frames` completed frames (1..kMaxComputeCaptureFrames). Allocates here, not per call.
    bool start(uint32_t frames) {
        if (frames == 0 || frames > kMaxComputeCaptureFrames) return false;
        if (!active()) resetLive();
        frames_.clear();
        frames_.reserve(frames);
        droppedGpu_ = 0;
        target_ = frames;
        captureBase_ = closed_;
        capturing_.store(true, std::memory_order_relaxed);
        return true;
    }
    // Ends the capture; completed frames stay readable. Late GPU samples of kept frames still resolve.
    void stop() { capturing_.store(false, std::memory_order_relaxed); }

    // Thread-safe counters (any thread). `twin` is a computeTwins() index; out-of-range indices are ignored.
    void addCall(int twin, ComputePath path, uint64_t ns) {
        if (!valid(twin)) return;
        Live& l = live_[size_t(twin)];
        if (path == ComputePath::Cpu) {
            l.cpuCalls.fetch_add(1, std::memory_order_relaxed);
            l.cpuNs.fetch_add(ns, std::memory_order_relaxed);
        } else {
            l.gpuCalls.fetch_add(1, std::memory_order_relaxed);
            l.gpuHostNs.fetch_add(ns, std::memory_order_relaxed);
        }
    }
    // Host time of a call already counted (e.g. upload, wait and readback around a GpuComputeScope that covers only
    // the encode): a synchronous GPU path blocks the caller for all of it.
    void addHostTime(int twin, ComputePath path, uint64_t ns) {
        if (!valid(twin)) return;
        (path == ComputePath::Cpu ? live_[size_t(twin)].cpuNs : live_[size_t(twin)].gpuHostNs).fetch_add(ns, std::memory_order_relaxed);
    }
    void addTransfer(int twin, uint64_t uploadBytes, uint64_t readbackBytes) {
        if (!valid(twin)) return;
        live_[size_t(twin)].upload.fetch_add(uploadBytes, std::memory_order_relaxed);
        live_[size_t(twin)].readback.fetch_add(readbackBytes, std::memory_order_relaxed);
    }

    // Render owner thread: a GPU scope with `tag` (0 = the backend refused a timestamp scope) was issued for `twin`.
    void pendGpu(int twin, uint64_t tag) {
        if (!valid(twin) || !active()) return;
        if (!tag) {
            live_[size_t(twin)].gpuUntimed.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (pendingGpu_.size() >= kMaxPendingGpu) { ++droppedGpu_; return; }
        pendingGpu_.push_back({tag, closed_, uint32_t(twin), 0});
    }

    // Closes the current frame (host thread, once per frame/tick). Resolves finished GPU scopes through the device's
    // router: DeviceLike = gfx::Device or a test double with the same scope-timing calls.
    template <class DeviceLike>
        requires(!std::is_arithmetic_v<DeviceLike>)
    void endFrame(DeviceLike& device, uint64_t frameIndex, double cpuFrameMs = 0, double gpuFrameMs = 0) {
        resolveGpu(device);
        endFrame(frameIndex, cpuFrameMs, gpuFrameMs);
    }
    void endFrame(uint64_t frameIndex, double cpuFrameMs = 0, double gpuFrameMs = 0) {
        if (!active()) return;
        last_.index = frameIndex;
        last_.cpuFrameMs = cpuFrameMs;
        last_.gpuFrameMs = gpuFrameMs;
        for (size_t i = 0; i < kComputeTwinCount; ++i) {
            Live& l = live_[i];
            TwinFrameStats& s = last_.twins[i];
            s.cpuCalls = l.cpuCalls.exchange(0, std::memory_order_relaxed);
            s.gpuCalls = l.gpuCalls.exchange(0, std::memory_order_relaxed);
            s.gpuUntimed = l.gpuUntimed.exchange(0, std::memory_order_relaxed);
            s.cpuNs = l.cpuNs.exchange(0, std::memory_order_relaxed);
            s.gpuHostNs = l.gpuHostNs.exchange(0, std::memory_order_relaxed);
            s.uploadBytes = l.upload.exchange(0, std::memory_order_relaxed);
            s.readbackBytes = l.readback.exchange(0, std::memory_order_relaxed);
            s.gpuNs = openFrameGpu_[i].gpuNs;   // GPU samples that finished before their frame closed
            s.gpuTimed = openFrameGpu_[i].gpuTimed;
        }
        openFrameGpu_ = {};
        ++closed_;
        if (capturing()) {
            frames_.push_back(last_);
            if (frames_.size() >= target_) stop();
        }
    }

    // Resolves GPU scope samples into the frames that issued them. Call each frame while samples are pending, also
    // after stop(). A sample the router no longer holds after kGpuRetentionPolls polls counts as dropped.
    template <class DeviceLike>
    void resolveGpu(DeviceLike& device) {
        if (pendingGpu_.empty()) return;
        auto& router = device.gpuScopeTimingRouter();
        router.poll(device);
        size_t keep = 0;
        for (PendingGpu& p : pendingGpu_) {
            if (auto sample = router.take(p.tag)) {
                if (sample->valid) {
                    const uint64_t ns = uint64_t(std::max(0.0, sample->milliseconds) * 1e6);
                    recentGpu_[p.twin].gpuNs += ns;
                    ++recentGpu_[p.twin].gpuTimed;
                    TwinFrameStats* s = nullptr;
                    if (p.frame == closed_) s = &openFrameGpu_[p.twin];
                    else if (p.frame >= captureBase_ && p.frame - captureBase_ < frames_.size())
                        s = &frames_[size_t(p.frame - captureBase_)].twins[p.twin];
                    if (s) { s->gpuNs += ns; ++s->gpuTimed; }
                }
                continue;
            }
            if (++p.polls > kGpuRetentionPolls) { ++droppedGpu_; continue; }   // the router gave up on it
            pendingGpu_[keep++] = p;
        }
        pendingGpu_.resize(keep);
    }

    // GPU timeline samples resolved since the last call, per algorithm (gpuNs, gpuTimed only). The policy drains this.
    std::array<TwinFrameStats, kComputeTwinCount> takeGpuSamples() {
        auto out = recentGpu_;
        recentGpu_ = {};
        return out;
    }

    // Sum over the captured frames per algorithm (Studio summary, MCP, policy priors).
    std::array<TwinFrameStats, kComputeTwinCount> totals() const {
        std::array<TwinFrameStats, kComputeTwinCount> t{};
        for (const ComputeFrame& f : frames_)
            for (size_t i = 0; i < kComputeTwinCount; ++i) {
                const TwinFrameStats& s = f.twins[i];
                TwinFrameStats& o = t[i];
                o.cpuCalls += s.cpuCalls; o.gpuCalls += s.gpuCalls; o.gpuTimed += s.gpuTimed; o.gpuUntimed += s.gpuUntimed;
                o.cpuNs += s.cpuNs; o.gpuHostNs += s.gpuHostNs; o.gpuNs += s.gpuNs;
                o.uploadBytes += s.uploadBytes; o.readbackBytes += s.readbackBytes;
            }
        return t;
    }

private:
    struct Live {
        std::atomic<uint32_t> cpuCalls{0}, gpuCalls{0}, gpuUntimed{0};
        std::atomic<uint64_t> cpuNs{0}, gpuHostNs{0}, upload{0}, readback{0};
    };
    struct PendingGpu { uint64_t tag = 0; uint64_t frame = 0; uint32_t twin = 0, polls = 0; };
    static constexpr size_t kMaxPendingGpu = 64;          // = GpuScopeTimingRouter capacity
    static constexpr uint32_t kGpuRetentionPolls = 240;   // = router retention in completed fences

    static bool valid(int twin) { return twin >= 0 && size_t(twin) < kComputeTwinCount; }
    void resetLive() {
        for (Live& l : live_) {
            l.cpuCalls = 0; l.gpuCalls = 0; l.gpuUntimed = 0;
            l.cpuNs = 0; l.gpuHostNs = 0; l.upload = 0; l.readback = 0;
        }
        openFrameGpu_ = {};
        recentGpu_ = {};
        pendingGpu_.clear();
    }

    std::atomic<bool> capturing_{false}, monitoring_{false};
    uint32_t target_ = 0;
    uint64_t closed_ = 0;          // frames closed while active: the id of the open frame
    uint64_t captureBase_ = 0;     // closed_ when the current capture started
    std::array<Live, kComputeTwinCount> live_{};
    // A GPU sample can complete before its own frame closes (fast backends, or resolveGpu called mid-frame): it waits
    // here and goes into that frame's record when endFrame closes it.
    std::array<TwinFrameStats, kComputeTwinCount> openFrameGpu_{};
    std::array<TwinFrameStats, kComputeTwinCount> recentGpu_{};
    ComputeFrame last_{};
    std::vector<ComputeFrame> frames_;
    std::vector<PendingGpu> pendingGpu_;
    uint64_t droppedGpu_ = 0;
};

// Times one call of a catalogued algorithm on the path that actually ran. No-op when `profiler` is null or idle.
class ComputeScope {
public:
    ComputeScope(ComputeProfiler* profiler, int twin, ComputePath path)
        : profiler_(profiler && profiler->active() ? profiler : nullptr), twin_(twin), path_(path) {
        if (profiler_) start_ = Clock::now();
    }
    ~ComputeScope() {
        if (!profiler_) return;
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_).count();
        profiler_->addCall(twin_, path_, uint64_t(std::max<int64_t>(0, ns)));
    }
    ComputeScope(const ComputeScope&) = delete;
    ComputeScope& operator=(const ComputeScope&) = delete;
    void transfer(uint64_t uploadBytes, uint64_t readbackBytes) {
        if (profiler_) profiler_->addTransfer(twin_, uploadBytes, readbackBytes);
    }
    bool armed() const { return profiler_ != nullptr; }

private:
    using Clock = std::chrono::steady_clock;
    ComputeProfiler* profiler_;
    int twin_;
    ComputePath path_;
    Clock::time_point start_{};
};

// GPU path of a catalogued algorithm: host time (ComputeScope) plus a GPU timestamp scope around the encoded work.
// Begin outside a render pass, inside a GPU frame, on the render owner thread. Backends reject nested scopes; such a
// call is counted as untimed instead of failing.
template <class DeviceLike>
class GpuComputeScope {
public:
    GpuComputeScope(ComputeProfiler* profiler, int twin, DeviceLike& device)
        : host_(profiler, twin, ComputePath::Gpu), profiler_(host_.armed() ? profiler : nullptr), device_(device),
          twin_(twin) {
        if (profiler_) tag_ = device_.gpuScopeTimingRouter().begin(device_);
    }
    ~GpuComputeScope() {
        if (!profiler_) return;
        if (tag_) device_.endGpuScope();
        profiler_->pendGpu(twin_, tag_);
    }
    GpuComputeScope(const GpuComputeScope&) = delete;
    GpuComputeScope& operator=(const GpuComputeScope&) = delete;
    void transfer(uint64_t uploadBytes, uint64_t readbackBytes) { host_.transfer(uploadBytes, readbackBytes); }
    bool timed() const { return tag_ != 0; }

private:
    ComputeScope host_;
    ComputeProfiler* profiler_;
    DeviceLike& device_;
    int twin_;
    uint64_t tag_ = 0;
};

}  // namespace aiverse::compute
