#pragma once
#include "NereidSphereWater.h"

namespace aiverse::lib::nereid {

// Explicit opt-in for kinematic debris. A rigid-body host integrates drag instead.
struct WaterDrifterComponent { bool enabled = true; };
inline void io(Archive& a, WaterDrifterComponent& d) { a(d.enabled); }

// Follow the sampled tangent while preserving radial position. The host supplies
// the shoreline and adjacency policy. No movement for an invalid or dry probe.
template<class Accept>
Vec3 advectSphereCurrent(Vec3 pos, Vec3 center, const SphereWaterSample& water,
                         Real dt, Accept&& accept) {
    if (!water.found || dt <= Real{} || water.flow == Vec3{}) return pos;
    const Vec3 local = pos - center;
    Real r = local.length();
    if (!kDeterministicSimulation && r > water.surfaceRadius &&
        r - water.surfaceRadius <= water.surfaceRadius * realFromDouble(1e-12))
        r = water.surfaceRadius;   // float mode: a point reprojected onto the waterline may round just outside it
    if (r <= Real{} || r < water.floorRadius || r > water.surfaceRadius ||
        water.floorRadius >= water.surfaceRadius) return pos;
    const Vec3 delta = water.flow * dt;
    if (delta == Vec3{}) return pos;
    const Vec3 moved = local + delta;
    const Real length = moved.length();
    if (length <= Real{}) return pos;
    // Multiply before dividing to avoid quantizing the scale to a whole Q16 step.
    Vec3 projected = (moved * r) / length;
    // Fixed division truncates toward zero. Remove the residual on the dominant
    // axis so an actor at the waterline cannot sink or leave the sea over time.
    Real* axis = fxAbs(projected.x) >= fxAbs(projected.y) ? &projected.x : &projected.y;
    if (fxAbs(projected.z) > fxAbs(*axis)) axis = &projected.z;
    const int sign = *axis < Real{} ? -1 : 1;
    for (int i = 0; kDeterministicSimulation && i < 6; ++i) {  // float mode: no Q16 residual to remove
        const auto actual = projected.length();
        if (actual == r) break;
        *axis = fromQ16(q16(*axis) + (actual < r ? sign : -sign));
    }
    const Vec3 next = center + projected;
    return accept(next) ? next : pos;
}
} // namespace aiverse::lib::nereid
