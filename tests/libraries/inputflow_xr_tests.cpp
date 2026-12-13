// InputFlow XR (Stage 68): XR controls as ordinary InputFlow controls, controller and hand paths, gesture
// recogniser with hysteresis, focus loss, the XR reference preset, JSON asset round trip and the simulator.
#include "engine/platform/InputFlow.h"
#include <cstdlib>
#include <iostream>
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
using aiverse::platform::XrSimulator;
using aiverse::platform::Key;
#define CHECK(x) do { if (!(x)) { std::cerr << "InputFlow XR failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)

static bool has(std::span<const ei::ActionEvent> events, const char *action, ei::Phase phase) {
    for (auto &e : events) if (e.action == action && e.phase == phase) return true;
    return false;
}
static const ei::XrPose kPalm{{0, 1.2f, -0.4f}, {}, true};

int main() {
    std::string err;
    // ---- Gestures on synthetic skeletons -------------------------------------------------------------
    const ei::XrGestureConfig gc;
    auto open = ei::evaluateHandGestures(XrSimulator::syntheticHand(kPalm, true, 0, 0, 0), gc);
    CHECK(!open.pinch && !open.grab && !open.point);
    CHECK(open.pinchStrength < 0.2f && open.grabStrength < 0.3f);
    auto pinch = ei::evaluateHandGestures(XrSimulator::syntheticHand(kPalm, true, 1, 0, 0), gc);
    CHECK(pinch.pinch && pinch.pinchStrength > 0.99f && !pinch.grab && !pinch.point);
    auto fist = ei::evaluateHandGestures(XrSimulator::syntheticHand(kPalm, false, 0, 1, 0), gc);
    CHECK(fist.grab && fist.grabStrength > 0.9f && !fist.point);
    auto point = ei::evaluateHandGestures(XrSimulator::syntheticHand(kPalm, true, 0, 0, 1), gc);
    CHECK(point.point && !point.pinch && point.curl[1] < 0.3f);
    // Hysteresis: a half pinch holds an existing pinch but does not start one.
    const auto half = XrSimulator::syntheticHand(kPalm, true, 0.7f, 0, 0);
    const float halfStrength = ei::evaluateHandGestures(half, gc).pinchStrength;
    CHECK(halfStrength > gc.offThreshold && halfStrength < gc.onThreshold);
    CHECK(!ei::evaluateHandGestures(half, gc).pinch);
    CHECK(ei::evaluateHandGestures(half, gc, pinch).pinch);
    // Untracked or invalid joints never report a gesture.
    ei::XrHandSkeleton lost = XrSimulator::syntheticHand(kPalm, true, 1, 1, 0);
    lost.tracked = false;
    CHECK(!ei::evaluateHandGestures(lost, gc).pinch);
    lost.tracked = true; lost[ei::XrHandJoint::IndexTip].pose.valid = false;
    CHECK(!ei::evaluateHandGestures(lost, gc).pinch);

    // ---- Controls through actions, contexts and triggers ----------------------------------------------
    ei::InputFlow input;
    conf::Asset preset = aiverse::platform::inputflow_presets::xrReference();
    CHECK(conf::installAsset(input, preset, &err));
    ei::XrInput xr(input);
    ei::XrFrame frame;
    frame.controllers[1].active = true;
    frame.controllers[1].button(ei::XrButton::Trigger) = 1;
    frame.controllers[1].axis(ei::XrAxis::Trigger) = 1;
    frame.controllers[0].active = true;
    frame.controllers[0].axis(ei::XrAxis::ThumbstickY) = 1;  // left stick forward
    xr.submit(frame);
    auto events = input.update(0.016f);
    CHECK(has(events, "UseRight", ei::Phase::Triggered));
    CHECK(!has(events, "UseLeft", ei::Phase::Triggered));
    const auto *move = input.state("Move");
    CHECK(move && move->active && move->value.y > 0.99f && std::abs(move->value.x) < 1e-5f);
    // Controller trigger also reads as Pinch, so hand bindings work with pads.
    ei::InputFlow probe;
    CHECK(probe.defineAction({"Pinch", ei::ValueType::Boolean}));
    ei::InputContext pc{"P"};
    pc.bind("Pinch", ei::xrButton(ei::XrButton::Pinch, ei::XrHand::Right));
    CHECK(probe.registerContext(pc) && probe.activateContext("P"));
    ei::XrInput probeXr(probe);
    probeXr.submit(frame);
    probe.update(0.016f);
    CHECK(probe.state("Pinch") && probe.state("Pinch")->active);
    // Release → Completed via the normal path; disconnect zeroes everything.
    frame.controllers[1] = {};
    xr.submit(frame);
    input.update(0.016f);
    CHECK(!input.state("UseRightAmount") || !input.state("UseRightAmount")->active);
    // Focus loss cancels held XR actions.
    xr.submit(frame);
    input.update(0.016f);
    CHECK(input.state("Move")->active);
    xr.focusLost();
    events = input.update(0.016f);
    CHECK(has(events, "Move", ei::Phase::Canceled));
    CHECK(!xr.tracking().controllers[0].active);

    // Bare hands: pinch drives Trigger (UseRight) and Grab drives GrabRight.
    ei::XrFrame hands;
    hands.hands[1] = XrSimulator::syntheticHand(kPalm, true, 1, 0, 0);
    xr.submit(hands);
    events = input.update(0.016f);
    CHECK(has(events, "UseRight", ei::Phase::Triggered));
    CHECK(xr.gesture(ei::XrHand::Right).pinch);
    CHECK(xr.pointer(ei::XrHand::Right).valid);
    hands.hands[1] = XrSimulator::syntheticHand(kPalm, true, 0, 1, 0);
    xr.submit(hands);
    input.update(0.016f);
    CHECK(input.state("GrabRight") && input.state("GrabRight")->active);
    // With the option off, hands do not drive controller controls.
    ei::InputFlow strict;
    CHECK(conf::installAsset(strict, preset, &err));
    ei::XrInput strictXr(strict, {.gestures = {}, .handsDriveControllerControls = false});
    hands.hands[1] = XrSimulator::syntheticHand(kPalm, true, 1, 0, 0);
    strictXr.submit(hands);
    CHECK(!has(strict.update(0.016f), "UseRight", ei::Phase::Triggered));
    // Point drives TeleportAim through the preset.
    hands.hands[1] = XrSimulator::syntheticHand(kPalm, true, 0, 0, 1);
    xr.submit(hands);
    input.update(0.016f);
    CHECK(input.state("TeleportAim") && input.state("TeleportAim")->active);

    // ---- JSON assets ---------------------------------------------------------------------------------
    const auto asset = aiverse::Json::parse(R"({"version":1,"actions":[{"name":"Grab","type":"bool"},{"name":"Stick","type":"axis1D"}],
      "contexts":[{"name":"XR","priority":0,"active":true,"mappings":[
        {"id":1,"action":"Grab","control":{"device":"xrButton","code":"grab","deviceIndex":1}},
        {"id":2,"action":"Stick","control":{"device":"xrAxis","code":"thumbstickY"}}]}]})");
    conf::Asset parsed;
    CHECK(conf::readAsset(asset, parsed, &err));
    const auto &c0 = parsed.contexts[0].context.mappings[0].control;
    CHECK(c0.device == ei::Device::XrButton && c0.code == int(ei::XrButton::Grab) && c0.deviceIndex == 1);
    CHECK(parsed.contexts[0].context.mappings[1].control.code == int(ei::XrAxis::ThumbstickY));
    const auto written = conf::writeAsset(parsed);
    CHECK(written.dump().find("\"thumbstickY\"") != std::string::npos);
    conf::Asset again;
    CHECK(conf::readAsset(written, again, &err) && again.contexts[0].context.mappings[0].control == c0);
    conf::Asset presetAgain;
    CHECK(conf::readAsset(conf::writeAsset(preset), presetAgain, &err));
    CHECK(presetAgain.contexts.size() == preset.contexts.size());
    for (const char *bad : {R"({"device":"xrButton","code":"bogus"})", R"({"device":"xrButton","code":"grab","deviceIndex":2})",
                            R"({"device":"xrAxis","code":99})"}) {
        const std::string text = std::string(R"({"version":1,"actions":[{"name":"A","type":"bool"}],"contexts":[{"name":"W","priority":0,"active":true,"mappings":[{"id":1,"action":"A","control":)") + bad + "}]}]}";
        CHECK(!conf::readAsset(aiverse::Json::parse(text), parsed, &err));
    }

    // ---- Simulator ------------------------------------------------------------------------------------
    XrSimulator sim;
    auto &sf = sim.input();
    sf.setControl({ei::Device::Keyboard, int(Key::W), 0}, 1);
    auto f = sim.step(1.0f);
    CHECK(f.head.valid && f.head.position.z < -1.4f && std::abs(f.head.position.y - 1.6f) < 1e-4f);
    sf.setControl({ei::Device::Keyboard, int(Key::W), 0}, 0);
    CHECK(f.controllers[0].active && f.controllers[1].active && !f.hands[1].tracked);
    sf.setControl({ei::Device::MouseButton, 0, 0}, 1);  // trigger on the active (right) hand
    f = sim.step(0.016f);
    CHECK(f.controllers[1].buttons[std::size_t(ei::XrButton::Trigger)] == 1 && f.controllers[0].buttons[std::size_t(ei::XrButton::Trigger)] == 0);
    ei::InputFlow game;
    CHECK(conf::installAsset(game, preset, &err));
    ei::XrInput gameXr(game);
    gameXr.submit(f);
    CHECK(has(game.update(0.016f), "UseRight", ei::Phase::Triggered));
    sf.setControl({ei::Device::MouseButton, 0, 0}, 0);
    sim.step(0.016f);
    // H → tracked hands; trigger → pinch skeleton → the same action through the gesture path.
    sf.setControl({ei::Device::Keyboard, int(Key::H), 0}, 1);
    sim.step(0.016f);
    sf.setControl({ei::Device::Keyboard, int(Key::H), 0}, 0);
    CHECK(sim.handMode());
    sf.setControl({ei::Device::MouseButton, 0, 0}, 1);
    f = sim.step(0.016f);
    CHECK(f.hands[1].tracked && !f.controllers[1].active);
    ei::InputFlow game2;
    CHECK(conf::installAsset(game2, preset, &err));
    ei::XrInput game2Xr(game2);
    game2Xr.submit(f);
    CHECK(has(game2.update(0.016f), "UseRight", ei::Phase::Triggered));
    CHECK(game2Xr.gesture(ei::XrHand::Right).pinch && !game2Xr.gesture(ei::XrHand::Left).pinch);
    // Tab cycles right → both → left; hand offsets move only the driven hand.
    sf.setControl({ei::Device::MouseButton, 0, 0}, 0);
    sf.setControl({ei::Device::Keyboard, int(Key::Tab), 0}, 1);
    sim.step(0.016f);
    sf.setControl({ei::Device::Keyboard, int(Key::Tab), 0}, 0);
    CHECK(sim.activeHand() == XrSimulator::ActiveHand::Both);
    sim.setActiveHand(XrSimulator::ActiveHand::Left);
    const auto before = sim.step(0.0f);
    sf.setControl({ei::Device::Keyboard, int(Key::O), 0}, 1);
    const auto after = sim.step(0.5f);
    CHECK(after.hands[0][ei::XrHandJoint::Palm].pose.position.y > before.hands[0][ei::XrHandJoint::Palm].pose.position.y + 0.25f);
    CHECK(std::abs(after.hands[1][ei::XrHandJoint::Palm].pose.position.y - before.hands[1][ei::XrHandJoint::Palm].pose.position.y) < 1e-5f);
    sim.focusLost();

    std::cout << "InputFlow XR: gestures, hysteresis, controller and hand paths, focus loss, preset, JSON, simulator passed\n";
    return 0;
}
