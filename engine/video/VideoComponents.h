// REEL ECS components (docs/video.md, stage V2). Every playing video is an Entity:
//   VideoSource   what to play and how (authored data, saved with the scene);
//   VideoPlayback play/pause/seek state (saved; the presentation system writes the position back each frame).
// Playback is presentation, not authoritative simulation: no gameplay system reads the position, and multiplayer
// replicates only play/pause/seek (seekSerial) events. Persistence schemas: aiverse.video.source v1,
// aiverse.video.playback v1 (registerVideoComponents).
#pragma once
#include "engine/core/Archive.h"
#include "engine/sim/PersistentEcs.h"
#include <cstdint>
#include <string>

namespace aiverse::video {

struct VideoSource {
    std::string path;             // content-relative path of the .mp4 / .mov
    bool autoplay = true;
    bool loop = false;
    bool muted = false;
    bool positional = false;      // sound comes from the entity's position (needs the host's position callback)
    int32_t volumePermille = 1000;  // 0..4000
    int32_t ratePermille = 1000;  // 1000 = normal speed
    bool operator==(const VideoSource&) const = default;
};

struct VideoPlayback {
    bool playing = false;
    int64_t positionUs = 0;       // written by VideoSystem; with a new seekSerial: the seek target
    uint32_t seekSerial = 0;      // bump to request a seek to positionUs
    bool ended = false;           // reached the end (non-looping)
    bool operator==(const VideoPlayback&) const = default;
};

inline constexpr char kVideoSourceSchema[] = "aiverse.video.source";
inline constexpr char kVideoPlaybackSchema[] = "aiverse.video.playback";

inline void io(Archive& a, VideoSource& s) {
    io(a, s.path);
    uint8_t flags = uint8_t((s.autoplay ? 1 : 0) | (s.loop ? 2 : 0) | (s.muted ? 4 : 0) | (s.positional ? 8 : 0));
    io(a, flags);
    s.autoplay = flags & 1; s.loop = flags & 2; s.muted = flags & 4; s.positional = flags & 8;
    io(a, s.volumePermille);
    io(a, s.ratePermille);
}
inline void io(Archive& a, VideoPlayback& p) {
    uint8_t flags = uint8_t((p.playing ? 1 : 0) | (p.ended ? 2 : 0));
    io(a, flags);
    p.playing = flags & 1; p.ended = flags & 2;
    io(a, p.positionUs);
    io(a, p.seekSerial);
}

inline void registerVideoComponents(PersistentEcsRegistry& registry, World& world) {
    registry.registerComponent<VideoSource>(world, kVideoSourceSchema, 1);
    registry.registerComponent<VideoPlayback>(world, kVideoPlaybackSchema, 1);
}

} // namespace aiverse::video
