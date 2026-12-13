// Real, offscreen production RHI acceptance of persistent sun VSM depth
// tiles. No alternate allocator, fake GPU or native backend-specific raster.
#include "engine/render/SunShadowDepthAtlas.h"
#include "engine/render/VirtualShadowLocalRaster.h"
#include "engine/render/VirtualShadowLocalFeedback.h"
#include "engine/render/VirtualShadowLocalSamplingShaders.h"
#include "engine/render/SunShadowSamplingShaders.h"
#if defined(AIVERSE_SUN_VSM_TEST_VULKAN)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#include "tests/AlwaysCheck.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace aiverse::gfx;
using namespace aiverse::render;
namespace {
constexpr char vs[] = R"(
layout(location=0) in vec3 a_pos;
void main() { gl_Position=vec4(a_pos.xy,2.0*a_pos.z-1.0,1.0); }
)";
constexpr char fs[] = "void main() {}\n";
constexpr char msl[] = R"(
#include <metal_stdlib>
using namespace metal;
struct In { float3 p [[attribute(0)]]; };
vertex float4 vs_main(In v [[stage_in]]) { return float4(v.p,1.0); }
)";
constexpr int W=256,H=128;

struct Fixture {
    explicit Fixture(Device& d):gpu(d){}
    Device& gpu;
    SunShadowDepthAtlas atlas;
    LocalShadowRasterBank localBank;
    LocalShadowReceiverFeedback localFeedback;
    ShaderHandle localShader{};
    PipelineHandle localPipeline{};
    ShaderHandle localProbeShader{};
    PipelineHandle localProbePipeline{};
    std::array<BufferHandle,2> localVertices{};
    ShaderHandle shader;
    PipelineHandle pipeline;
    std::array<BufferHandle,3> vertices{};
    BufferHandle indices;
    bool depthCaptured=false, captureFailed=false;
    std::vector<uint8_t> first,second;
    Rect pageA{},pageB{};
    size_t initialDraws=0, changedDraws=0;
    bool redraw=false;
    ShaderHandle probeShader;
    PipelineHandle probePipeline;
    BufferHandle probeVB;
    TextureHandle probeColor,probeDepth;
    std::vector<uint8_t> probePixels;
    bool probeCaptured=false;

    bool init() {
        if(!atlas.initialize(gpu,2))return false;
        ShaderDesc s;s.glslVertex=vs;s.glslFragment=fs;s.msl=msl;
        s.uniformSlots=0;s.label="sun VSM native test casters";s.requireLinkedProgram=true;
        shader=gpu.createShader(s);
        if(!shader.valid())return false;
        PipelineDesc p;p.shader=shader;p.attrs[0]={0,VertexFormat::Float3,0};
        p.attrCount=1;p.stride=3*sizeof(float);p.depthOnly=true;p.colorWrite=false;
        p.cull=CullMode::None;p.label="sun VSM native test depth";
        pipeline=gpu.createPipeline(p);
        if(!pipeline.valid())return false;
        for(int i=0;i<3;++i){
            const float z=.25f*float(i+1);
            const float v[]={-1,-1,z,3,-1,z,-1,3,z};
            vertices[size_t(i)]=gpu.createBuffer({BufferType::Vertex,Usage::Immutable,sizeof(v),v});
            if(!vertices[size_t(i)].valid())return false;
        }
        const uint16_t ids[]={0,1,2};
        indices=gpu.createBuffer({BufferType::Index,Usage::Immutable,sizeof(ids),ids});
        if(!indices.valid())return false;
        const std::string probeFS=std::string(sun_vsm_sampling_shader::glslStruct)+R"(
layout(std140) uniform U0 {SunVsmSampleU params;};
uniform highp sampler2D tex0;
uniform highp sampler2DArray tex1;
in vec2 screen;
layout(location=0) out vec4 result;
)"+sun_vsm_sampling_shader::glslHelpers()+R"(
void main(){
    int i=int(floor(screen.x*8.0));
    float x=i==0?.2:i==1?1.2:i==2?.9375:2.5;
    float v=sunVsmVisibility(params,vec3(x,.3,.6),vec3(0,0,1),10.0,.001,tex0,tex1);
    if(i>=4){
        float t=params.windows[0].w;
        vec2 q=i==4?vec2(1.2,126.5*t):i==5?vec2(1.2,127.0*t):
               i==6?vec2(128.0*t,127.0*t):vec2(-.2,.3);
        v=vsmFilterLevel(params,q,.4,vec2(0),0,tex0,tex1);
    }
    result=vec4(vec3(v>=0.0?v:.125),1.0);
}
)";
        const std::string probeMSL=std::string("#include <metal_stdlib>\nusing namespace metal;\n")+
            sun_vsm_sampling_shader::metalStruct+sun_vsm_sampling_shader::metalHelpers()+R"(
struct In{float2 p [[attribute(0)]];};
struct Out{float4 pos [[position]];float2 screen;};
vertex Out vs_main(In v [[stage_in]]){Out o;o.pos=float4(v.p,0,1);o.screen=v.p*.5+.5;return o;}
fragment float4 fs_main(Out in [[stage_in]],constant SunVsmSampleU& params [[buffer(1)]],
    depth2d<float> tex0 [[texture(0)]],texture2d_array<float,access::read> tex1 [[texture(1)]]){
    int i=int(floor(in.screen.x*8.0));
    float x=i==0?.2:i==1?1.2:i==2?.9375:2.5;
    float v=sunVsmVisibility(params,float3(x,.3,.6),float3(0,0,1),10.0,.001,tex0,tex1);
    if(i>=4){
        float t=params.windows[0].w;
        float2 q=i==4?float2(1.2,126.5*t):i==5?float2(1.2,127.0*t):
                 i==6?float2(128.0*t,127.0*t):float2(-.2,.3);
        v=vsmFilterLevel(params,q,.4,float2(0),0,tex0,tex1);
    }
    return float4(float3(v>=0.0?v:.125),1);
}
)";
        ShaderDesc probe;probe.glslVertex=
            "layout(location=0) in vec2 a_pos;out vec2 screen;void main(){screen=a_pos*.5+.5;gl_Position=vec4(a_pos,0,1);}";
        probe.glslFragment=probeFS.c_str();probe.msl=probeMSL.c_str();
        probe.uniformSlots=1;probe.textureSlots=2;probe.requireLinkedProgram=true;probe.label="VSM virtual PCF probe";
        probeShader=gpu.createShader(probe);if(!probeShader.valid())return false;
        PipelineDesc pp;pp.shader=probeShader;pp.attrs[0]={0,VertexFormat::Float2,0};
        pp.attrCount=1;pp.stride=2*sizeof(float);pp.cull=CullMode::None;
        pp.depthTest=pp.depthWrite=false;
        probePipeline=gpu.createPipeline(pp);if(!probePipeline.valid())return false;
        constexpr float pv[]={-1,-1,3,-1,-1,3};
        probeVB=gpu.createBuffer({BufferType::Vertex,Usage::Immutable,sizeof(pv),pv});
        TextureDesc target;target.width=8;target.height=1;target.renderTarget=true;target.format=PixelFormat::RGBA8;
        probeColor=gpu.createTexture(target);target.format=PixelFormat::Depth;probeDepth=gpu.createTexture(target);
        return probeVB.valid()&&probeColor.valid()&&probeDepth.valid();
    }

    void samplePages(const SunVsmDepthBinding& binding){
        SunVsmProjection p;p.right={1,0,0};p.up={0,1,0};p.towardsSun={0,0,1};
        p.worldEpoch=1;p.spaceRevision=binding.frame.spaceRevision;p.minLightZ=0;p.maxLightZ=1;
        SunVsmSamplingUniforms u;
        AIVERSE_TEST_CHECK(sunVsmPackSampling(binding,p,gpu.gpuSubmissionFence(),8,1,
                                               gpu.info().clipDepthZeroToOne,0,u));
        RenderTargetPassDesc pass;pass.colorCount=1;pass.colors[0].texture=probeColor;pass.depth.texture=probeDepth;
        pass.requireLinkedPrograms=true;
        AIVERSE_TEST_CHECK(gpu.beginRenderTargets(pass));
        {
            struct End{Device& d;~End(){d.endPass();}} end{gpu};
            gpu.setViewport({0,0,8,1});gpu.setScissor({});
            AIVERSE_TEST_CHECK(gpu.setPipelineChecked(probePipeline));
            gpu.setTexture(0,binding.atlas);gpu.setTexture(1,binding.table);
            gpu.setUniforms(0,&u,sizeof(u));gpu.setVertexBuffer(probeVB);gpu.setIndexBuffer(indices);
            AIVERSE_TEST_CHECK(gpu.drawIndexedChecked(3,0,0,1,true));
        }
        AIVERSE_TEST_CHECK(gpu.readTextureAsync(probeColor,{},
            [this](TextureReadbackResult image){
                if(image.width!=8||image.height!=1||image.format!=PixelFormat::RGBA8||
                   image.pixels.size()!=32){captureFailed=true;return;}
                probePixels=std::move(image.pixels);probeCaptured=true;
            }));
    }

    bool draw(Device& d,const SunVsmRasterPage& p,SunVsmPage a,SunVsmPage b) {
        if(p.page!=a&&p.page!=b)return false;
        const bool isA=p.page==a;
        int choice=isA?0:1;
        if(!redraw){
            if(isA)pageA=p.rect;else pageB=p.rect;
            ++initialDraws;
        }else{
            // Render deeper than the old depth, on only half of the dirty
            // tile. The clear must overwrite old shallow depth on both halves.
            if(!isA)return false;
            if(p.rect.x!=pageA.x||p.rect.y!=pageA.y)return false;
            choice=2;
            auto half=p.rect;half.w/=2;d.setScissor(half);
            ++changedDraws;
        }
        if(!d.setPipelineChecked(pipeline))return false;
        d.setVertexBuffer(vertices[size_t(choice)]);
        d.setIndexBuffer(indices);
        return d.drawIndexedChecked(3,0,0,1,true);
    }
    void capture(std::vector<uint8_t>& output) {
        depthCaptured=false;
        auto* destination=&output;
        if(!gpu.readDepthTextureAsync(atlas.depthForReadback(),
            [this,destination](int w,int h,std::vector<uint8_t> data){
                if(w!=W||h!=H||data.size()!=size_t(W)*H*sizeof(float)){
                    captureFailed=true;return;
                }
                *destination=std::move(data);depthCaptured=true;
            })) captureFailed=true;
    }
    float at(const std::vector<uint8_t>& bytes,int x,int y) const {
        float value=0;
        std::memcpy(&value,bytes.data()+(size_t(y)*W+size_t(x))*sizeof(float),sizeof(float));
        return value;
    }
    void verify() const {
        AIVERSE_TEST_CHECK(probeCaptured&&probePixels.size()==32);
        const int expectedProbe[]={0,255,128,32,255,32,32,32};
        for(int i=0;i<8;++i){
            for(int channel=0;channel<3;++channel)
                AIVERSE_TEST_CHECK(std::abs(int(probePixels[size_t(i)*4+channel])-expectedProbe[i])<=1);
            AIVERSE_TEST_CHECK(probePixels[size_t(i)*4+3]==255);
        }
        AIVERSE_TEST_CHECK(first.size()==size_t(W)*H*sizeof(float));
        AIVERSE_TEST_CHECK(second.size()==first.size());
        AIVERSE_TEST_CHECK(initialDraws==2&&changedDraws==1&&pageA.w==128&&pageB.w==128);
        AIVERSE_TEST_CHECK(pageA.x!=pageB.x);
        for(int y=0;y<128;++y)for(int x=0;x<128;++x){
            AIVERSE_TEST_CHECK(std::abs(at(first,pageA.x+x,y)-.25f)<1e-6f);
            AIVERSE_TEST_CHECK(std::abs(at(first,pageB.x+x,y)-.5f)<1e-6f);
            const size_t offset=(size_t(y)*W+size_t(pageB.x+x))*sizeof(float);
            AIVERSE_TEST_CHECK(std::memcmp(first.data()+offset,second.data()+offset,sizeof(float))==0);
            const float expected=x<64?.75f:1.0f;
            AIVERSE_TEST_CHECK(std::abs(at(second,pageA.x+x,y)-expected)<1e-6f);
        }
    }

    // Exercise the real GPU page table, not just CPU cache statistics.
    // Keep a known clean neighbour resident while one source is unavailable.
    void verifyExcludedSource(const SunVsmFrame& frame,SunVsmPage a,SunVsmPage b,
            std::span<const SunVsmRequest> req,const SunVsmBounds& interior){
        const std::array<SunVsmBounds,1> excluded{{interior}};
        struct TableRead {
            bool done=false,failed=false;
            std::vector<uint8_t> bytes;
        };
        auto captureTable=[&](const SunVsmDepthBinding& binding){
            auto read=std::make_shared<TableRead>();
            TextureReadbackDesc desc;desc.arrayLayer=0;
            AIVERSE_TEST_CHECK(gpu.readTextureAsync(binding.table,desc,[read](TextureReadbackResult image){
                read->failed=image.width!=128||image.height!=128||
                    image.format!=PixelFormat::RGBA8||image.pixels.size()!=128u*128u*4u;
                read->bytes=std::move(image.pixels);read->done=true;
            }));
            return read;
        };
        auto waitTable=[&](const std::shared_ptr<TableRead>& read){
            AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
            for(int i=0;i<16&&!read->done;++i){
                AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();
                AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
            }
            AIVERSE_TEST_CHECK(read->done&&!read->failed);
        };
        auto entry=[](const TableRead& read,SunVsmPage p){
            const auto key=p.key();
            const auto offset=(size_t(key.y)*128+size_t(key.x))*4;
            std::array<uint8_t,4> value{};
            std::memcpy(value.data(),read.bytes.data()+offset,4);return value;
        };
        auto valid=[](const std::array<uint8_t,4>& v){return v[3]>=128&&v[2]==0;};
        auto encode=[&](Device& d,const SunVsmRasterPage& p){return draw(d,p,a,b);};
        auto readFrame=[&](std::span<const SunVsmBounds> mask,size_t jobs){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct End{Device& d;~End(){d.endFrame();}} end{gpu};
            const auto binding=atlas.update(frame,req,jobs,{},false,encode,mask);
            AIVERSE_TEST_CHECK(binding.valid()&&atlas.stats().tableReady&&atlas.stats().pagesFailed==0);
            return captureTable(binding);
        };
        const auto before=readFrame({},0);waitTable(before);
        const auto clean=entry(*before,b);
        AIVERSE_TEST_CHECK(valid(entry(*before,a))&&valid(clean));
        const auto unavailable=readFrame(excluded,2);waitTable(unavailable);
        AIVERSE_TEST_CHECK(!valid(entry(*unavailable,a))&&entry(*unavailable,b)==clean);
        AIVERSE_TEST_CHECK(atlas.stats().excludedRequests==1&&atlas.stats().jobsScheduled==0);
        // Removing the exclusion alone cannot resurrect the old mapping.
        const auto unblocked=readFrame({},0);waitTable(unblocked);
        AIVERSE_TEST_CHECK(!valid(entry(*unblocked,a))&&entry(*unblocked,b)==clean);
        redraw=false;
        const auto pending=readFrame({},1);waitTable(pending);
        AIVERSE_TEST_CHECK(!valid(entry(*pending,a))&&entry(*pending,b)==clean);
        AIVERSE_TEST_CHECK(atlas.stats().jobsScheduled==1);
        std::shared_ptr<TableRead> restored;
        for(int i=0;i<16;++i){
            restored=readFrame({},0);waitTable(restored);
            AIVERSE_TEST_CHECK(entry(*restored,b)==clean);
            if(valid(entry(*restored,a)))break;
        }
        AIVERSE_TEST_CHECK(restored&&valid(entry(*restored,a)));
    }

    void verifyLocalRaster(){
        AIVERSE_TEST_CHECK(gpu.waitForResourceIdle()&&localBank.initialize(gpu,2));
        ShaderDesc sh;
        sh.glslVertex=R"(
layout(location=0) in vec3 a_pos;
layout(std140) uniform U0 {mat4 vp;};
void main(){gl_Position=vp*vec4(a_pos,1.0);}
)";
        sh.glslFragment=fs;
        sh.msl=R"(
#include <metal_stdlib>
using namespace metal;
struct In{float3 p [[attribute(0)]];};
vertex float4 vs_main(In v [[stage_in]],constant float4x4& vp [[buffer(1)]]) {
    return vp*float4(v.p,1);
}
)";
        sh.uniformSlots=1;sh.requireLinkedProgram=true;sh.label="local VSM perspective fixture";
        localShader=gpu.createShader(sh);AIVERSE_TEST_CHECK(localShader.valid());
        PipelineDesc pipe;pipe.shader=localShader;pipe.attrs[0]={0,VertexFormat::Float3,0};
        pipe.attrCount=1;pipe.stride=3*sizeof(float);pipe.depthOnly=true;
        pipe.colorWrite=false;pipe.cull=CullMode::None;
        localPipeline=gpu.createPipeline(pipe);AIVERSE_TEST_CHECK(localPipeline.valid());
        // Compile the actual shared receiver helper in the native backend.
        const std::string probeFS=std::string(local_vsm_sampling_shader::glslStruct)+R"(
layout(std140) uniform U0 {LocalVsmSampleU params;};
uniform highp sampler2D tex0;
uniform highp sampler2DArray tex1;
in vec2 screen;
layout(location=0) out vec4 result;
)"+local_vsm_sampling_shader::glslHelpers()+R"(
void main(){
    int i=int(floor(screen.x*8.0))%4;
    vec3 world=i==0?vec3(.0078125,.0078125,-1.0):
        i==1?vec3(.0234375,.0234375,-3.0):
        i==2?vec3(.6,.6,-3.0):vec3(0,0,1);
    float v=localVsmVisibility(params,world,0.0,tex0,tex1);
    result=vec4(vec3(v>=0.0?v:.125),1.0);
}
)";
        const std::string probeMSL=std::string("#include <metal_stdlib>\nusing namespace metal;\n")+
            local_vsm_sampling_shader::metalStruct+local_vsm_sampling_shader::metalHelpers()+R"(
struct In{float2 p [[attribute(0)]];};
struct Out{float4 pos [[position]];float2 screen;};
vertex Out vs_main(In v [[stage_in]]){Out o;o.pos=float4(v.p,0,1);o.screen=v.p*.5+.5;return o;}
fragment float4 fs_main(Out in [[stage_in]],constant LocalVsmSampleU& params [[buffer(1)]],
    depth2d<float> tex0 [[texture(0)]],texture2d_array<float,access::read> tex1 [[texture(1)]]){
    int i=int(floor(in.screen.x*8.0))%4;
    float3 world=i==0?float3(.0078125,.0078125,-1.0):
        i==1?float3(.0234375,.0234375,-3.0):
        i==2?float3(.6,.6,-3.0):float3(0,0,1);
    float v=localVsmVisibility(params,world,0.0,tex0,tex1);
    return float4(float3(v>=0.0?v:.125),1.0);
}
)";
        ShaderDesc probe;probe.glslVertex=
            "layout(location=0) in vec2 a_pos;out vec2 screen;void main(){screen=a_pos*.5+.5;gl_Position=vec4(a_pos,0,1);}";
        probe.glslFragment=probeFS.c_str();probe.msl=probeMSL.c_str();
        probe.uniformSlots=1;probe.textureSlots=2;probe.requireLinkedProgram=true;probe.label="local VSM PCF probe";
        localProbeShader=gpu.createShader(probe);AIVERSE_TEST_CHECK(localProbeShader.valid());
        PipelineDesc pp;pp.shader=localProbeShader;pp.attrs[0]={0,VertexFormat::Float2,0};
        pp.attrCount=1;pp.stride=2*sizeof(float);pp.cull=CullMode::None;
        pp.depthTest=pp.depthWrite=false;
        localProbePipeline=gpu.createPipeline(pp);AIVERSE_TEST_CHECK(localProbePipeline.valid());
        LocalShadowProjectionSet set;
        set.frame.maps[0]={101,1,1,VirtualShadowLightKind::Spot,0};
        set.frame.maps[1]={102,1,1,VirtualShadowLightKind::Point,5};
        AIVERSE_TEST_CHECK(localShadowSpotProjection(set.frame.maps[0],{0,0,0},{0,0,-1},
            .70710678f,.1f,20,set.projections[0]));
        AIVERSE_TEST_CHECK(localShadowPointProjection(set.frame.maps[1],{30,0,0},.1f,20,set.projections[1]));
        AIVERSE_TEST_CHECK(set.valid());
        std::array<LocalShadowRequest,2> requests{{
            {set.frame.pageAt(0,.503,.503),100},{set.frame.pageAt(1,.503,.503),90}}};
        std::array<LocalShadowRasterCaster,2> casters{};
        std::array<float,2> expected{};
        for(int i=0;i<2;++i){
            const auto& p=set.projections[size_t(i)];
            const float distance=i?4.f:2.f;
            const auto rect=LocalShadowPagePolicy::rasterBounds(requests[size_t(i)].page);
            const float cx=float((rect.minX+rect.maxX)*.5),cy=float((rect.minY+rect.maxY)*.5);
            const auto center=p.position+p.forward*distance+
                p.right*((2*cx-1)*distance*p.halfTangent)+p.up*((2*cy-1)*distance*p.halfTangent);
            const float radius=distance*p.halfTangent/float(kLocalShadowTiles)*.8f;
            const std::array<float3,3> verts{{center-p.right*radius-p.up*radius,
                center+p.right*radius-p.up*radius,center+p.up*radius}};
            auto lo=verts[0],hi=verts[0];
            float words[9]{};
            for(size_t j=0;j<verts.size();++j){
                lo=min3(lo,verts[j]);hi=max3(hi,verts[j]);
                words[j*3]=verts[j].x;words[j*3+1]=verts[j].y;words[j*3+2]=verts[j].z;
            }
            casters[size_t(i)]={uint64_t(i+1),{lo,hi}};
            localVertices[size_t(i)]=gpu.createBuffer({BufferType::Vertex,Usage::Immutable,sizeof(words),words});
            AIVERSE_TEST_CHECK(localVertices[size_t(i)].valid());
            float2 uv{};
            AIVERSE_TEST_CHECK(p.receiver(center,uv,expected[size_t(i)]));
        }
        size_t drawCalls=0;
        auto drawLocal=[&](Device& d,uint64_t token,const mat4& matrix){
            if(token<1||token>2||!d.setPipelineChecked(localPipeline))return false;
            d.setUniforms(0,matrix.m,sizeof(matrix.m));d.setVertexBuffer(localVertices[size_t(token-1)]);
            d.setIndexBuffer(indices);++drawCalls;
            return d.drawIndexedChecked(3,0,0,1,true);
        };
        struct Readback {
            bool done=false,failed=false;
            std::vector<uint8_t> depth;
        };
        auto capture=std::make_shared<Readback>();
        auto receiverCapture=std::make_shared<Readback>();
        bool settled=false;
        for(int i=0;i<32&&!settled;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End{Device& d;~End(){d.endFrame();}} end{gpu};
                const auto binding=localBank.update(gpu,set,requests,2,casters,{}, {},true,false,drawLocal);
                const auto& st=localBank.depthStats();
                AIVERSE_TEST_CHECK(st.pagesFailed==0&&st.pendingPages+st.residentPages<=2);
                if(binding.valid()&&st.residentPages==2&&st.pendingPages==0){
                    AIVERSE_TEST_CHECK(gpu.readDepthTextureAsync(binding.atlas,[capture](int w,int h,std::vector<uint8_t> bytes){
                        capture->failed=w!=W||h!=H||bytes.size()!=size_t(W)*H*sizeof(float);
                        capture->depth=std::move(bytes);capture->done=true;
                    }));
                    LocalShadowSampleUniforms u;
                    AIVERSE_TEST_CHECK(localShadowPackSampling(binding,set,101,1,gpu.gpuSubmissionFence(),u));
                    RenderTargetPassDesc pass;pass.colorCount=1;pass.colors[0].texture=probeColor;
                    pass.depth.texture=probeDepth;pass.requireLinkedPrograms=true;
                    AIVERSE_TEST_CHECK(gpu.beginRenderTargets(pass));
                    {
                        struct EndPass{Device& d;~EndPass(){d.endPass();}} endPass{gpu};
                        gpu.setViewport({0,0,8,1});gpu.setScissor({});
                        AIVERSE_TEST_CHECK(gpu.setPipelineChecked(localProbePipeline));
                        gpu.setTexture(0,binding.atlas);gpu.setTexture(1,binding.table);
                        gpu.setUniforms(0,&u,sizeof(u));gpu.setVertexBuffer(probeVB);gpu.setIndexBuffer(indices);
                        AIVERSE_TEST_CHECK(gpu.drawIndexedChecked(3,0,0,1,true));
                    }
                    AIVERSE_TEST_CHECK(gpu.readTextureAsync(probeColor,{},[receiverCapture](TextureReadbackResult image){
                        receiverCapture->failed=image.width!=8||image.height!=1||
                            image.format!=PixelFormat::RGBA8||image.pixels.size()!=32;
                        receiverCapture->depth=std::move(image.pixels);receiverCapture->done=true;
                    }));
                    settled=true;
                }
            }
            AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
        }
        AIVERSE_TEST_CHECK(settled&&drawCalls==2);
        for(int i=0;i<16&&(!capture->done||!receiverCapture->done);++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());gpu.endFrame();
            AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
        }
        AIVERSE_TEST_CHECK(capture->done&&!capture->failed&&receiverCapture->done&&!receiverCapture->failed);
        const int expectedProbe[]={255,0,32,32};
        for(int i=0;i<8;++i){
            for(int c=0;c<3;++c)AIVERSE_TEST_CHECK(std::abs(int(receiverCapture->depth[size_t(i)*4+c])-expectedProbe[i%4])<=1);
            AIVERSE_TEST_CHECK(receiverCapture->depth[size_t(i)*4+3]==255);
        }
        std::array<float,2> actual{{at(capture->depth,64,64),at(capture->depth,192,64)}};
        std::sort(actual.begin(),actual.end());std::sort(expected.begin(),expected.end());
        for(size_t i=0;i<2;++i)AIVERSE_TEST_CHECK(std::abs(actual[i]-expected[i])<.0005f);
        // Same projection identity cannot change the light matrix.
        auto invalid=set;invalid.projections[0].position.x+=1.f;
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        {
            struct End{Device& d;~End(){d.endFrame();}} end{gpu};
            AIVERSE_TEST_CHECK(!localBank.update(gpu,invalid,requests,2,casters,{}, {},true,false,drawLocal).valid());
        }
        AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
    }

    void verifyLocalFeedback(){
        AIVERSE_TEST_CHECK(gpu.waitForResourceIdle()&&localFeedback.initialize(gpu));
        LocalShadowProjectionSet set;
        for(int i=0;i<2;++i){
            const auto layer=size_t(i*3);
            set.frame.maps[layer]={uint64_t(201+i),1,1,VirtualShadowLightKind::Spot,0};
            AIVERSE_TEST_CHECK(localShadowSpotProjection(set.frame.maps[layer],{0,0,2},
                {0,0,-1},.70710678f,.1f,20,set.projections[layer]));
        }
        // Real stored depth, known inverse VP: both spot frusta cover
        // all eight source pixels. The multiplexed capture must request both.
        AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
        {
            struct End{Device& d;~End(){d.endFrame();}} end{gpu};
            RenderTargetPassDesc pass;pass.colorCount=1;pass.colors[0].texture=probeColor;
            pass.depth.texture=probeDepth;pass.depth.clear=true;pass.clearDepth=.5f;
            AIVERSE_TEST_CHECK(gpu.beginRenderTargets(pass));gpu.endPass();
            AIVERSE_TEST_CHECK(localFeedback.prepare(set)&&localFeedback.capture(probeDepth,mat4{}));
        }
        AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
        bool complete=false;
        for(int i=0;i<16&&!complete;++i){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            {
                struct End{Device& d;~End(){d.endFrame();}} end{gpu};
                AIVERSE_TEST_CHECK(localFeedback.prepare(set));
                if(localFeedback.stats().consumedFence){
                    const auto req=localFeedback.requests();
                    bool first=false,second=false;
                    for(const auto& r:req){first|=r.page.layer==0;second|=r.page.layer==3;
                        AIVERSE_TEST_CHECK(set.frame.contains(r.page));}
                    AIVERSE_TEST_CHECK(first&&second&&localFeedback.stats().direct>0);
                    auto changed=set;changed.frame.maps[0].projectionRevision=2;
                    changed.projections[0].map=changed.frame.maps[0];
                    AIVERSE_TEST_CHECK(localFeedback.prepare(changed));
                    for(const auto& r:localFeedback.requests())AIVERSE_TEST_CHECK(r.page.layer==3);
                    AIVERSE_TEST_CHECK(!localFeedback.requests().empty());complete=true;
                }
            }
            AIVERSE_TEST_CHECK(gpu.waitForResourceIdle());
        }
        AIVERSE_TEST_CHECK(complete);
    }

    bool run() {
        const auto frame=SunVsmFrame::at(0,0,1);
        const auto a=frame.pageAt(.1,.1,0),b=frame.pageAt(1,.1,0);
        const std::array<SunVsmRequest,2> req{{{a,100},{b,90}}};
        const auto bounds=sunVsmRasterBounds(a);
        const auto span=bounds.maxX-bounds.minX;
        const SunVsmBounds interior{bounds.minX+.1*span,bounds.minY+.1*span,
            bounds.minX+.2*span,bounds.minY+.2*span};
        const std::array<SunVsmCasterChange,1> dirty{{{interior,interior}}};
        enum class Phase { Fill, FirstRead, Dirty, Refill, SecondRead, Done };
        Phase phase=Phase::Fill;
        for(int iteration=0;iteration<120&&phase!=Phase::Done;++iteration){
            AIVERSE_TEST_CHECK(gpu.beginOffscreenFrame());
            struct EndFrame {Device& d;~EndFrame(){d.endFrame();}} end{gpu};
            AIVERSE_TEST_CHECK(!captureFailed);
            if(phase==Phase::FirstRead&&depthCaptured&&probeCaptured)phase=Phase::Dirty;
            if(phase==Phase::SecondRead&&depthCaptured){phase=Phase::Done;continue;}
            if(phase==Phase::Dirty)redraw=true;
            const auto changes=phase==Phase::Dirty?std::span<const SunVsmCasterChange>(dirty)
                                                  :std::span<const SunVsmCasterChange>{};
            const auto binding=atlas.update(frame,req,2,changes,false,
                [&](Device& d,const SunVsmRasterPage& p){return draw(d,p,a,b);});
            const auto& st=atlas.stats();
            AIVERSE_TEST_CHECK(st.pagesFailed==0&&st.poolCapacity==2);
            AIVERSE_TEST_CHECK(st.pendingPages+st.residentPages<=2);
            if(phase==Phase::Dirty){
                AIVERSE_TEST_CHECK(st.pagesRendered==1&&st.pendingPages==1&&st.residentPages==1);
                phase=Phase::Refill;
                continue;
            }
            if(phase==Phase::FirstRead||phase==Phase::SecondRead)
                AIVERSE_TEST_CHECK(st.pagesRendered==0);
            if(binding.valid()&&st.residentPages==2){
                AIVERSE_TEST_CHECK(st.pagesRendered==0&&st.tableReady);
                if(phase==Phase::Fill){capture(first);samplePages(binding);phase=Phase::FirstRead;}
                else if(phase==Phase::Refill){capture(second);phase=Phase::SecondRead;}
            }
        }
        AIVERSE_TEST_CHECK(phase==Phase::Done&&!captureFailed);
        verify();
        verifyExcludedSource(frame,a,b,req,interior);
        verifyLocalRaster();
        verifyLocalFeedback();
        std::printf("PASS sun VSM native depth atlas: %s; 2 initial pages, 1 dirty page, untouched neighbour bit-identical, half-page clear at depth 1\n",
                    gpu.info().name.c_str());
        return true;
    }

    bool release() {
        // Do not free pending callback resources before the established
        // actual idle barrier. The fixture itself stays alive through release.
        if(!gpu.waitForResourceIdle())return false;
        atlas.releaseAfterIdle();localBank.releaseAfterIdle();localFeedback.releaseAfterIdle();
        for(auto v:localVertices)if(v.valid())gpu.destroyBuffer(v);
        if(localPipeline.valid())gpu.destroyPipeline(localPipeline);
        if(localShader.valid())gpu.destroyShader(localShader);
        if(localProbePipeline.valid())gpu.destroyPipeline(localProbePipeline);
        if(localProbeShader.valid())gpu.destroyShader(localProbeShader);
        for(auto v:vertices)if(v.valid())gpu.destroyBuffer(v);
        if(indices.valid())gpu.destroyBuffer(indices);
        if(pipeline.valid())gpu.destroyPipeline(pipeline);
        if(shader.valid())gpu.destroyShader(shader);
        if(probePipeline.valid())gpu.destroyPipeline(probePipeline);
        if(probeShader.valid())gpu.destroyShader(probeShader);
        if(probeVB.valid())gpu.destroyBuffer(probeVB);
        if(probeColor.valid())gpu.destroyTexture(probeColor);
        if(probeDepth.valid())gpu.destroyTexture(probeDepth);
        return gpu.gpuHealthy();
    }
};
}
#if defined(AIVERSE_SUN_VSM_TEST_METAL) && defined(__APPLE__)
// aiverse_client_runtime brings PlatformMac.mm, whose main() calls aiverseMain: the test body becomes aiverseMain.
#define main() aiverseMain(int,char**)
#endif
int main() {
    std::unique_ptr<Device> device;
#if defined(AIVERSE_SUN_VSM_TEST_METAL)
    device=createMetalDevice(nullptr);
#elif defined(AIVERSE_SUN_VSM_TEST_VULKAN)
    std::string error;device=createVulkanDevice({},&error);
    if(!device){std::printf("SKIP Vulkan: %s\n",error.c_str());return 77;}
#else
#error "sun VSM native acceptance requires an explicit backend"
#endif
    if(!device){std::puts("FAIL: requested native device unavailable");return 1;}
    if(!device->supportsPersistentDepthAtlas()){
        std::puts("FAIL: requested backend does not admit persistent depth atlases");return 1;
    }
    Fixture fixture(*device);
    bool passed=false;
    try {
        AIVERSE_TEST_CHECK(fixture.init());
        passed=fixture.run();
    }catch(const std::exception& e){std::fprintf(stderr,"%s: %s\n",e.what(),device->lastError().c_str());}
    const bool released=fixture.release();
    // Destroy the device before the fixture leaves scope, including on an
    // idle failure: any queued diagnostic callbacks still reference fixture.
    device.reset();
    return passed&&released?0:1;
}
