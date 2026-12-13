// COLLAB stage C3: a Studio map as a collaborative document. Codec round trip (tiles, layers, entities),
// tile-scoped diffs, and two Studios (host + participant over a real WebSocket on 127.0.0.1) editing one map:
// convergence, concurrent terrain and object edits, per-author undo, ids for entities that had none.
#include <chrono>
#include <cstdio>
#include <thread>
#include "apps/editor/core/MapCollab.h"
#include "apps/editor/core/MapCollabSession.h"
#include "apps/editor/core/MapCollabPresence.h"
#include <cmath>
#include "tests/TestCheck.h"

using namespace aiverse;
using namespace aiverse::editor;
using aiverse::editor::MapCollabSession;

#define CHECK AIVERSE_TEST_CHECK

namespace {
bool sameGrids(const MapData& a, const MapData& b) {
    return a.w == b.w && a.h == b.h && a.cells == b.cells && a.levels == b.levels && a.heights == b.heights &&
           a.corners == b.corners && a.regions == b.regions && a.fieldRes == b.fieldRes && a.fieldAmt == b.fieldAmt &&
           a.fieldResources == b.fieldResources && a.detailScale == b.detailScale && a.detail == b.detail &&
           a.detailSplat == b.detailSplat;
}
bool sameEntities(const MapData& a, const MapData& b) {
    if (a.entities.size() != b.entities.size()) return false;
    for (size_t i = 0; i < a.entities.size(); ++i) {
        const auto &x = a.entities[i], &y = b.entities[i];
        if (x.id != y.id || x.type != y.type || x.owner != y.owner || std::abs(x.x - y.x) > 0.006f || std::abs(x.z - y.z) > 0.006f) return false;
    }
    return true;
}

void buildMap(MapDoc& m) {
    m.reset(70, 45);   // not a multiple of the tile size
    m.beginEdit();
    m.paint(5, 5, 3, '~');
    m.paint(60, 40, 2, '#');
    m.raise(30, 20, 4, 16);
    m.setLevel(10, 30, 2, 3);
    m.paintField(50, 10, 3, "gold", 7);
    m.paintRegion(20, 20, 2, 'A');
    m.data.corners.assign(size_t(71 * 46), 0);
    m.data.corners[100] = 1234; m.data.corners[3000] = -77;
    m.data.detailScale = 2;
    m.data.detail.assign(size_t(141 * 91), 0);
    m.data.detail[500] = 4000;
    m.data.detailSplat.assign(m.data.detail.size() * 4, 0);
    m.data.detailSplat[17] = 200;
    DocEntity t; t.id = "tree_1"; t.type = "tree"; t.x = 3.25f; t.z = 4.5f;
    m.data.entities.push_back(t);
    DocEntity r; r.type = "rock"; r.x = 40; r.z = 12; r.owner = 1;   // no id yet
    m.data.entities.push_back(r);
    m.touched();
}

void testCodec() {
    MapDoc m;
    buildMap(m);
    MapCollabCodec codec;
    const Json doc = codec.encode(m);
    MapData back;
    std::string err;
    CHECK(MapCollabCodec::decode(doc, back, &err));
    CHECK(sameGrids(m.data, back));
    CHECK(sameEntities(m.data, back));
    CHECK(back.name == m.data.name && back.players.size() == m.data.players.size());
    // A flat map leaves untouched tiles out.
    CHECK(doc["grid"]["cells"]["t"].size() == 2);   // the two painted spots
    // Re-encoding the decoded map gives the same document.
    MapDoc again; again.data = back;
    MapCollabCodec fresh;
    CHECK(collab::equivalent(fresh.encode(again), doc));

    // An edit in one place changes one tile of that layer, nothing else.
    m.beginEdit();
    m.raise(65, 2, 1, 8);
    m.touched();
    const Json doc2 = codec.encode(m);
    auto ops = collab::diff(doc, doc2);
    CHECK(!ops.empty() && ops.size() <= 2);
    for (const auto& op : ops) CHECK(collab::pathText(op.path).rfind("/grid/heights/t/", 0) == 0);
    // Hostile documents are refused, not crashed on.
    Json bad = doc;
    bad.member("grid").member("cells").member("t").set("99_99", Json::string("AAAA"));
    CHECK(!MapCollabCodec::decode(bad, back, &err));
    Json bad2 = doc;
    bad2.member("grid").member("heights").member("t").set("0_0", Json::string("@@@@"));
    CHECK(!MapCollabCodec::decode(bad2, back, &err));
    std::vector<uint8_t> bytes;
    CHECK(base64Decode(base64Encode(reinterpret_cast<const uint8_t*>("hello!?"), 7), bytes) && bytes.size() == 7);
}

void spin(MapCollabSession& a, MapDoc& ma, MapCollabSession& b, MapDoc& mb, int ms, const std::function<bool()>& done) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        const uint64_t now = net::nowMs();
        a.sync(ma, true, "Edit", now);
        b.sync(mb, true, "Edit", now);
        if (done()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

void testTwoStudios() {
    MapDoc hostMap, joinMap;
    buildMap(hostMap);
    joinMap.reset(16, 16);
    MapCollabSession host, guest;
    Json st;
    try { st = host.host(hostMap, "127.0.0.1", 0, true, {"Anna", "human", ""}); }
    catch (const std::exception& e) { std::printf("collab host unavailable (%s); skipped\n", e.what()); return; }
    CHECK(hostMap.data.entities[1].id == "rock_1");   // ids assigned before sharing
    guest.join(st.getStr("invite"), {"Claude", "agent", ""});
    spin(host, hostMap, guest, joinMap, 5000, [&] { return guest.status().getStr("link") == "joined" && joinMap.data.w == 70; });
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));
    CHECK(host.status()["peers"].size() == 1 && host.status()["peers"][0].getStr("kind") == "agent");

    // Concurrent edits: host paints terrain in one corner, guest moves the tree and paints another corner.
    hostMap.beginEdit(); hostMap.paint(2, 40, 2, '~'); hostMap.touched();
    joinMap.beginEdit(); joinMap.data.entities[0].x = 9.5f; joinMap.raise(66, 3, 2, 20); joinMap.touched();
    spin(host, hostMap, guest, joinMap, 3000, [&] {
        return std::abs(hostMap.data.entities[0].x - 9.5f) < 0.01f && joinMap.data.cells[joinMap.data.idx(2, 40)] == '~';
    });
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));
    CHECK(hostMap.data.cells[hostMap.data.idx(2, 40)] == '~' && hostMap.data.heights[hostMap.data.idx(66, 3)] > 0);

    // Guest's undo reverts the guest's edit only: the tree goes back, the host's water stays.
    const Json u = guest.undo(joinMap, net::nowMs());
    CHECK(u.getInt("applied") >= 1);
    spin(host, hostMap, guest, joinMap, 3000, [&] { return std::abs(hostMap.data.entities[0].x - 3.25f) < 0.01f; });
    CHECK(std::abs(hostMap.data.entities[0].x - 3.25f) < 0.01f && hostMap.data.heights[hostMap.data.idx(66, 3)] == 0);
    CHECK(hostMap.data.cells[hostMap.data.idx(2, 40)] == '~');
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));

    // Remote edits never enter the local snapshot history: the host's own undo depth is unchanged by them.
    const size_t depth = hostMap.undoDepth();
    joinMap.beginEdit(); joinMap.data.entities[1].owner = 2; joinMap.touched();
    spin(host, hostMap, guest, joinMap, 3000, [&] { return hostMap.data.entities[1].owner == 2; });
    CHECK(hostMap.data.entities[1].owner == 2 && hostMap.undoDepth() == depth);

    // Presence travels.
    guest.setPresence(Json::parse(R"({"status":"Placing rocks","cursor":{"x":1,"y":0,"z":2}})"));
    spin(host, hostMap, guest, joinMap, 2000, [&] { return host.status()["peers"][0]["state"].getStr("status") == "Placing rocks"; });
    CHECK(host.status()["peers"][0]["state"].getStr("status") == "Placing rocks");

    // C5: the guest's view (camera + selection) merges into presence without dropping other keys, and the
    // host turns it into a Scene mark; an unchanged view is not resent.
    const float eye[3] = {10, 8, 10}, target[3] = {2, 0, 3};
    CHECK(guest.mergePresence(collabViewPresence(eye, target, {"entity:@tree_1"})));
    CHECK(!guest.mergePresence(collabViewPresence(eye, target, {"entity:@tree_1"})));
    spin(host, hostMap, guest, joinMap, 2000, [&] { return !collabPeerMarks(host.status()).empty() &&
                                                         collabPeerMarks(host.status())[0].hasCamera; });
    const auto marks = collabPeerMarks(host.status());
    CHECK(marks.size() == 1 && marks[0].kind == "agent" && marks[0].selection.size() == 1 &&
          marks[0].selection[0] == "entity:@tree_1" && std::abs(marks[0].eye[1] - 8.0f) < 1e-3f);
    CHECK(host.status()["peers"][0]["state"].getStr("status") == "Placing rocks");
    CHECK(guest.mergePresence(Json::parse(R"({"status":null})")) && !guest.presence().has("status"));
    CHECK(collabPeerMarks(guest.status()).size() == 1 && collabPeerMarks(guest.status())[0].name == "Anna");
    guest.leave();
    spin(host, hostMap, guest, joinMap, 1000, [&] { return host.status()["peers"].size() == 0; });
    CHECK(host.status()["peers"].size() == 0);
}
void testPresenceHelpers() {
    uint8_t rgb[3] = {1, 2, 3};
    CHECK(parseCollabColor("#4F8cff", rgb) && rgb[0] == 0x4f && rgb[1] == 0x8c && rgb[2] == 0xff);
    CHECK(!parseCollabColor("4f8cff", rgb) && !parseCollabColor("#4f8cfg", rgb) && !parseCollabColor("#4f8", rgb));
    CHECK(rgb[0] == 0x4f);   // untouched on failure

    // The orbit recovered from (eye, target) reproduces render::Camera::eye().
    const float target[3] = {3, 1, -2};
    for (float yaw : {0.0f, 0.7f, -2.5f, 3.0f})
        for (float pitch : {-0.6f, 0.0f, 0.4f, 1.4f}) {
            const float dist = 12.5f;
            const float eye[3] = {target[0] + std::sin(yaw) * std::cos(pitch) * dist, target[1] + std::sin(pitch) * dist,
                                  target[2] + std::cos(yaw) * std::cos(pitch) * dist};
            CollabOrbit o;
            CHECK(collabOrbitFromEye(eye, target, o));
            CHECK(std::abs(o.distance - dist) < 1e-3f && std::abs(o.pitch - pitch) < 1e-4f &&
                  std::abs(std::remainder(o.yaw - yaw, 6.2831853f)) < 1e-4f && o.target[2] == -2.0f);
        }
    CollabOrbit o;
    CHECK(!collabOrbitFromEye(target, target, o));
    const float bad[3] = {NAN, 0, 0};
    CHECK(!collabOrbitFromEye(bad, target, o));

    // Hostile or partial status: own actor, offline peers, bad colours and cameras are skipped or ignored.
    const Json st = Json::parse(R"({"active":true,"actor":1,"peers":[
        {"actor":1,"name":"me","online":true,"state":{}},
        {"actor":2,"name":"Bo","color":"#ff0000","kind":"human","online":true,
         "state":{"selection":["entity:@a",5,""],"camera":{"pos":[1,2,3],"target":[0,0,0]}}},
        {"actor":3,"name":"off","online":false,"state":{}},
        {"actor":4,"name":"Claude","color":"red","kind":"agent","online":true,
         "state":{"camera":{"pos":[1,2],"target":[0,0,0]},"agent":{"name":"Claude","status":"Placing trees"}}},
        "junk", {"actor":-5}]})");
    const auto marks = collabPeerMarks(st);
    CHECK(marks.size() == 2);
    CHECK(marks[0].actor == 2 && marks[0].rgb[0] == 255 && marks[0].rgb[1] == 0 && marks[0].selection.size() == 1 &&
          marks[0].hasCamera && marks[0].eye[2] == 3.0f);
    CHECK(marks[1].actor == 4 && !marks[1].hasCamera && marks[1].rgb[0] == 79 && marks[1].agentStatus == "Placing trees");
    CHECK(collabPeerMarks(Json::parse(R"({"active":false,"peers":[{"actor":2}]})")).empty());

    // Rounded to centimetres: jitter below that produces the same patch.
    const float e1[3] = {1.001f, 2, 3}, e2[3] = {1.002f, 2, 3};
    CHECK(collabViewPresence(e1, target, {}).dump(-1) == collabViewPresence(e2, target, {}).dump(-1));
    CHECK(!collabViewPresence(bad, target, {"x"}).has("camera") && collabViewPresence(bad, target, {"x"})["selection"].size() == 1);
}
} // namespace

int main() {
    testCodec();
    testPresenceHelpers();
    testTwoStudios();
    std::printf("collab studio map tests passed\n");
    return 0;
}
