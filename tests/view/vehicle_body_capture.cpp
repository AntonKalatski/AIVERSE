// V1 visuals capture fixture (real renderer; run with AIVERSE_SCREENSHOT and AIVERSE_EXIT_AFTER_FRAMES, on macOS also
// AIVERSE_BACKGROUND=1). A suspended car brakes hard from speed while its front-right wheel climbs a kerb; the frame
// shows the controller tick of the deepest dive with the body pose and wheel lifts from the shared presentation helper
// (engine/view/VehicleBodyPresentation.h) exactly as the hosts draw them. A second car of the same type parked on flat
// ground beside it is the level reference. Everything is computed from the authoritative controller state and its
// step telemetry; nothing is exaggerated. Prints the pose it draws.
#include "engine/mechanics/VehicleControllers.h"
#include "engine/platform/Platform.h"
#include "engine/render/Renderer3D.h"
#include "engine/view/VehicleBodyPresentation.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
using namespace aiverse;
namespace lm = aiverse::lib::mechanics;

namespace {
// Unit box (0..1 on y, centred on x / z) with flat normals.
render::Model makeBox(render::float4 color) {
    render::Model m;
    m.nodes.emplace_back(); m.nodes[0].mesh = 0; m.meshes.emplace_back();
    const float l = -0.5f, h = 0.5f;
    const render::float3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& a : n) {
        // two tangent axes of the face
        const render::float3 u = a.x != 0 ? render::float3{0, 1, 0} : render::float3{1, 0, 0};
        const render::float3 v = render::cross(a, u);
        const render::float3 c{a.x * h, 0.5f + a.y * h, a.z * h};
        const uint32_t base = uint32_t(m.vertices.size());
        for (int k = 0; k < 4; ++k) {
            const float su = (k == 1 || k == 2) ? h : l, sv = (k >= 2) ? h : l;
            render::ModelVertex vx;
            vx.pos = {c.x + u.x * su + v.x * sv, c.y + u.y * su + v.y * sv, c.z + u.z * su + v.z * sv};
            vx.nrm = a;
            m.vertices.push_back(vx);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    render::Primitive p; p.indexCount = uint32_t(m.indices.size()); p.vertexCount = uint32_t(m.vertices.size());
    m.meshes[0].primitives.push_back(p);
    m.finalize();
    m.materials[0].baseColor = color;
    return m;
}

struct Car {
    view::VehicleBodyPose pose;
    render::float3 ground;
    render::float3 forward{0, 0, 1};
};
} // namespace

int aiverseMain(int argc, char** argv) {
    // "side" (argument 1): a level side view of the diving car only, for the pitch; default: three-quarter view of both cars
    const bool side = argc > 1 && std::string(argv[1]) == "side";
    // A soft road car (real controller parameters, no anti-roll bar): visible but physical dive and roll.
    lm::VehicleControllerDef def;
    auto& sp = def.wheeled.suspension;
    sp.stiffness = Real::fromInt(18000); sp.damping = Real::fromInt(2200); sp.travel = Real::fromRatio(25, 100);
    def.wheeled.cgHeight = Real::fromRatio(6, 10);
    const Real dt = Real::fromRatio(1, 60), kerbHeight = Real::fromRatio(12, 100);

    // Drive: full throttle for 3 s, then full brake; from the brake on, the front-right wheel is on the kerb.
    auto s = lm::makeVehicleState(def, {}, Real{});
    uint32_t t = 0;
    for (; t < 180; ++t) lm::stepVehicle(def, s, t, dt, {1_fx}, {});
    lm::VehicleContacts kerb; kerb.wheels.assign(def.wheeled.wheels.size(), lm::VehicleWheelContact{});
    kerb.wheels[1].height = kerbHeight;
    lm::VehicleInput brake; brake.brake = 1_fx;
    Car diving; float deepest = 0; uint32_t at = 0; float speedAt = 0;
    for (int i = 0; i < 40; ++i, ++t) {
        auto r = lm::stepVehicle(def, s, t, dt, brake, kerb);
        if (!r) { std::printf("vehicle step refused at tick %u\n", t); return 1; }
        const auto pose = view::vehicleBodyPose(def, s, r->telemetry);
        if (pose.pitch < deepest) { deepest = pose.pitch; diving.pose = pose; at = t; speedAt = float(lm::vehicleForwardSpeed(s).toDouble()); }
    }
    const float deg = 57.29578f;
    std::printf("vehicle body capture: tick %u speed %.1f m/s pitch %.2f deg roll %.2f deg drop %.3f m wheel lifts FL %.3f FR %.3f RL %.3f RR %.3f m (kerb %.2f m under FR)\n",
                at, speedAt, diving.pose.pitch * deg, diving.pose.roll * deg, diving.pose.drop,
                diving.pose.wheelLift[0], diving.pose.wheelLift[1], diving.pose.wheelLift[2], diving.pose.wheelLift[3], float(kerbHeight.toDouble()));
    diving.ground = {0, 0, 0};
    Car parked; parked.ground = {-2.6f, 0, 4.6f};   // screen left of the diving car from the camera below
    parked.pose = view::vehicleBodyPose(def, lm::makeVehicleState(def, {}, Real{}));

    render::Renderer3D renderer; gfx::Device* device = nullptr;
    render::Model body = makeBox({0.85f, 0.18f, 0.15f, 1}), reference = makeBox({0.55f, 0.6f, 0.68f, 1}), wheel = makeBox({0.06f, 0.06f, 0.07f, 1}),
                  kerbBox = makeBox({0.92f, 0.92f, 0.88f, 1}), road = makeBox({0.28f, 0.29f, 0.31f, 1});
    platform::AppConfig config; config.title = "AIVERSE vehicle body capture"; config.width = 1280; config.height = 720;
    platform::AppCallbacks cb;
    cb.init = [&](gfx::Device& dev) {
        device = &dev; renderer.init(dev); renderer.setShadowQuality(render::ShadowQuality::Medium);
        for (auto* m : {&body, &reference, &wheel, &kerbBox, &road}) render::uploadModel(dev, *m);
    };
    auto drawCar = [&](const Car& c, const render::Model& paint) {
        const float yaw = std::atan2(c.forward.x, c.forward.z);
        const render::mat4 frame = view::vehicleBodyFrame(c.pose, c.ground, c.forward, 1);
        const render::mat4 facing = render::mat4::rotateY(yaw);
        render::ModelDraw d;
        // body shell above the wheels (1.5 m wide so the 0.8 m wheel offsets show), cabin on top
        d.model = &paint;
        d.world = frame * render::mat4::translate(c.ground) * facing * render::mat4::translate({0, 0.42f, 0}) * render::mat4::scale({1.5f, 0.55f, 4.0f});
        renderer.drawModel(d);
        d.world = frame * render::mat4::translate(c.ground) * facing * render::mat4::translate({0, 0.97f, -0.25f}) * render::mat4::scale({1.3f, 0.45f, 2.0f});
        renderer.drawModel(d);
        const render::mat4 tilt = frame * facing;
        const render::float3 origin = tilt.transformPoint({0, 0, 0});
        for (uint8_t i = 0; i < c.pose.wheels; ++i) {
            const auto& w = def.wheeled.wheels[i];
            const float r = float(w.radius.toDouble());
            const auto hub = view::vehicleWheelHub(c.pose, i, c.ground, c.forward, 1, {float(w.offset.x.toDouble()), r, float(w.offset.z.toDouble())});
            render::ModelDraw wd; wd.model = &wheel;
            wd.world = render::mat4::translate(hub) * render::mat4::translate({-origin.x, -origin.y, -origin.z}) * tilt *
                       render::mat4::translate({0, -r, 0}) * render::mat4::scale({0.28f, 2 * r, 2 * r});
            renderer.drawModel(wd);
        }
    };
    cb.frame = [&](gfx::Device& dev, double) {
        render::Camera cam; cam.target = {-1.1f, 0.5f, 2.2f}; cam.distance = 10.5f; cam.pitch = 0.16f; cam.yaw = 1.05f; cam.fovY = 0.6f;
        if (side) { cam.target = {0, 0.6f, 0}; cam.distance = 9; cam.pitch = 0.04f; cam.yaw = 1.5707963f; }
        renderer.beginScene(cam, dev.framebufferWidth(), dev.framebufferHeight());
        render::ModelDraw g; g.model = &road; g.world = render::mat4::translate({0, -0.05f, 0}) * render::mat4::scale({30, 0.05f, 30}); renderer.drawModel(g);
        // the kerb under the front-right wheel (library right of +z facing = world +x)
        const auto& fr = def.wheeled.wheels[1];
        render::ModelDraw k; k.model = &kerbBox;
        k.world = render::mat4::translate({float(fr.offset.x.toDouble()), 0, float(fr.offset.z.toDouble()) - 0.4f}) *
                  render::mat4::scale({0.6f, float(kerbHeight.toDouble()), 3.0f});
        renderer.drawModel(k);
        drawCar(diving, body);
        if (!side) drawCar(parked, reference);
        gfx::PassDesc p; p.clearColor[0] = .55f; p.clearColor[1] = .66f; p.clearColor[2] = .78f; renderer.render(p);
    };
    cb.shutdown = [&] {
        for (auto* m : {&body, &reference, &wheel, &kerbBox, &road}) render::releaseModel(*device, *m);
        renderer.shutdown();
    };
    return platform::run(config, cb);
}
