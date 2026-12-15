// Standalone iOS PULSE smoke. Exercise the real Metal command buffer, including
// a pixel blit on every frame. No gameplay, account, profile or installer code.
#import <Metal/Metal.h>
#import <TargetConditionals.h>
#if !TARGET_OS_SIMULATOR
#import <UIKit/UIKit.h>
#endif
#include "engine/gfx/Gfx.h"
#include "apps/client/ClientPulse.h"
#include <chrono>
#include <filesystem>
#include <sstream>

namespace {
using namespace aiverse;
using Clock = std::chrono::steady_clock;
constexpr int frames = 24;

int run(const std::filesystem::path& out, bool tagged) {
    if (!MTLCreateSystemDefaultDevice()) return 71;
    int good = 0, bad = 0;
    auto dev = gfx::createMetalDevice(nullptr);
    if (!dev || dev->info().backend != gfx::Backend::Metal || !dev->supportsOffscreenFrames()) return 72;
    const auto tex = dev->createTexture({.width=512, .height=512, .renderTarget=true});
    if (!tex.valid()) return 73;
    const auto base = out / (tagged ? "on" : "off");
    auto capture = client::ClientPulse::start(*dev, (base.string()+".jsonl").c_str(), "0", tagged);
    if (!capture) return 74;
    auto& router = dev->gpuTimingRouter();
    const auto observer = router.subscribe();
    if (!observer) return 75;

    // One extra callback closes the last interval. Its own duration is unknown.
    for (int n=1; n<=frames+1; ++n) @autoreleasepool {
        if (!dev->beginOffscreenFrame()) return 76;
        const auto* sample = capture->begin(*dev, Clock::now(), false);
        const auto serial = static_cast<uint64_t>(n);
        if (!sample || sample->frame != serial || sample->serial != serial || dev->frameSerial() != serial) return 77;
        if (!router.request(*dev, observer, serial)) return 78;
        const bool red = n % 2;
        dev->beginPass({.colorTarget=tex, .clearColor={float(red),float(!red),0,1}});
        dev->endPass();
        if (!dev->readTexturePixelAsync(tex, 17, 23, [&,red](std::vector<uint8_t> v) {
            if (v.size()==4 && v[0]==255*red && v[1]==255*!red && v[2]==0 && v[3]==255) ++good;
            else ++bad;
        })) return 79;
        capture->finish(Clock::now());
        dev->endFrame();
        capture->afterFrame(Clock::now());
    }
    if (!dev->waitIdle() || !dev->gpuHealthy()) return 80;
    if (!capture->shutdown(*dev)) return 81;
    // The control run has no PULSE GPU subscription. Its observer must poll.
    router.poll(*dev);
    const auto timed = router.take(observer);
    router.unsubscribe(observer);
    dev->destroyTexture(tex);
    if (good != frames+1 || bad || timed.size() != frames+1 ||
        router.droppedResults() || router.pendingRequests() || router.unownedResults()) return 82;
    std::ostringstream samples;
    samples.precision(17);
    for (const auto& result : timed) {
        if (!result.valid || !std::isfinite(result.milliseconds) || result.milliseconds <= 0) return 83;
        samples << result.tag << ' ' << result.milliseconds << '\n';
    }
    platform::writeNewFileDurably(base.string()+".txt", samples.str(), "metal observer");
    return 0;
}

int check(const char* root) {
    if (!root || !*root) return 70;
    try {
        for (bool tagged : {true,false})
            if (int status = run(root, tagged)) return status;
        return 0;
    } catch (...) { return 84; }
}
} // namespace

#if TARGET_OS_SIMULATOR
int main() {
    @autoreleasepool { return check(std::getenv("PULSE_CWD")); }
}
#else
// The standalone device host only shows status. The checker reads the two
// traces and observer files from the app's own initially empty Documents.
@interface PulseScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic,strong) UIWindow* window;
@end
@implementation PulseScene
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
    UIViewController* vc = [UIViewController new];
    UILabel* label = [UILabel new];
    label.backgroundColor = UIColor.systemBackgroundColor;
    label.textColor = UIColor.labelColor;
    label.textAlignment = NSTextAlignmentCenter;
    label.numberOfLines = 0;
    label.text = @"PULSE · Metal";
    vc.view = label;
    self.window.rootViewController = vc;
    [self.window makeKeyAndVisible];
    dispatch_async(dispatch_get_main_queue(), ^{
        NSURL* out = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
        const int status = check(out.fileSystemRepresentation);
        label.text = status ? [NSString stringWithFormat:@"PULSE · Metal\nError %d", status]
                            : @"PULSE · Metal\n✓";
        [[NSString stringWithFormat:@"%d", status] writeToURL:[out URLByAppendingPathComponent:@"status.txt"]
                                                 atomically:YES encoding:NSUTF8StringEncoding error:nil];
    });
}
@end
@interface PulseHost : UIResponder <UIApplicationDelegate>
@end
@implementation PulseHost
- (UISceneConfiguration*)application:(UIApplication*)app configurationForConnectingSceneSession:(UISceneSession*)session
                             options:(UISceneConnectionOptions*)options {
    UISceneConfiguration* config = [[UISceneConfiguration alloc] initWithName:@"PULSE" sessionRole:session.role];
    config.delegateClass = [PulseScene class];
    return config;
}
@end
int main(int argc, char** argv) {
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass([PulseHost class])); }
}
#endif
