// MIMIC (video mocap) — GPU twins of the pose-estimation image side (PoseImage.h), Vulkan / GLES 3.1 / Metal from one
// body each: the crop → NCHW tensor (bilinear, display rotation, mean / std, RGB / BGR; thread per tensor pixel) and
// the heatmap / SimCC decoders (thread per keypoint). The tensor can stay on the GPU for SYNAPSE's GPU backend.
//
// Check: Tolerance (presentation: estimator input / output, float). The argmax runs on the same floats and picks the
// same first maximum; the tensor differs only by contraction in the bilinear blend. Stated bounds (fixture
// tests/render/video_mocap_gpu_fixture.h): tensor <= 1e-4 (normalised units), keypoints <= 1e-4 tensor px, scores equal.
// Large tensors are dispatched in chunks of kMaxGpuQueryEntries threads.
#pragma once
#include "PoseImage.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <string>

namespace aiverse::animation::capture {

struct alignas(16) GpuPoseImageParams {
    std::array<uint32_t, 4> info{};    // crop: tensor W, H, picture width, height; decode: K, H or Wx, W or Hy
    std::array<uint32_t, 4> info2{};   // crop: rotation, bgr, first thread, thread count; decode: -, -, first, count
    std::array<float, 4> box{};        // crop box (cx, cy, w, h); decode: tensor W, H, SimCC ratio
    std::array<float, 4> mean{};
    std::array<float, 4> stdev{};
};
static_assert(sizeof(GpuPoseImageParams) == 80);

namespace gpu_pose_image_detail {
inline constexpr char kCropBody[] = R"S(
#define PIX(xx,yy,cc) (((xx)<0||(yy)<0||(xx)>=iw||(yy)>=ih)?0.0:float((rgba[uint(yy)*uint(iw)+uint(xx)]>>(8u*uint(cc)))&255u))
    if(i>=p.info2.w)return;
    uint t=p.info2.z+i;
    uint W=p.info.x;uint H=p.info.y;
    if(t>=W*H)return;
    int iw=int(p.info.z);int ih=int(p.info.w);
    uint rot=p.info2.x;
    uint u=t%W;uint v=t/W;
    float xd=p.box.x-0.5*p.box.z+(float(u)+0.5)*p.box.z/float(W);
    float yd=p.box.y-0.5*p.box.w+(float(v)+0.5)*p.box.w/float(H);
    float xs=xd;float ys=yd;
    if(rot==90u){xs=yd;ys=float(ih-1)-xd;}
    else if(rot==180u){xs=float(iw-1)-xd;ys=float(ih-1)-yd;}
    else if(rot==270u){xs=float(iw-1)-yd;ys=xd;}
    float fx0=floor(xs);float fy0=floor(ys);
    int x0=int(fx0);int y0=int(fy0);
    float ax=xs-fx0;float ay=ys-fy0;
    for(int c=0;c<3;++c){
        int src=p.info2.y!=0u?2-c:c;
        float a=PIX(x0,y0,src);float b=PIX(x0+1,y0,src);
        float d=PIX(x0,y0+1,src);float e=PIX(x0+1,y0+1,src);
        float top=a+(b-a)*ax;float bot=d+(e-d)*ax;
        float val=top+(bot-top)*ay;
        float m=src==0?p.mean.x:(src==1?p.mean.y:p.mean.z);
        float sd=src==0?p.stdev.x:(src==1?p.stdev.y:p.stdev.z);
        outp[uint(c)*W*H+t]=(val-m)/sd;
    }
)S";
inline constexpr char kHeatmapBody[] = R"S(
    if(i>=p.info2.w)return;
    uint k=p.info2.z+i;
    uint K=p.info.x;uint H=p.info.y;uint W=p.info.z;
    if(k>=K)return;
    uint plane=W*H;uint base=k*plane;
    uint best=0u;
    for(uint j=1u;j<plane;++j)if(hm[base+j]>hm[base+best])best=j;
    uint x=best%W;uint y=best/W;
    float fx=float(x);float fy=float(y);
    if(x>0u&&x<W-1u){float d=hm[base+best+1u]-hm[base+best-1u];fx+=d>0.0?0.25:(d<0.0?-0.25:0.0);}
    if(y>0u&&y<H-1u){float d=hm[base+best+W]-hm[base+best-W];fy+=d>0.0?0.25:(d<0.0?-0.25:0.0);}
    outp[k]=vec4((fx+0.5)*p.box.x/float(W)-0.5,(fy+0.5)*p.box.y/float(H)-0.5,hm[base+best],0.0);
)S";
inline constexpr char kSimccBody[] = R"S(
    if(i>=p.info2.w)return;
    uint k=p.info2.z+i;
    uint K=p.info.x;uint Wx=p.info.y;uint Hy=p.info.z;
    if(k>=K)return;
    uint bx=0u;uint by=0u;
    for(uint j=1u;j<Wx;++j)if(sx[k*Wx+j]>sx[k*Wx+bx])bx=j;
    for(uint j=1u;j<Hy;++j)if(sy[k*Hy+j]>sy[k*Hy+by])by=j;
    outp[k]=vec4(float(bx)/p.box.z,float(by)/p.box.z,min(sx[k*Wx+bx],sy[k*Hy+by]),0.0);
)S";
inline constexpr const char* kParams = "uvec4 info; uvec4 info2; vec4 box; vec4 mean; vec4 stdev;";
inline std::string crop(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "rgba"}, {"float", "outp", false}}, kParams, "", kCropBody);
}
inline std::string heatmap(bool metal) {
    return spatial::gpuKernelSource(metal, {{"float", "hm"}, {"vec4", "outp", false}}, kParams, "", kHeatmapBody);
}
inline std::string simcc(bool metal) {
    return spatial::gpuKernelSource(metal, {{"float", "sx"}, {"float", "sy"}, {"vec4", "outp", false}}, kParams, "", kSimccBody);
}
} // namespace gpu_pose_image_detail

class GpuPoseImage {
    spatial::GpuKernelSet set_;
    bool run(gfx::Device& d, size_t k, std::initializer_list<gfx::BufferHandle> b, uint32_t threads, GpuPoseImageParams p) {
        if (!set_.ready(d) || !d.frameSerial() || !threads || !spatial::gpuBuffersDistinct(b)) return false;
        for (uint32_t first = 0; first < threads; first += spatial::kMaxGpuQueryEntries) {
            const uint32_t count = std::min(spatial::kMaxGpuQueryEntries, threads - first);
            p.info2[2] = first; p.info2[3] = count;
            if (!set_.encode(d, k, b, &p, sizeof(p), count)) return false;
        }
        return true;
    }

public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 3); }
    bool initialize(gfx::Device& d) {
        using namespace gpu_pose_image_detail;
        if (!supported(d)) return false;
        return set_.initialize(d, {{crop(true), crop(false), 2}, {heatmap(true), heatmap(false), 2}, {simcc(true), simcc(false), 3}}, "MIMIC pose image twins");
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }

    // rgba: one uint per stored pixel; out: 3 * W * H floats (NCHW).
    bool cropToTensor(gfx::Device& d, gfx::BufferHandle rgba, gfx::BufferHandle out, int width, int height, int rotation,
                      const CropBox& box, const TensorSpec& t) {
        if (width <= 0 || height <= 0 || t.width <= 0 || t.height <= 0 || !box.valid()) return false;
        GpuPoseImageParams p;
        p.info = {uint32_t(t.width), uint32_t(t.height), uint32_t(width), uint32_t(height)};
        p.info2[0] = uint32_t(rotation); p.info2[1] = t.bgr ? 1u : 0u;
        p.box = {box.cx, box.cy, box.w, box.h};
        p.mean = {t.mean[0], t.mean[1], t.mean[2], 0};
        p.stdev = {t.stdev[0], t.stdev[1], t.stdev[2], 1};
        return run(d, 0, {rgba, out}, uint32_t(t.width * t.height), p);
    }
    // out: K vec4 (u, v, score, 0) in tensor pixels.
    bool decodeHeatmaps(gfx::Device& d, gfx::BufferHandle heatmaps, gfx::BufferHandle out, int K, int H, int W, const TensorSpec& t) {
        if (K <= 0 || H <= 0 || W <= 0) return false;
        GpuPoseImageParams p;
        p.info = {uint32_t(K), uint32_t(H), uint32_t(W), 0};
        p.box = {float(t.width), float(t.height), 0, 0};
        return run(d, 1, {heatmaps, out}, uint32_t(K), p);
    }
    bool decodeSimcc(gfx::Device& d, gfx::BufferHandle sx, gfx::BufferHandle sy, gfx::BufferHandle out, int K, int Wx, int Hy, float ratio) {
        if (K <= 0 || Wx <= 0 || Hy <= 0 || ratio <= 0) return false;
        GpuPoseImageParams p;
        p.info = {uint32_t(K), uint32_t(Wx), uint32_t(Hy), 0};
        p.box = {0, 0, ratio, 0};
        return run(d, 2, {sx, sy, out}, uint32_t(K), p);
    }
};

} // namespace aiverse::animation::capture
