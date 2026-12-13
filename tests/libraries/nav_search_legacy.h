// Verbatim copies of the code moved into NAV (engine/nav) (for bit-identity tests):
// ORCA from engine/game/Avoidance.cpp and the grid line test / string pulling
// from engine/game/MapGrid.cpp at main 5050a77e. Only the enclosing namespace,
// the kHalf constant, `inline` and the line test's member calls (now callbacks) differ.
#pragma once
#include "engine/core/Fixed.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace aiverse::legacy46 {
inline const Fixed kOne = Fixed::fromInt(1);
inline const Fixed kHalf = Fixed::fromRatio(1, 2);
namespace orca {
struct Line { Vec2 point, dir; };

const Fixed kEps = Fixed::fromRaw(16);

inline Fixed det(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
inline Vec2 normalize(Vec2 v) { Fixed l = v.length(); return l.raw > 0 ? v / l : Vec2{}; }

inline bool lp1(const std::vector<Line>& lines, size_t i, Fixed radius, Vec2 opt, bool dirOpt, Vec2& result) {
    const Line& L = lines[i];
    Fixed dot = L.point.dot(L.dir);
    Fixed disc = dot * dot + radius * radius - L.point.lengthSq();
    if (disc.raw < 0) return false;
    Fixed sq = fxSqrt(disc);
    Fixed tLeft = -dot - sq, tRight = -dot + sq;
    for (size_t j = 0; j < i; ++j) {
        Fixed den = det(L.dir, lines[j].dir);
        Fixed num = det(lines[j].dir, L.point - lines[j].point);
        if (fxAbs(den) <= kEps) {
            if (num.raw < 0) return false;
            continue;
        }
        Fixed t = num / den;
        if (den.raw >= 0) tRight = fxMin(tRight, t); else tLeft = fxMax(tLeft, t);
        if (tLeft > tRight) return false;
    }
    if (dirOpt) result = L.point + L.dir * (opt.dot(L.dir).raw > 0 ? tRight : tLeft);
    else result = L.point + L.dir * fxClamp(L.dir.dot(opt - L.point), tLeft, tRight);
    return true;
}

inline size_t lp2(const std::vector<Line>& lines, Fixed radius, Vec2 opt, bool dirOpt, Vec2& result) {
    if (dirOpt) result = opt * radius;
    else if (opt.lengthSq() > radius * radius) result = normalize(opt) * radius;
    else result = opt;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (det(lines[i].dir, lines[i].point - result).raw > 0) {
            Vec2 keep = result;
            if (!lp1(lines, i, radius, opt, dirOpt, result)) { result = keep; return i; }
        }
    }
    return lines.size();
}

inline void lp3(const std::vector<Line>& lines, size_t begin, Fixed radius, Vec2& result) {
    Fixed distance{};
    for (size_t i = begin; i < lines.size(); ++i) {
        if (det(lines[i].dir, lines[i].point - result) <= distance) continue;
        std::vector<Line> proj;
        for (size_t j = 0; j < i; ++j) {
            Line l;
            Fixed d = det(lines[i].dir, lines[j].dir);
            if (fxAbs(d) <= kEps) {
                if (lines[i].dir.dot(lines[j].dir).raw > 0) continue;
                l.point = (lines[i].point + lines[j].point) * kHalf;
            } else {
                l.point = lines[i].point + lines[i].dir * (det(lines[j].dir, lines[i].point - lines[j].point) / d);
            }
            l.dir = normalize(lines[j].dir - lines[i].dir);
            proj.push_back(l);
        }
        Vec2 keep = result;
        if (lp2(proj, radius, Vec2{-lines[i].dir.y, lines[i].dir.x}, true, result) < proj.size()) result = keep;
        distance = det(lines[i].dir, lines[i].point - result);
    }
}

// ORCA half-plane for agent A against B (RVO2 computeNewVelocity, agent part).
inline Line orcaLine(Vec2 pa, Vec2 va, Fixed ra, Vec2 pb, Vec2 vb, Fixed rb, Fixed invTH, Fixed invDt, Fixed responsibility) {
    Vec2 relPos = pb - pa, relVel = va - vb;
    Fixed distSq = relPos.lengthSq(), r = ra + rb, rSq = r * r;
    Line line;
    Vec2 u;
    if (distSq > rSq) {
        Vec2 w = relVel - relPos * invTH;
        Fixed wLenSq = w.lengthSq(), dot1 = w.dot(relPos);
        if (dot1.raw < 0 && dot1 * dot1 > rSq * wLenSq) {
            Fixed wLen = fxSqrt(wLenSq);
            Vec2 unitW = wLen.raw > 0 ? w / wLen : Vec2{Fixed::fromInt(1), Fixed{}};
            line.dir = {unitW.y, -unitW.x};
            u = unitW * (r * invTH - wLen);
        } else {
            Fixed leg = fxSqrt(distSq - rSq);
            if (det(relPos, w).raw > 0) line.dir = Vec2{relPos.x * leg - relPos.y * r, relPos.x * r + relPos.y * leg} / distSq;
            else line.dir = Vec2{-(relPos.x * leg + relPos.y * r), -(-relPos.x * r + relPos.y * leg)} / distSq;
            Fixed dot2 = relVel.dot(line.dir);
            u = line.dir * dot2 - relVel;
        }
    } else {
        // already overlapping: resolve within one time step
        Vec2 w = relVel - relPos * invDt;
        Fixed wLen = w.length();
        Vec2 unitW = wLen.raw > 0 ? w / wLen : Vec2{Fixed::fromInt(1), Fixed{}};
        line.dir = {unitW.y, -unitW.x};
        u = unitW * (r * invDt - wLen);
    }
    line.point = va + u * responsibility;
    return line;
}
} // namespace orca

// MapGrid::lineWalkable with passable / lineOk / canStep as callbacks.
template<class P,class L,class S>
bool lineWalkable(int x0, int y0, int x1, int y1, P&& passable, L&& lineOk, S&& canStep) {
    // Supercover-ish Bresenham: also test the side cells on diagonal steps so paths do not clip corners.
    int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy, x = x0, y = y0;
    if (!passable(x, y)) return false;
    for (;;) {
        if (!lineOk(x, y)) return false;
        if (x == x1 && y == y1) return true;
        int e2 = 2 * err;
        int nx = x, ny = y;
        if (e2 > -dy) { err -= dy; nx += sx; }
        if (e2 < dx) { err += dx; ny += sy; }
        // diagonal: every continuous route through the 2x2 block must be legal (cliff corners)
        if (nx != x && ny != y && (!canStep(x, y, nx, y) || !canStep(x, y, x, ny) ||
                                   !canStep(nx, y, nx, ny) || !canStep(x, ny, nx, ny))) return false;
        if (!canStep(x, y, nx, ny)) return false;
        x = nx; y = ny;
    }
}

// MapGrid::findPath's string-pulling loop over abstract points.
template<class Visible>
std::vector<size_t> stringPull(size_t count, size_t window, Visible&& visible) {
    std::vector<size_t> pts;
    size_t i = 0;
    while (i + 1 < count) {
        size_t j = std::min(count - 1, i + window);
        while (j > i + 1 && !visible(i, j)) --j;
        pts.push_back(j);
        i = j;
    }
    return pts;
}
} // namespace aiverse::legacy46
