// Runtime CPU/GPU switch of the game's ORCA solve on Metal: checksums must not depend on the path. Exit 77 = no Metal.
// As in the game client, the compute device is a second device (nullptr layer) next to a layer-backed one.
#include "GameOrcaGpuCheck.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
int main() {
    @autoreleasepool {
        auto layer=[CAMetalLayer layer];
        layer.device=MTLCreateSystemDefaultDevice();
        if(!layer.device)return 77;
        layer.drawableSize=CGSizeMake(8,8);
        auto d=aiverse::gfx::createMetalDevice((__bridge void*)layer);
        if(!d)return 1;
        return aiverse::compute_check::runGameOrcaGpuCheck(*d,"Metal",[]{return aiverse::gfx::createMetalDevice(nullptr);});
    }
}
