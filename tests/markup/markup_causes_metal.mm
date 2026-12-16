// Offscreen MARKUP acceptance. The platform supplies dimensions and the engine font only.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "apps/client/MarkupCausesView.h"
#include "engine/render/CameraPng.h"
#include "engine/render/ImGuiLayer.h"
#include "tests/AlwaysCheck.h"
#include <fstream>
#include <iterator>

namespace aiverse::platform {
float windowWidth(){return 512;}
float windowHeight(){return 640;}
float dpiScale(){return 1;}
bool isTouchDevice(){return false;}
std::string clipboardText(){return {};}
void setClipboardText(const std::string&){}
bool readContentFile(const std::string& path,std::string& out) {
    if(path!="engine/fonts/ui.ttf"&&path!="fonts/ui.ttf")return false;
    std::ifstream input("engine/assets/fonts/ui.ttf",std::ios::binary);
    out.assign(std::istreambuf_iterator<char>(input),{});
    return !out.empty();
}
}

void captureHistory(const aiverse::markup::CauseReport& r) {
    using namespace aiverse;
    i18n::Localization loc;
    loc.addTable("en",Json::parseFile("engine/assets/lang/en.json"));
    loc.setLanguage("en");
    @autoreleasepool {
        if(!MTLCreateSystemDefaultDevice())std::exit(77);
        auto dev=gfx::createMetalDevice(nullptr);
        AIVERSE_TEST_CHECK(dev&&dev->gpuHealthy());
        render::ImGuiLayer layer;
        AIVERSE_TEST_CHECK(layer.init(*dev));
        gfx::TextureDesc texture{};
        texture.width=512;texture.height=640;texture.format=gfx::PixelFormat::RGBA8;texture.renderTarget=true;
        const auto color=dev->createTexture(texture);
        AIVERSE_TEST_CHECK(color.valid());
        bool delivered=false;
        for(int pass=0;pass<24&&!delivered;++pass) {
            AIVERSE_TEST_CHECK(dev->beginOffscreenFrame());
            layer.newFrame(1./60.);
            ImGui::SetNextWindowSize({512,640});
            ImGui::SetNextWindowPos({0,0});
            ImGui::Begin("MARKUP",nullptr,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted(loc.tr("markup.trace.title").c_str());
            ImGui::Separator();
            client::MarkupCausesView::drawHistory(r,loc);
            ImGui::End();
            gfx::PassDesc desc{};desc.colorTarget=color;
            dev->beginPass(desc);layer.render();dev->endPass();
            if(pass==3) {
                AIVERSE_TEST_CHECK(dev->captureTexture(color,[&](int w,int h,std::vector<uint8_t> bytes) {
                    AIVERSE_TEST_CHECK(w==512&&h==640&&bytes.size()==512*640*4);
                    size_t bright=0;
                    for(size_t i=0;i<bytes.size();i+=4)bright+=bytes[i]>180&&bytes[i+1]>180;
                    AIVERSE_TEST_CHECK(bright>500);
                    if(const auto* out=std::getenv("AIVERSE_MARKUP_CAUSES_PNG"))
                        AIVERSE_TEST_CHECK(render::cameraWritePngRgba8(out,w,h,bytes));
                    delivered=true;
                }));
            }
            dev->endFrame();
        }
        AIVERSE_TEST_CHECK(delivered);
        dev->waitIdle();layer.shutdown();dev->destroyTexture(color);
    }
}
