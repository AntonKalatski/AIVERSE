// Vehicle type lookup and grid-host rules parser. Kept separate from simulation and archives.
#include "Vehicles.h"
#include "engine/mechanics/VehicleData.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::vehicles {

namespace {
const Fixed kUnit = Fixed::fromInt(1);
Fixed number(const Json& j, const char* key, Fixed def, const std::string& where, bool positive) {
    Fixed v = j.getFx(key, def);
    if (v.raw < 0 || (positive && v.raw == 0))
        throw std::runtime_error(where + "." + key + (positive ? ": must be positive" : ": must not be negative"));
    return v;
}
} // namespace

// ================================================================= rules

const VehicleType* DriveRules::type(int64_t t) const {
    auto it = std::lower_bound(vehicles.begin(), vehicles.end(), t, [](const VehicleType& v, int64_t x) { return v.type < x; });
    return it != vehicles.end() && it->type == t ? &*it : nullptr;
}

DriveRules parseDriving(const Json& j, const std::vector<std::string>& ids) {
    DriveRules r;
    if (!j.isObject()) return r;
    r.enabled = true;
    r.metersPerCell = number(j, "metersPerCell", r.metersPerCell, "driving", true);
    r.enterRange = number(j, "enterRange", r.enterRange, "driving", false);
    r.exitSpeed = number(j, "exitSpeed", r.exitSpeed, "driving", false);
    r.wreckDamage = number(j, "wreckDamage", r.wreckDamage, "driving", false);
    r.doorSeconds = number(j, "doorTime", r.doorSeconds, "driving", false);
    const std::string controls = j.getStr("controls", "tank");
    if (controls == "tank") r.controls = DriveControls::Tank;
    else if (controls == "stick") r.controls = DriveControls::Stick;
    else throw std::runtime_error("driving.controls: 'tank' or 'stick' (got '" + controls + "')");
    if (const Json& c = j["crash"]; c.isObject()) {
        r.crashMinSpeed = number(c, "minSpeed", r.crashMinSpeed, "driving.crash", false);
        r.crashDamage = number(c, "damage", r.crashDamage, "driving.crash", false);
        r.restitution = number(c, "restitution", r.restitution, "driving.crash", false);
        if (r.restitution > kUnit) throw std::runtime_error("driving.crash.restitution: 0..1");
    }
    if (const Json& c = j["runOver"]; c.isObject()) {
        r.runOverMinSpeed = number(c, "minSpeed", r.runOverMinSpeed, "driving.runOver", false);
        r.runOverDamage = number(c, "damage", r.runOverDamage, "driving.runOver", false);
    }
    if (j.has("surfaces")) r.surfaces = lm::readVehicleSurfaces(j["surfaces"], "driving.surfaces");
    const Json& vs = j["vehicles"];
    if (vs.isObject()) for (auto& [id, v] : vs.members()) {
        const std::string where = "driving.vehicles." + id;
        VehicleType d;
        d.type = -1;
        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) d.type = int64_t(i);
        if (d.type < 0) throw std::runtime_error(where + ": unknown type '" + id + "'");
        d.length = number(v, "length", d.length, where, true);
        d.width = number(v, "width", d.width, where, true);
        if (d.width > d.length) throw std::runtime_error(where + ": width must not exceed length");
        if (d.length > Fixed::fromInt(8)) throw std::runtime_error(where + ".length: at most 8 cells");
        if (v["wheeled"].isObject()) lm::vehicleDataDetail::wheeled(v["wheeled"], where + ".wheeled", d.def.wheeled);
        if (!lm::valid(d.def)) throw std::runtime_error(where + ".wheeled: invalid controller parameters");
        r.vehicles.push_back(std::move(d));
    }
    if (r.vehicles.empty()) throw std::runtime_error("driving.vehicles: list at least one unit type");
    // stable: a type listed twice keeps its first entry (the one type() finds)
    std::stable_sort(r.vehicles.begin(), r.vehicles.end(), [](const VehicleType& a, const VehicleType& b) { return a.type < b.type; });
    r.vehicles.erase(std::unique(r.vehicles.begin(), r.vehicles.end(), [](const VehicleType& a, const VehicleType& b) { return a.type == b.type; }), r.vehicles.end());
    return r;
}

} // namespace aiverse::vehicles
