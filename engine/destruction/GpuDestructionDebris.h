#pragma once
// SHATTER D4: GPU twin of the deterministic debris integrator (engine/destruction/Debris.h) on Metal, Vulkan and
// GLES 3.1 compute from one shader body. One thread per body, pure 32-bit integer arithmetic (signed division
// truncates toward zero and `&` is two's complement on every backend), so each step is bit-identical to
// debrisStepReference in both numeric modes (catalog check BitExact).
#include "engine/destruction/Debris.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/spatial/GpuQuery.h"
#include <string>

namespace aiverse::destruction {

namespace gpu_debris_detail {
inline constexpr char kBody[] = R"S(
    if(i>=uint(p.limits.z))return;
    ivec4 pos=bodies[i*4u],sub=bodies[i*4u+1u],vel=bodies[i*4u+2u],half_=bodies[i*4u+3u];
    int flags=pos.w;
    if((flags&2)!=0)return;
    if(sub.w>=p.limits.y){bodies[i*4u]=ivec4(pos.xyz,flags|2);return;}
    sub.w+=1;
    if((flags&1)==0){
        vel.y-=p.motion.x;
        vel.xyz=clamp(vel.xyz,ivec3(-4194304),ivec3(4194304));
        ivec3 t=sub.xyz+vel.xyz;
        ivec3 r=t&ivec3(255);
        pos.xyz+=(t-r)/ivec3(256);
        sub.xyz=r;
        if(pos.y-half_.y<p.motion.y){
            pos.y=p.motion.y+half_.y;
            sub.y=0;
            vel.y=(-vel.y*p.motion.z)/256;
            vel.x=(vel.x*p.motion.w)/256;
            vel.z=(vel.z*p.motion.w)/256;
            if(abs(vel.x)+abs(vel.y)+abs(vel.z)<p.limits.x){vel.xyz=ivec3(0);sub.xyz=ivec3(0);flags|=1;}
        }
        int lim=1073741824;
        if(pos.x<-lim+half_.x||pos.x>lim-half_.x||pos.y<-lim+half_.y||pos.y>lim-half_.y||
           pos.z<-lim+half_.z||pos.z>lim-half_.z)flags|=2;
    }
    bodies[i*4u]=ivec4(pos.xyz,flags);
    bodies[i*4u+1u]=sub;
    bodies[i*4u+2u]=vel;
)S";

inline std::string source(bool metal) {
    std::string s;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define ivec4 int4
#define ivec3 int3
struct Params { int4 motion; int4 limits; };
kernel void cs_main(device int4* bodies [[buffer(0)]],constant Params& p [[buffer(8)]],uint i [[thread_position_in_grid]]){
)S");
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
struct Params { ivec4 motion; ivec4 limits; };
layout(std140,binding=8) uniform DebrisUniforms { Params p; };
layout(std430,binding=0) buffer B{ivec4 bodies[];};
void main(){
    uint i=gl_GlobalInvocationID.x;
)S";
    }
    s += kBody;
    s += "}\n";
    return s;
}
}  // namespace gpu_debris_detail

class GpuDestructionDebris {
    gfx::ComputeHandle kernel_{};
    gfx::Device* owner_ = nullptr;

public:
    GpuDestructionDebris() = default;
    GpuDestructionDebris(const GpuDestructionDebris&) = delete;
    GpuDestructionDebris& operator=(const GpuDestructionDebris&) = delete;
    static bool supported(const gfx::Device& d) {
        return spatial::GpuFlatQuery::supported(d) &&
               (d.info().backend != gfx::Backend::GLES3 || d.supportsGlesComputeResources(1, 0));
    }
    bool initialize(gfx::Device& d) {
        if ((owner_ && owner_ != &d) || !supported(d)) return false;
        if (owner_ == &d && kernel_.valid()) return true;
        owner_ = &d;
        const auto m = gpu_debris_detail::source(true), g = gpu_debris_detail::source(false);
        kernel_ = spatial::gpu_query_detail::createKernel(d, m.c_str(), g.c_str(), "SHATTER debris", 1u);
        if (!kernel_.valid()) {
            owner_ = nullptr;
            return false;
        }
        return true;
    }
    // Encodes `ticks` steps of every body in `bodies` (DebrisState per body, read and written in place).
    // `params` is validated as for debrisStepReference; its body count (limits[2]) is the thread count.
    bool step(gfx::Device& d, gfx::BufferHandle bodies, const DebrisParams& params, std::uint32_t ticks = 1) {
        using spatial::gpu_query_detail::bufferFits;
        const auto count = static_cast<std::uint32_t>(params.limits[2]);
        if (owner_ != &d || !d.frameSerial() || !kernel_.valid() || !validDebrisParams(params) || !count ||
            !bufferFits(d, bodies, std::size_t(count) * sizeof(DebrisState)))
            return false;
        for (std::uint32_t t = 0; t < ticks; ++t) {
            if (!d.beginCompute(kernel_)) return false;
            d.setComputeBuffer(0, bodies);
            d.setComputeUniforms(&params, sizeof params);
            const bool ok = d.dispatchChecked(count);
            d.endCompute();
            if (!ok) return false;
        }
        return true;
    }
    void shutdown(gfx::Device& d) {
        if (owner_ != &d) return;
        if (kernel_.valid()) d.destroyCompute(kernel_);
        kernel_ = {};
        owner_ = nullptr;
    }
};

}  // namespace aiverse::destruction
