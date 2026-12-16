// LIQUA in the game view (no GPU): sceneFromSim copies every volume's particles into GameScene::liquids with the
// recorded look (preset per material slot, splat radius), places them between ticks along their velocity, guesses
// the look of slots without a preset, and leaves GameScene::liquids empty for maps without liquid.
// Skips (77) without the installed sample templates (AIVERSE_TEMPLATES_DIR).
#include "engine/data/JsonCompose.h"
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/GpuLiquaSurface.h"
#include "engine/game/GameCore.h"
#include "engine/sim/Simulation.h"
#include "engine/view/game/GameLiquids.h"
#include "engine/view/game/GameView.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;

static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }

static const char* kLiqua = R"({"volumes":[
  {"id":"pond","box":{"lo":[2,0,2],"hi":[3,0.8,2.6]},"materials":[{"preset":"water"},{"preset":"lava"}],
   "fills":[{"lo":[2,0,2],"hi":[2.35,0.4,2.6]},{"lo":[2.6,0,2],"hi":[3,0.3,2.6],"material":1,"temperature":1150}]},
  {"id":"slide","box":{"lo":[5,0,2],"hi":[6,0.8,2.6]},"materials":[{"preset":"mud"}],
   "fills":[{"lo":[5,0,2],"hi":[5.3,0.5,2.6]}],"render":{"radius":0.045}}]})";

static std::unique_ptr<Simulation> make(const std::string& base, bool liquid) {
    Json rules = readComposedJson(base + "rules.json", fileReader());
    Json map = Json::parseFile(base + "maps/duel.json");
    if (liquid) map.set("liqua", Json::parse(kLiqua));
    auto sim = std::make_unique<Simulation>(SimConfig{7, 20, 0, true}, std::make_unique<game::GameCore>());
    sim->setup(rules, map);
    return sim;
}

#if defined(__APPLE__)
#include "liqua_pass_fixture.h"
#endif

int aiverseMain(int argc, char** argv) {
#if defined(__APPLE__)
    if (argc==2 && std::string(argv[1])=="--metal-passes") return game::test::checkLiquidPasses();
#else
    (void)argc;
    (void)argv;
#endif
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    if (!std::filesystem::exists(base + "rules.json")) { std::printf("SKIP no mushrooms template\n"); return 77; }
    try {
        using fluid::LiquaPreset;
        // Guessing the look of materials without a recorded preset.
        check(game::liquidLookGuess(fluid::liquaPreset<Real>(LiquaPreset::Water)) == LiquaPreset::Water, "guess water");
        check(game::liquidLookGuess(fluid::liquaPreset<Real>(LiquaPreset::Oil)) == LiquaPreset::Oil, "guess oil");
        check(game::liquidLookGuess(fluid::liquaPreset<Real>(LiquaPreset::Honey)) == LiquaPreset::Honey, "guess honey");
        check(game::liquidLookGuess(fluid::liquaPreset<Real>(LiquaPreset::Mud)) == LiquaPreset::Mud, "guess mud");
        check(game::liquidLookGuess(fluid::liquaPreset<Real>(LiquaPreset::Lava)) == LiquaPreset::Lava, "guess lava");

        // The map's first volume has two materials and the second is mud.
        // Add an eligible tank after them to exercise the exact source range.
        auto wet = make(base,true);
        fluid::LiquaVolumeDesc tank;
        std::string error;
        check(fluid::liquaParseVolume(Json::parse(R"({"id":"tank","box":{"lo":[4,0,3],"hi":[5,1,4]},
            "h":0.2,"render":{"surface":"mesh"},"fills":[{"lo":[4,0,3],"hi":[4.5,0.6,3.8]}]})"),tank,error), "mesh tank "+error);
        const auto spawned = fluid::liquaSpawn(wet->world(),tank,false);
        check(spawned.volume != kNullEntity, "spawn mesh tank");
        wet->step();
        const auto hash = wet->checksum();
        game::LiquidSceneFrame frame;
        game::liquidsFromWorld(wet->world(),0.5f,20,frame);
        check(!frame.surface.empty(), "map surface selected without environment override");
        game::liquidsFromWorld(wet->world(),0.5f,20,frame,true);
        const auto& waterSolver = wet->world().get<fluid::LiquaVolume>(spawned.volume).solver;
        check(!frame.surface.empty() && frame.surface.size()==waterSolver.size() && frame.surfaceStart>0 &&
              frame.surfaceStart+frame.surface.size()==frame.particles.size(),"mesh range");
        for (size_t i=0;i<frame.surface.size();++i) {
            const auto& p = frame.surface[i];
            const auto& a = frame.particles[frame.surfaceStart+i];
            check(p.position.x==a.x && p.position.y==a.y && p.position.z==a.z &&
                  p.velocity.y==float(waterSolver.worldVelocity(i).y.toDouble()),"interpolated mesh input");
        }
        fluid::LiquaMesh geometry;
        render::MeshBuilder builder;
        check(fluid::buildLiquaMesh(frame.grid,frame.surface,geometry) &&
              geometry.append(builder,0xffffffffu) && !builder.empty(),"scene mesh");
        std::printf("LIQUA tank: %zu particles, %zu vertices, %zu triangles\n",
                    frame.surface.size(),builder.vertexCount(),builder.indices().size()/3);
        game::liquidsFromWorld(wet->world(),1,20,frame,false);
        check(frame.surface.empty() && !frame.particles.empty() && wet->checksum()==hash,"mesh opt-out");
        auto dry = make(base, false);
        game::GameScene dryScene;
        game::sceneFromSim(*dry, dryScene, 1, 0);
        check(!dryScene.liquids, "no liquid frame without the section");

        auto sim = make(base, true);
        for (int t = 0; t < 10; ++t) sim->step();
        size_t total = 0, water = 0, lava = 0, mud = 0;
        std::vector<fluid::LiquaRenderParticle> expect;
        sim->world().eachExistingConst<fluid::LiquaVolume>([&](Entity, const fluid::LiquaVolume& v) {
            std::vector<fluid::LiquaRenderParticle> one;
            fluid::liquaRenderParticles(v.solver, one);
            expect.insert(expect.end(), one.begin(), one.end());
            total += v.solver.size();
        });
        game::GameScene scene;
        game::sceneFromSim(*sim, scene, 1, 0);
        check(scene.liquids && scene.liquids->volumes == 2, "both volumes in the frame");
        const auto& ps = scene.liquids->particles;
        check(ps.size() == total, "every particle copied");
        float maxErr = 0;
        for (size_t i = 0; i < ps.size(); ++i) {
            maxErr = std::max({maxErr, std::fabs(ps[i].x - expect[i].x), std::fabs(ps[i].y - expect[i].y), std::fabs(ps[i].z - expect[i].z)});
            water += ps[i].material == uint32_t(LiquaPreset::Water);
            lava += ps[i].material == uint32_t(LiquaPreset::Lava);
            mud += ps[i].material == uint32_t(LiquaPreset::Mud);
        }
        check(maxErr < 1e-5f, "alpha 1 = positions of the latest tick");
        check(water > 0 && lava > 0 && mud > 0 && water + lava + mud == total, "material slot -> preset look");
        check(std::fabs(scene.liquids->radius - 0.045f) < 1e-6f, "largest authored render radius");
        // Half a tick back along the velocity.
        game::GameScene half;
        game::sceneFromSim(*sim, half, 0.5f, 0);
        float moved = 0;
        for (size_t i = 0; i < ps.size(); ++i) moved = std::max(moved, std::fabs(half.liquids->particles[i].y - ps[i].y));
        check(moved > 0 && moved < 0.2f, "between ticks the particles move along their velocity");
        std::printf("liqua game view: %zu particles (water %zu, lava %zu, mud %zu), radius %.3f m, half-tick shift up to %.4f m\n",
                    total, water, lava, mud, scene.liquids->radius, moved);
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
