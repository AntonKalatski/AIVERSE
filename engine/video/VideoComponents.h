// REEL ECS components (docs/video.md, stage V2). Every playing video is an Entity:
//   VideoSource   what to play and how (authored data, saved with the scene);
//   VideoPlayback play/pause/seek state (saved; the presentation system writes the position back each frame);
//   VideoFullscreen   (stage V5) the picture covers the whole screen while it plays (intro, cutscene), optionally
//                     skippable with the Video.Skip action (VideoInput.h); the host draws it (VideoOverlay.h).
// Playback is presentation, not authoritative simulation: no gameplay system reads the position, and multiplayer
// replicates only play/pause/seek (seekSerial) events. Persistence schemas: aiverse.video.source v2,
// aiverse.video.playback v1, aiverse.video.fullscreen v1 (registerVideoComponents).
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
    int32_t screenMaterial = -1;  // material of the entity's model that shows the picture (-1: none, sound/texture only)
    int32_t glowPermille = 1000;  // screen emission, 1000 = the picture's own brightness
    bool operator==(const VideoSource&) const = default;
};

struct VideoPlayback {
    bool playing = false;
    int64_t positionUs = 0;       // written by VideoSystem; with a new seekSerial: the seek target
    uint32_t seekSerial = 0;      // bump to request a seek to positionUs
    bool ended = false;           // reached the end (non-looping)
    bool operator==(const VideoPlayback&) const = default;
};

enum class VideoFit : uint8_t { Contain = 0, Cover = 1 };   // whole picture with black bars / fill the screen, crop

struct VideoFullscreen {
    bool skippable = true;        // Video.Skip ends it (sets VideoPlayback ended, playing = false, skipped)
    VideoFit fit = VideoFit::Contain;
    bool skipped = false;         // written by the host when the player skipped it
    bool operator==(const VideoFullscreen&) const = default;
};

inline constexpr char kVideoSourceSchema[] = "aiverse.video.source";
inline constexpr char kVideoFullscreenSchema[] = "aiverse.video.fullscreen";
inline constexpr char kVideoPlaybackSchema[] = "aiverse.video.playback";

inline void io(Archive& a, VideoSource& s) {
    io(a, s.path);
    uint8_t flags = uint8_t((s.autoplay ? 1 : 0) | (s.loop ? 2 : 0) | (s.muted ? 4 : 0) | (s.positional ? 8 : 0));
    io(a, flags);
    s.autoplay = flags & 1; s.loop = flags & 2; s.muted = flags & 4; s.positional = flags & 8;
    io(a, s.volumePermille);
    io(a, s.ratePermille);
    io(a, s.screenMaterial);
    io(a, s.glowPermille);
}
inline void io(Archive& a, VideoPlayback& p) {
    uint8_t flags = uint8_t((p.playing ? 1 : 0) | (p.ended ? 2 : 0));
    io(a, flags);
    p.playing = flags & 1; p.ended = flags & 2;
    io(a, p.positionUs);
    io(a, p.seekSerial);
}

inline void io(Archive& a, VideoFullscreen& f) {
    uint8_t flags = uint8_t((f.skippable ? 1 : 0) | (f.skipped ? 2 : 0));
    uint8_t fit = uint8_t(f.fit);
    io(a, flags);
    io(a, fit);
    f.skippable = flags & 1; f.skipped = flags & 2;
    f.fit = fit == 1 ? VideoFit::Cover : VideoFit::Contain;
}

inline void registerVideoComponents(PersistentEcsRegistry& registry, World& world) {
    registry.registerComponent<VideoSource>(world, kVideoSourceSchema, 2);   // v2: screenMaterial, glowPermille
    registry.registerComponent<VideoPlayback>(world, kVideoPlaybackSchema, 1);
    registry.registerComponent<VideoFullscreen>(world, kVideoFullscreenSchema, 1);
}

} // namespace aiverse::video
