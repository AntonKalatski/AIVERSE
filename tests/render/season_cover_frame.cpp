// Native readbacks from the production terrain shader. Keep the two threshold
// fields fixed so a season change must reach the GPU through PHYSIS levels.
// Compare the staged and published paths at the same camera and NEREID rise.
#include "engine/game/GameCore.h"
#include "engine/physis/Physis.h"
#include "engine/world/nereid/NereidMapWaterLevel.h"
#include "engine/view/game/GameView.h"
#include "engine/platform/Platform.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include "engine/render/CameraPng.h"
#include "engine/render/RenderTargetPool.h"
#include "engine/view/game/GameTerrainRender.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::render;

namespace {
constexpr int W = 640, H = 360, N = 64;
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
// A sloped bank has a submerged edge and a dry centre. Draw up to the
// slope, without propagating through it into the lower hollow beyond.
void checkFloodEdge() {
    game::MapGrid grid;
    grid.init(4, 1);
    grid.flags = {game::kCellWater, game::kCellGround, game::kCellGround, game::kCellGround};
    game::TerrainLook look;
    look.waterOffset = 0;
    look.waterLevelMax = .5f;
    const float h[] = {-1, 0, .25f, 1.25f, -1};
    const auto layout = game::mapWaterLayout(grid, look, true, false,
        [&](float x, float) { return .5f * (h[int(x)] + h[int(x)+1]); },
        [&](int x, int) { return h[x]; });
    check(layout.bodies.size() == 1 && layout.bodies[0].cells == std::vector<int>({0,1,2}) &&
          layout.bodies[0].water == std::vector<int>({0}), "partial bank or ridge");
}
// Time the full, uncached CPU rebuild separately from ordinary draws.
// No frame-time assertion: the debug build and host load affect this number.
void checkCoverRebuild() {
    constexpr int side = 1024;
    game::MapGrid map;
    map.init(side, side);
    for (size_t i = 0; i < map.flags.size(); ++i)
        map.flags[i] = i % side < side/2 ? game::kCellGround : game::kCellWater;
    game::TerrainLook look;
    game::applyTerrainLook(look, Json::parse(R"({"cover":{"field":"snow","level":"physis",
        "ice":{"field":"ice","level":"physis"}}})"));
    game::applyTerrainLook(look, Json::parse(R"({"cover":{"level":"amount"}})"));
    check(!look.cover.physis && look.cover.icePhysis, "amount overrides inherited PHYSIS independently");
    game::applyTerrainLook(look, Json::parse(R"({"cover":{"ice":{"level":"amount"}}})"));
    check(!look.cover.icePhysis, "ice amount override");
    game::applyTerrainLook(look, Json::parse(R"({"water":{"mode":"bodies","renderer":"nereid"}})"));
    game::applyTerrainLook(look, Json::parse(R"({"water":{"floodMax":1}})"));
    check(look.water == game::TerrainLook::Water::Bodies &&
          look.waterRenderer == game::TerrainLook::WaterRenderer::Nereid && look.waterLevelMax == 1,
          "rise limit overrides only the limit");
    std::vector<game::GridFieldDef> defs(2);
    defs[0].id = "snow";
    defs[1].id = "ice";
    defs[0].max = defs[1].max = 100;
    std::vector<int32_t> values(side * side, 50);
    const std::vector<game::FieldSceneLayer> layers = {
        {0, side, side, 1, 1, values.data(), 1}, {1, side, side, 1, 1, values.data(), 1}};
    const auto start = std::chrono::steady_clock::now();
    const auto bytes = game::composeSeasonCover(look.cover, map, defs, layers);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    check(bytes.size() == values.size() && bytes.front() == 64 && bytes.back() == 192, "large cover");
    std::cout << "CPU rebuild 1024x1024 amount bytes=" << bytes.size()
              << " us=" << std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count() << '\n';
}
using SeasonPixels = std::vector<uint8_t>;
int changes(const SeasonPixels& a, const SeasonPixels& b, int start, int width = W/4) {
    int count = 0;
    for (int y = H/4; y < 3*H/4; ++y) {
        for (int x = start; x < start + width; ++x) {
            const size_t k = size_t(y*W + x)*4;
            int delta = 0;
            for (int c = 0; c < 3; ++c) delta += std::abs(int(a[k+c]) - b[k+c]);
            count += delta > 32;
        }
    }
    return count;
}
}

int aiverseMain(int, char**) {
    const auto folder = std::getenv("AIVERSE_SEASON_CAPTURE");
    if (!folder) return 77;
    std::filesystem::create_directories(folder);
    Renderer3D renderer;
    CameraRenderTargetPool targets;
    game::TerrainRenderer terrain;
    game::MapGrid grid;
    grid.init(N, N);
    // Elevated basin with a low shelf and higher rolling ground. A fixed
    // ice.top would hide a missing water level in staged map publication.
    const auto distance = [](float x, float z) {
        return N/2 - x + 2.5f * std::sin(z * .26f) + std::sin(z * .51f);
    };
    grid.corner.resize((N+1)*(N+1));
    for (int z = 0; z <= N; ++z) {
        for (int x = 0; x <= N; ++x) {
            const float d = distance(x, z);
            const float hill = std::max(0.f, d - 6.f) *
                (.24f + .12f * std::cos(.4f*z) + .08f * std::sin(.6f*x + .17f*z));
            const float h = 3.f + std::clamp(d, -4.f, 0.f) * .45f + std::max(0.f,d) * .11f + hill;
            grid.corner[grid.cornerIndex(x,z)] = int16_t(std::lround(16*h));
            if (x < N && z < N)
                grid.flags[grid.index(x,z)] = distance(x+.5f,z+.5f) > 0 ? game::kCellGround : game::kCellWater;
        }
    }
    const auto originalFlags = grid.flags;
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(Json::parse(R"({"types":{"marker":{}},"fields":{"snow":{"default":50,"max":100},
        "ice":{"default":50,"max":100}}})"), Json::parse(R"({"size":[64,64],"players":[{},{}]})"));
    physis::Settings climate;
    climate.width = climate.height = 1;
    climate.cellSizeMeters = N;
    physis::initialize(sim.world(), climate);
    sim.world().setResource<physis::SurfaceAuthority>(physis::SurfaceAuthority{true});
    game::GameScene scene;
    game::Rules rules;
    struct Phase { const char* name; int snow, ice, rise; bool prepare = false; };
    constexpr Phase phases[] = {
        {"bare",0,0,0}, {"snow",1,0,0}, {"frozen",1,1,0}, {"thaw",0,0,0},
        {"flood",0,0,1}, {"capped",0,0,3}, {"receded",0,0,0},
        {"prepared-frozen",1,1,0,true}, {"published-frozen",1,1,0},
        {"prepared-flood",0,0,1,true}, {"raised-ice",1,1,1},
    };
    constexpr int count = int(std::size(phases));
    std::array<SeasonPixels, count> frames;
    Json replay = Json::object();
    const auto exportReplay = std::getenv("AIVERSE_SEASON_WEB");
    gfx::Device* device = nullptr;
    int submitted = 0, captured = 0, ticks = 0;
    bool failed = false, done = false;
    platform::AppConfig app;
    app.title = "Seasonal terrain";
    app.width = W;
    app.height = H;
    platform::AppCallbacks callbacks;
    callbacks.init = [&](gfx::Device& gpu) {
        device = &gpu;
        try {
            checkFloodEdge();
            checkCoverRebuild();
            check(renderer.init(gpu) && targets.init(gpu), "renderer init");
            renderer.setShadowQuality(ShadowQuality::Off);
            renderer.lighting.fogDensity = 0;
            check(targets.acquire(1, W, H), "render target");
            terrain.init(gpu, rules, [](const std::string& path, std::string& text) {
                if (path != "game.json") return false;
                text = R"({"terrain":{"water":{"mode":"bodies","floodMax":1,"color":[0.11,0.42,0.63,1]},
                    "cover":{"field":"snow","level":"physis",
                    "ice":{"field":"ice","level":"physis"}}}})";
                return true;
            }, "");
            check(terrain.build(gpu, grid, false), "terrain build");
        } catch (const std::exception& e) { std::cerr << e.what() << '\n'; failed = true; }
    };
    callbacks.frame = [&](gfx::Device& gpu, double) {
        try {
            if (failed || done) { platform::requestQuit(); return; }
            check(++ticks < 240, "readback timeout");
            if (captured < submitted) return;
            if (captured == count) {
                for (int i = 0; i < count; ++i) {
                    check(frames[i].size() == W*H*4, "capture size");
                    auto path = std::filesystem::path(folder) / (std::string(phases[i].name) + ".png");
                    check(cameraWritePngRgba8(path.string(), W, H, frames[i]), "write PNG");
                }
                for (int i = 1; i <= 2; ++i) {
                    int land = changes(frames[i-1], frames[i], W/8);
                    int lake = changes(frames[i-1], frames[i], 5*W/8);
                    std::cout << phases[i].name << " changes land=" << land << " lake=" << lake << '\n';
                    if (i == 1) check(land > W*H/12 && lake < 100, "snow region");
                    else check(lake > W*H/12 && land < 100, "ice region");
                }
                check(frames[0] == frames[3], "thaw should restore the baseline");
                int shore = changes(frames[3], frames[4], 3*W/8);
                int ridge = changes(frames[3], frames[4], W/8, W/8);
                std::cout << "flood changes shore=" << shore << " ridge=" << ridge << '\n';
                check(shore > W*H/32 && ridge < 100, "flood limited to low bank");
                check(frames[4] == frames[5], "rise limited by floodMax");
                check(frames[0] == frames[6], "water should recede to baseline");
                check(frames[7] == frames[2], "prepared freeze differs");
                check(frames[8] == frames[2], "published freeze differs");
                check(frames[9] == frames[4], "prepared flood differs");
                check(changes(frames[9], frames[10], 5*W/8) > W*H/12, "ice submerged after rise");
                check(grid.flags == originalFlags, "baked navigation changed");
                if (exportReplay) {
                    std::ofstream file(exportReplay);
                    file << replay.dump(-1);
                    file.close();
                    check(file.good(), "write browser fixture");
                }
                done = true;
                std::puts("PASS season cover");
                platform::requestQuit();
                return;
            }
            int i = submitted++;
            const auto& phase = phases[i];
            physis::writeSnowIce(sim.world(), Real::fromInt(phase.snow), Real::fromInt(phase.ice));
            lib::nereid::setMapWaterRise(sim.world(), Real::fromInt(phase.rise));
            sim.step();
            const auto checksum = sim.checksum();
            game::sceneFromSim(sim, scene, 1.f, 0);
            check(scene.fieldDefs && scene.fields.size() == 2, "season fields");
            check(scene.waterRise == phase.rise, "NEREID scene level");
            terrain.setSeasonCover(grid, scene.fieldDefs, scene.fields, scene.seasonSurface);
            terrain.setWaterLift(scene.waterRise);
            // Optional browser replay. Export actual cell bytes, water quads
            // and scene levels so the browser does not implement a second solver.
            if (exportReplay) {
                if (!i) {
                    const auto layout = terrain.legacyWaterLayout(grid, false);
                    check(layout.bodies.size() == 1, "one lake required");
                    const auto integers = [](const auto& items) {
                        Json result = Json::array();
                        for (auto v : items) result.push(Json::number(int64_t(v)));
                        return result;
                    };
                    replay.set("width", Json::number(int64_t(N)));
                    replay.set("corners", integers(grid.corner));
                    replay.set("cover", integers(terrain.seasonCover()));
                    replay.set("water", integers(layout.bodies.front().cells));
                    replay.set("level", Json::number(layout.bodies.front().level, 6));
                    replay.set("phases", Json::array());
                }
                Json sample = Json::object();
                sample.set("name", Json::string(phase.name));
                sample.set("snow", Json::number(scene.seasonSurface.meanSnow(), 6));
                sample.set("ice", Json::number(scene.seasonSurface.meanIce(), 6));
                sample.set("rise", Json::number(terrain.waterLift(), 6));
                replay.member("phases").push(sample);
            }
            check(terrain.waterLift() == std::min(phase.rise, 1), "terrain rise");
            check(sim.checksum() == checksum, "presentation changed simulation");
            Camera camera;
            camera.ortho = true;
            camera.orthoHalfHeightOverride = 14.f;
            camera.target = {N/2, 3, N/2};
            camera.distance = 48;
            camera.pitch = .95f;
            camera.yaw = 0;
            renderer.beginScene(camera, W, H);
            std::shared_ptr<game::TerrainRenderer::PreparedMap> candidate;
            if (phase.prepare) {
                candidate = terrain.prepareMap(gpu, grid, false);
                terrain.prepareMapVisible(candidate, renderer, grid, nullptr);
                terrain.drawMapCandidate(candidate, renderer, grid, nullptr);
            } else {
                terrain.draw(renderer, grid, nullptr, false);
            }
            auto* target = targets.find(1);
            gfx::PassDesc pass;
            pass.colorTarget = target->color;
            pass.depthTarget = target->depth;
            renderer.render(pass);
            gpu.endPass();
            if (candidate) check(terrain.commitMap(std::move(candidate)), "publish terrain");
            check(gpu.captureTexture(target->color, [&, i](int w, int h, SeasonPixels pixels) {
                if (w != W || h != H) failed = true;
                frames[i] = std::move(pixels);
                ++captured;
            }), "capture submission");
        } catch (const std::exception& e) {
            std::cerr << "FAIL " << e.what() << '\n';
            failed = true;
            platform::requestQuit();
        }
    };
    callbacks.shutdown = [&] {
        if (device && device->waitForResourceIdle()) {
            terrain.shutdownAfterGpuIdle(*device);
            targets.shutdownAfterGpuIdle();
            renderer.shutdown();
        } else failed = true;
        if (failed || !done) { std::fflush(nullptr); std::exit(1); }
    };
    platform::run(app, callbacks);
    return failed || !done;
}
