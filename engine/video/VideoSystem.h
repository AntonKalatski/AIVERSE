// REEL presentation system (docs/video.md, stage V2): drives one VideoPlayer, VideoTexture and sound voice per
// entity with VideoSource + VideoPlayback. Runs on the presentation side once per frame (client, Studio viewport,
// headless tools); it reads the authored components, applies play/pause/seek, and writes position/ended back.
//
// Host callbacks keep the system free of game code: resolve() maps a content path to a file, position() gives the
// world position of a positional video. audio and device may be null (silent / CPU-only playback).
#pragma once
#include "VideoAudio.h"
#include "VideoComponents.h"
#include "VideoPlayer.h"
#include "VideoTexture.h"
#include "engine/core/ECS.h"
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace aiverse::video {

class VideoSystem {
public:
    struct Host {
        std::function<std::string(const std::string&)> resolve;          // content path -> file path; empty = as is
        // Optional, wins over resolve: open a content path as bytes (packaged games, mod overlays). Null result = error.
        std::function<std::unique_ptr<ByteSource>(const std::string&)> open;
        std::function<bool(Entity, float& x, float& y, float& z)> position;
        audio::AudioEngine* audio = nullptr;
        gfx::Device* device = nullptr;
        bool threaded = true;                                             // false: deterministic decode in update()
        bool audioClock = true;   // false: game time drives the picture even while the sound plays (fixed-step capture runs)
    };
    struct Instance {
        VideoPlayer player;
        VideoTexture texture;
        std::shared_ptr<audio::Clip> clip;
        audio::VoiceId voice = audio::kNoVoice;
        float lastVoiceTime = 0;
        uint32_t voiceLoops = 0;
        int64_t stallUs = 0;              // game time the voice clock has stood still
        uint32_t seekSerial = 0;
        bool wasPlaying = false;
        bool seekPending = false;
        std::string openedPath;
        std::string error;
        VideoSource applied;
    };

    VideoSystem() = default;
    VideoSystem(const VideoSystem&) = delete;
    VideoSystem& operator=(const VideoSystem&) = delete;
    ~VideoSystem() = default;

    void update(World& world, int64_t dtUs, const Host& host);
    // Stops every voice and releases textures (call before the device or audio engine goes away).
    void clear(const Host& host);

    const Instance* instance(Entity e) const;
    gfx::TextureHandle texture(Entity e) const;
    size_t size() const { return instances_.size(); }

private:
    static uint64_t key(Entity e) { return uint64_t(e.index) | uint64_t(e.gen) << 32; }
    void release(Instance& in, const Host& host);
    std::map<uint64_t, std::unique_ptr<Instance>> instances_;
};

} // namespace aiverse::video
