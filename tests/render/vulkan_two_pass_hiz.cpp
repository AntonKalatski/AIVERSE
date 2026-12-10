#include "engine/render/GpuTwoPassOcclusion.h"
#include "engine/gfx/vulkan/Vulkan.h"
#include "engine/gfx/vulkan/VkShaderCompiler.h"
#include <cstdio>
#include <cstring>
using namespace aiverse;
using namespace aiverse::render;

int main() {
    std::string error;
    for(const auto* src:{occlusion_vk::depth().c_str(),occlusion_vk::filter().c_str()}){
        std::vector<uint32_t> code;
        if(!gfx::vk::compileComputeProgram(src,code,error)){
            std::fprintf(stderr,"Hi-Z GLSL: %s\n",error.c_str());
            return 1;
        }
    }
    std::puts("PASS Vulkan Hi-Z shader compilation");
    auto device=gfx::createVulkanDevice(gfx::VulkanWindow{},&error);
    if(!device){std::printf("SKIP Vulkan: %s\n",error.c_str());return 77;}
    auto& d=*device;
    if(!GpuDrawPolicy{}.available(d)||!d.supportsStorageTexture(gfx::PixelFormat::R32F,gfx::TextureDimension::Texture2D))
        {std::puts("SKIP indirect or R32F unsupported");return 77;}
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"Hi-Z failure line %d: %s: %s\n",__LINE__,#x,d.lastError().c_str());return 1;} } while(0)
    GpuSceneDrawCommands commands;
    GpuTwoPassOcclusion hz;
    std::vector<GpuPrimitiveDrawRecord> records(5);
    for(auto& r:records){
        mat4 m;
        std::memcpy(r.world,m.m,sizeof(m.m));
        r.boundsMin[0]=r.boundsMin[1]=-.3f;
        r.boundsMax[0]=r.boundsMax[1]=.3f;
        r.boundsMin[2]=.6f;r.boundsMax[2]=.8f;
        r.enabled=1;r.command={6,1,12,9,0};
    }
    records[1].boundsMin[2]=-.5f;
    records[2].boundsMin[2]=-1.1f;
    records[3].enabled=0;
    records[4].boundsMin[2]=.00001f;
    const GpuLodLevel levels[]={{12,6,50},{6,6,16.5f},{0,6,8}};
    records.push_back(records.front());
    for(int i:{0,5}){
        auto& r=records[i];
        r.lodEnabled=1;r.lodPart=i?2:1;r.lodMaxPixels=50.f;r.lodCount=3;
        r.lodFadeWidth=.15f;r.lodError=r.lodScale=1.f;
        r.lodAlternate={6,1,6,9,0};
    }
    gfx::TextureDesc td{};
    td.width=33;td.height=17;td.renderTarget=true;td.format=gfx::PixelFormat::Depth;
    td.filter=gfx::Filter::Nearest;
    auto depth=d.createTexture(td);
    td.format=gfx::PixelFormat::RGBA8;
    auto color=d.createTexture(td);
    CHECK(depth.valid()&&color.valid());
    gfx::TextureInfo info{};
    CHECK(d.textureInfo(depth,info));
    if(!info.depthReplay){std::puts("SKIP depth replay unavailable");return 77;}
    for(int frame=0;frame<5;++frame){
        CHECK(d.beginOffscreenFrame());
        size_t slot=0;
        CHECK(commands.prepare(d,records,mat4{},d.frameSerial(),&slot,td.width,td.height,levels));
        CHECK(hz.begin(d,commands,slot,records.size(),mat4{},td.width,td.height));
        auto early=hz.early();
        gfx::PassDesc pass{};
        pass.colorTarget=color;pass.depthTarget=depth;
        pass.clearDepth=frame==2?1.f:.5f;
        d.beginPass(pass);
        d.endPass();
        auto late=hz.finish(d,frame==4?gfx::TextureHandle{}:depth);
        d.endFrame();
        CHECK(d.waitForResourceIdle()&&d.gpuHealthy());
        if(!frame){CHECK(!early.valid()&&!late.valid());continue;}
        gfx::DrawIndexedIndirectCommand a[6]{},b[6]{};
        CHECK(d.readBuffer(early,a,sizeof a)&&d.readBuffer(late,b,sizeof b));
        CHECK(a[0].instanceCount==(frame==3));
        CHECK(b[0].instanceCount==(frame==2||frame==4));
        CHECK(a[0].firstIndex==12&&b[0].baseVertex==9&&b[0].indexCount==6);
        CHECK(a[5].instanceCount==a[0].instanceCount&&b[5].instanceCount==b[0].instanceCount);
        CHECK(a[5].firstIndex==6&&b[5].firstIndex==6);
        CHECK(a[0].firstInstance==9&&b[5].firstInstance==26);
        for(int i:{1,2,4})CHECK(a[i].instanceCount==1&&b[i].instanceCount==0);
        CHECK(!a[3].instanceCount&&!b[3].instanceCount);
    }
    hz.releaseAfterIdle(d);commands.release(d);
    d.destroyTexture(depth);d.destroyTexture(color);
    std::puts("PASS Vulkan two-pass Hi-Z: 33x17, both middle LOD slots of four levels, hidden, disocclusion, bias, clip crossing, depth loss");
}
