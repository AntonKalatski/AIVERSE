#include "Bench.h"
#include "BenchSplash.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#ifdef AIVERSE_MUSEUM_IOS
std::string museumBundleScene();
void museumMemorySample();
#endif
#include <chrono>
#if defined(AIVERSE_MUSEUM_IOS) || defined(__EMSCRIPTEN__)
int aiverseMain(int, char**) {
#else
int aiverseMain(int argc,char** argv) {
#endif
    try {
#ifdef AIVERSE_MUSEUM_IOS
        const std::string scene=museumBundleScene();
        const auto report=(std::filesystem::temp_directory_path()/"museum-report.json").string();
        const char* args[]={"Museum","--scene",scene.c_str(),"--walk","--profile","full","--output",report.c_str()};
        auto options=aiverse::bench::Options::parse(8,args);
        if(const char* trace=std::getenv("AIVERSE_FRAME_TRACE");trace && *trace) {
            const std::filesystem::path target(trace);
            if(target.is_relative()) {
                const auto path=std::filesystem::temp_directory_path()/target;
                setenv("AIVERSE_FRAME_TRACE",path.c_str(),1);
            }
        }
        setenv("AIVERSE_BENCH_QUICK","1",0);
        setenv("AIVERSE_PRISMA_AUTO_EXPOSURE","1",0);
        setenv("AIVERSE_RENDER_SCALE","0.25",0);
#elif defined(__EMSCRIPTEN__)
        // Bound the full HDR attachment set independently of Retina backing resolution.
        setenv("AIVERSE_WEB_MAX_PIXELS","1440000",0);
        const char* args[]={"Museum","--scene","/content/scene.json","--walk","--profile","hdr","--output","/tmp/museum.json"};
        auto options=aiverse::bench::Options::parse(8,args);
#else
        auto options=aiverse::bench::Options::parse(argc,argv);
#endif
#ifdef __EMSCRIPTEN__
        // The web runtime loads IndexedDB and starts the frame loop after main returns.
        static aiverse::bench::Bench bench(options);
#else
        aiverse::bench::Bench bench(options);
#endif
        bench.ownsFrame=false; // platform::run wraps the callback in beginFrame/endFrame
#if defined(__APPLE__)
        {   // packaged Metal libraries / pipeline archive of the scene (museum_metal.py): read before any shader
            const auto lib=std::filesystem::path(bench.content.contentRoot)/"engine"/"metal";
            std::error_code ec;
            if(std::filesystem::is_directory(lib,ec))setenv("AIVERSE_METAL_LIBRARIES",lib.string().c_str(),0);
        }

#endif
        static aiverse::gfx::Device* device=nullptr;
        aiverse::platform::AppConfig c;c.title=bench.options.macroReview?"AIVERSE MACRO — click: mouse look | WASD fly | Q/E up/down | wheel speed | Shift/Alt | PgUp/PgDn presets | F2 HUD | Esc release":bench.options.walk?"AIVERSE — museum (click: mouse look, WASD, Shift, Space, F fly, 1-4 morning/day/evening/night, E light switch, Esc)":"AIVERSE — Sponza benchmark";c.width=bench.width;c.height=bench.height;c.highDpi=bench.options.walk;c.resizable=false; // walking renders at the display's real pixel size
        // --gfx gl|vulkan picks the RHI backend (AIVERSE_GFX wins, GraphicsSettings.h). Windows starts on Vulkan
        // (LUMA GPU corridor, planar mirror, compute passes); the platform falls back to OpenGL when no Vulkan
        // driver is present. Linux keeps GL unless asked (its CI hosts run this on software GL).
        c.graphics=bench.options.gfx;
#if defined(_WIN32)
        if(c.graphics.empty())c.graphics="vulkan";
#endif
        aiverse::platform::AppCallbacks cb;
        static aiverse::bench::BenchSplash splash;   // --walk: engine loading screen while the scene loads (BenchSplash.h)
        cb.init=[&](aiverse::gfx::Device& d){device=&d;
            const auto b=d.info().backend;
            std::fprintf(stderr,"[renderbench] graphics backend: %s\n",d.info().name.c_str());
#if defined(_WIN32)
            if(b!=aiverse::gfx::Backend::Vulkan)std::fprintf(stderr,"[renderbench] Vulkan is not available (no Vulkan driver or device creation failed, see [gfx] above); running on OpenGL: GPU LUMA and compute effects fall back or are off. Update the GPU driver for Vulkan.\n");
#else
            (void)b;
#endif
            splash.init(d,bench);};   // without the screen: bench.init(d) here, as before
        using Clock = std::chrono::steady_clock;
        static Clock::time_point previous{};
        cb.frame=[&](aiverse::gfx::Device& d,double dt){
            struct PlatformFrameScope {
                aiverse::bench::Bench& bench;
                explicit PlatformFrameScope(aiverse::bench::Bench& b):bench(b){bench.platformFrameActive=true;}
                ~PlatformFrameScope(){bench.platformFrameActive=false;}
            } frameScope(bench);
#ifdef AIVERSE_MUSEUM_IOS
            static unsigned memoryFrames=0;
            if(std::getenv("AIVERSE_MUSEUM_MEMORY")&&memoryFrames++%60==0)museumMemorySample();
#endif
            const auto start = Clock::now();
            const auto count = bench.rows.size();
            if(splash.active)splash.frame(d,bench,dt);else bench.draw(d);
            // Renderer-owned targets (water reflection pairs, resized light / shadow maps) and programs retire
            // after real GPU completion. Collect them at the frame boundary like the client, Studio and editor
            // hosts; without it the queue only grows and Renderer3DReflect refuses the NEREID dual reflection
            // while more than two pairs are pending (Metal strict dual run: every up-transition frame fell back).
            if(bench.renderer.pendingProgramRetirements()!=0)(void)bench.renderer.collectRetiredPrograms();
            if(bench.renderer.pendingTargetRetirements()!=0)(void)bench.renderer.collectRetiredTargets();
            if (bench.rows.size() > count) {
                if (previous != Clock::time_point{}) {
                    const double ms = std::chrono::duration<double,std::milli>(start-previous).count();
                    bench.rows.at(count).set("submissionIntervalMs", aiverse::Json::number(ms));
                }
                previous = start;
            }
            if(bench.done)aiverse::platform::requestQuit();
        };
        cb.event=[&](const aiverse::platform::Event& e){
            if(splash.active&&splash.boot.loading()){   // loading: only the window close / Esc reach the demo
                if(e.type==aiverse::platform::EventType::KeyDown&&e.key==aiverse::platform::Key::Escape)aiverse::platform::requestQuit();
                return;
            }
            bench.walkEvent(e);bench.streaming.event(e);};
        cb.shutdown=[&]{if(splash.active)splash.boot.shutdown();bench.shutdown(*device);};
        const int platformResult=aiverse::platform::run(c,cb);
        return platformResult!=0?platformResult:(bench.failed?1:0);
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
