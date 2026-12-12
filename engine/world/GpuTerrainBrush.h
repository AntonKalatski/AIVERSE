// GPU twin of the terrain brushes in TerrainBrush.h (Vulkan / GLES 3.1 / Metal, one kernel body each).
//  - sculpt: one dab over its sample rect (raise, lower, set, flatten, noise, smooth, erode, stamp). The grid lives in
//    two int buffers (one int per int16 sample): the dab reads `grid` and writes `scratch` over the rect, then the
//    rect is copied back, so `grid` always holds the current heights and smooth / erode read the pre-dab snapshot
//    exactly like the CPU. Flatten's weighted mean runs in one invocation in the CPU's row-major order.
//  - splat: material paint in place on RGBA8 samples packed in one uint each (samples are independent).
// Check: Tolerance (authoring data, not simulation state; float mode): per sample at most one height step
// (1/16 world unit) and one splat step (1/255) from the CPU reference; the differences come from sqrt vs hypot and
// GPU division / fused multiply-add. Fixture: tests/render/compute_gpu_terrain_brush_fixture.h. Switch CPU<->GPU
// only between strokes (a new stroke is the safe point), never inside one.
#pragma once
#include "TerrainBrush.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <cstring>

namespace aiverse::world::terrain_brush {

struct alignas(16) GpuTerrainBrushParams {
    std::array<uint32_t, 4> info{};   // op | layer, sw, sh, seed
    std::array<int32_t, 4> rect{};    // i0, j0, i1, j1 (inclusive)
    std::array<float, 4> a{};         // cx, cz, rs (samples), strength
    std::array<float, 4> b{};         // hardness, noise scale s1, cos(angle), sin(angle)
    std::array<uint32_t, 4> c{};      // stamp w, stamp h, has stamp, k
    std::array<float, 4> e{};         // 1/k, radius, 0, 0
};

namespace gpu_terrain_brush_detail {
inline constexpr char kParams[] = "uvec4 info; ivec4 rect; vec4 a; vec4 b; uvec4 c; vec4 e;";
inline constexpr char kDecl[] = R"S(
uint tbHash(int x,int y,uint s){
    uint h=uint(x)*374761393u+uint(y)*668265263u+s*2246822519u;
    h=(h^(h>>13))*1274126177u;
    return h^(h>>16);
}
float tbV(int a,int b,uint s){return float(tbHash(a,b,s)&65535u)*(2.0/65535.0)-1.0;}
float tbNoise(float x,float y,uint s){
    int xi=int(floor(x));int yi=int(floor(y));
    float fx=x-float(xi);float fy=y-float(yi);
    fx=fx*fx*(3.0-2.0*fx);fy=fy*fy*(3.0-2.0*fy);
    float a=tbV(xi,yi,s)+(tbV(xi+1,yi,s)-tbV(xi,yi,s))*fx;
    float b=tbV(xi,yi+1,s)+(tbV(xi+1,yi+1,s)-tbV(xi,yi+1,s))*fx;
    return a+(b-a)*fy;
}
float tbFall(float dd,float rs,float hardness){
    float t=clamp((1.0-dd/rs)/max(1.0-hardness,0.01),0.0,1.0);
    return t*t*(3.0-2.0*t);
}
int tbQ16(float h){
    float v=clamp(h*16.0,-32768.0,32767.0);
    int q=v<0.0?-int(floor(-v+0.5)):int(floor(v+0.5));
    return clamp(q,-32768,32767);
}
)S";
// Shared prologue: sample coordinates of invocation i inside the rect.
inline constexpr char kRect[] = R"S(
    int rw=p.rect.z-p.rect.x+1;int rh=p.rect.w-p.rect.y+1;
    if(rw<=0||rh<=0||int(i)>=rw*rh)return;
    int ii=p.rect.x+int(i)%rw;int jj=p.rect.y+int(i)/rw;
    int SW=int(p.info.y);int SH=int(p.info.z);
    uint idx=uint(jj*SW+ii);
)S";
inline constexpr char kTarget[] = R"S(
    if(i!=0u)return;
    int SW=int(p.info.y);
    float cx=p.a.x;float cz=p.a.y;float rs=p.a.z;
    float target=0.0;float wsum=0.0;
    for(int jj=p.rect.y;jj<=p.rect.w;++jj)
        for(int ii=p.rect.x;ii<=p.rect.z;++ii){
            float dx=float(ii)-cx;float dz=float(jj)-cz;
            float dd=sqrt(dx*dx+dz*dz);
            if(dd>rs)continue;
            float w=tbFall(dd,rs,p.b.x);
            target=target+float(grid[uint(jj*SW+ii)])/16.0*w;wsum=wsum+w;
        }
    tgt[0]=wsum>0.0?target/wsum:0.0;
)S";
inline constexpr char kSculpt[] = R"S(
#define SN(x,y) (float(grid[uint(clamp(y,0,SH-1)*SW+clamp(x,0,SW-1))])/16.0)
    int cur=grid[idx];
    float cx=p.a.x;float cz=p.a.y;float rs=p.a.z;float strength=p.a.w;
    float dx=float(ii)-cx;float dz=float(jj)-cz;
    float dd=sqrt(dx*dx+dz*dz);
    if(dd>rs){scratch[idx]=cur;return;}
    float f=tbFall(dd,rs,p.b.x);
    float h=float(cur)/16.0;
    float wx=float(ii)*p.e.x;float wz=float(jj)*p.e.x;
    uint op=p.info.x;uint sd=p.info.w;
    int i0=p.rect.x;int j0=p.rect.y;int i1=p.rect.z;int j1=p.rect.w;
    if(op==0u)h=h+strength*f;
    else if(op==1u)h=h-strength*f;
    else if(op==5u)h=h+(strength-h)*f;
    else if(op==3u)h=h+(tgt[0]-h)*f*clamp(strength,0.0,1.0);
    else if(op==4u){
        float s1=p.b.y;
        float n=tbNoise(wx*s1,wz*s1,sd)*0.6+tbNoise(wx*s1*3.1,wz*s1*3.1,sd+5u)*0.3+
                (1.0-abs(tbNoise(wx*s1*7.3,wz*s1*7.3,sd+9u)))*0.1;
        h=h+strength*f*n;
    }else if(op==2u){
        float s=0.0;
        for(int b=-1;b<=1;++b)for(int a=-1;a<=1;++a)s=s+SN(clamp(ii+a,i0-1,i1+1),clamp(jj+b,j0-1,j1+1));
        h=h+(s/9.0-h)*f*clamp(strength,0.0,1.0);
    }else if(op==6u){
        float talus=0.6*p.e.x;
        float o=0.0;
        for(int q=0;q<4;++q){
            int a=q==0?1:(q==1?-1:0);int b=q==2?1:(q==3?-1:0);
            float nb=SN(clamp(ii+a,i0-2,i1+2),clamp(jj+b,j0-2,j1+2));
            float dh=h-nb;
            if(dh>talus)o=o-(dh-talus)*0.25;
            float uh=nb-h;
            if(uh>talus)o=o+(uh-talus)*0.2;
        }
        o=o*(1.0+0.5*tbNoise(wx*4.0,wz*4.0,sd+17u));
        h=h+o*f*clamp(strength,0.0,1.0);
    }else if(op==7u&&p.c.z!=0u){
        int stampW=int(p.c.x);int stampH=int(p.c.y);
        float ca=p.b.z;float sa=p.b.w;
        float u=(float(ii)-cx)/rs;float v=(float(jj)-cz)/rs;
        float su=(ca*u-sa*v)*0.5+0.5;float sv=(sa*u+ca*v)*0.5+0.5;
        if(!(su<0.0||sv<0.0||su>1.0||sv>1.0)){
            float px=su*float(stampW-1);float py=sv*float(stampH-1);
            int a0=int(px);int b0=int(py);int a1=min(a0+1,stampW-1);int b1=min(b0+1,stampH-1);
            float fx=px-float(a0);float fy=py-float(b0);
            float s00=stampv[uint(b0*stampW+a0)];float s10=stampv[uint(b0*stampW+a1)];
            float s01=stampv[uint(b1*stampW+a0)];float s11=stampv[uint(b1*stampW+a1)];
            float sv2=(s00*(1.0-fx)+s10*fx)*(1.0-fy)+(s01*(1.0-fx)+s11*fx)*fy;
            h=h+strength*sv2*min(1.0,f*4.0);
        }
    }
    scratch[idx]=tbQ16(h);
#undef SN
)S";
inline constexpr char kCopy[] = "    grid[idx]=scratch[idx];\n";
inline constexpr char kSplat[] = R"S(
    float cx=p.a.x;float cz=p.a.y;float rs=p.a.z;
    float dx=float(ii)-cx;float dz=float(jj)-cz;
    float dd=sqrt(dx*dx+dz*dz);
    if(dd>rs)return;
    float t=clamp((1.0-dd/rs)/max(1.0-p.b.x,0.01),0.0,1.0);
    t=t*t*(3.0-2.0*t)*clamp(p.a.w,0.0,1.0);
    uint w=splat[idx];uint o=0u;
    for(uint l=0u;l<4u;++l){
        float v=float((w>>(8u*l))&255u)/255.0;
        float target=l==p.info.x?1.0:0.0;
        float nv=clamp((v+(target-v)*t)*255.0+0.5,0.0,255.0);
        o=o|(uint(nv)<<(8u*l));
    }
    splat[idx]=o;
)S";
inline std::string target(bool metal) {
    return spatial::gpuKernelSource(metal, {{"int", "grid"}, {"float", "tgt", false}}, kParams, kDecl, kTarget);
}
inline std::string sculpt(bool metal) {
    return spatial::gpuKernelSource(metal, {{"int", "grid"}, {"int", "scratch", false}, {"float", "stampv"}, {"float", "tgt"}}, kParams, kDecl,
                                    std::string(kRect) + kSculpt);
}
inline std::string copy(bool metal) {
    return spatial::gpuKernelSource(metal, {{"int", "scratch"}, {"int", "grid", false}}, kParams, "", std::string(kRect) + kCopy);
}
inline std::string splat(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "splat", false}}, kParams, "", std::string(kRect) + kSplat);
}
} // namespace gpu_terrain_brush_detail

// Buffer layouts: heights as one int per sample (sign-extended int16); splat as one uint per sample (RGBA8, layer 0
// in the low byte); stamp as floats; target: one float.
inline std::vector<int32_t> gpuPackHeights(const int16_t* s, size_t n) { return std::vector<int32_t>(s, s + n); }
inline std::vector<uint32_t> gpuPackSplat(const uint8_t* rgba, size_t samples) {
    std::vector<uint32_t> out(samples);
    std::memcpy(out.data(), rgba, samples * 4);   // little-endian byte order = layer 0 in the low byte on every target
    return out;
}

class GpuTerrainBrush {
    spatial::GpuKernelSet set_;
    enum K { Target, Sculpt, Copy, Splat };
    static bool rectThreads(const Rect& r, uint32_t& threads) {
        if (r.empty()) return false;
        const uint64_t n = uint64_t(r.i1 - r.i0 + 1) * uint64_t(r.j1 - r.j0 + 1);
        if (!n || n > spatial::kMaxGpuQueryEntries) return false;
        threads = uint32_t(n);
        return true;
    }
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 4); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        using namespace gpu_terrain_brush_detail;
        return set_.initialize(d, {{target(true), target(false), 2}, {sculpt(true), sculpt(false), 4}, {copy(true), copy(false), 2},
                                   {splat(true), splat(false), 1}}, "GPU terrain brush");
    }
    // One sculpt dab (applyDab twin). grid / scratch: sw*sh ints; stamp: stampW*stampH floats (any buffer of >= 16
    // bytes when the dab has no stamp); target: >= 1 float. False = nothing encoded (use the CPU reference).
    bool dab(gfx::Device& d, gfx::BufferHandle grid, gfx::BufferHandle scratch, gfx::BufferHandle stamp, gfx::BufferHandle target,
             int sw, int sh, int k, const Dab& dab, int stampW = 0, int stampH = 0) {
        if (!set_.ready(d) || !d.frameSerial() || sw <= 0 || sh <= 0 || k <= 0 || !spatial::gpuBuffersDistinct({grid, scratch, stamp, target}))
            return false;
        const HeightGrid shape{nullptr, sw, sh, k};
        const Rect r = dabRect(shape, dab.x, dab.z, dab.radius);
        uint32_t threads = 0;
        if (!rectThreads(r, threads)) return false;
        using spatial::gpu_query_detail::bufferFits;
        const size_t samples = size_t(sw) * size_t(sh);
        const bool hasStamp = dab.op == Op::Stamp && stampW >= 2 && stampH >= 2;
        if (!bufferFits(d, grid, samples * 4) || !bufferFits(d, scratch, samples * 4) || !bufferFits(d, target, 4) ||
            (hasStamp && !bufferFits(d, stamp, size_t(stampW) * size_t(stampH) * 4)))
            return false;
        GpuTerrainBrushParams p;
        p.info = {uint32_t(dab.op), uint32_t(sw), uint32_t(sh), dab.seed};
        p.rect = {r.i0, r.j0, r.i1, r.j1};
        p.a = {dab.x * float(k), dab.z * float(k), std::max(dab.radius, 0.25f) * float(k), dab.strength};
        p.b = {dab.hardness, 3.0f / std::max(dab.radius, 0.5f), std::cos(dab.angle), std::sin(dab.angle)};
        p.c = {uint32_t(std::max(stampW, 0)), uint32_t(std::max(stampH, 0)), hasStamp ? 1u : 0u, uint32_t(k)};
        p.e = {1.0f / float(k), dab.radius, 0, 0};
        if (dab.op == Op::Flatten && !set_.encode(d, Target, {grid, target}, &p, sizeof p, 1)) return false;
        return set_.encode(d, Sculpt, {grid, scratch, stamp, target}, &p, sizeof p, threads) &&
               set_.encode(d, Copy, {scratch, grid}, &p, sizeof p, threads);
    }
    // Material paint (paintSplat twin) in place on sw*sh packed RGBA8 samples.
    bool paint(gfx::Device& d, gfx::BufferHandle splat, int sw, int sh, int k, float x, float z, float radius, int layer, float strength,
               float hardness) {
        if (!set_.ready(d) || !d.frameSerial() || sw <= 0 || sh <= 0 || k <= 0) return false;
        const Rect r = splatRect(sw, sh, k, x, z, radius);
        uint32_t threads = 0;
        if (!rectThreads(r, threads)) return false;
        if (!spatial::gpu_query_detail::bufferFits(d, splat, size_t(sw) * size_t(sh) * 4)) return false;
        GpuTerrainBrushParams p;
        p.info = {uint32_t(std::clamp(layer, 0, 3)), uint32_t(sw), uint32_t(sh), 0};
        p.rect = {r.i0, r.j0, r.i1, r.j1};
        p.a = {x * float(k), z * float(k), std::max(radius, 0.25f) * float(k), strength};
        p.b = {hardness, 0, 0, 0};
        p.c = {0, 0, 0, uint32_t(k)};
        p.e = {1.0f / float(k), radius, 0, 0};
        return set_.encode(d, Splat, {splat}, &p, sizeof p, threads);
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::world::terrain_brush
