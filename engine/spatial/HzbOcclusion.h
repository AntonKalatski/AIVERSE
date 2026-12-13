#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace aiverse::spatial {

// Hierarchical-Z (HZB) occlusion, owned by SPATIUM (stage 41). One algorithm,
// three consumers: the CPU reference below, the storage-buffer GPU path in
// GpuHzbOcclusion.h, and the renderer's texture-based two-pass occlusion,
// which only supplies texture access (HZB_DEPTH) and draw partitioning.
//
// Depth is [0,1] with 1 = far (not reversed). A pyramid texel stores the
// FARTHEST depth of its footprint; a box is hidden only if its nearest
// projected depth is behind every covering texel by more than kHzbBias.
// Anything uncertain (clip crossing, NaN, too-large footprint) is visible.
//
// Conventions match the two renderer pyramids:
//  - HzbConvention::metalTiled(): level 0 is the depth reduced 4x4, every
//    level reduces 4x4, clip z in [0,w], NDC y up -> texel y down.
//  - HzbConvention::halving(): level 0 is the full-resolution depth, every
//    level reduces 2x2, GL clip (|xyz| < w), xyz*0.5+0.5.
struct HzbConvention {
    uint32_t baseShift=0,levelShift=1,refineSpan=1,maxSpan=3;
    bool zeroToOneClip=false;
    static constexpr HzbConvention metalTiled(){return {2,2,11,11,true};}
    static constexpr HzbConvention halving(){return {0,1,1,3,false};}
    bool valid()const{return baseShift<=4&&levelShift>=1&&levelShift<=4&&refineSpan<=maxSpan&&maxSpan<=64;}
};
inline constexpr float kHzbBias=0.0001f;
inline constexpr uint32_t kHzbMaxLevels=16;

struct HzbPyramid {
    uint32_t sourceWidth=0,sourceHeight=0;
    HzbConvention convention{};
    std::vector<uint32_t> width,height;
    std::vector<std::vector<float>> levels;
    uint32_t levelCount()const{return uint32_t(levels.size());}
    float at(uint32_t level,uint32_t x,uint32_t y)const{return levels[level][size_t(y)*width[level]+x];}
};
inline float hzbSanitize(float z){return std::isfinite(z)&&z>=0.f&&z<=1.f?z:1.f;}
// Builds `maxLevels` levels (fewer if the top reaches 1x1). Level sizes use
// ceil division by the block size, as the GPU builders do.
inline HzbPyramid buildHzbPyramid(std::span<const float> depth,uint32_t w,uint32_t h,
                                  HzbConvention c,uint32_t maxLevels){
    HzbPyramid p;
    if(!c.valid()||!w||!h||depth.size()!=size_t(w)*h||!maxLevels||maxLevels>kHzbMaxLevels)return p;
    p.sourceWidth=w;p.sourceHeight=h;p.convention=c;
    uint32_t sw=w,sh=h;const float* src=depth.data();bool first=true;
    for(uint32_t l=0;l<maxLevels;++l){
        const uint32_t shift=first?c.baseShift:c.levelShift,block=1u<<shift;
        const uint32_t dw=(sw+block-1)>>shift,dh=(sh+block-1)>>shift;
        std::vector<float> out(size_t(dw)*dh);
        for(uint32_t y=0;y<dh;++y)for(uint32_t x=0;x<dw;++x){
            float farthest=0;
            for(uint32_t j=0;j<block;++j)for(uint32_t i=0;i<block;++i){
                const uint32_t qx=x*block+i,qy=y*block+j;
                if(qx>=sw||qy>=sh)continue;
                const float z=src[size_t(qy)*sw+qx];
                farthest=std::max(farthest,first?hzbSanitize(z):z);
            }
            out[size_t(y)*dw+x]=farthest;
        }
        p.width.push_back(dw);p.height.push_back(dh);p.levels.push_back(std::move(out));
        src=p.levels.back().data();sw=dw;sh=dh;first=false;
        if(dw==1&&dh==1)break;
    }
    return p;
}
// m: column-major clip-from-object matrix (m[col*4+row]). CPU reference of
// the shader test; float rounding (FMA, division) may differ on hardware, so
// parity tests use exactly representable inputs.
inline bool hzbBoxHidden(const HzbPyramid& p,const std::array<float,16>& m,
                         const std::array<float,3>& low,const std::array<float,3>& high){
    const auto& c=p.convention;
    if(p.levels.empty())return false;
    for(int i=0;i<3;++i)if(!std::isfinite(low[i])||!std::isfinite(high[i])||low[i]>high[i])return false;
    float lo[2]={1,1},hi[2]={0,0},nearest=1;
    for(int k=0;k<8;++k){
        const float v[4]={(k&1)?high[0]:low[0],(k&2)?high[1]:low[1],(k&4)?high[2]:low[2],1};
        float q[4];
        for(int r=0;r<4;++r)q[r]=m[r]*v[0]+m[4+r]*v[1]+m[8+r]*v[2]+m[12+r]*v[3];
        for(float x:q)if(!std::isfinite(x))return false;
        float u,t,z;
        if(c.zeroToOneClip){
            if(q[3]<=1e-5f||q[2]<=0||q[2]>=q[3]||std::fabs(q[0])>q[3]||std::fabs(q[1])>q[3])return false;
            u=q[0]/q[3]*.5f+.5f;t=q[1]/q[3]*-.5f+.5f;z=q[2]/q[3];
        }else{
            if(q[3]<=1e-5f||std::fabs(q[0])>=q[3]||std::fabs(q[1])>=q[3]||std::fabs(q[2])>=q[3])return false;
            u=q[0]/q[3]*.5f+.5f;t=q[1]/q[3]*.5f+.5f;z=q[2]/q[3]*.5f+.5f;
        }
        lo[0]=std::min(lo[0],u);lo[1]=std::min(lo[1],t);hi[0]=std::max(hi[0],u);hi[1]=std::max(hi[1],t);
        nearest=std::min(nearest,z);
    }
    const int64_t size[2]={p.sourceWidth,p.sourceHeight};
    int64_t a[2],b[2];
    for(int i=0;i<2;++i){
        a[i]=std::max<int64_t>(int64_t(std::floor(lo[i]*float(size[i])))-1,0);
        b[i]=std::min<int64_t>(int64_t(std::ceil(hi[i]*float(size[i])))+1,size[i]-1);
        a[i]>>=c.baseShift;b[i]>>=c.baseShift;
    }
    uint32_t level=0;
    auto wide=[&](uint32_t span){return b[0]-a[0]>int64_t(span)||b[1]-a[1]>int64_t(span);};
    while(level+1<p.levelCount()&&wide(c.refineSpan)){for(int i=0;i<2;++i){a[i]>>=c.levelShift;b[i]>>=c.levelShift;}++level;}
    if(wide(c.maxSpan))return false;
    for(int64_t y=a[1];y<=b[1];++y)for(int64_t x=a[0];x<=b[0];++x){
        if(uint64_t(x)>=p.width[level]||uint64_t(y)>=p.height[level])return false;
        if(!(nearest>p.at(level,uint32_t(x),uint32_t(y))+kHzbBias))return false;
    }
    return true;
}

// Shader sources. The caller defines HZB_DEPTH(level,p) (p: ivec2 in GLSL,
// uint2 in MSL) and, in MSL, HZB_PARAMS (extra trailing parameters, e.g.
// ",Pyramid pyramid") before including the returned text.
//   GLSL: bool hzbHidden(mat4 m,vec3 low,vec3 high,ivec2 size,uint levels)
//   MSL:  static bool hzbHidden(float4x4 m,float3 low,float3 high,uint2 size,uint levels HZB_PARAMS)
// size is the full-resolution source extent.
inline std::string hzbHiddenGlsl(HzbConvention c){
    const auto n=[](uint32_t v){return std::to_string(v);};
    std::string s=R"GLSL(
bool hzbHidden(mat4 m,vec3 low,vec3 high,ivec2 size,uint levels){
    if(any(isnan(low))||any(isinf(low))||any(isnan(high))||any(isinf(high))||!all(lessThanEqual(low,high)))return false;
    vec2 lo=vec2(1),hi=vec2(0);
    float nearest=1.0;
    for(int k=0;k<8;++k){
        vec4 q=m*vec4((k&1)!=0?high.x:low.x,(k&2)!=0?high.y:low.y,(k&4)!=0?high.z:low.z,1);
        if(any(isnan(q))||any(isinf(q))||q.w<=1e-5)return false;
)GLSL";
    if(c.zeroToOneClip)s+=R"GLSL(        if(q.z<=0.0||q.z>=q.w||any(greaterThan(abs(q.xy),vec2(q.w))))return false;
        vec3 uvz=vec3(q.xy/q.w*vec2(0.5,-0.5)+0.5,q.z/q.w);
)GLSL";
    else s+=R"GLSL(        if(any(greaterThanEqual(abs(q.xyz),vec3(q.w))))return false;
        vec3 uvz=q.xyz/q.w*0.5+0.5;
)GLSL";
    s+=R"GLSL(        lo=min(lo,uvz.xy); hi=max(hi,uvz.xy); nearest=min(nearest,uvz.z);
    }
    ivec2 a=max(ivec2(floor(lo*vec2(size)))-1,ivec2(0));
    ivec2 b=min(ivec2(ceil(hi*vec2(size)))+1,size-1);
    a>>=)GLSL"+n(c.baseShift)+"; b>>="+n(c.baseShift)+R"GLSL(;
    uint level=0u;
    while(level+1u<levels&&any(greaterThan(b-a,ivec2()GLSL"+n(c.refineSpan)+R"GLSL()))){a>>=)GLSL"+n(c.levelShift)+";b>>="+n(c.levelShift)+R"GLSL(;++level;}
    if(any(greaterThan(b-a,ivec2()GLSL"+n(c.maxSpan)+R"GLSL())))return false;
    for(int y=a.y;y<=b.y;++y)for(int x=a.x;x<=b.x;++x)
        if(!(nearest>HZB_DEPTH(level,ivec2(x,y))+0.0001))return false;
    return true;
}
)GLSL";
    return s;
}
inline std::string hzbHiddenMsl(HzbConvention c){
    const auto n=[](uint32_t v){return std::to_string(v);};
    std::string s=R"MSL(
static bool hzbHidden(float4x4 m,float3 low,float3 high,uint2 size,uint levels HZB_PARAMS){
    float2 lo=1, hi=0;
    float nearest=1;
    if (!all(isfinite(low)) || !all(isfinite(high)) || any(low>high)) return false;
    for(uint i=0;i<8;++i) {
        float3 p=float3((i&1)?high.x:low.x,(i&2)?high.y:low.y,(i&4)?high.z:low.z);
        float4 q=m*float4(p,1);
        // Never infer coverage across a clip plane or a projection singularity.
)MSL";
    if(c.zeroToOneClip)s+=R"MSL(        if(!all(isfinite(q))||q.w<=1e-5f||q.z<=0||q.z>=q.w||any(abs(q.xy)>q.w))return false;
        float2 uv=q.xy/q.w*float2(.5f,-.5f)+.5f;
        float z=q.z/q.w;
)MSL";
    else s+=R"MSL(        if(!all(isfinite(q))||q.w<=1e-5f||any(abs(q.xyz)>=q.w))return false;
        float2 uv=q.xy/q.w*.5f+.5f;
        float z=q.z/q.w*.5f+.5f;
)MSL";
    s+=R"MSL(        lo=min(lo,uv);hi=max(hi,uv);nearest=min(nearest,z);
    }
    // Expand by a full pixel. Ceil-sized mip levels use integer shifts,
    // not normalized UV remapping, including at the odd right/bottom edge.
    uint2 a=uint2(max(floor(lo*float2(size))-1.f,0.f));
    uint2 b=min(uint2(ceil(hi*float2(size))+1.f),size-1);
    a>>=)MSL"+n(c.baseShift)+"; b>>="+n(c.baseShift)+R"MSL(;
    uint level=0;
    // Prefer a tighter footprint for small objects at depth discontinuities.
    // Coarse reduction can otherwise pull a clear cell across an occluder.
    while(level+1<levels && any(b-a>)MSL"+n(c.refineSpan)+R"MSL(u)) { a>>=)MSL"+n(c.levelShift)+"; b>>="+n(c.levelShift)+R"MSL(; ++level; }
    if(any(b-a>)MSL"+n(c.maxSpan)+R"MSL(u))return false;
    for(uint y=a.y;y<=b.y;++y)for(uint x=a.x;x<=b.x;++x) {
        float farthest=HZB_DEPTH(level,uint2(x,y));
        if(!(nearest>farthest+0.0001f))return false;
    }
    return true;
}
)MSL";
    return s;
}
// Texture reduction kernels used by the renderer pyramid (farthest depth).
// MSL: READ_DEPTH selects the depth2d source with sanitising; block = 1<<shift.
inline std::string hzbReduceTextureMsl(uint32_t shift){
    const std::string block=std::to_string(1u<<shift);
    return AIVERSE_MSL_SOURCE(R"MSL(
#include <metal_stdlib>
using namespace metal;
kernel void cs_main(texture2d<float,access::write> dst [[texture(0)]],
#if defined(READ_DEPTH)
                    depth2d<float,access::read> src [[texture(4)]],
#else
                    texture2d<float,access::read> src [[texture(4)]],
#endif
                    uint2 p [[thread_position_in_grid]]) {
    if(any(p>=uint2(dst.get_width(),dst.get_height()))) return;
    uint2 size(src.get_width(),src.get_height());
    float farthest=0;
    for(uint y=0;y<)MSL")+block+";++y)for(uint x=0;x<"+block+R"MSL(;++x){
        uint2 q=p*)MSL"+block+R"MSL(+uint2(x,y);
        if(any(q>=size))continue;
#if defined(READ_DEPTH)
        float z=src.read(q);
        if(!isfinite(z)||z<0||z>1)z=1;
#else
        float z=src.read(q).r;
#endif
        farthest=max(farthest,z);
    }
    dst.write(float4(farthest),p);
}
)MSL";
}
// GLSL (Vulkan TextureResources layout): flags.y==0 is the base level.
inline std::string hzbReduceTextureGlsl(HzbConvention c){
    return R"GLSL(
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,r32f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D src;
layout(std140,binding=16) uniform Params { uvec4 flags; };
void main(){
    ivec2 p=ivec2(gl_GlobalInvocationID.xy);
    if(any(greaterThanEqual(p,imageSize(dst)))) return;
    ivec2 size=textureSize(src,0);
    int scale=flags.y==0u?)GLSL"+std::to_string(1u<<c.baseShift)+":"+std::to_string(1u<<c.levelShift)+R"GLSL(;
    float farthest=0.0;
    for(int y=0;y<scale;++y) for(int x=0;x<scale;++x){
        ivec2 q=p*scale+ivec2(x,y);
        if(any(greaterThanEqual(q,size)))continue;
        float z=texelFetch(src,q,0).r;
        farthest=max(farthest,(z>=0.0&&z<=1.0)?z:1.0);
    }
    imageStore(dst,p,vec4(farthest));
}
)GLSL";
}

} // namespace aiverse::spatial
