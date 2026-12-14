// REEL CameraCapture backend for macOS and iOS (CameraCapture.h): AVCaptureSession with an
// AVCaptureVideoDataOutput delivering NV12 ('420v' / '420f') on a private serial queue; the newest frame goes to
// the sink. Ask for permission first (engine/platform/CameraPermission.h); without it open() fails with
// "camera permission not granted". Built with ARC.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.camera_capture (CameraCapture.h).
#include "../CameraCapture.h"
#include "../VideoCodecPlatform.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <algorithm>
#include <cstdlib>

@interface AiverseReelCameraDelegate : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
@property(nonatomic, assign) aiverse::video::CameraFrameSink* sink;
@end

@implementation AiverseReelCameraDelegate
- (void)captureOutput:(AVCaptureOutput*)output didOutputSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection*)connection {
    (void)output; (void)connection;
    using namespace aiverse::video;
    CameraFrameSink* sink = self.sink;
    CVImageBufferRef pb = CMSampleBufferGetImageBuffer(buffer);
    if (!sink || !pb) return;
    if (CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return;
    const OSType fmt = CVPixelBufferGetPixelFormatType(pb);
    const int w = int(CVPixelBufferGetWidth(pb)), h = int(CVPixelBufferGetHeight(pb));
    const auto* y = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 0));
    const auto* uv = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 1));
    if (y && uv && (fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange || fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)) {
        YuvColorSpace cs;
        cs.matrix = h > 576 ? YuvMatrix::Bt709 : YuvMatrix::Bt601;
        cs.range = fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ? YuvRange::Full : YuvRange::Limited;
        const CMTime t = CMSampleBufferGetPresentationTimeStamp(buffer);
        const int64_t us = CMTIME_IS_VALID(t) ? CMTimeConvertScale(t, 1000000, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value : 0;
        sink->push(nv12Frame(w, h, cs, y, CVPixelBufferGetBytesPerRowOfPlane(pb, 0), uv, CVPixelBufferGetBytesPerRowOfPlane(pb, 1), us));
    }
    CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
}
@end

namespace aiverse::video {
namespace {

NSArray<AVCaptureDevice*>* videoDevices() {
    NSMutableArray<AVCaptureDeviceType>* types = [NSMutableArray arrayWithObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
#if TARGET_OS_OSX
    if (@available(macOS 14.0, *)) [types addObject:AVCaptureDeviceTypeExternal];
    else [types addObject:AVCaptureDeviceTypeExternalUnknown];
    if (@available(macOS 13.0, *)) [types addObject:AVCaptureDeviceTypeDeskViewCamera];
    if (@available(macOS 14.0, *)) [types addObject:AVCaptureDeviceTypeContinuityCamera];
#else
    [types addObject:AVCaptureDeviceTypeBuiltInUltraWideCamera];
    [types addObject:AVCaptureDeviceTypeBuiltInTelephotoCamera];
#endif
    AVCaptureDeviceDiscoverySession* s = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
                                                                                                mediaType:AVMediaTypeVideo
                                                                                                 position:AVCaptureDevicePositionUnspecified];
    return s.devices;
}

CameraFacing facingOf(AVCaptureDevice* d) {
    switch (d.position) {
    case AVCaptureDevicePositionFront: return CameraFacing::Front;
    case AVCaptureDevicePositionBack: return CameraFacing::Back;
    default: return CameraFacing::External;
    }
}

std::vector<CameraMode> modesOf(AVCaptureDevice* d) {
    std::vector<CameraMode> modes;
    for (AVCaptureDeviceFormat* f in d.formats) {
        const CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(f.formatDescription);
        int fps = 0;
        for (AVFrameRateRange* r in f.videoSupportedFrameRateRanges) fps = std::max(fps, int(r.maxFrameRate + 0.5));
        bool dup = false;
        for (auto& m : modes)
            if (m.width == dim.width && m.height == dim.height) { m.fps = std::max(m.fps, fps); dup = true; }
        if (!dup) modes.push_back({int(dim.width), int(dim.height), fps, "nv12"});
    }
    return modes;
}

class AppleCamera final : public CameraStream {
public:
    ~AppleCamera() override {
        if (session_) [session_ stopRunning];   // synchronous: no callback runs after this returns
        if (delegate_) delegate_.sink = nullptr;
        session_ = nil;
        delegate_ = nil;
    }

    bool open(AVCaptureDevice* device, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
        auto fail = [&](const char* why) { if (error) *error = why; return false; };
        if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] != AVAuthorizationStatusAuthorized)
            return fail("camera permission not granted (engine/platform/CameraPermission.h)");
        NSError* err = nil;
        AVCaptureDeviceInput* input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&err];
        if (!input) return fail("cannot open the camera device");
        // The format closest to the wish.
        AVCaptureDeviceFormat* best = nil;
        int64_t bestScore = 0;
        for (AVCaptureDeviceFormat* f in device.formats) {
            const CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(f.formatDescription);
            double maxFps = 0;
            for (AVFrameRateRange* r in f.videoSupportedFrameRateRanges) maxFps = std::max(maxFps, r.maxFrameRate);
            int64_t score = int64_t(std::abs(dim.width - cfg.width) + std::abs(dim.height - cfg.height)) * 1000;
            if (cfg.fps > 0 && maxFps + 0.5 < cfg.fps) score += int64_t((cfg.fps - maxFps) * 400);
            if (!best || score < bestScore) { best = f; bestScore = score; }
        }
        session_ = [[AVCaptureSession alloc] init];
        [session_ beginConfiguration];
        if (![session_ canAddInput:input]) { [session_ commitConfiguration]; return fail("camera input refused by the session"); }
        [session_ addInput:input];
        if (best && [device lockForConfiguration:&err]) {
            device.activeFormat = best;
            if (cfg.fps > 0) {
                for (AVFrameRateRange* r in best.videoSupportedFrameRateRanges)
                    if (cfg.fps >= r.minFrameRate - 0.01 && cfg.fps <= r.maxFrameRate + 0.01) {
                        device.activeVideoMinFrameDuration = CMTimeMake(1, cfg.fps);
                        device.activeVideoMaxFrameDuration = CMTimeMake(1, cfg.fps);
                        fps_ = cfg.fps;
                        break;
                    }
            }
            [device unlockForConfiguration];
        }
        AVCaptureVideoDataOutput* output = [[AVCaptureVideoDataOutput alloc] init];
        output.alwaysDiscardsLateVideoFrames = YES;
        output.videoSettings = @{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)};
        delegate_ = [[AiverseReelCameraDelegate alloc] init];
        delegate_.sink = &sink;
        queue_ = dispatch_queue_create("aiverse.reel.camera", DISPATCH_QUEUE_SERIAL);
        [output setSampleBufferDelegate:delegate_ queue:queue_];
        if (![session_ canAddOutput:output]) { [session_ commitConfiguration]; return fail("camera output refused by the session"); }
        [session_ addOutput:output];
        [session_ commitConfiguration];
        const CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(device.activeFormat.formatDescription);
        w_ = int(dim.width);
        h_ = int(dim.height);
        [session_ startRunning];
        return true;
    }

    std::string_view backend() const override { return "avfoundation"; }
    int width() const override { return w_; }
    int height() const override { return h_; }
    int fps() const override { return fps_; }

private:
    AVCaptureSession* session_ = nil;
    AiverseReelCameraDelegate* delegate_ = nil;
    dispatch_queue_t queue_ = nil;
    int w_ = 0, h_ = 0, fps_ = 0;
};

} // namespace

std::vector<CameraDevice> appleCameraList() {
    std::vector<CameraDevice> out;
    @autoreleasepool {
        NSArray<AVCaptureDevice*>* devices = videoDevices();
        // Front camera first on phones (selfie use: mocap, face filters).
        for (int pass = 0; pass < 2; ++pass)
            for (AVCaptureDevice* d in devices) {
                if ((pass == 0) != (d.position == AVCaptureDevicePositionFront)) continue;
                CameraDevice c;
                c.id = std::string("avfoundation:") + d.uniqueID.UTF8String;
                c.name = d.localizedName.UTF8String;
                c.facing = facingOf(d);
                c.modes = modesOf(d);
                out.push_back(std::move(c));
            }
    }
    return out;
}

std::unique_ptr<CameraStream> appleCameraOpen(std::string_view localId, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
    @autoreleasepool {
        AVCaptureDevice* device = nil;
        if (localId.empty()) {
            const auto list = appleCameraList();
            if (!list.empty()) localId = std::string_view(list.front().id).substr(13);   // after "avfoundation:"
            if (!localId.empty())
                device = [AVCaptureDevice deviceWithUniqueID:[[NSString alloc] initWithBytes:localId.data() length:localId.size() encoding:NSUTF8StringEncoding]];
        } else {
            device = [AVCaptureDevice deviceWithUniqueID:[[NSString alloc] initWithBytes:localId.data() length:localId.size() encoding:NSUTF8StringEncoding]];
        }
        if (!device) { if (error) *error = "camera not found"; return nullptr; }
        auto cam = std::make_unique<AppleCamera>();
        if (!cam->open(device, cfg, sink, error)) return nullptr;
        return cam;
    }
}

} // namespace aiverse::video
