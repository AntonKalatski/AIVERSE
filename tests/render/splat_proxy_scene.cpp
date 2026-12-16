#include "engine/render/splat/SplatProxyScene.h"
#include "engine/render/splat/SplatComponents.h"
#include "engine/nav/StaticMeshScene.h"
#ifdef SPLAT_TEST_PHYSICS
#include "engine/physics/Scene.h"
#endif
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (false)

int main() {
    using namespace aiverse;
    using namespace render::splat;
    // Two walkable shelves with a gap wider than one navigation column.
    SplatCloud cloud;
    cloud.resize(10 * 10, 0);
    for (size_t i = 0; i < cloud.count; ++i) {
        cloud.position[i * 3] = float(i % 10) + 0.5f + (i % 10 >= 5 ? 2 : 0);
        cloud.position[i * 3 + 2] = float(i / 10) + 0.5f;
        cloud.scale[i * 3] = cloud.scale[i * 3 + 1] = cloud.scale[i * 3 + 2] = 0.25f;
        cloud.rotation[i * 4 + 3] = 1;
        cloud.opacity[i] = 1;
    }
    SplatProxyParams params;
    params.cellSize = 1;
    params.minSplats = 1;
    SplatProxyGrid grid;
    CHECK(buildSplatProxy(cloud, params, grid));
    const auto mesh = splatProxyMesh(grid);
    const auto doc = Json::parse(splatProxyScene(mesh).dump(-1));
    const auto triangles = nav::staticMeshSceneTriangles(doc);
    CHECK(triangles.size() == mesh.indices.size() / 3);
    nav::GenConfig cfg;
    cfg.width = 24;
    cfg.depth = 20;
    cfg.originY = Real::fromInt(-1);
    nav::NavMeshBuilder builder;
    CHECK(builder.build(cfg, triangles, {}));
    const auto point = [](int x, int z) { return Vec3{Real::fromInt(x), Real::fromRatio(1, 4), Real::fromInt(z)}; };
    nav::Query query;
    query.yTolerance = Real::fromInt(1);
    std::vector<Vec3> path;
    CHECK(builder.mesh().findPath(point(2, 2), point(3, 8), query, path));
    CHECK(builder.mesh().findPath(point(9, 2), point(10, 8), query, path));
    CHECK(!builder.mesh().findPath(point(2, 2), point(9, 2), query, path));
    // Client faces east (-90 degrees). A +90-degree local yaw cancels it, so each
    // shelf doubles in size with a 1 m vertical offset and a translated entity origin.
    SplatScene scan;
    scan.offsetMm[1] = 1000;
    scan.rotationMilliDeg[0] = 90000;
    scan.scalePermille = 2000;
    const auto model = splatSceneWorld(scan, {2, 0, 3}, {1, 0, 0});
    const auto placed = Json::parse(splatProxyScene(mesh, "scan-7", model).dump(-1));
    const auto world = nav::staticMeshSceneTriangles(placed);
    CHECK(world.size() == triangles.size());
    cfg.width = 56;
    cfg.depth = 48;
    CHECK(builder.build(cfg, world, {}));
    const auto onShelf = [](int x, int z) { return Vec3{Real::fromInt(x), Real::fromRatio(3, 2), Real::fromInt(z)}; };
    CHECK(builder.mesh().findPath(onShelf(6, 7), onShelf(8, 19), query, path));
    CHECK(!builder.mesh().findPath(onShelf(6, 7), onShelf(20, 7), query, path));
    try { (void)splatProxyScene(mesh, "far", render::mat4::translate({100001, 0, 0})); CHECK(false); }
    catch (const JsonError&) {}
    for (auto value : {"-1", "999999", "0.5", "null"}) {
        auto bad = doc;
        bad.member("bodies").at(0).member("indices").at(0) = Json::parse(value);
        try { (void)nav::staticMeshSceneTriangles(bad); CHECK(false); } catch (const JsonError&) {}
    }
    try { (void)splatProxyScene({}); CHECK(false); } catch (const JsonError&) {}
#ifdef SPLAT_TEST_PHYSICS
    auto moved = physics::Scene::staticCopy(placed);
    const auto hit = moved->raycast({6.5f, 4, 10.5f}, {0, -6, 0});
    CHECK(hit.body == moved->find("scan-7") && std::abs(hit.point.y - 1.5f) < 0.001f);
    CHECK(moved->raycast({14, 4, 9}, {0, -6, 0}).body == physics::kNoBody);
    std::puts("Placed Box3D and NAV surfaces agree after scale, offset, facing and local rotation");
    auto scene = physics::Scene::staticCopy(doc);
    const auto floor = scene->find("scan");
    CHECK(floor != physics::kNoBody);
    const auto ray = scene->raycast({2.25f, 4, 3.75f}, {0, -6, 0});
    CHECK(ray.body == floor && std::abs(ray.point.y - 0.25f) < 0.001f);
    CHECK(scene->raycast({6, 4, 3}, {0, -6, 0}).body == physics::kNoBody);
    physics::BodyDesc sphere;
    sphere.shape = physics::ShapeKind::Sphere;
    sphere.position = {2.25f, 2, 3.75f};
    sphere.radius = 0.2f;
    const auto ball = scene->create(sphere);
    CHECK(ball != physics::kNoBody);
    bool contacted = false;
    for (int i = 0; i < 120; ++i) {
        scene->step();
        for (const auto& hit : scene->contactBegins())
            contacted |= (hit.a == floor && hit.b == ball) || (hit.b == floor && hit.a == ball);
    }
    CHECK(contacted && std::abs(scene->position(ball).y - 0.45f) < 0.02f);
    std::puts("Box3D static mesh, ray and contact passed");
#endif
    std::puts("Proxy scene export and NAV routes passed");
}
