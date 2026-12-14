// GPU twin `render.splat_proxy` (Vulkan, GLES 3.1, Metal from one body) of the splat proxy scatter
// buildSplatProxyCpu() (SplatProxy.h): one thread per splat computes its cell and top exactly like splatProxyCell()
// and scatters with ATOMIC_MAX (top) and ATOMIC_ADD (count). Check: Tolerance (baked data; see SplatProxy.h for the
// stated bound). Use it for big scans (millions of splats) when baking the proxy at import or in Studio;
// finishSplatProxy() then runs on the read-back grid.
#pragma once
#include "SplatProxy.h"
#include "engine/spatial/GpuComputeKernel.h"

#include <string>

namespace aiverse::render::splat {

namespace gpu_splat_proxy_detail {
inline constexpr char kParams[] = "vec4 frame; vec4 shape; uvec4 info;";
inline constexpr char kDecl[] = "struct Src { vec4 a; vec4 b; vec4 c; };\n";
// Same operation order as splatProxyCell().
inline constexpr char kBody[] = R"S(
    if(i>=p.info.x)return;
    Src s=src[i];
    if(!(s.a.w>=p.shape.x))return;
    float fx=floor((s.a.x-p.frame.x)*p.frame.z);
    float fz=floor((s.a.z-p.frame.y)*p.frame.z);
    if(!(fx>=0.0&&fz>=0.0&&fx<float(p.info.y)&&fz<float(p.info.z)))return;
    float qx=s.b.x,qy=s.b.y,qz=s.b.z,qw=s.b.w;
    float n2=qx*qx+qy*qy+qz*qz+qw*qw;
    if(!(n2>0.0))return;
    float r0=2.0*(qx*qy+qw*qz)/n2*s.c.x;
    float r1=(1.0-2.0*(qx*qx+qz*qz)/n2)*s.c.y;
    float r2=2.0*(qy*qz-qw*qx)/n2*s.c.z;
    float sigma=sqrt(r0*r0+r1*r1+r2*r2);
    float mm=floor((s.a.y+p.shape.y*sigma-p.frame.w)*1000.0+0.5);
    uint cell=uint(fz)*p.info.y+uint(fx);
    uint t=uint(clamp(mm,0.0,2.0e9))+1u;
    ATOMIC_MAX(top,cell,t);
    ATOMIC_ADD(cnt,cell,1u);
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"Src", "src"}, {"uint", "top", false, true}, {"uint", "cnt", false, true}},
                                    kParams, kDecl, kBody);
}
} // namespace gpu_splat_proxy_detail

// src: SplatProxySource per splat; top / count: nx*nz uints, zeroed by the caller before the first dispatch.
class GpuSplatProxy {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_splat_proxy_detail::source(true), gpu_splat_proxy_detail::source(false), 3}},
                               "GPU splat proxy");
    }
    bool dispatch(gfx::Device& d, gfx::BufferHandle src, gfx::BufferHandle top, gfx::BufferHandle count,
                  const SplatProxyUniforms& u) {
        const uint32_t n = u.info[0];
        const size_t cells = size_t(u.info[1]) * u.info[2];
        if (!set_.ready(d) || !d.frameSerial() || !n || n > spatial::kMaxGpuQueryEntries || !cells ||
            !spatial::gpuBuffersDistinct({src, top, count})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, src, size_t(n) * sizeof(SplatProxySource)) || !bufferFits(d, top, cells * 4) ||
            !bufferFits(d, count, cells * 4)) return false;
        return set_.encode(d, 0, {src, top, count}, &u, sizeof u, n);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::render::splat
