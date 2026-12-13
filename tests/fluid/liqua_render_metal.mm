// LIQUA surface rendering on Metal (Mac quick gate, AIVERSE_SPATIUM_METAL_GPU_TESTS=ON).
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "liqua_render_fixture.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
namespace aiverse::platform {
bool readContentFile(const std::string&, std::string& out) { out.clear(); return false; }
}
int main(int argc, char** argv) {
    @autoreleasepool {
        // Keep the layer alive for the whole run: the device stores it as its surface.
        CAMetalLayer* __attribute__((objc_precise_lifetime)) layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        if (!layer.device) return 77;
        layer.drawableSize = CGSizeMake(8, 8);
        auto d = aiverse::gfx::createMetalDevice((__bridge void*)layer);
        if (!d) return 1;
        return aiverse::fluid::test::runLiquaRender(*d, argc > 1 ? argv[1] : ".", "metal");
    }
}
