// ECS view camera of the game client: a camera entity (CameraComponent + CameraOutputComponent{Screen} + a rig) from
// the project's cameras.json drives the main view. Opt in with game.json "lens": {"screen": true}. The entity lives in
// a presentation ECS world of the client (cameras are presentation, never simulation state); a rig target that the
// asset leaves unset is bound to the local player's hero in the simulation world. Rig modes and their components are
// the shared LENS ones (engine/render/CameraRig.h): e.g. Shoulder + CameraShoulderComponent = third-person view.
#include "GameClient.h"
#include "engine/view/game/GameView.h"
#include "engine/render/CameraRig.h"
#include "engine/sim/CameraSceneAsset.h"
#include "engine/sim/SceneHierarchy.h"
#include "engine/game/ColliderShape.h"
#include <cmath>
#include <cstdio>

namespace aiverse::client {

struct GameClient::ViewCameraState {
    World world;
    SceneHierarchy hierarchy;
    render::CameraRigEvaluator rig;
    Entity camera = kNullEntity;
};

// The highest-priority enabled camera with a screen output.
static Entity pickScreenCamera(const World& w, const std::vector<Entity>& loaded) {
    Entity best = kNullEntity;
    int32_t priority = 0;
    for (Entity e : loaded) {
        const auto* c = w.tryGetConst<CameraComponent>(e);
        const auto* out = w.tryGetConst<CameraOutputComponent>(e);
        if (!c || !c->enabled || (out && out->kind != CameraOutputKind::Screen)) continue;
        if (!best.valid() || c->priority > priority) { best = e; priority = c->priority; }
    }
    return best;
}

void GameClient::viewCameraLoad() {
    viewCamera_.reset();
    if (!manifest_["lens"].getBool("screen", false)) return;
    std::string bytes, error;
    if (!platform::readContentFile("cameras.json", bytes)) {
        std::fprintf(stderr, "[lens] screen camera: cameras.json not found\n");
        return;
    }
    auto state = std::make_shared<ViewCameraState>();
    std::vector<Entity> loaded;
    try {
        if (!loadCameraScene(state->world, state->hierarchy, Json::parse(bytes), &loaded, &error)) {
            std::fprintf(stderr, "[lens] screen camera: %s\n", error.c_str());
            return;
        }
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "[lens] screen camera: %s\n", ex.what());
        return;
    }
    state->camera = pickScreenCamera(state->world, loaded);
    if (!state->camera.valid()) {
        std::fprintf(stderr, "[lens] screen camera: cameras.json has no enabled camera with a screen output\n");
        return;
    }
    viewCamera_ = std::move(state);
}

void GameClient::viewCameraLook(float dx, float dy) {
    if (!viewCamera_) return;
    viewCamera_->rig.shoulderLookX += dx;
    viewCamera_->rig.shoulderLookY += dy;
}

bool GameClient::viewCameraFrame(double dt) {
    if (!viewCamera_ || !sim_) return false;
    auto& vc = *viewCamera_;
    auto* rig = vc.world.tryGet<CameraRigComponent>(vc.camera);
    // the local hero (direct control), or the possessed unit
    Entity hero = kNullEntity;
    if (directControlActive()) hero = mod().directControl()->heroOf(*sim_, human_);
    if (!hero.valid()) hero = possessedUnit();
    if (rig && !rig->target.valid() && !hero.valid()) return false;   // nothing to look at yet
    const Entity target = rig && rig->target.valid() ? rig->target : hero;
    // "moving": the player steers (the third-person orbit returns only then when returnWhileMoving)
    vc.rig.shoulderMoving = directControlActive() ? tdInput_.moveMag > 0 : true;
    vc.rig.targetResolver = [&](Entity e, render::float3& pos, render::float3& forward) {
        if (e != target && !(rig && e == rig->target)) return false;
        for (const auto& o : scene_->objects)   // interpolated + predicted presentation position and facing
            if (o.entity == target) {
                pos = render::float3{o.pos.x, o.pos.y, o.pos.z};
                forward = render::float3{o.facing.x, 0, o.facing.z};
                if (sim_->world().alive(target))   // height: the simulation Transform (posed / climbing heroes)
                    pos.y = float(sim_->world().get<Transform>(target).pos.y.toDouble());
                return true;
            }
        if (!sim_->world().alive(target)) return false;
        const auto& t = sim_->world().get<Transform>(target);
        const float a = float(t.yaw.toDouble()) * 6.28318530718f;   // turns: 0 = +Z, 0.25 = +X
        pos = render::float3{float(t.pos.x.toDouble()), float(t.pos.y.toDouble()), float(t.pos.z.toDouble())};
        forward = render::float3{std::sin(a), 0, std::cos(a)};
        return true;
    };
    // Obstacles of a Shoulder boom: the ColliderShape entities of the simulation (trunks, rocks, logs), found through the
    // unit hash. The followed entity has none of its own; a shape the probe starts in (a trunk it climbs) is skipped.
    const GameState& gs = mod().state(*sim_);
    const Real reach = game::maxColliderReach(sim_->world());
    vc.rig.shoulderSweep = [&, reach](lib::gameplay::camera::V3 o, lib::gameplay::camera::V3 d, float distance, float radius) {
        const float origin[3] = {o.x, o.y, o.z}, dir[3] = {d.x, d.y, d.z};
        return game::sweepColliders(sim_->world(), gs.hash, origin, dir, distance, radius, reach);
    };
    if (rig && !rig->target.valid()) rig->target = hero;   // bound for this frame only (see below)
    vc.hierarchy.update(vc.world);
    render::EcsCameraView view;
    const bool ok = render::resolveEcsCamera(vc.world, vc.camera, view) &&
                    vc.rig.apply(vc.world, view, time_, float(dt));
    if (rig && rig->target == hero) rig->target = kNullEntity;   // follow whoever the hero is next frame
    vc.rig.targetResolver = nullptr;
    vc.rig.shoulderSweep = nullptr;
    if (!ok) return false;
    // render::Camera with a pose: keep yaw / pitch consistent for screen-relative sticks and picking
    cam_ = view.camera;
    return true;
}

} // namespace aiverse::client
