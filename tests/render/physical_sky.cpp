#include "engine/render/PhysicalSky.h"
#include "engine/render/MobileGlslPolicy.h"
#include "engine/render/Renderer3D.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::gfx;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#c);std::exit(1);}}while(0)
struct DeviceProbe final:Device {
    bool expectMobile=false;
    int textureSlots=16;
    int maxFragmentTextureSlots()const override{return textureSlots;}
    DeviceInfo deviceInfo=desktop();std::string error="injected failure",vs,fs,msl;
    static DeviceInfo desktop(){DeviceInfo i;i.backend=Backend::GL33;return i;} // GLES3 is the mobile path (mobile limit below)
    float budget[4]={},options[4]={};
    float weatherX=0,weatherZ=0;
    mat4 skyInverse;float3 skyOrigin;
    float globe[4]={},aero[4]={},albedo[4]={};
    int draws=0,shaders=0,destroyed=0;bool fail=false,open=false;
    TextureHandle attachment,depthAttachment;
    bool targets=false,failTextures=false;
    uint32_t textures=0,released=0;
    bool supportsRenderTargetPasses()const override{return targets;}
    const DeviceInfo& info()const override{return deviceInfo;}
    const std::string& lastError()const override{return error;}
    BufferHandle createBuffer(const BufferDesc&)override{return {1};}
    void updateBuffer(BufferHandle,const void*,size_t,size_t)override{}
    void destroyBuffer(BufferHandle)override{}
    TextureHandle createTexture(const TextureDesc& t)override{CHECK(t.width>0&&t.height>0&&t.renderTarget);return failTextures?TextureHandle{}:TextureHandle{10+(++textures)};}
    void updateTexture(TextureHandle,int,int,int,int,const void*,int)override{}
    void destroyTexture(TextureHandle)override{++released;}
    ShaderHandle createShader(const ShaderDesc& s)override{++shaders;vs=s.glslVertex;fs=s.glslFragment;msl=s.msl;return fail?ShaderHandle{}:ShaderHandle{1};}
    void destroyShader(ShaderHandle)override{++destroyed;}
    PipelineHandle createPipeline(const PipelineDesc& p)override{CHECK(p.colorFormat==PixelFormat::RGBA16F);CHECK(!p.depthWrite);return {1};}
    void destroyPipeline(PipelineHandle)override{++destroyed;}
    void beginFrame(int,int)override{}
    void endFrame()override{}
    void beginPass(const PassDesc& p)override{CHECK(!open);open=true;attachment=p.colorTarget;depthAttachment=p.depthTarget;}
    void endPass()override{CHECK(open);open=false;}
    void setViewport(const Rect&)override{}
    void setScissor(const Rect&)override{}
    void setPipeline(PipelineHandle)override{}
    void setVertexBuffer(BufferHandle,size_t)override{}
    void setIndexBuffer(BufferHandle,size_t)override{}
    void setTexture(int,TextureHandle t)override{CHECK(t.valid()&&t!=attachment&&t!=depthAttachment);}
    void setUniforms(int,const void* ptr,size_t bytes)override{
        CHECK(bytes==448);
        const auto* f=static_cast<const float*>(ptr);
        for(size_t i=0;i<bytes/4;++i)CHECK(std::isfinite(f[i]));
        weatherX=f[56];weatherZ=f[57];
        std::copy_n(f+60,4,budget);std::copy_n(f+64,4,options);
        // Inspect every upload, including the half-resolution cloud pass.
        if(expectMobile){
            CHECK(options[0]==0&&f[99]==0); // god rays and shaft transmission field
            CHECK(budget[0]==8&&budget[1]==24&&budget[2]==3&&budget[3]==8);
        }
        std::copy_n(f,16,skyInverse.m);
        skyOrigin={f[71],f[75],f[79]};
        std::copy_n(f+100,4,globe);std::copy_n(f+104,4,aero);std::copy_n(f+108,4,albedo);
    }
    void draw(uint32_t count,uint32_t)override{CHECK(count==3&&open);++draws;}
    void drawIndexed(uint32_t,uint32_t,int32_t,uint32_t)override{}
};
int main(int argc,char** argv){
    CHECK(!parsePhysicalSky({},{}).enabled);
    std::vector<std::string> errors;
    auto s=parsePhysicalSky(Json::parse(R"({"physicalSky":{"enabled":true,"coverage":0.7,"windX":4}})"),Json::parse(R"({"physicalSky":{"coverage":0,"godRays":false}})"),&errors);
    CHECK(s.enabled&&!s.godRays&&s.coverage==0&&s.windX==4&&errors.empty());
    parsePhysicalSky(Json::parse(R"({"physicalSky":{"enabled":1,"coverage":"bad","typo":0}})"),{},&errors);CHECK(errors.size()==3);
    s.cloudThickness=0;s.coverage=2;s.extinction=std::numeric_limits<float>::quiet_NaN();
    s=sanitizePhysicalSky(s);CHECK(s.cloudThickness==100&&s.coverage==1&&std::isfinite(s.extinction));
    // Night sky settings and celestial evaluation.
    {
        std::vector<std::string> nightErrors;
        auto n=parsePhysicalSky(Json::parse(R"({"physicalSky":{"stars":false,"moonPhase":0.5,"latitude":60,"milkyWay":2}})"),{},&nightErrors);
        CHECK(nightErrors.empty()&&!n.stars&&n.moon&&n.moonPhase==.5f&&n.latitude==60&&n.milkyWay==2);
        n.moonPhase=7;n.latitude=200;n.starBrightness=std::numeric_limits<float>::infinity();
        n=sanitizePhysicalSky(n);CHECK(n.moonPhase==1&&n.latitude==90&&n.starBrightness==1);
        auto near=[](float a,float b,float e){return std::fabs(a-b)<=e;};
        PhysicalSkySettings c;c.latitude=90;
        auto e=evaluatePhysicalSkyCelestial(c,{0,-1,0});
        CHECK(near(e.pole.y,1,1e-4f));
        c.latitude=0;e=evaluatePhysicalSkyCelestial(c,{0,1,0});
        CHECK(near(e.pole.y,0,1e-4f)&&near(e.pole.z,1,1e-4f)); // north defaults to +Z
        c.latitude=45;c.moonTilt=0;
        const float3 sunNight=normalize(float3{.2f,-.4f,-1});
        c.moonPhase=.5f;e=evaluatePhysicalSkyCelestial(c,sunNight);
        CHECK(near(e.moonIllumination,1,1e-4f));
        CHECK(dot(e.moonDir,sunNight)<-.6f&&e.moonDir.y>0); // full moon opposite the night sun, above the horizon
        c.moonPhase=0;CHECK(near(evaluatePhysicalSkyCelestial(c,sunNight).moonIllumination,0,1e-5f));
        c.moonPhase=.25f;CHECK(near(evaluatePhysicalSkyCelestial(c,sunNight).moonIllumination,.5f,1e-4f));
        CHECK(near(length(e.axisX),1,1e-4f)&&near(dot(e.axisX,e.axisY),0,1e-4f)&&near(dot(e.axisX,e.pole),0,1e-4f));
        // Stars turn with the sun around the pole: celestial coordinates of a fixed star stay put.
        const float3 star=normalize(float3{.3f,.7f,-.2f});
        for(float a:{.3f,1.7f,-2.4f}) {
            const auto t=evaluatePhysicalSkyCelestial(c,physicalSkyRotate(sunNight,e.pole,a));
            const float3 moved=physicalSkyRotate(star,e.pole,a);
            CHECK(near(dot(moved,t.axisX),dot(star,e.axisX),1e-4f)&&near(dot(moved,t.axisY),dot(star,e.axisY),1e-4f));
        }
        // A waxing (first-quarter) moon sits east of the sun: counter-clockwise about the pole.
        c.moonPhase=.25f;e=evaluatePhysicalSkyCelestial(c,sunNight);
        CHECK(dot(cross(sunNight,e.moonDir),e.pole)>0);
        // North +Z, Y up: east is -X; a sun in the east has a negative (eastern) hour angle, so stars
        // rise in the east: the meridian axis of the sky frame is turned towards the west of the sun.
        c.moonPhase=.4f;c.latitude=45;
        const auto rising=evaluatePhysicalSkyCelestial(c,normalize(float3{-1,.1f,0}));
        CHECK(near(dot(cross(rising.axisX,rising.axisY),rising.pole),1,1e-4f));
        const auto later=evaluatePhysicalSkyCelestial(c,physicalSkyRotate(normalize(float3{-1,.1f,0}),rising.pole,-.5f));
        const float3 fixedStar=physicalSkyRotate(normalize(float3{-.6f,.3f,.2f}),rising.pole,-.5f); // star moved west with the sky
        CHECK(near(dot(fixedStar,later.axisX),dot(normalize(float3{-.6f,.3f,.2f}),rising.axisX),1e-4f));
    }
    // The planet: radii, scale heights and aerosol albedo (Earth by default).
    {
        std::vector<std::string> planetErrors;
        auto p=parsePhysicalSky(Json::parse(R"({"physicalSky":{"planetRadius":3390000,"rayleighHeight":11100,"mieHeight":3000,"mieTint":[1,0.75,0.5]}})"),{},&planetErrors);
        CHECK(planetErrors.empty()&&p.planetRadius==3390000&&p.rayleighHeight==11100&&p.mieHeight==3000);
        CHECK(p.mieTint[0]==1&&p.mieTint[1]==.75f&&p.mieTint[2]==.5f);
        CHECK(p.atmosphereHeight>=6*11100); // the shell holds the taller gas
        parsePhysicalSky(Json::parse(R"({"physicalSky":{"mieTint":[1,2]}})"),{},&planetErrors);CHECK(planetErrors.size()==1);
        p.mieTint={2,-1,std::numeric_limits<float>::quiet_NaN()};p.planetRadius=1;p.rayleighHeight=std::numeric_limits<float>::infinity();
        p=sanitizePhysicalSky(p);
        CHECK(p.mieTint[0]==1&&p.mieTint[1]==0&&p.mieTint[2]==1&&p.planetRadius==100000&&p.rayleighHeight==8000);
        // CPU twin of the clear sky: Earth's zenith is Rayleigh blue, the horizon paler and brighter.
        PhysicalSkySettings earth;
        const float3 sun=normalize(float3{.3f,.8f,.2f});
        const float3 zenith=physicalSkyRadiance(earth,sun,{0,1,0}),horizon=physicalSkyRadiance(earth,sun,{0,.02f,-1});
        CHECK(zenith.z>zenith.y&&zenith.y>zenith.x&&zenith.x>0);
        CHECK(horizon.x+horizon.y+horizon.z>zenith.x+zenith.y+zenith.z);
        CHECK(horizon.x/horizon.z>zenith.x/zenith.z);
        // Thick air scatters more; thin air leaves a darker sky.
        PhysicalSkySettings thick=earth;thick.rayleigh=4;PhysicalSkySettings thin=earth;thin.rayleigh=.2f;
        CHECK(physicalSkyRadiance(thick,sun,{0,1,0}).z>zenith.z&&physicalSkyRadiance(thin,sun,{0,1,0}).z<zenith.z);
        // Dust scatters less blue: a dusty sky turns butterscotch overhead and around the sun.
        PhysicalSkySettings dust=earth;dust.mie=8;dust.mieHeight=3000;dust.mieTint={1,.7f,.45f};dust.rayleigh=.1f;
        dust=sanitizePhysicalSky(dust);
        for(float3 d:{float3{0,1,0},float3{.3f,.5f,.2f}}){const float3 h=physicalSkyRadiance(dust,sun,d);CHECK(h.x>h.y&&h.y>h.z);}
        // A taller gas column (low gravity) brightens the sky at the same surface density.
        PhysicalSkySettings tall=earth;tall.rayleighHeight=20000;tall=sanitizePhysicalSky(tall);
        CHECK(physicalSkyRadiance(tall,sun,{0,1,0}).z>zenith.z);
        // Ground albedo lights rays below the horizon (land beyond the scene) and leaves the sky alone.
        PhysicalSkySettings land=earth;land.groundAlbedo={.2f,.25f,.1f};
        const float3 below=physicalSkyRadiance(land,sun,{0,-.05f,-1}),bare=physicalSkyRadiance(earth,sun,{0,-.05f,-1});
        CHECK(below.y>bare.y*1.5f);
        CHECK(physicalSkyRadiance(land,sun,{0,1,0}).z==zenith.z);
        auto g=parsePhysicalSky(Json::parse(R"({"physicalSky":{"groundAlbedo":[0.2,0.3,9]}})"),{},&planetErrors);
        CHECK(g.groundAlbedo[1]==.3f&&g.groundAlbedo[2]==1);
        // The sun below the horizon of a small planet still lights the sky later than on a big one.
        CHECK(physicalSkyRadiance(earth,normalize(float3{0,-.3f,1}),{0,1,0}).z<zenith.z*.05f);
    }
    CHECK(physicalSkyBudget(0).cloudSteps==0);CHECK(physicalSkyBudget(2).cloudSteps<physicalSkyBudget(3).cloudSteps);
    DeviceProbe device;PhysicalSky sky;PostFrame frame;frame.width=640;frame.height=360;
    auto render=[&](TextureHandle dst){return sky.draw(device,frame,s,3,12,{1},{2},dst,{4},{1});};
    CHECK(!render({1}));CHECK(device.shaders==0); // rejects texture feedback before creating resources
    s.enabled=false;CHECK(!render({3}));CHECK(device.shaders==0);
    s.enabled=true;CHECK(render({3}));CHECK(device.draws==1&&!device.open);
    CHECK(render({3}));CHECK(device.shaders==1); // pipeline reuse
    CHECK(device.globe[0]==6360000&&device.globe[1]==6460000&&device.globe[2]==8000&&device.globe[3]==1200);
    CHECK(device.aero[0]==1&&device.aero[1]==1&&device.aero[2]==1);
    {
        CHECK(device.albedo[0]==0&&device.albedo[2]==0);
        auto red=s;red.planetRadius=3390000;red.rayleighHeight=11100;red.mieTint={1,.7f,.5f};red.groundAlbedo={.3f,.2f,.1f};
        CHECK(sky.draw(device,frame,red,3,12,{1},{2},{3},{4},{1}));
        CHECK(device.globe[0]==3390000&&device.globe[1]==3490000&&device.globe[2]==11100&&device.aero[2]==.5f&&device.albedo[0]==.3f&&device.albedo[2]==.1f);
        CHECK(device.fs.find("globe.zw")!=std::string::npos&&device.msl.find("globe=u.globe")!=std::string::npos);
        CHECK(device.fs.find("6360000")==std::string::npos);
    }
    if(argc==2){const std::string base=argv[1];std::ofstream(base+".vert")<<"#version 330 core\n"<<device.vs;std::ofstream(base+".frag")<<"#version 330 core\n"<<device.fs;std::ofstream(base+".metal")<<device.msl;}
    // A micron-scale projection keeps exactly the same ray grid as the camera moves.
    // Cloud and shadow sampling retain the true world-space origin.
    frame.relativeViewProj=mat4::perspective(.74f,16.f/9.f,.000045f,65.f,true);
    frame.hasRelativeViewProj=true;
    CHECK(render({3}));const auto centered=device.skyInverse;
    frame.cameraPos={2.7f,3.8f,-7.42f};
    frame.viewProj=frame.relativeViewProj*mat4::translate(frame.cameraPos*-1.f);
    CHECK(render({3}));
    CHECK(std::equal(centered.m,centered.m+16,device.skyInverse.m));
    CHECK(length(device.skyOrigin-frame.cameraPos)==0.f);
    frame.hasRelativeViewProj=false;
    const float2 displacement{12,-8};
    CHECK(sky.draw(device,frame,s,3,999,{1},{2},{3},{4},{1},&displacement));
    CHECK(device.weatherX==-12&&device.weatherZ==8); // positive world advection
    CHECK(render({3}));CHECK(device.weatherX==s.windX*12); // legacy clock unchanged
    sky.shutdown(device);CHECK(device.destroyed==2);
    device.fail=true;CHECK(!render({3}));CHECK(!sky.lastError().empty());
    const int attempts=device.shaders;CHECK(!render({3}));CHECK(device.shaders==attempts);
    sky.shutdown(device);device.fail=false;CHECK(render({3}));sky.shutdown(device);
    // A translated eye and clock stay on the same world grid. Changed sun, weather
    // profile or a camera outside its retained centre refreshes the lighting once.
    DeviceProbe field;field.targets=true;
    PhysicalSky shafts;auto skySettings=PhysicalSkySettings{};skySettings.enabled=true;
    PostFrame full;full.width=1920;full.height=1080;
    auto visit=[&](double time){CHECK(shafts.draw(field,full,skySettings,3,time,{1},{2},{3},{4},{1}));};
    visit(0);CHECK(field.draws==2&&field.textures==2);
    full.cameraPos.x+=1;visit(1);CHECK(field.draws==3);
    skySettings.coverage=.8f;visit(1);CHECK(field.draws==5);
    full.lighting.sunDir={.1f,1.f,.35f};visit(1);CHECK(field.draws==7);
    full.cameraPos.x+=100000;visit(1);CHECK(field.draws==9);
    full.cameraPos.y=skySettings.cloudBase+10;visit(1);CHECK(field.draws==10);
    shafts.shutdown(field);CHECK(field.released==2);
    full.cameraPos.y=0;field.failTextures=true;
    visit(1);CHECK(field.draws==11);
    visit(2);CHECK(field.draws==12);
    shafts.shutdown(field);
    DeviceProbe clouds;clouds.targets=true;
    PhysicalSky angular;PhysicalSkySettings deck;deck.enabled=true;deck.godRays=false;
    PostFrame up;up.width=1921;up.height=1081;
    up.viewProj.at(3,1)=1;
    auto frameVisit=[&](){CHECK(angular.draw(clouds,up,deck,3,0,{1},{2},{3},{4},{1}));};
    frameVisit();CHECK(clouds.draws==2&&clouds.textures==2);
    frameVisit();CHECK(clouds.draws==4&&clouds.textures==2);
    up.width=1600;frameVisit();CHECK(clouds.draws==6&&clouds.released==2);
    up.viewProj.at(3,1)=-1;frameVisit();CHECK(clouds.draws==7);
    up.viewProj.at(3,1)=1;up.cameraPos.y=deck.cloudBase;frameVisit();CHECK(clouds.draws==8);
    up.cameraPos.y=0;deck.clouds=false;frameVisit();CHECK(clouds.draws==9);
    angular.shutdown(clouds);CHECK(clouds.released==4);
    clouds.failTextures=true;deck.clouds=true;frameVisit();CHECK(clouds.draws==10);
    angular.shutdown(clouds);
    DeviceProbe moonDeck;moonDeck.targets=true;PhysicalSky moonField;
    up.width=960;up.height=640;up.lighting.sunDir={.15f,-.45f,-1};
    deck.moonPhase=.5f;deck.moon=true;
    CHECK(moonField.draw(moonDeck,up,deck,3,0,{1},{2},{3},{4},{1}) && moonDeck.draws==2);
    deck.moon=false;
    CHECK(moonField.draw(moonDeck,up,deck,3,0,{1},{2},{3},{4},{1}) && moonDeck.draws==3);
    moonField.shutdown(moonDeck);CHECK(moonDeck.released==2);
    // Mobile GPUs: no god rays and at most the Low budget (a Medium pass with shafts took 1.8 s on an
    // Adreno 610 and lost the GL context). Desktop keeps the authored shafts and the asked quality.
    {
        using aiverse::render::detail::physicalSkyMobileLimit;
        const auto d=physicalSkyMobileLimit(false,true,3),m=physicalSkyMobileLimit(true,true,3);
        CHECK(d.godRays&&d.quality==3&&!m.godRays&&m.quality==1);
        CHECK(physicalSkyMobileLimit(true,false,0).quality==0&&!physicalSkyMobileLimit(false,false,2).godRays);
        auto checkBudget=[](Backend backend,const char* name,int slots,bool limited){
            DeviceProbe device;
            device.deviceInfo.backend=backend;
            device.deviceInfo.name=name;
            device.textureSlots=slots;
            device.expectMobile=limited;
            device.targets=true;
            PhysicalSky sky;
            PhysicalSkySettings rays;rays.enabled=true;rays.coverage=.6f;
            PostFrame view;view.width=640;view.height=360;
            view.lighting.sunDir={.2f,.7f,-.3f};
            view.lighting.sunColor={1,1,1};view.lighting.sunIntensity=1;
            view.sunShadow={5};
            auto draw=[&](int quality){
                return sky.draw(device,view,rays,quality,12,{1},{2},{3},{4},{1});
            };
            CHECK(!draw(0)&&device.shaders==0);
            for(int q:{1,2,3,2,1})for(bool request:{true,false}){
                rays.godRays=request;
                CHECK(draw(q));
                const PhysicalSkyBudget expected=limited||q==1?PhysicalSkyBudget{8,24,3,8}:
                    q==2?PhysicalSkyBudget{12,48,4,16}:PhysicalSkyBudget{20,96,6,32};
                CHECK(device.options[0]==float(request&&!limited));
                CHECK(device.budget[0]==expected.atmosphereSteps&&device.budget[1]==expected.cloudSteps);
                CHECK(device.budget[2]==expected.lightSteps&&device.budget[3]==expected.raySteps);
                CHECK(rays.godRays==request);
            }
            CHECK(device.shaders==1&&device.draws==10&&device.textures==0);
            // Above both field thresholds, only the desktop should allocate
            // and draw a shaft grid. Both paths still draw the cloud layer.
            view.width=1921;view.height=1081;view.viewProj.at(3,1)=1;
            rays.godRays=true;
            CHECK(draw(3)&&device.options[3]==2);
            CHECK(device.textures==(limited?2u:4u)&&device.draws==(limited?12:13));
            CHECK(draw(3)&&device.draws==(limited?14:15));
            view.lighting.sunDir={.15f,-.45f,-1};
            rays.moonPhase=.5f;
            CHECK(draw(3)&&device.options[3]==1);
            CHECK(device.draws==(limited?16:17)&&rays.godRays);
            sky.shutdown(device);
            CHECK(device.released==device.textures&&!device.open);
            if(limited){
                // If cloud targets fail after a restart, the direct pass must
                // still respect the mobile limit on every subsequent draw.
                device.failTextures=true;
                CHECK(draw(3)&&draw(2)&&device.draws==18&&device.options[3]==0);
                CHECK(rays.godRays&&device.shaders==2&&!device.open);
                sky.shutdown(device);
            }
        };
        checkBudget(Backend::GL33,"",16,false);
        checkBudget(Backend::GLES3,"",32,true);
        for(const char* gpu:{"Adreno (TM) 610","Mali-G52","PowerVR Rogue GE","Xclipse 920","Immortalis-G715","Apple A16"})
            checkBudget(Backend::Vulkan,gpu,32,true);
#if defined(__ANDROID__)
        static_assert(aiverse::render::detail::nativeMobileSkyBackend(Backend::Vulkan));
        checkBudget(Backend::Vulkan,"",32,true);
#else
        checkBudget(Backend::Vulkan,"GeForce",32,false);
        checkBudget(Backend::Vulkan,"",32,false);
#endif
#if defined(__APPLE__) && TARGET_OS_IOS && !TARGET_OS_MACCATALYST
        static_assert(aiverse::render::detail::nativeMobileSkyBackend(Backend::Metal));
        checkBudget(Backend::Metal,"Metal Apple M2",32,true);
        checkBudget(Backend::Metal,"Metal Apple A16",32,true);
#else
        checkBudget(Backend::Metal,"Metal Apple M2",32,false);
#endif
        checkBudget(Backend::WebGPU,"",16,true);
        checkBudget(Backend::WebGPU,"",17,false);
    }
    std::puts("Physical sky configuration, quality, GPU lifetime and failure checks passed");
}
