#pragma once
#include "compute_gpu_common.h"
#include "compute_gpu_liqua_lattice_fixture.h"
#include "compute_gpu_liqua_flip_fixture.h"
#include "compute_gpu_liqua_flood_fixture.h"
#include "compute_gpu_liqua_mesh_fixture.h"
#include "engine/fluid/GpuLiqua.h"
#include "engine/fluid/LiquaGpuStep.h"
#include "engine/fluid/LiquaZone.h"
#include <algorithm>

// LIQUA solver twin: deterministic (Fixed) substeps bit for bit over a whole run; float substep within tolerance.
namespace aiverse::computegpu::test {
namespace liqua {
using namespace aiverse::fluid;

template <class S>
struct Device {
    gfx::Device& d;
    Buffers b;
    GpuLiquaBuffers lb;
    explicit Device(gfx::Device& dev) : d(dev), b(dev) {}
    void upload(const BasicLiquaSolver<S>& s) {
        const size_t n = s.size();
        const auto g = s.neighborParams();
        lb.state = b.upload(gpuLiquaPackState(s));
        lb.pred = b.make(gpuLiquaBytes<S>(n, 3));
        lb.lam = b.upload(gpuLiquaPackLam(s));
        lb.sdf = b.make(gpuLiquaBytes<S>(s.sdf().values.size() + kLiquaMaxBodies * 16, 1));
        uploadSdf(s);
        lb.contact = b.make(gpuLiquaBytes<S>(n, 4));
        lb.bodyOut = b.make(gpuLiquaBytes<S>(kLiquaMaxBodies, 6));
        lb.delta = b.make(gpuLiquaBytes<S>(n, 3));
        lb.vtmp = b.make(gpuLiquaBytes<S>(n, kLqVtmpReals));
        lb.grid.points = b.make(n * 16);
        lb.grid.pairsA = b.make(n * 8);
        lb.grid.pairsB = b.make(n * 8);
        lb.grid.radixScratch = b.make(spatial::gpuRadixScratchBytes(uint32_t(n)));
        lb.grid.ranges = b.make(size_t(g.dims[3]) * 8);
        lb.grid.neighbors = b.make(n * (g.info[3] + 1) * 4);
    }
    void uploadSdf(const BasicLiquaSolver<S>& s) {
        const auto w = gpuLiquaPackSdf(s);
        d.updateBuffer(lb.sdf, w.data(), w.size() * 4);
    }
    void readState(size_t n, std::vector<BasicVec3<S>>& x, std::vector<BasicVec3<S>>& v, std::vector<S>& t) {
        gpuLiquaUnpackState<S>(b.read<uint32_t>(lb.state, n * kLqStateReals * compute::kGpuRealWords<S>), n, x, v, t);
    }
    std::vector<BasicVec3<S>> read(gfx::BufferHandle h, size_t n) {
        return gpuLiquaUnpack<S>(b.read<uint32_t>(h, n * 3 * compute::kGpuRealWords<S>), n);
    }
};

// A solid block with a bowl-shaped cavity (sphere) on the floor of the container, as an SDF grid.
template <class S>
inline BasicLiquaSdf<S> bowlSdf() {
    BasicLiquaSdf<S> g;
    g.dims = {25, 13, 13};
    g.origin = {S::fromRatio(30, 100), S{}, S{}};
    g.cell = S::fromRatio(25, 1000);
    g.values.resize(size_t(25) * 13 * 13);
    for (uint32_t z = 0; z < 13; ++z)
        for (uint32_t y = 0; y < 13; ++y)
            for (uint32_t x = 0; x < 25; ++x) {
                const double px = 0.30 + x * 0.025, py = y * 0.025, pz = z * 0.025;
                const double box = std::max({0.42 - px, px - 0.78, py - 0.18, 0.04 - pz, pz - 0.36});
                const double sph = std::sqrt((px - 0.6) * (px - 0.6) + (py - 0.22) * (py - 0.22) + (pz - 0.2) * (pz - 0.2)) - 0.15;
                const double d = std::max(box, -sph);
                g.values[x + 25 * (y + 13 * size_t(z))] = S::fromRatio(int64_t(std::llround(d * 100000)), 100000);
            }
    return g;
}

template <class S>
inline BasicLiquaSolver<S> damBreak(int tenthsX, int tenthsY) {
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p;
    p.boxHi = {S::fromRatio(8, 10), S::fromRatio(8, 10), S::fromRatio(4, 10)};
    if (!s.configure(p)) throw std::runtime_error("LIQUA configure");
    p.materials[1] = liquaPreset<S>(LiquaPreset::Mud);
    p.materials[2] = liquaPreset<S>(LiquaPreset::Lava);
    p.materials[2].coolRate = S::fromInt(3);     // crust forms within the run
    if (!s.configure(p)) throw std::runtime_error("LIQUA configure materials");
    if (!s.setSdf(bowlSdf<S>())) throw std::runtime_error("LIQUA sdf");
    s.fillBox({S::fromRatio(55, 100), S::fromRatio(40, 100), S::fromRatio(5, 100)},
              {S::fromRatio(75, 100), S::fromRatio(55, 100), S::fromRatio(20, 100)}, 2, S::fromInt(1150));
    s.fillBox({S::fromRatio(55, 100), S::fromRatio(40, 100), S::fromRatio(25, 100)},
              {S::fromRatio(75, 100), S::fromRatio(50, 100), S::fromRatio(38, 100)}, 1);
    s.fillBox({S{}, S{}, S{}}, {S::fromRatio(tenthsX, 10), S::fromRatio(tenthsY, 10), S::fromRatio(4, 10)});
    // A jet entering from the side so particles also move fast and hit the walls.
    for (int k = 0; k < 24; ++k)
        s.addParticle({S::fromRatio(70, 100), S::fromRatio(40 + k, 100), S::fromRatio(5 + k, 100)},
                      {-S::fromInt(2), S{}, S::fromRatio(1, 2)});
    return s;
}

// A sphere sweeping through the liquid and a tilted box sinking into it, moved every substep.
template <class S>
inline std::vector<BasicLiquaBody<S>> movingBodies(int k) {
    BasicLiquaBody<S> sphere;
    sphere.center = {S::fromRatio(10 + k, 100), S::fromRatio(12, 100), S::fromRatio(20, 100)};
    sphere.halfExtents = {S::fromRatio(6, 100), S{}, S{}};
    BasicLiquaBody<S> box;
    box.shape = LiquaShape::Box;
    box.center = {S::fromRatio(20, 100), S::fromRatio(40 - k / 2, 100), S::fromRatio(15, 100)};
    box.halfExtents = {S::fromRatio(8, 100), S::fromRatio(4, 100), S::fromRatio(6, 100)};
    const S c = S::fromRatio(8, 10), sn = S::fromRatio(6, 10);   // rotation about z by atan2(0.6, 0.8)
    box.axes = {{{c, sn, S{}}, {-sn, c, S{}}, {S{}, S{}, S::fromInt(1)}}};
    return {sphere, box};
}

inline void runDeterministic(gfx::Device& d, GpuLiquaSolver& gpu, int steps) {
    auto cpu = damBreak<Fixed>(3, 5);
    const size_t n = cpu.size();
    cpu.setBodies(movingBodies<Fixed>(0));
    Device<Fixed> dev(d);
    dev.upload(cpu);
    const auto grid = cpu.neighborParams();
    uint32_t touching = 0;
    for (int k = 0; k < steps; ++k) {
        cpu.setBodies(movingBodies<Fixed>(k));
        dev.uploadSdf(cpu);
        const auto params = gpuLiquaParams(cpu);
        submit(d, [&] { return gpu.step(d, dev.lb, params, grid, cpu.params().iterations); });
        cpu.step();
        const auto out = dev.read(dev.lb.bodyOut, 2 * cpu.bodies().size());
        for (size_t b = 0; b < cpu.bodies().size(); ++b)
            if (!(out[b * 2] == cpu.bodyPush(b)) || !(out[b * 2 + 1] == cpu.bodyTorquePush(b)))
                require(false, "LIQUA fixed substep " + std::to_string(k) + " body " + std::to_string(b) + " push gpu " +
                                   std::to_string(out[b * 2].y.toDouble()) + " cpu " + std::to_string(cpu.bodyPush(b).y.toDouble()), d);
        for (uint32_t c : cpu.contactBodies()) touching += c != 0;
        if (k == 0 || k + 1 == steps || k % 10 == 9) {
            std::vector<BasicVec3<Fixed>> x, v;
            std::vector<Fixed> t;
            dev.readState(n, x, v, t);
            for (size_t i = 0; i < n; ++i) {
                const auto& cx = cpu.positions()[i];
                const auto& cv = cpu.velocities()[i];
                if (!(x[i] == cx) || !(v[i] == cv) || !(t[i] == cpu.temperatures()[i]))
                    require(false, "LIQUA fixed substep " + std::to_string(k) + " particle " + std::to_string(i) + " gpu x " +
                                       std::to_string(x[i].x.toDouble()) + "," + std::to_string(x[i].y.toDouble()) + " cpu x " +
                                       std::to_string(cx.x.toDouble()) + "," + std::to_string(cx.y.toDouble()), d);
            }
        }
    }
    uint32_t nearSolid = 0, frozen = 0;
    for (size_t i = 0; i < n; ++i) frozen += cpu.frozen(i);
    if (!frozen) require(false, "LIQUA fixed: no lava froze", d);
    for (size_t i = 0; i < n; ++i) {
        Fixed dist; BasicVec3<Fixed> nrm;
        if (cpu.sampleSdf(cpu.positions()[i], dist, nrm) && dist < Fixed::fromInt(1)) ++nearSolid;
    }
    std::cout << "  liqua fixed: " << n << " particles (" << nearSolid << " touching the SDF bowl, " << touching
              << " body contacts, " << frozen << " frozen lava), " << steps << " substeps, positions, velocities, temperatures and body impulses bit-identical\n";
    if (!touching) require(false, "LIQUA fixed: bodies never touched the liquid", d);
}

// Float: the CPU runs in double, the GPU in float. Compare one substep from a moving state.
inline void runFloat(gfx::Device& d, GpuLiquaSolver& gpu) {
    auto cpu = damBreak<FloatReal>(3, 5);
    for (int k = 0; k < 30; ++k) { cpu.setBodies(movingBodies<FloatReal>(k)); cpu.step(); }
    cpu.setBodies(movingBodies<FloatReal>(30));
    const size_t n = cpu.size();
    Device<FloatReal> dev(d);
    dev.upload(cpu);
    const auto params = gpuLiquaParams(cpu);
    submit(d, [&] { return gpu.step(d, dev.lb, params, cpu.neighborParams(), cpu.params().iterations); });
    cpu.step();
    std::vector<BasicVec3<FloatReal>> x, v;
    std::vector<FloatReal> t;
    dev.readState(n, x, v, t);
    double maxX = 0, maxV = 0, maxT = 0;
    for (size_t i = 0; i < n; ++i) maxT = std::max(maxT, std::fabs((t[i] - cpu.temperatures()[i]).toDouble()));
    for (size_t i = 0; i < n; ++i) {
        const auto ex = x[i] - cpu.positions()[i], ev = v[i] - cpu.velocities()[i];
        maxX = std::max({maxX, std::fabs(ex.x.toDouble()), std::fabs(ex.y.toDouble()), std::fabs(ex.z.toDouble())});
        maxV = std::max({maxV, std::fabs(ev.x.toDouble()), std::fabs(ev.y.toDouble()), std::fabs(ev.z.toDouble())});
    }
    // Stated tolerance for one substep: 1e-4 kernel units of position, 1e-2 kernel units/s of velocity
    // (position error / dt plus the viscosity term); measured on lavapipe: 8e-7 and 1e-4.
    // Temperature: 0.05 degrees C (float32 has ~7 digits at 1150 C).
    if (maxX > 1e-4 || maxV > 1e-2 || maxT > 0.05)
        require(false, "LIQUA float substep error x " + std::to_string(maxX) + " v " + std::to_string(maxV) + " T " + std::to_string(maxT), d);
    std::cout << "  liqua float: " << n << " particles, one substep, max error x " << maxX << " v " << maxV << " T " << maxT
              << " (tolerance 1e-4 / 1e-2 / 0.05)\n";
}
// The live-volume path (LiquaGpuStep.h): a jet keeps adding particles and a drain removes them between substeps, so
// the particle count changes every substep and the buffers regrow; bodies move. One solver steps on the CPU, its
// copy through LiquaGpuStepper; the whole state must stay bit-identical.
inline void runStepper(gfx::Device& d) {
    auto cpu = damBreak<Fixed>(3, 5), gpu = cpu;
    LiquaGpuStepper stepper;
    BasicLiquaEmitter<Fixed> jet;
    jet.position = {Fixed::fromRatio(70, 100), Fixed::fromRatio(60, 100), Fixed::fromRatio(20, 100)};
    jet.velocity = {-Fixed::fromInt(3), Fixed{}, Fixed{}};
    jet.radius = Fixed::fromRatio(6, 100);
    auto jet2 = jet;
    const BasicVec3<Fixed> lo{Fixed{}, Fixed{}, Fixed{}}, hi{Fixed::fromRatio(10, 100), Fixed::fromRatio(10, 100), Fixed::fromRatio(40, 100)};
    size_t minN = cpu.size(), maxN = cpu.size(), emitted = 0, drained = 0;
    for (int k = 0; k < 48; ++k) {
        cpu.setBodies(movingBodies<Fixed>(k));
        gpu.setBodies(movingBodies<Fixed>(k));
        emitted += cpu.emit(jet);
        gpu.emit(jet2);
        cpu.step();
        if (!stepper.substep(d, nullptr, 7, gpu)) require(false, "LIQUA stepper refused substep " + std::to_string(k), d);
        drained += cpu.drainBox(lo, hi);
        gpu.drainBox(lo, hi);
        if (cpu.hash() != gpu.hash())
            require(false, "LIQUA stepper diverged at substep " + std::to_string(k) + " (" + std::to_string(cpu.size()) + " particles)", d);
        for (size_t b = 0; b < cpu.bodies().size(); ++b)
            if (!(cpu.bodyImpulse(b) == gpu.bodyImpulse(b)) || !(cpu.bodyAngularImpulse(b) == gpu.bodyAngularImpulse(b)))
                require(false, "LIQUA stepper body impulse differs at substep " + std::to_string(k), d);
        minN = std::min(minN, cpu.size()); maxN = std::max(maxN, cpu.size());
    }
    if (!emitted || !drained) require(false, "LIQUA stepper: the jet or the drain did nothing", d);
    stepper.shutdown();
    std::cout << "  liqua stepper: 48 live substeps, " << minN << ".." << maxN << " particles (emitted " << emitted
              << ", drained " << drained << "), state hash and body impulses bit-identical\n";
}
// Batched ticks (F9c): no bodies, 4 substeps per GPU frame with the jet emitting before every substep (particles
// appended between dispatches), drains once per tick, a tiny starting reserve so the batch overflows, is refused
// with retry(), restored and run on the CPU, and succeeds on the next tick. State must stay bit-identical.
inline void runStepperBatched(gfx::Device& d) {
    auto cpu = damBreak<Fixed>(3, 5), gpu = cpu;
    LiquaGpuStepper stepper;
    BasicLiquaEmitter<Fixed> jet;
    jet.position = {Fixed::fromRatio(70, 100), Fixed::fromRatio(60, 100), Fixed::fromRatio(20, 100)};
    jet.velocity = {-Fixed::fromInt(3), Fixed{}, Fixed{}};
    jet.radius = Fixed::fromRatio(6, 100);
    auto jet2 = jet;
    const BasicVec3<Fixed> lo{Fixed{}, Fixed{}, Fixed{}}, hi{Fixed::fromRatio(10, 100), Fixed::fromRatio(10, 100), Fixed::fromRatio(40, 100)};
    stepper.setInitialHeadroom(1);   // the first batch must overflow
    constexpr uint32_t kSub = 4;
    size_t emitted = 0, drained = 0, retries = 0;
    for (int t = 0; t < 12; ++t) {
        for (uint32_t k = 0; k < kSub; ++k) { emitted += cpu.emit(jet); cpu.step(); }
        drained += cpu.drainBox(lo, hi);
        const size_t n0 = gpu.size();
        const auto saved = jet2;
        if (!stepper.substeps(d, nullptr, 9, gpu, kSub, [&](uint32_t) { gpu.emit(jet2); })) {
            if (!stepper.retry()) require(false, "LIQUA batched stepper refused tick " + std::to_string(t), d);
            ++retries;   // as stepVolumes does: drop the appended particles, restore the emitter, step on the CPU
            while (gpu.size() > n0) gpu.removeParticle(gpu.size() - 1);
            jet2 = saved;
            for (uint32_t k = 0; k < kSub; ++k) { gpu.emit(jet2); gpu.step(); }
        }
        gpu.drainBox(lo, hi);
        if (cpu.hash() != gpu.hash())
            require(false, "LIQUA batched stepper diverged at tick " + std::to_string(t) + " (" + std::to_string(cpu.size()) + " particles)", d);
    }
    if (!emitted || !drained || !retries || stepper.batches() < 8)
        require(false, "LIQUA batched stepper: jet, drain, overflow retry or batches missing", d);
    std::cout << "  liqua batched: 12 ticks x " << kSub << " substeps, " << stepper.batches() << " GPU frames, "
              << retries << " reserve retries, " << cpu.size() << " particles (emitted " << emitted << ", drained "
              << drained << "), state hash bit-identical\n";
    stepper.shutdown();
}
// Open volume (F11, "bounds": "open"): no walls, the hashed neighbour grid, particles at negative kernel
// coordinates (the anchor box sits in the middle of the floor), a floor SDF that ends before the limit so liquid
// runs off and is removed once per tick, and a batched stepper whose hashed table must grow (tiny reserve).
inline BasicLiquaSolver<Fixed> openFloor() {
    BasicLiquaParams<Fixed> p;
    p.boxLo = {Fixed::fromRatio(-2, 10), Fixed{}, Fixed::fromRatio(-2, 10)};
    p.boxHi = {Fixed::fromRatio(2, 10), Fixed::fromRatio(4, 10), Fixed::fromRatio(2, 10)};
    p.open = true;
    p.limitLo = {-Fixed::fromInt(2), Fixed::fromRatio(-3, 10), -Fixed::fromInt(2)};
    p.limitHi = {Fixed::fromInt(2), Fixed::fromInt(2), Fixed::fromInt(2)};
    BasicLiquaSolver<Fixed> s;
    if (!s.configure(p)) throw std::runtime_error("LIQUA open configure");
    BasicLiquaSdf<Fixed> g;   // plane y = 0 over |x|, |z| <= 0.6 m (0.05 m cells)
    g.dims = {25, 9, 25};
    g.origin = {Fixed::fromRatio(-6, 10), Fixed::fromRatio(-2, 10), Fixed::fromRatio(-6, 10)};
    g.cell = Fixed::fromRatio(5, 100);
    g.values.resize(size_t(25) * 9 * 25);
    for (uint32_t z = 0; z < 25; ++z)
        for (uint32_t y = 0; y < 9; ++y)
            for (uint32_t x = 0; x < 25; ++x) g.values[x + 25 * (y + 9 * size_t(z))] = Fixed::fromRatio(int64_t(y) * 5 - 20, 100);
    if (!s.setSdf(g)) throw std::runtime_error("LIQUA open sdf");
    s.fillBox({Fixed::fromRatio(-15, 100), Fixed::fromRatio(3, 100), Fixed::fromRatio(-15, 100)},
              {Fixed::fromRatio(15, 100), Fixed::fromRatio(30, 100), Fixed::fromRatio(15, 100)});
    return s;
}
inline void runOpenBatched(gfx::Device& d) {
    auto cpu = openFloor(), gpu = cpu;
    if (cpu.neighborParams().origin[3] != 1) require(false, "LIQUA open: not the hashed grid", d);
    LiquaGpuStepper stepper;
    BasicLiquaEmitter<Fixed> jet;
    jet.position = {Fixed{}, Fixed::fromRatio(35, 100), Fixed{}};
    jet.velocity = {Fixed::fromInt(2), Fixed{}, Fixed::fromInt(1)};
    jet.radius = Fixed::fromRatio(5, 100);
    auto jet2 = jet;
    stepper.setInitialHeadroom(1);
    constexpr uint32_t kSub = 4;
    size_t emitted = 0, lost = 0, retries = 0;
    const size_t start = cpu.size();
    double minX = 0;
    for (int t = 0; t < 30; ++t) {
        for (uint32_t k = 0; k < kSub; ++k) { emitted += cpu.emit(jet); cpu.step(); }
        lost += cpu.removeOutsideLimit();
        const size_t n0 = gpu.size();
        const auto saved = jet2;
        if (!stepper.substeps(d, nullptr, 11, gpu, kSub, [&](uint32_t) { gpu.emit(jet2); })) {
            if (!stepper.retry()) require(false, "LIQUA open stepper refused tick " + std::to_string(t), d);
            ++retries;
            while (gpu.size() > n0) gpu.removeParticle(gpu.size() - 1);
            jet2 = saved;
            for (uint32_t k = 0; k < kSub; ++k) { gpu.emit(jet2); gpu.step(); }
        }
        gpu.removeOutsideLimit();
        if (cpu.hash() != gpu.hash())
            require(false, "LIQUA open stepper diverged at tick " + std::to_string(t) + " (" + std::to_string(cpu.size()) + " particles)", d);
        for (const auto& x : cpu.positions()) minX = std::min(minX, x.x.toDouble());
    }
    if (!emitted || !lost || !retries || minX >= 0)
        require(false, "LIQUA open: jet, removal at the limit, table growth retry or negative coordinates missing", d);
    std::cout << "  liqua open: hashed grid, 30 ticks x " << kSub << " substeps, " << stepper.batches() << " GPU frames, "
              << retries << " reserve retries, " << start << " -> " << cpu.size() << " particles (emitted " << emitted
              << ", removed at the limit " << lost << "), state hash bit-identical\n";
    stepper.shutdown();
}
// Particle zone (LiquaZone.h): a pond zone filled from its level that moves 0.04 m per tick, batched GPU substeps;
// the zone's floor/side boundary and clamp (constants 123..127) must match the CPU bit for bit.
inline void runZoneBatched(gfx::Device& d) {
    if constexpr (!std::is_same_v<Real, Fixed>) { std::cout << "  liqua zone: SKIP (float build)\n"; return; }
    else {
        LiquaParams p;
        p.h = Fixed::fromRatio(2, 10);
        p.boxLo = {-Fixed::fromInt(1), Fixed{}, -Fixed::fromInt(1)};
        p.boxHi = {Fixed::fromInt(1), Fixed::fromRatio(12, 10), Fixed::fromInt(1)};
        p.open = true;
        p.limitLo = {-Fixed::fromInt(5), -Fixed::fromInt(2), -Fixed::fromInt(5)};
        p.limitHi = {Fixed::fromInt(5), Fixed::fromInt(4), Fixed::fromInt(5)};
        LiquaSolver cpu;
        if (!cpu.configure(p)) throw std::runtime_error("LIQUA zone configure");
        LiquaZone zc;
        zc.radius = Fixed::fromRatio(7, 10); zc.depth = Fixed::fromRatio(5, 10); zc.hasLevel = true; zc.level = Fixed::fromInt(1);
        liquaZoneUpdate(cpu, zc, zc.center, liquaZoneWater(nullptr, zc, zc.center));
        LiquaSolver gpu = cpu;
        LiquaZone zg = zc;
        LiquaGpuStepper stepper;
        constexpr uint32_t kSub = 2;
        const size_t start = cpu.size();
        for (int t = 0; t < 20; ++t) {
            for (uint32_t k = 0; k < kSub; ++k) cpu.step();
            if (!stepper.substeps(d, nullptr, 12, gpu, kSub, [](uint32_t) {})) {
                if (!stepper.retry()) require(false, "LIQUA zone stepper refused tick " + std::to_string(t), d);
                for (uint32_t k = 0; k < kSub; ++k) gpu.step();
            }
            zc.center.x = zc.center.x + Fixed::fromRatio(4, 100);
            zg.center = zc.center;
            liquaZoneUpdate(cpu, zc, zc.center, liquaZoneWater(nullptr, zc, zc.center));
            liquaZoneUpdate(gpu, zg, zg.center, liquaZoneWater(nullptr, zg, zg.center));
            if (cpu.hash() != gpu.hash())
                require(false, "LIQUA zone stepper diverged at tick " + std::to_string(t) + " (" + std::to_string(cpu.size()) + " particles)", d);
        }
        if (!zc.returned || zc.spawned <= start) require(false, "LIQUA zone: the moving zone neither filled nor gave back", d);
        std::cout << "  liqua zone: 20 ticks x " << kSub << " substeps, zone moved 0.8 m, " << start << " -> " << cpu.size()
                  << " particles (spawned " << zc.spawned << ", given back " << zc.returned << "), state hash bit-identical\n";
        stepper.shutdown();
    }
}
} // namespace liqua

// The normal suite still runs each supported subset. The focused native
// check requires all four storage buffers before entering these fixtures.
inline void runLiqua5(gfx::Device& d) {
    if (spatial::gpuKernelSupported(d, 2)) {
        runLiquaFlood<Fixed>(d);
        runLiquaFlood<FloatReal>(d);
    }
    if (spatial::gpuKernelSupported(d, 3)) {
        runLiquaLattice<Fixed>(d);
        runLiquaLattice<FloatReal>(d);
    }
    if (spatial::gpuKernelSupported(d,4)) {
        runLiquaMesh(d);
        runLiquaFlip<Fixed>(d);
        runLiquaFlip<FloatReal>(d);
    }
}

inline void runLiqua(gfx::Device& d) {
    runLiqua5(d);
    using namespace aiverse::fluid;
    if (!GpuLiquaSolver::supported(d)) { std::cout << "COMPUTE GPU liqua SKIP\n"; return; }
    {
        GpuLiquaSolver gpu;
        require(gpu.initialize(d, true), "compile LIQUA fixed kernels", d);
        liqua::runDeterministic(d, gpu, 40);
        gpu.shutdown(d);
    }
    liqua::runStepper(d);
    liqua::runStepperBatched(d);
    liqua::runOpenBatched(d);
    liqua::runZoneBatched(d);
    {
        GpuLiquaSolver gpu;
        require(gpu.initialize(d, false), "compile LIQUA float kernels", d);
        liqua::runFloat(d, gpu);
        gpu.shutdown(d);
    }
    std::cout << "COMPUTE GPU liqua PASS\n";
}
} // namespace aiverse::computegpu::test
