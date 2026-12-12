#include "bake_gpu_fixture.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
int main() {
    @autoreleasepool {
        // Keep the layer alive for the whole run: the device stores it as its surface.
        CAMetalLayer* __attribute__((objc_precise_lifetime)) layer=[CAMetalLayer layer];
        layer.device=MTLCreateSystemDefaultDevice();
        if(!layer.device)return 77;
        layer.drawableSize=CGSizeMake(8,8);
        auto d=aiverse::gfx::createMetalDevice((__bridge void*)layer);
        if(!d)return 1;
        return aiverse::computegpu::test::runLightBake(*d);
    }
}
