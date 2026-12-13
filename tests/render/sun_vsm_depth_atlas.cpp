// CPU/mock-RHI contract. This is not a real backend pixel test.
#include "engine/render/SunShadowDepthAtlas.h"
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace aiverse::gfx;
using namespace aiverse::render;
namespace {
void require(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
bool same(Rect a,Rect b) { return a.x==b.x&&a.y==b.y&&a.w==b.w&&a.h==b.h; }

class Mock final : public Device {
public:
    DeviceInfo info_{Backend::Metal,true,true,"mock"};
    std::string err="mock rejection";
    uint64_t submitted=1,completed=0;
    uint32_t next=1;
    TextureHandle depth,table;
    PipelineHandle clearPipe;
    Rect viewport,scissor;
    bool inPass=false,available=true,failPass=false,failTable=false,failClear=false;
    int creates=0,destroys=0,clears=0,loads=0,rectClears=0,draws=0,uploadCalls=0;
    std::vector<Rect> cleared;
    const DeviceInfo& info()const override{return info_;}
    const std::string& lastError()const override{return err;}
    uint64_t gpuSubmissionFence()const override{return submitted;}
    uint64_t gpuCompletedFence()const override{return completed;}
    bool supportsRenderTargetPasses()const override{return available;}
    bool supportsPersistentDepthAtlas()const override{return available;}
    bool supportsTextureDimension(TextureDimension)const override{return true;}
    BufferHandle createBuffer(const BufferDesc& d)override{
        require(d.data&&d.size,"immutable clear buffer");++creates;return {next++};
    }
    void updateBuffer(BufferHandle,const void*,size_t,size_t)override{}
    void destroyBuffer(BufferHandle h)override{if(h.valid())++destroys;}
    TextureHandle createTexture(const TextureDesc& d)override{
        require(validateTextureDesc(d)==TextureDescError::None,"valid atlas/table texture");
        TextureHandle h{next++};++creates;
        if(d.format==PixelFormat::Depth){
            require(d.renderTarget&&d.dimension==TextureDimension::Texture2D&&d.width==256&&d.height==128,
                    "one depth atlas for 2 pages");
            depth=h;
        }else{
            require(d.format==PixelFormat::RGBA8&&d.dimension==TextureDimension::Texture2DArray&&
                    d.arrayLayers==kSunVsmLevels&&!d.data,"shared table with explicit initialization");
            table=h;
        }
        return h;
    }
    void updateTexture(TextureHandle,int,int,int,int,const void*,int)override{}
    void destroyTexture(TextureHandle h)override{if(h.valid())++destroys;}
    bool updateTextureRegion(TextureHandle h,const TextureUploadDesc& d)override{
        require(!inPass&&h==table&&d.width==128&&d.data&&d.arrayLayer<kSunVsmLevels,
                "ordered table upload outside pass");
        ++uploadCalls;return !failTable;
    }
    ShaderHandle createShader(const ShaderDesc& d)override{
        require(d.glslVertex&&d.glslFragment&&d.msl&&d.requireLinkedProgram,"clear shader twins");
        ++creates;return {next++};
    }
    void destroyShader(ShaderHandle h)override{if(h.valid())++destroys;}
    PipelineHandle createPipeline(const PipelineDesc& d)override{
        require(d.depthAlwaysWrite&&d.depthOnly&&d.depthWrite&&d.depthTest&&!d.colorWrite,
                "explicit depth overwrite");
        ++creates;clearPipe={next++};return clearPipe;
    }
    void destroyPipeline(PipelineHandle h)override{if(h.valid())++destroys;}
    void beginFrame(int,int)override{}
    void endFrame()override{}
    void beginPass(const PassDesc&)override{throw std::runtime_error("unchecked pass forbidden");}
    bool beginRenderTargets(const RenderTargetPassDesc& d)override{
        require(!inPass&&d.colorCount==0&&d.depth.texture==depth&&d.requireLinkedPrograms,
                "checked depth-only pass");
        if(failPass)return false;
        inPass=true;
        if(d.depth.clear)++clears;else ++loads;
        return true;
    }
    void endPass()override{require(inPass,"open depth pass");inPass=false;}
    void setViewport(const Rect& r)override{viewport=r;}
    void setScissor(const Rect& r)override{scissor=r;}
    void setPipeline(PipelineHandle)override{}
    bool setPipelineChecked(PipelineHandle p)override{return inPass&&p==clearPipe;}
    void setVertexBuffer(BufferHandle,size_t)override{}
    void setIndexBuffer(BufferHandle,size_t)override{}
    void setTexture(int,TextureHandle)override{}
    void setUniforms(int,const void*,size_t)override{}
    void draw(uint32_t,uint32_t)override{}
    void drawIndexed(uint32_t,uint32_t,int32_t,uint32_t)override{}
    bool drawIndexedChecked(uint32_t n,uint32_t,int32_t,uint32_t,bool canonical)override{
        require(inPass&&n==3&&canonical&&same(viewport,scissor)&&scissor.w==128&&scissor.h==128,
                "checked triangle clears only tile");
        ++rectClears;cleared.push_back(scissor);
        return !failClear;
    }
};

void layout() {
    const auto max=SunVsmAtlasLayout::make(4096);
    require(max.valid()&&max.width()==8192&&max.height()==8192&&
            max.depthBytes()==size_t(256)*1024*1024,"fixed maximum pool estimate");
    require(!SunVsmAtlasLayout::make(0).valid()&&!SunVsmAtlasLayout::make(4097).valid()&&
            !max.pageRect(4096).w,"bounds");
    const auto r=max.pageRect(4095);
    require(r.x==8064&&r.y==8064,"last page address");
    const auto b=sunVsmRasterBounds({0,-1,2});
    require(b.valid()&&b.minX<0&&b.maxX==0&&b.minY==2*sunVsmPageSpan(0),"signed light-plane extent");
}

void lifecycle() {
    Mock gpu;
    SunShadowDepthAtlas owner;
    require(owner.initialize(gpu,2),"allocate atlas once");
    const int created=gpu.creates;
    const auto frame=SunVsmFrame::at(0,0,1);
    const auto a=frame.pageAt(0.1,0.1,0),b=frame.pageAt(1.0,0.1,0),c=frame.pageAt(3.0,0.1,0);
    std::vector<SunVsmRequest> req{{a,10},{b,5}};
    auto draw=[&](Device&,const SunVsmRasterPage& p) {
        require(gpu.inPass&&same(p.rect,gpu.scissor)&&same(p.rect,gpu.viewport)&&p.lightPlane.valid(),
                "caster callback page scope");
        ++gpu.draws;return true;
    };
    auto bind=owner.update(frame,req,2,{},false,draw);
    require(!bind.valid()&&owner.stats().pagesRendered==2&&owner.stats().pendingPages==2&&
            owner.stats().residentPages==0&&gpu.clears==1&&gpu.rectClears==0,
            "first batch pending until actual completion");
    require(!owner.update(frame,req,2,{},false,draw).valid()&&gpu.draws==2,"no second update same GPU frame");
    gpu.submitted=2;
    require(!owner.update(frame,req,2,{},false,draw).valid()&&gpu.draws==2,
            "elapsed frame is not completion");
    gpu.submitted=3;gpu.completed=1;
    bind=owner.update(frame,req,2,{},false,draw);
    require(bind.valid()&&owner.stats().pagesPublished==2&&owner.stats().residentPages==2&&
            owner.stats().pagesRendered==0&&gpu.clears==1&&gpu.loads==0,
            "actual fence publishes; static scene no atlas pass");
    const int uploads=gpu.uploadCalls;
    gpu.submitted=4;gpu.completed=3;
    bind=owner.update(SunVsmFrame::at(1,0,1),req,2,{},false,draw);
    require(bind.valid()&&gpu.draws==2&&gpu.uploadCalls==uploads,"pan with overlapping pages no writes");

    gpu.submitted=5;
    req={{a,100},{c,99}};
    bind=owner.update(frame,req,1,{},false,draw);
    require(bind.valid()&&owner.stats().pagesRendered==1&&owner.stats().pendingPages==1&&
            gpu.clears==1&&gpu.loads==1&&gpu.rectClears==1,
            "eviction renders just newly visible tile without clearing resident atlas");
    const auto bc=sunVsmRasterBounds(c);
    std::vector<SunVsmCasterChange> changes{{bc,bc}};
    gpu.submitted=6;gpu.completed=5;
    gpu.failClear=true;
    bind=owner.update(frame,req,1,changes,false,draw);
    require(bind.valid()&&owner.stats().pagesPublished==0&&owner.stats().pagesFailed==1&&
            owner.stats().pendingPages==1,"dirty pending completion rejected; failed clear stays pending");
    gpu.failClear=false;
    gpu.submitted=7;gpu.completed=6;
    gpu.failTable=true;
    // Invalidate the remaining resident too; table update failure must not
    // expose stale mappings even though the depth texture still exists.
    bind=owner.update(frame,req,1,{},true,draw);
    require(!bind.valid()&&!owner.stats().tableReady,"partial table upload fails closed");
    gpu.failTable=false;
    gpu.submitted=8;gpu.completed=7;
    bind=owner.update(frame,req,1,{},false,draw);
    require(bind.valid()&&owner.stats().tableReady&&gpu.creates==created,"retry table; fixed allocation");
    gpu.completed=8;
    owner.releaseAfterIdle();
    require(!owner.ready()&&gpu.creates==gpu.destroys&&
            gpu.acquireGpuAllocationBudget()->stats().active==0,"explicit idle release and budget balance");
}
void rejectUnsupported() {
    Mock gpu;gpu.available=false;
    SunShadowDepthAtlas owner;
    require(!owner.initialize(gpu,2)&&gpu.creates==0,"unsupported no allocation");
}
}
int main() {
    try {layout();lifecycle();rejectUnsupported();}
    catch(const std::exception& e){std::fprintf(stderr,"Sun VSM atlas contract FAILED: %s\n",e.what());return 1;}
    std::puts("Sun VSM atlas mock contract: OK");return 0;
}
