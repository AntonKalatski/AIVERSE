// Steering for path following (NAV stage 2c, docs/nav.md "Steering"): Detour dtCrowd rules in fixed point.
//  - steerCornerDirection: toward the first corridor corner, bent by the second (calcSmoothSteerDirection);
//  - desired speed slows down inside slowRadius of the end corner (target, not a link takeoff);
//  - separation from neighbours inside separationDist (neighbour lists come from SPATIUM queries);
//  - acceleration limit, then velocity and position integrate over dt.
// steerAgents() is the batch form; GpuNavCorridor.h runs the same per agent on the GPU bit for bit.
// Avoidance (ORCA, Orca.h) can replace the desired velocity before integration.
#pragma once
#include <cstdint>
#include <vector>
#include "engine/core/Fixed.h"

namespace aiverse::nav {

struct SteerParams {
    Fixed maxSpeed = Fixed::fromInt(4), maxAccel = Fixed::fromInt(8), slowRadius = Fixed::fromInt(2);
    Fixed separationDist, separationWeight;   // 0: no separation
};
struct SteerAgent {
    Vec2 pos, vel;
    Vec2 corner[2];
    uint32_t corners = 0;   // valid corners (0..2)
    bool lastIsEnd = false; // corner[corners - 1] is the target (slow down)
    SteerParams p;
};

inline Vec2 steerNormalize(Vec2 v) {
    const Fixed len = v.length();
    return len.raw > 0 ? v / len : Vec2{};
}
inline Vec2 steerCornerDirection(const SteerAgent& a) {
    if (a.corners == 0) return {};
    const Vec2 dir0 = a.corner[0] - a.pos;
    if (a.corners == 1) return steerNormalize(dir0);
    Vec2 dir1 = a.corner[1] - a.pos;
    const Fixed len0 = dir0.length(), len1 = dir1.length();
    if (len1 > Fixed::fromRatio(1, 1000)) dir1 = dir1 / len1;
    return steerNormalize(dir0 - dir1 * (len0 / Fixed::fromInt(2)));
}
inline Vec2 steerDesired(const SteerAgent& a) {
    Fixed speed = a.p.maxSpeed;
    if (a.corners && a.lastIsEnd && a.p.slowRadius.raw > 0) {
        const Fixed dist = (a.corner[a.corners - 1] - a.pos).length();
        if (dist < a.p.slowRadius) speed = a.p.maxSpeed * (dist / a.p.slowRadius);
    }
    return steerCornerDirection(a) * speed;
}
// Detour separation: displacement weighted by 1 - (d / dist)^2, averaged; the result keeps at most the desired speed.
inline Vec2 steerSeparation(const SteerAgent& a, Vec2 desired, const std::vector<SteerAgent>& all, const uint32_t* nb, uint32_t count) {
    if (a.p.separationDist.raw <= 0 || a.p.separationWeight.raw <= 0) return desired;
    Vec2 disp{};
    Fixed w{};
    const Fixed sd2 = a.p.separationDist * a.p.separationDist;
    for (uint32_t k = 0; k < count; ++k) {
        const Vec2 diff = a.pos - all[nb[k]].pos;
        const Fixed d2 = diff.lengthSq();
        if (d2.raw <= 0 || d2 > sd2) continue;
        const Fixed dist = fxSqrt(d2);
        const Fixed r = dist / a.p.separationDist;
        const Fixed weight = a.p.separationWeight * (Fixed::fromInt(1) - r * r);
        disp += diff * (weight / dist);
        w = w + Fixed::fromInt(1);
    }
    if (w.raw == 0) return desired;
    Vec2 v = desired + disp / w;
    const Fixed s2 = v.lengthSq(), ds2 = a.p.maxSpeed * a.p.maxSpeed;
    if (s2 > ds2 && s2.raw > 0) v = v * (ds2 / s2);
    return v;
}
inline void steerIntegrate(SteerAgent& a, Vec2 desired, Fixed dt) {
    Vec2 dv = desired - a.vel;
    const Fixed ds = dv.length(), maxDelta = a.p.maxAccel * dt;
    if (ds > maxDelta && ds.raw > 0) dv = dv * (maxDelta / ds);
    a.vel += dv;
    a.pos += a.vel * dt;
}
// One tick for every agent: neighbours of agent i are nbList[nbFirst[i] .. nbFirst[i + 1]).
// Reads the previous positions of all agents (Jacobi: order-independent), then writes.
inline void steerAgents(std::vector<SteerAgent>& agents, const std::vector<uint32_t>& nbFirst, const std::vector<uint32_t>& nbList, Fixed dt) {
    const std::vector<SteerAgent> prev = agents;
    for (size_t i = 0; i < agents.size(); ++i) {
        const Vec2 desired = steerSeparation(prev[i], steerDesired(prev[i]), prev, nbList.data() + nbFirst[i], nbFirst[i + 1] - nbFirst[i]);
        steerIntegrate(agents[i], desired, dt);
    }
}

} // namespace aiverse::nav
