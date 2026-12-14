// REEL · InputFlow action for skipping a full-screen video (docs/video.md, stage V5). Every control goes through
// InputFlow (AGENTS.md): the host installs this action and context, players rebind it like any other action. While
// a full-screen video plays the host activates the context and gives it the input before anything else.
//
//   Video.Skip   triggered = end a skippable full-screen video   default: Escape, Space, Enter, left click, tap,
//                                                                         gamepad A / Start
#pragma once
#include "engine/platform/Gamepad.h"
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"

#include <span>

namespace aiverse::video {

inline constexpr const char* kVideoSkip = "Video.Skip";
inline constexpr const char* kVideoContext = "FullscreenVideo";

inline bool installVideoInput(lib::gameplay::inputflow::InputFlow& flow) {
    namespace in = lib::gameplay::inputflow;
    bool ok = flow.defineAction({kVideoSkip, in::ValueType::Boolean, {}, {in::Trigger::pressed()}});
    in::MappingContext ctx;
    ctx.name = kVideoContext;
    for (platform::Key k : {platform::Key::Escape, platform::Key::Space, platform::Key::Enter})
        ctx.bind(kVideoSkip, {in::Device::Keyboard, int(k), 0});
    ctx.bind(kVideoSkip, {in::Device::MouseButton, 0, 0});
    ctx.bind(kVideoSkip, {in::Device::Touch, 0, 0});
    for (platform::PadButton b : {platform::PadButton::A, platform::PadButton::Start})
        ctx.bind(kVideoSkip, {in::Device::GamepadButton, int(b), 0});
    ok &= flow.registerContext(std::move(ctx));
    return ok;
}

inline bool activateVideoInput(lib::gameplay::inputflow::InputFlow& flow, int priority = 50) {
    return flow.activateContext(kVideoContext, priority);
}

inline bool videoSkipRequested(std::span<const lib::gameplay::inputflow::ActionEvent> events) {
    namespace in = lib::gameplay::inputflow;
    for (const auto& e : events)
        if (e.phase == in::Phase::Triggered && e.action == kVideoSkip) return true;
    return false;
}

} // namespace aiverse::video
