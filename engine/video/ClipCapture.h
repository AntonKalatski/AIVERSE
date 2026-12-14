// REEL: record what a host presents, one call per frame (docs/video.md, stage V4). Glue between a running game
// (gfx::Device presented frames, audio::AudioEngine mixed sound) and ClipRecorder: the game client, Studio's game
// view and capture tools use it the same way.
//
//   ClipCapture clip;
//   clip.start(config, &audio);          // turns on the mixer's output tap
//   ... every frame, inside the gfx frame, before Device::endFrame:
//   clip.frame(device, timeUs);           // asks for this presented frame when one is due, moves the sound over
//   clip.stop(&status);                  // the file is complete when this returns (web: when finished())
//
// Presented frames come from Device::captureNextFrame (top-down RGBA8, every backend). That slot holds one request
// per frame: a tool that asks for the same frame (a screenshot) replaces this frame's picture, which is then
// skipped. At most one request is in flight; backends that deliver a frame or two later simply give fewer pictures.
//
// No GPU twin here: control and I/O under the exemption video.clip_recorder (ClipRecorder.h).
#pragma once
#include "ClipRecorder.h"
#include "engine/audio/Audio.h"
#include "engine/audio/AudioFeed.h"
#include "engine/gfx/Gfx.h"
#include <atomic>
#include <memory>

namespace aiverse::video {

class ClipCapture {
public:
    ~ClipCapture() { stop(); }

    // `audio` may be null (picture only). Sound needs a running mixer (a device, the null backend, or render()).
    bool start(ClipConfig config, audio::AudioEngine* audio, std::string* error = nullptr) {
        stop();
        audio_ = audio && config.sound && audio->running() ? audio : nullptr;
        config.sound = audio_ != nullptr;
        if (audio_) { config.sampleRate = uint32_t(audio_->sampleRate()); config.channels = 2; }
        recorder_ = std::make_shared<ClipRecorder>();
        if (!recorder_->start(config, error)) { recorder_.reset(); audio_ = nullptr; return false; }
        if (audio_) {
            tap_ = audio_->outputTap();
            audio_->setOutputTapEnabled(false);
            tap_->drain();   // nothing from before the start
            audio_->setOutputTapEnabled(true);
        }
        pending_ = std::make_shared<std::atomic<bool>>(false);
        return true;
    }
    bool recording() const { return recorder_ && recorder_->recording(); }

    // Inside a gfx frame (before endFrame). timeUs: the recording clock, microseconds since start().
    // picture = false: only the sound moves this frame (the host needs the frame capture slot itself).
    void frame(gfx::Device& device, int64_t timeUs, bool picture = true) {
        if (!recorder_) return;
        moveSound();
        if (picture && recorder_->recording() && !pending_->load() && recorder_->frameDue(timeUs)) {
            pending_->store(true);
            std::weak_ptr<ClipRecorder> weak = recorder_;
            auto pending = pending_;
            device.captureNextFrame([weak, pending, timeUs](int w, int h, std::vector<uint8_t> rgba) {
                pending->store(false);
                if (auto r = weak.lock(); r && w > 0 && h > 0) r->pushFrame(w, h, std::move(rgba), timeUs);
            });
        }
        recorder_->pump();
    }

    // Ends the clip; with `result` the final status (path, size, frames, codecs).
    bool stop(ClipStatus* result = nullptr) {
        if (!recorder_) { if (result) *result = last_; return false; }
        moveSound();
        if (audio_) audio_->setOutputTapEnabled(false);
        const bool ok = recorder_->stop(&last_);
        if (result) *result = last_;
        // Unthreaded with an asynchronous encoder: keep the recorder until it finishes (pump()).
        if (recorder_->finished()) recorder_.reset();
        audio_ = nullptr;
        tap_.reset();
        return ok;
    }
    // Unthreaded recorders that are still finishing after stop(): call every frame until it returns true.
    bool pumpFinish(ClipStatus* result = nullptr) {
        if (!recorder_) return true;
        recorder_->pump();
        if (!recorder_->finished()) return false;
        last_ = recorder_->status();
        if (result) *result = last_;
        recorder_.reset();
        return true;
    }
    ClipStatus status() const { return recorder_ ? recorder_->status() : last_; }

private:
    void moveSound() {
        if (!tap_ || !recorder_) return;
        float buf[4096];
        for (size_t n; (n = std::min(tap_->available(), sizeof buf / sizeof buf[0])) >= 2;) {
            n -= n % 2;
            tap_->read(buf, n);
            recorder_->pushSound(std::span<const float>(buf, n));
        }
    }

    std::shared_ptr<ClipRecorder> recorder_;
    std::shared_ptr<std::atomic<bool>> pending_;
    audio::AudioEngine* audio_ = nullptr;
    std::shared_ptr<audio::PcmFeed> tap_;
    ClipStatus last_;
};

} // namespace aiverse::video
