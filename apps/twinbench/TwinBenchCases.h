// Twin bench cases: CPU reference vs GPU twin on generated inputs, for engine/compute/TwinBench.h.
// Shared by the aiverse_twin_bench CLI and the Studio Compute Profiler (Compare). Lives in apps/ because it uses
// both engine twins and library twins (engine code does not include libraries).
//
// Add a case per catalogued twin as areas adopt the bench: derive from BenchCaseBase, generate inputs once per size in
// prepare(), keep the CPU and GPU results in members, and compare them by the twin's contract.
#pragma once
#include <cmath>
#include "engine/compute/TwinBench.h"
#include "engine/nav/GpuOrca.h"
#include "engine/spatial/GpuJumpFlood.h"
#include "libraries/include/aiverselib/algorithms/GpuGridFields.h"
#include "libraries/include/aiverselib/algorithms/GpuNoise.h"
#include <cstring>
#include <memory>
#include <vector>

namespace aiverse::twinbench {
using compute::TwinParity;

struct BenchRng {
    uint64_t s;
    explicit BenchRng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 1u) {}
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    int64_t range(int64_t lo, int64_t hi) { return lo + int64_t(next() % uint64_t(hi - lo + 1)); }
};

class BenchCaseBase : public compute::TwinBenchCase {
protected:
    std::vector<gfx::BufferHandle> buffers_;
    uint64_t upload_ = 0, readback_ = 0;
    gfx::BufferHandle make(gfx::Device& d, size_t bytes, const void* data = nullptr) {
        gfx::BufferDesc bd{};
        bd.type = gfx::BufferType::Storage;
        bd.size = std::max<size_t>(bytes, 16);
        std::vector<uint8_t> pad;
        if (data && bytes < bd.size) { pad.assign(bd.size, 0); std::memcpy(pad.data(), data, bytes); data = pad.data(); }
        bd.data = data;
        auto h = d.createBuffer(bd);
        if (h.valid()) buffers_.push_back(h);
        if (data) upload_ += bytes;
        return h;
    }
    template <class T> gfx::BufferHandle upload(gfx::Device& d, const std::vector<T>& v) { return make(d, v.size() * sizeof(T), v.data()); }
    template <class T> bool read(gfx::Device& d, gfx::BufferHandle h, std::vector<T>& out, size_t count) {
        out.resize(count);
        return d.readBuffer(h, out.data(), count * sizeof(T));
    }
    bool allValid() const {
        for (auto h : buffers_) if (!h.valid()) return false;
        return true;
    }
    static TwinParity exactParity(uint64_t compared, uint64_t mismatches) {
        TwinParity p;
        p.compared = compared;
        p.mismatches = mismatches;
        p.ok = p.exact = mismatches == 0 && compared > 0;
        p.note = p.ok ? "bit-identical" : "differs from the CPU reference";
        return p;
    }
public:
    uint64_t uploadBytes() const override { return upload_; }
    uint64_t readbackBytes() const override { return readback_; }
    void release(gfx::Device& d) override {
        for (auto h : buffers_) d.destroyBuffer(h);
        buffers_.clear();
        upload_ = readback_ = 0;
    }
};

// noise.integer_noise: 2D fractal gradient noise (5 octaves, FBm), one result per point.
class NoiseFractalCase final : public BenchCaseBase {
    lib::algorithms::GpuNoise gpu_;
    lib::algorithms::GpuNoiseRequest req_{};
    std::vector<std::array<int64_t, 2>> points_;
    std::vector<lib::algorithms::GpuNoiseResult> cpu_, got_;
    std::optional<lib::algorithms::GpuNoiseParams> params_;
    gfx::BufferHandle in_{}, out_{};
public:
    NoiseFractalCase() {
        using namespace lib::algorithms;
        req_.kind = GpuNoiseKind::Fractal;
        req_.dimensions = 2;
        req_.seed = 0x5eed1234abcdull;
        req_.fractal = {5, 2, 32768, NoiseBasis::Gradient, NoiseFractalMode::FBm};
    }
    std::string_view twin() const override { return "noise.integer_noise"; }
    std::string_view variant() const override { return "fractal 2D, 5 octaves"; }
    std::string_view unit() const override { return "points"; }
    std::vector<uint32_t> sizes() const override { return {4096, 65536, 262144}; }
    bool supported(gfx::Device& d) override { return lib::algorithms::GpuNoise::supported(d); }
    bool initialize(gfx::Device& d) override { return gpu_.initialize(d); }
    bool prepare(gfx::Device& d, uint32_t n) override {
        using namespace lib::algorithms;
        params_ = gpuNoiseParams(req_, n);
        if (!params_) return false;
        BenchRng r(n);
        points_.resize(n);
        for (auto& p : points_) for (auto& v : p) v = r.range(-500 * noiseOne, 500 * noiseOne);
        in_ = upload(d, gpuNoisePackPoints<2>(points_));
        out_ = make(d, size_t(n) * 40);
        return allValid();
    }
    void runCpu() override {
        cpu_.resize(points_.size());
        for (size_t i = 0; i < points_.size(); ++i) cpu_[i] = lib::algorithms::gpuNoiseReference<2>(req_, points_[i]);
    }
    bool encodeGpu(gfx::Device& d) override { return gpu_.dispatch(d, 2, in_, out_, *params_); }
    bool readGpu(gfx::Device& d) override {
        std::vector<int64_t> raw;
        if (!read(d, out_, raw, points_.size() * 5)) return false;
        readback_ = raw.size() * 8;
        got_ = lib::algorithms::gpuNoiseDecode(raw);
        return true;
    }
    TwinParity compare() override {
        uint64_t bad = 0;
        for (size_t i = 0; i < cpu_.size(); ++i) bad += !(i < got_.size() && got_[i] == cpu_[i]);
        return exactParity(cpu_.size(), bad);
    }
    void shutdown(gfx::Device& d) override { gpu_.shutdown(d); }
};

// grid.fields: exact squared Euclidean distance transform of a square mask.
class GridDistanceCase final : public BenchCaseBase {
    lib::GpuGridFields gpu_;
    size_t w_ = 0;
    std::vector<uint8_t> mask_;
    std::vector<int64_t> cpu_, got_;
    gfx::BufferHandle mask4_{}, s_{}, t_{}, mid_{}, out_{};
public:
    std::string_view twin() const override { return "grid.fields"; }
    std::string_view variant() const override { return "squared distance transform"; }
    std::string_view unit() const override { return "cells"; }
    std::vector<uint32_t> sizes() const override { return {64 * 64, 256 * 256, 512 * 512}; }   // lib grids: <= 262,144 cells
    bool supported(gfx::Device& d) override { return lib::GpuGridFields::supported(d); }
    bool initialize(gfx::Device& d) override { return gpu_.initialize(d); }
    bool prepare(gfx::Device& d, uint32_t n) override {
        w_ = 1;
        while (w_ * w_ < n) ++w_;
        BenchRng r(w_);
        mask_.assign(w_ * w_, 0);
        for (auto& v : mask_) v = r.next() % 1000 < 4;
        std::vector<uint32_t> wide(mask_.begin(), mask_.end());
        const size_t cells = w_ * w_;
        mask4_ = upload(d, wide);
        s_ = make(d, cells * 4); t_ = make(d, cells * 4); mid_ = make(d, cells * 4); out_ = make(d, cells * 8);
        return allValid();
    }
    void runCpu() override { cpu_ = lib::gridSquaredDistance(w_, w_, mask_).value_or(std::vector<int64_t>{}); }
    bool encodeGpu(gfx::Device& d) override {
        return gpu_.squaredDistance(d, uint32_t(w_), uint32_t(w_), mask4_, s_, t_, mid_, out_);
    }
    bool readGpu(gfx::Device& d) override {
        if (!read(d, out_, got_, w_ * w_)) return false;
        readback_ = got_.size() * 8;
        return true;
    }
    TwinParity compare() override {
        uint64_t bad = cpu_.size() == got_.size() ? 0 : cpu_.size();
        for (size_t i = 0; !bad && i < cpu_.size(); ++i) bad += cpu_[i] != got_[i];
        return exactParity(cpu_.size(), bad);
    }
    void shutdown(gfx::Device& d) override { gpu_.shutdown(d); }
};

// spatial.jump_flood: nearest-seed ids and squared distances on a square grid (standard variant).
class JumpFloodCase final : public BenchCaseBase {
    spatial::GpuJumpFlood gpu_;
    spatial::JumpFloodGrid grid_{};
    std::vector<spatial::GpuJumpFloodSeed> seeds_;
    spatial::JumpFloodResult cpu_;
    std::vector<uint32_t> gotIds_, gotDist_;
    spatial::GpuJumpFloodBuffers b_{};
    gfx::BufferHandle ids_{};
public:
    std::string_view twin() const override { return "spatial.jump_flood"; }
    std::string_view variant() const override { return "2D, 1 seed per 1024 cells"; }
    std::string_view unit() const override { return "cells"; }
    std::vector<uint32_t> sizes() const override { return {128 * 128, 512 * 512, 1024 * 1024}; }
    bool supported(gfx::Device& d) override { return spatial::GpuJumpFlood::supported(d); }
    bool initialize(gfx::Device& d) override { return gpu_.initialize(d); }
    bool prepare(gfx::Device& d, uint32_t n) override {
        uint32_t w = 1;
        while (w * w < n) ++w;
        grid_ = {w, w, 1};
        BenchRng r(w);
        seeds_.resize(std::max<uint32_t>(1, n / 1024));
        for (auto& s : seeds_) s.cell = {uint32_t(r.next() % w), uint32_t(r.next() % w), 0, 0};
        b_.seeds = upload(d, seeds_);
        b_.idsA = make(d, size_t(n) * 4); b_.idsB = make(d, size_t(n) * 4); b_.dist2 = make(d, size_t(n) * 4);
        return allValid();
    }
    void runCpu() override { cpu_ = spatial::jumpFloodReference(grid_, seeds_); }
    bool encodeGpu(gfx::Device& d) override {
        return gpu_.run(d, b_, grid_, uint32_t(seeds_.size()), spatial::JumpFloodVariant::Standard, ids_);
    }
    bool readGpu(gfx::Device& d) override {
        const size_t n = grid_.cells();
        if (!ids_.valid() || !read(d, ids_, gotIds_, n) || !read(d, b_.dist2, gotDist_, n)) return false;
        readback_ = n * 8;
        return true;
    }
    TwinParity compare() override {
        const bool sized = cpu_.valid && cpu_.ids.size() == gotIds_.size() && cpu_.dist2.size() == gotDist_.size();
        uint64_t bad = sized ? 0 : gotIds_.size() + 1;
        for (size_t i = 0; sized && i < gotIds_.size(); ++i) bad += cpu_.ids[i] != gotIds_[i] || cpu_.dist2[i] != gotDist_[i];
        return exactParity(gotIds_.size(), bad);
    }
    void shutdown(gfx::Device& d) override { gpu_.shutdown(d); }
};

// nav.orca: one avoidance step (half-planes + linear program) for every agent, 10 neighbours each.
class OrcaCase final : public BenchCaseBase {
    nav::GpuOrca gpu_;
    static constexpr uint32_t kNeighbours = 10;
    uint32_t agents_ = 0;
    std::vector<Vec2> pos_, vel_, pref_;
    std::vector<Real> rad_, speed_;
    std::vector<uint32_t> nb_;
    std::vector<Vec2> cpu_, got_;
    Real invTH_ = Real::fromRatio(1, 2), invDt_ = Real::fromInt(20);
    nav::GpuOrcaBuffers b_{};
    static Real fx(BenchRng& r, int lo, int hi) { return Real::fromRatio(int64_t(lo) * 1024 + int64_t(r.next() % uint64_t((hi - lo) * 1024)), 1024); }
public:
    std::string_view twin() const override { return "nav.orca"; }
    std::string_view variant() const override { return "10 neighbours per agent"; }
    std::string_view unit() const override { return "agents"; }
    std::vector<uint32_t> sizes() const override { return {256, 4096, 32768}; }
    bool supported(gfx::Device& d) override { return nav::GpuOrca::supported(d); }
    bool initialize(gfx::Device& d) override { return gpu_.initialize(d); }
    bool prepare(gfx::Device& d, uint32_t n) override {
        agents_ = n;
        BenchRng r(n);
        const int span = int(std::max<uint32_t>(4, n / 64));
        pos_.resize(n); vel_.resize(n); pref_.resize(n); rad_.resize(n); speed_.resize(n);
        std::vector<nav::GpuOrcaAgent> packed(n);
        for (uint32_t a = 0; a < n; ++a) {
            pos_[a] = {fx(r, -span, span), fx(r, -span, span)};
            vel_[a] = {fx(r, -3, 3), fx(r, -3, 3)};
            pref_[a] = {fx(r, -4, 4), fx(r, -4, 4)};
            rad_[a] = fx(r, 0, 1) + Real::fromRatio(1, 4);
            speed_[a] = fx(r, 0, 4) + Real::fromRatio(1, 8);
            packed[a] = nav::packGpuOrcaAgent(pos_[a], vel_[a], rad_[a], speed_[a], pref_[a]);
        }
        nb_.assign(size_t(n) * (kNeighbours + 1), 0);
        for (uint32_t a = 0; a < n; ++a) {
            nb_[size_t(a) * (kNeighbours + 1)] = kNeighbours;
            for (uint32_t j = 0; j < kNeighbours; ++j) {
                uint32_t b = uint32_t(r.next() % n);
                if (b == a) b = (b + 1) % n;
                nb_[size_t(a) * (kNeighbours + 1) + 1 + j] = b | 0x80000000u;
            }
        }
        b_.agents = upload(d, packed);
        b_.neighbours = upload(d, nb_);
        b_.lines = make(d, size_t(n) * kNeighbours * 64);
        b_.velocities = make(d, size_t(n) * 32);
        return allValid();
    }
    void runCpu() override {
        cpu_.resize(agents_);
        std::vector<nav::OrcaLine> lines;
        for (uint32_t a = 0; a < agents_; ++a) {
            lines.clear();
            for (uint32_t j = 0; j < kNeighbours; ++j) {
                const uint32_t b = nb_[size_t(a) * (kNeighbours + 1) + 1 + j] & 0x7fffffffu;
                lines.push_back(nav::orcaAgentLine(pos_[a], vel_[a], rad_[a], pos_[b], vel_[b], rad_[b], invTH_, invDt_, Real::fromRatio(1, 2)));
            }
            cpu_[a] = nav::orcaSolve(lines, speed_[a], pref_[a]);
        }
    }
    bool encodeGpu(gfx::Device& d) override {
        nav::GpuOrcaParams p;
        p.info = {agents_, kNeighbours, 0, 0};
        const auto th = nav::gpuFixedWords(invTH_), dt = nav::gpuFixedWords(invDt_);
        p.horizon = {th[0], th[1], dt[0], dt[1]};
        return gpu_.encode(d, b_, p);
    }
    bool readGpu(gfx::Device& d) override {
        std::vector<std::array<uint32_t, 4>> out;
        if (!read(d, b_.velocities, out, size_t(agents_) * 2)) return false;
        readback_ = out.size() * 16;
        got_.resize(agents_);
        for (uint32_t a = 0; a < agents_; ++a) {
            const auto& v = out[2 * a];
            got_[a] = {nav::gpuFixedFromWords(v[0], v[1]), nav::gpuFixedFromWords(v[2], v[3])};
        }
        return true;
    }
    TwinParity compare() override {
        if constexpr (!kDeterministicSimulation) {
            // Float mode: Q16 kernel vs double CPU. Contract (as tests/render/nav_gpu_orca_fixture.h): per component
            // |gpu - cpu| <= 1e-3 for at least 99% of agents.
            TwinParity p;
            p.compared = cpu_.size();
            if (cpu_.size() != got_.size()) { p.mismatches = cpu_.size(); p.note = "size differs"; return p; }
            for (size_t i = 0; i < cpu_.size(); ++i) {
                const double e = std::max(std::abs(cpu_[i].x.toDouble() - got_[i].x.toDouble()),
                                          std::abs(cpu_[i].y.toDouble() - got_[i].y.toDouble()));
                p.maxError = std::max(p.maxError, e);
                p.mismatches += e > 1e-3;
            }
            p.ok = p.compared > 0 && p.mismatches * 100 <= p.compared;
            p.note = "float mode: |error| <= 1e-3 for 99% of agents";
            return p;
        }
        uint64_t bad = cpu_.size() == got_.size() ? 0 : cpu_.size();
        for (size_t i = 0; !bad && i < cpu_.size(); ++i) bad += !(cpu_[i] == got_[i]);
        return exactParity(cpu_.size(), bad);
    }
    void shutdown(gfx::Device& d) override { gpu_.shutdown(d); }
};

inline std::vector<std::unique_ptr<compute::TwinBenchCase>> makeTwinBenchCases() {
    std::vector<std::unique_ptr<compute::TwinBenchCase>> c;
    c.push_back(std::make_unique<NoiseFractalCase>());
    c.push_back(std::make_unique<GridDistanceCase>());
    c.push_back(std::make_unique<JumpFloodCase>());
    c.push_back(std::make_unique<OrcaCase>());
    return c;
}

}  // namespace aiverse::twinbench
