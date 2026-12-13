// AIVERSE XR room (roadmap xr-ar X11): one small room played with the shared XR pieces — InputFlow XR bindings,
// XR rig, grab and throw, teleport — rendered as a stereo pair. In a browser with WebXR (built with AIVERSE_WEB_XR)
// "Enter VR" / "Enter AR" start a session and each eye is presented into the XR layer; without a headset the page
// plays a scripted controller (pick up a cube, lift it, teleport) and shows both eyes side by side.
#include "engine/gfx/gl/GlExternalBlit.h"
#include "engine/platform/InputFlow.h"
#include "engine/platform/Platform.h"
#include "engine/xr/WebXrHost.h"
#include "engine/render/ProceduralMesh.h"
#include "engine/render/Renderer3D.h"
#include "engine/xr/XrGrab.h"
#include "engine/xr/XrRig.h"
#include "engine/xr/XrTeleport.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace aiverse;
namespace ei = lib::gameplay::inputflow;
namespace wx = platform::webxr;

namespace {
constexpr int kEyeW = 640, kEyeH = 720;
gfx::Device* device = nullptr;
render::Renderer3D renderer;
std::unique_ptr<render::Model> floorModel, tableModel, cubeModel, handModel, arcModel, markerModel;
std::array<gfx::TextureHandle, 2> eyeColor{}, eyeDepth{};
int eyeW = kEyeW, eyeH = kEyeH;

World world;
Entity rig = kNullEntity;
std::vector<Entity> cubes;
ei::InputFlow input;
std::unique_ptr<ei::XrInput> xrInput;
std::unique_ptr<xr::XrRigDriver> rigDriver;
std::unique_ptr<xr::XrGrabDriver> grabDriver;
std::unique_ptr<xr::XrTeleportDriver> teleportDriver;
xr::WebXrArBackend arBackend;
double clock = 0;
int scriptFrame = 0;

render::float3 f3(const Vec3& v) { return {float(v.x.toDouble()), float(v.y.toDouble()), float(v.z.toDouble())}; }
render::float3 f3(const ei::XrVec3& v) { return {v.x, v.y, v.z}; }
ei::XrVec3 xv(const Vec3& v) { return {float(v.x.toDouble()), float(v.y.toDouble()), float(v.z.toDouble())}; }

std::unique_ptr<render::Model> boxModel(const char* name, render::ProceduralMaterial mat, render::float3 half) {
    auto m = std::make_unique<render::Model>();
    m->path = name;
    render::Node root; root.name = name; m->nodes.push_back(root);
    const int id = render::addProceduralMaterial(*m, mat);
    render::ProceduralMeshWriter w(*m, 0, name);
    w.setMaterial(id);
    w.box({0, 0, 0}, half);
    w.finish();
    m->finalize();
    return m;
}

void buildScene() {
    rig = world.create();
    world.add<Transform>(rig);
    world.add<xr::XrRig>(rig);
    world.add<xr::XrTeleporter>(rig);
    const float xs[3] = {-0.25f, 0.0f, 0.25f};
    for (float x : xs) {
        const Entity c = world.create();
        world.add<Transform>(c).pos = {xr::xrReal(x), xr::xrReal(0.86f), xr::xrReal(-0.9f)};
        world.add<xr::XrGrabbable>(c);
        cubes.push_back(c);
    }
}

// Ray against the floor (y = 0, inside the room) and the table top, for the teleport arc.
std::optional<xr::XrArcHit> roomRay(const ei::XrVec3& a, const ei::XrVec3& b) {
    if (a.y > 0.8f && b.y <= 0.8f) {
        const float t = (a.y - 0.8f) / (a.y - b.y);
        const ei::XrVec3 p{a.x + (b.x - a.x) * t, 0.8f, a.z + (b.z - a.z) * t};
        if (std::abs(p.x) < 0.6f && std::abs(p.z + 0.9f) < 0.35f) return xr::XrArcHit{p, {0, 1, 0}, false};  // table: not standable
    }
    if (a.y > 0 && b.y <= 0) {
        const float t = a.y / (a.y - b.y);
        const ei::XrVec3 p{a.x + (b.x - a.x) * t, 0, a.z + (b.z - a.z) * t};
        if (std::abs(p.x) < 3 && std::abs(p.z) < 3) return xr::XrArcHit{p, {0, 1, 0}, true};
    }
    return std::nullopt;
}

// Desktop / capture: a scripted right controller reaches for the middle cube, grabs it, lifts it, then aims a
// teleport and releases. Returns the frame for XrInput.
ei::XrFrame scriptedFrame() {
    ei::XrFrame f;
    f.time = clock;
    const float s = float(scriptFrame);
    f.head = {{0, 1.6f, 0}, {-0.17f, 0, 0, 0.985f}, true};  // looking slightly down at the table
    auto& c = f.controllers[1];
    c.active = true;
    const float reach = std::min(1.0f, s / 60.0f), lift = std::clamp((s - 80) / 60.0f, 0.0f, 1.0f);
    const ei::XrVec3 start{0.25f, 1.1f, -0.35f}, cube{0.0f, 0.86f, -0.9f};
    ei::XrVec3 p{start.x + (cube.x - start.x) * reach, start.y + (cube.y - start.y) * reach, start.z + (cube.z - start.z) * reach};
    p.y += 0.35f * lift;
    p.z += 0.25f * lift;
    c.grip = c.aim = {p, {0, 0, 0, 1}, true};
    if (s >= 145) c.aim.orientation = {-0.1677f, -0.2549f, -0.0449f, 0.9513f};  // 30° right, 20° down: at the floor
    const bool grip = s >= 62 && s < 200;
    c.button(ei::XrButton::Grip) = c.axis(ei::XrAxis::Grip) = grip ? 1.0f : 0.0f;
    auto& l = f.controllers[0];
    l.active = true;
    l.grip = l.aim = {{-0.25f, 1.1f, -0.3f}, {-0.38f, 0, 0, 0.92f}, true};
    l.axis(ei::XrAxis::ThumbstickY) = 0;
    f.controllers[1].axis(ei::XrAxis::ThumbstickY) = (s >= 150 && s < 200) ? 1.0f : 0.0f;  // aim teleport
    return f;
}

void ensureTargets(gfx::Device& dev, int w, int h) {
    if (eyeColor[0].valid() && w == eyeW && h == eyeH) return;
    for (int i = 0; i < 2; ++i) {
        if (eyeColor[i].valid()) dev.destroyTexture(eyeColor[i]);
        if (eyeDepth[i].valid()) dev.destroyTexture(eyeDepth[i]);
        gfx::TextureDesc c; c.width = w; c.height = h; c.format = gfx::PixelFormat::RGBA8; c.renderTarget = true;
        eyeColor[i] = dev.createTexture(c);
        gfx::TextureDesc d = c; d.format = gfx::PixelFormat::Depth; d.filter = gfx::Filter::Nearest;
        eyeDepth[i] = dev.createTexture(d);
    }
    eyeW = w; eyeH = h;
}

// eye < 0 draws straight to the canvas (desktop preview).
void drawWorld(const render::Camera& cam, int eye) {
    const int w = eye < 0 ? platform::framebufferWidth() : eyeW, h = eye < 0 ? platform::framebufferHeight() : eyeH;
    renderer.beginScene(cam, w, h);
    auto draw = [&](const render::Model& m, render::float3 pos, render::quat q = {}) {
        render::ModelDraw cmd;
        cmd.model = &m;
        cmd.world = render::mat4::trs(pos, q, {1, 1, 1});
        renderer.drawModel(cmd);
    };
    if (!(wx::active() && wx::mode() == wx::Mode::Ar)) draw(*floorModel, {0, -0.05f, 0});
    draw(*tableModel, {0, 0.4f, -0.9f});
    for (Entity c : cubes) draw(*cubeModel, f3(world.get<Transform>(c).pos));
    const auto& rt = world.get<Transform>(rig);
    const float yaw = float(rt.yaw.toDouble());
    for (auto node : {xr::XrNode::LeftGrip, xr::XrNode::RightGrip}) {
        const auto p = rigDriver->worldPose(node, xv(rt.pos), yaw);
        if (p.valid) draw(*handModel, f3(p.position), {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w});
    }
    if (teleportDriver->phase() == xr::XrTeleportPhase::Aiming) {
        const auto& arc = teleportDriver->arc();
        for (const auto& point : arc.points) draw(*arcModel, f3(point));
        if (arc.valid()) draw(*markerModel, f3(arc.target));
    }
    gfx::PassDesc pass;
    if (eye >= 0) {
        pass.colorTarget = eyeColor[std::size_t(eye)];
        pass.depthTarget = eyeDepth[std::size_t(eye)];
    }
    const bool ar = wx::active() && wx::mode() == wx::Mode::Ar;
    pass.clearColor[0] = ar ? 0 : 0.05f; pass.clearColor[1] = ar ? 0 : 0.06f; pass.clearColor[2] = ar ? 0 : 0.08f; pass.clearColor[3] = ar ? 0 : 1;
    renderer.render(pass);
    device->endPass();
}

void simulate(float dt) {
    if (!wx::active()) xrInput->submit(scriptedFrame());
    input.update(dt);
    const auto& rt = world.get<Transform>(rig);
    const float yaw = float(rt.yaw.toDouble());
    auto rigCmd = rigDriver->update(input, *xrInput, world.get<xr::XrRig>(rig), yaw, dt);
    xr::applyXrRigCommands(world, std::span(&rigCmd, 1), Real::fromRatio(1, 72));
    std::array<ei::XrPose, 2> hands{rigDriver->worldPose(xr::XrNode::LeftGrip, xv(rt.pos), yaw),
                                    rigDriver->worldPose(xr::XrNode::RightGrip, xv(rt.pos), yaw)};
    std::array<ei::XrPose, 2> aims{rigDriver->worldPose(xr::XrNode::LeftAim, xv(rt.pos), yaw),
                                   rigDriver->worldPose(xr::XrNode::RightAim, xv(rt.pos), yaw)};
    const auto grabs = grabDriver->update(input, hands, aims, clock);
    for (const auto& t : xr::applyXrGrabCommands(world, grabs)) {
        (void)t;  // no physics in this room: a released cube stays where it was let go
    }
    world.each<xr::XrHeld>([](Entity e, xr::XrHeld& h) { world.get<Transform>(e).pos = h.targetPosition; });
    const auto head = rigDriver->worldPose(xr::XrNode::Head, xv(rt.pos), yaw);
    const ei::XrVec3 headOffset{head.position.x - float(rt.pos.x.toDouble()), 0, head.position.z - float(rt.pos.z.toDouble())};
    if (auto jump = teleportDriver->update(input, aims[1], headOffset, dt, roomRay)) {
        std::array<xr::XrTeleportCommand, 1> cmds{*jump};
        xr::applyXrTeleportCommands(world, cmds, Real::fromRatio(1, 72));
    }
    clock += dt;
    ++scriptFrame;
}

render::Camera eyeCamera(const ei::XrPose& pose, float l, float r, float d, float u) {
    render::Camera cam;
    cam.setPose(f3(pose.position), {pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w});
    cam.setFrustumTangents(l, r, d, u);
    cam.zNear = 0.05f;
    cam.zFar = 100;
    return cam;
}
} // namespace

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE int xr_room_enter(int ar) { return wx::start(ar ? wx::Mode::Ar : wx::Mode::Vr) ? 1 : 0; }
extern "C" EMSCRIPTEN_KEEPALIVE int xr_room_supported(int ar) { return wx::supported(ar ? wx::Mode::Ar : wx::Mode::Vr) ? 1 : 0; }
extern "C" EMSCRIPTEN_KEEPALIVE int xr_room_frame() { return scriptFrame; }
extern "C" EMSCRIPTEN_KEEPALIVE int xr_room_held() { int n = 0; world.each<xr::XrHeld>([&](Entity, xr::XrHeld&) { ++n; }); return n; }
#endif

int aiverseMain(int, char**) {
    platform::AppConfig cfg;
    cfg.width = 1280; cfg.height = 720; cfg.highDpi = false; cfg.title = "AIVERSE · XR room";
    platform::AppCallbacks cb;
    cb.init = [](gfx::Device& dev) {
        device = &dev;
        if (!renderer.init(dev)) platform::requestQuit();
        floorModel = boxModel("XrFloor", {"Floor", {0.34f, 0.36f, 0.4f, 1}, 0, 0.8f}, {3, 0.05f, 3});
        tableModel = boxModel("XrTable", {"Table", {0.55f, 0.38f, 0.22f, 1}, 0, 0.5f}, {0.6f, 0.4f, 0.35f});
        cubeModel = boxModel("XrCube", {"Cube", {0.95f, 0.45f, 0.12f, 1}, 0, 0.35f}, {0.05f, 0.05f, 0.05f});
        handModel = boxModel("XrHand", {"Controller", {0.15f, 0.55f, 0.95f, 1}, 0.3f, 0.3f, {0.02f, 0.08f, 0.2f}}, {0.03f, 0.03f, 0.08f});
        arcModel = boxModel("XrArc", {"Arc", {0.3f, 0.9f, 0.5f, 1}, 0, 0.5f, {0.1f, 0.5f, 0.2f}}, {0.012f, 0.012f, 0.012f});
        markerModel = boxModel("XrMarker", {"Marker", {0.3f, 0.9f, 0.5f, 1}, 0, 0.5f, {0.1f, 0.6f, 0.25f}}, {0.22f, 0.006f, 0.22f});
        for (auto* m : {floorModel.get(), tableModel.get(), cubeModel.get(), handModel.get(), arcModel.get(), markerModel.get()}) render::uploadModel(dev, *m);
        std::string err;
        platform::inputflow_config::installAsset(input, platform::inputflow_presets::xrReference(), &err);
        xrInput = std::make_unique<ei::XrInput>(input);
        buildScene();
        rigDriver = std::make_unique<xr::XrRigDriver>(rig);
        grabDriver = std::make_unique<xr::XrGrabDriver>(rig,
            [](xr::XrVec3 p, float radius) {
                for (Entity c : cubes) {
                    const auto q = xv(world.get<Transform>(c).pos);
                    const float dx = p.x - q.x, dy = p.y - q.y, dz = p.z - q.z;
                    if (std::sqrt(dx * dx + dy * dy + dz * dz) <= radius + 0.05f) return c;
                }
                return kNullEntity;
            },
            nullptr,
            [](Entity e) { return ei::XrPose{xv(world.get<Transform>(e).pos), {}, true}; });
        teleportDriver = std::make_unique<xr::XrTeleportDriver>(rig);
        wx::attachInput(xrInput.get());
        wx::attachAr(&arBackend);
        wx::available();
    };
    cb.frame = [](gfx::Device& dev, double dt) {
        simulate(float(std::clamp(dt, 0.001, 0.05)));
        if (wx::inXrFrame() && wx::views().size() == 2) {
            const auto& views = wx::views();
            ensureTargets(dev, views[0].width, views[0].height);
            for (int e = 0; e < 2; ++e) {
                const auto& v = views[std::size_t(e)];
                drawWorld(eyeCamera(v.pose, v.leftTan, v.rightTan, v.downTan, v.upTan), e);
            }
            wx::present(dev, eyeColor);
            return;
        }
        // Desktop: the simulated head's view straight on the canvas (a spectator of the scripted session).
        const auto& rt = world.get<Transform>(rig);
        const auto head = rigDriver->worldPose(xr::XrNode::Head, xv(rt.pos), float(rt.yaw.toDouble()));
        const float aspect = float(platform::framebufferWidth()) / float(std::max(1, platform::framebufferHeight()));
        drawWorld(eyeCamera(head, -0.62f * aspect, 0.62f * aspect, -0.62f, 0.62f), -1);
    };
    cb.shutdown = [] {
        device->waitForResourceIdle();
        renderer.shutdown();
        for (auto* m : {floorModel.get(), tableModel.get(), cubeModel.get(), handModel.get(), arcModel.get(), markerModel.get()}) render::releaseModel(*device, *m);
        for (int i = 0; i < 2; ++i) { if (eyeColor[i].valid()) device->destroyTexture(eyeColor[i]); if (eyeDepth[i].valid()) device->destroyTexture(eyeDepth[i]); }
    };
    return platform::run(cfg, cb);
}
