// Formations (NAV stage 2d): slot offsets for a group and the slots' world positions. Moved, bit-identical:
//  - formationOffsets: from engine/game (MechGroups.cpp shapeOffsets: line, box, wedge, loose);
//  - formationMarchFrame / formationSlot: from engine/game (a group ordered to a point keeps its shape, facing the
//    march direction from its centroid);
//  - formationSlot3D: from the bots library (VolumeNav.h: 3D slots rotated by the leader's yaw and pitch).
// Offsets live in formation space: x to the right of the march direction, z behind the front rank (3D: y up, z
// forward in the leader frame). Fixed point; the square root of the box width is an exact integer ceil(sqrt(n)).
// GPU twin: GpuNavGroups.h (kernel Slots).
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"

namespace aiverse::nav {

enum FormationShape : int { kFormationLine = 0, kFormationBox = 1, kFormationWedge = 2, kFormationLoose = 3 };

// ceil(sqrt(n)) for n >= 0 (the box width; equal to std::ceil(std::sqrt(double(n))) for every int n).
inline int formationColumns(int n) {
    int c = 0;
    while (int64_t(c) * c < n) ++c;
    return c;
}

// Offset of member i of n (shape: line 0, box 1, wedge 2, loose 3 = box with doubled spacing).
inline Vec3 formationOffset(int shape, int i, int n, Fixed spacing) {
    if (shape == kFormationWedge) {   // wedge: 1, 3, 5, ... per rank
        int row = 0;
        while ((row + 1) * (row + 1) <= i) ++row;   // ranks before `row` hold row^2 members
        const int inRow = i - row * row;
        return {spacing * (inRow - row), Fixed{}, spacing * row};
    }
    const int cols = shape == kFormationLine ? n : std::max(1, formationColumns(n));
    if (shape == kFormationLoose) spacing = spacing * 2;
    const int r = i / cols, c = i % cols;
    const int inRow = std::min(cols, n - r * cols);
    return {spacing * (2 * c - (inRow - 1)) / 2, Fixed{}, spacing * r};
}

inline std::vector<Vec3> formationOffsets(int shape, int n, Fixed spacing) {
    std::vector<Vec3> out;
    for (int i = 0; i < n; ++i) out.push_back(formationOffset(shape, i, n, spacing));
    return out;
}

// March frame: dir = normalised ground-projected (target - centroid) (the caller projects onto its ground; +z when
// zero), right = (-dir.z, 0, dir.x).
struct FormationFrame { Vec3 dir, right; };
inline FormationFrame formationMarchFrame(Vec3 groundDelta) {
    Vec3 dir = groundDelta;
    const Fixed dl = dir.length();
    dir = dl.raw > 0 ? dir / dl : Vec3{Fixed{}, Fixed{}, Fixed::fromInt(1)};
    return {dir, Vec3{-dir.z, Fixed{}, dir.x}};
}
// Slot of offset `off` around `target` in frame f (not flattened: the caller projects onto its ground).
inline Vec3 formationSlot(Vec3 target, const FormationFrame& f, Vec3 off) { return target + f.right * off.x - f.dir * off.z; }

// Formation slot `offset` (x right, y up, z forward in the leader frame) rotated by leader yaw (turns about +Y) and pitch.
inline Vec3 formationSlot3D(Vec3 leader, Fixed yawTurns, Fixed pitchTurns, Vec3 offset) {
    auto cy = fxCosTurns(yawTurns), sy = fxSinTurns(yawTurns), cp = fxCosTurns(pitchTurns), sp = fxSinTurns(pitchTurns);
    Vec3 p{offset.x, offset.y * cp + offset.z * sp, offset.z * cp - offset.y * sp};   // pitch about local x (nose up = positive)
    return leader + Vec3{p.x * cy + p.z * sy, p.y, p.z * cy - p.x * sy};
}

} // namespace aiverse::nav
