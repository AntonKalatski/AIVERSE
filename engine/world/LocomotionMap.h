// Static, fixed-point map queries shared by movement and prediction. This
// immutable ECS snapshot contains authored contacts only, never actor state.
#pragma once
#include "engine/world/NereidContactManifest.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include "engine/mechanics/LocomotionModes.h"
#include "engine/world/SpatialWorld.h"
#include <memory>
#include <set>

namespace aiverse::world {
class LocomotionMap {
    struct Surface {
        uint64_t id{};
        lib::nereid::WaterBodyComponent body{};
        lib::nereid::WaterGeometryComponent geometry{};
        lib::nereid::WaterCurrentFieldComponent currentField{};
        lib::nereid::WaterVortexFieldComponent vortices{};
        bool useGeometry{}, useCurrentField{}, useVortices{};
    };
    World water_;
    std::set<uint32_t> ledges_;
public:
    static std::shared_ptr<const LocomotionMap> read(const Json& map, const SpatialWorld& collision) {
        using namespace lib::nereid;
        auto contacts = std::make_shared<LocomotionMap>();
        for (const auto& box : map["colliders"].items()) {
            if (!box.has("ledge")) continue;
            if (box["ledge"].type() != Json::Type::Bool) throw JsonError("collider.ledge: expected boolean");
            if (!box.getBool("ledge")) continue;
            const auto id = uint32_t(worldInteger(box, "id", 0, 1, UINT32_MAX));
            if (box.has("yaw") || !collision.colliders().contains(id))
                throw JsonError("collider.ledge: expected an axis-aligned static box");
            contacts->ledges_.insert(id);
        }
        const auto config = nereidEntityManifest(map);
        if (!config.size() && contacts->ledges_.empty()) return {};
        const auto& surfaces = config["surfaces"];
        if (config.size() && (!surfaces.isArray() || surfaces.size() > 64))
            throw JsonError("nereidWater.surfaces: expected at most 64");
        std::set<uint64_t> ids;
        for (const auto& entry : surfaces.items()) {
            Surface surface;
            WaterRiverGradeComponent grade;
            bool useGrade = false;
            nereid_manifest_detail::readContact(entry, surface, grade, useGrade);
            if (surface.id && !ids.insert(surface.id).second) throw JsonError("nereidWater: duplicate surface id");
            auto& ecs = contacts->water_;
            const auto body = ecs.create();
            ecs.add<WaterBodyComponent>(body, surface.body);
            if (surface.useGeometry) ecs.add<WaterGeometryComponent>(body, std::move(surface.geometry));
            if (surface.useCurrentField) ecs.add<WaterCurrentFieldComponent>(body, std::move(surface.currentField));
            if (surface.useVortices) ecs.add<WaterVortexFieldComponent>(body, std::move(surface.vortices));
            if (useGrade) ecs.add<WaterRiverGradeComponent>(body, grade);
        }
        return contacts;
    }

    void sample(lib::mechanics::LocomotionEnvironment& env, const SpatialWorld& collision,
                const lib::mechanics::LocomotionModeConfig& config, Vec3 feet, Real radius) const {
        const auto water = lib::nereid::sampleWater(water_, feet);
        if (water.submerged) env.waterDepth = fxMin(water.depth, 10000_fx);
        if (env.grounded || ledges_.empty()) return;

        // Test the nearest face in each direction at hand height. A closer
        // unmarked wall occludes the ledge. Order ties by stable collider ID.
        const Real reach = radius + Real::fromRatio(1, 10);
        const Vec3 origin = feet + Vec3{{},config.ledgeMinHeight,{}};
        Hit best;
        for (Vec3 dir : {Vec3{1_fx,{},{}}, Vec3{-1_fx,{},{}}, Vec3{{},{},1_fx}, Vec3{{},{},-1_fx}}) {
            const Hit hit = collision.cast(origin, dir * reach);
            if (!hit.hit || !ledges_.contains(hit.id) || hit.normal.dot(dir) != -1_fx) continue;
            const auto it = collision.colliders().find(hit.id);
            if (it == collision.colliders().end()) continue;
            const Real rise = it->second.bounds.max.y - feet.y;
            if (rise < config.ledgeMinHeight || rise > config.ledgeMaxHeight) continue;
            if (best.hit && (hit.fraction > best.fraction ||
                (hit.fraction == best.fraction && hit.id >= best.id))) continue;
            best = hit;
            env.ledge = true;
            env.ledgeNormal = hit.normal;
            env.ledgeHeight = rise;
        }
    }
};
} // namespace aiverse::world
