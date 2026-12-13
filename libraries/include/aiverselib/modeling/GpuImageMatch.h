// Modeling library: GPU twins of the model-from-a-picture kernels (ImageMatch.h), one body each for Vulkan / GLES 3.1 /
// Metal.
//  - raster (catalog modeling.view_raster, Tolerance): one thread per pixel loops over the screen triangles with the
//    same bounds test, edge functions and depth rule as rasterizeView (nearest z, ties keep the lower index). Edge
//    functions may round differently under fused multiply-add, so pixels exactly on a shared edge can pick the
//    neighbouring triangle: check <= 0.5% differing triangle ids (all on coverage edges) and depth error <= 1e-5.
//  - classify + compare (catalog modeling.silhouette_match, BitExact): integer colour distance per picture pixel, then
//    per model pixel the class (both / model only / picture only) with atomic class counts and per-row / per-column
//    extents. Results equal classifySilhouettePixel / compareMasks bit for bit.
// Fixture: tests/render/compute_gpu_modeling_image_fixture.h.
#pragma once
#include "ImageMatch.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>
#include <vector>

namespace aiverse::modeling {

struct alignas(16) GpuImageMatchParams {
    std::array<uint32_t, 4> info{};    // raster: width, height, triangles; classify: count, alpha mode, background, threshold^2;
                                       // compare: width, height, picture width, 0
    std::array<uint32_t, 4> extra{};   // classify: alpha threshold
};

namespace gpu_image_match_detail {
inline constexpr char kRaster[] = R"S(
    uint w=p.info.x;uint h=p.info.y;uint n=p.info.z;
    if(i>=w*h)return;
    float px=float(i%w)+0.5;float py=float(i/w)+0.5;
    float best=0.0;uint bestT=0xffffffffu;
    for(uint t=0u;t<n;++t){
        vec4 bb=tris[t*4u+3u];
        if(px<bb.x||px>bb.z||py<bb.y||py>bb.w)continue;
        vec4 a=tris[t*4u];vec4 b=tris[t*4u+1u];vec4 c=tris[t*4u+2u];
        float e0=(b.x-a.x)*(py-a.y)-(b.y-a.y)*(px-a.x);
        float e1=(c.x-b.x)*(py-b.y)-(c.y-b.y)*(px-b.x);
        float e2=(a.x-c.x)*(py-c.y)-(a.y-c.y)*(px-c.x);
        float area=e0+e1+e2;
        if(area>0.0){if(e0<0.0||e1<0.0||e2<0.0)continue;}
        else if(area<0.0){if(e0>0.0||e1>0.0||e2>0.0)continue;}
        else continue;
        float z=(e1*a.z+e2*b.z+e0*c.z)/area;
        if(z<0.0||z>1.0)continue;
        if(bestT==0xffffffffu||z<best){best=z;bestT=t;}
    }
    depth[i]=bestT==0xffffffffu?0x7f800000u:floatBitsToUint(best);
    ids[i]=bestT;
)S";
inline constexpr char kClassify[] = R"S(
    if(i>=p.info.x)return;
    uint c=rgba[i];
    uint a=c>>24;
    uint r=0u;
    if(a>=p.extra.x){
        if(p.info.y!=0u){r=1u;}
        else{
            uint bg=p.info.z;
            int dr=int(c&255u)-int(bg&255u);
            int dg=int((c>>8)&255u)-int((bg>>8)&255u);
            int db=int((c>>16)&255u)-int((bg>>16)&255u);
            r=uint(dr*dr+dg*dg+db*db)>p.info.w?1u:0u;
        }
    }
    mask[i]=r;
)S";
inline constexpr char kCompare[] = R"S(
    uint w=p.info.x;uint h=p.info.y;
    if(i>=w*h)return;
    uint x=i%w;uint y=i/w;
    bool m=modelMask[i]!=0u;
    uint rx=mapX[x];uint ry=mapY[y];
    bool r=false;
    if(rx!=0xffffffffu&&ry!=0xffffffffu){r=pictureMask[ry*p.info.z+rx]!=0u;}
    uint cls=m&&r?1u:(m?2u:(r?3u:0u));
    classes[i]=cls;
    ATOMIC_ADD(counts,cls,1u);
    uint ux=x+1u;uint uy=y+1u;
    if(m){ATOMIC_MIN(rows,y*4u,ux);ATOMIC_MAX(rows,y*4u+1u,ux);ATOMIC_MIN(cols,x*4u,uy);ATOMIC_MAX(cols,x*4u+1u,uy);}
    if(r){ATOMIC_MIN(rows,y*4u+2u,ux);ATOMIC_MAX(rows,y*4u+3u,ux);ATOMIC_MIN(cols,x*4u+2u,uy);ATOMIC_MAX(cols,x*4u+3u,uy);}
)S";
inline constexpr char kParams[] = "uvec4 info; uvec4 extra;";
inline std::string raster(bool metal) {
    return spatial::gpuKernelSource(metal, {{"vec4", "tris"}, {"uint", "depth", false}, {"uint", "ids", false}}, kParams, "", kRaster);
}
inline std::string classify(bool metal) {
    return spatial::gpuKernelSource(metal, {{"uint", "rgba"}, {"uint", "mask", false}}, kParams, "", kClassify);
}
inline std::string compare(bool metal) {
    return spatial::gpuKernelSource(metal,
                                    {{"uint", "modelMask"}, {"uint", "pictureMask"}, {"uint", "mapX"}, {"uint", "mapY"}, {"uint", "classes", false},
                                     {"uint", "counts", false, true}, {"uint", "rows", false, true}, {"uint", "cols", false, true}},
                                    kParams, "", kCompare);
}
} // namespace gpu_image_match_detail

// Buffer layouts: triangles as 4 vec4 each (ScreenTriangle); depth (float bits, +inf = empty) and ids (0xffffffff =
// empty) one uint per pixel; RGBA8 packed one uint per picture pixel; masks one uint per pixel; rows / cols 4 uint each,
// initialised to {0xffffffff, 0, 0xffffffff, 0}; counts 4 uint initialised to 0.
inline std::vector<std::array<float, 4>> gpuImagePackTriangles(const std::vector<ScreenTriangle>& t) {
    std::vector<std::array<float, 4>> out(t.size() * 4);
    for (size_t i = 0; i < t.size(); ++i)
        for (size_t k = 0; k < 4; ++k) out[i * 4 + k] = t[i][k];
    return out;
}
inline std::vector<uint32_t> gpuImageExtentsInit(size_t lines) {
    std::vector<uint32_t> out(lines * 4, 0);
    for (size_t i = 0; i < lines; ++i) out[i * 4] = out[i * 4 + 2] = 0xffffffffu;
    return out;
}

class GpuImageMatch {
    spatial::GpuKernelSet set_;
    enum K { Raster, Classify, Compare };
public:
    static bool supported(const gfx::Device& d) { return spatial::gpuKernelSupported(d, 8); }
    bool initialize(gfx::Device& d) {
        if (!supported(d)) return false;
        namespace k = gpu_image_match_detail;
        return set_.initialize(d, {{k::raster(true), k::raster(false), 3}, {k::classify(true), k::classify(false), 2}, {k::compare(true), k::compare(false), 8}},
                               "GPU modeling image match");
    }
    bool raster(gfx::Device& d, gfx::BufferHandle tris, gfx::BufferHandle depth, gfx::BufferHandle ids, uint32_t triangles, uint32_t width,
                uint32_t height) {
        const uint64_t pixels = uint64_t(width) * height;
        if (!set_.ready(d) || !d.frameSerial() || !triangles || !pixels || pixels > spatial::kMaxGpuQueryEntries ||
            !spatial::gpuBuffersDistinct({tris, depth, ids}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, tris, size_t(triangles) * 64) || !bufferFits(d, depth, size_t(pixels) * 4) || !bufferFits(d, ids, size_t(pixels) * 4))
            return false;
        GpuImageMatchParams p;
        p.info = {width, height, triangles, 0};
        return set_.encode(d, Raster, {tris, depth, ids}, &p, sizeof p, uint32_t(pixels));
    }
    bool classify(gfx::Device& d, gfx::BufferHandle rgba, gfx::BufferHandle mask, uint32_t count, const ClassifyParams& c) {
        if (!set_.ready(d) || !d.frameSerial() || !count || count > spatial::kMaxGpuQueryEntries || !spatial::gpuBuffersDistinct({rgba, mask}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, rgba, size_t(count) * 4) || !bufferFits(d, mask, size_t(count) * 4)) return false;
        GpuImageMatchParams p;
        p.info = {count, c.alphaMode, c.background, c.threshold2};
        p.extra = {c.alphaThreshold, 0, 0, 0};
        return set_.encode(d, Classify, {rgba, mask}, &p, sizeof p, count);
    }
    bool compare(gfx::Device& d, gfx::BufferHandle modelMask, gfx::BufferHandle pictureMask, gfx::BufferHandle mapX, gfx::BufferHandle mapY,
                 gfx::BufferHandle classes, gfx::BufferHandle counts, gfx::BufferHandle rows, gfx::BufferHandle cols, uint32_t width,
                 uint32_t height, uint32_t pictureWidth, uint32_t pictureHeight) {
        const uint64_t pixels = uint64_t(width) * height;
        if (!set_.ready(d) || !d.frameSerial() || !pixels || pixels > spatial::kMaxGpuQueryEntries || !pictureWidth || !pictureHeight ||
            !spatial::gpuBuffersDistinct({modelMask, pictureMask, mapX, mapY, classes, counts, rows, cols}))
            return false;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d, modelMask, size_t(pixels) * 4) || !bufferFits(d, pictureMask, size_t(pictureWidth) * pictureHeight * 4) ||
            !bufferFits(d, mapX, size_t(width) * 4) || !bufferFits(d, mapY, size_t(height) * 4) || !bufferFits(d, classes, size_t(pixels) * 4) ||
            !bufferFits(d, counts, 16) || !bufferFits(d, rows, size_t(height) * 16) || !bufferFits(d, cols, size_t(width) * 16))
            return false;
        GpuImageMatchParams p;
        p.info = {width, height, pictureWidth, 0};
        return set_.encode(d, Compare, {modelMask, pictureMask, mapX, mapY, classes, counts, rows, cols}, &p, sizeof p, uint32_t(pixels));
    }
    void shutdown(gfx::Device& d) { set_.shutdown(d); }
};

} // namespace aiverse::modeling
