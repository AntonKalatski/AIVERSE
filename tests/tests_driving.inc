// Driving (rules "driving", Driving.h): getting in / out, pedals from the hero's stick, walls, crash damage,
// running people over, car against car, wrecks, determinism, saves and rollback snapshots.
#include "engine/game/Driving.h"

namespace {
const char* kDrivingRules = R"J({
  "victory": "noUnits",
  "resources": {"gold": {"start": 0}},
  "directControl": {"heroes": ["guy"], "move": {"accel": 40, "decel": 60}, "autoFire": false},
  "driving": {
    "metersPerCell": 4, "enterRange": 1, "exitSpeed": 3, "controls": "tank", "wreckDamage": 30,
    "crash": {"minSpeed": 4, "damage": 5, "restitution": 0.2},
    "runOver": {"minSpeed": 3, "damage": 20},
    "vehicles": {"sedan": {"length": 1.1, "width": 0.5, "wheeled": {"massMilli": 1200000}}}
  },
  "types": {
    "guy":   {"health": {"max": 100}, "move": {"speed": 4, "radius": 0.3}, "sight": 10},
    "sedan": {"health": {"max": 400}, "move": {"speed": 0, "radius": 0.5}, "sight": 2},
    "ped":   {"health": {"max": 40}, "move": {"speed": 1, "radius": 0.3}, "sight": 4},
    "dummy": {"health": {"max": 100000}, "move": {"speed": 0, "radius": 0.4}, "sight": 2}
  }
})J";

void enterKey(Simulation& sim, uint8_t p) { Command c; c.player = p; c.type = game::kCmdDirectControlEnter; sim.submit(c); }
const game::DrivingData& drv(Simulation& sim) { return *game::drivingData(sim.world()); }
Entity firstOf(Simulation& sim, const char* id) {
    Entity out = kNullEntity;
    auto& types = mod(sim).rules().types;
    sim.world().each<game::Unit, Transform>([&](Entity e, game::Unit& u, Transform&) {
        if (types[u.type].id == id && (!out.valid() || e.index < out.index)) out = e;
    });
    return out;
}
const char* kDriveStart = R"({"type":"guy","owner":1,"pos":[4.5,7.4]},{"type":"sedan","owner":0,"pos":[4.5,8.5]},{"type":"dummy","owner":2,"pos":[30.5,1.5]})";
} // namespace

TEST(driving_rules_parse_and_errors) {
    std::vector<std::string> ids = {"guy", "sedan"};
    auto r = vehicles::parseDriving(Json::parse(R"({"controls": "stick", "vehicles": {"sedan": {"length": 1.2, "width": 0.6}}})"), ids);
    CHECK(r.enabled && r.controls == vehicles::DriveControls::Stick && r.vehicles.size() == 1 && r.vehicles[0].type == 1);
    CHECK(!vehicles::parseDriving(Json(), ids).enabled);
    auto fails = [&](const char* json, const char* what) {
        try { vehicles::parseDriving(Json::parse(json), ids); } catch (const std::exception& e) { return std::string(e.what()).find(what) != std::string::npos; }
        return false;
    };
    CHECK(fails(R"({"vehicles": {}})", "driving.vehicles: list at least one"));
    CHECK(fails(R"({"vehicles": {"bus": {}}})", "unknown type 'bus'"));
    CHECK(fails(R"({"vehicles": {"sedan": {"length": 0.4, "width": 0.6}}})", "width must not exceed length"));
    CHECK(fails(R"({"controls": "wheel", "vehicles": {"sedan": {}}})", "'tank' or 'stick'"));
    CHECK(fails(R"({"metersPerCell": 0, "vehicles": {"sedan": {}}})", "metersPerCell: must be positive"));
    // the block needs a hero to drive
    bool threw = false;
    try { makeSimJson(R"({"driving": {"vehicles": {"u": {}}}, "types": {"u": {"health": {"max": 10}, "move": {"speed": 0}}}})", directControlMap("")); }
    catch (const std::exception& e) { threw = std::string(e.what()).find("needs the 'directControl' block") != std::string::npos; }
    CHECK(threw);
}

TEST(driving_enter_drive_crash_into_a_wall_and_get_out) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(kDriveStart));
    auto& w = sim->world();
    Entity hero = game::directControlHeroOf(*sim, 1), car = firstOf(*sim, "sedan");
    CHECK(hero.valid() && car.valid() && drv(*sim).rules.enabled && game::drivingCar(*sim, car) && !game::drivingIsDriving(*sim, hero));
    CHECK(w.get<game::Unit>(car).flags & game::kUnitPossessed);
    // a parked car stays where it is
    const Vec3 parked = tdPos(*sim, car);
    run(*sim, 1.0);
    CHECK(tdPos(*sim, car) == parked);
    enterKey(*sim, 1);
    run(*sim, 0.3);
    CHECK(game::drivingIsDriving(*sim, hero) && (w.get<game::Unit>(hero).flags & game::kUnitInCargo));
    CHECK(game::drivingVehicleOf(*sim, hero) == car && game::drivingCarOf(*sim, hero)->player == 1);
    // stick up = throttle: the car (facing east) pulls away and takes the hero along
    steer(*sim, 1, kNorth);
    run(*sim, 2.0);
    CHECK(game::drivingSpeed(*sim, car) > Real::fromInt(3));
    CHECK(tdPos(*sim, car).x > parked.x + Real::fromInt(1) && tdPos(*sim, hero) == tdPos(*sim, car));
    CHECK(fxAbs(tdPos(*sim, car).z - parked.z) < Real::fromRatio(1, 10));
    // too fast to get out
    enterKey(*sim, 1);
    run(*sim, 0.2);
    CHECK(game::drivingIsDriving(*sim, hero));
    // the wall at x = 12 stops it and dents it
    run(*sim, 6.0);
    const Vec3 p = tdPos(*sim, car);
    CHECK(p.x < Real::fromInt(12) - Real::fromRatio(1, 2) && p.x > Real::fromInt(10));   // nose (0.55 from the centre) at the wall
    CHECK(w.get<game::Unit>(car).hp < Real::fromInt(400) && w.get<game::Unit>(car).hp > Real{});
    // release, get out next to the driver's door (north of a car that faces east), walk away
    steer(*sim, 1, {}, 0);
    run(*sim, 1.0);
    enterKey(*sim, 1);
    run(*sim, 0.3);
    CHECK(!game::drivingIsDriving(*sim, hero) && !(w.get<game::Unit>(hero).flags & game::kUnitInCargo));
    const Vec3 out = tdPos(*sim, hero);
    CHECK(out.z < tdPos(*sim, car).z - Real::fromRatio(4, 10) && fxAbs(out.x - tdPos(*sim, car).x) < Real::fromRatio(3, 10));
    steer(*sim, 1, kNorth);
    run(*sim, 1.0);
    CHECK(tdPos(*sim, hero).z < out.z - Real::fromInt(1));
    CHECK(fxAbs(tdPos(*sim, car).x - p.x) < Real::fromRatio(2, 10));   // the empty car stays (handbrake)
}

TEST(driving_steering_turns_the_way_the_screen_shows) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(kDriveStart, false));
    Entity car = firstOf(*sim, "sedan");
    enterKey(*sim, 1);
    run(*sim, 0.3);
    steer(*sim, 1, kNorth);
    run(*sim, 2.0);
    // facing east, stick up + right: a right turn on screen bends the path south (+z)
    steer(*sim, 1, Vec3{Real::fromInt(1), Real{}, Real::fromInt(-1)});
    run(*sim, 1.5);
    CHECK(tdPos(*sim, car).z > Real::fromRatio(87, 10));
    CHECK(sim->world().get<game::Unit>(car).facing.z > Real::fromRatio(1, 10));
}

TEST(driving_runs_people_over_and_shoves_parked_cars) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(R"({"type":"guy","owner":1,"pos":[4.5,7.4]},{"type":"sedan","owner":0,"pos":[4.5,8.5]},
        {"type":"ped","owner":2,"pos":[11.5,8.5]},{"type":"sedan","owner":0,"pos":[20.5,8.5]},{"type":"dummy","owner":2,"pos":[30.5,1.5]})", false));
    auto& w = sim->world();
    Entity car = firstOf(*sim, "sedan"), ped = firstOf(*sim, "ped");
    Entity other = kNullEntity;
    w.each<game::Unit, Transform>([&](Entity e, game::Unit& u, Transform&) { if (mod(*sim).rules().types[u.type].id == "sedan" && e != car) other = e; });
    CHECK(ped.valid() && other.valid());
    const Vec3 otherStart = tdPos(*sim, other);
    enterKey(*sim, 1);
    run(*sim, 0.3);
    steer(*sim, 1, kNorth);
    run(*sim, 4.0);
    CHECK(!w.alive(ped) || w.get<game::Unit>(ped).hp <= Real{});      // run over at speed
    run(*sim, 4.0);
    CHECK(tdPos(*sim, other).x > otherStart.x + Real::fromRatio(1, 4));   // the parked car was hit and pushed
    CHECK(w.get<game::Unit>(other).hp < Real::fromInt(400) && w.get<game::Unit>(car).hp < Real::fromInt(400));
    CHECK(tdPos(*sim, car).x < tdPos(*sim, other).x);                  // no tunnelling through it
}

TEST(driving_immobile_units_are_solid) {
    // a dummy (speed 0) on the road: the car stops against it instead of pushing it or running it over
    auto sim = makeSimJson(kDrivingRules, directControlMap(R"({"type":"guy","owner":1,"pos":[4.5,7.4]},{"type":"sedan","owner":0,"pos":[4.5,8.5]},
        {"type":"dummy","owner":2,"pos":[10.5,8.5]})", false));
    Entity car = firstOf(*sim, "sedan"), post = firstOf(*sim, "dummy");
    const Vec3 at = tdPos(*sim, post);
    enterKey(*sim, 1);
    run(*sim, 0.3);
    steer(*sim, 1, kNorth);
    run(*sim, 6.0);
    CHECK(tdPos(*sim, post) == at && sim->world().get<game::Unit>(post).hp == Real::fromInt(100000));
    CHECK(tdPos(*sim, car).x < at.x - Real::fromRatio(9, 10) && tdPos(*sim, car).x > Real::fromInt(8));
    CHECK(sim->world().get<game::Unit>(car).hp < Real::fromInt(400));
}

TEST(driving_autopilot_drives_a_car_nobody_sits_in) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(kDriveStart, false));
    Entity hero = game::directControlHeroOf(*sim, 1), car = firstOf(*sim, "sedan");
    run(*sim, 0.5);
    const Vec3 parked = tdPos(*sim, car);
    aiverse::lib::mechanics::VehicleInput in;
    in.throttle = Real::fromInt(1);
    CHECK(game::drivingSetAutopilot(*sim, car, in) && !game::drivingSetAutopilot(*sim, hero, in));
    in.throttle = Real::fromInt(5);
    CHECK(!game::drivingSetAutopilot(*sim, car, in));   // out of range: refused, the old input stays
    run(*sim, 2.0);
    CHECK(tdPos(*sim, car).x > parked.x + Real::fromInt(1) && game::drivingSpeed(*sim, car) > Real::fromInt(3));
    // saved and restored with the autopilot on: both copies drive on identically
    std::string save = sim->serialize();
    auto copy = makeSimJson(kDrivingRules, directControlMap(kDriveStart, false));
    std::string err;
    CHECK(copy->deserialize(save, &err) && copy->checksum() == sim->checksum());
    run(*sim, 1.0); run(*copy, 1.0);
    CHECK(copy->checksum() == sim->checksum());
    // parked again: it brakes to a stop and stays
    CHECK(game::drivingClearAutopilot(*sim, car));
    run(*sim, 6.0);
    const Vec3 rest = tdPos(*sim, car);
    run(*sim, 1.0);
    CHECK(tdPos(*sim, car) == rest && game::drivingSpeed(*sim, car) == Real{});
}

TEST(driving_decks_tunnel_through_a_wall_and_bridge_over_a_parked_car) {
    aiverse::lib::mechanics::VehicleInput go;
    go.throttle = Real::fromRatio(1, 2);
    // the map has a wall at x = 12; a tunnel crosses it
    const std::string cars = kDriveStart;
    auto withDecks = [&](const std::string& entities, const char* decks, bool wall) {
        std::string map = directControlMap(entities, wall);
        map.pop_back();
        return map + ",\"decks\":" + decks + "}";
    };
    const char* tunnel = R"([{"id":"tunnel","width":1.2,"path":[[9.5,8.5,0],[11.5,8.5,-4],[13.5,8.5,-4],[15.5,8.5,0]]}])";
    {
        auto blocked = makeSimJson(kDrivingRules, directControlMap(cars));
        Entity car = firstOf(*blocked, "sedan");
        CHECK(game::drivingSetAutopilot(*blocked, car, go));
        run(*blocked, 6.0);
        CHECK(tdPos(*blocked, car).x < Real::fromInt(12) && game::drivingDeckOf(*blocked, car) == -1);
    }
    auto sim = makeSimJson(kDrivingRules, withDecks(cars, tunnel, true));
    Entity hero = game::directControlHeroOf(*sim, 1), car = firstOf(*sim, "sedan");
    CHECK(game::drivingDeckIndex(*sim, "tunnel") == 0 && game::drivingDeckIndex(*sim, "nope") == -1 && game::drivingDeckOf(*sim, car) == -1);
    CHECK(game::drivingSetAutopilot(*sim, car, go));
    bool inside = false, low = false;
    Real zMin = Real::fromInt(100), zMax{};
    std::string save;
    uint64_t sumInside = 0;
    for (int i = 0; i < 20 * 8 && tdPos(*sim, car).x < Real::fromInt(18); ++i) {
        sim->step();
        if (game::drivingDeckOf(*sim, car) == 0) {
            inside = true;
            low = low || game::drivingHeight(*sim, car) <= Real::fromInt(-4);
            zMin = fxMin(zMin, tdPos(*sim, car).z); zMax = fxMax(zMax, tdPos(*sim, car).z);
            if (save.empty() && tdPos(*sim, car).x > Real::fromInt(12)) { save = sim->serialize(); sumInside = sim->checksum(); }
        }
    }
    CHECK(inside && low && tdPos(*sim, car).x >= Real::fromInt(18));        // it came out on the other side
    CHECK(game::drivingDeckOf(*sim, car) == -1 && game::drivingHeight(*sim, car) == Real{});
    CHECK(zMin > Real::fromInt(8) && zMax < Real::fromInt(9));
    // a save taken in the middle of the tunnel: the copy is on the deck too and drives out
    CHECK(!save.empty());
    auto copy = makeSimJson(kDrivingRules, withDecks(cars, tunnel, true));
    std::string err;
    CHECK(copy->deserialize(save, &err) && copy->checksum() == sumInside);
    CHECK(game::drivingDeckOf(*copy, firstOf(*copy, "sedan")) == 0);
    run(*copy, 4.0);
    CHECK(tdPos(*copy, firstOf(*copy, "sedan")).x > Real::fromInt(16));
    (void)hero;

    // the tunnel walls: steering inside does not take the car through the map wall
    {
        auto s2 = makeSimJson(kDrivingRules, withDecks(cars, tunnel, true));
        Entity c2 = firstOf(*s2, "sedan");
        aiverse::lib::mechanics::VehicleInput turn = go;
        turn.steer = Real::fromInt(1);
        game::drivingSetAutopilot(*s2, c2, go);
        for (int i = 0; i < 20 * 10; ++i) {
            s2->step();
            if (game::drivingDeckOf(*s2, c2) == 0) game::drivingSetAutopilot(*s2, c2, turn);
            const Vec3 p = tdPos(*s2, c2);
            if (p.x > Real::fromInt(11) && p.x < Real::fromInt(14)) CHECK(p.z > Real::fromInt(8) && p.z < Real::fromInt(9));
        }
    }

    // a bridge over open ground: the car on it passes over a parked car and a hero cannot get into a car up there
    const char* bridge = R"([{"id":"bridge","width":1.2,"path":[[8.5,8.5,0],[10.5,8.5,5],[16.5,8.5,5],[18.5,8.5,0]]}])";
    const std::string two = std::string(kDriveStart) + R"(,{"type":"sedan","owner":0,"pos":[13.5,8.5],"facing":0},{"type":"dummy","owner":2,"pos":[15.5,8.5]})";
    auto over = makeSimJson(kDrivingRules, withDecks(two, bridge, false));
    Entity mover = firstOf(*over, "sedan"), parked = kNullEntity;
    over->world().each<game::Unit, Transform>([&](Entity e, game::Unit& u, Transform& t) {
        if (mod(*over).rules().types[u.type].id == "sedan" && t.pos.x > Real::fromInt(13)) parked = e;
    });
    CHECK(parked.valid() && parked != mover);
    const Vec3 parkedAt = tdPos(*over, parked);
    game::drivingSetAutopilot(*over, mover, go);
    bool up = false;
    for (int i = 0; i < 20 * 10 && tdPos(*over, mover).x < Real::fromInt(21); ++i) {
        over->step();
        up = up || game::drivingHeight(*over, mover) == Real::fromInt(5);
    }
    CHECK(up && tdPos(*over, mover).x >= Real::fromInt(21) && tdPos(*over, parked) == parkedAt);
    CHECK(over->world().get<game::Unit>(parked).hp == Real::fromInt(400) && over->world().get<game::Unit>(mover).hp == Real::fromInt(400));
    CHECK(game::drivingDeckOf(*over, parked) == -1);

    // bad maps are refused with a readable message
    auto bad = [&](const char* decks, const char* what) {
        try { makeSimJson(kDrivingRules, withDecks(cars, decks, false)); CHECK(false); }
        catch (const std::exception& e) { CHECK(std::string(e.what()).find(what) != std::string::npos); }
    };
    bad(R"([{"id":"a","path":[[1,1]]}])", "at least two points");
    bad(R"([{"id":"a","path":[[1,1],[1,1]]}])", "same place");
    bad(R"([{"id":"a","width":0,"path":[[1,1],[3,1]]}])", "width");
    bad(R"({"a":1})", "expected a list");
}

TEST(driving_locked_cars_stay_shut) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(kDriveStart));
    Entity hero = game::directControlHeroOf(*sim, 1), car = firstOf(*sim, "sedan");
    run(*sim, 0.2);
    CHECK(game::drivingEnterTarget(*sim, mod(*sim), hero) == car && !game::drivingLocked(*sim, car));
    CHECK(game::drivingSetLocked(*sim, car, true) && !game::drivingSetLocked(*sim, hero, true) && game::drivingLocked(*sim, car));
    std::string save = sim->serialize(), err;
    auto copy = makeSimJson(kDrivingRules, directControlMap(kDriveStart));
    CHECK(copy->deserialize(save, &err) && copy->checksum() == sim->checksum() && game::drivingLocked(*copy, firstOf(*copy, "sedan")));
    enterKey(*sim, 1);
    run(*sim, 0.3);
    CHECK(!game::drivingIsDriving(*sim, hero) && game::drivingEnterTarget(*sim, mod(*sim), hero) == car);   // the door is locked
    game::drivingSetLocked(*sim, car, false);
    enterKey(*sim, 1);
    run(*sim, 0.3);
    CHECK(game::drivingIsDriving(*sim, hero) && !game::drivingEnterTarget(*sim, mod(*sim), hero).valid());
}

TEST(driving_wreck_throws_the_driver_out) {
    auto sim = makeSimJson(kDrivingRules, directControlMap(kDriveStart));
    auto& w = sim->world();
    Entity hero = game::directControlHeroOf(*sim, 1), car = firstOf(*sim, "sedan");
    enterKey(*sim, 1);
    run(*sim, 0.3);
    CHECK(game::drivingIsDriving(*sim, hero));
    w.get<game::Unit>(car).hp = Real{};
    run(*sim, 0.3);
    CHECK(!game::drivingIsDriving(*sim, hero) && !game::drivingCar(*sim, car));
    CHECK(w.alive(hero) && !(w.get<game::Unit>(hero).flags & game::kUnitInCargo));
    CHECK(w.get<game::Unit>(hero).hp == Real::fromInt(70));           // wreckDamage 30
}

TEST(driving_determinism_save_and_rollback) {
    const std::string map = directControlMap(R"({"type":"guy","owner":1,"pos":[4.5,7.4]},{"type":"sedan","owner":0,"pos":[4.5,8.5]},
        {"type":"ped","owner":2,"pos":[9.5,8.7]},{"type":"sedan","owner":0,"pos":[8.5,4.5]},{"type":"dummy","owner":2,"pos":[30.5,1.5]})");
    auto play = [&](Simulation& sim, std::vector<uint64_t>* sums) {
        enterKey(sim, 1);
        for (int i = 0; i < 400; ++i) {
            if (i == 10) steer(sim, 1, kNorth);
            if (i == 90) steer(sim, 1, Vec3{Real::fromInt(-1), Real{}, Real::fromInt(-1)}, 1000, false, {});
            if (i == 200) steer(sim, 1, kSouth);
            if (i == 320) steer(sim, 1, {}, 0);
            sim.step();
            if (sums && i % 40 == 0) sums->push_back(sim.checksum());
        }
    };
    auto s1 = makeSimJson(kDrivingRules, map, 3), s2 = makeSimJson(kDrivingRules, map, 3);
    std::vector<uint64_t> c1, c2;
    play(*s1, &c1);
    play(*s2, &c2);
    CHECK(c1 == c2 && c1.front() != c1.back());
    std::string save = s1->serialize();
    auto s3 = makeSimJson(kDrivingRules, map, 3);
    std::string err;
    CHECK(s3->deserialize(save, &err));
    CHECK(s3->checksum() == s1->checksum());
    steer(*s1, 1, kNorth); steer(*s3, 1, kNorth);
    run(*s1, 1.5); run(*s3, 1.5);
    CHECK(s3->checksum() == s1->checksum());
    SimSnapshot snap;
    s1->saveState(snap);
    steer(*s1, 1, kEast);
    run(*s1, 1.0);
    const uint64_t after = s1->checksum();
    s1->loadState(snap);
    steer(*s1, 1, kEast);
    run(*s1, 1.0);
    CHECK(s1->checksum() == after);
}

TEST(driving_games_without_the_block_are_untouched) {
    auto sim = makeSimJson(kDirectControlRules, directControlMap(R"({"type":"drone","owner":1,"pos":[6.5,8.5]},{"type":"dummy","owner":2,"pos":[30.5,1.5]})"));
    CHECK(!game::drivingData(sim->world()) && !game::drivingDecks(*sim));
    enterKey(*sim, 1);   // ignored
    run(*sim, 0.2);
    CHECK(sim->world().alive(game::directControlHeroOf(*sim, 1)));
}

TEST(driving_steer_procedural_turns_front_wheels) {
    // "steer": the node turns about its axis by the host's steering angle, clamped to the limit; listed before the
    // wheel's spin the wheel rolls in its turned frame
    render::ProcAnim steer;
    steer.channel = render::ProcAnim::Rotate; steer.axis = {0, 1, 0}; steer.special = render::ProcAnim::Steer; steer.amp = 1; steer.limit = 0.5f; steer.node = 0;
    std::vector<render::ProcAnim> mods{steer};
    std::vector<render::ProcRuntime> rt;
    render::Pose pose(1);
    render::mat4 xf = render::mat4::identity();
    render::ProcInputs in;
    in.dt = 0.016f; in.steer = 0.3f;
    render::applyProcedural(mods, in, rt, pose, xf);
    CHECK(std::abs(pose[0].r.y - std::sin(0.15f)) < 1e-3f && std::abs(pose[0].r.w - std::cos(0.15f)) < 1e-3f);
    pose[0] = {};
    in.steer = -2;   // past the limit
    render::applyProcedural(mods, in, rt, pose, xf);
    CHECK(std::abs(pose[0].r.y + std::sin(0.25f)) < 1e-3f);
}

// Races (rules "race" + map "race", the format every project shares: docs/races.md) with the driving host: a
// rectangular course, two cars. Player 1's hero is seated at the start and cannot get out; the bots race one lap;
// the race decides the match; twins and a mid-race save stay bit-identical.
namespace {
std::string raceMap(bool firstIsBot) {
    std::string rows;
    for (int y = 0; y < 24; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(40, '.') + "\"";
    std::string line;
    auto add = [&](double x, double z) { char b[48]; std::snprintf(b, sizeof b, "%s[%.1f,%.1f]", line.empty() ? "" : ",", x, z); line += b; };
    for (int x = 8; x < 32; x += 2) add(x, 6);
    for (int z = 6; z < 18; z += 2) add(32, z);
    for (int x = 32; x > 8; x -= 2) add(x, 18);
    for (int z = 18; z > 6; z -= 2) add(8, z);
    return std::string(R"({"size":[40,24],"players":[{"name":"A","team":1)") + (firstIsBot ? R"(,"bot":true)" : "") +
        R"(},{"name":"B","team":2,"bot":true}],"terrain":{"rows":[)" + rows + R"(]},
      "entities":[{"type":"guy","owner":1,"pos":[5.5,11.5]},{"type":"sedan","owner":1,"pos":[7.5,10.5]},{"type":"sedan","owner":2,"pos":[8.5,8.5]}],
      "race":{"laps":1,"checkpoints":[{"x":20,"z":6,"yaw":0.25,"width":5},{"x":32,"z":12,"yaw":0,"width":5},
                                       {"x":20,"z":18,"yaw":-0.25,"width":5},{"x":8,"z":12,"yaw":0.5,"width":5}],
              "grid":[{"x":7.5,"z":10.5,"yaw":0.5},{"x":8.5,"z":8.5,"yaw":0.5}],"line":[)" + line + "]}}";
}
const char* kRaceRules = R"J({
  "victory": "noUnits",
  "resources": {"gold": {"start": 0}},
  "directControl": {"heroes": ["guy"], "autoFire": false},
  "driving": {"metersPerCell": 4, "vehicles": {"sedan": {"length": 1.1, "width": 0.5, "wheeled": {"massMilli": 1200000}}}},
  "race": {"countdownTicks": 40, "finishGraceTicks": 400, "vehicles": {"botMaxSpeedMilli": 22000, "botCornerAccelMilli": 6000}},
  "types": {
    "guy":   {"health": {"max": 100}, "move": {"speed": 4, "radius": 0.3}, "sight": 10},
    "sedan": {"health": {"max": 400}, "move": {"speed": 0, "radius": 0.5}, "sight": 2}
  }
})J";
} // namespace

TEST(driving_race_shared_format_bots_finish_and_restore) {
    auto sim = makeSimJson(kRaceRules, raceMap(true)), twin = makeSimJson(kRaceRules, raceMap(true));
    CHECK(game::drivingRacing(*sim));
    std::string save;uint64_t at = 0;
    for (int i = 0; i < 6000 && !sim->result(); ++i) {
        sim->step(); twin->step();
        if (i == 30) { auto v = game::drivingRaceView(*sim, 1); CHECK(v.enabled && v.racers == 2 && v.countdownTicks > 0); }
        if (i == 200) { save = sim->serialize(); at = sim->tick(); }
        if (i % 97 == 0) CHECK(sim->checksum() == twin->checksum());
    }
    auto v = game::drivingRaceView(*sim, 1);
    CHECK(sim->result() == 1 || sim->result() == 2);
    CHECK(v.phase == 2 && v.winner >= 1 && v.order.size() == 2);
    // restore mid-race: the same continuation as the twin
    auto copy = makeSimJson(kRaceRules, raceMap(true));
    std::string err;
    CHECK(!save.empty() && copy->deserialize(save, &err));
    auto replay = makeSimJson(kRaceRules, raceMap(true));
    while (replay->tick() < at) replay->step();
    CHECK(copy->checksum() == replay->checksum());
    for (int i = 0; i < 300; ++i) { copy->step(); replay->step(); }
    CHECK(copy->checksum() == replay->checksum());
}

TEST(driving_race_seats_the_hero_and_holds_the_doors) {
    auto sim = makeSimJson(kRaceRules, raceMap(false));
    sim->step();
    const Entity hero = game::directControlHeroOf(*sim, 1);
    const vehicles::VehicleDrive* car = game::drivingCarOf(*sim, hero);
    CHECK(car != nullptr);
    enterKey(*sim, 1); sim->step();
    CHECK(game::drivingCarOf(*sim, hero) != nullptr);        // racers stay at the wheel
    // countdown: the brakes hold even with the stick forward
    for (int i = 0; i < 30; ++i) { steer(*sim, 1, {Real{}, Real{}, Real::fromInt(-1)}); sim->step(); }
    CHECK(fxAbs(game::drivingSpeed(*sim, game::drivingVehicleOf(*sim, hero))) < Real::fromRatio(1, 10));
    // a map without "race" keeps racing off
    auto plain = Json::parse(raceMap(false)); plain.erase("race");
    auto free = makeSimJson(kRaceRules, plain.dump(-1));
    CHECK(!game::drivingRacing(*free));
}
