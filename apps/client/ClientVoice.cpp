#include "ClientVoice.h"

#include "engine/data/Json.h"
#include "engine/platform/Platform.h"

#ifndef AIVERSE_CLIENT_NO_VOICE
#include "engine/net/Conn.h"
#include "engine/net/MatchTicket.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include "engine/platform/Microphone.h"
#include "engine/voice/VoiceChat.h"
#include "engine/voice/VoiceChatInput.h"
#include "engine/voice/VoiceNetLink.h"
#ifndef __EMSCRIPTEN__
#include "engine/net/SecureUdp.h"
#include "engine/voice/VoiceRelayServer.h"
#endif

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
void ClientVoice::setPartyTicket(const std::string&) {}
bool ClientVoice::partyVoice() const { return false; }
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
    std::string partyTicket;                  // ClientTicket::encode() of the party room ("" = no party voice)
    bool party = false;                       // chat runs over the relay below
#ifndef __EMSCRIPTEN__
    std::unique_ptr<voice::VoiceRelayClient> relay;   // declared before chat would be destroyed after it: see drop()
    uint64_t relayRetryAt = 0;
#endif
    bool captureTried = false, paused = false;
    std::string status;
    std::string settingsPath() const { return platform::userDataDir() + "/voice.cfg"; }
    void save() {
        if (!chat) return;
        std::ofstream f(settingsPath());
        if (f) f << chat->saveSettings();
    }
    void drop() {
        if (chat) save();
        chat.reset();                          // the chat talks through the relay link: it goes first
#ifndef __EMSCRIPTEN__
        relay.reset();
#endif
        client = nullptr;
        clientId = 0;
        party = false;
        captureTried = false;
    }
    void start(audio::AudioEngine* audio, voice::VoiceLink link, uint32_t id) {
        chat = std::make_unique<voice::VoiceChat>(audio, std::move(link), defaults, id);
        if (std::ifstream f(settingsPath()); f) {
            std::stringstream ss;
            ss << f.rdbuf();
            if (!chat->loadSettings(ss.str())) std::fprintf(stderr, "voice.cfg: unreadable, defaults used\n");
        }
        chat->setPaused(paused);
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
    if (!m.enabled) { m.drop(); return; }
    if (client && id) {   // match / lobby voice through the match server
        if (m.chat && (m.party || m.client != client || m.clientId != id)) m.drop();
        if (m.chat) return;
        m.start(audio, voice::voiceLinkFor(*client), id);
        m.client = client;
        m.clientId = id;
        return;
    }
#ifndef __EMSCRIPTEN__
    if (!m.partyTicket.empty() && !m.paused) {   // party voice on the standalone relay
        if (m.chat && !m.party) m.drop();
        const uint64_t now = net::nowMs();
        if (m.relay && m.relay->closed() && now >= m.relayRetryAt) m.drop();   // lost: reconnect with the latest ticket
        if (m.chat || now < m.relayRetryAt) return;
        const auto ticket = net::ClientTicket::decode(m.partyTicket);
        m.relayRetryAt = now + 5000;
        if (!ticket) { m.status = "party-voice: unreadable ticket"; return; }
        auto conn = net::connectSecure(*ticket);
        if (!conn) { m.status = "party-voice: cannot reach the voice relay"; return; }
        m.relay = std::make_unique<voice::VoiceRelayClient>(std::move(conn));
        m.start(audio, m.relay->link(), 0);
        m.party = true;
        return;
    }
#endif
    m.drop();
}

void ClientVoice::setPartyTicket(const std::string& ticket) {
    Impl& m = *impl_;
    if (ticket == m.partyTicket) return;
    const bool roomChanged = ticket.empty() || m.partyTicket.empty() ||
                             [&] { auto a = net::ClientTicket::decode(ticket), b = net::ClientTicket::decode(m.partyTicket);
                                   return !a || !b || a->claims.matchId != b->claims.matchId || a->server != b->server; }();
    m.partyTicket = ticket;   // a renewed ticket for the same room is kept for the next reconnect
    if (roomChanged && m.party) m.drop();
#ifndef __EMSCRIPTEN__
    if (roomChanged) m.relayRetryAt = 0;
#endif
}

bool ClientVoice::partyVoice() const { return impl_->party && impl_->chat; }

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
#ifndef __EMSCRIPTEN__
    if (m.relay) {
        m.relay->update(net::nowMs());
        m.chat->setLocalId(m.relay->localId());
    }
#endif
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
