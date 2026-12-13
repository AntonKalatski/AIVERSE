// SHATTER D4: the deterministic debris integrator, CPU reference of the GPU twin in
// engine/destruction/GpuDestructionDebris.h.
//
// A debris body is an island of chunks that lost support. In the deterministic numeric mode SHATTER moves gameplay
// debris itself with this integrator (Box3D is float only); in the float mode a physics bridge can own the motion
// instead (engine/physics/DestructionDebris.h). Every step is pure 32-bit integer arithmetic, so the GPU result is
// bit-identical to this reference in either numeric mode (catalog check BitExact).
//
// Units. Position: Q8 (1/256 m) in pos plus a sub-step fraction 0..255 in 1/65536 m in sub; velocity: 1/65536 m
// per tick; gravity: 1/65536 m per tick^2; half extents: Q8. One tick:
//   age >= lifetime -> expired (bit 1), nothing else changes; otherwise age + 1, and unless resting (bit 0):
//   vel.y -= gravity; vel clamped to +-2^22 per axis; t = sub + vel; sub = t & 255; pos += (t - sub) / 256;
//   ground contact (pos.y - half.y < groundY): pos.y = groundY + half.y, sub.y = 0, vel.y = -vel.y * bounce / 256,
//   vel.x/z *= friction / 256 (integer division truncates toward zero); then |vx| + |vy| + |vz| < restSpeed rests the
//   body (vel = sub = 0). A body that leaves +-2^30 expires.
// Bodies do not collide with each other or with standing chunks in this mode: they fall to the ground plane of the
// world (DebrisSettings::groundY) and rest there as rubble. Contacts between bodies belong to the float mode.
#pragma once
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace aiverse::destruction {

inline constexpr std::int32_t kMaxDebrisSpeed = 1 << 22;   // 64 m per tick
inline constexpr std::int32_t kMaxDebrisGround = 1 << 29;  // |groundY| in Q8
inline constexpr std::int32_t kMaxDebrisHalf = 1 << 24;    // half extent in Q8 (65 km)
inline constexpr std::uint32_t kMaxDebrisBodies = 4096;
inline constexpr std::int32_t kDebrisResting = 1, kDebrisExpired = 2;

struct alignas(16) DebrisState {
    std::array<std::int32_t, 4> pos{};   // x, y, z (Q8), flags in w (resting 1, expired 2)
    std::array<std::int32_t, 4> sub{};   // x, y, z (0..255, 1/65536 m), age in ticks in w
    std::array<std::int32_t, 4> vel{};   // x, y, z (1/65536 m per tick), w unused (0)
    std::array<std::int32_t, 4> half{};  // x, y, z half extents (Q8), w unused (0)
};
static_assert(sizeof(DebrisState) == 64);

struct alignas(16) DebrisParams {
    std::array<std::int32_t, 4> motion{};  // gravity, groundY (Q8), bounce (Q8, 0..255), friction (Q8, 0..256)
    std::array<std::int32_t, 4> limits{};  // restSpeed, lifetime (ticks), body count, 0
};
static_assert(sizeof(DebrisParams) == 32);

inline bool validDebrisParams(const DebrisParams& p) {
    return p.motion[0] >= 0 && p.motion[0] <= kMaxDebrisSpeed && p.motion[1] >= -kMaxDebrisGround &&
           p.motion[1] <= kMaxDebrisGround && p.motion[2] >= 0 && p.motion[2] <= 255 && p.motion[3] >= 0 &&
           p.motion[3] <= 256 && p.limits[0] >= 0 && p.limits[0] <= kMaxDebrisSpeed && p.limits[1] >= 1 &&
           p.limits[2] >= 0 && p.limits[2] <= static_cast<std::int32_t>(kMaxDebrisBodies);
}
inline bool validDebrisState(const DebrisState& s) {
    constexpr std::int32_t lim = 1 << 30;
    for (int a = 0; a < 3; ++a)
        if (s.pos[a] < -lim || s.pos[a] > lim || s.sub[a] < 0 || s.sub[a] > 255 || s.vel[a] < -kMaxDebrisSpeed ||
            s.vel[a] > kMaxDebrisSpeed || s.half[a] < 0 || s.half[a] > kMaxDebrisHalf)
            return false;
    return s.pos[3] >= 0 && s.pos[3] <= 3 && s.sub[3] >= 0 && s.vel[3] == 0 && s.half[3] == 0;
}

// One tick of one body. Inputs validated by validDebrisParams / validDebrisState.
inline void debrisStep(DebrisState& s, const DebrisParams& p) {
    std::int32_t flags = s.pos[3];
    if (flags & kDebrisExpired) return;
    if (s.sub[3] >= p.limits[1]) {
        s.pos[3] = flags | kDebrisExpired;
        return;
    }
    s.sub[3] += 1;
    if (flags & kDebrisResting) return;
    s.vel[1] -= p.motion[0];
    for (int a = 0; a < 3; ++a) {
        s.vel[a] = s.vel[a] < -kMaxDebrisSpeed ? -kMaxDebrisSpeed : s.vel[a] > kMaxDebrisSpeed ? kMaxDebrisSpeed : s.vel[a];
        const std::int32_t t = s.sub[a] + s.vel[a];
        const std::int32_t r = t & 255;
        s.pos[a] += (t - r) / 256;
        s.sub[a] = r;
    }
    if (s.pos[1] - s.half[1] < p.motion[1]) {
        s.pos[1] = p.motion[1] + s.half[1];
        s.sub[1] = 0;
        s.vel[1] = (-s.vel[1] * p.motion[2]) / 256;
        s.vel[0] = (s.vel[0] * p.motion[3]) / 256;
        s.vel[2] = (s.vel[2] * p.motion[3]) / 256;
        if (std::abs(s.vel[0]) + std::abs(s.vel[1]) + std::abs(s.vel[2]) < p.limits[0]) {
            s.vel = {0, 0, 0, 0};
            s.sub = {0, 0, 0, s.sub[3]};
            flags |= kDebrisResting;
        }
    }
    constexpr std::int32_t lim = 1 << 30;
    for (int a = 0; a < 3; ++a)
        if (s.pos[a] < -lim + s.half[a] || s.pos[a] > lim - s.half[a]) flags |= kDebrisExpired;
    s.pos[3] = flags;
}
inline void debrisStepReference(std::span<DebrisState> bodies, const DebrisParams& p) {
    for (auto& b : bodies) debrisStep(b, p);
}

}  // namespace aiverse::destruction
