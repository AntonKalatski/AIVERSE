#pragma once
// Archon-style InputFlow controller for the SPAS-12 anatomy dismemberment FPS demo.
// Routes ALL interactive controls through AIVERSE's canonical InputFlow pipeline
// (never raw Win32/OS polling) with clean focus-loss and pause cancellation.

#include "engine/platform/InputFlow.h"
#include "engine/platform/Platform.h"

namespace aiverse::demo::anatomy_fps {

struct SpasInputFrame {
    float moveForward = 0.0f;
    float moveRight = 0.0f;
    float lookDeltaX = 0.0f;
    float lookDeltaY = 0.0f;
    bool fireBuckshot = false;
    bool fireSlug = false;
    bool reload = false;
    bool toggleProfile = false;
    bool respawnWave = false;
    bool togglePause = false;
};

class SpasInputController final {
public:
    SpasInputController() : adapter_(flow_) {
        setupActionsAndContext();
    }

    void onPlatformEvent(const platform::Event& event,
                         bool uiCapturedPointer,
                         bool uiCapturedKeyboard) {
        if (event.type == platform::EventType::FocusLost) {
            setGameplayActive(false);
            adapter_.focusLost();
            return;
        }
        if (uiCapturedPointer &&
            (event.type == platform::EventType::MouseDown ||
             event.type == platform::EventType::MouseUp ||
             event.type == platform::EventType::MouseMove ||
             event.type == platform::EventType::MouseWheel)) {
            adapter_.cancelPointer();
            return;
        }
        if (uiCapturedKeyboard &&
            (event.type == platform::EventType::KeyDown ||
             event.type == platform::EventType::KeyUp)) {
            adapter_.cancelKeyboard();
            return;
        }
        adapter_.onEvent(event);
    }

    void setGameplayActive(bool active) {
        if (gameplayActive_ == active) {
            return;
        }
        gameplayActive_ = active;
        if (active) {
            flow_.activateContext("fps.spas.gameplay", 10);
            platform::setPointerLock(true);
        } else {
            flow_.deactivateContext("fps.spas.gameplay");
            adapter_.cancelPointer();
            adapter_.cancelKeyboard();
            platform::setPointerLock(false);
        }
    }

    bool gameplayActive() const noexcept {
        return gameplayActive_;
    }

    SpasInputFrame sample(float dt) {
        using namespace lib::gameplay::inputflow;
        SpasInputFrame frame;
        const auto events = flow_.update(dt);

        auto triggered = [&](const char* name) {
            for (const auto& ev : events) {
                if (ev.action == name && ev.phase == Phase::Triggered) {
                    return true;
                }
            }
            return false;
        };

        frame.togglePause = triggered("toggle_pause");
        if (!gameplayActive_) {
            return frame;
        }

        const auto isActive = [this](const char* actionName) -> bool {
            const auto* st = flow_.state(actionName);
            return st != nullptr && st->active;
        };
        const auto axisX = [this](const char* actionName) -> float {
            const auto* st = flow_.state(actionName);
            return st != nullptr ? st->value.x : 0.0f;
        };

        frame.moveForward = (isActive("move_forward") ? 1.0f : 0.0f) - (isActive("move_back") ? 1.0f : 0.0f);
        frame.moveRight = (isActive("move_right") ? 1.0f : 0.0f) - (isActive("move_left") ? 1.0f : 0.0f);

        frame.lookDeltaX = axisX("look_x");
        frame.lookDeltaY = axisX("look_y");

        frame.fireBuckshot = triggered("fire_buckshot");
        frame.fireSlug = triggered("fire_slug");
        frame.reload = triggered("reload");
        frame.toggleProfile = triggered("toggle_profile");
        frame.respawnWave = triggered("respawn_wave");
        return frame;
    }

private:
    void setupActionsAndContext() {
        using namespace lib::gameplay::inputflow;
        using platform::Key;

        flow_.defineAction({"move_forward", ValueType::Boolean});
        flow_.defineAction({"move_back", ValueType::Boolean});
        flow_.defineAction({"move_left", ValueType::Boolean});
        flow_.defineAction({"move_right", ValueType::Boolean});
        flow_.defineAction({"look_x", ValueType::Axis1D});
        flow_.defineAction({"look_y", ValueType::Axis1D});
        flow_.defineAction({"fire_buckshot", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"fire_slug", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"reload", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_profile", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"respawn_wave", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_pause", ValueType::Boolean, {}, {Trigger::pressed()}});

        MappingContext pauseCtx;
        pauseCtx.name = "fps.spas.system";
        pauseCtx.bind("toggle_pause", {Device::Keyboard, int(Key::Escape)});
        flow_.registerContext(pauseCtx);
        flow_.activateContext("fps.spas.system", 20);

        MappingContext playCtx;
        playCtx.name = "fps.spas.gameplay";
        playCtx.bind("move_forward", {Device::Keyboard, int(Key::W)});
        playCtx.bind("move_back", {Device::Keyboard, int(Key::S)});
        playCtx.bind("move_left", {Device::Keyboard, int(Key::A)});
        playCtx.bind("move_right", {Device::Keyboard, int(Key::D)});
        playCtx.bind("look_x", {Device::MouseAxis, 0});
        playCtx.bind("look_y", {Device::MouseAxis, 1});
        playCtx.bind("fire_buckshot", {Device::MouseButton, 0});
        playCtx.bind("fire_slug", {Device::MouseButton, 1});
        playCtx.bind("reload", {Device::Keyboard, int(Key::R)});
        playCtx.bind("toggle_profile", {Device::Keyboard, int(Key::Tab)});
        playCtx.bind("respawn_wave", {Device::Keyboard, int(Key::F5)});
        flow_.registerContext(playCtx);
    }

    lib::gameplay::inputflow::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
    bool gameplayActive_ = false;
};

} // namespace aiverse::demo::anatomy_fps
