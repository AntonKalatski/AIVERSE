// Shared road-network data parsing and serialization, separate from geometry generation.
#include "RoadNet.h"
#include <algorithm>
#include <stdexcept>
#include "engine/core/FixedMath.h"

namespace aiverse::roads {
namespace {
const Fixed kOne = Fixed::fromInt(1);
Fixed lerpF(Fixed a, Fixed b, Fixed t) { return a + (b - a) * t; }
Vec2 point(const Json& v, const std::string& where) {
    if (!v.isArray() || v.size() < 2 || v.size() > 3) throw std::runtime_error(where + ": [x, z] or [x, z, height]");
    return {v[size_t(0)].fx(), v[size_t(1)].fx()};
}

RoadAttach attachOf(const Json& j, const std::string& where) {
    RoadAttach a;
    if (j.isNull()) return a;
    if (!j.isObject()) throw std::runtime_error(where + ": {\"edge\", \"dir\", \"lanes\": [first, last]}");
    a.edge = int32_t(j.getInt("edge", -1));
    const int64_t d = j.getInt("dir", 1);
    if (d != 1 && d != -1) throw std::runtime_error(where + ".dir: 1 (the parent's forward lanes) or -1");
    a.dir = int8_t(d);
    const Json& l = j["lanes"];
    if (l.isNumber()) a.lane0 = a.lane1 = int8_t(std::clamp<int64_t>(l.integer(), 0, 7));
    else if (l.isArray() && l.size() == 2) {
        a.lane0 = int8_t(std::clamp<int64_t>(l[size_t(0)].integer(), 0, 7));
        a.lane1 = int8_t(std::clamp<int64_t>(l[size_t(1)].integer(), 0, 7));
        if (a.lane1 < a.lane0) std::swap(a.lane0, a.lane1);
    } else throw std::runtime_error(where + ".lanes: a lane index or [first, last] (centre outwards)");
    return a;
}

Json attachJson(const RoadAttach& a) {
    Json j = Json::object();
    j.set("edge", Json::number(int64_t(a.edge)));
    j.set("dir", Json::number(int64_t(a.dir)));
    Json l = Json::array();
    l.push(Json::number(int64_t(a.lane0)));
    l.push(Json::number(int64_t(a.lane1)));
    j.set("lanes", l);
    return j;
}

} // namespace

// ------------------------------------------------------------------ network

int RoadNetwork::nodeIndex(int32_t id) const {
    for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].id == id) return int(i);
    return -1;
}
int RoadNetwork::edgeIndex(int32_t id) const {
    for (size_t i = 0; i < edges.size(); ++i) if (edges[i].id == id) return int(i);
    return -1;
}
int32_t RoadNetwork::nextNodeId() const { int32_t m = 0; for (auto& n : nodes) m = std::max(m, n.id); return m + 1; }
int32_t RoadNetwork::nextEdgeId() const { int32_t m = 0; for (auto& e : edges) m = std::max(m, e.id); return m + 1; }

RoadNetwork parseRoadNetwork(const Json& j, const std::vector<RoadTypeDef>& types) {
    RoadNetwork n;
    if (j.isNull()) return n;
    if (!j.isObject()) throw std::runtime_error("map roadNetwork: {\"nodes\": [...], \"edges\": [...]}");
    n.signals = j.getBool("signals", true);
    n.extra = Json::object();
    for (const auto& [k, v] : j.members()) if (k != "nodes" && k != "edges") n.extra.set(k, v);
    const Json& nodes = j["nodes"];
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Json& v = nodes[i];
        const std::string where = "map roadNetwork.nodes[" + std::to_string(i) + "]";
        RoadNode d;
        d.id = int32_t(v.getInt("id", -1));
        if (d.id <= 0) throw std::runtime_error(where + ".id: a positive number");
        if (n.nodeIndex(d.id) >= 0) throw std::runtime_error(where + ": node id " + std::to_string(d.id) + " twice");
        if (!v["x"].isNumber() || !v["z"].isNumber()) throw std::runtime_error(where + ": \"x\", \"z\" (cells)");
        d.p = {v.getFx("x"), v.getFx("z")};
        d.y = v.getFx("y");
        n.nodes.push_back(d);
    }
    const Json& edges = j["edges"];
    for (size_t i = 0; i < edges.size(); ++i) {
        const Json& v = edges[i];
        const std::string where = "map roadNetwork.edges[" + std::to_string(i) + "]";
        RoadEdge e;
        e.id = int32_t(v.getInt("id", -1));
        if (e.id <= 0) throw std::runtime_error(where + ".id: a positive number");
        if (n.edgeIndex(e.id) >= 0) throw std::runtime_error(where + ": edge id " + std::to_string(e.id) + " twice");
        e.a = int32_t(v.getInt("a", -1));
        e.b = int32_t(v.getInt("b", -1));
        if (n.nodeIndex(e.a) < 0 || n.nodeIndex(e.b) < 0) throw std::runtime_error(where + ": \"a\" / \"b\" must be node ids");
        if (e.a == e.b) throw std::runtime_error(where + ": both ends on node " + std::to_string(e.a));
        e.type = v.getStr("type");
        e.typeIndex = findRoadType(types, e.type);
        if (e.typeIndex < 0) throw std::runtime_error(where + ": unknown road type '" + e.type + "'");
        if (v.has("c1") || v.has("c2")) {
            if (!v.has("c1") || !v.has("c2")) throw std::runtime_error(where + ": a curve needs both \"c1\" and \"c2\"");
            e.curved = true;
            e.c1 = point(v["c1"], where + ".c1");
            e.c2 = point(v["c2"], where + ".c2");
        }
        const RoadNode& A = n.nodes[size_t(n.nodeIndex(e.a))];
        const RoadNode& B = n.nodes[size_t(n.nodeIndex(e.b))];
        // heights of the control points: the third value of c1 / c2, else the straight slope between the nodes
        e.y1 = v["c1"].size() == 3 ? v["c1"][size_t(2)].fx() : lerpF(A.y, B.y, Fixed::fromRatio(1, 3));
        e.y2 = v["c2"].size() == 3 ? v["c2"][size_t(2)].fx() : lerpF(A.y, B.y, Fixed::fromRatio(2, 3));
        if (v.has("y1")) e.y1 = v.getFx("y1");
        if (v.has("y2")) e.y2 = v.getFx("y2");
        e.attach[0] = attachOf(v["attachA"], where + ".attachA");
        e.attach[1] = attachOf(v["attachB"], where + ".attachB");
        e.reversed = v.getBool("reversed", false);
        {
            const Json& dw = v["driveways"];
            if (!dw.isNull() && !dw.isArray()) throw std::runtime_error(where + ".driveways: a list of entrances into the yards");
            for (size_t k = 0; k < dw.size(); ++k) {
                const Json& d = dw[k];
                const std::string w = where + ".driveways[" + std::to_string(k) + "]";
                RoadDriveway r;
                r.at = d.getFx("at", Fixed::fromRatio(1, 2));
                if (r.at < Fixed{} || r.at > Fixed::fromInt(1)) throw std::runtime_error(w + ".at: 0..1 along the edge");
                const int64_t side = d.getInt("side", 1);
                if (side != 1 && side != -1) throw std::runtime_error(w + ".side: 1 (right of a -> b) or -1");
                r.side = int8_t(side);
                r.width = d.getFx("width", r.width);
                r.depth = d.getFx("depth", r.depth);
                if (r.width <= Fixed{} || r.depth < Fixed{}) throw std::runtime_error(w + ": width must be positive, depth not negative");
                e.driveways.push_back(r);
            }
        }
        for (const char* key : {"stops", "parking"}) {
        const bool parking = std::string(key) == "parking";
        const Json& bays = v[key];
        if (!bays.isNull() && !bays.isArray()) throw std::runtime_error(where + "." + key + (parking ? ": a list of parking zones" : ": a list of bus stop bays"));
        for (size_t k = 0; k < bays.size(); ++k) {
            const Json& b = bays[k];
            const std::string w = where + "." + key + "[" + std::to_string(k) + "]";
            RoadBay bay;
            bay.parking = parking;
            bay.at = fxClamp(b.getFx("at", Fixed::fromRatio(1, 2)), Fixed{}, kOne);
            const int64_t side = b.getInt("side", 1);
            if (side != 1 && side != -1) throw std::runtime_error(w + ".side: 1 (right of a -> b) or -1");
            bay.side = int8_t(side);
            bay.length = b.getFx("length", Fixed::fromInt(parking ? 24 : 18));
            bay.taper = b.getFx("taper", Fixed::fromInt(parking ? 5 : 12));
            bay.width = b.getFx("width", parking ? Fixed::fromRatio(5, 2) : Fixed{});
            bay.stall = b.getFx("stall", Fixed::fromInt(6));
            if (bay.length < Fixed{} || bay.taper < Fixed{} || bay.width < Fixed{} || bay.stall <= Fixed{}) throw std::runtime_error(w + ": lengths must be positive");
            bay.shelter = !parking && b.getBool("shelter", true);
            bay.inside = parking && b.getBool("inside", false);
            e.bays.push_back(bay);
        }
        }
        if (v.has("bridge") && !v["bridge"].isNull()) {
            const Json& br = v["bridge"];
            if (!br.isObject()) throw std::runtime_error(where + ".bridge: expected object");
            e.bridge.scheme = br.getStr("scheme", "");
            e.bridge.material = br.getStr("material", "steel");
            const int64_t sp = br.getInt("spans", 0);
            if (sp < 0 || sp > 12) throw std::runtime_error(where + ".bridge.spans: expected 0..12");
            e.bridge.spans = uint32_t(sp);
            e.bridge.openFraction = fxClamp(br.getFx("open", Fixed{}), Fixed{}, Fixed::fromInt(1));
            e.bridge.waterLevel = fxMax(Fixed{}, br.getFx("waterLevel", Fixed::fromRatio(11, 5)));
        }
        n.edges.push_back(e);
    }
    for (size_t i = 0; i < n.edges.size(); ++i)
        for (int end = 0; end < 2; ++end) {
            const RoadAttach& a = n.edges[i].attach[size_t(end)];
            if (a.edge < 0) continue;
            const int pi = n.edgeIndex(a.edge);
            const std::string where = "map roadNetwork edge " + std::to_string(n.edges[i].id);
            if (pi < 0 || pi == int(i)) throw std::runtime_error(where + ": attached to an unknown edge " + std::to_string(a.edge));
            const RoadEdge& p = n.edges[size_t(pi)];
            const int32_t node = end == 0 ? n.edges[i].a : n.edges[i].b;
            if (p.a != node && p.b != node) throw std::runtime_error(where + ": the parent edge " + std::to_string(a.edge) + " does not end at node " + std::to_string(node));
            const RoadTypeDef& pt = types[size_t(p.typeIndex)];
            if (a.lane1 >= pt.lanes(a.dir)) throw std::runtime_error(where + ": the parent edge has " + std::to_string(pt.lanes(a.dir)) + " lanes that way");
        }
    return n;
}

Json roadNetworkToJson(const RoadNetwork& n) {
    Json j = n.extra.isObject() ? n.extra : Json::object();
    Json nodes = Json::array();
    for (auto& d : n.nodes) {
        Json v = Json::object();
        v.set("id", Json::number(int64_t(d.id)));
        v.set("x", Json::number(d.p.x));
        v.set("z", Json::number(d.p.y));
        if (d.y.raw) v.set("y", Json::number(d.y));
        nodes.push(v);
    }
    Json edges = Json::array();
    for (auto& e : n.edges) {
        Json v = Json::object();
        v.set("id", Json::number(int64_t(e.id)));
        v.set("a", Json::number(int64_t(e.a)));
        v.set("b", Json::number(int64_t(e.b)));
        v.set("type", Json::string(e.type));
        if (e.curved) {
            for (int k = 0; k < 2; ++k) {
                Json c = Json::array();
                const Vec2 p = k ? e.c2 : e.c1;
                c.push(Json::number(p.x));
                c.push(Json::number(p.y));
                c.push(Json::number(k ? e.y2 : e.y1));
                v.set(k ? "c2" : "c1", c);
            }
        } else {
            const int ia = n.nodeIndex(e.a), ib = n.nodeIndex(e.b);
            const Fixed ya = ia >= 0 ? n.nodes[size_t(ia)].y : Fixed{}, yb = ib >= 0 ? n.nodes[size_t(ib)].y : Fixed{};
            if (e.y1 != lerpF(ya, yb, Fixed::fromRatio(1, 3))) v.set("y1", Json::number(e.y1));
            if (e.y2 != lerpF(ya, yb, Fixed::fromRatio(2, 3))) v.set("y2", Json::number(e.y2));
        }
        if (e.attach[0].edge >= 0) v.set("attachA", attachJson(e.attach[0]));
        if (e.attach[1].edge >= 0) v.set("attachB", attachJson(e.attach[1]));
        if (e.reversed) v.set("reversed", Json::fromBool(true));
        if (!e.driveways.empty()) {
            Json dw = Json::array();
            for (auto& d : e.driveways) {
                Json o = Json::object();
                o.set("at", Json::number(d.at));
                o.set("side", Json::number(Fixed::fromInt(d.side)));
                if (d.width != Fixed::fromRatio(7, 2)) o.set("width", Json::number(d.width));
                if (d.depth != Fixed::fromInt(6)) o.set("depth", Json::number(d.depth));
                dw.push(o);
            }
            v.set("driveways", dw);
        }
        if (!e.bays.empty()) {
            Json a = Json::array(), pk = Json::array();
            for (auto& b : e.bays) {
                Json o = Json::object();
                o.set("at", Json::number(b.at));
                o.set("side", Json::number(int64_t(b.side)));
                o.set("length", Json::number(b.length));
                o.set("taper", Json::number(b.taper));
                if (b.width.raw) o.set("width", Json::number(b.width));
                if (b.parking) { if (b.stall != Fixed::fromInt(6)) o.set("stall", Json::number(b.stall)); if (b.inside) o.set("inside", Json::fromBool(true)); pk.push(o); continue; }
                if (!b.shelter) o.set("shelter", Json::fromBool(false));
                a.push(o);
            }
            if (a.size()) v.set("stops", a);
            if (pk.size()) v.set("parking", pk);
        }
        if (e.bridge.hasScheme()) {
            Json br = Json::object();
            br.set("scheme", Json::string(e.bridge.scheme));
            if (e.bridge.material != "steel") br.set("material", Json::string(e.bridge.material));
            if (e.bridge.spans > 0) br.set("spans", Json::number(int64_t(e.bridge.spans)));
            if (e.bridge.openFraction.raw > 0) br.set("open", Json::number(e.bridge.openFraction));
            if (e.bridge.waterLevel != Fixed::fromRatio(11, 5)) br.set("waterLevel", Json::number(e.bridge.waterLevel));
            v.set("bridge", br);
        }
        edges.push(v);
    }
    j.set("nodes", nodes);
    j.set("edges", edges);
    return j;
}

} // namespace aiverse::roads
