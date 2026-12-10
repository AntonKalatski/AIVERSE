#include "MacroGpuScreen.h"
#include "MacroScreenResolveShaders.h"
#include "MacroTileCaptureShaders.h"
#include "MacroTileCompositionShaders.h"
#include "MacroTileFeatherShaders.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

namespace aiverse::render::macro {
namespace {

#if !defined(__EMSCRIPTEN__)
constexpr const char* kMetalScreen=R"MSL(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define mat4 float4x4
bool finite4(vec4 x){return all(isfinite(x));}
struct Surface {
    vec4 positionDepth, normalHeight, tangentSign, mappedNormalDetail, dxU, dyV;
};
struct Point {
    vec4 positionDepth, normalDetail, halfAxisX, halfAxisY, uvBaseDepth;
};
struct Params {
    mat4 worldToClip;
    uint width,height,columns,stridePixels;
    uint samplesPerAxis,detail,firstSample,count;
    uint zeroToOne,rows,reserved0,reserved1;
};
Point invalidPoint() {
    Point o;
    o.positionDepth=vec4(0.0f);o.normalDetail=vec4(0.0f);
    o.halfAxisX=vec4(0.0f);o.halfAxisY=vec4(0.0f);o.uvBaseDepth=vec4(0.0f);
    return o;
}
bool unitVector(vec3 n) {return abs(dot(n,n)-1.0f)<0.001f;}
Point evaluatePoint(Surface s,Params p,uint id) {
    Point o=invalidPoint();
    if(!finite4(s.positionDepth)||!finite4(s.normalHeight)||
       !finite4(s.tangentSign)||!finite4(s.mappedNormalDetail)||
       !finite4(s.dxU)||!finite4(s.dyV))return o;
    float cap=s.mappedNormalDetail.w;
    if((cap!=1.0f&&cap!=2.0f&&cap!=3.0f)||
       s.positionDepth.w<0.0f||s.positionDepth.w>1.0f||
       abs(s.normalHeight.w)>10.0f||abs(s.tangentSign.w)!=1.0f)return o;
    vec3 n=s.normalHeight.xyz,t=s.tangentSign.xyz,m=s.mappedNormalDetail.xyz;
    if(!unitVector(n)||!unitVector(t)||!unitVector(m)||m.z<0.0f||
       abs(dot(n,t))>0.001f)return o;
    vec3 bitangent=cross(n,t)*s.tangentSign.w;
    if(!unitVector(bitangent)||abs(dot(n,bitangent))>0.001f||abs(dot(t,bitangent))>0.001f)return o;
    vec3 pos=s.positionDepth.xyz+n*s.normalHeight.w;
    vec4 clip=p.worldToClip*vec4(pos,1.0f);
    if(!finite4(clip)||clip.w<=0.0f||abs(clip.x)>clip.w||abs(clip.y)>clip.w)return o;
    float depth=clip.z/clip.w;
    if(depth>1.0f||depth<(p.zeroToOne!=0u?0.0f:-1.0f))return o;
    if(p.zeroToOne==0u)depth=depth*0.5f+0.5f;
    uint sampleId=p.firstSample+id;
    uint x=sampleId%p.columns,y=sampleId/p.columns;
    float hx=0.5f/float(p.samplesPerAxis),hy=hx;
    if(p.stridePixels>1u){
        hx=float(min(p.stridePixels,p.width-x*p.stridePixels))*0.5f;
        hy=float(min(p.stridePixels,p.height-y*p.stridePixels))*0.5f;
    }
    o.positionDepth=vec4(pos,depth);
    o.normalDetail=vec4(normalize(t*m.x+bitangent*m.y+n*m.z),min(float(p.detail),cap));
    o.halfAxisX=vec4(s.dxU.xyz*hx,0.0f);
    o.halfAxisY=vec4(s.dyV.xyz*hy,0.0f);
    o.uvBaseDepth=vec4(s.dxU.w,s.dyV.w,s.positionDepth.w,0.0f);
    if(!finite4(o.positionDepth)||!finite4(o.normalDetail)||
       !finite4(o.halfAxisX)||!finite4(o.halfAxisY))return invalidPoint();
    return o;
}
kernel void cs_main(device const Surface* surfaces [[buffer(0)]],
                    device Point* points [[buffer(1)]],
                    constant Params& params [[buffer(8)]],
                    uint id [[thread_position_in_grid]]) {
    if(id>=params.count)return;
    points[id]=evaluatePoint(surfaces[id],params,id);
}
)MSL";
constexpr const char* kVulkanScreen=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
bool finite4(vec4 x){return !any(isnan(x))&&!any(isinf(x));}
struct Surface {
    vec4 positionDepth, normalHeight, tangentSign, mappedNormalDetail, dxU, dyV;
};
struct Point {
    vec4 positionDepth, normalDetail, halfAxisX, halfAxisY, uvBaseDepth;
};
struct Params {
    mat4 worldToClip;
    uint width,height,columns,stridePixels;
    uint samplesPerAxis,detail,firstSample,count;
    uint zeroToOne,rows,reserved0,reserved1;
};
Point invalidPoint() {
    Point o;
    o.positionDepth=vec4(0.0f);o.normalDetail=vec4(0.0f);
    o.halfAxisX=vec4(0.0f);o.halfAxisY=vec4(0.0f);o.uvBaseDepth=vec4(0.0f);
    return o;
}
bool unitVector(vec3 n) {return abs(dot(n,n)-1.0f)<0.001f;}
Point evaluatePoint(Surface s,Params p,uint id) {
    Point o=invalidPoint();
    if(!finite4(s.positionDepth)||!finite4(s.normalHeight)||
       !finite4(s.tangentSign)||!finite4(s.mappedNormalDetail)||
       !finite4(s.dxU)||!finite4(s.dyV))return o;
    float cap=s.mappedNormalDetail.w;
    if((cap!=1.0f&&cap!=2.0f&&cap!=3.0f)||
       s.positionDepth.w<0.0f||s.positionDepth.w>1.0f||
       abs(s.normalHeight.w)>10.0f||abs(s.tangentSign.w)!=1.0f)return o;
    vec3 n=s.normalHeight.xyz,t=s.tangentSign.xyz,m=s.mappedNormalDetail.xyz;
    if(!unitVector(n)||!unitVector(t)||!unitVector(m)||m.z<0.0f||
       abs(dot(n,t))>0.001f)return o;
    vec3 bitangent=cross(n,t)*s.tangentSign.w;
    if(!unitVector(bitangent)||abs(dot(n,bitangent))>0.001f||abs(dot(t,bitangent))>0.001f)return o;
    vec3 pos=s.positionDepth.xyz+n*s.normalHeight.w;
    vec4 clip=p.worldToClip*vec4(pos,1.0f);
    if(!finite4(clip)||clip.w<=0.0f||abs(clip.x)>clip.w||abs(clip.y)>clip.w)return o;
    float depth=clip.z/clip.w;
    if(depth>1.0f||depth<(p.zeroToOne!=0u?0.0f:-1.0f))return o;
    if(p.zeroToOne==0u)depth=depth*0.5f+0.5f;
    uint sampleId=p.firstSample+id;
    uint x=sampleId%p.columns,y=sampleId/p.columns;
    float hx=0.5f/float(p.samplesPerAxis),hy=hx;
    if(p.stridePixels>1u){
        hx=float(min(p.stridePixels,p.width-x*p.stridePixels))*0.5f;
        hy=float(min(p.stridePixels,p.height-y*p.stridePixels))*0.5f;
    }
    o.positionDepth=vec4(pos,depth);
    o.normalDetail=vec4(normalize(t*m.x+bitangent*m.y+n*m.z),min(float(p.detail),cap));
    o.halfAxisX=vec4(s.dxU.xyz*hx,0.0f);
    o.halfAxisY=vec4(s.dyV.xyz*hy,0.0f);
    o.uvBaseDepth=vec4(s.dxU.w,s.dyV.w,s.positionDepth.w,0.0f);
    if(!finite4(o.positionDepth)||!finite4(o.normalDetail)||
       !finite4(o.halfAxisX)||!finite4(o.halfAxisY))return invalidPoint();
    return o;
}
layout(std430,set=0,binding=0) readonly buffer SurfaceRecords {Surface data[];} surfaces;
layout(std430,set=0,binding=1) writeonly buffer PointRecords {Point data[];} points;
layout(push_constant) uniform ParameterBlock {Params p;} args;
void main(){
    uint id=gl_GlobalInvocationID.x;
    if(id>=args.p.count)return;
    points.data[id]=evaluatePoint(surfaces.data[id],args.p,id);
}
)GLSL";
#endif

float3 xyz(const float* v){return {v[0],v[1],v[2]};}
void row(float* dst,float3 v,float w){dst[0]=v.x;dst[1]=v.y;dst[2]=v.z;dst[3]=w;}
bool finite(float3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool unit(float3 v){return finite(v)&&std::abs(dot(v,v)-1)<1e-3f;}
bool finiteMatrix(const float* m){
    for(unsigned i=0;i<16;++i)if(!std::isfinite(m[i]))return false;
    return true;
}
bool validFrame(float3 n,float3 t,float3 b){
    return unit(n)&&unit(t)&&unit(b)&&std::abs(dot(n,t))<=1e-3f&&
           std::abs(dot(n,b))<=1e-3f&&std::abs(dot(t,b))<=1e-3f;
}
bool validSite(const VisibleSurfaceSample& s,float3 normal,float height){
    return finite(s.position)&&finite(s.dPositionDx)&&finite(s.dPositionDy)&&
           std::isfinite(s.uv.x)&&std::isfinite(s.uv.y)&&
           std::isfinite(s.depth01)&&s.depth01>=0&&s.depth01<=1&&
           std::isfinite(height)&&std::abs(height)<=10.f&&normal.z>=0&&unit(normal)&&
           validFrame(s.normal,s.tangent,s.bitangent);
}
bool validTier(uint32_t t){return t>=1&&t<=3;}
bool decodeGrid(const GpuScreenParams& p,ScreenGrid& g){
    if(!validTier(p.detail)||p.zeroToOne>1||p.reserved0||p.reserved1||
       !p.count||p.count>maxGpuScreenBatchSamples||!finiteMatrix(p.worldToClip))return false;
    g.width=p.width;g.height=p.height;g.columns=p.columns;g.rows=p.rows;
    g.stridePixels=p.stridePixels;g.samplesPerAxis=p.samplesPerAxis;
    g.detail=static_cast<DetailLevel>(p.detail);g.clipDepthZeroToOne=p.zeroToOne!=0;
    g.sampleCount=uint64_t(g.columns)*g.rows;
    ScreenLocation first,last;
    return screenLocation(g,p.firstSample,first)&&
        screenLocation(g,uint64_t(p.firstSample)+p.count-1,last);
}

} // namespace

bool packGpuScreenSurface(const VisibleSurfaceSample& s,float3 normal,float height,
                          DetailLevel cap,GpuScreenSurface& out){
    if(!validTier(uint32_t(cap))||!validSite(s,normal,height))return false;
    const float sign=dot(cross(s.normal,s.tangent),s.bitangent)<0?-1.f:1.f;
    GpuScreenSurface next;
    row(next.positionDepth,s.position,float(s.depth01));
    row(next.normalHeight,s.normal,height);
    row(next.tangentSign,s.tangent,sign);
    row(next.mappedNormalDetail,normal,float(uint32_t(cap)));
    row(next.dxU,s.dPositionDx,s.uv.x);row(next.dyV,s.dPositionDy,s.uv.y);
    out=next;return true;
}
bool makeGpuScreenParams(const ScreenGrid& g,const mat4& matrix,
                         uint64_t first,uint32_t count,GpuScreenParams& out){
    if(!count||count>maxGpuScreenBatchSamples||first>std::numeric_limits<uint32_t>::max()||
       uint64_t(count)-1>std::numeric_limits<uint32_t>::max()-first||
       !finiteMatrix(matrix.m))return false;
    ScreenLocation a,b;
    if(!screenLocation(g,first,a)||!screenLocation(g,first+count-1,b))return false;
    GpuScreenParams p;
    std::copy_n(matrix.m,16,p.worldToClip);
    p.width=g.width;p.height=g.height;p.columns=g.columns;p.rows=g.rows;
    p.stridePixels=g.stridePixels;p.samplesPerAxis=g.samplesPerAxis;p.detail=uint32_t(g.detail);
    p.firstSample=uint32_t(first);p.count=count;p.zeroToOne=g.clipDepthZeroToOne?1:0;
    out=p;return true;
}
bool evaluateGpuScreenPoint(const GpuScreenParams& p,uint32_t i,const GpuScreenSurface& in,
                            GpuScreenPoint& out){
    ScreenGrid g;
    if(i>=p.count||!decodeGrid(p,g))return false;
    ScreenLocation location;
    if(!screenLocation(g,uint64_t(p.firstSample)+i,location))return false;
    GpuScreenPoint next;
    const float cap=in.mappedNormalDetail[3],sign=in.tangentSign[3];
    if((cap!=1&&cap!=2&&cap!=3)||(sign!=1&&sign!=-1)){out=next;return true;}
    VisibleSurfaceSample s;
    s.position=xyz(in.positionDepth);s.depth01=in.positionDepth[3];
    s.normal=xyz(in.normalHeight);s.tangent=xyz(in.tangentSign);
    s.bitangent=cross(s.normal,s.tangent)*sign;
    s.dPositionDx=xyz(in.dxU);s.dPositionDy=xyz(in.dyV);
    s.uv={in.dxU[3],in.dyV[3]};
    ScreenPoint point;
    if(!makeScreenPoint(g,location,s,xyz(in.mappedNormalDetail),in.normalHeight[3],point)){
        out=next;return true;
    }
    mat4 matrix;std::copy_n(p.worldToClip,16,matrix.m);
    const auto clip=matrix*float4{point.position.x,point.position.y,point.position.z,1};
    if(!finite({clip.x,clip.y,clip.z})||!std::isfinite(clip.w)||clip.w<=0||
       std::abs(clip.x)>clip.w||std::abs(clip.y)>clip.w){out=next;return true;}
    float depth=clip.z/clip.w;
    if(!std::isfinite(depth)||depth>1||depth<(p.zeroToOne?0.f:-1.f)){out=next;return true;}
    if(!p.zeroToOne)depth=depth*.5f+.5f;
    row(next.positionDepth,point.position,depth);
    row(next.normalDetail,point.normal,std::min(float(p.detail),cap));
    row(next.halfAxisX,point.halfAxisX,0);row(next.halfAxisY,point.halfAxisY,0);
    next.uvBaseDepth[0]=point.uv.x;next.uvBaseDepth[1]=point.uv.y;next.uvBaseDepth[2]=float(s.depth01);
    out=next;return true;
}

bool makeGpuScreenResolveParams(const ScreenGrid& grid,uint64_t firstPixel,
        uint32_t count,GpuScreenResolveParams& out){
    if(!count||firstPixel>std::numeric_limits<uint32_t>::max()||
       uint64_t(count)-1>std::numeric_limits<uint32_t>::max()-firstPixel)return false;
    uint64_t a=0,b=0;
    if(!screenPixelSampleId(grid,firstPixel,0,a))return false;
    const uint32_t rate=grid.samplesPerAxis*grid.samplesPerAxis;
    if(!validPixelResolveCount(rate)||count>maxGpuScreenBatchSamples/rate||
       !screenPixelSampleId(grid,firstPixel+count-1,rate-1,b))return false;
    GpuScreenResolveParams p;
    p.pixelCount=count;p.samplesPerPixel=rate;p.firstPixel=uint32_t(firstPixel);p.viewportWidth=grid.width;
    p.viewportHeight=grid.height;
    out=p;return true;
}

bool makeGpuScreenTileResolveParams(const ScreenGrid& grid,const ScreenTile& tile,
        GpuScreenResolveParams& out){
    if(!validScreenTile(grid,tile)||!tile.pixelCount()||tile.sampleCount()>maxGpuScreenBatchSamples)
        return false;
    uint64_t first=0,last=0;
    if(!screenTilePixelId(grid,tile,0,first)||
       !screenTileSampleId(grid,tile,uint32_t(tile.pixelCount()-1),
                           tile.samplesPerAxis*tile.samplesPerAxis-1,last)||
       last>std::numeric_limits<uint32_t>::max())return false;
    GpuScreenResolveParams p;
    p.pixelCount=uint32_t(tile.pixelCount());p.samplesPerPixel=tile.samplesPerAxis*tile.samplesPerAxis;
    p.firstPixel=uint32_t(first);p.viewportWidth=grid.width;p.viewportHeight=grid.height;
    p.rowPixels=tile.width;
    out=p;return true;
}

GpuScreenEvaluator::~GpuScreenEvaluator(){assert(!pipeline_.valid()&&!resolvePipeline_.valid()&&!capturePipeline_.valid()&&!compositePipeline_.valid()&&!featherPipeline_.valid());}
bool GpuScreenEvaluator::init(gfx::Device& dev,RenderDeviceLifetime::Lease lease){
#if defined(__EMSCRIPTEN__)
    (void)dev;(void)lease;
    return false; // No Metal/Vulkan compute backend in WebGL.
#else
    if(!lease.validFor(dev)||!dev.supportsCompute()||!dev.gpuHealthy())return false;
    if((pipeline_.valid()||resolvePipeline_.valid()||capturePipeline_.valid()||compositePipeline_.valid()||featherPipeline_.valid())&&
       (!lease_.validFor(dev)||lease_.generation()!=lease.generation()))return false;
    if(pipeline_.valid())return true;
    const auto backend=dev.info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    const bool vk=backend==gfx::Backend::Vulkan;
    const auto pipeline=dev.createCompute({vk?nullptr:kMetalScreen,vk?kVulkanScreen:nullptr,
        "MACRO meshless screen point evaluation",gfx::VulkanComputeLayout::BufferPushConstants});
    if(!pipeline.valid())return false;
    pipeline_=pipeline;lease_=std::move(lease);return true;
#endif
}
bool GpuScreenEvaluator::initResolve(gfx::Device& dev,RenderDeviceLifetime::Lease lease){
#if defined(__EMSCRIPTEN__)
    (void)dev;(void)lease;
    return false; // No Metal/Vulkan compute backend in WebGL.
#else
    if(!lease.validFor(dev)||!dev.supportsCompute()||!dev.gpuHealthy())return false;
    if((pipeline_.valid()||resolvePipeline_.valid()||capturePipeline_.valid()||compositePipeline_.valid()||featherPipeline_.valid())&&
       (!lease_.validFor(dev)||lease_.generation()!=lease.generation()))return false;
    if(resolvePipeline_.valid())return true;
    const auto backend=dev.info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    const bool vk=backend==gfx::Backend::Vulkan;
    const auto pipeline=dev.createCompute({vk?nullptr:kScreenResolveMetal,vk?kScreenResolveVulkan:nullptr,
        "MACRO exact screen coverage resolve",gfx::VulkanComputeLayout::BufferPushConstants});
    if(!pipeline.valid())return false;
    resolvePipeline_=pipeline;lease_=std::move(lease);return true;
#endif
}
bool GpuScreenEvaluator::initTileCapture(gfx::Device& dev,RenderDeviceLifetime::Lease lease){
#if defined(__EMSCRIPTEN__)
    (void)dev;(void)lease;
    return false; // No Metal/Vulkan compute backend in WebGL.
#else
    if(!lease.validFor(dev)||!dev.supportsCompute()||!dev.gpuHealthy())return false;
    if((pipeline_.valid()||resolvePipeline_.valid()||capturePipeline_.valid()||compositePipeline_.valid()||featherPipeline_.valid())&&
       (!lease_.validFor(dev)||lease_.generation()!=lease.generation()))return false;
    if(capturePipeline_.valid())return true;
    const auto backend=dev.info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    const bool vk=backend==gfx::Backend::Vulkan;
    const auto pipeline=dev.createCompute({vk?nullptr:kTileCaptureMetal,vk?kTileCaptureVulkan:nullptr,
        "MACRO exact raster tile capture",gfx::VulkanComputeLayout::TextureResources});
    if(!pipeline.valid())return false;
    capturePipeline_=pipeline;lease_=std::move(lease);return true;
#endif
}
bool GpuScreenEvaluator::initTileComposition(gfx::Device& dev,RenderDeviceLifetime::Lease lease){
#if defined(__EMSCRIPTEN__)
    (void)dev;(void)lease;
    return false; // No Metal/Vulkan compute backend in WebGL.
#else
    if(!lease.validFor(dev)||!dev.supportsCompute()||!dev.gpuHealthy()||
       !dev.supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D))return false;
    if((pipeline_.valid()||resolvePipeline_.valid()||capturePipeline_.valid()||compositePipeline_.valid()||featherPipeline_.valid())&&
       (!lease_.validFor(dev)||lease_.generation()!=lease.generation()))return false;
    if(compositePipeline_.valid())return true;
    const auto backend=dev.info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    const bool vk=backend==gfx::Backend::Vulkan;
    const auto pipeline=dev.createCompute({vk?nullptr:kTileCompositeMetal,vk?kTileCompositeVulkan:nullptr,
        "MACRO guarded native HDR tile composition",gfx::VulkanComputeLayout::TextureResources});
    if(!pipeline.valid())return false;
    compositePipeline_=pipeline;lease_=std::move(lease);return true;
#endif
}
bool GpuScreenEvaluator::initTileFeather(gfx::Device& dev,RenderDeviceLifetime::Lease lease){
#if defined(__EMSCRIPTEN__)
    (void)dev;(void)lease;
    return false; // No Metal/Vulkan compute backend in WebGL.
#else
    if(!lease.validFor(dev)||!dev.supportsCompute()||!dev.gpuHealthy())return false;
    if((pipeline_.valid()||resolvePipeline_.valid()||capturePipeline_.valid()||compositePipeline_.valid()||featherPipeline_.valid())&&
       (!lease_.validFor(dev)||lease_.generation()!=lease.generation()))return false;
    if(featherPipeline_.valid())return true;
    const auto backend=dev.info().backend;
    if(backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)return false;
    const bool vk=backend==gfx::Backend::Vulkan;
    const auto pipeline=dev.createCompute({vk?nullptr:kTileFeatherMetal,vk?kTileFeatherVulkan:nullptr,
        "MACRO local HDR feather",gfx::VulkanComputeLayout::TextureResources});
    if(!pipeline.valid())return false;
    featherPipeline_=pipeline;lease_=std::move(lease);return true;
#endif
}
bool GpuScreenEvaluator::dispatch(gfx::Device& dev,const ScreenGrid& grid,const mat4& matrix,
        uint64_t first,uint32_t count,gfx::BufferHandle surfaces,gfx::BufferHandle points,
        GpuScreenBudget& budget,GpuScreenSubmission& out){
    GpuScreenParams params;
    if(!pipeline_.valid()||!lease_.validFor(dev)||!dev.gpuHealthy()||
       !budget.remainingDispatches||count>budget.remainingSamples||
       !surfaces.valid()||!points.valid()||surfaces==points||
       !makeGpuScreenParams(grid,matrix,first,count,params))return false;
    const uint64_t fence=dev.gpuSubmissionFence();
    if(!fence)return false;
    gfx::BufferInfo src,dst;
    if(!dev.bufferInfo(surfaces,src)||!dev.bufferInfo(points,dst)||
       src.logicalBytes<size_t(count)*sizeof(GpuScreenSurface)||
       dst.logicalBytes<size_t(count)*sizeof(GpuScreenPoint))return false;
    // Charge attempts, including begin/encode failures, to avoid a retry loop
    // escaping the shared view budget. Host retains borrowed buffers to fence.
    --budget.remainingDispatches;budget.remainingSamples-=count;
    if(!dev.beginCompute(pipeline_))return false;
    struct End {gfx::Device& dev;~End(){dev.endCompute();}} end{dev};
    dev.setComputeBuffer(0,surfaces);dev.setComputeBuffer(1,points);
    dev.setComputeUniforms(&params,sizeof(params));
    if(!dev.dispatchChecked(count)||!dev.gpuHealthy())return false;
    out={fence,first,count,points};return true;
}
bool GpuScreenEvaluator::dispatchResolve(gfx::Device& dev,const ScreenGrid& grid,
        uint64_t firstPixel,uint32_t count,gfx::BufferHandle samples,gfx::BufferHandle pixels,
        GpuScreenBudget& budget,GpuScreenResolveSubmission& out){
    GpuScreenResolveParams params;
    if(!makeGpuScreenResolveParams(grid,firstPixel,count,params))return false;
    return dispatchResolveParams(dev,params,samples,pixels,budget,out);
}
bool GpuScreenEvaluator::dispatchResolveTile(gfx::Device& dev,const ScreenGrid& grid,const ScreenTile& tile,
        gfx::BufferHandle samples,gfx::BufferHandle pixels,GpuScreenBudget& budget,GpuScreenResolveSubmission& out){
    GpuScreenResolveParams params;
    if(!makeGpuScreenTileResolveParams(grid,tile,params))return false;
    return dispatchResolveParams(dev,params,samples,pixels,budget,out);
}
bool GpuScreenEvaluator::dispatchResolveParams(gfx::Device& dev,const GpuScreenResolveParams& params,
        gfx::BufferHandle samples,gfx::BufferHandle pixels,GpuScreenBudget& budget,GpuScreenResolveSubmission& out){
    if(!resolvePipeline_.valid()||!lease_.validFor(dev)||!dev.gpuHealthy()||
       !budget.remainingDispatches||!samples.valid()||!pixels.valid()||samples==pixels)return false;
    const uint32_t count=params.pixelCount;
    const uint64_t sampleCount=uint64_t(count)*params.samplesPerPixel;
    if(sampleCount>budget.remainingSamples)return false;
    const uint64_t fence=dev.gpuSubmissionFence();
    if(!fence)return false;
    gfx::BufferInfo src,dst;
    if(!dev.bufferInfo(samples,src)||!dev.bufferInfo(pixels,dst)||
       src.logicalBytes<size_t(sampleCount)*sizeof(ScreenResolveSample)||
       dst.logicalBytes<size_t(count)*sizeof(ScreenResolvedPixel))return false;
    // Budget charges actual samples, including attempts which fail encoding.
    --budget.remainingDispatches;budget.remainingSamples-=sampleCount;
    if(!dev.beginCompute(resolvePipeline_))return false;
    struct End {gfx::Device& dev;~End(){dev.endCompute();}} end{dev};
    dev.setComputeBuffer(0,samples);dev.setComputeBuffer(1,pixels);
    dev.setComputeUniforms(&params,sizeof(params));
    if(!dev.dispatchChecked(count)||!dev.gpuHealthy())return false;
    out={fence,params.firstPixel,count,params.samplesPerPixel,pixels,params.rowPixels,params.viewportWidth};return true;
}
bool GpuScreenEvaluator::dispatchTileCapture(gfx::Device& dev,const ScreenGrid& grid,const ScreenTile& tile,
        const TileCaptureKey& current,const GpuTileRasterCapture& base,const GpuTileRasterCapture& candidate,
        gfx::BufferHandle samples,GpuScreenBudget& budget,GpuTileCaptureSubmission& out){
    if(!capturePipeline_.valid()||!lease_.validFor(dev)||!dev.gpuHealthy()||
       !budget.remainingDispatches||!samples.valid()||!matchesTileCapture(current,grid,tile)||
       current!=base.key||current!=candidate.key||base.rowZeroTop!=candidate.rowZeroTop||
       current.fence!=dev.gpuSubmissionFence())return false;
    const uint64_t count=tile.sampleCount();
    if(!count||count>maxGpuScreenBatchSamples||count>budget.remainingSamples)return false;
    const auto width=int(tile.width*tile.samplesPerAxis),height=int(tile.height*tile.samplesPerAxis);
    const auto exact=[&](gfx::TextureHandle h,bool metadata){
        gfx::TextureInfo info{};
        return h.valid()&&dev.textureInfo(h,info)&&info.width==width&&info.height==height&&
            (metadata?info.format==gfx::PixelFormat::RGBA32F:
             (info.format==gfx::PixelFormat::RGBA16F||info.format==gfx::PixelFormat::RGBA32F));
    };
    const gfx::TextureHandle textures[]={base.color,base.metadata,candidate.color,candidate.metadata};
    for(unsigned i=0;i<4;++i){
        if(!exact(textures[i],(i&1u)!=0))return false;
        for(unsigned j=0;j<i;++j)if(textures[i]==textures[j])return false;
    }
    gfx::BufferInfo dst;
    if(!dev.bufferInfo(samples,dst)||dst.logicalBytes<size_t(count)*sizeof(ScreenResolveSample))return false;
    GpuTileCaptureParams p;
    p.viewport[0]=grid.width;p.viewport[1]=grid.height;p.viewport[2]=tile.x;p.viewport[3]=tile.y;
    p.tile[0]=tile.width;p.tile[1]=tile.height;p.tile[2]=tile.samplesPerAxis;p.tile[3]=base.rowZeroTop?1u:0u;
    --budget.remainingDispatches;budget.remainingSamples-=count;
    if(!dev.beginCompute(capturePipeline_))return false;
    struct End {gfx::Device& dev;~End(){dev.endCompute();}} end{dev};
    for(unsigned i=0;i<4;++i)dev.setComputeTexture(int(i),textures[i]);
    dev.setComputeBuffer(0,samples);dev.setComputeUniforms(&p,sizeof p);
    if(!dev.dispatchChecked(uint32_t(count))||!dev.gpuHealthy())return false;
    out={current,uint32_t(count),samples};return true;
}
bool GpuScreenEvaluator::dispatchCapturedTileResolve(gfx::Device& dev,const ScreenGrid& grid,const ScreenTile& tile,
        const TileCaptureKey& current,const GpuTileCaptureSubmission& captured,
        gfx::BufferHandle pixels,GpuScreenBudget& budget,GpuScreenResolveSubmission& out){
    if(!captured.valid()||captured.key!=current||!matchesTileCapture(current,grid,tile)||
       captured.count!=tile.sampleCount()||current.fence!=dev.gpuSubmissionFence())return false;
    GpuScreenResolveSubmission next;
    if(!dispatchResolveTile(dev,grid,tile,captured.samples,pixels,budget,next))return false;
    next.captureKey=current;next.captureSamples=captured.samples;
    out=next;return true;
}
bool GpuScreenEvaluator::dispatchTileComposition(gfx::Device& dev,const ScreenGrid& grid,const ScreenTile& tile,
        const GpuNativeTileTarget& target,const GpuScreenResolveSubmission& resolved,GpuScreenBudget& budget){
    GpuScreenResolveParams params;
    if(!compositePipeline_.valid()||!lease_.validFor(dev)||!dev.gpuHealthy()||
       !budget.remainingDispatches||!resolved.valid()||!target.sceneColor.valid()||
       !target.nativeMetadata.valid()||!target.sceneDepth.valid()||
       target.sceneColor==target.nativeMetadata||target.sceneColor==target.sceneDepth||
       target.nativeMetadata==target.sceneDepth||
       !resolved.captureSamples.valid()||resolved.captureSamples==resolved.pixels||
       !matchesTileCapture(target.key,grid,tile)||target.key!=resolved.captureKey||
       resolved.fence!=target.key.fence||target.key.fence!=dev.gpuSubmissionFence()||
       (tile.samplesPerAxis!=2&&tile.samplesPerAxis!=4)||
       !makeGpuScreenTileResolveParams(grid,tile,params)||
       resolved.firstPixel!=params.firstPixel||resolved.pixelCount!=params.pixelCount||
       resolved.samplesPerPixel!=params.samplesPerPixel||resolved.rowPixels!=params.rowPixels||
       resolved.viewportWidth!=params.viewportWidth||params.pixelCount>budget.remainingSamples)return false;
    gfx::TextureInfo color{},metadata{},depth{};
    if(!dev.textureInfo(target.sceneColor,color)||!dev.textureInfo(target.nativeMetadata,metadata)||
       !dev.textureInfo(target.sceneDepth,depth)||depth.format!=gfx::PixelFormat::Depth||
       depth.width!=int(grid.width)||depth.height!=int(grid.height)||
       color.width!=int(grid.width)||color.height!=int(grid.height)||color.format!=gfx::PixelFormat::RGBA16F||
       metadata.width!=(target.nativeMetadataTileLocal?int(tile.width):color.width)||
       metadata.height!=(target.nativeMetadataTileLocal?int(tile.height):color.height)||
       metadata.format!=gfx::PixelFormat::RGBA32F)return false;
    gfx::BufferInfo src{},dst{};
    if(!dev.bufferInfo(resolved.captureSamples,src)||!dev.bufferInfo(resolved.pixels,dst)||
       src.logicalBytes<size_t(tile.sampleCount())*sizeof(ScreenResolveSample)||
       dst.logicalBytes<size_t(params.pixelCount)*sizeof(ScreenResolvedPixel))return false;
    const bool feather=target.featherPixels!=0;
    gfx::BufferInfo featherInfo{};
    if(target.featherPixels>maxTileFeatherPixels||
       (!feather&&target.featheredPixels.valid())||
       (feather&&(!featherPipeline_.valid()||!target.featheredPixels.valid()||
        target.featheredPixels==resolved.pixels||target.featheredPixels==resolved.captureSamples||
        budget.remainingDispatches<2||uint64_t(params.pixelCount)*2>budget.remainingSamples||
        !dev.bufferInfo(target.featheredPixels,featherInfo)||
        featherInfo.logicalBytes<size_t(params.pixelCount)*sizeof(ScreenResolvedPixel))))return false;
    GpuTileCaptureParams p;
    p.viewport[0]=grid.width;p.viewport[1]=grid.height;p.viewport[2]=tile.x;p.viewport[3]=tile.y;
    p.tile[0]=tile.width;p.tile[1]=tile.height;p.tile[2]=tile.samplesPerAxis;
    const int sampledBase=dev.info().backend==gfx::Backend::Metal?4:0;
    if(feather){
        auto fp=p;fp.tile[3]=(target.rowZeroTop?1u:0u)|(target.featherPixels<<8u);
        --budget.remainingDispatches;budget.remainingSamples-=params.pixelCount;
        if(!dev.beginCompute(featherPipeline_))return false;
        struct EndFeather {gfx::Device& dev;~EndFeather(){dev.endCompute();}} end{dev};
        dev.setComputeTexture(sampledBase,target.sceneColor);
        dev.setComputeBuffer(0,resolved.pixels);dev.setComputeBuffer(1,target.featheredPixels);
        dev.setComputeUniforms(&fp,sizeof fp);
        if(!dev.dispatchChecked(params.pixelCount)||!dev.gpuHealthy())return false;
    }
    p.tile[3]=(target.rowZeroTop?1u:0u)|
        (target.nativeMetadataTileLocal?(2u|(target.nativeMetadataRowZeroTop?4u:0u)):0u);
    --budget.remainingDispatches;budget.remainingSamples-=params.pixelCount;
    if(!dev.beginCompute(compositePipeline_))return false;
    struct End {gfx::Device& dev;~End(){dev.endCompute();}} end{dev};
    if(!dev.bindComputeStorageTexture(0,target.sceneColor))return false;
    dev.setComputeTexture(sampledBase,target.nativeMetadata);
    dev.setComputeTexture(sampledBase+1,target.sceneDepth);
    dev.setComputeBuffer(0,resolved.captureSamples);
    dev.setComputeBuffer(1,feather?target.featheredPixels:resolved.pixels);
    dev.setComputeUniforms(&p,sizeof p);
    return dev.dispatchChecked(params.pixelCount)&&dev.gpuHealthy();
}
bool GpuScreenEvaluator::shutdown(gfx::Device& dev){
    if(!pipeline_.valid()&&!resolvePipeline_.valid()&&!capturePipeline_.valid()&&!compositePipeline_.valid()&&!featherPipeline_.valid())return true;
    if(!lease_.validFor(dev)||!dev.waitForResourceIdle())return false;
    if(pipeline_.valid())dev.destroyCompute(pipeline_);
    if(resolvePipeline_.valid())dev.destroyCompute(resolvePipeline_);
    if(capturePipeline_.valid())dev.destroyCompute(capturePipeline_);
    if(compositePipeline_.valid())dev.destroyCompute(compositePipeline_);
    if(featherPipeline_.valid())dev.destroyCompute(featherPipeline_);
    pipeline_={};resolvePipeline_={};capturePipeline_={};compositePipeline_={};featherPipeline_={};lease_={};return true;
}
} // namespace aiverse::render::macro
