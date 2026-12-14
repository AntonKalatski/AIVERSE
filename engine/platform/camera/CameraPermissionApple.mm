// iOS and macOS: AVCaptureDevice authorization for video (iOS 7+, macOS 10.14+). The prompt text is the app's
// NSCameraUsageDescription (aiversebuild writes it from game.json "camera"). The completion handler runs on an
// arbitrary queue: it only flips an atomic the main thread reads.
#include "engine/platform/CameraPermission.h"

#import <AVFoundation/AVFoundation.h>

#include <atomic>

namespace aiverse::platform::camera {
namespace {
std::atomic<int> g_asking{0};
} // namespace

Permission permission() {
    switch ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo]) {
    case AVAuthorizationStatusAuthorized: return Permission::Granted;
    case AVAuthorizationStatusDenied:
    case AVAuthorizationStatusRestricted: return Permission::Denied;
    case AVAuthorizationStatusNotDetermined:
    default: return g_asking.load() ? Permission::Asking : Permission::Unknown;
    }
}

void request() {
    if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] != AVAuthorizationStatusNotDetermined) return;
    if (g_asking.exchange(1)) return;
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL) { g_asking.store(0); }];
}
} // namespace aiverse::platform::camera
