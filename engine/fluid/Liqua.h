#pragma once
// LIQUA volumetric liquids: CPU reference of the Position Based Fluids solver (Macklin and Mueller 2013).
//
// The solver works in kernel units: every length is divided by the kernel radius h, so h == 1 inside the solver
// and particle positions, distances and kernel values stay near 1. That keeps the deterministic mode (Real = Fixed,
// Q47.16) accurate without special scaling. Positions are stored relative to the container's low corner, so
// they are never negative.
//
// Determinism: every per-particle value is a sum over neighbours of terms that depend only on the pair. In the
// deterministic mode the sum is integer addition, so its order does not matter, and the GPU twin
// (engine/fluid/GpuLiqua.h) returns the same bits. Neighbour lists come from SPATIUM's fixed-radius neighbour grid
// (engine/spatial/GpuNeighborGrid.h): the CPU reference here and the GPU twin use the same lists, including the
// same truncation at maxNeighbors. In the float mode the twin is checked by a stated tolerance.
//
// The template parameter is the scalar (Fixed or FloatReal); simulation code uses LiquaSolver = BasicLiquaSolver<Real>.
#include "engine/core/Fixed.h"
#include "engine/spatial/GpuNeighborGrid.h"
#include <array>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace aiverse::fluid {

// Quantisation of kernel-unit positions to the integer points of the neighbour grid.
inline constexpr int32_t kLiquaGridScale = 4096;          // integer units per kernel radius
inline constexpr int32_t kLiquaGridRadius = kLiquaGridScale + 16; // query radius: a superset of r < 1
inline constexpr uint32_t kLiquaMaxNeighborsLimit = 128;

// A liquid's behaviour. Viscosity (XSPH smoothing) follows temperature between hotTemp (viscosity) and coldTemp
// (viscosityCold) when hotTemp > coldTemp; solidifying materials freeze in place below solidTemp (lava crust).
// cohesion lets the density constraint pull particles together down to -cohesion (surface tension, sticky mud).
// yieldSpeed stops particles slower than it (mud and wet sand stop flowing on gentle slopes).
inline constexpr uint32_t kLiquaMaxMaterials = 8;
template <class S>
struct BasicLiquaMaterial {
    S viscosity = S::fromRatio(1, 50);    // XSPH c when hot (or always)
    S viscosityCold{};                    // XSPH c at coldTemp and below
    S hotTemp{};                          // degrees C
    S coldTemp{};
    S cohesion{};                         // lower bound of the density constraint, 0..0.5
    S coolRate{};                         // 1/s, Newton cooling toward the ambient temperature
    S diffusion{};                        // heat exchange with neighbours, 0..1 per substep
    S solidTemp{};                        // freezes below this when solidifies
    S yieldSpeed{};                       // kernel units/s
    bool solidifies = false;
};

enum class LiquaPreset : uint32_t { Water, Oil, Honey, Mud, Lava };
template <class S>
inline BasicLiquaMaterial<S> liquaPreset(LiquaPreset preset) {
    BasicLiquaMaterial<S> m;
    switch (preset) {
    case LiquaPreset::Water: break;
    case LiquaPreset::Oil: m.viscosity = S::fromRatio(1, 10); break;
    case LiquaPreset::Honey: m.viscosity = S::fromRatio(45, 100); m.cohesion = S::fromRatio(5, 100); break;
    case LiquaPreset::Mud:
        m.viscosity = S::fromRatio(35, 100); m.cohesion = S::fromRatio(8, 100); m.yieldSpeed = S::fromInt(1); break;
    case LiquaPreset::Lava:
        m.viscosity = S::fromRatio(25, 100); m.viscosityCold = S::fromRatio(9, 10);
        m.hotTemp = S::fromInt(1150); m.coldTemp = S::fromInt(700); m.solidTemp = S::fromInt(700);
        m.coolRate = S::fromRatio(15, 100); m.diffusion = S::fromRatio(2, 10); m.solidifies = true; break;
    }
    return m;
}

template <class S>
struct BasicLiquaParams {
    S h = S::fromRatio(1, 10);                // kernel radius, metres
    S spacing = S::fromRatio(1, 2);           // rest spacing between particles, kernel units
    S dt = S::fromRatio(1, 120);              // substep, seconds
    BasicVec3<S> gravity{S{}, S::fromRatio(-981, 100), S{}}; // m/s^2
    BasicVec3<S> boxLo{S{}, S{}, S{}};        // container, metres
    BasicVec3<S> boxHi{S::fromInt(1), S::fromInt(1), S::fromInt(1)};
    int iterations = 3;                       // density constraint iterations per substep
    S relaxation = S::fromRatio(1, 100);      // epsilon of the lambda denominator (constraint softness)
    S tensileK = S::fromRatio(1, 1000);       // artificial pressure k (anti-clumping)
    S tensileDq = S::fromRatio(1, 5);         // artificial pressure reference distance, kernel units
    S particleRadius = S::fromRatio(1, 4);    // distance kept from the container walls, kernel units
    uint32_t maxNeighbors = 64;
    S density = S::fromInt(1000);             // liquid rest density, kg/m^3 (particle mass and body forces)
    S ambientTemp = S::fromInt(20);           // degrees C, target of material cooling
    std::array<BasicLiquaMaterial<S>, kLiquaMaxMaterials> materials{}; // index 0 is the default (water)
    // Open volume ("bounds": "open"): no container walls. The box only anchors the coordinates (origin boxLo) and
    // where fills and emitters start; the liquid is held by the SDF (terrain), bodies and its own pressure, and the
    // neighbour grid is hashed, so the area it covers is unbounded. Particles that leave limitLo..limitHi (world
    // metres; e.g. the map's extents) are removed (removeOutsideLimit, once per tick in liquaRun).
    bool open = false;
    BasicVec3<S> limitLo{S::fromInt(-100000), S::fromInt(-100000), S::fromInt(-100000)};
    BasicVec3<S> limitHi{S::fromInt(100000), S::fromInt(100000), S::fromInt(100000)};
    // Particle zone (open volumes only; LiquaZone.h moves it every tick): a vertical cylinder around (zoneX, zoneZ)
    // of zoneRadius metres, from zoneBottom up to zoneTop (world y, the water surface). Its side below zoneTop and
    // its floor act as liquid at rest outside the zone (the same boundary density as a wall), so the particles
    // inside behave like part of a larger body of water, and above zoneTop splashes may leave it.
    bool zone = false;
    S zoneX{}, zoneZ{}, zoneRadius = S::fromInt(4), zoneTop{}, zoneBottom = S::fromInt(-1);
};

// Parameters / SDF in another scalar (e.g. a view-only float copy of a deterministic volume). Exact when S == T.
template <class T, class S>
inline T liquaScalarCast(S v) {
    if constexpr (std::is_same_v<T, S>) return v;
    else return T::fromDouble(v.toDouble());
}
template <class T, class S>
inline BasicVec3<T> liquaVecCast(const BasicVec3<S>& v) {
    return {liquaScalarCast<T>(v.x), liquaScalarCast<T>(v.y), liquaScalarCast<T>(v.z)};
}
template <class T, class S>
inline BasicLiquaParams<T> liquaParamsCast(const BasicLiquaParams<S>& p) {
    auto c = [](S v) { return liquaScalarCast<T>(v); };
    BasicLiquaParams<T> o;
    o.h = c(p.h); o.spacing = c(p.spacing); o.dt = c(p.dt); o.gravity = liquaVecCast<T>(p.gravity);
    o.boxLo = liquaVecCast<T>(p.boxLo); o.boxHi = liquaVecCast<T>(p.boxHi); o.iterations = p.iterations;
    o.relaxation = c(p.relaxation); o.tensileK = c(p.tensileK); o.tensileDq = c(p.tensileDq);
    o.particleRadius = c(p.particleRadius); o.maxNeighbors = p.maxNeighbors; o.density = c(p.density);
    o.ambientTemp = c(p.ambientTemp);
    for (size_t i = 0; i < p.materials.size(); ++i) {
        const auto& m = p.materials[i];
        auto& n = o.materials[i];
        n.viscosity = c(m.viscosity); n.viscosityCold = c(m.viscosityCold); n.hotTemp = c(m.hotTemp);
        n.coldTemp = c(m.coldTemp); n.cohesion = c(m.cohesion); n.coolRate = c(m.coolRate); n.diffusion = c(m.diffusion);
        n.solidTemp = c(m.solidTemp); n.yieldSpeed = c(m.yieldSpeed); n.solidifies = m.solidifies;
    }
    o.open = p.open; o.limitLo = liquaVecCast<T>(p.limitLo); o.limitHi = liquaVecCast<T>(p.limitHi);
    o.zone = p.zone; o.zoneX = c(p.zoneX); o.zoneZ = c(p.zoneZ); o.zoneRadius = c(p.zoneRadius);
    o.zoneTop = c(p.zoneTop); o.zoneBottom = c(p.zoneBottom);
    return o;
}

// Open volumes: kernel-unit coordinates must keep the neighbour grid points within +-2^30 (kLiquaGridScale per unit).
inline constexpr int32_t kLiquaOpenReach = (1 << 30) / 4096 - 2;

// Validation of user parameters; the solver refuses to run with invalid ones.
template <class S>
inline bool validLiquaParams(const BasicLiquaParams<S>& p) {
    const S zero{};
    if (!(p.h > zero) || !(p.spacing > zero) || !(p.dt > zero) || p.iterations < 1 || p.iterations > 16) return false;
    if (p.spacing > S::fromInt(1) || p.particleRadius < zero || p.relaxation < zero) return false;
    for (const auto& m : p.materials)
        if (m.viscosity < zero || m.viscosityCold < zero || m.cohesion < zero || S::fromRatio(1, 2) < m.cohesion ||
            m.coolRate < zero || m.diffusion < zero || S::fromInt(1) < m.diffusion || m.yieldSpeed < zero) return false;
    if (!(p.tensileDq > zero) || !(p.tensileDq < S::fromInt(1))) return false;
    if (p.maxNeighbors < 1 || p.maxNeighbors > kLiquaMaxNeighborsLimit) return false;
    const BasicVec3<S> size = p.boxHi - p.boxLo;
    if (!(size.x > zero) || !(size.y > zero) || !(size.z > zero)) return false;
    if (p.open) {   // the limit must contain the box and stay inside the hashed grid's coordinate reach
        const BasicVec3<S> lo = (p.limitLo - p.boxLo) / p.h, hi = (p.limitHi - p.boxLo) / p.h;
        const S reach = S::fromInt(kLiquaOpenReach);
        for (S a : {lo.x, lo.y, lo.z}) if (a < S::fromInt(2) - reach || zero < a) return false;
        for (S a : {hi.x, hi.y, hi.z}) if (reach - S::fromInt(2) < a) return false;
        if (p.limitHi.x < p.boxHi.x || p.limitHi.y < p.boxHi.y || p.limitHi.z < p.boxHi.z) return false;
        if (p.zone && (!(p.h * S::fromInt(2) < p.zoneRadius) || !(p.zoneBottom < p.zoneTop))) return false;
        return true;
    }
    // Integer grid must stay inside the neighbour grid's coordinate and cell limits.
    for (S a : {size.x / p.h, size.y / p.h, size.z / p.h})
        if (a > S::fromInt(100000)) return false;
    return true;
}

// Unnormalised poly6 kernel in kernel units: (1 - r^2)^3 for r^2 < 1.
template <class S>
inline S liquaPoly6(S r2) {
    const S one = S::fromInt(1);
    if (!(r2 < one)) return S{};
    const S t = one - r2;
    return t * t * t;
}

// Spiky gradient magnitude matched to the poly6 normalisation: (64/7) (1 - r)^2 / r, so that
// gradient = d * liquaSpikyOverR(r) for the offset d = p_i - p_j. Zero outside the kernel and at r == 0.
template <class S>
inline S liquaSpikyOverR(S r2, S kg) {
    const S one = S::fromInt(1);
    if (!(r2 < one) || !(r2 > S{})) return S{};
    const S r = fxSqrt(r2);
    if (!(r > S{})) return S{};
    const S t = one - r;
    return kg * t * t / r;
}

// Rest density of a cubic lattice with the given spacing (self included), in the same unnormalised units.
template <class S>
inline S liquaLatticeDensity(S spacing) {
    S sum{};
    const int64_t n = (S::fromInt(1) / spacing).toInt() + 1;
    for (int64_t z = -n; z <= n; ++z)
        for (int64_t y = -n; y <= n; ++y)
            for (int64_t x = -n; x <= n; ++x) {
                const S r2 = spacing * spacing * S::fromInt(x * x + y * y + z * z);
                sum += liquaPoly6(r2);
            }
    return sum;
}

// Density that a solid wall adds to a particle at distance delta (kernel units) from it: the poly6 sum over a
// half-space of wall particles on the rest lattice, sampled at delta = k / kLiquaBoundarySamples. Used for the
// container walls and for SDF geometry, so liquid rests against them at rest density instead of compressing.
inline constexpr int kLiquaBoundarySamples = 16;
template <class S>
inline std::array<S, kLiquaBoundarySamples + 1> liquaBoundaryTable(S spacing) {
    std::array<S, kLiquaBoundarySamples + 1> t{};
    const int64_t n = (S::fromInt(1) / spacing).toInt() + 1;
    for (int k = 0; k <= kLiquaBoundarySamples; ++k) {
        const S delta = S::fromRatio(k, kLiquaBoundarySamples);
        S sum{};
        for (int64_t a = 0; a <= n; ++a) {
            const S x = delta + spacing / 2 + spacing * S::fromInt(a); // first wall layer half a spacing past the surface
            for (int64_t c = -n; c <= n; ++c)
                for (int64_t b = -n; b <= n; ++b)
                    sum += liquaPoly6(x * x + spacing * spacing * S::fromInt(b * b + c * c));
        }
        t[size_t(k)] = sum;
    }
    return t;
}

// Static solid geometry as a signed distance grid in world units (negative inside the solid). Values are sampled
// at origin + cell * (x, y, z), x fastest. Build it from a baked SDF volume (engine/spatial/MeshSdf.h SdfVolume) or
// from analytic shapes; in the deterministic mode keep the baked values as data so every machine loads the same.
template <class S>
struct BasicLiquaSdf {
    std::array<uint32_t, 3> dims{};   // samples per axis, each >= 2
    BasicVec3<S> origin{};            // metres
    S cell{};                         // metres between samples
    std::vector<S> values;            // metres, dims[0]*dims[1]*dims[2]
    bool valid() const {
        return dims[0] >= 2 && dims[1] >= 2 && dims[2] >= 2 && cell > S{} &&
               uint64_t(dims[0]) * dims[1] * dims[2] == values.size() && values.size() <= (uint64_t(1) << 26);
    }
};

// A solid body the liquid collides with: a sphere or an oriented box, posed in world units at the end of the
// substep by its owner (Box3D, a kinematic animation or an own integrator). The liquid pushes back: after each
// substep bodyImpulse / bodyAngularImpulse give what the liquid did to it, which yields buoyancy and drag.
inline constexpr uint32_t kLiquaMaxBodies = 16;
enum class LiquaShape : uint32_t { Sphere = 0, Box = 1 };
template <class S>
struct BasicLiquaBody {
    LiquaShape shape = LiquaShape::Sphere;
    BasicVec3<S> center{};          // metres
    BasicVec3<S> halfExtents{};     // box half extents; sphere radius in x (metres)
    std::array<BasicVec3<S>, 3> axes{{{S::fromInt(1), S{}, S{}}, {S{}, S::fromInt(1), S{}}, {S{}, S{}, S::fromInt(1)}}};
                                    // world directions of the body's local x, y, z (orthonormal)
};

// A nozzle: emits a disc of particles on the rest lattice each time the stream has travelled one spacing, so a jet
// or fountain comes out as a continuous column. State (travel) lives in the emitter; the owner keeps it in ECS.
template <class S>
struct BasicLiquaEmitter {
    BasicVec3<S> position{};        // metres, centre of the nozzle
    BasicVec3<S> velocity{};        // m/s, also the direction of the stream (must not be zero)
    S radius = S::fromRatio(5, 100);// metres
    uint32_t material = 0;
    S temperature = S::fromInt(20);
    bool enabled = true;
    S travel{};                     // metres travelled since the last layer (state)
};

template <class S>
inline BasicVec3<S> liquaCross(const BasicVec3<S>& a, const BasicVec3<S>& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Derived constants shared by the CPU reference and the GPU twin (uploaded once).
template <class S>
struct BasicLiquaConstants {
    S invD0;            // 1 / rest density
    S kg;               // spiky gradient scale (64/7)
    S invWdq;           // 1 / poly6(tensileDq^2)
    S invDt;            // 1 / dt
    BasicVec3<S> gravityDt; // gravity * dt in kernel units per second
    BasicVec3<S> lo, hi;    // clamp box in kernel units
    BasicVec3<S> size;      // container size in kernel units (walls at 0 and size)
    std::array<S, kLiquaBoundarySamples + 1> boundary{}; // wall density by distance, see liquaBoundaryTable
    std::array<uint32_t, 3> gridDims{}; // neighbour grid cells per axis
    S zoneX{}, zoneZ{}, zoneR{}, zoneTop{}, zoneBottom{}; // particle zone in kernel units; zoneR 0 = no zone
};

// Zone constants (kernel units relative to boxLo); also refreshed alone when the zone moves (setZone).
template <class S>
inline void liquaZoneConstants(const BasicLiquaParams<S>& p, BasicLiquaConstants<S>& c) {
    if (!p.open || !p.zone) { c.zoneX = c.zoneZ = c.zoneR = c.zoneTop = c.zoneBottom = S{}; return; }
    const S invH = S::fromInt(1) / p.h;
    c.zoneX = (p.zoneX - p.boxLo.x) * invH;
    c.zoneZ = (p.zoneZ - p.boxLo.z) * invH;
    c.zoneR = p.zoneRadius * invH;
    c.zoneTop = (p.zoneTop - p.boxLo.y) * invH;
    c.zoneBottom = (p.zoneBottom - p.boxLo.y) * invH;
}

template <class S>
inline BasicLiquaConstants<S> liquaConstants(const BasicLiquaParams<S>& p) {
    BasicLiquaConstants<S> c{};
    const S one = S::fromInt(1);
    c.invD0 = one / liquaLatticeDensity(p.spacing);
    c.kg = S::fromRatio(64, 7);
    c.invWdq = one / liquaPoly6(p.tensileDq * p.tensileDq);
    c.invDt = one / p.dt;
    const S invH = one / p.h;
    c.gravityDt = p.gravity * (invH * p.dt);
    const BasicVec3<S> size = (p.boxHi - p.boxLo) * invH;
    c.lo = {p.particleRadius, p.particleRadius, p.particleRadius};
    c.hi = {size.x - p.particleRadius, size.y - p.particleRadius, size.z - p.particleRadius};
    c.size = size;
    if (p.open) {   // clamp only to the limit (kernel units); the walls are off (BasicLiquaSolver::boundaries)
        // one kernel radius past the limit, so particles that reach it end up outside and removeOutsideLimit drops them
        const BasicVec3<S> lo = (p.limitLo - p.boxLo) * invH, hi = (p.limitHi - p.boxLo) * invH, one{S::fromInt(1), S::fromInt(1), S::fromInt(1)};
        c.lo = lo - one; c.hi = hi + one;
    }
    c.boundary = liquaBoundaryTable(p.spacing);
    liquaZoneConstants(p, c);
    const S axis[3] = {size.x, size.y, size.z};
    for (int a = 0; a < 3; ++a)
        c.gridDims[a] = p.open ? 1u : uint32_t((axis[a] * S::fromInt(kLiquaGridScale)).floorInt() / kLiquaGridRadius) + 1u;
    return c;
}

template <class S>
inline S liquaClamp(S v, S lo, S hi) { return v < lo ? lo : (hi < v ? hi : v); }

template <class S>
class BasicLiquaSolver {
public:
    using V3 = BasicVec3<S>;
    using Affine = std::array<S,9>; // APIC velocity gradient, row-major
    bool apic() const { return apic_; }
    void setApic(bool on) {
        if (on == apic_) return;
        apic_ = on;
        affine_.assign(on ? x_.size() : 0, {});
    }
    const auto& affine() const { return affine_; }
    Affine& affineAt(size_t i) { return affine_[i]; }

    bool configure(const BasicLiquaParams<S>& p) {
        if (!validLiquaParams(p)) return false;
        params_ = p;
        c_ = liquaConstants(p);
        const uint64_t cells = uint64_t(c_.gridDims[0]) * c_.gridDims[1] * c_.gridDims[2];
        if (!p.open && cells > spatial::kGpuNeighborMaxCells) return false;
        configured_ = true;
        return true;
    }
    bool configured() const { return configured_; }
    const BasicLiquaParams<S>& params() const { return params_; }
    const BasicLiquaConstants<S>& constants() const { return c_; }
    // Moves the particle zone of an open volume (world metres); false when the volume is not open or the zone is
    // invalid. Only the zone constants change, so a move costs nothing.
    bool setZone(bool on, S x, S z, S radius, S top, S bottom) {
        if (!configured_ || !params_.open) return false;
        BasicLiquaParams<S> p = params_;
        p.zone = on; p.zoneX = x; p.zoneZ = z; p.zoneRadius = radius; p.zoneTop = top; p.zoneBottom = bottom;
        if (!validLiquaParams(p)) return false;
        params_ = p;
        liquaZoneConstants(params_, c_);
        return true;
    }

    // Adds a particle at a world position (metres) with a world velocity (m/s). Positions outside the container
    // are clamped into it. Returns false when the solver is not configured or the grid limit is reached.
    bool addParticle(V3 worldPos, V3 worldVel = {}, uint32_t material = 0) {
        return addParticle(worldPos, worldVel, material, params_.ambientTemp);
    }
    bool addParticle(V3 worldPos, V3 worldVel, uint32_t material, S temperature) {
        if (!configured_ || x_.size() >= spatial::kMaxGpuQueryEntries || material >= kLiquaMaxMaterials) return false;
        const S invH = S::fromInt(1) / params_.h;
        V3 k = (worldPos - params_.boxLo) * invH;
        k = {liquaClamp(k.x, c_.lo.x, c_.hi.x), liquaClamp(k.y, c_.lo.y, c_.hi.y), liquaClamp(k.z, c_.lo.z, c_.hi.z)};
        x_.push_back(k);
        if (apic_) affine_.push_back({});
        v_.push_back(worldVel * invH);
        mat_.push_back(material);
        temp_.push_back(temperature);
        return true;
    }
    // Advances an emitter by one substep; returns the particles added.
    uint32_t emit(BasicLiquaEmitter<S>& e) {
        if (!configured_ || !e.enabled || e.material >= kLiquaMaxMaterials) return 0;
        const S speed = fxSqrt(e.velocity.dot(e.velocity));
        if (!(speed > S{}) || !(e.radius > S{})) return 0;
        const S step = params_.spacing * params_.h;
        e.travel += speed * params_.dt;
        if (e.travel < step) return 0;
        e.travel -= step;
        const V3 dir = e.velocity / speed;
        // Disc basis: any axis not parallel to the stream.
        const S one = S::fromInt(1);
        const V3 ref = fxAbs(dir.y) < S::fromRatio(9, 10) ? V3{S{}, one, S{}} : V3{one, S{}, S{}};
        V3 u = liquaCross(dir, ref);
        u = u / fxSqrt(u.dot(u));
        const V3 w = liquaCross(dir, u);
        const int64_t n = (e.radius / step).toInt();
        uint32_t added = 0;
        for (int64_t b = -n; b <= n; ++b)
            for (int64_t a = -n; a <= n; ++a) {
                const S da = step * S::fromInt(a), db = step * S::fromInt(b);
                if (e.radius * e.radius < da * da + db * db) continue;
                if (addParticle(e.position + u * da + w * db, e.velocity, e.material, e.temperature)) ++added;
            }
        return added;
    }
    // Removes every particle inside a world box (a drain, or liquid handed over to NEREID); returns the count.
    uint32_t drainBox(V3 lo, V3 hi) {
        return drainIf([&](const V3& w) {
            return !(w.x < lo.x || hi.x < w.x || w.y < lo.y || hi.y < w.y || w.z < lo.z || hi.z < w.z);
        });
    }
    // Open volumes: removes the particles that left limitLo..limitHi (they fell off the world). Returns the count.
    uint32_t removeOutsideLimit() {
        if (!configured_ || !params_.open) return 0;
        const V3 lo = params_.limitLo, hi = params_.limitHi;
        return drainIf([&](const V3& w) {
            return w.x < lo.x || hi.x < w.x || w.y < lo.y || hi.y < w.y || w.z < lo.z || hi.z < w.z;
        });
    }
    // Removes every particle whose world position satisfies inside(pos); highest index first, so the order of
    // the survivors is deterministic. Returns the count.
    template <class F>
    uint32_t drainIf(F&& inside) {
        uint32_t removed = 0;
        for (size_t i = x_.size(); i-- > 0;) {
            if (!inside(worldPosition(i))) continue;
            removeParticle(i);
            ++removed;
        }
        return removed;
    }
    // Replaces all particles (kernel units, as positions()/velocities() return them), for loading saved state.
    // Positions are clamped into the container; false (and no change) for mismatched sizes or bad materials.
    bool setState(const std::vector<V3>& x, const std::vector<V3>& v, const std::vector<uint32_t>& mat,
                  const std::vector<S>& temp) {
        if (!configured_ || v.size() != x.size() || mat.size() != x.size() || temp.size() != x.size() ||
            x.size() > spatial::kMaxGpuQueryEntries) return false;
        for (uint32_t m : mat) if (m >= kLiquaMaxMaterials) return false;
        x_ = x; v_ = v; mat_ = mat; temp_ = temp;
        if (apic_) affine_.assign(x_.size(),{});
        for (auto& k : x_) k = clampToBox(k);   // not the zone: saved particles may sit just past a moved zone
        return true;
    }
    // Takes one substep computed elsewhere (the GPU twin, GpuLiquaSolver::step on this state and bodies): new
    // positions, velocities and temperatures plus the per-body push and moment sums (BasicLiquaSolver::bodyPush /
    // bodyTorquePush). Bit-identical to step() in the deterministic mode. Contacts of that substep are not known
    // (contacts() reads empty). False (and no change) for mismatched sizes.
    bool adoptSubstep(std::vector<V3> x, std::vector<V3> v, std::vector<S> temp, std::span<const V3> pushMoments) {
        if (!configured_ || x.size() != x_.size() || v.size() != x_.size() || temp.size() != x_.size() ||
            pushMoments.size() != bodies_.size() * 2) return false;
        x_ = std::move(x); v_ = std::move(v); temp_ = std::move(temp);
        bodyPush_.resize(bodies_.size()); bodyTorque_.resize(bodies_.size());
        for (size_t b = 0; b < bodies_.size(); ++b) { bodyPush_[b] = pushMoments[b * 2]; bodyTorque_[b] = pushMoments[b * 2 + 1]; }
        contact_.assign(x_.size(), {}); contactBody_.assign(x_.size(), 0);
        return true;
    }
    // Removes particle i (the last particle takes its index; deterministic). Returns false for a bad index.
    bool removeParticle(size_t i) {
        if (i >= x_.size()) return false;
        x_[i] = x_.back(); v_[i] = v_.back(); mat_[i] = mat_.back(); temp_[i] = temp_.back();
        if (apic_) { affine_[i] = affine_.back(); affine_.pop_back(); }
        x_.pop_back(); v_.pop_back(); mat_.pop_back(); temp_.pop_back();
        return true;
    }
    // Fills an axis-aligned world box with particles on the rest lattice. Returns the number added.
    uint32_t fillBox(V3 lo, V3 hi, uint32_t material = 0) { return fillBox(lo, hi, material, params_.ambientTemp); }
    uint32_t fillBox(V3 lo, V3 hi, uint32_t material, S temperature) {
        if (!configured_) return 0;
        const S step = params_.spacing * params_.h;
        uint32_t n = 0;
        const S half = step / 2;
        for (S z = lo.z + half; z < hi.z; z += step)
            for (S y = lo.y + half; y < hi.y; y += step)
                for (S x = lo.x + half; x < hi.x; x += step) {
                    if (!addParticle({x, y, z}, {}, material, temperature)) return n;
                    ++n;
                }
        return n;
    }

    // Static solid geometry (world units). Liquid is kept particleRadius outside it and rests against it.
    // An empty or invalid grid removes the geometry. Returns false for an invalid grid.
    bool setSdf(const BasicLiquaSdf<S>& world) {
        sdf_ = {};
        if (!configured_) return false;
        if (world.values.empty()) return true;
        if (!world.valid()) return false;
        const S invH = S::fromInt(1) / params_.h;
        sdf_.dims = world.dims;
        sdf_.origin = (world.origin - params_.boxLo) * invH;
        sdf_.cell = world.cell * invH;
        sdf_.values.resize(world.values.size());
        for (size_t k = 0; k < world.values.size(); ++k) sdf_.values[k] = world.values[k] * invH;
        sdfInvCell_ = S::fromInt(1) / sdf_.cell;
        return true;
    }
    // Bodies for the next substeps (world units), at most kLiquaMaxBodies; replaces the previous set.
    bool setBodies(const std::vector<BasicLiquaBody<S>>& world) {
        bodies_.clear();
        if (!configured_ || world.size() > kLiquaMaxBodies) return false;
        const S invH = S::fromInt(1) / params_.h;
        for (const auto& b : world) {
            if (b.shape != LiquaShape::Sphere && b.shape != LiquaShape::Box) { bodies_.clear(); return false; }
            BasicLiquaBody<S> k = b;
            k.center = (b.center - params_.boxLo) * invH;
            k.halfExtents = b.halfExtents * invH;
            bodies_.push_back(k);
        }
        bodyPush_.assign(bodies_.size(), {});
        bodyTorque_.assign(bodies_.size(), {});
        return true;
    }
    const std::vector<BasicLiquaBody<S>>& bodies() const { return bodies_; }
    // Signed distance (kernel units) and outward normal of body b at a kernel-unit point. GPU: lqBody.
    bool bodyDistance(const BasicLiquaBody<S>& b, const V3& k, S& dist, V3& normal) const {
        const V3 r = k - b.center;
        if (b.shape == LiquaShape::Sphere) {
            const S len = fxSqrt(r.dot(r));
            if (!(len > S{})) return false;
            dist = len - b.halfExtents.x;
            normal = r / len;
            return true;
        }
        const S l[3] = {r.dot(b.axes[0]), r.dot(b.axes[1]), r.dot(b.axes[2])};
        const S he[3] = {b.halfExtents.x, b.halfExtents.y, b.halfExtents.z};
        S q[3], o[3];
        int best = 0;
        for (int a = 0; a < 3; ++a) {
            q[a] = fxAbs(l[a]) - he[a];
            o[a] = q[a] < S{} ? S{} : q[a];
            if (q[best] < q[a]) best = a;
        }
        const S outside = fxSqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        V3 nl{};
        if (outside > S{}) {
            dist = outside;
            const S sgn[3] = {l[0] < S{} ? -o[0] : o[0], l[1] < S{} ? -o[1] : o[1], l[2] < S{} ? -o[2] : o[2]};
            nl = {sgn[0] / outside, sgn[1] / outside, sgn[2] / outside};
        } else {
            dist = q[best];
            const S one = S::fromInt(1);
            const S sg = l[best] < S{} ? -one : one;
            nl = {best == 0 ? sg : S{}, best == 1 ? sg : S{}, best == 2 ? sg : S{}};
        }
        normal = b.axes[0] * nl.x + b.axes[1] * nl.y + b.axes[2] * nl.z;
        return true;
    }
    // What the liquid did to body b during the last substep: the sum of the position corrections it gave to the
    // particles (kernel units) and their moments about the body centre. bodyImpulse converts to world N*s.
    const BasicVec3<S>& bodyPush(size_t b) const { return bodyPush_[b]; }
    const BasicVec3<S>& bodyTorquePush(size_t b) const { return bodyTorque_[b]; }
    S particleMass() const { const S e = params_.spacing * params_.h; return params_.density * e * e * e; }
    // Linear impulse on body b over the last substep, world N*s: -mass * push * h / dt.
    BasicVec3<S> bodyImpulse(size_t b) const { return bodyPush_[b] * (-(particleMass() * params_.h * c_.invDt)); }
    // Angular impulse about the body centre, world N*m*s.
    BasicVec3<S> bodyAngularImpulse(size_t b) const {
        return bodyTorque_[b] * (-(particleMass() * params_.h * params_.h * c_.invDt));
    }

    // Kernel-unit SDF (relative to the container's low corner), empty when there is none.
    const BasicLiquaSdf<S>& sdf() const { return sdf_; }
    S sdfInvCell() const { return sdfInvCell_; }

    // Distance (kernel units) and outward unit normal of the SDF at a kernel-unit point; false outside the grid,
    // without geometry or where the gradient vanishes. The GPU twin's lqSdf follows this operation by operation.
    bool sampleSdf(const V3& k, S& dist, V3& normal) const {
        if (sdf_.values.empty()) return false;
        const V3 g = (k - sdf_.origin) * sdfInvCell_;
        const S ga[3] = {g.x, g.y, g.z};
        int64_t ia[3];
        S fa[3];
        for (int a = 0; a < 3; ++a) {
            if (ga[a] < S{} || S::fromInt(int64_t(sdf_.dims[a]) - 1) < ga[a]) return false;
            int64_t q = ga[a].floorInt();
            if (q > int64_t(sdf_.dims[a]) - 2) q = int64_t(sdf_.dims[a]) - 2;
            ia[a] = q;
            fa[a] = ga[a] - S::fromInt(q);
        }
        const uint32_t nx = sdf_.dims[0], ny = sdf_.dims[1];
        auto at = [&](int dx, int dy, int dz) {
            return sdf_.values[size_t(ia[0] + dx) + size_t(nx) * (size_t(ia[1] + dy) + size_t(ny) * size_t(ia[2] + dz))];
        };
        const S v000 = at(0, 0, 0), v100 = at(1, 0, 0), v010 = at(0, 1, 0), v110 = at(1, 1, 0);
        const S v001 = at(0, 0, 1), v101 = at(1, 0, 1), v011 = at(0, 1, 1), v111 = at(1, 1, 1);
        auto lerp = [](S a, S b, S f) { return a + (b - a) * f; };
        const S fx = fa[0], fy = fa[1], fz = fa[2];
        const S c0 = lerp(lerp(v000, v100, fx), lerp(v010, v110, fx), fy);
        const S c1 = lerp(lerp(v001, v101, fx), lerp(v011, v111, fx), fy);
        dist = lerp(c0, c1, fz);
        const V3 grad{lerp(lerp(v100 - v000, v110 - v010, fy), lerp(v101 - v001, v111 - v011, fy), fz),
                      lerp(lerp(v010 - v000, v110 - v100, fx), lerp(v011 - v001, v111 - v101, fx), fz),
                      lerp(lerp(v001 - v000, v101 - v100, fx), lerp(v011 - v010, v111 - v110, fx), fy)};
        const S len = fxSqrt(grad.dot(grad));
        if (!(len > S{})) return false;
        normal = grad / len;
        return true;
    }

    size_t size() const { return x_.size(); }
    // Kernel-unit state (relative to the container's low corner) for tests, the GPU twin and renderers.
    const std::vector<V3>& positions() const { return x_; }
    const std::vector<V3>& velocities() const { return v_; }
    std::vector<V3>& mutablePositions() { return x_; }
    std::vector<V3>& mutableVelocities() { return v_; }
    V3 worldPosition(size_t i) const { return params_.boxLo + x_[i] * params_.h; }
    V3 worldVelocity(size_t i) const { return v_[i] * params_.h; }
    const std::vector<uint32_t>& materials() const { return mat_; }
    const std::vector<S>& temperatures() const { return temp_; }
    std::vector<S>& mutableTemperatures() { return temp_; }
    bool frozen(size_t i) const {
        const auto& m = params_.materials[mat_[i]];
        return m.solidifies && temp_[i] < m.solidTemp;
    }
    // XSPH coefficient of particle i at its temperature. GPU: lqViscosity.
    S viscosityOf(size_t i) const {
        const auto& m = params_.materials[mat_[i]];
        if (!(m.coldTemp < m.hotTemp)) return m.viscosity;
        S t = (m.hotTemp - temp_[i]) / (m.hotTemp - m.coldTemp);
        t = liquaClamp(t, S{}, S::fromInt(1));
        return m.viscosity + (m.viscosityCold - m.viscosity) * t;
    }
    // Density ratio rho / rho0 of each particle from the last constraint pass (diagnostics).
    const std::vector<S>& densityRatio() const { return density_; }
    const std::vector<uint32_t>& neighborRows() const { return rows_; }

    // One substep: predict, neighbour lists, density constraint iterations, velocity update, XSPH viscosity.
    void step() {
        if (!configured_ || x_.empty()) return;
        const size_t n = x_.size();
        p_.resize(n); lambda_.resize(n); bgrad_.resize(n); visc_.resize(n); tnew_.resize(n); phi_.resize(n); contact_.assign(n, {}); contactBody_.assign(n, 0); delta_.resize(n); vtmp_.resize(n); density_.resize(n);
        for (size_t i = 0; i < n; ++i) predict(i);
        buildNeighbors();
        for (int it = 0; it < params_.iterations; ++it) {
            for (size_t i = 0; i < n; ++i) lambdaPass(i);
            for (size_t i = 0; i < n; ++i) deltaPass(i);
            for (size_t i = 0; i < n; ++i) applyPass(i);
        }
        for (size_t i = 0; i < n; ++i) velocityPass(i);
        for (size_t i = 0; i < n; ++i) viscosityPass(i);
        for (size_t i = 0; i < n; ++i) heatPass(i);
        for (size_t i = 0; i < n; ++i) materialPass(i);
        for (size_t b = 0; b < bodies_.size(); ++b) bodyPass(b);
    }
    // Per-particle body contact of the last substep: summed push (kernel units) and body index + 1 (0: none).
    const std::vector<V3>& contacts() const { return contact_; }
    const std::vector<uint32_t>& contactBodies() const { return contactBody_; }

    // Value bits of the whole state (positions and velocities), for replays and checksums.
    uint64_t hash() const {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) { for (int b = 0; b < 8; ++b) { h ^= (v >> (b * 8)) & 0xffu; h *= 1099511628211ull; } };
        mix(x_.size());
        for (size_t i = 0; i < x_.size(); ++i) {
            mix(x_[i].x.bits()); mix(x_[i].y.bits()); mix(x_[i].z.bits());
            mix(v_[i].x.bits()); mix(v_[i].y.bits()); mix(v_[i].z.bits());
            mix(temp_[i].bits()); mix(mat_[i]);
            if (apic_) for (S c : affine_[i]) mix(c.bits());
        }
        return h;
    }

    // Neighbour grid parameters for the current particle count (shared with the GPU twin).
    spatial::GpuNeighborParams neighborParams() const { return neighborParamsFor(x_.size()); }
    // The same for `count` particles (GPU buffers reserved ahead of emitters). Open volumes use the hashed grid:
    // a table of at least twice the count (power of two, >= 1024); the lists do not depend on the table size.
    spatial::GpuNeighborParams neighborParamsFor(size_t count) const {
        spatial::GpuNeighborParams g{};
        if (params_.open) {
            uint32_t table = 1024;
            while (table < spatial::kGpuNeighborMaxCells / 2 && table < count * 2) table *= 2;
            g.origin = {0, 0, 0, 1};
            g.dims = {table, 1, 1, table};
            g.info = {uint32_t(count), uint32_t(kLiquaGridRadius), uint32_t(kLiquaGridRadius), params_.maxNeighbors};
            return g;
        }
        g.origin = {0, 0, 0, 0};
        g.dims = {c_.gridDims[0], c_.gridDims[1], c_.gridDims[2], c_.gridDims[0] * c_.gridDims[1] * c_.gridDims[2]};
        g.info = {uint32_t(count), uint32_t(kLiquaGridRadius), uint32_t(kLiquaGridRadius), params_.maxNeighbors};
        return g;
    }
    static std::array<int32_t, 4> gridPoint(const V3& k) {
        const S q = S::fromInt(kLiquaGridScale);
        return {int32_t((k.x * q).floorInt()), int32_t((k.y * q).floorInt()), int32_t((k.z * q).floorInt()), 0};
    }

    // Passes, public so the GPU twin's tests can compare intermediate buffers.
    const std::vector<V3>& predicted() const { return p_; }
    const std::vector<S>& lambdas() const { return lambda_; }

private:
    V3 clampToBox(V3 k) const {
        return {liquaClamp(k.x, c_.lo.x, c_.hi.x), liquaClamp(k.y, c_.lo.y, c_.hi.y), liquaClamp(k.z, c_.lo.z, c_.hi.z)};
    }
    V3 clampBox(V3 k) const {
        k = clampToBox(k);
        if (S{} < c_.zoneR) {   // particle zone: hard floor, and the side below the rim (GPU twin: kZoneClamp)
            const S zb = c_.zoneBottom + params_.particleRadius;
            if (k.y < zb) k.y = zb;
            if (k.y < c_.zoneTop) {
                const S dx = k.x - c_.zoneX, dz = k.z - c_.zoneZ;
                const S r2 = dx * dx + dz * dz;
                const S lim = c_.zoneR - params_.particleRadius;
                if (lim * lim < r2) {
                    const S f = lim / fxSqrt(r2);
                    k.x = c_.zoneX + dx * f;
                    k.z = c_.zoneZ + dz * f;
                }
            }
        }
        return k;
    }
    // Wall density phi and its gradient (sum of phi'(delta) * inward normal) from one boundary at distance delta.
    void addBoundary(S delta, const V3& n, S& phi, V3& grad) const {
        const S one = S::fromInt(1);
        if (!(delta < one)) return;
        if (delta < S{}) delta = S{};
        const S scaled = delta * S::fromInt(kLiquaBoundarySamples);
        int64_t k = scaled.floorInt();
        if (k > kLiquaBoundarySamples - 1) k = kLiquaBoundarySamples - 1;
        const S f = scaled - S::fromInt(k);
        const S t0 = c_.boundary[size_t(k)];
        const S dt = c_.boundary[size_t(k) + 1] - t0;
        phi += t0 + dt * f;
        grad += n * (dt * S::fromInt(kLiquaBoundarySamples));
    }
    // All boundaries in a fixed order: walls x-, x+, y-, y+, z-, z+ (or the zone's floor and side), then the SDF.
    void boundaries(const V3& k, S& phi, V3& grad) const {
        const S one = S::fromInt(1), zero{};
        if (!params_.open) {
            addBoundary(k.x, {one, zero, zero}, phi, grad);
            addBoundary(c_.size.x - k.x, {-one, zero, zero}, phi, grad);
            addBoundary(k.y, {zero, one, zero}, phi, grad);
            addBoundary(c_.size.y - k.y, {zero, -one, zero}, phi, grad);
            addBoundary(k.z, {zero, zero, one}, phi, grad);
            addBoundary(c_.size.z - k.z, {zero, zero, -one}, phi, grad);
        } else if (zero < c_.zoneR) {
            addBoundary(k.y - c_.zoneBottom, {zero, one, zero}, phi, grad);
            if (k.y < c_.zoneTop) {
                const S dx = k.x - c_.zoneX, dz = k.z - c_.zoneZ;
                const S r2 = dx * dx + dz * dz;
                if (zero < r2) {
                    const S r = fxSqrt(r2);
                    if (zero < r) addBoundary(c_.zoneR - r, {-(dx / r), zero, -(dz / r)}, phi, grad);
                }
            }
        }
        S d;
        V3 n;
        if (sampleSdf(k, d, n)) addBoundary(d, n, phi, grad);
    }
    void predict(size_t i) {
        if (frozen(i)) { v_[i] = {}; p_[i] = x_[i]; return; }
        v_[i] += c_.gravityDt;
        p_[i] = clampBox(x_[i] + v_[i] * params_.dt);
    }
    void buildNeighbors() {
        points_.resize(p_.size());
        for (size_t i = 0; i < p_.size(); ++i) points_[i] = gridPoint(p_[i]);
        spatial::gpuNeighborReferenceInto(points_, neighborParams(), rows_, neighborScratch_);
        pairW_.resize(p_.size() * params_.maxNeighbors);
        pairG_.resize(p_.size() * params_.maxNeighbors);
    }
    template <class F>
    void forNeighbors(size_t i, F&& f) const {
        const uint32_t stride = params_.maxNeighbors + 1;
        const uint32_t* row = rows_.data() + i * stride;
        const uint32_t count = row[0] < params_.maxNeighbors ? row[0] : params_.maxNeighbors;
        for (uint32_t k = 0; k < count; ++k) f(row[1 + k]);
    }
    // Same walk with the slot index into the per-pair caches (pairW_ / pairG_): passes that read the same
    // positions reuse the kernel values instead of recomputing them (identical results, fewer sqrt/div).
    template <class F>
    void forNeighborSlots(size_t i, F&& f) const {
        const uint32_t stride = params_.maxNeighbors + 1;
        const uint32_t* row = rows_.data() + i * stride;
        const uint32_t count = row[0] < params_.maxNeighbors ? row[0] : params_.maxNeighbors;
        const size_t base = i * params_.maxNeighbors;
        for (uint32_t k = 0; k < count; ++k) f(row[1 + k], base + k);
    }
    void lambdaPass(size_t i) {
        const V3 pi = p_[i];
        S rho = S::fromInt(1); // self term poly6(0)
        V3 gradI{};
        S sumGrad2{};
        forNeighborSlots(i, [&](uint32_t j, size_t slot) {
            const V3 d = pi - p_[j];
            const S r2 = d.dot(d);
            const S w = liquaPoly6(r2);
            const S sp = liquaSpikyOverR(r2, c_.kg);
            pairW_[slot] = w;
            pairG_[slot] = sp;
            rho += w;
            const V3 g = d * (sp * c_.invD0);
            gradI += g;
            sumGrad2 += g.dot(g);
        });
        S phi{};
        V3 bgrad{};
        boundaries(pi, phi, bgrad);
        rho += phi;
        phi_[i] = phi;
        bgrad = bgrad * c_.invD0;          // gradient of the boundary part of C_i
        bgrad_[i] = bgrad;
        gradI = gradI - bgrad;             // gradI holds minus the gradient (see g above)
        const S ratio = rho * c_.invD0;
        density_[i] = ratio;
        S cst = ratio - S::fromInt(1);
        const S coh = -params_.materials[mat_[i]].cohesion;
        if (cst < coh) cst = coh;
        sumGrad2 += gradI.dot(gradI);
        lambda_[i] = -cst / (sumGrad2 + params_.relaxation);
    }
    void deltaPass(size_t i) {
        const V3 pi = p_[i];
        const S li = lambda_[i];
        V3 acc{};
        forNeighborSlots(i, [&](uint32_t j, size_t slot) {   // p_ unchanged since lambdaPass: cached kernels
            const V3 d = pi - p_[j];
            const S w = pairW_[slot] * c_.invWdq;
            const S w2 = w * w;
            const S scorr = -(params_.tensileK * (w2 * w2));
            acc += d * ((li + lambda_[j] + scorr) * pairG_[slot]);
        });
        delta_[i] = acc * (-c_.invD0) + bgrad_[i] * li;
    }
    void applyPass(size_t i) {
        V3 q = p_[i] + delta_[i];
        S d;
        V3 nrm;
        if (sampleSdf(q, d, nrm) && d < params_.particleRadius) q += nrm * (params_.particleRadius - d);
        for (size_t b = 0; b < bodies_.size(); ++b) {
            if (!bodyDistance(bodies_[b], q, d, nrm) || !(d < params_.particleRadius)) continue;
            const V3 push = nrm * (params_.particleRadius - d);
            q += push;
            if (contactBody_[i] == 0) contactBody_[i] = uint32_t(b + 1);
            if (contactBody_[i] == uint32_t(b + 1)) contact_[i] += push;
        }
        p_[i] = clampBox(q);
    }
    void bodyPass(size_t b) {
        V3 push{}, torque{};
        for (size_t i = 0; i < p_.size(); ++i) {
            if (contactBody_[i] != uint32_t(b + 1)) continue;
            push += contact_[i];
            torque += liquaCross(p_[i] - bodies_[b].center, contact_[i]);
        }
        bodyPush_[b] = push;
        bodyTorque_[b] = torque;
    }
    void velocityPass(size_t i) {
        if (frozen(i)) { p_[i] = x_[i]; vtmp_[i] = {}; visc_[i] = S{}; return; }
        vtmp_[i] = (p_[i] - x_[i]) * c_.invDt;
        visc_[i] = viscosityOf(i);
    }
    void viscosityPass(size_t i) {
        const V3 pi = p_[i];
        const V3 vi = vtmp_[i];
        V3 acc{};
        forNeighborSlots(i, [&](uint32_t j, size_t slot) {
            const V3 d = pi - p_[j];
            const S w = liquaPoly6(d.dot(d));
            pairW_[slot] = w;              // heatPass reads the same final positions
            acc += (vtmp_[j] - vi) * w;
        });
        acc = acc - vi * phi_[i];          // solids are resting neighbours: viscous drag at walls (no slip)
        v_[i] = vi + acc * (visc_[i] * c_.invD0);
        x_[i] = pi;
    }
    void heatPass(size_t i) {
        const auto& m = params_.materials[mat_[i]];
        const S ti = temp_[i];
        S acc{};
        forNeighborSlots(i, [&](uint32_t j, size_t slot) { acc += (temp_[j] - ti) * pairW_[slot]; });
        tnew_[i] = ti + acc * (m.diffusion * c_.invD0) - m.coolRate * params_.dt * (ti - params_.ambientTemp);
    }
    void materialPass(size_t i) {
        temp_[i] = tnew_[i];
        const auto& m = params_.materials[mat_[i]];
        if (frozen(i)) { v_[i] = {}; return; }
        if (S{} < m.yieldSpeed && v_[i].dot(v_[i]) < m.yieldSpeed * m.yieldSpeed) v_[i] = {};
    }

    BasicLiquaParams<S> params_{};
    BasicLiquaConstants<S> c_{};
    bool configured_ = false;
    bool apic_ = false;
    std::vector<Affine> affine_;
    std::vector<V3> x_, v_, p_, delta_, vtmp_, bgrad_;
    BasicLiquaSdf<S> sdf_{};
    S sdfInvCell_{};
    std::vector<BasicLiquaBody<S>> bodies_;
    std::vector<V3> contact_, bodyPush_, bodyTorque_;
    std::vector<uint32_t> contactBody_;
    std::vector<S> lambda_, density_, visc_, tnew_, temp_, phi_;
    std::vector<S> pairW_, pairG_;   // per neighbour slot: poly6 and spiky/r of the current pass positions
    std::vector<uint32_t> mat_;
    std::vector<std::array<int32_t, 4>> points_;
    spatial::GpuNeighborScratch neighborScratch_;
    std::vector<uint32_t> rows_;
};

using LiquaParams = BasicLiquaParams<Real>;
using LiquaSolver = BasicLiquaSolver<Real>;

} // namespace aiverse::fluid
