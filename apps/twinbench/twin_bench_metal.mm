// aiverse_twin_bench (Metal): CPU reference vs GPU twin timings and parity. Exit 77 = no Metal device.
#include "TwinBenchReport.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
// GfxMetal.mm is compiled into this runner; packaged Metal artifacts are not used (same stub as the other Metal runners).
namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
int main(int argc, char** argv) {
    @autoreleasepool {
        aiverse::twinbench::BenchArgs args;
        if (!aiverse::twinbench::parseArgs(argc, argv, args)) return 2;
        auto layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        if (!layer.device) { std::printf("SKIP no Metal device\n"); return 77; }
        layer.drawableSize = CGSizeMake(8, 8);
        auto d = aiverse::gfx::createMetalDevice((__bridge void*)layer);
        if (!d) return 1;
        auto cases = aiverse::twinbench::makeTwinBenchCases();
        return aiverse::twinbench::report(*d, aiverse::compute::runTwinBench(*d, cases, args.options), args);
    }
}
