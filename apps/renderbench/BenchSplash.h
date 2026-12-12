// renderbench --walk startup behind the engine loading screen. A consumer of the shared splash::Boot
// (engine/splash/SplashBoot.h), like the game / actor / voxel clients: the first frame shows the AIVERSE
// screen (engine default block, scene "walk.splash" may change or replace it through splash::resolveBlock),
// then Bench::initStep runs one step per frame - heavy work on workers or sliced, so the window keeps
// presenting - and the bar follows the real steps (Bench::initWeight / initStepProgress). The last step warms
// the walk up behind the screen (streaming cells, VIVID humans, pipelines, real frames), then the screen
// fades out over the first walking frames. The stage text and the demo title are an overlay drawn with the
// engine ImGuiLayer (engine UI font: Latin + Cyrillic, rasterised at the display's pixel density).
//
// Modes: the walk gets the full screen; --walk with --capture and the walk autopilot leave as soon as loading
// is done (LoadingOnly); every other mode (stills, tours, sequences, video, benchmarks) has no screen and runs
// the same steps inside init, as before. In walk mode --splash full|loading|off (or AIVERSE_SPLASH) overrides.
// --splash-frames DIR writes frames from the first one to the end of the fade (evidence of the screen).
#pragma once
#include "Bench.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/splash/SplashBoot.h"
#include "imgui.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace aiverse::bench {

struct BenchSplash {
    splash::Boot boot;
    render::ImGuiLayer text;
    bool textReady=false, active=false;
    Clock::time_point origin=Clock::now();
    std::string framesDir;      // --splash-frames
    int frameNo=0, captured=0, after=0;   // after: walking frames captured after the fade
    bool capturePending=false, readable=false;

    static splash::Boot::Mode mode(const Options& o) {
        if(!o.walk)return splash::Boot::Mode::Off;   // stills, tours, sequences, video, benchmarks: never a screen
        std::string m=o.splash;
        if(const char* s=std::getenv("AIVERSE_SPLASH");s&&m.empty())m=s;
        if(m=="off")return splash::Boot::Mode::Off;
        if(m=="full")return splash::Boot::Mode::Full;
        if(m=="loading")return splash::Boot::Mode::LoadingOnly;
        return !o.capture.empty()||std::getenv("AIVERSE_WALK_AUTOPILOT")?splash::Boot::Mode::LoadingOnly:splash::Boot::Mode::Full;
    }
    // Scene "walk.splash" (game.json "splash" format), else the engine screen with a slower crossfade.
    static Json block(const Json& config) {
        if(config["walk"].has("splash"))return config["walk"]["splash"];
        return Json::parse(R"({"base":"engine","fadeOut":0.8})");
    }
    // "engine/x" images: the engine assets of the build tree, else <scene>/engine/x (packaged demos).
    static bool read(Bench& b,const std::string& path,std::string& out) {
        platform::setHostedView(&b.content);
        const bool ok=platform::readContentFile(path,out);
        platform::setHostedView(nullptr);
        return ok;
    }

    // True: the host uses the screen (cb.frame -> frame()); false: Off, call bench.init as before.
    bool init(gfx::Device& d,Bench& bench) {
        const auto m=mode(bench.options);
        const Json value=block(bench.config);
        bool off=m==splash::Boot::Mode::Off;
        try {off=off||splash::resolveBlock(value).off;} catch(const std::exception&) {}
        if(off){bench.init(d);return false;}
        active=true;
        framesDir=bench.options.splashFrames;
        if(!framesDir.empty()){std::filesystem::create_directories(framesDir);d.setScreenReadable(true);readable=true;}
#ifdef AIVERSE_BENCH_ENGINE_ASSETS
        if(std::filesystem::is_directory(AIVERSE_BENCH_ENGINE_ASSETS "/branding"))bench.content.engineAssets=AIVERSE_BENCH_ENGINE_ASSETS;
#endif
        bench.splashWarmUp=true;
        // Overlay font: the walk bar's (scene "walk.font", else the engine UI font).
#ifdef AIVERSE_BENCH_ENGINE_ASSETS
        std::string font=AIVERSE_BENCH_ENGINE_ASSETS "/fonts/ui.ttf";
#else
        std::string font="engine/fonts/ui.ttf";
#endif
        if(const auto f=bench.config["walk"].getStr("font");!f.empty())font=f;
        platform::setHostedView(&bench.content);
        textReady=text.init(d,font.c_str(),18.0f);
        platform::setHostedView(nullptr);
        splash::Boot::Hooks h;
        h.steps=Bench::kInitSteps;
        h.weight=[](int i){return Bench::initWeight(i);};
        h.stepUntil=[&bench](gfx::Device& dev,int i){return bench.initStep(dev,i);};
        h.stepProgress=[&bench](int i){return bench.initStepProgress(i);};
        h.frame=[&bench](gfx::Device& dev,double){bench.draw(dev);};
        h.overlay=[this,&bench](gfx::Device& dev,double dt,float shown,int step){overlay(dev,bench,dt,shown,step);};
        h.overlayFades=true;
        h.pixelScale=[]{return platform::dpiScale();};
        origin=Clock::now();
        boot.init(d,value,m,[&bench](const std::string& p,std::string& out){return read(bench,p,out);},std::move(h));
        if(!boot.error().empty())std::fprintf(stderr,"[splash] %s\n",boot.error().c_str());
        return true;
    }

    void overlay(gfx::Device& d,Bench& bench,double dt,float shown,int step) {
        if(!textReady)return;
        const float alpha=std::clamp(boot.opacity(),0.f,1.f);
        gfx::PassDesc pass;pass.clearColorEnabled=false;pass.clearDepthEnabled=false;
        d.beginPass(pass);
        text.newFrame(dt);
        const ImGuiViewport* vp=ImGui::GetMainViewport();
        const float W=vp->Size.x,H=vp->Size.y,x0=vp->Pos.x,y0=vp->Pos.y;
        ImDrawList* dl=ImGui::GetForegroundDrawList();
        ImFont* font=ImGui::GetFont();
        auto centred=[&](const char* s,float size,float y,ImU32 col){
            const ImVec2 sz=font->CalcTextSizeA(size,1e9f,0,s);
            dl->AddText(font,size,ImVec2(std::round(x0+(W-sz.x)*.5f),std::round(y0+y)),col,s);
        };
        auto rgba=[&](int r,int g,int b,float a){return IM_COL32(r,g,b,int(std::clamp(a*alpha,0.f,1.f)*255.f+.5f));};
        // Title under the logo (the engine screen's mark sits at 47% of the height, 34% tall).
        const float titleSize=std::clamp(H*.042f,22.f,64.f),subSize=std::clamp(H*.02f,13.f,28.f);
        centred("AIVERSE",titleSize,H*.655f,rgba(240,240,242,.95f));
        const std::string sub=bench.config["walk"].getStr("title","Музей движка · Engine museum");
        centred(sub.c_str(),subSize,H*.655f+titleSize*1.25f,rgba(200,204,210,.7f));
        // Stage of the real loading work above the bar (bottom bar: 10% from the edge).
        char line[160];
        const int pct=int(std::round(std::clamp(shown,0.f,1.f)*100.f));
        std::snprintf(line,sizeof line,"%s   %d%%",bench.initLabel(step).c_str(),pct);
        const float stageSize=std::clamp(H*.019f,12.f,24.f);
        centred(line,stageSize,H*.9f-stageSize*2.4f,rgba(170,175,184,.85f));
        text.render();
        d.endPass();
    }

    void frame(gfx::Device& d,Bench& bench,double dt) {
        const bool booting=boot.booting();
        const char* phase=boot.loading()?"load":boot.fading()?"fade":"walk";
        bench.splashShowing=booting;   // walk --capture waits until the screen has faded out
        boot.frame(d,dt);
        // loading: every 8th frame; the fade: every frame; then 180 walking frames, every 3rd
        if(booting)captureFrame(d,phase,boot.loading()?8:1);
        else if(after<180){++after;captureFrame(d,phase,3);}
        // AIVERSE_SPLASH_FRAMES_EVERY=<n>: keep recording the whole walk, every n-th frame (visual review of a tour).
        else if(walkEvery()>0)captureFrame(d,phase,walkEvery());
        else if(readable&&!capturePending){d.setScreenReadable(false);readable=false;}
        if(!boot.booting()&&textReady){text.shutdown();textReady=false;}   // faded out: the overlay is gone
        (void)bench;
    }
    // --splash-frames: one frame at a time (a single capture slot), downscaled to <= 960 px wide; the file name
    // carries the frame number, milliseconds since start, the boot phase, the step and the shown progress.
    static int walkEvery(){static const int n=[]{const char* e=std::getenv("AIVERSE_SPLASH_FRAMES_EVERY");return e?std::max(0,std::atoi(e)):0;}();return n;}
    void captureFrame(gfx::Device& d,const char* phase,int every) {
        ++frameNo;
        if(framesDir.empty()||capturePending||captured>=900||frameNo%every!=0)return;
        capturePending=true;
        char name[160];
        std::snprintf(name,sizeof name,"%05d_%06dms_%s_s%d_p%03d.ppm",frameNo,int(ms(origin,Clock::now())),
                      phase,boot.step(),int(std::round(boot.shownProgress()*100.f)));
        const auto path=std::filesystem::path(framesDir)/name;
        d.captureNextFrame([this,path](int w,int h,std::vector<uint8_t> px){
            capturePending=false;
            if(w<=0||h<=0||px.size()<size_t(w)*size_t(h)*4)return;
            const int f=std::max(1,(w+959)/960),ow=w/f,oh=h/f;
            std::ofstream file(path,std::ios::binary);file<<"P6\n"<<ow<<" "<<oh<<"\n255\n";
            std::vector<uint8_t> row(size_t(ow)*3);
            for(int y=0;y<oh;++y){
                for(int x=0;x<ow;++x)for(int c=0;c<3;++c){
                    unsigned sum=0;
                    for(int dy=0;dy<f;++dy)for(int dx=0;dx<f;++dx)sum+=px[(size_t(y*f+dy)*size_t(w)+size_t(x*f+dx))*4+size_t(c)];
                    row[size_t(x)*3+size_t(c)]=uint8_t(sum/unsigned(f*f));
                }
                file.write(reinterpret_cast<const char*>(row.data()),std::streamsize(row.size()));
            }
            ++captured;
        });
    }
};

} // namespace aiverse::bench
