#pragma once
#include "LiquaFlood.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::fluid {
namespace flood_detail {
struct alignas(16) Params {
    std::array<uint32_t, 4> count{};
    std::array<std::array<uint32_t, 4>, 3> c{};
};

inline std::string source(bool metal, bool exact) {
    return spatial::gpuKernelSource(metal, {{"uint","xyz"},{"uint","dst",false}},
        "uvec4 count; uvec4 c[3];", compute::gpuRealFunctions(exact), R"S(
if (i >= p.count.x) return;
R3 v = LD3(xyz,i);
bool hit = !rLt(v.x,CR(0u)) && rLt(v.x,CR(3u)) &&
           !rLt(v.y,CR(1u)) && rLt(v.y,CR(4u)) &&
           !rLt(v.z,CR(2u)) && rLt(v.z,CR(5u));
dst[i] = hit ? 1u : 0u;
)S");
}
} // namespace flood_detail

template<class S> class GpuLiquaFlood {
    spatial::GpuKernelSet kernel_;
public:
    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        return spatial::gpuKernelSupported(d, 2) && kernel_.initialize(d,
            {{flood_detail::source(true, exact), flood_detail::source(false, exact), 2}}, "LIQUA flood");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    // Packed world-coordinate triples. The output is one uint per particle.
    bool classify(gfx::Device& d, uint32_t n, BasicVec3<S> lo, BasicVec3<S> hi,
                  gfx::BufferHandle xyz, gfx::BufferHandle dst) {
        using spatial::gpu_query_detail::bufferFits;
        if (!n || n > spatial::kMaxGpuQueryEntries || !kernel_.ready(d) || !d.frameSerial() ||
            !spatial::gpuBuffersDistinct({xyz, dst}) || !bufferFits(d, xyz, size_t(n)*12*compute::kGpuRealWords<S>) ||
            !bufferFits(d, dst, size_t(n)*4)) return false;
        flood_detail::Params p;
        p.count[0] = n;
        std::vector<uint32_t> words;
        for (auto v : {lo.x,lo.y,lo.z,hi.x,hi.y,hi.z}) compute::gpuRealAppend(words, v);
        for (size_t j = 0; j < words.size(); ++j) p.c[j/4][j%4] = words[j];
        return kernel_.encode(d, 0, {xyz,dst}, &p, sizeof p, n);
    }
};
} // namespace aiverse::fluid
