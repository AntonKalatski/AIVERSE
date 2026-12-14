#include "engine/buildings/BridgeWorldIntegration.h"
#include "engine/roads/RoadBridgeAdapter.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::roads;
using namespace aiverse::lib::systems;
using namespace aiverse::lib::nereid;
using namespace aiverse::building;

namespace {
#define CHECK(cond, msg) do { if (!(cond)) { std::fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); return 1; } } while (0)
}

int main() {
    // 1. RoadEdge::bridge JSON parse + round-trip serialization + drawbridge roadDecks passability!
    {
        const auto types = loadRoadTypes(Json{});
        Json netJson = Json::parse(R"({
            "nodes": [
                {"id": 1, "x": 0, "z": 0, "y": 0},
                {"id": 2, "x": 20, "z": 0, "y": 8},
                {"id": 3, "x": 40, "z": 0, "y": 0}
            ],
            "edges": [
                {
                    "id": 10, "a": 1, "b": 2, "type": "rural_bridge",
                    "y1": 8, "y2": 8,
                    "bridge": {"scheme": "movable-bascule", "material": "steel", "spans": 3, "open": 0.0, "waterLevel": 2.4}
                },
                {
                    "id": 11, "a": 2, "b": 3, "type": "rural_bridge",
                    "y1": 8, "y2": 8,
                    "bridge": {"scheme": "cable-stayed", "material": "steel", "spans": 3}
                }
            ]
        })");
        RoadNetwork net = parseRoadNetwork(netJson, types);
        CHECK(net.edges.size() == 2, "expected 2 road edges");
        CHECK(net.edges[0].bridge.scheme == "movable-bascule", "bridge scheme parsed");
        CHECK(net.edges[0].bridge.movable(), "movable-bascule is movable");
        CHECK(net.edges[0].bridge.passable(), "closed drawbridge must be passable");

        // Round-trip serialization preserves bridge metadata.
        const RoadNetwork round = parseRoadNetwork(roadNetworkToJson(net), types);
        CHECK(round.edges[0].bridge.scheme == "movable-bascule", "roundtrip scheme");
        CHECK(round.edges[0].bridge.spans == 3, "roundtrip spans");
        CHECK(round.edges[1].bridge.scheme == "cable-stayed", "roundtrip second bridge");

        const auto geom = buildRoadGeometry(net, types);
        const Json closedDecks = roadDecks(net, types, geom);
        CHECK(closedDecks.size() == 2, "both bridges should emit drivable decks when drawbridge is closed");
        CHECK(closedDecks[0].getStr("bridgeScheme") == "movable-bascule", "deck carries bridgeScheme metadata");

        // Open the bascule drawbridge -> vehicles MUST NOT receive a drivable deck across edge 10!
        const bool passNow = setRoadDrawbridgeOpen(net, 10, Real::fromRatio(65, 100));
        CHECK(!passNow, "open drawbridge must report impassable");
        const Json openDecks = roadDecks(net, types, geom);
        CHECK(openDecks.size() == 1, "only the fixed cable-stayed bridge remains drivable while drawbridge is open");
        CHECK(openDecks[0].getStr("bridgeScheme") == "cable-stayed", "remaining deck is the fixed bridge");

        // Close drawbridge again -> passable restored!
        CHECK(setRoadDrawbridgeOpen(net, 10, Real{}), "re-closed drawbridge must become passable");
        CHECK(roadDecks(net, types, geom).size() == 2, "drivable deck restored when drawbridge closes");
    }

    // 2. Spline RoadBridgeAdapter geometry emission along a curved bridge span!
    {
        const auto types = loadRoadTypes(Json{});
        Json netJson = Json::parse(R"({
            "nodes": [
                {"id": 1, "x": 0, "z": 0, "y": 9},
                {"id": 2, "x": 18, "z": 6, "y": 9}
            ],
            "edges": [
                {
                    "id": 20, "a": 1, "b": 2, "type": "rural_bridge",
                    "c1": [6, 0, 9], "c2": [12, 6, 9],
                    "bridge": {"scheme": "cable-stayed", "material": "steel", "spans": 3, "waterLevel": 2.5}
                }
            ]
        })");
        const RoadNetwork net = parseRoadNetwork(netJson, types);
        const auto geom = buildRoadGeometry(net, types);
        CHECK(!geom.edges[0].spans.empty(), "elevated curved edge must produce a bridge span");
        const auto& sp = geom.edges[0].spans[0];
        size_t triCount = 0;
        float maxY = -1e9f, minY = 1e9f;
        const float cm = 4.0f;
        const auto br = emitRoadBridgeSpanGeometry(
            net.edges[0], float(sp.s0.toDouble()), float(sp.s1.toDouble()), cm,
            1.5f, 1.5f, 11.0f, 9.0f,
            [&](float s) {
                const RoadSample r = roadSampleAt(geom.edges[0], fromQ16(int64_t(std::llround(double(s) * 65536.0))));
                render::float3 t = render::normalize(render::float3{float(r.t.x.toDouble()), 0.f, float(r.t.y.toDouble())});
                render::float3 n{-t.z, 0.f, t.x};
                const float yW = float(r.y.toDouble()) / cm;
                return RoadBridgeSamplePt{{float(r.p.x.toDouble()), yW, float(r.p.y.toDouble())}, t, n, yW};
            },
            [&](int /*mat*/, render::float3 pa, render::float3 pb, render::float3 pc,
                render::float2, render::float2, render::float2, render::float3) {
                ++triCount;
                for (const auto& p : {pa, pb, pc}) {
                    maxY = std::max(maxY, p.y);
                    minY = std::min(minY, p.y);
                }
            });
        CHECK(bool(br), "RoadBridgeAdapter must generate a valid cable-stayed bridge");
        CHECK(triCount > 1500, "cable-stayed bridge on spline road must emit rich ARCHON geometry");
        // Deck is at y = 9/4 = 2.25 world units; cable-stayed pylons must tower well above deck!
        CHECK(maxY > 4.5f, "cable-stayed pylons must rise high above the road deck");
        CHECK(minY < 0.0f, "bridge pier footings must plunge below riverbed");
    }

    // 3. Live NEREID river integration: pier flow deflection + floating pontoon buoyancy + TerraWeave placement!
    {
        World world;
        const Entity river = world.create();
        WaterBodyComponent wb;
        wb.kind = WaterKind::River;
        wb.footprint = WaterFootprint::Box;
        wb.center = {30_fx, 0_fx, 5_fx};
        wb.halfExtents = {60_fx, 40_fx};
        wb.bottomY = -2_fx;
        wb.surfaceY = 1_fx; // 3m deep river!
        wb.flow = {0_fx, 0_fx, 4_fx}; // 4 m/s current flowing along +Z!
        world.add<WaterBodyComponent>(river, wb);

        // Simulated TerraWeave river valley cross-section.
        auto terrainAt = [](float x, float /*z*/) -> float {
            const float u = (x - 30.f) / 24.f;
            return (u * u < 1.f) ? (-2.0f + 7.0f * u * u) : 5.0f;
        };

        // 3a. Auto-solve a steel through-truss river bridge from NEREID + TerraWeave!
        const auto placement = buildBridgeSpecFromWaterAndTerrain(
            world, {0_fx, 5_fx, 0_fx}, {60_fx, 5_fx, 0_fx},
            BridgeScheme::TrussThrough, BridgeMaterialSystem::Steel, 10.f, 4.5f, terrainAt);
        CHECK(placement.overWater, "bridge placement must detect live NEREID river");
        CHECK(placement.waterBody == river, "bridge placement must bind to the NEREID river entity");
        CHECK(placement.spec.waterLevel > 2.5f, "waterLevel above riverbed must be ~3m");

        auto trussBridge = generateBridge(defaultRoadBridgeStyle(), placement.spec);
        CHECK(bool(trussBridge) && !trussBridge.piers.empty(), "truss bridge must have river pier(s)");

        const auto& p0 = trussBridge.piers[0];
        const Vec3 probeNearPier{
            placement.worldOrigin.x + Real::fromRatio(int64_t(std::llround((p0.x + 0.5f) * 1000.0)), 1000),
            0_fx,
            placement.worldOrigin.z + Real::fromRatio(int64_t(std::llround(p0.z * 1000.0)), 1000)
        };
        const WaterSample before = sampleWater(world, probeNearPier);
        CHECK(before.found && before.flow.x == 0_fx && before.flow.z == 4_fx, "unobstructed river flows straight +Z");

        auto binding = attachBridgeToNereid(world, river, trussBridge, placement.worldOrigin, 777ull);
        CHECK(!binding.pierObstacleEntities.empty(), "pier in water must spawn WaterFlowObstructionComponent");

        const WaterSample after = sampleWater(world, probeNearPier);
        CHECK(after.found, "water still found near pier");
        CHECK(after.flow.z < before.flow.z, "river pier must slow forward current");
        CHECK(after.flow.x != 0_fx, "cutwater pier must deflect current sideways");

        detachBridgeFromNereid(world, binding);
        const WaterSample restored = sampleWater(world, probeNearPier);
        CHECK(restored.flow.x == 0_fx && restored.flow.z == 4_fx, "detaching bridge restores unobstructed river flow");

        // 3b. Floating pontoon bridge over the SAME NEREID river -> genuine upward buoyancy!
        BridgeSpec pSpec = placement.spec;
        pSpec.scheme = BridgeScheme::Pontoon;
        pSpec.material = BridgeMaterialSystem::Timber;
        auto pontoonBridge = generateBridge(defaultRoadBridgeStyle(), pSpec);
        CHECK(bool(pontoonBridge) && pontoonBridge.pontoons.size() >= 4, "pontoon bridge must emit floating pontoons");

        auto pBind = attachBridgeToNereid(world, river, pontoonBridge, placement.worldOrigin, 888ull);
        CHECK(pBind.pontoonEntities.size() == pontoonBridge.pontoons.size(), "one NEREID buoyancy entity per pontoon");

        const Entity firstPontoon = pBind.pontoonEntities[0];
        const auto* probe = world.tryGetConst<WaterProbeComponent>(firstPontoon);
        const auto* buoy = world.tryGetConst<WaterBuoyancyComponent>(firstPontoon);
        CHECK(probe && buoy && validBuoyancy(*buoy), "pontoon carries valid NEREID WaterBuoyancyComponent");
        const WaterSample ws = sampleWater(world, probe->position);
        CHECK(ws.found && ws.submerged, "pontoon hull probe must sit submerged in NEREID river");
        const WaterForceComponent force = computeWaterForces(ws, *buoy, Vec3{});
        CHECK(force.immersedFraction > 0_fx && force.acceleration.y > 0_fx,
              "NEREID computeWaterForces must produce positive upward buoyancy on bridge pontoon");
        CHECK(force.acceleration.z > 0_fx,
              "NEREID computeWaterForces must apply downstream river current drag to pontoon");
        detachBridgeFromNereid(world, pBind);
    }

    std::printf("bridge_world_integration_tests: ALL PASSED\n");
    return 0;
}
