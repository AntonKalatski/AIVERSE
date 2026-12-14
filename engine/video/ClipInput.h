// REEL · InputFlow action for one-button clip recording (docs/video.md, stage V4). Every control goes through
// InputFlow (AGENTS.md): the host installs this action and context, players rebind it like any other action.
//
//   Clip.Record   triggered = start recording / stop and save        default: F6
#pragma once
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"

#include <span>

namespace aiverse::video {

inline constexpr const char* kClipRecord = "Clip.Record";
inline constexpr const char* kClipContext = "Clips";

// Defines the action and registers the default context (call once; activate with activateClipInput).
inline bool installClipInput(lib::gameplay::inputflow::InputFlow& flow) {
    namespace in = lib::gameplay::inputflow;
    bool ok = flow.defineAction({kClipRecord, in::ValueType::Boolean, {}, {in::Trigger::pressed()}});
    in::MappingContext ctx;
    ctx.name = kClipContext;
    ctx.bind(kClipRecord, {in::Device::Keyboard, int(platform::Key::F6), 0});   // F7/F9 voice, F8 UI debugger
    ok &= flow.registerContext(std::move(ctx));
    return ok;
}

inline bool activateClipInput(lib::gameplay::inputflow::InputFlow& flow, int priority = 5) {
    return flow.activateContext(kClipContext, priority);
}

// True when this frame's events (InputFlow::update's result) ask to toggle recording.
inline bool clipToggleRequested(std::span<const lib::gameplay::inputflow::ActionEvent> events) {
    namespace in = lib::gameplay::inputflow;
    for (const auto& e : events)
        if (e.phase == in::Phase::Triggered && e.action == kClipRecord) return true;
    return false;
}

} // namespace aiverse::video
