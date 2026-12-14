// REEL CameraCapture backend for Android (CameraCapture.h): NDK Camera2 (libcamera2ndk, API 24+) with an
// AImageReader in YUV_420_888. Each image is copied as NV12 using the planes' row and pixel strides (handles
// both the semi-planar and the planar layouts vendors deliver). The CAMERA permission must be granted first
// (engine/platform/CameraPermission.h; manifest entry from game.json "camera"); otherwise opening fails.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.camera_capture (CameraCapture.h).
#include "../CameraCapture.h"

#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>

namespace aiverse::video {
namespace {

CameraFacing facingOf(ACameraMetadata* meta) {
    ACameraMetadata_const_entry e{};
    if (ACameraMetadata_getConstEntry(meta, ACAMERA_LENS_FACING, &e) != ACAMERA_OK || e.count == 0) return CameraFacing::Unknown;
    switch (e.data.u8[0]) {
    case ACAMERA_LENS_FACING_FRONT: return CameraFacing::Front;
    case ACAMERA_LENS_FACING_BACK: return CameraFacing::Back;
    default: return CameraFacing::External;
    }
}

std::vector<CameraMode> modesOf(ACameraMetadata* meta) {
    std::vector<CameraMode> modes;
    ACameraMetadata_const_entry e{};
    if (ACameraMetadata_getConstEntry(meta, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &e) != ACAMERA_OK) return modes;
    int fps = 30;
    ACameraMetadata_const_entry r{};
    if (ACameraMetadata_getConstEntry(meta, ACAMERA_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES, &r) == ACAMERA_OK)
        for (uint32_t i = 0; i + 1 < r.count; i += 2) fps = std::max(fps, int(r.data.i32[i + 1]));
    for (uint32_t i = 0; i + 3 < e.count; i += 4) {
        const int32_t format = e.data.i32[i], w = e.data.i32[i + 1], h = e.data.i32[i + 2], input = e.data.i32[i + 3];
        if (input || format != AIMAGE_FORMAT_YUV_420_888) continue;
        modes.push_back({w, h, fps, "nv12"});
    }
    return modes;
}

class AndroidCamera final : public CameraStream {
public:
    ~AndroidCamera() override {
        if (session_) { ACameraCaptureSession_stopRepeating(session_); ACameraCaptureSession_close(session_); }
        if (request_) ACaptureRequest_free(request_);
        if (target_) ACameraOutputTarget_free(target_);
        if (outputs_) ACaptureSessionOutputContainer_free(outputs_);
        if (output_) ACaptureSessionOutput_free(output_);
        if (device_) ACameraDevice_close(device_);
        if (reader_) AImageReader_delete(reader_);   // after the device: no image callback runs past this point
        if (manager_) ACameraManager_delete(manager_);
    }

    bool open(const std::string& id, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
        auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
        sink_ = &sink;
        manager_ = ACameraManager_create();
        ACameraMetadata* meta = nullptr;
        if (ACameraManager_getCameraCharacteristics(manager_, id.c_str(), &meta) != ACAMERA_OK) return fail("camera " + id + " not found");
        const auto modes = modesOf(meta);
        ACameraMetadata_free(meta);
        const CameraMode* mode = chooseCameraMode(modes, cfg.width, cfg.height, cfg.fps);
        if (!mode) return fail("camera has no YUV output");
        w_ = mode->width;
        h_ = mode->height;
        fps_ = cfg.fps;
        cs_.range = YuvRange::Full;   // Camera2 YUV_420_888 is JFIF (full-range BT.601) on most devices
        cs_.matrix = YuvMatrix::Bt601;
        if (AImageReader_new(w_, h_, AIMAGE_FORMAT_YUV_420_888, 3, &reader_) != AMEDIA_OK) return fail("AImageReader_new failed");
        listener_ = {};
        listener_.context = this;
        listener_.onImageAvailable = &AndroidCamera::onImage;
        AImageReader_setImageListener(reader_, &listener_);
        deviceCb_ = {};   // newer NDKs add fields: set by name
        deviceCb_.context = this;
        deviceCb_.onDisconnected = &AndroidCamera::onDisconnected;
        deviceCb_.onError = &AndroidCamera::onError;
        const camera_status_t st = ACameraManager_openCamera(manager_, id.c_str(), &deviceCb_, &device_);
        if (st == ACAMERA_ERROR_PERMISSION_DENIED) return fail("camera permission not granted (engine/platform/CameraPermission.h)");
        if (st != ACAMERA_OK) return fail("ACameraManager_openCamera failed (" + std::to_string(int(st)) + ")");
        ANativeWindow* window = nullptr;
        if (AImageReader_getWindow(reader_, &window) != AMEDIA_OK) return fail("AImageReader_getWindow failed");
        ACaptureSessionOutputContainer_create(&outputs_);
        ACaptureSessionOutput_create(window, &output_);
        ACaptureSessionOutputContainer_add(outputs_, output_);
        ACameraOutputTarget_create(window, &target_);
        if (ACameraDevice_createCaptureRequest(device_, TEMPLATE_RECORD, &request_) != ACAMERA_OK) return fail("createCaptureRequest failed");
        ACaptureRequest_addTarget(request_, target_);
        if (cfg.fps > 0) {
            const int32_t range[2] = {std::min(cfg.fps, 15), cfg.fps};
            ACaptureRequest_setEntry_i32(request_, ACAMERA_CONTROL_AE_TARGET_FPS_RANGE, 2, range);
        }
        sessionCb_ = {};
        sessionCb_.context = this;
        sessionCb_.onClosed = &AndroidCamera::onSession;
        sessionCb_.onReady = &AndroidCamera::onSession;
        sessionCb_.onActive = &AndroidCamera::onSession;
        if (ACameraDevice_createCaptureSession(device_, outputs_, &sessionCb_, &session_) != ACAMERA_OK) return fail("createCaptureSession failed");
        if (ACameraCaptureSession_setRepeatingRequest(session_, nullptr, 1, &request_, nullptr) != ACAMERA_OK) return fail("setRepeatingRequest failed");
        return true;
    }

    std::string_view backend() const override { return "camera2"; }
    int width() const override { return w_; }
    int height() const override { return h_; }
    int fps() const override { return fps_; }

private:
    static void onDisconnected(void* self, ACameraDevice*) { static_cast<AndroidCamera*>(self)->sink_->fail("camera disconnected"); }
    static void onError(void* self, ACameraDevice*, int err) {
        static_cast<AndroidCamera*>(self)->sink_->fail("camera error " + std::to_string(err));
    }
    static void onSession(void*, ACameraCaptureSession*) {}

    static void onImage(void* self, AImageReader* reader) {
        auto* c = static_cast<AndroidCamera*>(self);
        AImage* img = nullptr;
        if (AImageReader_acquireLatestImage(reader, &img) != AMEDIA_OK || !img) return;
        c->copy(img);
        AImage_delete(img);
    }

    void copy(AImage* img) {
        int32_t w = 0, h = 0;
        int64_t ns = 0;
        AImage_getWidth(img, &w);
        AImage_getHeight(img, &h);
        AImage_getTimestamp(img, &ns);
        uint8_t *py = nullptr, *pu = nullptr, *pv = nullptr;
        int ly = 0, lu = 0, lv = 0, sy = 0, su = 0, sv = 0, ps = 0;
        if (AImage_getPlaneData(img, 0, &py, &ly) != AMEDIA_OK || AImage_getPlaneData(img, 1, &pu, &lu) != AMEDIA_OK ||
            AImage_getPlaneData(img, 2, &pv, &lv) != AMEDIA_OK) return;
        AImage_getPlaneRowStride(img, 0, &sy);
        AImage_getPlaneRowStride(img, 1, &su);
        AImage_getPlaneRowStride(img, 2, &sv);
        AImage_getPlanePixelStride(img, 1, &ps);
        if (w <= 0 || h <= 0 || sy < w || ps < 1) return;
        VideoFrame f;
        f.width = w; f.height = h; f.ptsUs = ns / 1000;
        f.layout = PixelLayout::Nv12;
        f.yuv = YuvImage::allocate(w, h, YuvLayout::Nv12, cs_);
        for (int y = 0; y < h; ++y) std::memcpy(&f.yuv.y[size_t(y) * size_t(f.yuv.strideY)], py + size_t(y) * size_t(sy), size_t(w));
        const int cw = chromaWidth(w), ch = chromaHeight(h);
        for (int y = 0; y < ch; ++y) {
            uint8_t* dst = &f.yuv.u[size_t(y) * size_t(f.yuv.strideC)];
            const size_t ru = size_t(y) * size_t(su), rv = size_t(y) * size_t(sv);
            for (int x = 0; x < cw; ++x) {
                const size_t ou = ru + size_t(x) * size_t(ps), ov = rv + size_t(x) * size_t(ps);
                if (ou >= size_t(lu) || ov >= size_t(lv)) return;   // truncated plane: drop the frame
                dst[2 * x] = pu[ou];
                dst[2 * x + 1] = pv[ov];
            }
        }
        sink_->push(std::move(f));
    }

    CameraFrameSink* sink_ = nullptr;
    ACameraManager* manager_ = nullptr;
    ACameraDevice* device_ = nullptr;
    AImageReader* reader_ = nullptr;
    ACaptureSessionOutputContainer* outputs_ = nullptr;
    ACaptureSessionOutput* output_ = nullptr;
    ACameraOutputTarget* target_ = nullptr;
    ACaptureRequest* request_ = nullptr;
    ACameraCaptureSession* session_ = nullptr;
    AImageReader_ImageListener listener_{};
    ACameraDevice_StateCallbacks deviceCb_{};          // kept alive for the device and session lifetime
    ACameraCaptureSession_stateCallbacks sessionCb_{};
    YuvColorSpace cs_{};
    int w_ = 0, h_ = 0, fps_ = 0;
};

} // namespace

std::vector<CameraDevice> androidCameraList() {
    std::vector<CameraDevice> front, rest;
    ACameraManager* mgr = ACameraManager_create();
    ACameraIdList* ids = nullptr;
    if (mgr && ACameraManager_getCameraIdList(mgr, &ids) == ACAMERA_OK && ids) {
        for (int i = 0; i < ids->numCameras; ++i) {
            ACameraMetadata* meta = nullptr;
            if (ACameraManager_getCameraCharacteristics(mgr, ids->cameraIds[i], &meta) != ACAMERA_OK) continue;
            CameraDevice d;
            d.id = std::string("camera2:") + ids->cameraIds[i];
            d.facing = facingOf(meta);
            d.name = std::string(cameraFacingName(d.facing)) + " camera " + ids->cameraIds[i];
            d.modes = modesOf(meta);
            ACameraMetadata_free(meta);
            (d.facing == CameraFacing::Front ? front : rest).push_back(std::move(d));
        }
        ACameraManager_deleteCameraIdList(ids);
    }
    if (mgr) ACameraManager_delete(mgr);
    front.insert(front.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
    return front;   // front camera first (selfie use: mocap, face filters)
}

std::unique_ptr<CameraStream> androidCameraOpen(std::string_view localId, const CameraConfig& cfg, CameraFrameSink& sink, std::string* error) {
    std::string id(localId);
    if (id.empty()) {
        const auto list = androidCameraList();
        if (list.empty()) { if (error) *error = "no camera"; return nullptr; }
        id = list.front().id.substr(8);   // after "camera2:"
    }
    auto cam = std::make_unique<AndroidCamera>();
    if (!cam->open(id, cfg, sink, error)) return nullptr;
    return cam;
}

} // namespace aiverse::video
