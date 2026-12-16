// Full-screen videos in the game client (docs/video.md, stage V5): intros and cutscenes over the whole screen,
// skippable with the InputFlow action Video.Skip (Escape / Space / Enter / click / tap / gamepad A or Start by
// default, rebindable; its own owner-scoped context that takes all input while a video shows).
//
// Every full-screen video is an entity with VideoSource + VideoPlayback + VideoFullscreen, played by a VideoSystem:
//   - the match world's own entities (map components.VideoSource + components.VideoFullscreen, scripts, mods);
//   - videos the client starts outside a match (game.json "intro": {"video", "skippable", "fit"} before the menu,
//     UI scripts' game.playVideo(path, {skippable, fit})) live in a small presentation World of this class.
// The newest unfinished one is drawn last in the frame (VideoOverlay.h). When one ends or is skipped the UI hears
// game.on("video_ended", {path, skipped}). AIVERSE_INTRO=<content path> plays that video as the intro (tools), AIVERSE_INTRO=off none.
#pragma once
#include "engine/core/ECS.h"
#include "engine/video/VideoComponents.h"

#include <functional>
#include <memory>
#include <string>

namespace aiverse {
class Json;
namespace audio { class AudioEngine; }
namespace gfx { class Device; }
namespace platform { struct Event; }
namespace video { class ByteSource; class VideoSystem; }
} // namespace aiverse

namespace aiverse::client {

// Content path -> bytes for video (loose file streamed from disk, packaged content read whole). ClientVideo.cpp.
std::unique_ptr<video::ByteSource> openContentVideo(const std::string& path);

class ClientCutscene {
public:
    ClientCutscene();
    ~ClientCutscene();
    ClientCutscene(const ClientCutscene&) = delete;
    ClientCutscene& operator=(const ClientCutscene&) = delete;

    void configure(const Json& manifest);   // game.json "intro"
    void startIntro();                      // once, when the menu first shows
    // UI scripts: plays a full-screen video outside the match world. False with a reason for a bad path.
    bool play(const std::string& path, bool skippable, video::VideoFit fit, std::string* error = nullptr);

    using Ended = std::function<void(const std::string& path, bool skipped)>;
    // Once per frame: own videos advance; the match's full-screen entity (if any) is looked up in `match`.
    void frame(gfx::Device& device, audio::AudioEngine& audio, double dt, World* match, video::VideoSystem* matchVideo,
               const Ended& ended);
    void draw(gfx::Device& device);         // last in the frame, after the UI
    // True while a full-screen video shows: the event went to Video.Skip and nothing else may use it.
    bool onEvent(const platform::Event& e);
    bool showing() const;
    void shutdown(audio::AudioEngine* audio, gfx::Device* device);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aiverse::client
