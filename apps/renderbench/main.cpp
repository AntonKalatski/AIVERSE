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
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "engine/data/Json.h"
#include <fstream>
#include <set>
#include <sstream>
#include <vector>
namespace {
// Web entry arguments: the fixed walk defaults, then the page URL (platform/web/shell.html turns
// ?k=v into --k v). Accepted: profile, start, tier, still, stats, texture-mib, capture, capture-frames, freeze-time. Without
// ?profile= the recipe's "webProfile" (baseline|hdr|full|low) is used, else hdr. Other keys warn.
std::vector<std::string> webArgs(int argc,char** argv){
    std::string profile="hdr";
    {   std::ifstream f("/content/scene.json");std::stringstream text;text<<f.rdbuf();
        try{const auto scene=aiverse::Json::parse(text.str());profile=scene.getStr("webProfile",profile);}catch(...){} }
    std::vector<std::string> url;
    static const std::set<std::string> valued={"--profile","--start","--tier","--capture-frames","--freeze-time","--texture-mib"};
    for(int i=1;i<argc;++i){
        const std::string k=argv[i];
        const bool hasValue=i+1<argc&&std::string(argv[i+1]).rfind("--",0)!=0;
        if(k=="--capture"){url.push_back(k);url.push_back(hasValue?argv[++i]:"/tmp/capture.ppm");continue;}
        if(k=="--still"||k=="--stats"){url.push_back(k);if(hasValue)++i;continue;}   // ?still / ?stats (=1 optional)
        if(valued.count(k)&&hasValue){
            if(k=="--profile")profile=argv[++i];else{url.push_back(k);url.push_back(argv[++i]);}
            continue;
        }
        std::fprintf(stderr,"[renderbench] URL parameter %s ignored (accepted: profile, start, tier, still, stats, capture, capture-frames, freeze-time, texture-mib)\n",k.c_str());
        if(hasValue)++i;
    }
    std::vector<std::string> a={"Museum","--scene","/content/scene.json","--walk","--profile",profile,"--output","/tmp/museum.json"};
    a.insert(a.end(),url.begin(),url.end());
    std::fprintf(stderr,"[renderbench] web profile %s%s\n",profile.c_str(),url.empty()?"":" with URL overrides");
    return a;
}
// --capture on the web: the still lands in the in-memory file system; hand it to the page as
// window.aiverseCapture (PPM bytes) and an "aiverse-capture" event, plus a console line for tools.
void publishWebCapture(const std::string& path){
    EM_ASM({
        try{
            const bytes=FS.readFile(UTF8ToString($0));
            window.aiverseCapture=bytes;
            window.dispatchEvent(new CustomEvent('aiverse-capture',{detail:{bytes:bytes}}));
            console.log('[capture] ready: window.aiverseCapture ('+bytes.length+' bytes, PPM)');
        }catch(e){console.error('[capture] not available: '+e);}
    },path.c_str());
}
// The run report (--output, written at shutdown: framePacing p50/p95, gpuPasses, gpuTimingSupported, walkPose,
// lightCache*) as window.aiverseReport (parsed JSON) and an "aiverse-report" event, for regression tools.
void publishWebReport(const std::string& path){
    EM_ASM({
        try{
            const text=FS.readFile(UTF8ToString($0),{encoding:'utf8'});
            window.aiverseReport=JSON.parse(text);
            window.dispatchEvent(new CustomEvent('aiverse-report',{detail:window.aiverseReport}));
            console.log('[report] ready: window.aiverseReport ('+text.length+' bytes)');
        }catch(e){console.error('[report] not available: '+e);}
    },path.c_str());
}
}
int aiverseMain(int argc, char** argv) {
#elif defined(AIVERSE_MUSEUM_IOS)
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
        const auto web=webArgs(argc,argv);
        std::vector<const char*> args;for(const auto& a:web)args.push_back(a.c_str());
        auto options=aiverse::bench::Options::parse(int(args.size()),args.data());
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
        static bool webFinished=false;   // web capture runs: Bench shut down after the capture (report published)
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
#ifdef __EMSCRIPTEN__
            if(webFinished)return;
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
            if(bench.done){
#ifdef __EMSCRIPTEN__
                static bool published=false;
                if(!published&&bench.captured){published=true;publishWebCapture(bench.options.capture);
                    // The browser never quits the page: finish the run here so the report (frame pacing, GPU passes)
                    // is written and handed to the page; later frames do nothing.
                    bench.shutdown(d);webFinished=true;publishWebReport(bench.options.output);}
#endif
                aiverse::platform::requestQuit();
            }
        };
        cb.event=[&](const aiverse::platform::Event& e){
            if(splash.active&&splash.boot.loading()){   // loading: only the window close / Esc reach the demo
                if(e.type==aiverse::platform::EventType::KeyDown&&e.key==aiverse::platform::Key::Escape)aiverse::platform::requestQuit();
                return;
            }
            bench.walkEvent(e);bench.streaming.event(e);};
        cb.shutdown=[&]{if(splash.active)splash.boot.shutdown();if(!webFinished)bench.shutdown(*device);
#if defined(__APPLE__)
            // macOS ends the process inside [NSApp terminate:] (exit code 0) and never returns from run(): report a
            // failed run here, after the clean shutdown, so scripts see it.
            if(bench.failed){std::fflush(nullptr);std::exit(1);}
#endif
        };
        const int platformResult=aiverse::platform::run(c,cb);
        return platformResult!=0?platformResult:(bench.failed?1:0);
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
