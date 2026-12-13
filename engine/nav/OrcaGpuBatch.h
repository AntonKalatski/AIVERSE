// Runs one ORCA step for a batch of agents on a compute device through the GPU twin (GpuOrca.h), synchronously, and
// returns the new velocities. Bit-identical to calling orcaAgentLine + orcaSolve on the CPU for the same neighbour
// lists, so a caller may pick either path on any tick (engine/compute/ComputePolicy.h, twin "nav.orca").
//
// The device is a dedicated compute device owned by the host (never the window's render device: this opens its own
// GPU frame). Buffers grow to the largest batch and are reused. Call shutdown(device) before the device goes away.
#pragma once
#include "GpuOrca.h"
#include "engine/compute/ComputeProfile.h"
#include <chrono>
#include <span>
#include <vector>

namespace aiverse::nav {

class OrcaGpuBatch {
public:
    // Neighbour list per agent: `stride` = K + 1 uints (count, then index | 0x80000000 for responsibility 1/2).
    // Returns false (and leaves `out` unspecified) when the device cannot run the batch; the caller then uses the CPU.
    bool run(gfx::Device& d, compute::ComputeProfiler* profiler, std::span<const GpuOrcaAgent> agents,
             std::span<const uint32_t> neighbours, uint32_t k, Fixed invTimeHorizon, Fixed invDt, std::vector<Vec2>& out) {
        const uint32_t n = uint32_t(agents.size());
        if (!n || !k || k > kGpuOrcaMaxNeighbours || n > kMaxGpuQueryEntries || neighbours.size() != size_t(n) * (k + 1))
            return false;
        if (owner_ != &d) {
            shutdown();
            if (!GpuOrca::supported(d) || !orca_.initialize(d)) return false;
            owner_ = &d;
        }
        if (!reserve(d, n, k)) return false;
        GpuOrcaParams p;
        p.info = {n, k, 0, 0};
        const auto th = gpuFixedWords(invTimeHorizon), dt = gpuFixedWords(invDt);
        p.horizon = {th[0], th[1], dt[0], dt[1]};
        static const int kTwin = compute::computeTwinIndex("nav.orca");
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        Clock::duration scoped{};
        bool ok = false;
        {
            d.beginFrame(8, 8);
            d.updateBuffer(b_.agents, agents.data(), agents.size_bytes(), 0);
            d.updateBuffer(b_.neighbours, neighbours.data(), neighbours.size_bytes(), 0);
            const auto s0 = Clock::now();
            {
                compute::GpuComputeScope<gfx::Device> scope(profiler, kTwin, d);
                scope.transfer(agents.size_bytes() + neighbours.size_bytes(), size_t(n) * 32);
                ok = orca_.encode(d, b_, p);
            }
            scoped = Clock::now() - s0;
            d.endFrame();
            ok = ok && d.waitForSubmittedGpuWork() && d.gpuHealthy();
        }
        if (!ok) return false;
        raw_.resize(size_t(n) * 2);
        if (!d.readBuffer(b_.velocities, raw_.data(), raw_.size() * sizeof(raw_[0]))) return false;
        out.resize(n);
        for (uint32_t a = 0; a < n; ++a) {
            const auto& v = raw_[2 * a];
            out[a] = {gpuFixedFromWords(v[0], v[1]), gpuFixedFromWords(v[2], v[3])};
        }
        // the caller waited for upload, GPU work and readback too: that is the GPU path's host cost
        if (profiler)
            profiler->addHostTime(kTwin, compute::ComputePath::Gpu,
                                  uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0 - scoped).count()));
        return true;
    }
    bool ready(const gfx::Device& d) const { return owner_ == &d; }
    void shutdown() {
        if (!owner_) return;
        for (auto h : {b_.agents, b_.neighbours, b_.lines, b_.velocities})
            if (h.valid()) owner_->destroyBuffer(h);
        b_ = {};
        capacity_ = 0;
        k_ = 0;
        orca_.shutdown(*owner_);
        owner_ = nullptr;
    }
    ~OrcaGpuBatch() { shutdown(); }

private:
    bool reserve(gfx::Device& d, uint32_t n, uint32_t k) {
        if (n <= capacity_ && k <= k_) return true;
        const uint32_t cap = std::max(n, capacity_ + capacity_ / 2), kk = std::max(k, k_);
        for (auto h : {b_.agents, b_.neighbours, b_.lines, b_.velocities})
            if (h.valid()) d.destroyBuffer(h);
        auto make = [&](size_t bytes, bool dynamic) {
            gfx::BufferDesc bd{};
            bd.type = gfx::BufferType::Storage;
            bd.usage = dynamic ? gfx::Usage::Dynamic : gfx::Usage::Immutable;
            bd.size = std::max<size_t>(bytes, 16);
            return d.createBuffer(bd);
        };
        b_.agents = make(size_t(cap) * 64, true);
        b_.neighbours = make(size_t(cap) * (kk + 1) * 4, true);
        b_.lines = make(size_t(cap) * kk * 64, false);
        b_.velocities = make(size_t(cap) * 32, false);
        capacity_ = cap;
        k_ = kk;
        return b_.agents.valid() && b_.neighbours.valid() && b_.lines.valid() && b_.velocities.valid();
    }
    GpuOrca orca_;
    GpuOrcaBuffers b_{};
    gfx::Device* owner_ = nullptr;
    uint32_t capacity_ = 0, k_ = 0;
    std::vector<std::array<uint32_t, 4>> raw_;
};

}  // namespace aiverse::nav
