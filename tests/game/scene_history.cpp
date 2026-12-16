#include "engine/view/game/GameView.h"
#include "engine/game/GameCore.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>

using namespace aiverse;

namespace {
void sparseLifetime() {
    Pool<view::SceneSample<int>> rows;
    Pool<view::SceneSample<view::VehicleBodyPose>> vehicles;
    uint64_t revision = 0;
    uint32_t frame = 0;
    const Entity e{7, 0}, replacement{7, 1};
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    const auto& first = view::sampleScene(rows, e, 8, 1, frame);
    AIVERSE_TEST_CHECK(first.prev == 8 && first.cur == 8);
    const auto& next = view::sampleScene(rows, e, 9, 2, frame);
    AIVERSE_TEST_CHECK(next.prev == 8 && next.cur == 9);
    const auto& again = view::sampleScene(rows, e, 11, 2, frame);
    AIVERSE_TEST_CHECK(again.prev == 8 && again.cur == 9);
    const auto& snapped = view::sampleScene(rows, e, 12, 3, frame, true);
    AIVERSE_TEST_CHECK(snapped.prev == 12 && snapped.cur == 12);
    const auto& reused = view::sampleScene(rows, replacement, 71, 3, frame);
    AIVERSE_TEST_CHECK(rows.size() == 1 && reused.prev == 71 && !rows.hasEntity(e));
    AIVERSE_TEST_CHECK(rows.hasEntity(replacement) && rows.entityAt(0) == replacement);
    view::VehicleBodyPose pose{};
    pose.pitch = 0.25f;
    view::sampleScene(vehicles, replacement, pose, 3, frame);
    pose.pitch = 0.75f;
    const auto& turn = view::sampleScene(vehicles, replacement, pose, 4, frame);
    AIVERSE_TEST_CHECK(turn.prev.pitch == 0.25f && turn.cur.pitch == 0.75f);
    frame = 255;
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 1 && vehicles.size() == 1);
    view::sampleScene(rows, Entity{2, 1}, 22, 8, frame);
    view::sampleScene(rows, Entity{5, 1}, 55, 8, frame);
    frame = 511;
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 2 && vehicles.size() == 0 && !rows.hasEntity(replacement));
    AIVERSE_TEST_CHECK(rows.get(2).cur == 22 && rows.get(5).cur == 55);
    view::sampleScene(vehicles, replacement, pose, 9, frame);
    view::beginSceneHistory(2, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 0 && vehicles.size() == 0);
}

void sceneRollback(bool cow) {
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"pawn":{"move":{"speed":1}}}})"),
              Json::parse(R"({"size":[8,8],"players":[{},{}],"entities":[{"type":"pawn","owner":1,"pos":[1,1]}]})"));
    auto& w = sim.world();
    w.enableCowSnapshots(cow);
    const Entity e = w.pool<game::Unit>().entityAt(0);
    w.get<game::Unit>(e).facing = Vec3{1_fx, {}, {}};
    game::GameScene scene;
    const auto saved = sim.serialize();
    AIVERSE_TEST_CHECK(!saved.empty());
    const auto hash = sim.checksum();
    SimSnapshot snap;
    sim.saveState(snap);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.hasEntity(e) && scene.objects.front().entity == e);
    AIVERSE_TEST_CHECK(sim.checksum() == hash && sim.serialize() == saved);
    sim.step();
    w.get<Transform>(e).prevPos.x -= 1_fx;
    w.get<game::Unit>(e).facing = Vec3{1_fx, {}, 1_fx};
    game::sceneFromSim(sim, scene, 0.5f, 0);
    const auto facing = scene.objects.front().facing;
    AIVERSE_TEST_CHECK(std::abs(facing.x - 0.8944272f) < 1e-6f && std::abs(facing.z - 0.4472136f) < 1e-6f);
    sim.loadState(snap);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.get(e.index).prev.z == 0 && sim.checksum() == hash);
    w.get<game::Unit>(e).facing = Vec3{{}, {}, 1_fx};
    SimSnapshot fork;
    sim.saveState(fork);
    sim.loadState(fork);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.get(e.index).cur.z == 1);
    AIVERSE_TEST_CHECK(sim.deserialize(saved));
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.objects.front().facing.x == 1 && scene.facingTracks.get(e.index).cur.z == 0 && sim.serialize() == saved);
}

// Compare the former map and the ECS pool in the same process, with identical input.
void benchmark() {
    constexpr uint32_t n = 8192;
    std::array<long long, 9> oldTimes{}, newTimes{};
    using Sample = game::GameScene::FacingTrack;
    for (size_t pair = 0; pair < oldTimes.size(); ++pair) {
        uint64_t oldSum = 0, newSum = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const bool pool = (pair + pass) % 2;
            std::unordered_map<uint64_t, Sample> legacy;
            Pool<Sample> rows;
            const auto start = std::chrono::steady_clock::now();
            for (uint32_t tick = 0; tick < 64; ++tick) {
                for (uint32_t i = 0; i < n; ++i) {
                    const Entity e{(i * 73 + tick) % n, 2};
                    const render::float3 f{float(tick), 0, float(e.index)};
                    if (pool) {
                        const auto& row = view::sampleScene(rows, e, f, tick, tick);
                        newSum += uint64_t(row.prev.x + row.cur.z);
                    } else {
                        auto [it, fresh] = legacy.try_emplace(e.packed());
                        auto& row = it->second;
                        if (fresh) row.prev = row.cur = f;
                        else if (row.tick != tick) { row.prev = row.cur; row.cur = f; }
                        row.tick = row.seen = tick;
                        oldSum += uint64_t(row.prev.x + row.cur.z);
                    }
                }
            }
            const auto elapsed = std::chrono::steady_clock::now() - start;
            (pool ? newTimes : oldTimes)[pair] = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
        }
        AIVERSE_TEST_CHECK(oldSum == newSum && newSum != 0);
    }
    std::sort(oldTimes.begin(), oldTimes.end());
    std::sort(newTimes.begin(), newTimes.end());
    std::printf("scene_history 8192 entities x 64 ticks, 9 pairs, median us map=%lld pool=%lld\n", oldTimes[4], newTimes[4]);
}
} // namespace

int aiverseMain(int, char**) {
    sparseLifetime();
    sceneRollback(false);
    sceneRollback(true);
    benchmark();
    std::puts("scene_history: generation, expiry, pose, deep/COW rollback and archive parity passed");
    return 0;
}
