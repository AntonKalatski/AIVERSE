// Opt-in actual GPU parity. No mock device, no production CPU readback.
#include "engine/render/MacroTileReplay.h"
#include "engine/render/GiGpuBvh.h"
#include "engine/render/MacroAnalytic.h"
#include <bit>
#include "tests/render/macro_terrain_ray_fixture.h"
#if defined(AIVERSE_MACRO_TEST_METAL)
#include "engine/render/GiGpuBvhMetalShader.h"
#include "engine/render/LumaWeavePbrMetalShader.h"
#elif defined(AIVERSE_MACRO_TEST_VULKAN)
#include "engine/render/LumaWeaveVulkanShaders.h"
#endif
#if defined(AIVERSE_MACRO_TEST_VULKAN)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#include <algorithm>
#include <array>
#include "../AlwaysCheck.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::macro;

namespace {

bool equalRow(const float* a,const float* b) {
    for(unsigned i=0;i<4;++i)
        if(!std::isfinite(a[i])||!std::isfinite(b[i])||
           std::abs(a[i]-b[i])>2e-5f*std::max(1.f,std::abs(b[i])))return false;
    return true;
}
// Metal AND Vulkan cap each asynchronous buffer read at 64 KiB.
// Metal also caps the outstanding buffer reads at 32 (Vulkan at 64).
// A full 32x32, 4x4-lane capture has 16384 * 80 bytes = 20 ranges;
// reserve one more request for the resolved pixel buffer. This is a
// fixture-only snapshot, not a production readback or a raised RHI cap.
constexpr size_t fixtureReadChunk=64u*1024u;
constexpr size_t fixtureMaxCaptureBytes=size_t(screenTileSide)*screenTileSide*
    16u*sizeof(ScreenResolveSample);
static_assert((fixtureMaxCaptureBytes+fixtureReadChunk-1)/fixtureReadChunk+1<=32);
static_assert(size_t(screenTileSide)*screenTileSide*sizeof(ScreenResolvedPixel)<=fixtureReadChunk);

bool readFixtureBuffer(gfx::Device& dev,gfx::BufferHandle buffer,size_t size,
                       std::vector<uint8_t>& bytes,bool& ready) {
    if(!size||size%4u||size>fixtureMaxCaptureBytes||!buffer.valid())return false;
    bytes.resize(size);ready=false;
    struct Pending {size_t remaining=0;bool valid=true;};
    const auto pending=std::make_shared<Pending>();
    pending->remaining=(size+fixtureReadChunk-1)/fixtureReadChunk;
    for(size_t offset=0;offset<size;offset+=fixtureReadChunk){
        const size_t count=std::min(fixtureReadChunk,size-offset);
        if(!dev.readBufferRangeAsync(buffer,offset,count,[&bytes,&ready,pending,offset,count](std::vector<uint8_t> data){
            if(data.size()!=count)pending->valid=false;
            else std::memcpy(bytes.data()+offset,data.data(),count);
            if(!--pending->remaining){if(!pending->valid)bytes.clear();ready=true;}
        })){
            std::fprintf(stderr,"[macro-gpu] capture readback rejected: total=%zu offset=%zu bytes=%zu (%s)\n",
                         size,offset,count,dev.lastError().c_str());
            return false; // caller asserts immediately; no partial success
        }
    }
    return true;
}
bool equalPoint(const GpuScreenPoint& a,const GpuScreenPoint& b) {
    return a.normalDetail[3]==b.normalDetail[3]&&
           equalRow(a.positionDepth,b.positionDepth)&&equalRow(a.normalDetail,b.normalDetail)&&
           equalRow(a.halfAxisX,b.halfAxisX)&&equalRow(a.halfAxisY,b.halfAxisY)&&
           equalRow(a.uvBaseDepth,b.uvBaseDepth);
}
void runBatch(gfx::Device& dev,GpuScreenEvaluator& evaluator,
              ScreenConfig config,uint32_t count,const char* label) {
    config.clipDepthZeroToOne=dev.info().clipDepthZeroToOne;
    ScreenGrid grid;
    AIVERSE_TEST_CHECK(makeScreenGrid(config,grid)&&grid.sampleCount>=count);
    const auto first=grid.sampleCount-count;
    const auto matrix=mat4::identity();
    GpuScreenParams params;
    AIVERSE_TEST_CHECK(makeGpuScreenParams(grid,matrix,first,count,params));
    std::vector<GpuScreenSurface> input(count);
    std::vector<GpuScreenPoint> expected(count);
    for(uint32_t i=0;i<count;++i){
        VisibleSurfaceSample s;
        s.position={.02f*float(i),0,.25f};
        s.depth01=config.clipDepthZeroToOne?.25:.625;
        s.dPositionDx={.001f,0,0};
        s.dPositionDy={0,.002f,0};
        s.uv={.01f*float(i),.3f};
        s.bitangent={0,i%2?-1.f:1.f,0};
        AIVERSE_TEST_CHECK(packGpuScreenSurface(s,{0,.6f,.8f},.005f*float(i%3),
                 static_cast<DetailLevel>(1+i%3),input[i]));
    }
    // Hidden site, malformed tangent frame, out-of-frustum centre.
    if(count>=4){
        input[0]={};
        input[1].tangentSign[0]=.5f;
        input[2].positionDepth[0]=2.f;
    }
    for(uint32_t i=0;i<count;++i)
        AIVERSE_TEST_CHECK(evaluateGpuScreenPoint(params,i,input[i],expected[i]));
    gfx::BufferDesc desc;
    desc.type=gfx::BufferType::Storage;desc.size=input.size()*sizeof(input[0]);
    desc.data=input.data();desc.label="MACRO parity surfaces";
    const auto surfaces=dev.createBuffer(desc);AIVERSE_TEST_CHECK(surfaces.valid());
    desc.size=expected.size()*sizeof(expected[0]);desc.data=nullptr;desc.label="MACRO parity points";
    const auto points=dev.createBuffer(desc);AIVERSE_TEST_CHECK(points.valid());

    GpuScreenBudget budget{count,1};
    GpuScreenSubmission submitted;
    bool ready=false;
    std::vector<uint8_t> result;
    dev.beginFrame(16,16);
    if(!evaluator.dispatch(dev,grid,matrix,first,count,surfaces,points,budget,submitted)){
        std::fprintf(stderr,"[macro-gpu] dispatch rejected: %s\n",dev.lastError().c_str());
        AIVERSE_TEST_CHECK(false);
    }
    AIVERSE_TEST_CHECK(submitted.valid()&&submitted.firstSample==first&&submitted.count==count);
    AIVERSE_TEST_CHECK(budget.remainingSamples==0&&budget.remainingDispatches==0);
    AIVERSE_TEST_CHECK(dev.readBufferAsync(points,desc.size,[&](std::vector<uint8_t> bytes){
        result=std::move(bytes);ready=true;
    }));
    dev.endFrame();
    for(unsigned frame=0;frame<120&&!ready;++frame){
        dev.beginFrame(16,16);dev.endFrame();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    AIVERSE_TEST_CHECK(ready&&result.size()==desc.size&&dev.gpuHealthy());
    for(uint32_t i=0;i<count;++i){
        GpuScreenPoint actual{};
        std::memcpy(&actual,result.data()+size_t(i)*sizeof(actual),sizeof(actual));
        if(!equalPoint(actual,expected[i])){
            std::fprintf(stderr,"[macro-gpu] %s mismatch at %u\n",label,i);
            AIVERSE_TEST_CHECK(false);
        }
    }
    AIVERSE_TEST_CHECK(dev.waitForResourceIdle());
    dev.destroyBuffer(surfaces);dev.destroyBuffer(points);
    std::printf("[macro-gpu] PASS %s: %u records from %llu logical sites\n",
        label,count,static_cast<unsigned long long>(grid.sampleCount));
}

void runResolveBatch(gfx::Device& dev,GpuScreenEvaluator& evaluator,uint32_t rate,
                     uint32_t tileId=UINT32_MAX){
    const bool tiled=tileId!=UINT32_MAX;
    ScreenConfig config;config.width=tiled?65:13;config.height=tiled?67:7;config.samplesPerAxis=rate;
    ScreenGrid grid;AIVERSE_TEST_CHECK(makeScreenGrid(config,grid));
    ScreenTile tile;
    if(tiled)AIVERSE_TEST_CHECK(makeScreenTile(grid.width,grid.height,tileId,rate,tile));
    const uint32_t pixels=tiled?uint32_t(tile.pixelCount()):67;
    const uint32_t n=rate*rate;
    const uint64_t first=tiled?uint64_t(tile.y)*grid.width+tile.x:uint64_t(grid.width)*grid.height-pixels;
    std::vector<ScreenResolveSample> input(size_t(pixels)*n);
    std::vector<ScreenResolvedPixel> expected(pixels);
    for(uint32_t p=0;p<pixels;++p)for(uint32_t i=0;i<n;++i){
        auto& s=input[size_t(p)*n+i];
        uint64_t id=0;AIVERSE_TEST_CHECK(tiled?screenTileSampleId(grid,tile,p,i,id):screenPixelSampleId(grid,first+p,i,id));
        s.sites[0]=s.sites[1]=uint32_t(id);
        s.sites[2]=resolveSiteStamped|resolveSiteBaseEligible;
        s.depths[0]=.6f;s.depths[1]=.4f;s.depths[2]=s.depths[3]=1.f;
        s.baseColor[0]=2.f;s.baseColor[3]=1.f;s.candidateColor[1]=4.f;s.candidateColor[3]=1.f;
        s.owners[0]=s.owners[2]=42;s.owners[1]=s.owners[3]=9;
        if((p+i)%5==0)s.owners[3]=10; // stale
        if((p+i)%7==0)s.depths[1]=.8f; // occluded
        if((p+i)%11==0){s.owners[0]=s.owners[1]=0;s.depths[0]=1.f;s.baseColor[0]=0.f;s.sites[2]=resolveSiteStamped;}
        if((p+i)%13==0)s.sites[1]^=1u; // wrong candidate ray
        if((p+i)%17==0)s.sites[2]&=~resolveSiteBaseEligible;
        if(p==pixels-2&&i==0)s.sites[0]^=1u; // wrong base ray
        if(p==pixels-1&&i==n-1)s.depths[2]=0.f; // incomplete pixel
    }
    for(uint32_t p=0;p<pixels;++p){
        const std::span<const ScreenResolveSample> group(input.data()+size_t(p)*n,n);
        const bool ok=tiled?resolveScreenTilePixelAt(grid,tile,p,group,expected[p]):
                            resolveScreenPixelAt(grid,first+p,group,expected[p]);
        AIVERSE_TEST_CHECK(ok==(p<pixels-2));
    }
    gfx::BufferDesc desc;desc.type=gfx::BufferType::Storage;
    desc.size=input.size()*sizeof(input[0]);desc.data=input.data();desc.label="MACRO resolve parity samples";
    const auto src=dev.createBuffer(desc);AIVERSE_TEST_CHECK(src.valid());
    desc.size=expected.size()*sizeof(expected[0]);desc.data=nullptr;desc.label="MACRO resolve parity pixels";
    const auto dst=dev.createBuffer(desc);AIVERSE_TEST_CHECK(dst.valid());
    GpuScreenBudget budget{uint64_t(pixels)*n,1};GpuScreenResolveSubmission submitted;
    bool ready=false;std::vector<uint8_t> result;
    dev.beginFrame(16,16);
    AIVERSE_TEST_CHECK(tiled?evaluator.dispatchResolveTile(dev,grid,tile,src,dst,budget,submitted):
                 evaluator.dispatchResolve(dev,grid,first,pixels,src,dst,budget,submitted));
    AIVERSE_TEST_CHECK(submitted.valid()&&submitted.firstPixel==first&&submitted.samplesPerPixel==n&&
           submitted.rowPixels==(tiled?tile.width:0));
    AIVERSE_TEST_CHECK(!budget.remainingSamples&&!budget.remainingDispatches);
    AIVERSE_TEST_CHECK(dev.readBufferAsync(dst,desc.size,[&](std::vector<uint8_t> bytes){result=std::move(bytes);ready=true;}));
    dev.endFrame();
    for(unsigned frame=0;frame<120&&!ready;++frame){
        dev.beginFrame(16,16);dev.endFrame();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    AIVERSE_TEST_CHECK(ready&&result.size()==desc.size&&dev.gpuHealthy());
    for(uint32_t p=0;p<pixels;++p){
        ScreenResolvedPixel actual;
        std::memcpy(&actual,result.data()+size_t(p)*sizeof(actual),sizeof(actual));
        AIVERSE_TEST_CHECK(equalRow(actual.color,expected[p].color)&&equalRow(actual.depthRange,expected[p].depthRange));
        for(unsigned i=0;i<4;++i)AIVERSE_TEST_CHECK(actual.masks[i]==expected[p].masks[i]);
    }
    AIVERSE_TEST_CHECK(dev.waitForResourceIdle());dev.destroyBuffer(src);dev.destroyBuffer(dst);
    std::printf("[macro-gpu] PASS resolve %ux%u: %u pixel groups\n",rate,rate,pixels);
}

// Uploaded RGBA32F patterns exercise the actual texture->buffer->resolve
// chain. They are fixtures, not a visibility/rasterization acceptance.
void runCaptureBatch(gfx::Device& dev,GpuScreenEvaluator& evaluator,uint32_t rate,uint32_t tileId,bool top,bool localMeta=false,bool feather=false){
    ScreenGrid grid;ScreenTile tile;
    AIVERSE_TEST_CHECK(makeTileScreenGrid(65,67,rate,true,grid)&&makeScreenTile(65,67,tileId,rate,tile));
    const uint32_t n=rate*rate,pixels=uint32_t(tile.pixelCount());
    const uint32_t tw=tile.width*rate,th=tile.height*rate,count=tw*th;
    std::array<std::vector<std::array<float,4>>,4> data;
    for(auto& d:data)d.resize(count);
    std::vector<ScreenResolveSample> expected(count);
    std::vector<ScreenResolvedPixel> resolved(pixels);
    for(uint32_t p=0;p<pixels;++p)for(uint32_t lane=0;lane<n;++lane){
        const uint32_t i=p*n+lane;
        const uint32_t x=(p%tile.width)*rate+lane%rate,y=(p/tile.width)*rate+lane/rate;
        const uint32_t texel=(top?y:th-1-y)*tw+x;
        TileRasterSample b{{float(i%7),.125f,.5f,1},{.75f,float(i+1),65534.f,2}};
        TileRasterSample c{{.25f,2,float(i%13),1},{.25f,b.metadata[1],b.metadata[2],1}};
        if(i%11==0)b.metadata[3]=0; // unready base
        else if(i%13==0){b.metadata[0]=1;b.metadata[1]=b.metadata[2]=0;b.metadata[3]=1;}
        else if(i%7==0)b.metadata[3]=1; // ordinary occluder
        if(i%5==0)c.metadata[2]=0; // mismatched owner
        if(i%3==0)c.metadata[0]=.875f;
        // Uniform source-owner groups for the guarded composition fixture.
        if(p%4u!=3u){
            b=TileRasterSample{{2.f,1.f,.5f,1.f},{.75f,float(p+1),1234.f,p%4u==2u?1.f:2.f}};
            c=TileRasterSample{{4.f,2.f,1.f,1.f},{.25f,float(p+1),1234.f,1.f}};
        }
        for(unsigned j=0;j<4;++j){
            data[0][texel][j]=b.color[j];data[1][texel][j]=b.metadata[j];
            data[2][texel][j]=c.color[j];data[3][texel][j]=c.metadata[j];
        }
        AIVERSE_TEST_CHECK(packTileRasterSample(grid,tile,p,lane,b,c,expected[i]));
    }
    for(uint32_t p=0;p<pixels;++p)
        (void)resolveScreenTilePixelAt(grid,tile,p,
            std::span<const ScreenResolveSample>(expected.data()+size_t(p)*n,n),resolved[p]);
    gfx::TextureDesc td;td.width=int(tw);td.height=int(th);td.format=gfx::PixelFormat::RGBA32F;
    td.filter=gfx::Filter::Nearest;td.label="MACRO capture fixture";
    std::array<gfx::TextureHandle,4> textures{};
    for(unsigned i=0;i<4;++i){td.data=data[i].data();textures[i]=dev.createTexture(td);AIVERSE_TEST_CHECK(textures[i].valid());}
    gfx::BufferDesc bd;bd.type=gfx::BufferType::Storage;
    bd.size=expected.size()*sizeof(expected[0]);const auto samples=dev.createBuffer(bd);
    bd.size=resolved.size()*sizeof(resolved[0]);const auto output=dev.createBuffer(bd);
    AIVERSE_TEST_CHECK(samples.valid()&&output.valid());
    const bool compose=dev.supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D);
    AIVERSE_TEST_CHECK(compose); // full native fixture must exercise the HDR store, not just capture
    const bool nativeTop=dev.info().backend==gfx::Backend::Metal;
    const auto feathered=compose&&feather?dev.createBuffer(bd):gfx::BufferHandle{};
    AIVERSE_TEST_CHECK(!compose||!feather||feathered.valid());
    gfx::TextureHandle scene{},nativeMeta{},sceneDepth{};
    gfx::TextureReadbackResult sceneRead;
    bool readyScene=!compose;
    if(compose){
        gfx::TextureDesc sceneDesc;sceneDesc.width=65;sceneDesc.height=67;
        sceneDesc.format=gfx::PixelFormat::RGBA16F;sceneDesc.renderTarget=true;sceneDesc.storage=true;
        scene=dev.createTexture(sceneDesc);AIVERSE_TEST_CHECK(scene.valid());
        gfx::TextureDesc depthDesc;depthDesc.width=65;depthDesc.height=67;
        depthDesc.format=gfx::PixelFormat::Depth;depthDesc.renderTarget=true;depthDesc.filter=gfx::Filter::Nearest;
        sceneDepth=dev.createTexture(depthDesc);AIVERSE_TEST_CHECK(sceneDepth.valid());
        const uint32_t mw=localMeta?tile.width:65u,mh=localMeta?tile.height:67u;
        const bool metaTop=localMeta?top:nativeTop;
        std::vector<std::array<float,4>> meta(size_t(mw)*mh);
        for(uint32_t p=0;p<pixels;++p){
            const uint32_t x=(localMeta?0u:tile.x)+p%tile.width,y=(localMeta?0u:tile.y)+p/tile.width;
            // Some otherwise admissible pixels disagree with actual native depth.
            meta[(metaTop?y:mh-1u-y)*mw+x]={p%8u==4u?.5f:.75f,float(p+1),p%4u==1u?1235.f:1234.f,2.f};
        }
        gfx::TextureDesc metaDesc;metaDesc.width=int(mw);metaDesc.height=int(mh);
        metaDesc.format=gfx::PixelFormat::RGBA32F;metaDesc.filter=gfx::Filter::Nearest;metaDesc.data=meta.data();
        nativeMeta=dev.createTexture(metaDesc);AIVERSE_TEST_CHECK(nativeMeta.valid());
    }
    GpuScreenBudget budget{uint64_t(count)*2,2};GpuTileCaptureSubmission captured;
    GpuScreenResolveSubmission submitted;
    std::vector<uint8_t> sampleBytes,pixelBytes;bool readySamples=false,readyPixels=false;
    dev.beginFrame(16,16);
    const TileCaptureKey key{dev.gpuSubmissionFence(),42,65,67,tileId,rate};
    GpuTileRasterCapture base{key,textures[0],textures[1],top};
    GpuTileRasterCapture candidate{key,textures[2],textures[3],top};
    auto wrong=candidate;wrong.key.viewEpoch++;
    AIVERSE_TEST_CHECK(!evaluator.dispatchTileCapture(dev,grid,tile,key,base,wrong,samples,budget,captured));
    wrong=candidate;wrong.rowZeroTop=!top;
    AIVERSE_TEST_CHECK(!evaluator.dispatchTileCapture(dev,grid,tile,key,base,wrong,samples,budget,captured));
    AIVERSE_TEST_CHECK(!captured.valid()&&budget.remainingSamples==uint64_t(count)*2);
    AIVERSE_TEST_CHECK(evaluator.dispatchTileCapture(dev,grid,tile,key,base,candidate,samples,budget,captured));
    auto stale=captured;stale.key.fence++;
    AIVERSE_TEST_CHECK(!evaluator.dispatchCapturedTileResolve(dev,grid,tile,key,stale,output,budget,submitted));
    AIVERSE_TEST_CHECK(evaluator.dispatchCapturedTileResolve(dev,grid,tile,key,captured,output,budget,submitted));
    AIVERSE_TEST_CHECK(submitted.captureKey==key&&submitted.captureSamples==samples);
    AIVERSE_TEST_CHECK(!budget.remainingSamples&&!budget.remainingDispatches);
    if(compose){
        gfx::RenderTargetPassDesc clear;
        clear.colorCount=1;clear.colors[0].texture=scene;
        clear.depth.texture=sceneDepth;clear.clearDepth=.75f;
        clear.colors[0].clearColor[0]=.25f;clear.colors[0].clearColor[1]=.5f;
        clear.colors[0].clearColor[2]=.75f;clear.colors[0].clearColor[3]=1.f;
        AIVERSE_TEST_CHECK(dev.beginRenderTargets(clear));dev.endPass();
        GpuNativeTileTarget target{key,scene,nativeMeta,nativeTop,localMeta,top,sceneDepth};
        if(feather){target.featherPixels=4;target.featheredPixels=feathered;}
        GpuScreenBudget compositionBudget{uint64_t(pixels)*(feather?2u:1u),feather?2u:1u};
        if(feather){
            auto alias=target;alias.featheredPixels=output;
            AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,alias,submitted,compositionBudget));
            GpuScreenBudget shortBudget{pixels,1};
            AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,target,submitted,shortBudget));
        }
        auto invalid=target;invalid.key.viewEpoch++;
        AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,invalid,submitted,compositionBudget));
        invalid=target;invalid.nativeMetadata=scene;
        AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,invalid,submitted,compositionBudget));
        invalid=target;invalid.sceneDepth={};
        AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,invalid,submitted,compositionBudget));
        invalid=target;invalid.sceneDepth=scene;
        AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,invalid,submitted,compositionBudget));
        auto unproven=submitted;unproven.captureKey={};unproven.captureSamples={};
        AIVERSE_TEST_CHECK(!evaluator.dispatchTileComposition(dev,grid,tile,target,unproven,compositionBudget));
        AIVERSE_TEST_CHECK(compositionBudget.remainingSamples==uint64_t(pixels)*(feather?2u:1u)&&
               compositionBudget.remainingDispatches==(feather?2u:1u));
        AIVERSE_TEST_CHECK(evaluator.dispatchTileComposition(dev,grid,tile,target,submitted,compositionBudget));
        AIVERSE_TEST_CHECK(!compositionBudget.remainingSamples&&!compositionBudget.remainingDispatches);
        AIVERSE_TEST_CHECK(dev.readTextureAsync(scene,{},[&](gfx::TextureReadbackResult r){
            sceneRead=std::move(r);readyScene=true;
        }));
    }
    AIVERSE_TEST_CHECK(readFixtureBuffer(dev,samples,expected.size()*sizeof(expected[0]),sampleBytes,readySamples));
    AIVERSE_TEST_CHECK(dev.readBufferAsync(output,resolved.size()*sizeof(resolved[0]),[&](std::vector<uint8_t> bytes){
        pixelBytes=std::move(bytes);readyPixels=true;
    }));
    dev.endFrame();
    for(unsigned frame=0;frame<120&&(!readySamples||!readyPixels||!readyScene);++frame){
        dev.beginFrame(16,16);dev.endFrame();std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    AIVERSE_TEST_CHECK(readySamples&&readyPixels&&readyScene&&dev.gpuHealthy());
    AIVERSE_TEST_CHECK(sampleBytes.size()==expected.size()*sizeof(expected[0])&&pixelBytes.size()==resolved.size()*sizeof(resolved[0]));
    // Preserve the full byte-for-byte oracle and identify the first
    // mismatching record if the real GPU capture differs.
    if(std::memcmp(sampleBytes.data(),expected.data(),sampleBytes.size())!=0){
        for(size_t i=0;i<expected.size();++i){
            if(std::memcmp(sampleBytes.data()+i*sizeof(expected[0]),&expected[i],sizeof(expected[0]))!=0){
                std::fprintf(stderr,"[macro-gpu] capture mismatch: rate=%u tile=%u top=%u local=%u feather=%u record=%zu\n",
                             rate,tileId,unsigned(top),unsigned(localMeta),unsigned(feather),i);
                break;
            }
        }
        AIVERSE_TEST_CHECK(false);
    }
    for(uint32_t p=0;p<pixels;++p){
        ScreenResolvedPixel actual;
        std::memcpy(&actual,pixelBytes.data()+size_t(p)*sizeof(actual),sizeof actual);
        AIVERSE_TEST_CHECK(equalRow(actual.color,resolved[p].color)&&equalRow(actual.depthRange,resolved[p].depthRange));
        for(unsigned i=0;i<4;++i)AIVERSE_TEST_CHECK(actual.masks[i]==resolved[p].masks[i]);
    }
    if(compose){
        AIVERSE_TEST_CHECK(sceneRead.success()&&sceneRead.width==65&&sceneRead.height==67&&
               sceneRead.format==gfx::PixelFormat::RGBA16F&&sceneRead.pixels.size()==65u*67u*8u);
        const std::array<uint16_t,4> untouched{0x3400,0x3800,0x3a00,0x3c00};
        const std::array<uint16_t,4> selected{0x4400,0x4000,0x3c00,0x3c00};
        // Exact FP16 rows for native -> refined at smoothstep(0, .25, .5, .75, 1).
        const std::array<std::array<uint16_t,4>,5> fades{{untouched,
            {0x3ab0,0x39e0,0x3a50,0x3c00},{0x4040,0x3d00,0x3b00,0x3c00},
            {0x42d4,0x3f10,0x3bb0,0x3c00},selected}};
        uint32_t changed=0,partial=0;
        for(uint32_t y=0;y<67;++y)for(uint32_t x=0;x<65;++x){
            const bool inside=x>=tile.x&&x<tile.x+tile.width&&y>=tile.y&&y<tile.y+tile.height;
            const uint32_t p=inside?(y-tile.y)*tile.width+x-tile.x:0;
            const bool eligible=inside&&p%8u==0; // p%8==4 fails native depth agreement
            uint32_t distance=eligible?4u:0u;
            if(eligible&&feather){
                if(tile.x)distance=std::min(distance,x-tile.x);
                if(tile.y)distance=std::min(distance,y-tile.y);
                if(tile.x+tile.width<65)distance=std::min(distance,tile.x+tile.width-1u-x);
                if(tile.y+tile.height<67)distance=std::min(distance,tile.y+tile.height-1u-y);
            }
            std::array<uint16_t,4> actual{};
            std::memcpy(actual.data(),sceneRead.pixels.data()+(size_t(y)*65u+x)*8u,8u);
            if(actual!=fades[distance]){
                std::fprintf(stderr,"[macro-gpu] HDR mismatch: rate=%u tile=%u top=%u local=%u feather=%u x=%u y=%u weightStep=%u actual=%04x,%04x,%04x,%04x expected=%04x,%04x,%04x,%04x\n",
                             rate,tileId,unsigned(top),unsigned(localMeta),unsigned(feather),x,y,distance,
                             unsigned(actual[0]),unsigned(actual[1]),unsigned(actual[2]),unsigned(actual[3]),
                             unsigned(fades[distance][0]),unsigned(fades[distance][1]),unsigned(fades[distance][2]),unsigned(fades[distance][3]));
                AIVERSE_TEST_CHECK(false);
            }
            changed+=uint32_t(distance!=0);partial+=uint32_t(distance>0&&distance<4);
        }
        if(feather){
            AIVERSE_TEST_CHECK(changed>0&&changed<(pixels+7u)/8u&&partial>0);
            std::puts("[macro-gpu] PASS spatial feather");
        }else AIVERSE_TEST_CHECK(changed==(pixels+7u)/8u);
        std::printf("[macro-gpu] PASS guarded HDR composition: %u changed, %u preserved\n",changed,65u*67u-changed);
    }
    AIVERSE_TEST_CHECK(dev.waitForResourceIdle());for(auto t:textures)dev.destroyTexture(t);
    if(compose){dev.destroyTexture(scene);dev.destroyTexture(nativeMeta);dev.destroyTexture(sceneDepth);}
    dev.destroyBuffer(samples);dev.destroyBuffer(output);
    if(feathered.valid())dev.destroyBuffer(feathered);
    std::printf("[macro-gpu] PASS capture %ux%u tile %u orientation %u: %u records\n",rate,rate,tileId,unsigned(top),count);
}
// Execute the same shared Metal/Vulkan BVH traversal used by PBR. Build
// a tiny diagnostic ALR2 wire fixture without Model/runtime linkage.
// The production receipt/packer/slot path is covered by the recording test.
void runReliefRayBatch(gfx::Device& dev){
#if defined(AIVERSE_MACRO_TEST_METAL)
    const char* source=
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n"
        AIVERSE_MSL_GI_BVH_RAYQUERY
        R"MSL(
kernel void cs_main(uint i [[thread_position_in_grid]],device const Tri* tris [[buffer(0)]],
    device const Node* nodes [[buffer(1)]],device const float4* queries [[buffer(2)]],
    device float* result [[buffer(3)]]) {
    if(i>=6u)return;
    float4 a=queries[i*2u],b=queries[i*2u+1u];
    result[i]=traceBvh(a.xyz,b.xyz,a.w,tris,nodes,1u,float2(b.w)).distance;
}
)MSL";
    const auto compute=dev.createCompute({source,nullptr,"MACRO ALR2 Metal ray acceptance"});
#else
    // Four storage buffers, no textures, one small explicit push block.
    // The test executes the exact production GLSL BVH source (not a copy).
    const char* source=R"GLSL(#version 450
#define LUMAWEAVE_ALPHA_VISIBILITY 1
#define LUMAWEAVE_RELIEF_VISIBILITY 1
layout(local_size_x=64) in;
struct Tri { vec4 a,b,c,albedo; };
struct Node { vec4 lo,hi; uvec4 meta; };
layout(set=0,binding=0,std430) readonly buffer Triangles { Tri triangles[]; };
layout(set=0,binding=1,std430) readonly buffer Nodes { Node nodes[]; };
layout(set=0,binding=2,std430) readonly buffer Queries { vec4 queries[]; };
layout(set=0,binding=3,std430) writeonly buffer Results { float result[]; };
layout(push_constant) uniform Params { uvec4 control; } p;
)GLSL"
        AIVERSE_GLSL_LUMA_VK_RAYQUERY
        R"GLSL(
void main(){
    uint i=gl_GlobalInvocationID.x;if(i>=6u)return;
    vec4 a=queries[i*2u],b=queries[i*2u+1u];
    result[i]=lumaReliefHeaderValid()?traceDistance(a.xyz,b.xyz,a.w,p.control.x,vec2(b.w)):-1.0;
}
)GLSL";
    const auto compute=dev.createCompute({nullptr,source,"MACRO ALR2 Vulkan ray acceptance",
        gfx::VulkanComputeLayout::BufferPushConstants});
#endif
    if(!compute.valid())std::fprintf(stderr,"[macro-gpu] ALR2 compile: %s\n",dev.lastError().c_str());
    AIVERSE_TEST_CHECK(compute.valid());
    const auto allocate=[&](size_t size,const void* bytes){
        gfx::BufferDesc b{};b.type=gfx::BufferType::Storage;b.size=size;b.data=bytes;
        return dev.createBuffer(b);
    };
    const auto bits=[](float f){return std::bit_cast<uint32_t>(f);};
    const uint32_t seed=appearanceSeed(71,0);
    const float x=(.35f+.3f*analyticRandom(seed,0,0,1))*.1f;
    const float y=(.35f+.3f*analyticRandom(seed,0,0,2))*.1f;
    const std::array<float4,12> queries{{
        {.2f,.2f,1,.98f},{0,0,-1,0},
        {.2f,.2f,1,.98f},{0,0,-1,.4f},
        {.2f,.2f,-1,2},{0,0,1,0},
        {x,y,1,.99f},{0,0,-1,0},
        {.9f,.9f,1,2},{0,0,-1,0},
        {.2f,.2f,1,2},{0,0,-1,0}}};
    const GiGpuBvhTri procedural{{0,0,0,0},{1,0,0,0},{0,1,0,0},{}};
    const GiGpuBvhTri opaque{{0,0,.03f,0},{1,0,.03f,0},{0,1,.03f,0},{}};
    for(bool composite:{false,true})for(bool mixed:{false,true}){
        // In the mixed case the opaque hit is visited FIRST, closer than
        // the relief base, but behind the positive height or grain hit.
        std::vector<GiGpuBvhTri> tris;
        if(mixed)tris.push_back(opaque);
        tris.push_back(procedural);
        const size_t at=(tris.size()-1u)*12u,d=tris.size()*12u;
        std::vector<uint32_t> words(d+16u+2u,0u);
        if(mixed)words[0]=0xffffffffu;
        words[at]=0xfffffffdu;words[at+3]=bits(1.f);words[at+6]=bits(1.f);words[at+7]=uint32_t(d);
        words[d]=composite?1u:0u;words[d+1]=words[d+2]=2u;
        words[d+3]=uint32_t(d+16u);words[d+4]=words[d+5]=bits(1.f);
        words[d+6]=bits(composite?.05f:.04f);words[d+7]=composite?1u:0u;
        if(composite){
            words[d+8]=seed;words[d+9]=bits(.1f);words[d+10]=words[d+11]=bits(.08f);
            words[d+12]=bits(.04f);words[d+13]=words[d+14]=bits(1.f);words[d+15]=8u;
            // 0xB333 = positive height ~.02m for bound .05.
            words[d+16]=words[d+17]=0x33b333b3u;
        }else{words[d+15]=4u;words[d+16]=0xffffffffu;words.resize(d+17u);}
        std::vector<GiGpuBvhNode> nodes(2u+(words.size()+3u)/4u);
        nodes[0].lo={0,0,0,0};nodes[0].hi={1,1,mixed?.03f:0.f,0};
        nodes[0].meta={0,0,0,uint32_t(tris.size())};
        nodes[1].meta={0x414c5232u,uint32_t(tris.size()),0,uint32_t(words.size())};
        nodes[1].lo.x=composite?.1f:.08f;
        for(size_t i=0;i<words.size();++i)nodes[2+i/4u].meta[i%4u]=words[i];
        const auto tri=allocate(tris.size()*sizeof(GiGpuBvhTri),tris.data());
        const auto node=allocate(nodes.size()*sizeof(nodes[0]),nodes.data());
        const auto input=allocate(sizeof queries,queries.data());
        const auto output=allocate(6*sizeof(float),nullptr);
        AIVERSE_TEST_CHECK(tri.valid()&&node.valid()&&input.valid()&&output.valid());
        bool ready=false;std::vector<uint8_t> result;
        dev.beginFrame(16,16);
        AIVERSE_TEST_CHECK(dev.beginCompute(compute));
        dev.setComputeBuffer(0,tri);dev.setComputeBuffer(1,node);
        dev.setComputeBuffer(2,input);dev.setComputeBuffer(3,output);
#if defined(AIVERSE_MACRO_TEST_VULKAN)
        const std::array<uint32_t,4> params{1,0,0,0};
        dev.setComputeUniforms(params.data(),sizeof params);
        AIVERSE_TEST_CHECK(dev.dispatchChecked(6));
#else
        dev.dispatch(6);AIVERSE_TEST_CHECK(dev.computeDispatchSucceeded());
#endif
        dev.endCompute();
        AIVERSE_TEST_CHECK(readFixtureBuffer(dev,output,6*sizeof(float),result,ready));
        dev.endFrame();
        for(unsigned frame=0;frame<120&&!ready;++frame){
            dev.beginFrame(16,16);dev.endFrame();std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        AIVERSE_TEST_CHECK(ready&&result.size()==6*sizeof(float)&&dev.gpuHealthy());
        std::array<float,6> actual{};std::memcpy(actual.data(),result.data(),result.size());
        AIVERSE_TEST_CHECK(std::abs(actual[1]-(mixed?.97f:.98f))<1e-5f&&std::abs(actual[2]-1.f)<1e-5f&&
            std::abs(actual[4]-2.f)<1e-5f);
        if(!composite)AIVERSE_TEST_CHECK(std::abs(actual[0]-.96f)<1e-5f&&std::abs(actual[5]-.96f)<1e-5f);
        else AIVERSE_TEST_CHECK(std::abs(actual[3]-.95f)<1e-5f);
        AIVERSE_TEST_CHECK(dev.waitForResourceIdle());
        for(auto h:{tri,node,input,output})dev.destroyBuffer(h);
    }
    dev.destroyCompute(compute);
    // Compile the actual checked PBR permutation as well, not only the
    // isolated ray query kernel. Dispatch uses the real post producer.
#if defined(AIVERSE_MACRO_TEST_METAL)
    const auto pbr=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF,nullptr,"MACRO ALR2 PBR compile"});
#else
    const auto pbr=dev.createCompute({nullptr,luma_vk::kDirectPbrRelief,"MACRO ALR2 PBR compile"});
#endif
    AIVERSE_TEST_CHECK(pbr.valid());dev.destroyCompute(pbr);
#if defined(AIVERSE_MACRO_TEST_METAL)
    const auto statusPbr=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_RELIEF_STATUS,nullptr,"MACRO ALR2 status PBR compile"});
#else
    const auto statusPbr=dev.createCompute({nullptr,luma_vk::kDirectPbrReliefStatus,"MACRO ALR2 status PBR compile"});
#endif
    AIVERSE_TEST_CHECK(statusPbr.valid());dev.destroyCompute(statusPbr);
    std::puts("[macro-gpu] ALR2 continuous/composite native ray fixture PASS");
}
void runTerrainReliefRayBatch(gfx::Device& dev){
#if defined(AIVERSE_MACRO_TEST_METAL)
    const char* source=
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "#define LUMAWEAVE_ALPHA_VISIBILITY 1\n#define LUMAWEAVE_RELIEF_VISIBILITY 1\n"
        "#define LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY 1\n"
        AIVERSE_MSL_GI_BVH_RAYQUERY
        R"MSL(
kernel void cs_main(uint i [[thread_position_in_grid]],device const Tri* tris [[buffer(0)]],
    device const Node* nodes [[buffer(1)]],device const float4* queries [[buffer(2)]],
    device float* result [[buffer(3)]]) {
    if(i>=11u)return;
    float4 a=queries[i*2u],b=queries[i*2u+1u];
    result[i]=traceBvh(a.xyz,b.xyz,a.w,tris,nodes,1u,float2(b.w)).distance;
}
)MSL";
    const auto compute=dev.createCompute({source,nullptr,"MACRO ALR3 Metal terrain ray acceptance"});
#else
    // Same exact production traversal, with the isolated four-buffer
    // layout. Refit status uses the physical service node after the root.
#define AIVERSE_ALR3_FIXTURE_GLSL_HEADER R"GLSL(
#define LUMAWEAVE_ALPHA_VISIBILITY 1
#define LUMAWEAVE_RELIEF_VISIBILITY 1
#define LUMAWEAVE_TERRAIN_RELIEF_VISIBILITY 1
layout(local_size_x=64) in;
struct Tri { vec4 a,b,c,albedo; };
struct Node { vec4 lo,hi; uvec4 meta; };
layout(set=0,binding=0,std430) readonly buffer Triangles { Tri triangles[]; };
layout(set=0,binding=1,std430) readonly buffer Nodes { Node nodes[]; };
layout(set=0,binding=2,std430) readonly buffer Queries { vec4 queries[]; };
layout(set=0,binding=3,std430) writeonly buffer Results { float result[]; };
layout(push_constant) uniform Params { uvec4 control; } p;
)GLSL"
#define AIVERSE_ALR3_FIXTURE_GLSL_MAIN R"GLSL(
void main(){
    uint i=gl_GlobalInvocationID.x;if(i>=11u)return;
    vec4 a=queries[i*2u],b=queries[i*2u+1u];
    result[i]=traceDistance(a.xyz,b.xyz,a.w,p.control.x,vec2(b.w));
}
)GLSL"
    const char* source="#version 450\n" AIVERSE_ALR3_FIXTURE_GLSL_HEADER
        AIVERSE_GLSL_LUMA_VK_RAYQUERY AIVERSE_ALR3_FIXTURE_GLSL_MAIN;
    const char* statusSource="#version 450\n#define LUMAWEAVE_GPU_CASTER_STATUS 1\n"
        AIVERSE_ALR3_FIXTURE_GLSL_HEADER AIVERSE_GLSL_LUMA_VK_RAYQUERY AIVERSE_ALR3_FIXTURE_GLSL_MAIN;
#undef AIVERSE_ALR3_FIXTURE_GLSL_HEADER
#undef AIVERSE_ALR3_FIXTURE_GLSL_MAIN
    const auto compute=dev.createCompute({nullptr,source,"MACRO ALR3 Vulkan terrain ray acceptance",
        gfx::VulkanComputeLayout::BufferPushConstants});
    const auto statusCompute=dev.createCompute({nullptr,statusSource,"MACRO ALR3 Vulkan status ray acceptance",
        gfx::VulkanComputeLayout::BufferPushConstants});
    AIVERSE_TEST_CHECK(statusCompute.valid());
#endif
    if(!compute.valid())std::fprintf(stderr,"[macro-gpu] ALR3 compile: %s\n",dev.lastError().c_str());
    AIVERSE_TEST_CHECK(compute.valid());
    const auto allocate=[&](size_t size,const void* bytes){
        gfx::BufferDesc b{};b.type=gfx::BufferType::Storage;b.size=size;b.data=bytes;
        return dev.createBuffer(b);
    };
    using Variant=aiverse::render::test::TerrainRayFixtureVariant;
    const auto run=[&](Variant variant,gfx::ComputeHandle pipeline,bool statusGate=false,
                       uint32_t statusWord=0x80000000u,bool truncated=false){
        auto fixture=aiverse::render::test::makeTerrainRayFixture(variant);
        AIVERSE_TEST_CHECK(fixture.expected.size()==11u&&fixture.queries.size()==22u);
        if(statusGate){
            GiGpuBvhNode status{};status.meta[0]=statusWord;
            fixture.nodes.insert(fixture.nodes.begin()+1,status);
        }
        // Keep the declared payload length, but physically remove data.
        // Vulkan must reject before any relative sidecar load.
        if(truncated)fixture.nodes.resize(statusGate?3u:2u);
        if(truncated||(statusGate&&statusWord!=0x80000000u))
            for(size_t i=0;i<fixture.expected.size();++i)fixture.expected[i]=fixture.queries[i*2u].w;
        const auto tri=allocate(fixture.triangles.size()*sizeof(GiGpuBvhTri),fixture.triangles.data());
        const auto node=allocate(fixture.nodes.size()*sizeof(GiGpuBvhNode),fixture.nodes.data());
        const auto input=allocate(fixture.queries.size()*sizeof(float4),fixture.queries.data());
        const auto output=allocate(fixture.expected.size()*sizeof(float),nullptr);
        AIVERSE_TEST_CHECK(tri.valid()&&node.valid()&&input.valid()&&output.valid());
        bool ready=false;std::vector<uint8_t> result;
        dev.beginFrame(16,16);
        AIVERSE_TEST_CHECK(dev.beginCompute(pipeline));
        dev.setComputeBuffer(0,tri);dev.setComputeBuffer(1,node);
        dev.setComputeBuffer(2,input);dev.setComputeBuffer(3,output);
#if defined(AIVERSE_MACRO_TEST_VULKAN)
        const std::array<uint32_t,4> params{1,0,0,0};
        dev.setComputeUniforms(params.data(),sizeof params);
        AIVERSE_TEST_CHECK(dev.dispatchChecked(uint32_t(fixture.expected.size())));
#else
        dev.dispatch(uint32_t(fixture.expected.size()));AIVERSE_TEST_CHECK(dev.computeDispatchSucceeded());
#endif
        dev.endCompute();
        AIVERSE_TEST_CHECK(readFixtureBuffer(dev,output,fixture.expected.size()*sizeof(float),result,ready));
        dev.endFrame();
        for(unsigned frame=0;frame<120&&!ready;++frame){
            dev.beginFrame(16,16);dev.endFrame();std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        AIVERSE_TEST_CHECK(ready&&result.size()==fixture.expected.size()*sizeof(float)&&dev.gpuHealthy());
        for(size_t i=0;i<fixture.expected.size();++i){
            float actual=0;std::memcpy(&actual,result.data()+i*sizeof(float),sizeof actual);
            // The complete bounded interval path deliberately accepts a
            // witness within its conservative root envelope, not exact root.
            const float tolerance=i==6?.0003f:.00002f;
            if(!std::isfinite(actual)||std::abs(actual-fixture.expected[i])>tolerance)
                std::fprintf(stderr,"[macro-gpu] ALR3 variant %u status gate %u status %08x truncated %u query %zu: %.9g != %.9g\n",
                    unsigned(variant),unsigned(statusGate),unsigned(statusWord),unsigned(truncated),i,
                    double(actual),double(fixture.expected[i]));
            AIVERSE_TEST_CHECK(std::isfinite(actual)&&std::abs(actual-fixture.expected[i])<=tolerance);
        }
        AIVERSE_TEST_CHECK(dev.waitForResourceIdle());
        for(auto h:{tri,node,input,output})dev.destroyBuffer(h);
    };
    for(auto variant:{Variant::Contrast,Variant::PaintOnly,Variant::MissingContrast,Variant::BadHeightOffset,Variant::BadMagic})
        run(variant,compute);
#if defined(AIVERSE_MACRO_TEST_VULKAN)
    // Accepted, incomplete, explicitly invalid, and completed-but-invalid
    // status words. Also exercise truncated sorted and status SSBO tails.
    run(Variant::Contrast,statusCompute,true);
    for(uint32_t invalid:{0u,1u,0x80000001u})run(Variant::Contrast,statusCompute,true,invalid);
    run(Variant::Contrast,compute,false,0u,true);
    run(Variant::Contrast,statusCompute,true,0x80000000u,true);
    dev.destroyCompute(statusCompute);
#endif
    dev.destroyCompute(compute);
#if defined(AIVERSE_MACRO_TEST_METAL)
    const auto pbr=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF,nullptr,"MACRO ALR3 PBR compile"});
    const auto status=dev.createCompute({AIVERSE_MSL_LUMAWEAVE_SCREEN_PBR_TERRAIN_RELIEF_STATUS,nullptr,"MACRO ALR3 status PBR compile"});
#else
    const auto pbr=dev.createCompute({nullptr,luma_vk::kDirectPbrTerrainRelief,"MACRO ALR3 PBR compile"});
    const auto status=dev.createCompute({nullptr,luma_vk::kDirectPbrTerrainReliefStatus,"MACRO ALR3 status PBR compile"});
#endif
    AIVERSE_TEST_CHECK(pbr.valid()&&status.valid());dev.destroyCompute(pbr);dev.destroyCompute(status);
    std::puts("[macro-gpu] native ALR3 MACRO2/MACRO3 terrain mixed ray fixture PASS");
}
} // namespace

// PlatformMac.mm owns main() in the production runtime archive.
// Match the native macOS host contract; Vulkan remains standalone.
#if defined(AIVERSE_MACRO_TEST_METAL)
int aiverseMain(int, char**){
#else
int main(){
#endif
    // CTest normally truncates successful test output at 1024 bytes.
    // Preserve all per-case native evidence in its JUnit report.
    std::puts("CTEST_FULL_OUTPUT");
    std::unique_ptr<gfx::Device> dev;
#if defined(AIVERSE_MACRO_TEST_METAL)
    dev=gfx::createMetalDevice(nullptr);
    if(!dev||dev->info().backend!=gfx::Backend::Metal||!dev->supportsCompute()){
        std::fprintf(stderr,"[macro-gpu] real Metal compute unavailable\n");return 2;
    }
#elif defined(AIVERSE_MACRO_TEST_VULKAN)
    std::string error;
    dev=gfx::createVulkanDevice({},&error);
    if(!dev||dev->info().backend!=gfx::Backend::Vulkan||!dev->supportsCompute()){
        std::fprintf(stderr,"[macro-gpu] Vulkan compute unavailable: %s\n",error.c_str());return 77;
    }
#else
#error "Choose the native MACRO GPU backend"
#endif
    std::printf("[macro-gpu] device: %s\n",dev->info().name.c_str());
    if(!dev->supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D)){
        std::fprintf(stderr,"[macro-gpu] full native fixture unavailable: storage RGBA16F required\n");
#if defined(AIVERSE_MACRO_TEST_VULKAN)
        return 77; // an explicit skip; strict acceptance rejects it
#else
        return 2;
#endif
    }
    RenderDeviceLifetime life(*dev);
    runReliefRayBatch(*dev);
    runTerrainReliefRayBatch(*dev);
    GpuScreenEvaluator evaluator;
    if(!evaluator.init(*dev,life.lease())){
        std::fprintf(stderr,"[macro-gpu] native shader compilation failed: %s\n",dev->lastError().c_str());
        return 1;
    }
    ScreenConfig c;c.width=3840;c.height=2160;
    runBatch(*dev,evaluator,c,16,"4K macro3 tail");
    c.width=5;c.height=3;c.detail=DetailLevel::Macro1;
    runBatch(*dev,evaluator,c,6,"odd viewport clipped footprints");
    c.width=c.height=maxScreenDimension;c.detail=DetailLevel::Macro3;
    c.samplesPerAxis=4;c.sampleBudget=maxScreenSamples;
    runBatch(*dev,evaluator,c,16,"uint32 maximum sample ID");
    AIVERSE_TEST_CHECK(evaluator.initResolve(*dev,life.lease()));
    for(uint32_t rate:{1u,2u,4u})runResolveBatch(*dev,evaluator,rate);
    for(uint32_t rate:{2u,4u}){
        runResolveBatch(*dev,evaluator,rate,4); // 32x32 interior, row stride != width
        runResolveBatch(*dev,evaluator,rate,8); // clipped 1x3 edge
    }
    // Name the failing stage and the backend's reason (pipeline compile, layout
    // or device limit) instead of a bare CHECK, so a device-only failure is diagnosable.
    const auto initStage=[&](const char* stage,bool ok){
        if(!ok)std::fprintf(stderr,"[macro-gpu] %s init failed: %s\n",stage,dev->lastError().c_str());
        AIVERSE_TEST_CHECK(ok);
    };
    initStage("tile capture",evaluator.initTileCapture(*dev,life.lease()));
    initStage("tile composition",evaluator.initTileComposition(*dev,life.lease()));
    initStage("tile feather",evaluator.initTileFeather(*dev,life.lease()));
    for(uint32_t rate:{2u,4u})for(bool top:{false,true}){
        runCaptureBatch(*dev,evaluator,rate,4,top);
        runCaptureBatch(*dev,evaluator,rate,8,top);
        runCaptureBatch(*dev,evaluator,rate,8,top,true); // clipped local native metadata, independent orientation
        runCaptureBatch(*dev,evaluator,rate,4,top,true,true); // exact native-colour spatial fade
    }
    AIVERSE_TEST_CHECK(evaluator.shutdown(*dev));life.retire();
    std::puts("[macro-gpu] real device screen point evaluation parity PASS");
    // All comparisons above are assertion-enabled even in Release.
    // Uploaded attachment/compute fixtures, NOT scene raster replay.
    std::puts("[macro-gpu] full native fixture PASS");
    return 0;
}
