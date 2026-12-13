#include "ClientVoice.h"

#include "engine/data/Json.h"
#include "engine/platform/Platform.h"

#ifndef AIVERSE_CLIENT_NO_VOICE
#include "engine/net/Conn.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include "engine/platform/Microphone.h"
#include "engine/voice/VoiceChat.h"
#include "engine/voice/VoiceChatInput.h"
#include "engine/voice/VoiceNetLink.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#endif

namespace aiverse::client {

#ifdef AIVERSE_CLIENT_NO_VOICE
struct ClientVoice::Impl { std::string status; };
ClientVoice::ClientVoice() : impl_(std::make_unique<Impl>()) {}
ClientVoice::~ClientVoice() = default;
bool ClientVoice::configure(const Json&) { return false; }
bool ClientVoice::enabled() const { return false; }
void ClientVoice::sync(net::NetClient*, audio::AudioEngine*) {}
void ClientVoice::onEvent(const platform::Event&, bool) {}
void ClientVoice::update(double) {}
void ClientVoice::setPaused(bool) {}
voice::VoiceChat* ClientVoice::session() { return nullptr; }
const std::string& ClientVoice::status() const { return impl_->status; }
#else
namespace in = lib::gameplay::inputflow;

struct ClientVoice::Impl {
    bool enabled = false;
    voice::VoiceChatSettings defaults;   // game.json "voice" mode / channel, used until the player saves their own
    in::InputFlow flow;
    platform::InputFlowAdapter adapter{flow};
    voice::VoiceChatInput input;
    std::unique_ptr<voice::VoiceChat> chat;
    net::NetClient* client = nullptr;
    uint32_t clientId = 0;
    bool captureTried = false, paused = false;
    std::string status;
    std::string settingsPath() const { return platform::userDataDir() + "/voice.cfg"; }
    void save() {
        if (!chat) return;
        std::ofstream f(settingsPath());
        if (f) f << chat->saveSettings();
    }
    void drop() {
        if (!chat) return;
        save();
        chat.reset();
        client = nullptr;
        clientId = 0;
        captureTried = false;
    }
};

ClientVoice::ClientVoice() : impl_(std::make_unique<Impl>()) {
    voice::installVoiceChatInput(impl_->flow);
    voice::activateVoiceChatInput(impl_->flow);
}

ClientVoice::~ClientVoice() { impl_->drop(); }

bool ClientVoice::configure(const Json& manifest) {
    const Json& v = manifest["voice"];
    impl_->enabled = v.isObject() ? v["enabled"].boolean(true) : v.boolean(false);
    impl_->defaults = {};
    if (v.isObject()) {
        const std::string mode = v.getStr("mode", "ptt"), channel = v.getStr("channel", "team");
        impl_->defaults.mode = mode == "open" ? voice::TalkMode::OpenMic : mode == "muted" ? voice::TalkMode::Muted : voice::TalkMode::PushToTalk;
        impl_->defaults.channel = uint8_t(channel == "all" ? voice::VoiceChannel::All
                                          : channel == "proximity" ? voice::VoiceChannel::Proximity : voice::VoiceChannel::Team);
    }
    if (!impl_->enabled) impl_->drop();
    return impl_->enabled;
}

bool ClientVoice::enabled() const { return impl_->enabled; }

void ClientVoice::sync(net::NetClient* client, audio::AudioEngine* audio) {
    Impl& m = *impl_;
    const uint32_t id = client ? client->clientId() : 0;
    if (!m.enabled || !client || !id) { m.drop(); return; }
    if (m.chat && (m.client != client || m.clientId != id)) m.drop();
    if (m.chat) return;
    m.chat = std::make_unique<voice::VoiceChat>(audio, voice::voiceLinkFor(*client), m.defaults, id);
    m.client = client;
    m.clientId = id;
    if (std::ifstream f(m.settingsPath()); f) {
        std::stringstream ss;
        ss << f.rdbuf();
        if (!m.chat->loadSettings(ss.str())) std::fprintf(stderr, "voice.cfg: unreadable, defaults used\n");
    }
    m.chat->setPaused(m.paused);
}

void ClientVoice::onEvent(const platform::Event& e, bool allowed) {
    if (!impl_->enabled) return;
    if (e.type == platform::EventType::FocusLost) { impl_->adapter.focusLost(); return; }
    if (!allowed) {
        if (e.type == platform::EventType::KeyDown || e.type == platform::EventType::KeyUp) impl_->adapter.cancelKeyboard();
        return;
    }
    impl_->adapter.onEvent(e);
}

void ClientVoice::update(double dt) {
    Impl& m = *impl_;
    if (!m.enabled) return;
    m.adapter.pollGamepads();
    const auto events = m.flow.update(float(dt));
    if (!m.chat) return;
    namespace mic = platform::microphone;
    // Microphone: ask once per session; open when granted (the prompt answer may arrive frames later).
    if (!m.captureTried && !m.paused) {
        const auto p = mic::permission();
        if (p == mic::Permission::Unknown) mic::request();
        if (p == mic::Permission::Denied) { m.status = "permission-denied"; m.captureTried = true; }
        if (p == mic::Permission::Granted) {
            m.captureTried = true;
            m.status = m.chat->startCapture() ? "" : "no-microphone: " + m.chat->captureError();
        }
    }
    m.input.apply(m.flow, events, *m.chat);
    m.chat->update(dt, net::nowMs());
}

void ClientVoice::setPaused(bool paused) {
    impl_->paused = paused;
    if (impl_->chat) {
        impl_->chat->setPaused(paused);
        if (paused) impl_->save();
    }
    if (paused) impl_->adapter.focusLost();
}

voice::VoiceChat* ClientVoice::session() { return impl_->chat.get(); }
const std::string& ClientVoice::status() const { return impl_->status; }
#endif

} // namespace aiverse::client
