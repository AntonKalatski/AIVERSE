// Voice chat in the game client (docs/voice-chat.md): game.json "voice" turns it on. A session exists while the client
// is online on a server with voice (lobby rooms and matches); it is torn down when the connection goes. Keys and pads
// reach it through its own owner-scoped InputFlow (context VoiceChat: Voice.PushToTalk / ToggleMute / CycleChannel),
// UI Lua through `voice.*` (engine/voice/VoiceChatLua.h). Outside a match, a party of the online backend talks
// on the standalone voice relay (setPartyTicket, engine/voice/VoiceRelayServer.h; native builds: browsers have no UDP). The microphone opens only once the platform permission is
// granted; settings persist in userDataDir()/voice.cfg. Presentation only: nothing here reaches the simulation.
// Built without voice (AIVERSE_CLIENT_NO_VOICE, packaging of games without "voice") every call is a no-op.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace aiverse {
class Json;
namespace audio { class AudioEngine; }
namespace net { class NetClient; }
namespace platform { struct Event; }
namespace voice { class VoiceChat; }
} // namespace aiverse

namespace aiverse::client {

class ClientVoice {
public:
    ClientVoice();
    ~ClientVoice();
    ClientVoice(const ClientVoice&) = delete;
    ClientVoice& operator=(const ClientVoice&) = delete;
    // game.json; true when the game uses voice (and the build has it).
    bool configure(const Json& manifest);
    bool enabled() const;
    // Every frame before update(): the current online connection (nullptr when offline). Creates / drops the session.
    // A match connection wins; without one, the party voice room (if any) is the session.
    void sync(net::NetClient* client, audio::AudioEngine* audio);
    // Party voice ticket from the online backend (OnlineHost::partyVoice): ClientTicket::encode() text, "" to leave.
    void setPartyTicket(const std::string& ticket);
    bool partyVoice() const;   // the session is the party room
    // Platform events after UI capture; allowed = false while a text field or modal owns the keyboard.
    void onEvent(const platform::Event& e, bool allowed);
    void update(double dt);
    void setPaused(bool paused);   // app in the background
    voice::VoiceChat* session();
    const std::string& status() const;   // "", "permission-denied", "no-microphone: ..."
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace aiverse::client
