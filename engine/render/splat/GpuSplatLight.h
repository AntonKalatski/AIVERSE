// GPU twin `render.splat_light` (Vulkan, GLES 3.1, Metal from one body) of the splat light probe lanes
// splatLightLane() (SplatLight.h): thread `lane` sums splats lane, lane + lanes, ... exactly like the CPU lane and
// writes 4 vec4; finishSplatLight() adds the lanes on the host. Check: Tolerance (baked data), bound in SplatLight.h.
#pragma once
#include "SplatLight.h"
#include "engine/spatial/GpuComputeKernel.h"

#include <string>

namespace aiverse::render::splat {

namespace gpu_splat_light_detail {
inline constexpr char kParams[] = "vec4 probe; uvec4 info;";
inline constexpr char kDecl[] = "struct Src { vec4 a; vec4 b; vec4 c; };\n";
inline constexpr char kBody[] = R"S(
    if(i>=p.info.y)return;
    vec4 m0=vec4(0.0),mx=vec4(0.0),my=vec4(0.0),mz=vec4(0.0);
    for(uint k=i;k<p.info.x;k+=p.info.y){
        Src s=src[k];
        float dx=s.a.x-p.probe.x,dy=s.a.y-p.probe.y,dz=s.a.z-p.probe.z;
        float s2=dx*dx+dy*dy+dz*dz;
        if(!(s2>1e-8))continue;
        float r=(s.c.x+s.c.y+s.c.z)*(1.0/3.0);
        float w=min(s.a.w*3.14159265358979*r*r/s2,2.0*3.14159265358979);
        float inv=1.0/sqrt(s2);
        vec3 d=vec3(dx*inv,dy*inv,dz*inv);
        vec3 cw=col[k].xyz*w;
        m0+=vec4(cw,w);
        mx+=vec4(cw*d.x,0.0);
        my+=vec4(cw*d.y,0.0);
        mz+=vec4(cw*d.z,0.0);
    }
    outl[i*4u]=m0;outl[i*4u+1u]=mx;outl[i*4u+2u]=my;outl[i*4u+3u]=mz;
)S";
inline std::string source(bool metal) {
    return spatial::gpuKernelSource(metal, {{"Src", "src"}, {"vec4", "col"}, {"vec4", "outl", false}}, kParams, kDecl, kBody);
}
} // namespace gpu_splat_light_detail

// src: SplatProxySource per splat; colours: vec4 per splat (packSplatLightColours); lanes: info.y * 64 bytes.
class GpuSplatLight {
    spatial::GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        return set_.initialize(d, {{gpu_splat_light_detail::source(true), gpu_splat_light_detail::source(false), 3}},
                               "GPU splat light probe");
    }
    bool dispatch(gfx::Device& d, gfx::BufferHandle src, gfx::BufferHandle colours, gfx::BufferHandle lanes,
                  const SplatLightUniforms& u) {
        const uint32_t n = u.info[0], l = u.info[1];
        if (!set_.ready(d) || !d.frameSerial() || !n || !l || l > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({src, colours, lanes})) return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, src, size_t(n) * sizeof(SplatProxySource)) || !bufferFits(d, colours, size_t(n) * 16) ||
            !bufferFits(d, lanes, size_t(l) * 64)) return false;
        return set_.encode(d, 0, {src, colours, lanes}, &u, sizeof u, l);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::render::splat
