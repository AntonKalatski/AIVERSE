#include "AudioCapture.h"
#include "MiniaudioConfig.h"

#include <algorithm>
#include <cstring>

namespace aiverse::audio {

struct AudioCapture::Impl {
    ma_context ctx{};
    ma_device dev{};
    bool ctxOk = false, devOk = false, source = false, running = false;
    std::string error;
    int rate = 48000;
    std::unique_ptr<PcmFeed> feed;
};

namespace {
void captureCallback(ma_device* d, void* /*out*/, const void* in, ma_uint32 frames) {
    auto* feed = static_cast<PcmFeed*>(d->pUserData);
    if (feed && in) feed->write(static_cast<const float*>(in), size_t(frames));
}
} // namespace

std::vector<std::string> captureDevices() {
    std::vector<std::string> out;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return out;
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    if (ma_context_get_devices(&ctx, nullptr, nullptr, &infos, &count) == MA_SUCCESS)
        for (ma_uint32 i = 0; i < count; ++i) out.emplace_back(infos[i].name);
    ma_context_uninit(&ctx);
    return out;
}

AudioCapture::AudioCapture() : impl_(std::make_unique<Impl>()) {}
AudioCapture::~AudioCapture() { close(); }

bool AudioCapture::open(const CaptureConfig& cfg) {
    close();
    Impl& m = *impl_;
    m.rate = cfg.sampleRate > 0 ? cfg.sampleRate : 48000;
    m.feed = std::make_unique<PcmFeed>(m.rate, size_t(m.rate));   // one second of slack
    ma_context_config cc = ma_context_config_init();
    // iOS: recording needs the play-and-record session; keep other apps' audio and route to the speaker.
    cc.coreaudio.sessionCategory = ma_ios_session_category_play_and_record;
    cc.coreaudio.sessionCategoryOptions = ma_ios_session_category_option_mix_with_others |
                                          ma_ios_session_category_option_default_to_speaker |
                                          ma_ios_session_category_option_allow_bluetooth;
    const ma_backend nullBackend[] = {ma_backend_null};
    if (ma_context_init(cfg.nullBackend ? nullBackend : nullptr, cfg.nullBackend ? 1 : 0, &cc, &m.ctx) != MA_SUCCESS) {
        m.error = "audio backend unavailable";
        return false;
    }
    m.ctxOk = true;
    ma_device_config dc = ma_device_config_init(ma_device_type_capture);
    dc.capture.format = ma_format_f32;
    dc.capture.channels = 1;
    dc.sampleRate = ma_uint32(m.rate);
    dc.periodSizeInMilliseconds = ma_uint32(std::max(1, cfg.periodMs));
    // Android: the voice-communication preset turns on the platform echo canceller, noise suppressor and AGC.
    // Browsers apply echoCancellation by default to getUserMedia audio; iOS/macOS/desktop keep the raw signal and
    // rely on the voice DSP (engine/voice/VoiceDsp.h) plus speaker ducking.
    dc.aaudio.inputPreset = ma_aaudio_input_preset_voice_communication;
    dc.opensl.recordingPreset = ma_opensl_recording_preset_voice_communication;
    dc.dataCallback = captureCallback;
    dc.pUserData = m.feed.get();
    ma_device_id chosen{};
    bool haveId = false;
    if (!cfg.device.empty()) {
        ma_device_info* infos = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&m.ctx, nullptr, nullptr, &infos, &count) == MA_SUCCESS)
            for (ma_uint32 i = 0; i < count; ++i)
                if (cfg.device == infos[i].name) { chosen = infos[i].id; haveId = true; break; }
    }
    if (haveId) dc.capture.pDeviceID = &chosen;
    if (ma_device_init(&m.ctx, &dc, &m.dev) != MA_SUCCESS) {
        m.error = "no microphone (or permission denied)";
        close();
        return false;
    }
    m.devOk = true;
    if (ma_device_start(&m.dev) != MA_SUCCESS) {
        m.error = "cannot start the microphone";
        close();
        return false;
    }
    m.running = true;
    return true;
}

void AudioCapture::openSource(int sampleRate) {
    close();
    Impl& m = *impl_;
    m.rate = sampleRate > 0 ? sampleRate : 48000;
    m.feed = std::make_unique<PcmFeed>(m.rate, size_t(m.rate) * 4);
    m.source = true;
}

void AudioCapture::push(const float* mono, size_t n) {
    if (impl_->source && impl_->feed) impl_->feed->write(mono, n);
}

void AudioCapture::close() {
    Impl& m = *impl_;
    if (m.devOk) { ma_device_uninit(&m.dev); m.devOk = false; }
    if (m.ctxOk) { ma_context_uninit(&m.ctx); m.ctxOk = false; }
    m.running = m.source = false;
    m.feed.reset();
}

bool AudioCapture::ok() const { return impl_->source || impl_->devOk; }
bool AudioCapture::isDevice() const { return impl_->devOk; }
const std::string& AudioCapture::error() const { return impl_->error; }
int AudioCapture::sampleRate() const { return impl_->rate; }
size_t AudioCapture::available() const { return impl_->feed ? impl_->feed->available() : 0; }

size_t AudioCapture::read(float* mono, size_t n) {
    if (!impl_->feed) return 0;
    const size_t got = std::min(n, impl_->feed->available());
    return got ? impl_->feed->read(mono, got) : 0;
}

void AudioCapture::setPaused(bool paused) {
    Impl& m = *impl_;
    if (!m.devOk) return;
    if (paused && m.running) { ma_device_stop(&m.dev); m.running = false; if (m.feed) m.feed->drain(); }
    else if (!paused && !m.running) m.running = ma_device_start(&m.dev) == MA_SUCCESS;
}

} // namespace aiverse::audio
