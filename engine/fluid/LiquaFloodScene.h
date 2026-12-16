#pragma once
// Immutable map input for one initially dry NEREID grid. The host resolves
// the authored surface ID to an existing body before publishing the resource.
#include "LiquaFlood.h"
#include "engine/data/Json.h"
#include <charconv>
#include <optional>
#include <set>
#include <tuple>

namespace aiverse::fluid {

struct LiquaFloodScene {
    uint32_t surfaceId = 0;
    lib::nereid::WaterFloodResource grid;
    std::vector<LiquaFloodLink> links;

    lib::nereid::WaterFloodResource bind(Entity body) const {
        auto result = grid;
        for (auto& port : result.ports)
            if (port.kind == lib::nereid::WaterFloodPortKind::Inflow) port.waterBody = body;
        lib::nereid::validateNereidFlood(result);
        return result;
    }
};

// Map I/O only. Decode and validate the initial resource once during setup.
// All routing is implemented by NEREID. LIQUA owns the existing exchange.
inline LiquaFloodScene liquaParseFlood(const Json& j, const LiquaParams& params) {
    namespace nw = lib::nereid;
    const auto integer = [](const Json& value, int lo, int hi, const char* field) {
        const auto text = value.dump(-1);
        int n = 0;
        const auto [end,ec] = std::from_chars(text.data(),text.data()+text.size(),n);
        if (!value.isNumber() || ec != std::errc{} || end != text.data()+text.size() || n < lo || n > hi)
            throw std::invalid_argument(std::string("invalid integer ") + field);
        return n;
    };
    LiquaFloodScene scene;
    auto& grid = scene.grid;
    scene.surfaceId = integer(j["surfaceId"],1,2147483647,"surfaceId");
    grid.gridCm = integer(j["gridCm"],10,10000,"gridCm");
    if (j.has("originXcm")) grid.originXcm = integer(j["originXcm"],-100000000,100000000,"originXcm");
    if (j.has("originZcm")) grid.originZcm = integer(j["originZcm"],-100000000,100000000,"originZcm");
    const auto& cells = j["cells"];
    const auto& ports = j["ports"];
    if (!cells.isArray() || !cells.size() || cells.size()>16384 ||
        !ports.isArray() || !ports.size() || ports.size()>64)
        throw std::invalid_argument("expected 1..16384 cells and 1..64 ports");
    for (const auto& c : cells.items()) {
        if (!c.isArray() || c.size()!=3) throw std::invalid_argument("expected [x,z,groundCm]");
        grid.cells.push_back({integer(c[0],-20000000,20000000,"x"),integer(c[1],-20000000,20000000,"z"),
                              integer(c[2],-10000000,10000000,"groundCm")});
    }
    nw::validateNereidFlood(grid);
    std::set<std::tuple<int,int,bool>> seen;
    bool intake = false;
    for (const auto& port : ports.items()) {
        LiquaFloodLink link;
        link.x = integer(port["x"],-20000000,20000000,"x");
        link.z = integer(port["z"],-20000000,20000000,"z");
        const auto kind = port.getStr("kind");
        if (kind!="inflow" && kind!="outflow") throw std::invalid_argument("kind must be inflow or outflow");
        link.release = kind=="outflow";
        if (!seen.emplace(link.x,link.z,link.release).second) throw std::invalid_argument("duplicate port");
        const auto idx = nw::findNereidFloodCell(grid,link.x,link.z);
        if (idx==grid.cells.size()) throw std::invalid_argument("port outside grid");
        const auto maxCm = uint32_t(integer(port["maxCmPerTick"],1,5000,"maxCmPerTick"));
        if (link.release) {
            if (port.has("lipCm") || port.has("maxIntake")) throw std::invalid_argument("inflow fields on outflow");
            if (port.has("jetCmPerSec")) link.jetCmPerSec = integer(port["jetCmPerSec"],0,100000,"jetCmPerSec");
        } else {
            if (port.has("jetCmPerSec")) throw std::invalid_argument("outflow field on inflow");
            if (port.has("lipCm")) link.lipCm = integer(port["lipCm"],0,100000,"lipCm");
            if (port.has("maxIntake")) link.maxIntake = integer(port["maxIntake"],1,65536,"maxIntake");
            intake = true;
        }
        const int64_t x = grid.originXcm + int64_t(link.x)*grid.gridCm;
        const int64_t z = grid.originZcm + int64_t(link.z)*grid.gridCm;
        const auto cm = [](int64_t n) { return Real::fromRatio(n,100); };
        const auto ground = grid.cells[idx].groundCm;
        if (link.release) {
            const Vec3 point{Real::fromRatio(2*x+grid.gridCm,200), cm(ground)+params.spacing*params.h,
                             Real::fromRatio(2*z+grid.gridCm,200)};
            const Real r = params.particleRadius*params.h;
            const Vec3 inset{r,r,r};
            if (!liquaFloodInside(point,params.boxLo+inset,params.boxHi-inset))
                throw std::invalid_argument("outflow nozzle outside tank");
        } else if (cm(x)>=params.boxHi.x || cm(x+grid.gridCm)<=params.boxLo.x ||
                   cm(z)>=params.boxHi.z || cm(z+grid.gridCm)<=params.boxLo.z ||
                   cm(ground)>=params.boxHi.y || cm(int64_t(ground)+link.lipCm)<=params.boxLo.y) {
            throw std::invalid_argument("inflow outside tank");
        }
        grid.ports.push_back({link.x,link.z,link.release ? nw::WaterFloodPortKind::Outflow :
                              nw::WaterFloodPortKind::Inflow,maxCm});
        scene.links.push_back(link);
    }
    if (!intake) throw std::invalid_argument("a dry grid needs an inflow");
    return scene;
}

inline Json liquaFloodJson(const LiquaFloodScene& scene) {
    const auto& grid = scene.grid;
    auto number = [](int64_t n) { return Json::number(n); };
    Json j = Json::object(), cells = Json::array(), ports = Json::array();
    j.set("surfaceId",number(scene.surfaceId));
    j.set("gridCm",number(grid.gridCm));
    if (grid.originXcm) j.set("originXcm",number(grid.originXcm));
    if (grid.originZcm) j.set("originZcm",number(grid.originZcm));
    for (const auto& cell : grid.cells) {
        Json c = Json::array();
        c.push(number(cell.x)); c.push(number(cell.z)); c.push(number(cell.groundCm));
        cells.push(std::move(c));
    }
    for (size_t i=0;i<scene.links.size();++i) {
        const auto& link = scene.links[i];
        Json p = Json::object();
        p.set("kind",Json::string(link.release ? "outflow" : "inflow"));
        p.set("x",number(link.x)); p.set("z",number(link.z));
        p.set("maxCmPerTick",number(grid.ports.at(i).maxCmPerTick));
        if (link.release) p.set("jetCmPerSec",number(link.jetCmPerSec));
        else {
            p.set("lipCm",number(link.lipCm));
            p.set("maxIntake",number(link.maxIntake));
        }
        ports.push(std::move(p));
    }
    j.set("cells",std::move(cells)); j.set("ports",std::move(ports));
    return j;
}

} // namespace aiverse::fluid
