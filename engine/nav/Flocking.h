// Flocking (NAV stage 2d): boids-style local avoidance for groups moving in open 2D or 3D space - separation,
// alignment, cohesion, goal seek and an owner obstacle push, bounded by a maximum acceleration. No collision response:
// the owner integrates the returned acceleration. Moved from the bots library (VolumeNav.h flockSteer), bit-identical;
// the bots names stay available there. Fixed point; neighbours are summed with exact integer adds, so their order
// does not change the result. GPU twin: GpuNavGroups.h (kernel Flock, one thread per agent).
#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"

namespace aiverse::nav {

struct FlockConfig {
    Real neighbourRadius = Real::fromInt(8), separationRadius = Real::fromInt(3), separation = Real::fromInt(3), alignment = Real::fromInt(1),
          cohesion = Real::fromRatio(1, 2), seek = Real::fromInt(2), obstacle = Real::fromInt(6), maxAccel = Real::fromInt(20);
};
struct FlockAgent { int64_t id = 0; Vec3 position{}, velocity{}; };

// obstaclePush(position) -> Vec3: owner repulsion from nearby geometry (zero when clear).
template <class ObstaclePush>
Vec3 flockSteer(const FlockConfig& c, const FlockAgent& self, std::span<const FlockAgent> others, Vec3 goal, ObstaclePush&& push) {
    Vec3 sep{}, ali{}, coh{};
    int64_t n = 0;
    for (const auto& o : others) {
        if (o.id == self.id) continue;
        auto d = self.position - o.position;
        auto dist = d.length();
        if (dist > c.neighbourRadius) continue;
        ++n; ali += o.velocity; coh += o.position;
        if (dist < c.separationRadius) {
            auto k = dist > Real{} ? (c.separationRadius - dist) / c.separationRadius : Real::fromInt(1);
            sep += (dist > Real{} ? d / dist : Vec3{Real::fromRatio(o.id < self.id ? 1 : -1, 1), {}, {}}) * k;
        }
    }
    Vec3 acc = sep * c.separation + fxNormalize(goal - self.position) * c.seek + Vec3(push(self.position)) * c.obstacle;
    if (n) {
        ali = ali / Real::fromInt(n); coh = coh / Real::fromInt(n);
        acc += (ali - self.velocity) * c.alignment * Real::fromRatio(1, 4) + fxNormalize(coh - self.position) * c.cohesion;
    }
    auto len = acc.length();
    if (len > c.maxAccel) acc = acc * (c.maxAccel / len);
    return acc;
}

// Whole flock at once (every agent sees every other one): goals[i], pushes[i] per agent (pushes may be empty: no
// obstacle push). The reference of the GPU twin.
inline std::vector<Vec3> flockSteerAll(const FlockConfig& c, std::span<const FlockAgent> agents, std::span<const Vec3> goals, std::span<const Vec3> pushes) {
    std::vector<Vec3> out;
    out.reserve(agents.size());
    for (size_t i = 0; i < agents.size(); ++i) {
        const Vec3 p = pushes.empty() ? Vec3{} : pushes[i];
        out.push_back(flockSteer(c, agents[i], agents, goals[i], [&](Vec3) { return p; }));
    }
    return out;
}

} // namespace aiverse::nav
