// AIVERSE XR stage X9a: decodes the frames packed by engine/platform/web/webxr.js (fixture written by
// tests/xr/webxr_pack.mjs) — controller mapping, hand joints in OpenXR order with a synthesized palm, gaze and
// screen pointers, AR planes and light — then drives XrInput/InputFlow and ArSession through WebXrArBackend,
// and rejects malformed buffers.
#include "engine/xr/WebXrProtocol.h"
#include "engine/platform/InputFlow.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace ax = aiverse::xr;
namespace ei = aiverse::lib::gameplay::inputflow;
namespace conf = aiverse::platform::inputflow_config;
#define CHECK(x) do { if (!(x)) { std::cerr << "WebXR protocol failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-4) { return std::abs(a - b) <= eps; }

static std::vector<float> floats(const aiverse::Json& a) {
    std::vector<float> out;
    for (const auto& v : a.items()) out.push_back(float(v.toDouble()));
    return out;
}

int main(int argc, char** argv) {
    const std::string path = argc > 1 ? argv[1] : "tests/xr/fixtures/webxr_frames.json";
    const auto fixture = aiverse::Json::parseFile(path);
    const auto vr = floats(fixture["vr"]), ar = floats(fixture["ar"]);
    CHECK(vr.size() == std::size_t(ax::kWebXrHeader + 3 * ax::kWebXrSource));

    // ---- VR frame ----
    ei::XrFrame f;
    ax::WebXrDecoded info;
    ax::ArFrame arOut;
    CHECK(ax::decodeWebXrFrame(vr, f, &arOut, &info));
    CHECK(info.mode == ax::WebXrMode::Vr && !info.hasAr && near(f.time, 0));
    CHECK(f.head.valid && near(f.head.position.y, 1.6));
    const auto& rc = f.controllers[1];
    CHECK(rc.active && rc.grip.valid && near(rc.grip.position.x, 0.2) && rc.profile == "webxr");
    auto& rcm = f.controllers[1];
    CHECK(near(rcm.axis(ei::XrAxis::Trigger), 0.7) && near(rcm.button(ei::XrButton::Trigger), 0.7));
    CHECK(rcm.button(ei::XrButton::Grip) == 1 && rcm.button(ei::XrButton::Thumbstick) == 1 && rcm.button(ei::XrButton::Primary) == 1);
    CHECK(rcm.button(ei::XrButton::TriggerTouch) == 1 && rcm.button(ei::XrButton::Secondary) == 0);
    CHECK(near(rcm.axis(ei::XrAxis::ThumbstickX), 0.5) && near(rcm.axis(ei::XrAxis::ThumbstickY), 0.8));  // gamepad −Y = up
    // Left: tracked hand, no controller.
    CHECK(!f.controllers[0].active && f.hands[0].tracked && !f.hands[1].tracked);
    const auto& hand = f.hands[0];
    CHECK(near(hand[ei::XrHandJoint::Wrist].pose.position.z, -0.3) && near(hand[ei::XrHandJoint::Wrist].radius, 0.008));
    CHECK(near(hand[ei::XrHandJoint::LittleTip].pose.position.z, -0.3 - 24 * 0.02));
    CHECK(near(hand[ei::XrHandJoint::Palm].pose.position.z, -0.3 - 10.5 * 0.02) && hand[ei::XrHandJoint::Palm].pose.valid);
    // Gaze source: a screen-style pointer, selecting.
    CHECK(info.screen.size() == 1 && info.screen[0].selecting && near(info.screen[0].ray.position.y, 1.6));

    // Through XrInput and the reference bindings: the right trigger drives UseRightAmount, the right stick forward
    // (0.8, dead zone 0.6) drives TeleportAim and the squeeze drives GrabRight.
    ei::InputFlow input;
    std::string err;
    CHECK(conf::installAsset(input, aiverse::platform::inputflow_presets::xrReference(), &err));
    ei::XrInput xr(input);
    xr.submit(f);
    input.update(1.0f / 72);
    const auto* amount = input.state("UseRightAmount");
    CHECK(amount && near(amount->value.x, 0.7, 1e-3));
    const auto* tele = input.state("TeleportAim");
    CHECK(tele && tele->active);
    const auto* grab = input.state("GrabRight");
    CHECK(grab && grab->active);

    // ---- AR frame ----
    CHECK(ax::decodeWebXrFrame(ar, f, &arOut, &info));
    CHECK(info.mode == ax::WebXrMode::Ar && info.hasAr && near(f.time, 0));
    CHECK(info.screen.size() == 1 && info.screen[0].selecting && !f.controllers[0].active && !f.controllers[1].active);
    CHECK(arOut.tracking == ax::ArTracking::Tracking && arOut.camera.valid && near(arOut.camera.position.y, 1.4));
    CHECK(arOut.light.valid && near(arOut.light.intensity, 2) && near(arOut.light.colour[2], 0.8) && near(arOut.light.mainDirection.y, -1));
    CHECK(arOut.planes.size() == 2);
    const auto& floor = arOut.planes[0];
    CHECK(floor.id == 1 && floor.kind == ax::ArPlaneKind::HorizontalUp && near(floor.extentX, 2) && floor.polygon.size() == 4);
    CHECK(arOut.planes[1].kind == ax::ArPlaneKind::Vertical && near(arOut.planes[1].pose.position.z, -3));

    // ArSession through the WebXR backend: hit test the floor along the tap ray (45° down from 1.4 m).
    auto backendOwned = std::make_unique<ax::WebXrArBackend>();
    auto* backend = backendOwned.get();
    ax::ArSession session(std::move(backendOwned));
    CHECK(session.start());
    CHECK(session.update(0).empty());  // nothing pushed yet
    backend->push(arOut);
    const auto ch = session.update(0);
    CHECK(ch.planesAdded.size() == 2 && session.update(0).empty());
    const auto& ray = info.screen[0].ray;
    const auto dir = ei::xrRotate(ray.orientation, {0, 0, -1});
    const auto hits = session.hitTest(ray.position, dir);
    CHECK(!hits.empty() && hits[0].plane == 1 && near(hits[0].pose.position.z, -1.4, 1e-3));
    const auto anchor = session.createAnchor(hits[0]);
    CHECK(anchor && backend->takeAnchorRequests() == std::vector<std::uint64_t>{anchor} && backend->takeAnchorRequests().empty());
    ei::XrPose refined = hits[0].pose; refined.position.x = 0.01f;
    backend->pushAnchorPose(anchor, refined, ax::ArTracking::Tracking);
    backend->push(arOut);
    const auto ch2 = session.update(0.1);
    CHECK(ch2.anchorsUpdated == std::vector<std::uint64_t>{anchor} && near(session.anchor(anchor)->pose.position.x, 0.01));

    // ---- Malformed input ----
    auto bad = vr;
    bad[0] = 1;
    CHECK(!ax::decodeWebXrFrame(bad, f));
    bad = vr;
    bad[1] = 2;
    CHECK(!ax::decodeWebXrFrame(bad, f));
    bad = vr;
    bad.resize(40);
    CHECK(!ax::decodeWebXrFrame(bad, f));
    bad = ar;
    bad[std::size_t(ax::kWebXrHeader + ax::kWebXrSource + 9)] = 1e6f;  // absurd plane count
    CHECK(!ax::decodeWebXrFrame(bad, f, &arOut));
    std::cout << "WebXR protocol: controller mapping, hand joints + palm, gaze/screen pointers, InputFlow, AR planes, light, ArSession backend, anchors, malformed input passed\n";
    return 0;
}
