// Route geometry and data parsing (RoutesData.h), all in fixed point so every peer walks identical lines.
#include "RoutesData.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {

namespace {
[[noreturn]] void fail(int index, const std::string& msg) { throw std::runtime_error("map route " + std::to_string(index) + ": " + msg); }

bool readVec2(const Json& j, Vec2& out) {
    if (!j.isArray() || j.size() < 2 || !j[size_t(0)].isNumber() || !j[size_t(1)].isNumber()) return false;
    out = {j[size_t(0)].fx(), j[size_t(1)].fx()};
    return true;
}
Json vec2Json(Vec2 v) { Json a = Json::array(); a.push(Json::number(v.x)); a.push(Json::number(v.y)); return a; }

Vec2 normalized(Vec2 v) {
    const Real l = v.length();
    return l > Real{} ? v / l : Vec2{};
}

// Catmull-Rom (GemsV1 p.266): t = step / stepCount
Vec2 catmullRom(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, int step, int steps) {
    const Real t = Real::fromInt(step) / steps, t2 = t * t, t3 = t2 * t;
    const Real h = Real::fromRatio(1, 2), a15 = Real::fromRatio(3, 2), a25 = Real::fromRatio(5, 2);
    const Real c0 = -h * t3 + t2 - h * t;
    const Real c1 = a15 * t3 - a25 * t2 + Real::fromInt(1);
    const Real c2 = -a15 * t3 + t2 * 2 + h * t;
    const Real c3 = h * t3 - h * t2;
    return p0 * c0 + p1 * c1 + p2 * c2 + p3 * c3;
}

// Open Catmull-Rom through the nodes: slices + 1 points per segment, end points doubled
std::vector<Vec2> newCatmullRom(const std::vector<Vec2>& nodes, int slices) {
    std::vector<Vec2> out;
    if (nodes.size() < 2) return out;
    out.push_back(nodes[0]);
    const size_t last = nodes.size() - 1;
    const int steps = slices + 1;
    for (size_t cur = 0; cur < last; ++cur) {
        const size_t prev = cur == 0 ? cur : cur - 1, end = cur + 1, next = end == last ? end : end + 1;
        for (int s = 1; s <= steps; ++s) out.push_back(catmullRom(nodes[prev], nodes[cur], nodes[end], nodes[next], s, steps));
    }
    return out;
}

Vec2 moveTowards(Vec2 from, Vec2 to, Real step) {
    const Vec2 d = to - from;
    const Real l = d.length();
    if (l <= step || l == Real{}) return to;
    return from + d * (step / l);
}

// End trimming (the rule existing route data was authored against): at the start the moved node survives only when nodes
// within `off` were dropped; at the end the moved node is always dropped again.
void trimEnds(std::vector<Vec2>& list, Real off) {
    if (list.size() < 2 || (list.front() - list.back()).length() <= off * 4) return;
    const Real sq = off * off;
    {
        const Vec2 first = list[0];
        size_t last = 0;
        for (size_t i = 1; i < list.size(); ++i) {
            const Vec2 next = list[i];
            if ((next - first).lengthSq() <= sq) { last = i; list.erase(list.begin() + ptrdiff_t(i)); --i; }
            else { list[last] = moveTowards(first, next, off); break; }
        }
        list.erase(list.begin());
    }
    if (list.empty()) return;
    {
        const Vec2 first = list.back();
        size_t last = list.size() - 1;
        for (size_t i = list.size() - 1; i-- > 0;) {
            const Vec2 next = list[i];
            if ((next - first).lengthSq() <= sq) { last = i; list.erase(list.begin() + ptrdiff_t(i)); }
            else { list[last] = moveTowards(first, next, off); break; }
        }
        list.pop_back();
    }
}

// Column offset of a line at an inner control point; right of a forward (dx, dz) is (-dz, dx).
Vec2 columnOffset(Vec2 cur, Vec2 prev, Vec2 next, Real value, int line, Real colWidth) {
    auto right = [](Vec2 f) { return normalized(Vec2{-f.y, f.x}); };
    const Vec2 r1 = right(cur - prev), r2 = right(next - cur);
    Vec2 mid = normalized(r1 + r2);          // Quaternion.Lerp(rotPrev, rotNext, 0.5) * right
    if (mid.x == Real{} && mid.y == Real{}) mid = r1;
    Real index = Real::fromRatio(1, 2);
    if (line > 1) index = line % 2 == 0 ? Real::fromRatio(1, 2) + Real::fromRatio(line, 2) : Real::fromRatio(line, 2);
    Vec2 off = mid * (colWidth * index) + mid * value;
    if (line % 2 == 0) off = Vec2{} - off;
    return off;
}
} // namespace

void loadRouteRules(const Json& lanes, RouteRules& r) {
    if (const Json& j = lanes["routes"]; !j.isNull()) {
        if (!j.isObject()) throw std::runtime_error("rules lanes.routes: expected an object");
        r.lines = std::clamp<int>(int(j.getInt("lines", r.lines)), 1, 8);
        r.columnPadding = j.getFx("columnPadding", r.columnPadding);
        r.flyColumnPadding = j.getFx("flyColumnPadding", r.flyColumnPadding);
        r.trim = fxMax(Real{}, j.getFx("trim", r.trim));
        r.smooth = std::clamp<int>(int(j.getInt("smooth", r.smooth)), 0, 64);
        r.inOut = fxMax(Real{}, j.getFx("inOut", r.inOut));
        r.jitter = fxMax(Real{}, j.getFx("jitter", r.jitter));
        r.fade = fxMax(Real{}, j.getFx("fade", r.fade));
        r.coverageStep = j.getFx("coverageStep", r.coverageStep);
        if (r.coverageStep <= Real{}) throw std::runtime_error("rules lanes.routes.coverageStep: must be > 0");
    }
    if (const Json& j = lanes["groups"]; !j.isNull()) {
        const bool isBool = j.type() == Json::Type::Bool;
        if (!isBool && !j.isObject()) throw std::runtime_error("rules lanes.groups: expected an object or true");
        r.groups = j.isObject() ? j.getBool("enabled", true) : j.boolean(false);
        if (j.isObject()) {
            r.rowSpacing = j.getFx("rowSpacing", r.rowSpacing);
            r.flyRowSpacing = j.getFx("flyRowSpacing", r.flyRowSpacing);
            r.flyAll = j.getBool("flyAll", r.flyAll);
            r.flySingle = j.getBool("flySingle", r.flySingle);
            if (r.rowSpacing <= Real{} || r.flyRowSpacing <= Real{}) throw std::runtime_error("rules lanes.groups: rowSpacing must be > 0");
        }
    }
}

RouteDef parseRoute(const Json& j, int index) {
    RouteDef r;
    if (!j.isObject()) fail(index, "expected an object");
    r.from = j.getStr("from");
    r.to = j.getStr("to");
    if (r.from.empty() || r.to.empty()) fail(index, "needs \"from\" and \"to\" (entity ids)");
    if (r.from == r.to) fail(index, "\"from\" and \"to\" are the same entity");
    const Json& pts = j["points"];
    for (size_t i = 0; i < pts.size(); ++i) {
        const Json& p = pts[i];
        Vec2 v;
        std::array<Real, 8> off{};
        uint32_t zone = 0;
        Real slow{};
        if (p.isObject()) {
            if (!readVec2(p["at"], v)) fail(index, "point " + std::to_string(i) + ": \"at\" must be [x, z]");
            const Json& o = p["offsets"];
            if (!o.isNull() && !o.isArray()) fail(index, "point " + std::to_string(i) + ": \"offsets\" must be an array of numbers");
            for (size_t k = 0; k < o.size() && k < 8; ++k) off[k] = o[k].fx();
            zone = uint32_t(std::max<int64_t>(0, p.getInt("zone", 0)));
            slow = p.getFx("slowdown");
        } else if (!readVec2(p, v)) fail(index, "point " + std::to_string(i) + ": expected [x, z] or {\"at\": [x, z], ...}");
        r.points.push_back(v);
        r.offsets.push_back(off);
        r.zones.push_back(zone);
        r.slowdown.push_back(slow);
    }
    if (r.points.size() < 2) fail(index, "needs at least 2 points");
    for (size_t k = 0; k < j["lines"].size(); ++k) {
        const Json& ln = j["lines"][k];
        std::vector<Vec2> nodes;
        for (size_t i = 0; i < ln.size(); ++i) {
            Vec2 v;
            if (!readVec2(ln[i], v)) fail(index, "line " + std::to_string(k) + " node " + std::to_string(i) + ": expected [x, z]");
            nodes.push_back(v);
        }
        r.lines.push_back(std::move(nodes));
    }
    for (auto& b : j["blockers"].items()) r.blockers.push_back(b.str());
    for (auto& c : j["towersCoverage"].items()) {
        if (!c.isObject() || c.getStr("point").empty()) fail(index, "towersCoverage entries need \"point\" (entity id) and \"distances\"");
        std::vector<Real> d;
        for (auto& v : c["distances"].items()) d.push_back(v.fx());
        if (d.size() > 21) fail(index, "towersCoverage: at most 21 distances");
        r.coverage.push_back({c.getStr("point"), std::move(d)});
    }
    r.flying = j.getBool("flying", false);
    return r;
}

Json routeToJson(const RouteDef& r) {
    Json j = Json::object();
    j.set("from", Json::string(r.from));
    j.set("to", Json::string(r.to));
    Json pts = Json::array();
    for (size_t i = 0; i < r.points.size(); ++i) {
        const bool plain = (i >= r.offsets.size() || std::all_of(r.offsets[i].begin(), r.offsets[i].end(), [](Real f) { return f == Real{}; })) &&
                           (i >= r.zones.size() || r.zones[i] == 0) && (i >= r.slowdown.size() || r.slowdown[i] == Real{});
        if (plain) { pts.push(vec2Json(r.points[i])); continue; }
        Json p = Json::object();
        p.set("at", vec2Json(r.points[i]));
        Json o = Json::array();
        for (Real f : r.offsets[i]) o.push(Json::number(f));
        p.set("offsets", o);
        if (r.zones[i]) p.set("zone", Json::number(int64_t(r.zones[i])));
        if (q16(r.slowdown[i])) p.set("slowdown", Json::number(r.slowdown[i]));
        pts.push(p);
    }
    j.set("points", pts);
    if (!r.lines.empty()) {
        Json ls = Json::array();
        for (auto& l : r.lines) { Json a = Json::array(); for (auto v : l) a.push(vec2Json(v)); ls.push(a); }
        j.set("lines", ls);
    }
    if (!r.blockers.empty()) { Json b = Json::array(); for (auto& s : r.blockers) b.push(Json::string(s)); j.set("blockers", b); }
    if (!r.coverage.empty()) {
        Json cv = Json::array();
        for (auto& [id, d] : r.coverage) {
            Json e = Json::object(); e.set("point", Json::string(id));
            Json a = Json::array(); for (Real f : d) a.push(Json::number(f));
            e.set("distances", a); cv.push(e);
        }
        j.set("towersCoverage", cv);
    }
    if (r.flying) j.set("flying", Json::fromBool(true));
    return j;
}

std::vector<std::vector<Vec2>> buildRouteLines(const RouteDef& r, const RouteRules& rr) {
    std::vector<std::vector<Vec2>> out;
    const size_t n = r.points.size();
    const Real colWidth = r.flying ? rr.flyColumnPadding : rr.columnPadding;
    for (int k = 0; k < rr.lines; ++k) {
        std::vector<Vec2> ctrl;
        if (size_t(k) < r.lines.size() && r.lines[size_t(k)].size() > 1) ctrl = r.lines[size_t(k)];
        else {
            ctrl = r.points;
            for (size_t j = 1; j + 1 < n; ++j) {
                const Real v = j < r.offsets.size() ? r.offsets[j][size_t(k)] : Real{};
                ctrl[j] = ctrl[j] + columnOffset(r.points[j], r.points[j - 1], r.points[j + 1], v, k, colWidth);
            }
        }
        std::vector<Vec2> nodes = newCatmullRom(ctrl, rr.smooth);
        trimEnds(nodes, rr.trim);
        if (nodes.size() < 2) nodes = {ctrl.front(), ctrl.back()};
        out.push_back(std::move(nodes));
    }
    return out;
}

Real polylineLength(const std::vector<Vec2>& pts) {
    Real l{};
    for (size_t i = 1; i < pts.size(); ++i) l += (pts[i] - pts[i - 1]).length();
    return l;
}

Real routeAiLength(const RouteDef& r) {
    Real l{};
    for (size_t i = 1; i < r.points.size(); ++i) {
        Real d = (r.points[i] - r.points[i - 1]).length();
        const uint32_t z = (i < r.zones.size() ? r.zones[i] : 0) & (r.zones.size() > i - 1 ? r.zones[i - 1] : 0);
        if (z & 2u) {
            const Real s = fxMax(r.slowdown[i - 1], r.slowdown[i]);
            if (s > Real{}) d = d * s;
        }
        l += d;
    }
    return l;
}

RouteDef flyingRoute(Vec2 from, Vec2 to, const RouteRules& rr) {
    RouteDef r;
    r.flying = true;
    const Vec2 d = to - from;
    const Real len = d.length();
    const Vec2 dir = normalized(d);
    const Vec2 p2 = from + dir * rr.inOut, p3 = from + dir * (len - rr.inOut);
    r.points = {from, p2, (p2 + p3) / Real::fromInt(2), p3, to};
    r.offsets.assign(r.points.size(), {});
    r.zones.assign(r.points.size(), 0);
    r.slowdown.assign(r.points.size(), Real{});
    return r;
}

ScreenDef parseScreen(const Json& j, int mapW, int mapH) {
    ScreenDef s;
    if (j.isNull()) return s;
    if (!j.isObject()) throw std::runtime_error("map screen: expected an object");
    if (!readVec2(j["size"], s.size) || s.size.x <= Real{} || s.size.y <= Real{}) throw std::runtime_error("map screen: \"size\" must be [w, h] > 0");
    s.center = {Real::fromInt(mapW) / 2, Real::fromInt(mapH) / 2};
    if (j.has("center") && !readVec2(j["center"], s.center)) throw std::runtime_error("map screen: \"center\" must be [x, z]");
    if (const Json& b = j["bounds"]; b.isArray()) {
        if (b.size() != 4) throw std::runtime_error("map screen: \"bounds\" must be [left, right, top, bottom]");
        s.left = b[size_t(0)].fx(); s.right = b[size_t(1)].fx(); s.top = b[size_t(2)].fx(); s.bottom = b[size_t(3)].fx();
    } else if (b.isObject()) {
        s.left = b.getFx("left"); s.right = b.getFx("right"); s.top = b.getFx("top"); s.bottom = b.getFx("bottom");
    }
    s.smooth = fxMax(Real{}, j.getFx("smooth", s.smooth));
    s.enabled = true;
    return s;
}

bool screenGroupsMatch(const std::vector<int>& a, const std::vector<int>& b) {
    if (a.empty() && b.empty()) return true;
    if (a.empty() || b.empty()) return false;
    for (int x : a) if (std::find(b.begin(), b.end(), x) != b.end()) return true;
    return false;
}

} // namespace aiverse::game
