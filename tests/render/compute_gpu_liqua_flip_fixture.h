#pragma once
#include "compute_gpu_common.h"
#include "engine/fluid/GpuLiquaFlip.h"

namespace aiverse::computegpu::test {
template<class S> inline void checkLiquaTransfer(gfx::Device& d, bool apic) {
    using namespace aiverse::fluid;
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p;
    p.h = S::fromRatio(1,8);
    p.boxHi = {S::fromRatio(7,8), S::fromRatio(5,8), S::fromRatio(3,8)};
    require(s.configure(p),"FLIP configure",d);
    require(s.fillBox({}, {S::fromRatio(3,8),S::fromRatio(4,8),S::fromRatio(3,8)})==288,"FLIP fill",d);
    s.setApic(apic);
    if (apic) for (size_t j=0; j<s.size(); ++j) {
        s.affineAt(j)[1] = S::fromRatio(1,8);
        s.affineAt(j)[3] = -S::fromRatio(1,8);
    }
    FlipGrid g;
    require(flipGrid(s,g),"FLIP grid",d);
    const auto packed = flipPack(s);
    GpuLiquaFlip<S> solver;
    require(solver.initialize(d),"FLIP compile",d);
    Buffers buffers(d);
    const auto bytes = g.count*compute::kGpuRealWords<S>*4;
    FlipBuffers b{buffers.upload(packed),buffers.make(packed.size()*4),buffers.make(bytes*4),
                  buffers.make(bytes),buffers.make(bytes)};
    FlipWork<S> work;
    constexpr int ticks = compute::kGpuRealDeterministic<S> ? 12 : 4;
    const size_t width = apic ? 15 : 6;
    double maxError = 0;
    for (int tick=0; tick<ticks; ++tick) {
        const auto iterations = 23 + tick%2;
        submit(d,[&]{
            if (!tick) {
                auto invalid = b;
                invalid.p0 = b.p1;
                require(!solver.step(d,s,invalid),"FLIP aliased pressure",d);
                require(!solver.step(d,s,b,0),"FLIP invalid iteration count",d);
            }
            return solver.step(d,s,b,iterations);
        });
        require(flipStep(s,work,iterations),"FLIP reference",d);
        const auto got = buffers.read<uint32_t>(b.dst,packed.size());
        if constexpr (compute::kGpuRealDeterministic<S>) {
            require(got==flipPack(s),"FLIP exact mismatch at tick "+std::to_string(tick+1),d);
        } else {
            for (size_t j=0; j<got.size(); ++j) {
                const size_t k = j/width, t = j%width;
                const auto ref = t>=6 ? s.affine()[k][t-6] :
                    flipAxes(t<3 ? s.positions()[k] : s.velocities()[k])[t%3];
                const double err = std::abs(compute::gpuRealRead(got.data(),j,S{}).toDouble()-ref.toDouble());
                require(err<=2e-5,"FLIP float mismatch",d);
                maxError = std::max(maxError,err);
            }
        }
        std::swap(b.src,b.dst);
    }
    solver.shutdown(d);
    std::cout << (apic ? "APIC " : "FLIP ") << ticks << " steps, " << s.size() << " particles, "
              << (compute::kGpuRealDeterministic<S> ? "bit-exact" : "float") << ", max error " << maxError << '\n';
}
template<class S> inline void runLiquaFlip(gfx::Device& d) {
    checkLiquaTransfer<S>(d,false);
    checkLiquaTransfer<S>(d,true);
}
} // namespace aiverse::computegpu::test
