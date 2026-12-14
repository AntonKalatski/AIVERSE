// One-button clip recording in the game client (docs/video.md, stage V4). Clip.Record (default F6, rebindable,
// its own owner-scoped InputFlow context "Clips") starts recording what the player sees and hears; the same action
// stops it and the clip is saved to userDataDir()/clips/clip_<date>_<time>.mp4 (.mov with the built-in codec).
// game.json "clips": false turns it off; an object sets {"fps", "maxWidth", "maxHeight", "bitrateKbps", "sound"}.
// Tools and tests: AIVERSE_CLIP=<path> records from the first frame (AIVERSE_CLIP_WAIT_MATCH=1: from the first frame
// of a match, after loading), AIVERSE_CLIP_SECONDS=<s> stops after that long, AIVERSE_CLIP_QUIT=1 quits once the
// clip is saved (capture runs with AIVERSE_EXIT_AFTER_FRAMES use game time and record in the frame, so the clip is
// the same on every machine). Presentation only: nothing here reaches the simulation.
#pragma once
#include <functional>
#include <memory>
#include <string>

namespace aiverse {
class Json;
namespace audio { class AudioEngine; }
namespace gfx { class Device; }
namespace platform { struct Event; }
namespace video { struct ClipStatus; }
} // namespace aiverse

namespace aiverse::client {

class ClientClip {
public:
    ClientClip();
    ~ClientClip();
    ClientClip(const ClientClip&) = delete;
    ClientClip& operator=(const ClientClip&) = delete;
    // game.json; true when recording is available.
    bool configure(const Json& manifest);
    // Platform events after UI capture; allowed = false while a text field or modal owns the keyboard.
    void onEvent(const platform::Event& e, bool allowed);
    // Once per frame inside the gfx frame. notice(key, arg): a short on-screen message, key in the "clip" table
    // ("recording", "saved" with {name}, "failed" with {reason}).
    using Notice = std::function<void(const std::string& key, const std::string& arg)>;
    // inMatch: a match is on screen (not loading, not the menus).
    void frame(gfx::Device& device, audio::AudioEngine& audio, double dt, bool inMatch, const Notice& notice);
    bool toggle(audio::AudioEngine& audio, const Notice& notice);   // start or stop (UI scripts, Studio)
    bool recording() const;
    void shutdown(const Notice& notice = {});   // stops and saves a running clip
    const video::ClipStatus& last() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aiverse::client
