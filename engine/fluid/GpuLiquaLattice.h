#pragma once
// LIQUA D3Q19 twin. Bind three distinct storage buffers per tick and swap src/dst after dispatch.
#include "LiquaLattice.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::fluid {

template<class S>
inline std::vector<uint32_t> latticePack(const std::vector<LatticeCell<S>>& cells) {
    std::vector<uint32_t> words;
    words.reserve(cells.size() * 19 * compute::kGpuRealWords<S>);
    for (const auto& cell : cells)
        for (auto v : cell) compute::gpuRealAppend(words, v);
    return words;
}

namespace lattice_detail {
struct alignas(16) Params {
    std::array<uint32_t, 4> shape{};
    std::array<std::array<int32_t, 4>, 19> dirs = kLatticeDirections;
    std::array<std::array<uint32_t, 4>, 3> c{};
};
static_assert(sizeof(Params) == 23 * 16);

inline std::string source(bool metal, bool deterministic) {
    return spatial::gpuKernelSource(metal, {{"uint","src"}, {"uint","obstacle"}, {"uint","dst",false}},
        "uvec4 shape; ivec4 dirs[19]; uvec4 c[3];", compute::gpuRealFunctions(deterministic), R"S(
if (i >= p.shape.w) return;
uint row = i * 19u;
if (obstacle[i] != 0u) {
    for (uint q = 0u; q < 19u; ++q) { STR(dst,row+q,LDR(src,row+q)); }
    return;
}
uint nx = p.shape.x, ny = p.shape.y, nz = p.shape.z;
ivec3 cell = ivec3(int(i % nx), int(i / nx % ny), int(i / (nx * ny)));
RT f[19];
RT rho = rZero();
R3 mom = mk3(rZero(),rZero(),rZero());
for (uint q = 0u; q < 19u; ++q) {
    ivec4 c = p.dirs[q];
    uvec3 pos = uvec3(cell - c.xyz);
    uint j = pos.x + nx * (pos.y + ny * pos.z);
    bool wall = pos.x >= nx || pos.y >= ny || pos.z >= nz;
    if (!wall) wall = obstacle[j] != 0u;
    uint k = wall ? row + uint(c.w) : j * 19u + q;
    f[q] = LDR(src,k);
    rho = rAdd(rho,f[q]);
    mom = r3Add(mom,r3Scale(mk3(rInt(c.x),rInt(c.y),rInt(c.z)),f[q]));
}
R3 vel = mk3(rZero(),rZero(),rZero());
if (rLt(rZero(),rho)) vel = mk3(rDiv(mom.x,rho),rDiv(mom.y,rho),rDiv(mom.z,rho));
RT base = rSub(rOne(),rMul(CR(3u),r3Dot(vel,vel)));
RT result[19];
RT moving = rZero();
R3 sum = mk3(rZero(),rZero(),rZero());
bool valid = true;
for (uint q = 1u; q < 19u; ++q) {
    ivec4 c = p.dirs[q];
    R3 v = mk3(rInt(c.x),rInt(c.y),rInt(c.z));
    RT cu = r3Dot(v,vel);
    RT factor = rAdd(rAdd(base,rMul(rInt(3),cu)),rMul(CR(4u),rMul(cu,cu)));
    RT w = q <= 6u ? CR(1u) : CR(2u);
    RT eq = rMul(rMul(rho,w),factor);
    RT pop = rAdd(f[q],rMul(CR(0u),rSub(eq,f[q])));
    if (rLt(pop,rZero())) valid = false;
    result[q] = pop;
    moving = rAdd(moving,pop);
    sum = r3Add(sum,r3Scale(v,pop));
}
R3 err = r3Sub(mom,sum);
for (uint a = 0u; a < 3u; ++a) {
    RT diff = a == 0u ? err.x : (a == 1u ? err.y : err.z);
    uint q = 1u + 2u * a + (rLt(diff,rZero()) ? 1u : 0u);
    result[q] = rAdd(result[q],rAbs(diff));
    moving = rAdd(moving,rAbs(diff));
}
if (rLt(rho,moving)) valid = false;
result[0] = rSub(rho,moving);
for (uint q = 0u; q < 19u; ++q) {
    RT pop = valid ? result[q] : f[q];
    STR(dst,row+q,pop);
}
)S");
}
} // namespace lattice_detail

template<class S> class GpuLiquaLattice {
    spatial::GpuKernelSet kernel_;
    std::vector<uint32_t> constants_;
public:
    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        return spatial::gpuKernelSupported(d, 3) && kernel_.initialize(d,
            {{lattice_detail::source(true, exact), lattice_detail::source(false, exact), 3}}, "LIQUA D3Q19");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    bool step(gfx::Device& d, LatticeSize size, S omega,
              gfx::BufferHandle src, gfx::BufferHandle solid, gfx::BufferHandle dst) {
        const uint32_t n = latticeCells(size);
        const size_t bytes = size_t(n) * 19 * compute::kGpuRealWords<S> * sizeof(uint32_t);
        using spatial::gpu_query_detail::bufferFits;
        if (!n || !kernel_.ready(d) || !d.frameSerial() || !(omega > S{} && omega <= S::fromInt(1)) ||
            !spatial::gpuBuffersDistinct({src, solid, dst}) || !bufferFits(d, src, bytes) ||
            !bufferFits(d, dst, bytes) || !bufferFits(d, solid, n * sizeof(uint32_t))) return false;
        lattice_detail::Params p;
        p.shape = {size[0], size[1], size[2], n};
        auto& words = constants_;
        words.clear();
        words.reserve(10);
        for (S v : {omega, S::fromRatio(1,18), S::fromRatio(1,36), S::fromRatio(3,2), S::fromRatio(9,2)})
            compute::gpuRealAppend(words, v);
        for (uint32_t k = 0; k < words.size(); ++k) p.c[k / 4][k % 4] = words[k];
        return kernel_.encode(d, 0, {src, solid, dst}, &p, sizeof p, n);
    }
};

namespace lattice_detail {
inline std::string smokeSource(bool metal, bool exact) {
    return spatial::gpuKernelSource(metal,
        {{"uint","pop"},{"uint","wall"},{"uint","src"},{"uint","dst",false}},
        "uvec4 shape; ivec4 dirs[19]; uvec4 c[3];",compute::gpuRealFunctions(exact)+R"S(
RT smokeFlux(RT mass, RT speed) {
    RT cap = rDiv(rOne(),rInt(8));
    RT along = rLt(speed,rZero()) ? rZero() : (rLt(cap,speed) ? cap : speed);
    return rMul(mass,rAdd(rDiv(rOne(),rInt(32)),along));
}
)S",R"S(
if (i>=p.shape.w) return;
RT initial = LDR(src,i);
if (wall[i]!=0u) { STR(dst,i,initial); return; }
uint nx = p.shape.x, ny = p.shape.y, nz = p.shape.z;
ivec3 cell = ivec3(int(i%nx),int(i/nx%ny),int(i/(nx*ny)));
R3 origin = mk3(rZero(),rZero(),rZero());
RT value = initial;
for (uint q=0u; q<=6u; ++q) {
    ivec3 c = p.dirs[q].xyz;
    uvec3 pos = uvec3(cell+c);
    if (pos.x>=nx || pos.y>=ny || pos.z>=nz) continue;
    uint j = pos.x+nx*(pos.y+ny*pos.z);
    if (wall[j]!=0u) continue;
    RT rho = rZero();
    R3 v = mk3(rZero(),rZero(),rZero());
    for (uint k=0u; k<19u; ++k) {
        ivec3 axis = p.dirs[k].xyz;
        RT f = LDR(pop,j*19u+k);
        rho = rAdd(rho,f);
        v = r3Add(v,r3Scale(mk3(rInt(axis.x),rInt(axis.y),rInt(axis.z)),f));
    }
    if (rLt(rZero(),rho)) v = mk3(rDiv(v.x,rho),rDiv(v.y,rho),rDiv(v.z,rho));
    if (q==0u) { origin = v; continue; }
    R3 dir = mk3(rInt(c.x),rInt(c.y),rInt(c.z));
    RT incoming = smokeFlux(LDR(src,j),rNeg(r3Dot(v,dir)));
    RT outgoing = smokeFlux(initial,r3Dot(origin,dir));
    value = rAdd(value,rSub(incoming,outgoing));
}
STR(dst,i,value);
)S");
}
} // namespace lattice_detail

// Optional tracer reads the same pre-step populations as GpuLiquaLattice.
template<class S> class GpuLiquaSmoke {
    spatial::GpuKernelSet kernel_;
public:
    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        return spatial::gpuKernelSupported(d,4) && kernel_.initialize(d,
            {{lattice_detail::smokeSource(true,exact),lattice_detail::smokeSource(false,exact),4}},"LIQUA tracer");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    bool step(gfx::Device& d, LatticeSize size, gfx::BufferHandle populations,
              gfx::BufferHandle solid, gfx::BufferHandle src, gfx::BufferHandle dst) {
        const uint32_t n = latticeCells(size);
        const size_t bytes = size_t(n)*compute::kGpuRealWords<S>*sizeof(uint32_t);
        using spatial::gpu_query_detail::bufferFits;
        if (!n || !kernel_.ready(d) || !d.frameSerial() ||
            !spatial::gpuBuffersDistinct({populations,solid,src,dst}) ||
            !bufferFits(d,populations,bytes*19) || !bufferFits(d,solid,n*sizeof(uint32_t)) ||
            !bufferFits(d,src,bytes) || !bufferFits(d,dst,bytes)) return false;
        lattice_detail::Params p;
        p.shape = {size[0],size[1],size[2],n};
        return kernel_.encode(d,0,{populations,solid,src,dst},&p,sizeof p,n);
    }
};

} // namespace aiverse::fluid
