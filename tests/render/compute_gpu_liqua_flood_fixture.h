#pragma once
#include "compute_gpu_common.h"
#include "engine/fluid/GpuLiquaFlood.h"

namespace aiverse::computegpu::test {
template<class S> inline void runLiquaFlood(gfx::Device& d) {
    using namespace aiverse::fluid;
    const BasicVec3<S> lo{-S::fromInt(2), S{}, S::fromInt(1)};
    const BasicVec3<S> hi{S{}, S::fromRatio(1,2), S::fromInt(2)};
    std::vector<uint32_t> packed, expected;
    for (int z = 3; z <= 9; ++z) for (int y = -1; y <= 3; ++y) for (int x = -9; x <= 1; ++x) {
        BasicVec3<S> point{S::fromRatio(x,4),S::fromRatio(y,4),S::fromRatio(z,4)};
        for (auto v : {point.x,point.y,point.z}) compute::gpuRealAppend(packed,v);
        expected.push_back(liquaFloodInside(point,lo,hi) ? 1u : 0u);
    }
    GpuLiquaFlood<S> kernel;
    require(kernel.initialize(d),"compile LIQUA flood",d);
    Buffers buffers(d);
    const auto src = buffers.upload(packed), dst = buffers.make(4*expected.size());
    const uint32_t n = uint32_t(expected.size());
    submit(d,[&] {
        require(!kernel.classify(d,n,lo,hi,src,src),"accepted flood alias",d);
        require(!kernel.classify(d,n+1,lo,hi,src,dst),"accepted short flood buffer",d);
        return kernel.classify(d,n,lo,hi,src,dst);
    });
    require(buffers.read<uint32_t>(dst,n)==expected,"LIQUA flood selection mismatch",d);
    kernel.shutdown(d);
    std::cout << "LIQUA flood " << (compute::kGpuRealDeterministic<S> ? "fixed" : "float")
              << " " << n << " exact masks\n";
}
} // namespace aiverse::computegpu::test
