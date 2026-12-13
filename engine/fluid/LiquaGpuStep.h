// Runs LIQUA substeps of live volumes on a compute device through the GPU twin (GpuLiqua.h), synchronously, and
// hands the result back to the solver (BasicLiquaSolver::adoptSubstep). Bit-identical to BasicLiquaSolver::step in
// the deterministic mode, so a host may pick either path on any substep (engine/compute/ComputePolicy.h, twin
// "fluid.liqua_substep"); checksums, saves and replays do not depend on the choice. In the float mode the GPU result
// is within the twin's tolerance (presentation-grade physics: single player, authoritative server).
//
// The device is a dedicated compute device owned by the host (never the window's render device: each call opens its
// own GPU frame). Buffers are kept per volume key, grow to the largest particle count and are reused. Emitters and
// drains stay on the CPU between substeps, so the state is uploaded and read back every substep.
// Call shutdown() before the device goes away.
#pragma once
#include "GpuLiqua.h"
#include "engine/compute/ComputeProfile.h"
#include "engine/compute/ComputeTwinCatalog.h"
#include <chrono>
#include <map>
#include <type_traits>
#include <vector>

namespace aiverse::fluid {

class LiquaGpuStepper {
public:
    LiquaGpuStepper() = default;
    LiquaGpuStepper(const LiquaGpuStepper&) = delete;
    LiquaGpuStepper& operator=(const LiquaGpuStepper&) = delete;
    ~LiquaGpuStepper() { shutdown(); }

    static bool supported(const gfx::Device& d) { return GpuLiquaSolver::supported(d); }

    // One substep of `s` (volume `key`, any stable id) on `d`. False: the device refused (nothing changed; the
    // caller steps on the CPU and should stop asking for the GPU).
    template <class S>
    bool substep(gfx::Device& d, compute::ComputeProfiler* profiler, uint64_t key, BasicLiquaSolver<S>& s) {
        constexpr bool deterministic = std::is_same_v<S, Fixed>;   // the Q16 twin; FloatReal runs the float twin
        const size_t n = s.size();
        if (!s.configured() || !n || n > spatial::kMaxGpuQueryEntries) return false;
        if (owner_ != &d) {
            shutdown();
            if (!supported(d) || !gpu_.initialize(d, deterministic)) return false;
            owner_ = &d;
        }
        Volume& v = volumes_[key];
        const auto grid = s.neighborParams();
        if (!reserve<S>(d, v, n, s.sdf().values.size(), grid)) { release(v); volumes_.erase(key); return false; }
        static const int kTwin = compute::computeTwinIndex("fluid.liqua_substep");
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        Clock::duration scoped{};
        const auto state = gpuLiquaPackState(s), lam = gpuLiquaPackLam(s), sdf = gpuLiquaPackSdf(s);
        const auto params = gpuLiquaParams(s);
        const size_t real = compute::kGpuRealWords<S> * 4, bodies = s.bodies().size();
        bool ok = false;
        {
            d.beginFrame(8, 8);
            d.updateBuffer(v.b.state, state.data(), state.size() * 4, 0);
            d.updateBuffer(v.b.lam, lam.data(), lam.size() * 4, 0);
            d.updateBuffer(v.b.sdf, sdf.data(), sdf.size() * 4, 0);
            const auto s0 = Clock::now();
            {
                compute::GpuComputeScope<gfx::Device> scope(profiler, kTwin, d);
                scope.transfer((state.size() + lam.size() + sdf.size()) * 4, n * kLqStateReals * real + bodies * 6 * real);
                ok = gpu_.step(d, v.b, params, grid, s.params().iterations);
            }
            scoped = Clock::now() - s0;
            d.endFrame();
            ok = ok && d.waitForSubmittedGpuWork() && d.gpuHealthy();
        }
        if (!ok) return false;
        words_.resize(n * kLqStateReals * compute::kGpuRealWords<S>);
        if (!d.readBuffer(v.b.state, words_.data(), words_.size() * 4)) return false;
        std::vector<BasicVec3<S>> x, vel;
        std::vector<S> t;
        gpuLiquaUnpackState<S>(words_, n, x, vel, t);
        std::vector<BasicVec3<S>> push;
        if (bodies) {
            words_.resize(bodies * 6 * compute::kGpuRealWords<S>);
            if (!d.readBuffer(v.b.bodyOut, words_.data(), words_.size() * 4)) return false;
            push = gpuLiquaUnpack<S>(words_, bodies * 2);
        }
        if (!s.adoptSubstep(std::move(x), std::move(vel), std::move(t), push)) return false;
        if (profiler)
            profiler->addHostTime(kTwin, compute::ComputePath::Gpu,
                                  uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0 - scoped).count()));
        return true;
    }
    // Drops the buffers of volumes not in `alive` (removed entities).
    template <class Pred>
    void retain(Pred alive) {
        for (auto it = volumes_.begin(); it != volumes_.end();)
            if (!alive(it->first)) { release(it->second); it = volumes_.erase(it); } else ++it;
    }
    size_t volumes() const { return volumes_.size(); }
    bool ready(const gfx::Device& d) const { return owner_ == &d; }
    void shutdown() {
        if (!owner_) return;
        for (auto& [k, v] : volumes_) release(v);
        volumes_.clear();
        gpu_.shutdown(*owner_);
        owner_ = nullptr;
    }

private:
    struct Volume {
        GpuLiquaBuffers b{};
        size_t capacity = 0, sdfReals = 0;
        uint32_t cells = 0, maxNeighbors = 0;
    };
    template <class S>
    bool reserve(gfx::Device& d, Volume& v, size_t n, size_t sdfValues, const spatial::GpuNeighborParams& grid) {
        const size_t sdfReals = sdfValues + size_t(kLiquaMaxBodies) * 16;
        if (n <= v.capacity && sdfReals <= v.sdfReals && grid.dims[3] <= v.cells && grid.info[3] <= v.maxNeighbors)
            return v.b.state.valid();
        const size_t cap = std::max(n, v.capacity + v.capacity / 2);
        release(v);
        // Default (device) buffers everywhere: the solver writes state and lam in place and they are read back, so
        // none of them may be a per-frame ring (Usage::Dynamic).
        auto make = [&](size_t bytes, bool) {
            gfx::BufferDesc bd{};
            bd.type = gfx::BufferType::Storage;
            bd.size = std::max<size_t>(bytes, 16);
            return d.createBuffer(bd);
        };
        v.b.state = make(gpuLiquaBytes<S>(cap, kLqStateReals), true);
        v.b.pred = make(gpuLiquaBytes<S>(cap, 3), false);
        v.b.lam = make(gpuLiquaBytes<S>(cap, kLqLamReals), true);
        v.b.sdf = make(gpuLiquaBytes<S>(sdfReals, 1), true);
        v.b.contact = make(gpuLiquaBytes<S>(cap, 4), false);
        v.b.bodyOut = make(gpuLiquaBytes<S>(kLiquaMaxBodies, 6), false);
        v.b.delta = make(gpuLiquaBytes<S>(cap, 3), false);
        v.b.vtmp = make(gpuLiquaBytes<S>(cap, kLqVtmpReals), false);
        v.b.grid.points = make(cap * 16, false);
        v.b.grid.pairsA = make(cap * 8, false);
        v.b.grid.pairsB = make(cap * 8, false);
        v.b.grid.radixScratch = make(spatial::gpuRadixScratchBytes(uint32_t(cap)), false);
        v.b.grid.ranges = make(size_t(grid.dims[3]) * 8, false);
        v.b.grid.neighbors = make(cap * (size_t(grid.info[3]) + 1) * 4, false);
        v.capacity = cap; v.sdfReals = sdfReals; v.cells = grid.dims[3]; v.maxNeighbors = grid.info[3];
        for (auto h : handles(v)) if (!h.valid()) return false;
        return true;
    }
    static std::array<gfx::BufferHandle, 14> handles(const Volume& v) {
        const auto& b = v.b;
        return {b.state, b.pred, b.lam, b.sdf, b.contact, b.bodyOut, b.delta, b.vtmp, b.grid.points, b.grid.pairsA,
                b.grid.pairsB, b.grid.radixScratch, b.grid.ranges, b.grid.neighbors};
    }
    void release(Volume& v) {
        if (owner_) for (auto h : handles(v)) if (h.valid()) owner_->destroyBuffer(h);
        v.b = {};
        v.capacity = v.sdfReals = 0;
        v.cells = v.maxNeighbors = 0;
    }

    GpuLiquaSolver gpu_;
    gfx::Device* owner_ = nullptr;
    std::map<uint64_t, Volume> volumes_;
    std::vector<uint32_t> words_;
};

} // namespace aiverse::fluid
