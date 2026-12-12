// LivePatch Stage 40: type look authoring (look:<type>) and one object's look (entity-look:INDEX:GEN).
#include "engine/livepatch/LookPatch.h"
#include <cstdlib>
#include <iostream>
#include <map>

using namespace aiverse;
using namespace aiverse::livepatch;
static void check(bool b, const char* what) { if (!b) { std::cerr << "look_patch: " << what << "\n"; std::abort(); } }
static std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
struct Allow final : Verifier { bool verify(const Envelope&, std::span<const std::uint8_t>) noexcept override { return true; } };

int main() {
    check(parseLookAddress("look:tower") == std::string("tower"), "look address");
    for (const char* bad : {"look:", "look:a b", "look:a/b", "tower", "look:x:y"}) check(!parseLookAddress(bad), bad);
    const Json view = Json::parse(R"({"shape":"tower","portrait":{"model":"p.gltf"}})");
    auto next = applyLookEdit(view, bytes(R"({"set":{"shape":"house","materials":{"*":"steel"}},"remove":["shape"]})"));
    check(next && !next->has("shape") && (*next)["materials"]["*"].str() == "steel" && next->has("portrait"), "set/remove");
    for (const char* bad : {R"({"set":{"model":"x.glb"}})", R"({"set":{}})", R"({"other":1})", R"([1])",
                            R"({"remove":["portrait"]})", R"({"set":{"shape":"a"},"x":1})"})
        check(!applyLookEdit(view, bytes(bad)), bad);

    // Fake owner: views by type id, a reload that refuses shape "broken", readiness pending once.
    std::map<std::string, Json> views{{"tower", view}};
    int pendingPolls = 1, writes = 0;
    LookPatchHost host{
        [] { return true; },
        [&](const std::string& t) -> std::optional<Json> { auto it = views.find(t); if (it == views.end()) return {}; return it->second; },
        [&](const std::string& t, const Json& v) { ++writes; if (v.getStr("shape") == "broken") return false; views[t] = v; return true; },
        [&](const std::string&, const Json&) { return pendingPolls-- > 0 ? Preparation::Pending : Preparation::Ready; }};
    LookPatchAdapter adapter(host);
    check(adapter.supports(Kind::Material, "look:tower") && !adapter.supports(Kind::Material, "material:1:0:0"), "supports");
    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 7};
    const Barrier barrier{scope, 9, true, true, true};
    Allow allow;
    Session s;
    check(s.open(barrier) == Result::Ok, "open");
    Envelope e{scope, std::string(32, 'd'), std::string(64, 'e'), 0, 9, Kind::Material, "look:tower"};
    auto payload = bytes(R"({"set":{"shape":"house"}})");
    check(s.stage(barrier, e, payload, allow, adapter) == Result::Ok, "stage");
    check(s.preview(barrier, e.patchId) == Result::Preparing && writes == 0, "pending while pipelines compile");
    check(s.preview(barrier, e.patchId) == Result::Ok && views["tower"].getStr("shape") == "house", "preview");
    check(s.rollback(barrier, e.patchId) == Result::Ok && views["tower"].getStr("shape") == "tower", "rollback");
    auto broken = adapter.prepare(e, bytes(R"({"set":{"shape":"broken"}})"));
    check(broken && broken->poll() == Preparation::Ready && broken->publish() == Mutation::Unchanged &&
          views["tower"].getStr("shape") == "tower", "refused reload keeps the old look");

    // Entity look.
    check(parseEntityLookAddress("entity-look:3:1") == std::pair<std::uint32_t, std::uint32_t>{3, 1}, "entity address");
    for (const char* bad : {"entity-look:3", "entity-look:03:1", "entity-look:a:1", "entity:3:1"}) check(!parseEntityLookAddress(bad), bad);
    auto find = [](const std::string& t) { return t == "scout" ? 0 : t == "knight" ? 2 : -1; };
    auto v = applyEntityLookEdit(std::nullopt, bytes(R"({"type":"knight","variant":1,"scale":[2,2,2]})"), find);
    check(v && v->type == 2 && v->variant == 1 && v->scale[1] == 2, "entity look values");
    auto cleared = applyEntityLookEdit(v, bytes(R"({"type":null,"variant":null,"scale":null})"), find);
    check(cleared && cleared->empty(), "nulls clear");
    for (const char* bad : {R"({"type":"nope"})", R"({"variant":1.5})", R"({"scale":[0,1,1]})", R"({"tint":1})", "{}"})
        check(!applyEntityLookEdit(std::nullopt, bytes(bad), find), bad);
    // Stage 43: this object's own materials.
    auto mats = applyEntityLookEdit(std::nullopt, bytes(R"({"materials":{"*":"gold","Body":"stone"}})"), find);
    check(mats && mats->materials.size() == 2 && mats->materials.at("*") == "gold" && !mats->empty(), "entity materials");
    auto one = applyEntityLookEdit(mats, bytes(R"({"materials":{"Body":null}})"), find);
    check(one && one->materials.size() == 1 && one->materials.count("*") == 1, "null removes one slot");
    auto none = applyEntityLookEdit(one, bytes(R"({"materials":null})"), find);
    check(none && none->empty(), "null clears every per-object material");
    for (const char* bad : {R"({"materials":{"*":3}})", R"({"materials":{}})", R"({"materials":{"":"gold"}})", R"({"materials":"gold"})"})
        check(!applyEntityLookEdit(std::nullopt, bytes(bad), find), bad);
    std::map<std::uint64_t, EntityLookValue> table;
    EntityLookHost eh{
        [] { return true; },
        [](EntityLookHost::Address a) { return a.first == 3 && a.second == 1; },
        find,
        [&](EntityLookHost::Address a) -> std::optional<EntityLookValue> {
            auto it = table.find(a.first); if (it == table.end()) return std::nullopt; return it->second; },
        [&](EntityLookHost::Address a, const std::optional<EntityLookValue>& l) {
            if (l) table[a.first] = *l; else table.erase(a.first); return true; }};
    EntityLookAdapter ea(eh);
    Envelope ee{scope, std::string(32, 'f'), std::string(64, 'e'), 2, 9, Kind::Material, "entity-look:3:1"};
    check(!ea.prepare(Envelope{scope, ee.patchId, ee.payloadSha256, 2, 9, Kind::Material, "entity-look:3:2"},
                      bytes(R"({"scale":[2,2,2]})")), "stale generation refused");
    auto big = bytes(R"({"scale":[2,2,2]})");
    check(s.stage(barrier, ee, big, allow, ea) == Result::Ok && s.preview(barrier, ee.patchId) == Result::Ok, "entity preview");
    check(table.count(3) && table[3].scale[0] == 2, "entity look published");
    check(s.rollback(barrier, ee.patchId) == Result::Ok && table.empty(), "entity rollback removes the entry");
    std::cout << "look_patch: ok\n";
    return 0;
}
