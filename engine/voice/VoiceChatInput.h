// AIVERSE VOICE · InputFlow actions for voice chat. Every voice control goes through InputFlow (AGENTS.md): the
// game installs these actions and context, players rebind them like any other action, and VoiceChatInput turns
// action state into VoiceChat calls. Losing focus cancels the context, which releases push-to-talk.
//
//   Voice.PushToTalk   held = transmit (PushToTalk mode)             default: V, gamepad D-pad down
//   Voice.ToggleMute   triggered = muted <-> previous mode            default: F7
//   Voice.CycleChannel triggered = Team -> All -> Proximity -> Team    default: F9 (F8 is the client UI debugger)
#pragma once
#include "VoiceChat.h"
#include "engine/platform/Gamepad.h"
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"

#include <span>

namespace aiverse::voice {

inline constexpr const char* kVoicePushToTalk = "Voice.PushToTalk";
inline constexpr const char* kVoiceToggleMute = "Voice.ToggleMute";
inline constexpr const char* kVoiceCycleChannel = "Voice.CycleChannel";
inline constexpr const char* kVoiceContext = "VoiceChat";

// Defines the three actions and registers the default context (call once; activate with activateVoiceChatInput).
inline bool installVoiceChatInput(lib::gameplay::inputflow::InputFlow& flow) {
    namespace in = lib::gameplay::inputflow;
    bool ok = true;
    ok &= flow.defineAction({kVoicePushToTalk, in::ValueType::Boolean, {}, {}});
    ok &= flow.defineAction({kVoiceToggleMute, in::ValueType::Boolean, {}, {in::Trigger::pressed()}});
    ok &= flow.defineAction({kVoiceCycleChannel, in::ValueType::Boolean, {}, {in::Trigger::pressed()}});
    in::MappingContext ctx;
    ctx.name = kVoiceContext;
    // consume = false: push-to-talk keys stay usable by other contexts that share them on purpose.
    ctx.bind(kVoicePushToTalk, {in::Device::Keyboard, int(platform::Key::V), 0}, {}, {}, false);
    ctx.bind(kVoicePushToTalk, {in::Device::GamepadButton, int(platform::PadButton::Down), 0}, {}, {}, false);
    ctx.bind(kVoiceToggleMute, {in::Device::Keyboard, int(platform::Key::F7), 0});
    ctx.bind(kVoiceCycleChannel, {in::Device::Keyboard, int(platform::Key::F9), 0});   // F8 is the client UI debugger
    ok &= flow.registerContext(std::move(ctx));
    return ok;
}

inline bool activateVoiceChatInput(lib::gameplay::inputflow::InputFlow& flow, int priority = 5) {
    return flow.activateContext(kVoiceContext, priority);
}

// Applies this frame's action state and events (InputFlow::update's result) to the session.
class VoiceChatInput {
public:
    void apply(const lib::gameplay::inputflow::InputFlow& flow, std::span<const lib::gameplay::inputflow::ActionEvent> events,
               VoiceChat& chat) {
        namespace in = lib::gameplay::inputflow;
        const in::ActionState* ptt = flow.state(kVoicePushToTalk);
        chat.setTalkHeld(ptt && ptt->active);
        for (const auto& e : events) {
            if (e.phase != in::Phase::Triggered) continue;
            if (e.action == kVoiceToggleMute) {
                if (chat.mode() == TalkMode::Muted) chat.setMode(beforeMute_);
                else { beforeMute_ = chat.mode(); chat.setMode(TalkMode::Muted); }
            } else if (e.action == kVoiceCycleChannel) {
                const uint8_t c = chat.channel();
                chat.setChannel(c == uint8_t(VoiceChannel::Team) ? uint8_t(VoiceChannel::All)
                                : c == uint8_t(VoiceChannel::All) ? uint8_t(VoiceChannel::Proximity)
                                                                  : uint8_t(VoiceChannel::Team));
            }
        }
    }
private:
    TalkMode beforeMute_ = TalkMode::PushToTalk;
};

} // namespace aiverse::voice
