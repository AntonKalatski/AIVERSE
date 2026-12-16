// SHATTER D4: the deterministic debris integrator, CPU reference of the GPU twin in
// engine/destruction/GpuDestructionDebris.h.
//
// A debris body is an island of chunks that lost support. In the deterministic numeric mode SHATTER moves gameplay
// debris itself with this integrator (Box3D is float only); in the float mode a physics bridge can own the motion
// instead (engine/destruction/DestructionDebris.h). Every step is pure 32-bit integer arithmetic, so the GPU result is
// bit-identical to this reference in either numeric mode (catalog check BitExact).
//
// Units. Position: Q8 (1/256 m) in pos plus a sub-step fraction 0..255 in 1/65536 m in sub; velocity: 1/65536 m
// per tick; gravity: 1/65536 m per tick^2; half extents: Q8. One tick:
//   age >= lifetime -> expired (bit 1), nothing else changes; otherwise age + 1, and unless resting (bit 0):
//   vel.y -= gravity; vel clamped to +-2^22 per axis; t = sub + vel; sub = t & 255; pos += (t - sub) / 256;
//   ground contact (pos.y - half.y < groundY): pos.y = groundY + half.y, sub.y = 0, vel.y = -vel.y * bounce / 256,
//   vel.x/z *= friction / 256 (integer division truncates toward zero); then |vx| + |vy| + |vz| < restSpeed rests the
//   body (vel = sub = 0). A body that leaves +-2^30 expires.
//
// Rotation and contacts (2026-12-14, simplified rigid motion). Each body also has a DebrisSpin: a Q14 unit quaternion,
// an angular velocity (Q14 rad per tick, |w| <= kMaxDebrisSpin per axis) and its rotated half extents `ext` (the box
// of the rotated box, Q8). A tick has three phases, each per body and order independent:
//   1. integrate (debrisIntegrate): the linear step above, then unless resting q += (w x q) / 2 (products >> 15) and
//      q = q * 16384 / isqrt(|q|^2) (bitwise integer square root); ext from |R(q)| x half (half split into 14-bit
//      halves so products stay in 32 bits); ground contact uses ext.y and halves the spin (w * friction / 512).
//   2. contact (debrisContact): against every other live body and every static box (standing chunks, centre/half Q8)
//      that overlaps or touches on all three axes (|d| <= e_i + e_j), the axis of least penetration (ties to the lower axis)
//      pushes the body out: half the depth (rounded up) against a moving body, all of it against a resting body or a
//      static box; pushes are the largest per axis and sign. A body approaching along that axis takes the mean
//      velocity of a moving partner, or bounces (bounce / 256, tangential friction / 256) off a resting one or a box;
//      each contact halves the spin like the ground. Contacts read the phase-1 state of everyone (Jacobi).
//      Overhang: on top of a box or resting body whose footprint does not reach under the body's centre (x or z),
//      the body is not supported there: it gets at least kDebrisSlide ticks of gravity of speed away from that box
//      on that axis and a tipping spin of kDebrisTip, so a slab on the ledge of a neighbouring column slides off.
//   3. apply (debrisApply): pos += push, velocity and spin from phase 2; a body pushed up by a resting body or a box
//      whose speed is below restSpeed rests (vel = sub = spin = 0).
// Ghosts (flag 4): a body born inside another box (irregular pieces have overlapping boxes) ignores every contact and
// is ignored by everyone until it overlaps nothing (strictly) or rests; only the ground stops it meanwhile.
// All three phases are 32-bit integer arithmetic: the GPU twin (three dispatches per tick) matches bit for bit.
// Not a rigid-body solver: no torque from contacts, no friction cones, resting bodies are never woken; good enough for
// gameplay rubble that must be identical on every machine. Full contacts stay the float-mode Box3D bridge.
#pragma once
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>
#include <algorithm>

namespace aiverse::destruction {

inline constexpr std::int32_t kMaxDebrisSpeed = 1 << 22;   // 64 m per tick
inline constexpr std::int32_t kMaxDebrisGround = 1 << 29;  // |groundY| in Q8
inline constexpr std::int32_t kMaxDebrisHalf = 1 << 24;    // half extent in Q8 (65 km)
inline constexpr std::uint32_t kMaxDebrisBodies = 16384;
inline constexpr std::int32_t kDebrisResting = 1, kDebrisExpired = 2, kDebrisGhost = 4;
inline constexpr std::int32_t kDebrisSlide = 4;  // overhang: slide-off speed, ticks of gravity
inline constexpr std::int32_t kDebrisTip = 512;  // overhang: tipping spin, Q14 rad per tick

struct alignas(16) DebrisState {
    std::array<std::int32_t, 4> pos{};   // x, y, z (Q8), flags in w (resting 1, expired 2, ghost 4)
    std::array<std::int32_t, 4> sub{};   // x, y, z (0..255, 1/65536 m), age in ticks in w
    std::array<std::int32_t, 4> vel{};   // x, y, z (1/65536 m per tick), w unused (0)
    std::array<std::int32_t, 4> half{};  // x, y, z half extents (Q8), w unused (0)
};
static_assert(sizeof(DebrisState) == 64);

struct alignas(16) DebrisParams {
    std::array<std::int32_t, 4> motion{};  // gravity, groundY (Q8), bounce (Q8, 0..255), friction (Q8, 0..256)
    std::array<std::int32_t, 4> limits{};  // restSpeed, lifetime (ticks), body count, static box count
    std::array<std::int32_t, 4> shape{};   // topple rate (Q14 rad per tick, 0 = off), 0, 0, 0
};
inline constexpr std::int32_t kMaxDebrisSpin = 2048;  // Q14 rad per tick per axis (0.125)
inline constexpr std::int32_t kMaxDebrisStatics = 1 << 16;
struct alignas(16) DebrisSpin {
    std::array<std::int32_t, 4> rot{0, 0, 0, 16384};  // Q14 unit quaternion x, y, z, w
    std::array<std::int32_t, 4> spin{};               // Q14 rad per tick x, y, z; w unused (0)
    std::array<std::int32_t, 4> ext{};                // rotated half extents (Q8), written by phase 1; w unused
};
static_assert(sizeof(DebrisSpin) == 48);
struct alignas(16) DebrisStatic {
    std::array<std::int32_t, 4> centre{};  // Q8, w unused
    std::array<std::int32_t, 4> half{};    // Q8, w unused
};
static_assert(sizeof(DebrisStatic) == 32);
struct alignas(16) DebrisContact {
    std::array<std::int32_t, 4> push{};  // Q8 push xyz; w: bit 0 touched, bit 1 supported from below, bit 2 ghost inside
    std::array<std::int32_t, 4> vel{};   // velocity after the contacts
    std::array<std::int32_t, 4> spin{};  // spin after the contacts
};
static_assert(sizeof(DebrisContact) == 48);
static_assert(sizeof(DebrisParams) == 48);

inline bool validDebrisParams(const DebrisParams& p) {
    return p.motion[0] >= 0 && p.motion[0] <= kMaxDebrisSpeed && p.motion[1] >= -kMaxDebrisGround &&
           p.motion[1] <= kMaxDebrisGround && p.motion[2] >= 0 && p.motion[2] <= 255 && p.motion[3] >= 0 &&
           p.motion[3] <= 256 && p.limits[0] >= 0 && p.limits[0] <= kMaxDebrisSpeed && p.limits[1] >= 1 &&
           p.limits[2] >= 0 && p.limits[2] <= static_cast<std::int32_t>(kMaxDebrisBodies) && p.limits[3] >= 0 &&
           p.limits[3] <= kMaxDebrisStatics && p.shape[0] >= 0 && p.shape[0] <= kMaxDebrisSpin && p.shape[1] == 0 &&
           p.shape[2] == 0 && p.shape[3] == 0;
}
inline bool validDebrisState(const DebrisState& s) {
    constexpr std::int32_t lim = 1 << 30;
    for (int a = 0; a < 3; ++a)
        if (s.pos[a] < -lim || s.pos[a] > lim || s.sub[a] < 0 || s.sub[a] > 255 || s.vel[a] < -kMaxDebrisSpeed ||
            s.vel[a] > kMaxDebrisSpeed || s.half[a] < 0 || s.half[a] > kMaxDebrisHalf)
            return false;
    return s.pos[3] >= 0 && s.pos[3] <= 7 && s.sub[3] >= 0 && s.vel[3] == 0 && s.half[3] == 0;
}
inline bool validDebrisSpin(const DebrisSpin& s) {
    std::int64_t n = 0;
    for (int a = 0; a < 4; ++a) {
        if (s.rot[a] < -16384 || s.rot[a] > 16384) return false;
        n += std::int64_t(s.rot[a]) * s.rot[a];
    }
    for (int a = 0; a < 3; ++a)
        if (s.spin[a] < -kMaxDebrisSpin || s.spin[a] > kMaxDebrisSpin) return false;
    // Unit within 1/64 (Q14 rounding drifts a few units per step and is renormalized every step).
    return s.spin[3] == 0 && n > (std::int64_t(16384) * 16384 * 63) / 64 && n < (std::int64_t(16384) * 16384 * 65) / 64;
}
inline bool validDebrisStatic(const DebrisStatic& b) {
    constexpr std::int32_t lim = 1 << 30;
    for (int a = 0; a < 3; ++a)
        if (b.centre[a] < -lim || b.centre[a] > lim || b.half[a] < 0 || b.half[a] > kMaxDebrisHalf) return false;
    return b.centre[3] == 0 && b.half[3] == 0;
}

// Bitwise integer square root (floor), identical on every backend.
inline std::uint32_t debrisIsqrt(std::uint32_t n) {
    std::uint32_t r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b != 0) {
        if (n >= r + b) {
            n -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
        b >>= 2;
    }
    return r;
}
// Rotation matrix of a Q14 quaternion (Q14 entries, row major).
inline std::array<std::int32_t, 9> debrisMatrix(const std::array<std::int32_t, 4>& q) {
    const std::int32_t x = q[0], y = q[1], z = q[2], w = q[3];
    const std::int32_t xx = (x * x) >> 14, yy = (y * y) >> 14, zz = (z * z) >> 14, xy = (x * y) >> 14, xz = (x * z) >> 14,
                       yz = (y * z) >> 14, xw = (x * w) >> 14, yw = (y * w) >> 14, zw = (z * w) >> 14;
    return {16384 - 2 * (yy + zz), 2 * (xy - zw),         2 * (xz + yw),
            2 * (xy + zw),         16384 - 2 * (xx + zz), 2 * (yz - xw),
            2 * (xz - yw),         2 * (yz + xw),         16384 - 2 * (xx + yy)};
}
// Half extents of the rotated box: sum |R_ab| * half_b, half split into 14-bit parts to stay in 32 bits.
inline std::array<std::int32_t, 4> debrisExtent(const std::array<std::int32_t, 4>& rot, const std::array<std::int32_t, 4>& half) {
    const auto m = debrisMatrix(rot);
    std::array<std::int32_t, 4> e{};
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            const std::int32_t r = std::abs(m[std::size_t(a * 3 + b)]);
            e[std::size_t(a)] += r * (half[std::size_t(b)] >> 14) + ((r * (half[std::size_t(b)] & 16383)) >> 14);
        }
    return e;
}
inline void debrisRotate(std::array<std::int32_t, 4>& q, const std::array<std::int32_t, 4>& w) {
    std::int32_t x = q[0], y = q[1], z = q[2], s = q[3];
    const std::int32_t dx = (w[0] * s + w[1] * z - w[2] * y) >> 15, dy = (-w[0] * z + w[1] * s + w[2] * x) >> 15,
                       dz = (w[0] * y - w[1] * x + w[2] * s) >> 15, ds = (-w[0] * x - w[1] * y - w[2] * z) >> 15;
    x += dx;
    y += dy;
    z += dz;
    s += ds;
    const std::uint32_t len = debrisIsqrt(std::uint32_t(x * x) + std::uint32_t(y * y) + std::uint32_t(z * z) + std::uint32_t(s * s));
    if (len == 0) {
        q = {0, 0, 0, 16384};
        return;
    }
    const std::int32_t l = std::int32_t(len);
    q = {(x * 16384) / l, (y * 16384) / l, (z * 16384) / l, (s * 16384) / l};
}

// Topple: a body that touches its support and is not lying on its broadest face turns about a horizontal axis
// until its thinnest local axis is vertical (no torque model; this stands in for the moment of its weight about the
// contact edge, so slabs and panels end up lying, not standing on edge). Returns the spin to use in x, y, z and 1 in w
// when the body already lies flat (its thinnest axis within ~8 degrees of vertical) or toppling is off.
inline std::array<std::int32_t, 4> debrisTopple(const std::array<std::int32_t, 4>& rot, const std::array<std::int32_t, 4>& half,
                                                const std::array<std::int32_t, 4>& spin, std::int32_t rate) {
    if (rate <= 0) return {spin[0], spin[1], spin[2], 1};
    int a = 0;
    if (half[1] < half[std::size_t(a)]) a = 1;
    if (half[2] < half[std::size_t(a)]) a = 2;
    const auto m = debrisMatrix(rot);
    const std::int32_t ux = m[std::size_t(a)], uy = m[std::size_t(3 + a)], uz = m[std::size_t(6 + a)];
    if (std::abs(uy) >= 16220) return {spin[0], spin[1], spin[2], 1};
    const std::int32_t s = uy >= 0 ? 1 : -1;
    return {(-s * uz * rate) / 16384, 0, (s * ux * rate) / 16384, 0};
}

// Phase 1 of one body. Inputs validated by validDebrisParams / validDebrisState / validDebrisSpin.
inline void debrisIntegrate(DebrisState& s, DebrisSpin& r, const DebrisParams& p) {
    std::int32_t flags = s.pos[3];
    if (flags & kDebrisExpired) return;
    if (s.sub[3] >= p.limits[1]) {
        s.pos[3] = flags | kDebrisExpired;
        return;
    }
    s.sub[3] += 1;
    if (flags & kDebrisResting) {
        r.ext = debrisExtent(r.rot, s.half);
        return;
    }
    s.vel[1] -= p.motion[0];
    for (int a = 0; a < 3; ++a) {
        s.vel[a] = s.vel[a] < -kMaxDebrisSpeed ? -kMaxDebrisSpeed : s.vel[a] > kMaxDebrisSpeed ? kMaxDebrisSpeed : s.vel[a];
        const std::int32_t t = s.sub[a] + s.vel[a];
        const std::int32_t m = t & 255;
        s.pos[a] += (t - m) / 256;
        s.sub[a] = m;
    }
    if (r.spin[0] | r.spin[1] | r.spin[2]) debrisRotate(r.rot, r.spin);
    r.ext = debrisExtent(r.rot, s.half);
    if (s.pos[1] - r.ext[1] < p.motion[1]) {
        s.pos[1] = p.motion[1] + r.ext[1];
        s.sub[1] = 0;
        s.vel[1] = (-s.vel[1] * p.motion[2]) / 256;
        s.vel[0] = (s.vel[0] * p.motion[3]) / 256;
        s.vel[2] = (s.vel[2] * p.motion[3]) / 256;
        for (int a = 0; a < 3; ++a) r.spin[a] = (r.spin[a] * p.motion[3]) / 512;
        const auto t = debrisTopple(r.rot, s.half, r.spin, p.shape[0]);
        r.spin = {t[0], t[1], t[2], 0};
        if (t[3] && std::abs(s.vel[0]) + std::abs(s.vel[1]) + std::abs(s.vel[2]) < p.limits[0]) {
            s.vel = {0, 0, 0, 0};
            s.sub = {0, 0, 0, s.sub[3]};
            r.spin = {0, 0, 0, 0};
            flags |= kDebrisResting;
        }
    }
    constexpr std::int32_t lim = 1 << 30;
    for (int a = 0; a < 3; ++a)
        if (s.pos[a] < -lim + r.ext[a] || s.pos[a] > lim - r.ext[a]) flags |= kDebrisExpired;
    s.pos[3] = flags;
}
// The original single-body step: phase 1 with no rotation (bit-identical to the D4 integrator).
inline void debrisStep(DebrisState& s, const DebrisParams& p) {
    DebrisSpin r;
    debrisIntegrate(s, r, p);
}

// Phase 2 of body i against the phase-1 state of all bodies and the static boxes.
inline DebrisContact debrisContact(std::uint32_t i, std::span<const DebrisState> bodies, std::span<const DebrisSpin> spins,
                                   std::span<const DebrisStatic> statics, const DebrisParams& p) {
    DebrisContact c;
    const DebrisState& s = bodies[i];
    c.vel = s.vel;
    c.spin = spins[i].spin;
    if (s.pos[3] & (kDebrisResting | kDebrisExpired)) return c;
    const auto& e = spins[i].ext;
    std::array<std::int32_t, 3> up{}, down{};
    const bool ghost = s.pos[3] & kDebrisGhost;
    const std::uint32_t n = std::uint32_t(p.limits[2]), m = std::uint32_t(p.limits[3]);
    for (std::uint32_t j = 0; j < n + m; ++j) {
        if (j == i) continue;
        std::array<std::int32_t, 4> pos, ext, vel{};
        bool moving = false;
        if (j < n) {
            const auto& o = bodies[j];
            if (o.pos[3] & (kDebrisExpired | kDebrisGhost)) continue;
            pos = o.pos;
            ext = spins[j].ext;
            moving = !(o.pos[3] & kDebrisResting);
            if (moving) vel = o.vel;
        } else {
            pos = statics[j - n].centre;
            ext = statics[j - n].half;
        }
        std::int32_t best = -1, depth = 0;
        for (int a = 0; a < 3; ++a) {
            const std::int32_t d = s.pos[a] - pos[a], pen = e[a] + ext[a] - std::abs(d);
            if (pen < 0) {
                best = -2;
                break;
            }
            if (best < 0 || pen < depth) {
                best = a;
                depth = pen;
            }
        }
        if (best < 0) continue;
        if (ghost) {
            if (depth > 0) c.push[3] |= 4;  // still inside something
            continue;
        }
        // Two bodies at the same coordinate would both be pushed the same way every tick (and lift off together):
        // on a tie between bodies the lower index yields.
        const std::int32_t sign = s.pos[best] != pos[best] ? (s.pos[best] > pos[best] ? 1 : -1) : (j < n && i < j ? -1 : 1);
        const std::int32_t push = moving ? (depth + 1) / 2 : depth;
        if (sign > 0) up[best] = std::max(up[best], push);
        else down[best] = std::max(down[best], push);
        c.push[3] |= 1;
        // On top of a box or a resting body whose footprint does not reach under the body's centre (a slab whose
        // edge still lies on the column next to the lost one): no rest there, it slides off that side and tips.
        const bool overhang = !moving && best == 1 && sign > 0 &&
                              (std::abs(s.pos[0] - pos[0]) > ext[0] || std::abs(s.pos[2] - pos[2]) > ext[2]);
        if (!moving && best == 1 && sign > 0 && !overhang) c.push[3] |= 2;
        if ((c.vel[best] - vel[best]) * sign < 0) {
            if (moving) {
                c.vel[best] = (c.vel[best] + vel[best]) / 2;
            } else {
                c.vel[best] = (-c.vel[best] * p.motion[2]) / 256;
                for (int a = 0; a < 3; ++a)
                    if (a != best) c.vel[a] = (c.vel[a] * p.motion[3]) / 256;
            }
        }
        for (int a = 0; a < 3; ++a) c.spin[a] = (c.spin[a] * p.motion[3]) / 512;
        if (overhang)
            for (int a = 0; a < 3; a += 2) {
                const std::int32_t d = s.pos[a] - pos[a];
                if (std::abs(d) <= ext[a]) continue;
                const std::int32_t slide = p.motion[0] * kDebrisSlide;
                c.vel[a] = d > 0 ? std::max(c.vel[a], slide) : std::min(c.vel[a], -slide);
                // tip down on the overhanging side: about -z for +x, about +x for +z
                if (a == 0) c.spin[2] = d > 0 ? -kDebrisTip : kDebrisTip;
                else c.spin[0] = d > 0 ? kDebrisTip : -kDebrisTip;
            }
    }
    for (int a = 0; a < 3; ++a) c.push[a] = up[a] - down[a];
    return c;
}
// Phase 3 of one body.
inline void debrisApply(DebrisState& s, DebrisSpin& r, const DebrisContact& c, const DebrisParams& p) {
    if (s.pos[3] & kDebrisExpired) return;
    if (s.pos[3] & kDebrisGhost) {
        if (!(c.push[3] & 4) || (s.pos[3] & kDebrisResting)) s.pos[3] &= ~kDebrisGhost;
        return;
    }
    if (!(c.push[3] & 1) || (s.pos[3] & kDebrisResting)) return;
    for (int a = 0; a < 3; ++a) s.pos[a] += c.push[a];
    s.vel = c.vel;
    r.spin = c.spin;
    bool flat = true;
    if (c.push[3] & 2) {
        const auto t = debrisTopple(r.rot, s.half, r.spin, p.shape[0]);
        r.spin = {t[0], t[1], t[2], 0};
        flat = t[3] != 0;
    }
    if ((c.push[3] & 2) && flat && std::abs(s.vel[0]) + std::abs(s.vel[1]) + std::abs(s.vel[2]) < p.limits[0]) {
        s.vel = {0, 0, 0, 0};
        s.sub = {0, 0, 0, s.sub[3]};
        r.spin = {0, 0, 0, 0};
        s.pos[3] |= kDebrisResting;
    }
}
// One tick of all bodies: the three phases. `spins` has one entry per body, `statics` limits[3] entries.
inline void debrisTickReference(std::span<DebrisState> bodies, std::span<DebrisSpin> spins, std::span<const DebrisStatic> statics,
                                const DebrisParams& p) {
    for (std::size_t i = 0; i < bodies.size(); ++i) debrisIntegrate(bodies[i], spins[i], p);
    std::vector<DebrisContact> contacts(bodies.size());
    for (std::size_t i = 0; i < bodies.size(); ++i)
        contacts[i] = debrisContact(std::uint32_t(i), bodies, spins, statics, p);
    for (std::size_t i = 0; i < bodies.size(); ++i) debrisApply(bodies[i], spins[i], contacts[i], p);
}
inline void debrisStepReference(std::span<DebrisState> bodies, const DebrisParams& p) {
    for (auto& b : bodies) debrisStep(b, p);
}

}  // namespace aiverse::destruction
