// REEL platform backend for Windows (docs/video.md, stage V3): H.264 / HEVC / AAC through Media Foundation
// transforms (the system H.264 decoder, the HEVC decoder of the HEVC extension when installed, the AAC decoder).
// Compiled when AIVERSE_VIDEO_WINDOWS is defined; CMake option AIVERSE_VIDEO_MEDIA_FOUNDATION, OFF until the
// backend has passed its device check.
//
// Video: samples go in as Annex B with the parameter sets in front of each keyframe; output is NV12, read with the
// stride and display aperture the transform reports (it changes the format after the first sample).
// Audio: AAC raw payload (MF_MT_USER_DATA = HEAACWAVEINFO tail + AudioSpecificConfig), float32 output.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>

#include <cstring>

namespace aiverse::video {
namespace {

template <class T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T** put() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// Media Foundation on this thread for the lifetime of one decoder.
struct MfScope {
    bool com = false, mf = false;
    MfScope() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com = SUCCEEDED(hr);   // RPC_E_CHANGED_MODE: the thread already has COM, keep it
        mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~MfScope() {
        if (mf) MFShutdown();
        if (com) CoUninitialize();
    }
};

constexpr int64_t k100ns = 10;   // 100-ns units per microsecond

bool findDecoder(const GUID& major, const GUID& subtype, Com<IMFTransform>& out) {
    MFT_REGISTER_TYPE_INFO in{major, subtype};
    IMFActivate** acts = nullptr;
    UINT32 n = 0;
    const GUID category = major == MFMediaType_Video ? MFT_CATEGORY_VIDEO_DECODER : MFT_CATEGORY_AUDIO_DECODER;
    if (FAILED(MFTEnumEx(category, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, &in, nullptr, &acts, &n)))
        return false;
    bool ok = false;
    for (UINT32 i = 0; i < n; ++i) {
        if (!ok && SUCCEEDED(acts[i]->ActivateObject(IID_PPV_ARGS(out.put())))) ok = true;
        acts[i]->Release();
    }
    CoTaskMemFree(acts);
    return ok;
}

// Runs ProcessOutput once. S_OK with `sample` set, MF_E_TRANSFORM_NEED_MORE_INPUT, or MF_E_TRANSFORM_STREAM_CHANGE.
HRESULT pullOutput(IMFTransform* t, Com<IMFSample>& sample) {
    MFT_OUTPUT_STREAM_INFO si{};
    if (FAILED(t->GetOutputStreamInfo(0, &si))) return E_FAIL;
    MFT_OUTPUT_DATA_BUFFER ob{};
    sample.reset();
    const bool provides = si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
    if (!provides) {
        Com<IMFMediaBuffer> buf;
        if (FAILED(MFCreateSample(sample.put())) || FAILED(MFCreateMemoryBuffer(si.cbSize ? si.cbSize : 1 << 20, buf.put())) ||
            FAILED(sample->AddBuffer(buf.p))) return E_FAIL;
        ob.pSample = sample.p;
    }
    DWORD status = 0;
    const HRESULT hr = t->ProcessOutput(0, 1, &ob, &status);
    if (ob.pEvents) ob.pEvents->Release();
    if (provides && ob.pSample) sample.p = ob.pSample;   // we own the transform's sample now
    return hr;
}

class WindowsVideoDecoder final : public VideoDecoder {
public:
    bool open(const Track& t) {
        hevc_ = t.codec == Codec::Hevc;
        if (!(hevc_ ? parseHvcC(t.codecConfig, ps_) : parseAvcC(t.codecConfig, ps_)) || ps_.empty()) return false;
        SpsInfo sps;
        if (hevc_ ? parseHevcSps(ps_.sps[0], sps) : parseH264Sps(ps_.sps[0], sps)) cs_ = colorSpaceFor(sps);
        if (!mf_.mf || !findDecoder(MFMediaType_Video, hevc_ ? MFVideoFormat_HEVC : MFVideoFormat_H264, mft_)) return false;
        Com<IMFMediaType> in;
        if (FAILED(MFCreateMediaType(in.put()))) return false;
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        in->SetGUID(MF_MT_SUBTYPE, hevc_ ? MFVideoFormat_HEVC : MFVideoFormat_H264);
        MFSetAttributeSize(in.p, MF_MT_FRAME_SIZE, t.width, t.height);
        in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (FAILED(mft_->SetInputType(0, in.p, 0))) return false;
        if (!chooseOutput()) return false;
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return true;
    }

    std::string_view backend() const override { return "mediafoundation"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t durationUs, std::vector<VideoFrame>& out) override {
        annexB_.clear();
        const bool key = isKeyframeSample(sample, ps_.nalLengthSize, hevc_);
        if (!appendAnnexB(sample, ps_.nalLengthSize, annexB_, key ? &ps_ : nullptr)) return false;
        Com<IMFSample> s;
        Com<IMFMediaBuffer> buf;
        if (FAILED(MFCreateSample(s.put())) || FAILED(MFCreateMemoryBuffer(DWORD(annexB_.size()), buf.put()))) return false;
        BYTE* dst = nullptr;
        if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
        std::memcpy(dst, annexB_.data(), annexB_.size());
        buf->Unlock();
        buf->SetCurrentLength(DWORD(annexB_.size()));
        s->AddBuffer(buf.p);
        s->SetSampleTime(ptsUs * k100ns);
        s->SetSampleDuration(durationUs * k100ns);
        if (key) s->SetUINT32(MFSampleExtension_CleanPoint, 1);
        HRESULT hr = mft_->ProcessInput(0, s.p, 0);
        if (hr == MF_E_NOTACCEPTING) {
            if (!drain(out)) return false;
            hr = mft_->ProcessInput(0, s.p, 0);
        }
        return SUCCEEDED(hr) && drain(out);
    }

    void flush(std::vector<VideoFrame>& out) override {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        drain(out);
    }

    void reset() override {
        mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    }

private:
    bool chooseOutput() {
        for (DWORD i = 0;; ++i) {
            Com<IMFMediaType> type;
            if (FAILED(mft_->GetOutputAvailableType(0, i, type.put()))) return false;
            GUID sub{};
            type->GetGUID(MF_MT_SUBTYPE, &sub);
            if (sub != MFVideoFormat_NV12) continue;
            if (FAILED(mft_->SetOutputType(0, type.p, 0))) return false;
            UINT32 w = 0, h = 0;
            MFGetAttributeSize(type.p, MF_MT_FRAME_SIZE, &w, &h);
            width_ = int(w); height_ = int(h);
            UINT32 stride = 0;
            stride_ = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? int(int32_t(stride)) : width_;
            if (stride_ < width_) stride_ = width_;
            MFVideoArea area{};
            if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), nullptr))) {
                cropX_ = area.OffsetX.value; cropY_ = area.OffsetY.value;
                cropW_ = int(area.Area.cx); cropH_ = int(area.Area.cy);
            } else {
                cropX_ = cropY_ = 0; cropW_ = width_; cropH_ = height_;
            }
            UINT32 range = 0;
            if (SUCCEEDED(type->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &range)))
                cs_.range = range == MFNominalRange_0_255 ? YuvRange::Full : YuvRange::Limited;
            return true;
        }
    }

    bool drain(std::vector<VideoFrame>& out) {
        for (int guard = 0; guard < 64; ++guard) {
            Com<IMFSample> s;
            const HRESULT hr = pullOutput(mft_.p, s);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) { if (!chooseOutput()) return false; continue; }
            if (FAILED(hr) || !s) return false;
            if (!copyFrame(s.p, out)) return false;
        }
        return true;
    }

    bool copyFrame(IMFSample* s, std::vector<VideoFrame>& out) {
        Com<IMFMediaBuffer> buf;
        if (FAILED(s->ConvertToContiguousBuffer(buf.put()))) return false;
        BYTE* data = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&data, nullptr, &len))) return false;
        const size_t ys = size_t(stride_), yPlane = ys * size_t(height_);
        bool ok = cropW_ > 0 && cropH_ > 0 && yPlane + ys * size_t((height_ + 1) / 2) <= len;
        if (ok) {
            LONGLONG t = 0, d = 0;
            s->GetSampleTime(&t);
            const uint8_t* y = data + size_t(cropY_) * ys + size_t(cropX_);
            const uint8_t* uv = data + yPlane + size_t(cropY_ / 2) * ys + size_t(cropX_ / 2) * 2;
            out.push_back(nv12Frame(cropW_, cropH_, cs_, y, ys, uv, ys, t / k100ns));
            if (SUCCEEDED(s->GetSampleDuration(&d))) out.back().durationUs = d / k100ns;
        }
        buf->Unlock();
        return ok;
    }

    MfScope mf_;
    Com<IMFTransform> mft_;
    bool hevc_ = false;
    ParameterSets ps_;
    YuvColorSpace cs_{};
    std::vector<uint8_t> annexB_;
    int width_ = 0, height_ = 0, stride_ = 0, cropX_ = 0, cropY_ = 0, cropW_ = 0, cropH_ = 0;
};

class WindowsAudioDecoder final : public AudioDecoder {
public:
    bool open(const Track& t) {
        AacConfig aac;
        if (!parseAudioSpecificConfig(t.codecConfig, aac)) return false;
        rate_ = uint32_t(aac.sampleRate);
        channels_ = uint16_t(aac.channels > 0 ? aac.channels : t.channels);
        if (!rate_ || !channels_ || !mf_.mf || !findDecoder(MFMediaType_Audio, MFAudioFormat_AAC, mft_)) return false;
        Com<IMFMediaType> in;
        if (FAILED(MFCreateMediaType(in.put()))) return false;
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate_);
        in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels_);
        in->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);   // raw access units
        // HEAACWAVEINFO after WAVEFORMATEX: payload type, profile/level (0xFE = unspecified), struct type, reserved.
        std::vector<uint8_t> user = {0, 0, 0xfe, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        user.insert(user.end(), t.codecConfig.begin(), t.codecConfig.end());
        in->SetBlob(MF_MT_USER_DATA, user.data(), UINT32(user.size()));
        if (FAILED(mft_->SetInputType(0, in.p, 0))) return false;
        for (DWORD i = 0;; ++i) {
            Com<IMFMediaType> type;
            if (FAILED(mft_->GetOutputAvailableType(0, i, type.put()))) return false;
            GUID sub{};
            type->GetGUID(MF_MT_SUBTYPE, &sub);
            if (sub != MFAudioFormat_Float) continue;
            if (FAILED(mft_->SetOutputType(0, type.p, 0))) return false;
            UINT32 v = 0;
            if (SUCCEEDED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &v)) && v) rate_ = v;
            if (SUCCEEDED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &v)) && v) channels_ = uint16_t(v);
            break;
        }
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return true;
    }

    std::string_view backend() const override { return "mediafoundation"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, std::vector<AudioBlock>& out) override {
        Com<IMFSample> s;
        Com<IMFMediaBuffer> buf;
        if (FAILED(MFCreateSample(s.put())) || FAILED(MFCreateMemoryBuffer(DWORD(sample.size()), buf.put()))) return false;
        BYTE* dst = nullptr;
        if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
        std::memcpy(dst, sample.data(), sample.size());
        buf->Unlock();
        buf->SetCurrentLength(DWORD(sample.size()));
        s->AddBuffer(buf.p);
        s->SetSampleTime(ptsUs * k100ns);
        if (FAILED(mft_->ProcessInput(0, s.p, 0))) return false;
        for (int guard = 0; guard < 16; ++guard) {
            Com<IMFSample> o;
            const HRESULT hr = pullOutput(mft_.p, o);
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
            if (FAILED(hr) || !o) return false;
            Com<IMFMediaBuffer> ob;
            if (FAILED(o->ConvertToContiguousBuffer(ob.put()))) return false;
            BYTE* data = nullptr;
            DWORD len = 0;
            if (FAILED(ob->Lock(&data, nullptr, &len))) return false;
            AudioBlock b;
            LONGLONG t = 0;
            b.ptsUs = SUCCEEDED(o->GetSampleTime(&t)) ? t / k100ns : ptsUs;
            b.sampleRate = rate_;
            b.channels = channels_;
            b.samples.resize(len / sizeof(float) / channels_ * channels_);
            std::memcpy(b.samples.data(), data, b.samples.size() * sizeof(float));
            ob->Unlock();
            if (!b.samples.empty()) out.push_back(std::move(b));
        }
        return true;
    }

    void reset() override { mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0); }

private:
    MfScope mf_;
    Com<IMFTransform> mft_;
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
};

} // namespace

std::unique_ptr<VideoDecoder> windowsVideoDecoder(const Track& track) {
    if (track.codec != Codec::H264 && track.codec != Codec::Hevc) return nullptr;
    auto d = std::make_unique<WindowsVideoDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

std::unique_ptr<AudioDecoder> windowsAudioDecoder(const Track& track) {
    if (track.codec != Codec::Aac) return nullptr;
    auto d = std::make_unique<WindowsAudioDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

} // namespace aiverse::video
