#pragma once
// Screen reader shortcuts (VOCE S5, docs/speech.md "Screen reader"): InputFlow resolves them in their own context,
// which stays active over menus and text fields because a blind player must reach it from anywhere.
//   Accessibility.ToggleReader  Ctrl+Alt+R      turns the screen reader on / off (announced either way)
//   Accessibility.ReadAgain     Ctrl+Alt+Space  repeats what was read last
//   Accessibility.ReadScreen    Ctrl+Alt+A      reads all text on the screen
// Players rebind them like any InputFlow action; nothing here reaches the simulation.
#include "engine/platform/EnhancedInputAdapter.h"
#include <stdexcept>
#include <string>
#include <vector>
namespace aiverse::client {
namespace sri = aiverse::lib::gameplay::inputflow;
class ScreenReaderInput {
public:
    static constexpr const char* context = "Accessibility.ScreenReader";
    ScreenReaderInput() : adapter_(flow_) {
        using namespace sri;
        for (const char* a : {"Accessibility.Ctrl", "Accessibility.Alt", "Accessibility.ToggleReader", "Accessibility.ReadAgain", "Accessibility.ReadScreen"})
            if (!flow_.defineAction({a, ValueType::Boolean})) throw std::logic_error("screen reader actions");
        InputContext ctx{context};
        int id = 1;
        auto key = [&](const char* action, platform::Key k, std::vector<Trigger> triggers, bool consume) {
            ctx.bind(action, {Device::Keyboard, int(k)}, {}, std::move(triggers), consume);
            ctx.mappings.back().id = id++;
        };
        key("Accessibility.Ctrl", platform::Key::LeftCtrl, {}, false);
        key("Accessibility.Ctrl", platform::Key::RightCtrl, {}, false);
        key("Accessibility.Alt", platform::Key::LeftAlt, {}, false);
        key("Accessibility.Alt", platform::Key::RightAlt, {}, false);
        key("Accessibility.ToggleReader", platform::Key::R,
            {Trigger::chord("Accessibility.Ctrl"), Trigger::chord("Accessibility.Alt"), Trigger::pressed()}, false);
        key("Accessibility.ReadAgain", platform::Key::Space,
            {Trigger::chord("Accessibility.Ctrl"), Trigger::chord("Accessibility.Alt"), Trigger::pressed()}, false);
        key("Accessibility.ReadScreen", platform::Key::A,
            {Trigger::chord("Accessibility.Ctrl"), Trigger::chord("Accessibility.Alt"), Trigger::pressed()}, false);
        if (!flow_.registerContext(std::move(ctx)) || !flow_.activateContext(context, 1000))
            throw std::logic_error("screen reader context");
    }
    ScreenReaderInput(const ScreenReaderInput&) = delete;
    ScreenReaderInput& operator=(const ScreenReaderInput&) = delete;
    // Every platform event, before UI capture. Returns the triggered actions.
    std::vector<std::string> onEvent(const platform::Event& e) {
        if (e.type == platform::EventType::FocusLost) { adapter_.focusLost(); flow_.update(0.0f); return {}; }
        adapter_.onEvent(e);
        std::vector<std::string> out;
        for (const auto& ev : flow_.update(0.0f))
            if (ev.phase == sri::Phase::Triggered && ev.action.rfind("Accessibility.", 0) == 0 && ev.action != "Accessibility.Ctrl" && ev.action != "Accessibility.Alt")
                out.push_back(ev.action);
        return out;
    }
    sri::InputFlow& system() { return flow_; }
private:
    sri::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
};
} // namespace aiverse::client
