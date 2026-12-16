// Native production renderer + LENS snapshot/pool + PRISMA regression.
// A/B uses the same scene, view identities and frozen presentation time.
// Requires an actual GLES3 context; opt-in CTest must not silently skip.
#include "engine/gfx/Gfx.h"
#include "engine/view/CameraModelSnapshot.h"
#include "engine/render/RenderTargetPool.h"
#include "engine/render/Prisma.h"
#include "engine/render/PrismaData.h"
#include "engine/data/Json.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
namespace {
void require(bool ok,const char* why,const gfx::Device* d=nullptr) {
    if(!ok)throw std::runtime_error(std::string(why)+(d?": "+d->lastError():""));
}
struct Context {
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    bool init() {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY||!eglInitialize(display,nullptr,nullptr)||
           !eglBindAPI(EGL_OPENGL_ES_API)) return false;
        const EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,0x40,EGL_NONE};
        EGLConfig config=nullptr; EGLint count=0;
        if(!eglChooseConfig(display,ca,&config,1,&count)||count<1) return false;
        const EGLint sa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
        surface=eglCreatePbufferSurface(display,config,sa);
        const EGLint attrs[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,attrs);
        return surface!=EGL_NO_SURFACE&&context!=EGL_NO_CONTEXT&&
            eglMakeCurrent(display,surface,surface,context);
    }
    ~Context() {
        if(display==EGL_NO_DISPLAY) return;
        eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
        if(surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
        eglTerminate(display);
    }
};

struct Image { int w=0,h=0;std::vector<uint8_t> pixels; };
struct View { uint64_t id;int w,h;float yaw; };
constexpr std::array<View,3> initial{{{1,160,120,0.f},{2,160,120,0.f},{3,160,120,1.1f}}};
constexpr std::array<View,3> resized{{{1,160,120,0.f},{2,127,65,0.f},{3,160,120,1.1f}}};
struct Result { std::array<std::array<Image,3>,2> views; };
Mesh floorMesh(gfx::Device& d) {
    MeshBuilder b;
    b.color(rgba(180,120,65)).box({0,-1.2f,0},{14,.3f,14});
    b.color(rgba(65,180,90)).box({-2,-.25f,0},{1.6f,2.f,2.f});
    b.color(rgba(220,60,30)).box({2,-.4f,1},{1.1f,1.8f,1.1f});
    return b.upload(d);
}
Mesh waterMesh(gfx::Device& d) {
    MeshBuilder b;
    b.quad({-5,0,-5},{-5,0,5},{5,0,5},{5,0,-5});
    return b.upload(d);
}
void release(gfx::Device& d,Mesh m){d.destroyBuffer(m.vb);d.destroyBuffer(m.ib);}
size_t difference(const Image& a,const Image& b) {
    require(a.w==b.w&&a.h==b.h&&a.pixels.size()==b.pixels.size(),"matching capture dimensions");
    size_t n=0;for(size_t i=0;i<a.pixels.size();i+=4)
        if(a.pixels[i]!=b.pixels[i]||a.pixels[i+1]!=b.pixels[i+1]||a.pixels[i+2]!=b.pixels[i+2])++n;
    return n;
}
void visible(const Image& a) {
    require(a.pixels.size()==size_t(a.w)*size_t(a.h)*4,"complete pixel payload");
    size_t n=0;for(size_t i=0;i<a.pixels.size();i+=4)
        if(a.pixels[i]!=a.pixels[0]||a.pixels[i+1]!=a.pixels[1]||a.pixels[i+2]!=a.pixels[2])++n;
    require(n>100,"nonuniform scene");
}
Result run(gfx::Device& d,bool native,bool hdr,const Mesh& ground,const Mesh& water,bool atlas=false) {
    setenv("AIVERSE_NEREID_RIPPLE_ATLAS",atlas?"1":"0",1);
    Renderer3D r;Prisma post;CameraRenderTargetPool targets;CameraModelSnapshot snapshot;
    require(r.init(d),"production renderer init",&d);
    r.setShadowQuality(ShadowQuality::Low);r.setMaterialQuality(MaterialQuality::Low);
    // All A/B routes use the same mobile comparison program. Low quality
    // alone does not enable its single-compare shadow filter.
    r.setMobileShadowFilter(true);
    require(r.mobileSingleCompare(),"explicit mobile single-compare route",&d);
    r.setTraceEnabled(false);r.setModelReflectionsEnabled(false);
    r.setNereidCaptureDemandDisabled(true);r.setNereidCaptureTransferDisabled(!native);
    r.setPresentationTime(0.f);r.lighting.fogDensity=0;
    require(r.nereidCaptureDecision().requestProgram,"forced capture candidate must be requested");
    require(targets.init(d),"LENS target pool init");
    if(hdr){
        require(post.init(d),"PRISMA init",&d);post.setQuality(PrismaQuality::High);
        auto ps=parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"depthOfField","intensity":1,"maxBlur":4},{"type":"bloom","threshold":2,"intensity":0.1}]})"),Json());
        ps.hdr=HdrMode::On;post.setSettings(ps);
        // Frozen scene time alone does not freeze PRISMA composite dither.
        // Same-camera byte parity requires identical stochastic sampling.
        post.setFixedSamplingSeed(true);
    }
    Result result;
    for(size_t frame=0;frame<2;++frame){
        d.beginFrame(160,120);targets.collectCompleted();
        const auto& views=frame?resized:initial;
        gfx::TextureHandle originalColor{},originalDepth{};
        for(size_t i=0;i<views.size();++i){
            const auto v=views[i];
            const auto* old=targets.find(v.id);
            if(frame&&i==1){require(old&&old->width==160&&old->height==120,"prior camera extent");originalColor=old->color;originalDepth=old->depth;}
            const auto* target=targets.acquire(v.id,v.w,v.h);
            require(target&&target->width==v.w&&target->height==v.h,"camera target extent");
            if(frame&&i==1)require(target->color!=originalColor&&target->depth!=originalDepth,"resize replaces both targets");
            Camera cam;cam.target={0,0,0};cam.distance=13.f;cam.pitch=.7f;cam.yaw=v.yaw;
            cam.zNear=.1f;cam.zFar=100.f;cam.fovY=.8f;
            r.beginScene(cam,v.w,v.h);
            // Set switches after beginScene too, so no reset can silently defeat A/B.
            r.setNereidCaptureDemandDisabled(true);r.setNereidCaptureTransferDisabled(!native);
            const auto before=r.nereidCaptureTransferStats();
            require(!before.attempted&&!before.nativeCopied&&!before.shaderRestored&&before.width==0&&before.height==0,"per-view capture stats reset");
            if(i==0){
                CameraModelSnapshot::CaptureGuard guard(snapshot,r);
                r.drawMesh(ground,mat4{}, {1,1,1,1},kDrawNoCastShadow);
                std::array<float4,16> rings{},shapes{};
                rings[2]={-1.f,0.f,2.f,.4f};rings[15]={1.f,1.f,3.f,.3f};
                shapes[15]={1.f,0.f,1.35f,1.f};
                r.drawNereidRippleMesh(water,mat4{}, {.15f,.45f,.65f,.7f}, .6f,.7f,rings,0,0,shapes);
                // An overlay behind the foreground box exercises restored
                // opaque depth after the capture, not just color.
                r.triangle({-3,.6f,-.2f},{3,.6f,-.2f},{0,2.4f,-.2f},rgba(255,230,30,200));
            }else{
                require(snapshot.geometryCount()==3&&snapshot.dropped()==0,"owned LENS packets");
                snapshot.submit(r,v.id);
            }
            gfx::PassDesc pass;pass.colorTarget=target->color;pass.depthTarget=target->depth;
            if(hdr)post.setViewId(v.id);
            r.render(pass,hdr?&post:nullptr);
            const auto atlasStats=r.nereidRippleAtlasStats();
            require(atlasStats.requested==atlas,"atlas override");
            if(atlas){
                if(!atlasStats.prepared||!atlasStats.active||atlasStats.draws==0||atlasStats.events!=2)
                    std::fprintf(stderr,"[nereid atlas] prepared=%d active=%d fallback=%d events=%u draws=%u busy=%u uploadFailures=%u error=%s\n",
                        int(atlasStats.prepared),int(atlasStats.active),int(atlasStats.fallback),atlasStats.events,atlasStats.draws,
                        atlasStats.poolBusy,atlasStats.uploadFailures,d.lastError().c_str());
                require(atlasStats.prepared&&atlasStats.active&&atlasStats.draws>0&&
                    atlasStats.events==2&&atlasStats.uniformBytes<atlasStats.legacyUniformBytes,"actual compact atlas route");
                if(frame==0&&i==0)
                    require(atlasStats.allocations==1&&atlasStats.textureBytes==64&&atlasStats.uploadRegions==1,
                        "initial two-event prefix upload");
                else require(atlasStats.allocations==0&&atlasStats.unchangedHits==1&&atlasStats.textureBytes==0,
                    "same packet read-only camera/frame reuse");
            }
            const auto stats=r.nereidCaptureTransferStats();
            require(stats.eligible&&stats.width==v.w&&stats.height==v.h,"full-size eligible capture");
            const bool newExtent=(frame==0&&i==0)||(frame==1&&i==1);
            require(stats.cacheAllocated==newExtent&&stats.cacheHit==!newExtent&&
                    !stats.cacheAllocationFailed&&stats.cacheEvicted==0,"size-keyed capture cache reuse");
            const bool twoExtents=frame==1&&i>=1;
            const auto estimated=sceneCapturePairBytes(160,120,hdr)+
                (twoExtents?sceneCapturePairBytes(127,65,hdr):0);
            require(stats.cacheLiveEntries==(twoExtents?2u:1u)&&
                    stats.cacheEstimatedBytes==estimated&&!stats.cacheOverBudget,"capture cache residency");
            require(stats.attempted==native&&stats.nativeCopied==native&&stats.shaderRestored==!native,
                    "actual native vs shader path (fallback is not success)",&d);
            const auto draw=r.nereidCaptureControlStats();
            require(draw.drawn>0&&draw.encodedDraws>0,"visible NEREID water actually encoded");
            if(hdr){
                require(post.linearScene(),"actual HDR scene");
                r.resolvePrisma();
                const auto* report=post.effectReport(v.id);
                require(report&&report->viewId==v.id&&report->hdr&&report->sceneReady&&report->width==v.w&&report->height==v.h,"per-view PRISMA HDR report");
                require(std::any_of(report->effects.begin(),report->effects.end(),[](const auto& e){
                    return e.type==PrismaType::DepthOfField&&e.encoded;
                }),"actual depth-dependent DoF encoded");
            }
            d.endPass();
            auto& image=result.views[frame][i];
            require(d.captureTexture(target->color,[&image](int w,int h,std::vector<uint8_t> pixels){
                image={w,h,std::move(pixels)};
            }),"native offscreen capture",&d);
            require(image.w==v.w&&image.h==v.h,"capture extent");visible(image);
            targets.markReady(v.id);
            require(glGetError()==GL_NO_ERROR,"GL scene error");
            std::printf("view=%llu frame=%zu %dx%d hdr=%d native=%d copied=%d restored=%d water=%u\n",
                static_cast<unsigned long long>(v.id),frame,v.w,v.h,hdr,native,stats.nativeCopied,stats.shaderRestored,draw.drawn);
        }
        require(difference(result.views[frame][0],result.views[frame][2])>100,"independent camera projection");
        if(frame==0){
            const auto changed=difference(result.views[frame][0],result.views[frame][1]);
            if(changed)std::fprintf(stderr,"LENS same-camera mismatch hdr=%d native=%d atlas=%d changedPixels=%zu\n",hdr,native,atlas,changed);
            require(changed==0,"same camera LENS replay parity");
        }
        d.endFrame();require(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"frame completion",&d);
    }
    snapshot.clear();require(d.waitForResourceIdle(),"shutdown GPU idle");
    if(hdr)post.shutdown();targets.shutdownAfterGpuIdle();r.shutdown();
    return result;
}
}
int main(){
    // Freeze candidate selection independently of external environment.
    setenv("AIVERSE_NEREID_CAPTURE_OPT","1",1);setenv("AIVERSE_NEREID_WAVE_LOD","0",1);
    setenv("AIVERSE_NEREID_OPTICS_LOD","0",1);unsetenv("AIVERSE_NEREID_DIAGNOSTIC");
    unsetenv("AIVERSE_SHADOW_TAPS");
    setenv("AIVERSE_NEREID_RIPPLE_GPU_SELECTION","0",1);
    setenv("AIVERSE_NEREID_RIPPLE_GPU_CULL","0",1);
    setenv("AIVERSE_PRISMA_DOF","1",1);
    Context context;if(!context.init()){std::fprintf(stderr,"FAIL EGL ES3 context unavailable\n");return 2;}
    try{
        GLint version=0;glGetIntegerv(GL_MAJOR_VERSION,&version);require(version>=3,"expected GLES3");
        auto d=gfx::createGLDevice(gfx::Backend::GLES3);require(bool(d),"create production GLES device");
        require(d->supports(gfx::PixelFormat::RGBA16F),"HDR capability required for integration gate");
        const auto ground=floorMesh(*d),water=waterMesh(*d);
        require(ground.vb.valid()&&ground.ib.valid()&&water.vb.valid()&&water.ib.valid(),"scene mesh upload");
        for(bool hdr:{false,true}){
            const auto shader=run(*d,false,hdr,ground,water);
            const auto native=run(*d,true,hdr,ground,water);
            const auto atlas=run(*d,true,hdr,ground,water,true);
            for(size_t f=0;f<2;++f)for(size_t i=0;i<3;++i){
                const auto transferDiff=difference(shader.views[f][i],native.views[f][i]);
                const auto atlasDiff=difference(native.views[f][i],atlas.views[f][i]);
                if(transferDiff||atlasDiff){
                    const auto& a=shader.views[f][i].pixels;
                    const auto& b=native.views[f][i].pixels;
                    unsigned maxChannel=0;uint64_t total=0;
                    for(size_t p=0;p<a.size();++p)if(p%4!=3){
                        const auto delta=unsigned(std::abs(int(a[p])-int(b[p])));
                        maxChannel=std::max(maxChannel,delta);total+=delta;
                    }
                    std::fprintf(stderr,"LENS parity hdr=%d frame=%zu view=%zu transferPixels=%zu atlasPixels=%zu maxChannel=%u meanChannel=%.9f\n",
                        hdr,f,i,transferDiff,atlasDiff,maxChannel,double(total)/(a.size()/4*3));
                }
                require(transferDiff==0,"native/shader exact final RGB parity");
                require(atlasDiff==0,"compact ripple atlas final RGB parity");
            }
        }
        release(*d,water);release(*d,ground);
        std::puts("PASS NEREID capture LENS replay/resize + PRISMA HDR DoF");return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
