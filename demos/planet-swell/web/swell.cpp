#include "engine/platform/Platform.h"
#include "engine/view/game/GamePlanetRender.h"
#include "engine/world/nereid/NereidSphereSwell.h"
#include <emscripten.h>

using namespace aiverse;
namespace nw = aiverse::lib::nereid;
namespace {
World world;
Entity ocean, marker;
render::Renderer3D renderer;
game::PlanetRenderer planet;
render::Mesh buoy;
gfx::Device* device = nullptr;
int tick = 0, amplitude = 130;
double tickFraction = 0;
bool paused = false;

void initialize(gfx::Device& dev) {
    device = &dev;
    if (!renderer.init(dev)) std::abort();
    ocean = world.create();
    nw::WaterSphereComponent sea;
    sea.surfaceRadius = 32_fx;
    sea.floorRadius = 26_fx;
    world.add<nw::WaterSphereComponent>(ocean, sea);
    nw::WaterSphereWavesComponent waves;
    waves.cycles = 5_fx;
    waves.period = 6_fx;
    world.add<nw::WaterSphereWavesComponent>(ocean, waves);
    marker = world.create();
    world.add<Transform>(marker);

    game::PlanetWorld scene;
    auto& body = scene.bodies.emplace_back();
    body.id = "Ocean";
    body.radius = float(sea.surfaceRadius.toDouble());
    body.seaLevel = 0;
    body.faceSize = 128;
    body.corners.assign(6 * 129 * 129, -96);
    body.flags.assign(6 * 128 * 128, 0);
    planet.init(dev, game::TerrainLook{}, {}, "");
    planet.setWorld(scene);

    render::MeshBuilder mesh;
    const auto orange = render::rgba(255, 78, 12);
    const auto white = render::rgba(255, 245, 204);
    const auto dark = render::rgba(24, 39, 53);
    mesh.color(orange).cylinder({0,-.52f,0}, .36f, .68f, 32, true, .67f);
    mesh.color(dark).cylinder({0,.15f,0}, .70f, .09f, 32);
    mesh.color(orange).cylinder({0,.24f,0}, .66f, .23f, 32, true, .40f);
    mesh.color(white).cylinder({0,.47f,0}, .40f, .17f, 32, true, .33f);
    mesh.color(orange).cylinder({0,.64f,0}, .33f, .28f, 32, true, .22f);
    mesh.color(dark).cylinder({0,.92f,0}, .08f, .71f);
    mesh.color(white).cylinder({0,1.48f,0}, .19f, .07f);
    mesh.color(render::rgba(255,194,33)).sphere({0,1.68f,0}, .15f);
    buoy = mesh.upload(dev);
}

void frame(gfx::Device& dev, double dt) {
    if (!paused) {
        tickFraction += dt * 60;
        const int steps = int(tickFraction);
        tick = (tick + steps) % 360;
        tickFraction -= steps;
    }
    auto& waves = world.get<nw::WaterSphereWavesComponent>(ocean);
    waves.amplitude = Real::fromRatio(amplitude, 100);
    const auto time = Real::fromRatio(tick, 60);
    const auto& sea = world.get<nw::WaterSphereComponent>(ocean);
    const auto sample = nw::sampleWaterSphere(ocean, sea, {Real{},sea.surfaceRadius,Real{}}, &waves, time);
    auto& pose = world.get<Transform>(marker);
    pose.pos = sample.surfacePoint;
    const auto swell = nw::sphereSwellFrame(waves, time);
    render::Camera camera;
    camera.target = {0,32.45f,0};
    camera.distance = 12;
    camera.yaw = .30f;
    camera.pitch = .42f;
    camera.ortho = false;
    renderer.setPresentationTime(time.toDouble());
    renderer.beginScene(camera, platform::framebufferWidth(), platform::framebufferHeight());
    planet.draw(renderer, render::SphereViewFrame{}, time.toDouble(), 0, 0.f, {swell});
    renderer.drawMesh(buoy, render::mat4::translate({0,float(pose.pos.y.toDouble()),0}), {1,1,1,1});
    gfx::PassDesc pass;
    pass.clearColor[0] = .05f;
    pass.clearColor[1] = .19f;
    pass.clearColor[2] = .34f;
    renderer.render(pass);
    dev.endPass();
    EM_ASM({window.swellStatus($0,$1,$2,$3,$4,$5,$6);}, tick, amplitude, int(paused),
           (pose.pos.y - sea.surfaceRadius).toDouble(), swell.offset(0,1,0),
           planet.stats().drawn, int(planet.stats().triangles));
}
}

extern "C" EMSCRIPTEN_KEEPALIVE void control(int action, int value) {
    if (action == 0) paused = !paused;
    if (action == 1) {
        paused = true;
        tick = std::clamp(value, 0, 360);
        tickFraction = 0;
    }
    if (action == 2) amplitude = std::clamp(value, 0, 200);
}

int aiverseMain(int, char**) {
    platform::AppConfig cfg;
    cfg.width = 960;
    cfg.height = 440;
    cfg.highDpi = false;
    cfg.title = "AIVERSE · NEREID";
    platform::AppCallbacks cb;
    cb.init = initialize;
    cb.frame = frame;
    cb.shutdown = [] {
        device->waitForResourceIdle();
        planet.shutdown(*device);
        renderer.shutdown();
        device->destroyBuffer(buoy.vb);
        device->destroyBuffer(buoy.ib);
    };
    return platform::run(cfg, cb);
}
