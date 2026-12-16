// GPU twin of the splat projection (catalog id render.splat_project, CPU reference
// engine/render/splat/SplatProject.h). One shader body for Metal and portable GLSL (Vulkan and
// GLES 3.1). Float presentation output, compared with the CPU reference by tolerance:
// centre/conic/radius/depth within a relative 1e-4 (radius may round up one pixel), colour bytes
// within 1, keys within 1 step, visibility identical except at the thresholds.
// The (key, index) pairs feed engine/spatial/GpuRadixSort.h (16 key bits), whose stable order is
// the CPU std::stable_sort order for equal keys.
#pragma once

#include "SplatProject.h"
#include "engine/gfx/Gfx.h"
#include "engine/gfx/MetalShaderSource.h"
#include "engine/spatial/GpuQuery.h"
#include "engine/spatial/GpuRadixSort.h"

#include <string>

namespace aiverse::render::splat {
namespace gpu_splat_detail {

inline constexpr char kProjectBody[] = R"S(
    if(i>=p.info.x) return;
    keys[i]=uvec2(65535u,i);
    proj[i].a=vec4(0.0f);proj[i].b=vec4(0.0f);
    if((p.info.w&2u)!=0u){
        uint ci=p.info.x+(i>>8u);
        vec4 cr=recs[ci].rotation;
        float ccount=recs[ci].scale.x;
        float ccx=p.c0.x*cr.x+p.c1.x*cr.y+p.c2.x*cr.z+p.c3.x;
        float ccy=p.c0.y*cr.x+p.c1.y*cr.y+p.c2.y*cr.z+p.c3.y;
        float ccz=p.c0.z*cr.x+p.c1.z*cr.y+p.c2.z*cr.z+p.c3.z;
        float cd=-ccz;
        float rr=cr.w*max(length(p.c0.xyz),max(length(p.c1.xyz),length(p.c2.xyz)));
        float tnx=0.5f*p.focal.z/p.focal.x, tny=0.5f*p.focal.w/p.focal.y;
        if(cd+rr<=p.depth.x) return;
        if(ccx-tnx*cd>rr*sqrt(1.0f+tnx*tnx) || -ccx-tnx*cd>rr*sqrt(1.0f+tnx*tnx)) return;
        if(ccy-tny*cd>rr*sqrt(1.0f+tny*tny) || -ccy-tny*cd>rr*sqrt(1.0f+tny*tny)) return;
        float k=ccount;
        if(p.depth.w>0.0f){
            float rpx=rr*p.focal.y/max(cd-rr,p.depth.x);
            k=min(max(ceil(p.depth.w*rpx*rpx),16.0f),ccount);
        }
        if(float(i&255u)>=k) return;
    }
    vec4 po=recs[i].posOpacity;
    float tx=p.c0.x*po.x+p.c1.x*po.y+p.c2.x*po.z+p.c3.x;
    float ty=p.c0.y*po.x+p.c1.y*po.y+p.c2.y*po.z+p.c3.y;
    float tz=p.c0.z*po.x+p.c1.z*po.y+p.c2.z*po.z+p.c3.z;
    float d=-tz;
    if(!(d>p.depth.x)) return;
    vec4 q=recs[i].rotation;
    vec4 s=recs[i].scale;
    float R0=1.0f-2.0f*(q.y*q.y+q.z*q.z), R1=2.0f*(q.x*q.y-q.w*q.z), R2=2.0f*(q.x*q.z+q.w*q.y);
    float R3=2.0f*(q.x*q.y+q.w*q.z), R4=1.0f-2.0f*(q.x*q.x+q.z*q.z), R5=2.0f*(q.y*q.z-q.w*q.x);
    float R6=2.0f*(q.x*q.z-q.w*q.y), R7=2.0f*(q.y*q.z+q.w*q.x), R8=1.0f-2.0f*(q.x*q.x+q.y*q.y);
    float M0=R0*s.x,M1=R1*s.y,M2=R2*s.z,M3=R3*s.x,M4=R4*s.y,M5=R5*s.z,M6=R6*s.x,M7=R7*s.y,M8=R8*s.z;
    float S00=M0*M0+M1*M1+M2*M2, S01=M0*M3+M1*M4+M2*M5, S02=M0*M6+M1*M7+M2*M8;
    float S11=M3*M3+M4*M4+M5*M5, S12=M3*M6+M4*M7+M5*M8, S22=M6*M6+M7*M7+M8*M8;
    float fx=p.focal.x,fy=p.focal.y,w=p.focal.z,h=p.focal.w;
    float limX=1.3f*0.5f*w/fx, limY=1.3f*0.5f*h/fy;
    float cx=clamp(tx/d,-limX,limX)*d, cy=clamp(ty/d,-limY,limY)*d;
    float j00=fx/d, j02=fx*cx/(d*d), j11=fy/d, j12=fy*cy/(d*d);
    float T00=j00*p.c0.x+j02*p.c0.z, T01=j00*p.c1.x+j02*p.c1.z, T02=j00*p.c2.x+j02*p.c2.z;
    float T10=j11*p.c0.y+j12*p.c0.z, T11=j11*p.c1.y+j12*p.c1.z, T12=j11*p.c2.y+j12*p.c2.z;
    float U00=T00*S00+T01*S01+T02*S02, U01=T00*S01+T01*S11+T02*S12, U02=T00*S02+T01*S12+T02*S22;
    float U10=T10*S00+T11*S01+T12*S02, U11=T10*S01+T11*S11+T12*S12, U12=T10*S02+T11*S12+T12*S22;
    float ca=U00*T00+U01*T01+U02*T02;
    float cb=U00*T10+U01*T11+U02*T12;
    float cc=U10*T10+U11*T11+U12*T12;
    float detOrig=ca*cc-cb*cb;
    ca+=0.3f; cc+=0.3f;
    float det=ca*cc-cb*cb;
    if(!(det>0.0f)) return;
    float inv=1.0f/det;
    float mid=0.5f*(ca+cc);
    float lambda=mid+sqrt(max(0.1f,mid*mid-det));
    float radius=ceil(3.0f*sqrt(lambda));
    float sx=fx*tx/d+0.5f*w, sy=fy*ty/d+0.5f*h;
    if(sx+radius<0.0f||sx-radius>w||sy+radius<0.0f||sy-radius>h) return;
    float alpha=po.w;
    if((p.info.w&1u)!=0u) alpha*=sqrt(max(detOrig*inv,0.0f));
    if(alpha<1.0f/255.0f) return;
    float dx=po.x-p.cam.x, dy=po.y-p.cam.y, dz=po.z-p.cam.z;
    float dl=sqrt(dx*dx+dy*dy+dz*dz);
    float il=dl>0.0f?1.0f/dl:0.0f;
    dx*=il;dy*=il;dz*=il;
    float basis[15];
    for(uint k=0u;k<15u;++k) basis[k]=0.0f;
    uint degree=p.info.y;
    if(degree>=1u){basis[0]=-0.4886025119029199f*dy;basis[1]=0.4886025119029199f*dz;basis[2]=-0.4886025119029199f*dx;}
    if(degree>=2u){
        float xx=dx*dx,yy=dy*dy,zz=dz*dz;
        basis[3]=1.0925484305920792f*dx*dy;basis[4]=-1.0925484305920792f*dy*dz;
        basis[5]=0.31539156525252005f*(2.0f*zz-xx-yy);basis[6]=-1.0925484305920792f*dx*dz;
        basis[7]=0.5462742152960396f*(xx-yy);
        if(degree>=3u){
            basis[8]=-0.5900435899266435f*dy*(3.0f*xx-yy);basis[9]=2.890611442640554f*dx*dy*dz;
            basis[10]=-0.4570457994644658f*dy*(4.0f*zz-xx-yy);basis[11]=0.3731763325901154f*dz*(2.0f*zz-3.0f*xx-3.0f*yy);
            basis[12]=-0.4570457994644658f*dx*(4.0f*zz-xx-yy);basis[13]=1.445305721320277f*dz*(xx-yy);
            basis[14]=-0.5900435899266435f*dx*(xx-3.0f*yy);
        }
    }
    uint rest=degree==0u?0u:(degree+1u)*(degree+1u)-1u;
    vec4 dc=recs[i].dc;
    float rgb[3];
    for(uint ch=0u;ch<3u;++ch){
        float v=0.28209479177387814f*(ch==0u?dc.x:(ch==1u?dc.y:dc.z));
        for(uint j=0u;j<rest;++j) v+=basis[j]*sh[i*p.info.z+j*3u+ch];
        rgb[ch]=max(v+0.5f,0.0f);
    }
    float kq=clamp((d-p.depth.y)*p.depth.z,0.0f,1.0f);
    uint key=65534u-uint(floor(kq*65534.0f+0.5f));
    uint rgba8=uint(floor(clamp(rgb[0],0.0f,1.0f)*255.0f+0.5f))|
                (uint(floor(clamp(rgb[1],0.0f,1.0f)*255.0f+0.5f))<<8u)|
                (uint(floor(clamp(rgb[2],0.0f,1.0f)*255.0f+0.5f))<<16u)|
                (uint(floor(clamp(alpha,0.0f,1.0f)*255.0f+0.5f))<<24u);
    keys[i]=uvec2(key,i);
    proj[i].a=vec4(sx,sy,cc*inv,-cb*inv);
    proj[i].b=vec4(ca*inv,d,radius,U2F(rgba8));
)S";

inline std::string source(bool metal) {
    std::string s;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec4 float4
#define uvec2 uint2
#define U2F(x) as_type<float>(x)
struct Rec { float4 posOpacity, scale, rotation, dc; };
struct Proj { float4 a, b; };
struct Params { float4 c0, c1, c2, c3, cam, focal, depth; uint4 info; };
kernel void cs_main(device const Rec* recs [[buffer(0)]], device const float* sh [[buffer(1)]],
                    device Proj* proj [[buffer(2)]], device uint2* keys [[buffer(3)]],
                    constant Params& p [[buffer(8)]], uint i [[thread_position_in_grid]]) {
)S");
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
#define U2F(x) uintBitsToFloat(x)
struct Rec { vec4 posOpacity, scale, rotation, dc; };
struct Proj { vec4 a, b; };
layout(std430,binding=0) readonly buffer Recs { Rec recs[]; };
layout(std430,binding=1) readonly buffer Sh { float sh[]; };
layout(std430,binding=2) writeonly buffer Projected { Proj proj[]; };
layout(std430,binding=3) writeonly buffer Keys { uvec2 keys[]; };
struct Params { vec4 c0, c1, c2, c3, cam, focal, depth; uvec4 info; };
layout(std140,binding=8) uniform SplatUniforms { Params p; };
void main(){
    uint i=gl_GlobalInvocationID.x;
)S";
    }
    s += kProjectBody;
    s += "}\n";
    return s;
}

// Gather: rank r of the sorted (key, index) list -> projected record of that splat, written as two
// RGBA32F texels per splat so the draw reads splats back to front by instance id. A permutation:
// bit-exact against the CPU gather of the same inputs.
inline constexpr char kGatherBody[] = R"S(
    if(r>=p.info.x) return;
    uint idx=keys[r].y;
    outp[r]=proj[idx];
)S";

inline std::string gatherSource(bool metal) {
    std::string s;
    if (metal) {
        s = AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
struct Proj { float4 a, b; };
struct Params { uint4 info; };
kernel void cs_main(device const Proj* proj [[buffer(0)]], device const uint2* keys [[buffer(1)]],
                    device Proj* outp [[buffer(2)]], constant Params& p [[buffer(8)]],
                    uint r [[thread_position_in_grid]]) {
)S");
    } else {
        s = R"S(#version 450
layout(local_size_x=64) in;
struct Proj { vec4 a, b; };
layout(std430,binding=0) readonly buffer Projected { Proj proj[]; };
layout(std430,binding=1) readonly buffer Keys { uvec2 keys[]; };
layout(std430,binding=2) writeonly buffer Gathered { Proj outp[]; };
struct Params { uvec4 info; };
layout(std140,binding=8) uniform SplatGatherUniforms { Params p; };
void main(){
    uint r=gl_GlobalInvocationID.x;
)S";
    }
    s += kGatherBody;
    s += "}\n";
    return s;
}

} // namespace gpu_splat_detail

// Caller-owned storage buffers for one cloud and one view.
struct GpuSplatBuffers {
    gfx::BufferHandle records{};     // SplatGpuRecord[count]
    gfx::BufferHandle sh{};          // float[count * SH floats per splat] (>= 1 float)
    gfx::BufferHandle projected{};   // SplatProjected[count]
    gfx::BufferHandle keysA{}, keysB{};   // SplatSortKey[count], radix ping-pong
    gfx::BufferHandle radixScratch{};     // spatial::gpuRadixScratchBytes(count)
};

class GpuSplatProject {
public:
    GpuSplatProject() = default;
    GpuSplatProject(const GpuSplatProject&) = delete;
    GpuSplatProject& operator=(const GpuSplatProject&) = delete;

    static bool supported(const gfx::Device& d) { return spatial::GpuRadixSort::supported(d); }
    bool initialize(gfx::Device& d) {
        if ((owner_ && owner_ != &d) || !supported(d)) return false;
        if (owner_ == &d && kernel_.valid()) return true;
        owner_ = &d;
        const auto m = gpu_splat_detail::source(true), g = gpu_splat_detail::source(false);
        kernel_ = spatial::gpu_query_detail::createKernel(d, m.c_str(), g.c_str(), "Splat projection", 15u);
        const auto gm = gpu_splat_detail::gatherSource(true), gg = gpu_splat_detail::gatherSource(false);
        gather_ = spatial::gpu_query_detail::createKernel(d, gm.c_str(), gg.c_str(), "Splat draw-order gather", 7u);
        if (!kernel_.valid() || !gather_.valid() || !radix_.initialize(d)) { shutdown(d); return false; }
        return true;
    }
    // Encodes projection then the 16-bit stable radix sort. `sorted` receives keysA or keysB.
    // Encoding only; false means the caller falls back to the CPU path for this frame.
    bool projectAndSort(gfx::Device& d, const GpuSplatBuffers& b, const SplatViewParams& p, gfx::BufferHandle& sorted) {
        sorted = {};
        const uint32_t n = p.info[0];
        using spatial::gpu_query_detail::bufferFits;
        if (owner_ != &d || !kernel_.valid() || !n || !d.frameSerial() ||
            !bufferFits(d, b.records, size_t(n) * sizeof(SplatGpuRecord)) ||
            !bufferFits(d, b.sh, std::max<size_t>(size_t(n) * p.info[2], 1) * sizeof(float)) ||
            !bufferFits(d, b.projected, size_t(n) * sizeof(SplatProjected)) ||
            !bufferFits(d, b.keysA, size_t(n) * sizeof(SplatSortKey)))
            return false;
        if (!d.beginCompute(kernel_)) return false;
        d.setComputeBuffer(0, b.records); d.setComputeBuffer(1, b.sh);
        d.setComputeBuffer(2, b.projected); d.setComputeBuffer(3, b.keysA);
        d.setComputeUniforms(&p, sizeof p);
        const bool ok = d.dispatchChecked(n);
        d.endCompute();
        if (!ok) return false;
        return radix_.sort(d, b.keysA, b.keysB, b.radixScratch, n, kSplatKeyBits, sorted);
    }
    // Encodes the gather of `count` projected records into draw order (back to front). `out` holds
    // count SplatProjected records; rows of the draw texture follow each other without padding.
    bool gather(gfx::Device& d, gfx::BufferHandle projected, gfx::BufferHandle sorted, gfx::BufferHandle out,
                uint32_t count) {
        using spatial::gpu_query_detail::bufferFits;
        if (owner_ != &d || !gather_.valid() || !count || !d.frameSerial() ||
            !bufferFits(d, projected, size_t(count) * sizeof(SplatProjected)) ||
            !bufferFits(d, sorted, size_t(count) * sizeof(SplatSortKey)) ||
            !bufferFits(d, out, size_t(count) * sizeof(SplatProjected)))
            return false;
        const uint32_t info[4] = {count, 0u, 0u, 0u};
        if (!d.beginCompute(gather_)) return false;
        d.setComputeBuffer(0, projected); d.setComputeBuffer(1, sorted); d.setComputeBuffer(2, out);
        d.setComputeUniforms(info, sizeof info);
        const bool ok = d.dispatchChecked(count);
        d.endCompute();
        return ok;
    }
    void shutdown(gfx::Device& d) {
        if (owner_ != &d) return;
        if (kernel_.valid()) d.destroyCompute(kernel_);
        if (gather_.valid()) d.destroyCompute(gather_);
        kernel_ = {}; gather_ = {};
        radix_.shutdown(d);
        owner_ = nullptr;
    }
private:
    gfx::ComputeHandle kernel_{}, gather_{};
    spatial::GpuRadixSort radix_;
    gfx::Device* owner_ = nullptr;
};

} // namespace aiverse::render::splat
