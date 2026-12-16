// Runs LIQUA substeps of live volumes on a compute device through the GPU twin (GpuLiqua.h), synchronously, and
// hands the result back to the solver (BasicLiquaSolver::adoptSubstep). Bit-identical to BasicLiquaSolver::step in
// the deterministic mode, so a host may pick either path on any substep (engine/compute/ComputePolicy.h, twin
// "fluid.liqua_substep"); checksums, saves and replays do not depend on the choice. In the float mode the GPU result
// is within the twin's tolerance (presentation-grade physics: single player, authoritative server).
//
// The device is a dedicated compute device owned by the host (never the window's render device: each call opens its
// own GPU frame). Buffers are kept per volume key, grow to the largest particle count and are reused. A tick's
// substeps run as one batch in one GPU frame: the state is uploaded once, emitted particles are appended in command
// order, and the state is read back once (drains act per tick on the CPU). Volumes with bodies step one substep
// per frame (their impulses are read after each).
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
    // caller steps on the CPU and should stop asking for the GPU unless retry() says the refusal was temporary).
    template <class S>
    bool substep(gfx::Device& d, compute::ComputeProfiler* profiler, uint64_t key, BasicLiquaSolver<S>& s) {
        return substeps(d, profiler, key, s, 1, [](uint32_t) {});
    }
    // `count` substeps in one GPU frame: before(k) runs right before substep k (emitters; it may only append
    // particles), the new particles' state is written into the device buffers in command order, and the state is
    // read back once at the end. Bit-identical to count x (before, BasicLiquaSolver::step) in the deterministic mode.
    // Only for volumes without bodies when count > 1 (their per-substep impulses are not read back in between).
    // False: nothing usable came back; the existing particles are unchanged, appended ones may remain (the caller
    // drops them and restores its emitters, as stepVolumes does). retry() is true when the refusal was the reserve running out (the next
    // call reserves more), false when the device failed.
    template <class S, class Before>
    bool substeps(gfx::Device& d, compute::ComputeProfiler* profiler, uint64_t key, BasicLiquaSolver<S>& s,
                  uint32_t count, Before&& before) {
        constexpr bool deterministic = std::is_same_v<S, Fixed>;   // the Q16 twin; FloatReal runs the float twin
        retry_ = false;
        if (!s.configured() || count == 0 || (count > 1 && !s.bodies().empty())) return false;
        if (owner_ != &d) {
            shutdown();
            if (!supported(d) || !gpu_.initialize(d, deterministic)) return false;
            owner_ = &d;
        }
        before(0);
        const size_t n = s.size();
        if (!n || n > spatial::kMaxGpuQueryEntries) return false;
        Volume& v = volumes_[key];
        if (!v.headroom) v.headroom = initialHeadroom_;
        // headroom for what the emitters add during the batch (learned: grows after a refusal)
        const size_t want = n + v.headroom;
        const auto grid = s.neighborParamsFor(want);   // open volumes: hashed table sized for the reserve
        if (!reserve<S>(d, v, want, s.sdf().values.size(), grid)) { release(v); volumes_.erase(key); return false; }
        static const int kTwin = compute::computeTwinIndex("fluid.liqua_substep");
        using Clock = std::chrono::steady_clock;
        const auto t0 = Clock::now();
        Clock::duration scoped{};
        const auto state = gpuLiquaPackState(s), lam = gpuLiquaPackLam(s), sdf = gpuLiquaPackSdf(s);
        constexpr size_t realBytes = compute::kGpuRealWords<S> * 4;
        const size_t bodies = s.bodies().size();
        bool ok = false, overflow = false;
        size_t uploaded = (state.size() + lam.size() + sdf.size()) * 4;
        {
            d.beginFrame(8, 8);
            d.updateBuffer(v.b.state, state.data(), state.size() * 4, 0);
            d.updateBuffer(v.b.lam, lam.data(), lam.size() * 4, 0);
            d.updateBuffer(v.b.sdf, sdf.data(), sdf.size() * 4, 0);
            const auto s0 = Clock::now();
            ok = true;
            for (uint32_t k = 0; k < count && ok; ++k) {
                if (k > 0) {
                    const size_t n0 = s.size();
                    before(k);
                    const size_t n1 = s.size();
                    if (n1 > v.capacity || n1 > spatial::kMaxGpuQueryEntries || s.neighborParams().dims[3] > v.cells) {
                        overflow = true; ok = false; break;
                    }
                    if (n1 > n0) {   // appended particles: write their state and lam rows behind the batch so far
                        const auto st = gpuLiquaPackState(s), lm = gpuLiquaPackLam(s);
                        const size_t so = n0 * kLqStateReals * realBytes, sb = (n1 - n0) * kLqStateReals * realBytes;
                        const size_t lo = n0 * kLqLamReals * realBytes, lb = (n1 - n0) * kLqLamReals * realBytes;
                        ok = d.updateStorageBufferChecked(v.b.state, reinterpret_cast<const uint8_t*>(st.data()) + so, sb, so) &&
                             d.updateStorageBufferChecked(v.b.lam, reinterpret_cast<const uint8_t*>(lm.data()) + lo, lb, lo);
                        uploaded += sb + lb;
                        if (!ok) break;
                    }
                }
                compute::GpuComputeScope<gfx::Device> scope(profiler, kTwin, d);
                scope.transfer(k == 0 ? uploaded : 0, k + 1 == count ? s.size() * kLqStateReals * realBytes + bodies * 6 * realBytes : 0);
                ok = gpu_.step(d, v.b, gpuLiquaParams(s), s.neighborParams(), s.params().iterations);
            }
            scoped = Clock::now() - s0;
            d.endFrame();
            ok = ok && d.waitForSubmittedGpuWork() && d.gpuHealthy();
        }
        if (overflow) {   // the emitters outgrew the reserve: ask the caller to retry with more room next time
            v.headroom = std::max<size_t>(v.headroom * 2, s.size() - n + 64);
            retry_ = true;
            return false;
        }
        if (!ok) return false;
        const size_t m = s.size();
        words_.resize(m * kLqStateReals * compute::kGpuRealWords<S>);
        if (!d.readBuffer(v.b.state, words_.data(), words_.size() * 4)) return false;
        std::vector<BasicVec3<S>> x, vel;
        std::vector<S> t;
        gpuLiquaUnpackState<S>(words_, m, x, vel, t);
        std::vector<BasicVec3<S>> push;
        if (bodies) {
            words_.resize(bodies * 6 * compute::kGpuRealWords<S>);
            if (!d.readBuffer(v.b.bodyOut, words_.data(), words_.size() * 4)) return false;
            push = gpuLiquaUnpack<S>(words_, bodies * 2);
        }
        if (!s.adoptSubstep(std::move(x), std::move(vel), std::move(t), push)) return false;
        ++batches_;
        steps_ += count;
        if (profiler)
            profiler->addHostTime(kTwin, compute::ComputePath::Gpu,
                                  uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0 - scoped).count()));
        return true;
    }
    // Particles reserved beyond the count at the start of a batch for a new volume (default 64; tests set 1 to
    // provoke the overflow retry).
    void setInitialHeadroom(size_t particles) { initialHeadroom_ = particles ? particles : 1; }
    // True when the last refusal only needs another try (the reserve grew), not a CPU fallback for good.
    bool retry() const { return retry_; }
    // GPU frames and substeps run so far (a batch is one frame).
    uint64_t batches() const { return batches_; }
    uint64_t steps() const { return steps_; }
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
        size_t capacity = 0, sdfReals = 0, headroom = 0;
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
    bool retry_ = false;
    size_t initialHeadroom_ = 64;
    uint64_t batches_ = 0, steps_ = 0;
};

} // namespace aiverse::fluid
