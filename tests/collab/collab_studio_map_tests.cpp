// COLLAB stage C3: a Studio map as a collaborative document. Codec round trip (tiles, layers, entities),
// tile-scoped diffs, and two Studios (host + participant over a real WebSocket on 127.0.0.1) editing one map:
// convergence, concurrent terrain and object edits, per-author undo, ids for entities that had none.
#include <chrono>
#include <cstdio>
#include <thread>
#include "apps/editor/core/MapCollab.h"
#include "apps/editor/core/MapCollabSession.h"
#include "apps/editor/core/MapCollabPresence.h"
#include "apps/editor/core/MapCollabJournal.h"
#include <memory>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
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
    spin(host, hostMap, guest, joinMap, 20000, [&] { return guest.status().getStr("link") == "joined" && joinMap.data.w == 70; });
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));
    CHECK(host.status()["peers"].size() == 1 && host.status()["peers"][0].getStr("kind") == "agent");

    // Concurrent edits: host paints terrain in one corner, guest moves the tree and paints another corner.
    hostMap.beginEdit(); hostMap.paint(2, 40, 2, '~'); hostMap.touched();
    joinMap.beginEdit(); joinMap.data.entities[0].x = 9.5f; joinMap.raise(66, 3, 2, 20); joinMap.touched();
    spin(host, hostMap, guest, joinMap, 20000, [&] {
        return std::abs(hostMap.data.entities[0].x - 9.5f) < 0.01f && joinMap.data.cells[joinMap.data.idx(2, 40)] == '~';
    });
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));
    CHECK(hostMap.data.cells[hostMap.data.idx(2, 40)] == '~' && hostMap.data.heights[hostMap.data.idx(66, 3)] > 0);

    // Guest's undo reverts the guest's edit only: the tree goes back, the host's water stays.
    const Json u = guest.undo(joinMap, net::nowMs());
    CHECK(u.getInt("applied") >= 1);
    spin(host, hostMap, guest, joinMap, 20000, [&] { return std::abs(hostMap.data.entities[0].x - 3.25f) < 0.01f; });
    CHECK(std::abs(hostMap.data.entities[0].x - 3.25f) < 0.01f && hostMap.data.heights[hostMap.data.idx(66, 3)] == 0);
    CHECK(hostMap.data.cells[hostMap.data.idx(2, 40)] == '~');
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));

    // Remote edits never enter the local snapshot history: the host's own undo depth is unchanged by them.
    const size_t depth = hostMap.undoDepth();
    joinMap.beginEdit(); joinMap.data.entities[1].owner = 2; joinMap.touched();
    spin(host, hostMap, guest, joinMap, 20000, [&] { return hostMap.data.entities[1].owner == 2; });
    CHECK(hostMap.data.entities[1].owner == 2 && hostMap.undoDepth() == depth);

    // Presence travels.
    guest.setPresence(Json::parse(R"({"status":"Placing rocks","cursor":{"x":1,"y":0,"z":2}})"));
    spin(host, hostMap, guest, joinMap, 20000, [&] { return host.status()["peers"][0]["state"].getStr("status") == "Placing rocks"; });
    CHECK(host.status()["peers"][0]["state"].getStr("status") == "Placing rocks");

    // C5: the guest's view (camera + selection) merges into presence without dropping other keys, and the
    // host turns it into a Scene mark; an unchanged view is not resent.
    const float eye[3] = {10, 8, 10}, target[3] = {2, 0, 3};
    CHECK(guest.mergePresence(collabViewPresence(eye, target, {"entity:@tree_1"})));
    CHECK(!guest.mergePresence(collabViewPresence(eye, target, {"entity:@tree_1"})));
    spin(host, hostMap, guest, joinMap, 20000, [&] { return !collabPeerMarks(host.status()).empty() &&
                                                         collabPeerMarks(host.status())[0].hasCamera; });
    const auto marks = collabPeerMarks(host.status());
    CHECK(marks.size() == 1 && marks[0].kind == "agent" && marks[0].selection.size() == 1 &&
          marks[0].selection[0] == "entity:@tree_1" && std::abs(marks[0].eye[1] - 8.0f) < 1e-3f);
    CHECK(host.status()["peers"][0]["state"].getStr("status") == "Placing rocks");
    CHECK(guest.mergePresence(Json::parse(R"({"status":null})")) && !guest.presence().has("status"));
    CHECK(collabPeerMarks(guest.status()).size() == 1 && collabPeerMarks(guest.status())[0].name == "Anna");
    guest.leave();
    spin(host, hostMap, guest, joinMap, 20000, [&] { return host.status()["peers"].size() == 0; });
    CHECK(host.status()["peers"].size() == 0);
}
namespace fs = std::filesystem;
void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}
// Saves like Studio does (temp file + rename), so a poll never sees a half-written file and a remote write
// landing at the same moment cannot be lost into an unlinked inode.
void saveFile(const fs::path& p, const std::string& text) {
    const fs::path tmp = p.parent_path() / ("." + p.filename().string() + ".save");
    writeFile(tmp, text);
    fs::rename(tmp, p);
}
std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
Json readJson(const fs::path& p) { try { return Json::parse(readFile(p)); } catch (...) { return Json(); } }

void testFilesUnit() {
    CHECK(CollabProjectFiles::shareablePath("content/materials/stone.json"));
    CHECK(!CollabProjectFiles::shareablePath("content/../game.json") && !CollabProjectFiles::shareablePath("content/.hidden/a.json"));
    CHECK(!CollabProjectFiles::shareablePath("rules.json") && !CollabProjectFiles::shareablePath("content/a.png"));
    CHECK(!CollabProjectFiles::shareablePath("content/a\\b.json") && !CollabProjectFiles::shareablePath("content//a.json"));
    CHECK(!CollabProjectFiles::shareablePath("content/c:/a.json") && !CollabProjectFiles::shareablePath("content/.aiverse-collab-a.json.tmp"));

    const fs::path root = fs::temp_directory_path() / ("aiverse-collab-files-" + std::to_string(std::random_device{}()));
    fs::remove_all(root);
    writeFile(root / "content/a.json", R"({"x":1})");
    writeFile(root / "content/sub/b.json", R"({"list":[1,2]})");
    writeFile(root / "content/bad.json", "{not json");
    writeFile(root / "content/big.json", "[" + std::string(3000, ' ') + "]");
    writeFile(root / "content/tex.png", "png");
    CollabProjectFiles::Limits limits; limits.maxFileBytes = 2048;
    CollabProjectFiles f(limits);
    f.reset(root.string(), "test");
    Json files = f.scan();
    CHECK(files.size() == 2 && files.has("content/a.json") && files.has("content/sub/b.json"));
    CHECK(!f.changedOnDisk(1));
    // A shared file that is half-written (invalid) keeps its shared value instead of reading as a deletion.
    Json shared = files;
    writeFile(root / "content/a.json", R"({"x":)");
    CHECK(f.changedOnDisk(5000));
    CHECK(f.scan(shared)["content/a.json"].getInt("x") == 1);
    // Remote apply: changed file written, unsafe key skipped, removed file moved to the backup folder.
    Json next = Json::parse(R"({"content/a.json":{"x":2},"content/new/c.json":{"y":true},"content/../evil.json":{}})");
    auto r = f.apply(shared, next, false);
    CHECK(r.written == 2 && r.removed == 1 && !r.error.empty());
    CHECK(readJson(root / "content/a.json").getInt("x") == 2 && readJson(root / "content/new/c.json").getBool("y"));
    CHECK(!fs::exists(root / "content/sub/b.json") && fs::exists(root / ".aiverse-cache/collab-backup/test/content/sub/b.json"));
    CHECK(!fs::exists(root / "evil.json"));
    CHECK(!f.changedOnDisk(10000));   // own writes are not reported as local edits
    // Same-size rewrite that keeps the mtime (one coarse timestamp tick): caught by the racy content check.
    {
        // The previous apply and poll can outlive the 3 s hash window on a busy disk.
        // Model one coarse tick with a fixed, slightly future file timestamp. Read it
        // back after filesystem rounding and establish a fresh baseline for this case.
        const auto file = root / "content/a.json";
        fs::last_write_time(file, fs::file_time_type::clock::now() + std::chrono::minutes(1));
        const auto mtime = fs::last_write_time(file);
        CHECK(f.scan()["content/a.json"].getInt("x") == 2);
        const std::string before = readFile(file);
        std::string after = before;
        const auto digit = after.find('2');
        CHECK(digit != std::string::npos);
        after[digit] = '7';
        writeFile(file, after);
        fs::last_write_time(file, mtime);
        CHECK(fs::last_write_time(file) == mtime);
        CHECK(f.changedOnDisk(15000));
        CHECK(f.scan()["content/a.json"].getInt("x") == 7);
        CHECK(!f.changedOnDisk(20000));
        writeFile(file, before);
        fs::last_write_time(file, mtime);
        CHECK(fs::last_write_time(file) == mtime);
        CHECK(f.changedOnDisk(25000));
        CHECK(f.scan()["content/a.json"].getInt("x") == 2);
    }
    // First join: a differing local copy is backed up before it is replaced; an equal one is left untouched.
    writeFile(root / "content/a.json", R"({"x":  2})");
    writeFile(root / "content/d.json", R"({"mine":1})");
    r = f.apply(Json(), Json::parse(R"({"content/a.json":{"x":2},"content/d.json":{"theirs":1}})"), true);
    CHECK(r.written == 1 && r.backedUp == 1 && readFile(root / "content/a.json") == R"({"x":  2})");
    CHECK(readJson(root / ".aiverse-cache/collab-backup/test/content/d.json").getInt("mine") == 1);
#ifndef _WIN32
    // A symlinked directory is never followed for reading or writing.
    fs::create_directories(root / "outside");
    fs::create_directory_symlink(root / "outside", root / "content/link");
    r = f.apply(Json(), Json::parse(R"({"content/link/x.json":{"a":1}})"), false);
    CHECK(r.written == 0 && !fs::exists(root / "outside/x.json"));
    writeFile(root / "outside/y.json", "{}");
    CHECK(!f.scan().has("content/link/y.json"));
#endif
    fs::remove_all(root);
}

void testFilesTwoStudios() {
    const fs::path base = fs::temp_directory_path() / ("aiverse-collab-two-" + std::to_string(std::random_device{}()));
    const fs::path hostDir = base / "host", guestDir = base / "guest";
    fs::remove_all(base);
    writeFile(hostDir / "content/materials/stone.json", R"({"name":"Stone","roughness":0.8,"color":[0.5,0.5,0.5]})");
    writeFile(guestDir / "content/materials/stone.json", R"({"name":"Old stone"})");
    writeFile(guestDir / "content/graphs/only-guest.json", R"({"nodes":[]})");
    MapDoc hostMap, joinMap;
    buildMap(hostMap);
    MapCollabSession host, guest;
    host.setProjectDir(hostDir.string());
    guest.setProjectDir(guestDir.string());
    Json st;
    try { st = host.host(hostMap, "127.0.0.1", 0, true, {"Anna", "human", ""}); }
    catch (const std::exception& e) { std::printf("collab host unavailable (%s); skipped\n", e.what()); fs::remove_all(base); return; }
    guest.join(st.getStr("invite"), {"Bo", "human", ""});
    const fs::path gStone = guestDir / "content/materials/stone.json", hStone = hostDir / "content/materials/stone.json";
    spin(host, hostMap, guest, joinMap, 20000, [&] { return readJson(gStone).getStr("name") == "Stone"; });
    CHECK(readJson(gStone).getStr("name") == "Stone");
    CHECK(guest.status()["files"].getInt("backedUp") == 1 &&
          guest.status()["files"].getStr("backupFolder").rfind(".aiverse-cache/collab-backup/", 0) == 0);
    // The guest's own extra file joins the session.
    spin(host, hostMap, guest, joinMap, 20000, [&] { return fs::exists(hostDir / "content/graphs/only-guest.json"); });
    CHECK(fs::exists(hostDir / "content/graphs/only-guest.json"));

    // Different fields of one material edited on both sides merge. The host's edit keeps the file's size, so
    // it is only seen through the racy-stamp content check when the mtime did not move (coarse clocks, load).
    saveFile(hStone, R"({"name":"Stone","roughness":0.3,"color":[0.5,0.5,0.5]})");
    saveFile(gStone, R"({"name":"Granite","roughness":0.8,"color":[0.5,0.5,0.5]})");
    spin(host, hostMap, guest, joinMap, 20000, [&] {
        const Json h = readJson(hStone), g = readJson(gStone);
        return h.getStr("name") == "Granite" && h["roughness"].toDouble() < 0.5 &&
               g.getStr("name") == "Granite" && g["roughness"].toDouble() < 0.5;
    });
    const Json h = readJson(hStone), g = readJson(gStone);
    if (!(h.getStr("name") == "Granite" && g["roughness"].toDouble() < 0.5))
        std::printf("material merge: host %s guest %s\n", h.dump().c_str(), g.dump().c_str());
    CHECK(h.getStr("name") == "Granite" && std::abs(h["roughness"].toDouble() - 0.3) < 1e-9);
    CHECK(g.getStr("name") == "Granite" && std::abs(g["roughness"].toDouble() - 0.3) < 1e-9);
    CHECK(host.filesRevision() >= 1 && guest.filesRevision() >= 2);

    // Deleting a file on one side moves the other side's copy to its backup folder.
    fs::remove(hostDir / "content/graphs/only-guest.json");
    spin(host, hostMap, guest, joinMap, 20000, [&] { return !fs::exists(guestDir / "content/graphs/only-guest.json"); });
    CHECK(!fs::exists(guestDir / "content/graphs/only-guest.json"));
    bool backedUp = false;
    for (const auto& e : fs::recursive_directory_iterator(guestDir / ".aiverse-cache/collab-backup"))
        backedUp = backedUp || e.path().filename() == "only-guest.json";
    CHECK(backedUp);
    // The map still syncs alongside the files.
    CHECK(sameEntities(hostMap.data, joinMap.data));
    guest.leave();
    host.leave();
    fs::remove_all(base);
}

void testJournalRecovery() {
    const fs::path base = fs::temp_directory_path() / ("aiverse-collab-journal-" + std::to_string(std::random_device{}()));
    fs::remove_all(base);
    const fs::path project = base / "game";
    fs::create_directories(project / "maps");
    writeFile(project / "content/mat.json", R"({"tint":1})");
    MapDoc hostMap, joinMap;
    buildMap(hostMap);
    hostMap.path = (project / "maps/level.json").string();
    MapData expected;
    {
        auto host = std::make_unique<MapCollabSession>();
        MapCollabSession guest;
        host->setProjectDir(project.string());
        Json st;
        try { st = host->host(hostMap, "127.0.0.1", 0, true, {"Anna", "human", ""}); }
        catch (const std::exception& e) { std::printf("collab host unavailable (%s); skipped\n", e.what()); fs::remove_all(base); return; }
        CHECK(CollabJournal::exists(project.string()));
        guest.join(st.getStr("invite"), {"Bo", "human", ""});
        spin(*host, hostMap, guest, joinMap, 20000, [&] { return guest.status().getStr("link") == "joined" && joinMap.data.w == 70; });
        joinMap.beginEdit(); joinMap.data.entities[0].x = 21.5f; joinMap.paint(1, 1, 1, '~'); joinMap.touched();
        spin(*host, hostMap, guest, joinMap, 20000, [&] { return std::abs(hostMap.data.entities[0].x - 21.5f) < 0.01f; });
        hostMap.beginEdit(); hostMap.data.entities[1].owner = 3; hostMap.touched();
        spin(*host, hostMap, guest, joinMap, 20000, [&] { return joinMap.data.entities[1].owner == 3; });
        // History with authors, newest first.
        const Json h = host->history();
        CHECK(h.size() >= 2 && h[0].getStr("name") == "Anna" && h[1].getStr("name") == "Bo");
        const Json gh = guest.history();
        CHECK(gh.size() >= 2 && gh[0].getStr("name") == "Anna" && gh[1].getStr("name") == "You");
        expected = hostMap.data;
        guest.leave();
        host.reset();   // the hosting Studio "crashes": no leave, the journal stays
    }
    // A torn last line (power cut mid-write) is ignored.
    { std::ofstream(CollabJournal::pathFor(project.string()), std::ios::binary | std::ios::app) << R"({"seq":99,"t":1,"ch)"; }
    MapDoc restored;
    restored.reset(8, 8);
    restored.path = (project / "maps/level.json").string();
    MapCollabSession again;
    again.setProjectDir(project.string());
    const Json rec = again.recovery();
    CHECK(rec.getStr("map") == "maps/level.json" && rec.getInt("changes") >= 2);
    MapDoc wrong; wrong.reset(4, 4); wrong.path = (project / "maps/other.json").string();
    bool refused = false;
    try { again.hostRecovered(wrong, "127.0.0.1", 0, true, {"Anna", "human", ""}); } catch (const std::exception&) { refused = true; }
    CHECK(refused && !again.active());
    fs::remove(project / "content/mat.json");   // lost with the crash: restored from the journal
    again.hostRecovered(restored, "127.0.0.1", 0, true, {"Anna", "human", ""});
    CHECK(again.active() && sameGrids(restored.data, expected) && sameEntities(restored.data, expected));
    CHECK(std::abs(restored.data.entities[0].x - 21.5f) < 0.01f && restored.data.entities[1].owner == 3);
    CHECK(readJson(project / "content/mat.json").getInt("tint") == 1);
    again.leave();   // clean end removes the journal
    CHECK(!CollabJournal::exists(project.string()) && again.recovery().size() == 0);

    // A damaged middle line is reported, not half-applied.
    fs::create_directories(project / ".aiverse-cache");
    writeFile(CollabJournal::pathFor(project.string()), R"({"type":"aiverse-collab-journal","v":1,"map":"m","doc":{"map":{}}})" "\n{oops\n{}\n");
    CollabJournal::Recovered r;
    std::string err;
    CHECK(!CollabJournal::read(project.string(), r, &err) && err.find("damaged") != std::string::npos);
    writeFile(CollabJournal::pathFor(project.string()), "{}\n");
    CHECK(!CollabJournal::read(project.string(), r, &err));
    fs::remove_all(base);
}

void testThroughRelay() {
    collab::RelayServer relay;
    if (!relay.listen(0, true)) { std::printf("relay listen unavailable; skipped\n"); return; }
    MapDoc hostMap, joinMap;
    buildMap(hostMap);
    MapCollabSession host, guest;
    host.setRelay("127.0.0.1:" + std::to_string(relay.port()));
    const Json st = host.host(hostMap, "", 0, false, {"Anna", "human", ""});
    CHECK(st.getStr("invite").find("aiverse-collab:1:relay+ws://127.0.0.1:") == 0);
    guest.join(st.getStr("invite"), {"Bo", "human", ""});
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (std::chrono::steady_clock::now() < deadline) {
        const uint64_t now = net::nowMs();
        relay.poll(now);
        host.sync(hostMap, true, "Edit", now);
        guest.sync(joinMap, true, "Edit", now);
        relay.poll(now);
        if (guest.status().getStr("link") == "joined" && joinMap.data.w == 70) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(host.status()["relay"].getBool("registered") && host.status()["relay"].getStr("url").rfind("ws://127.0.0.1:", 0) == 0);
    CHECK(sameGrids(hostMap.data, joinMap.data) && sameEntities(hostMap.data, joinMap.data));
    joinMap.beginEdit(); joinMap.data.entities[0].x = 33.0f; joinMap.touched();
    const auto deadline2 = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (std::chrono::steady_clock::now() < deadline2 && std::abs(hostMap.data.entities[0].x - 33.0f) > 0.01f) {
        const uint64_t now = net::nowMs();
        relay.poll(now); host.sync(hostMap, true, "Edit", now); guest.sync(joinMap, true, "Edit", now); relay.poll(now);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(std::abs(hostMap.data.entities[0].x - 33.0f) < 0.01f);
    guest.leave(); host.leave();
    // Bad relay addresses are refused before anything opens.
    MapCollabSession bad;
    bad.setRelay("wss://relay.example.org/x");
    bool refused = false;
    try { bad.host(hostMap, "", 0, false, {"Anna", "human", ""}); } catch (const std::exception&) { refused = true; }
    CHECK(refused && !bad.active());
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
    testFilesUnit();
    testFilesTwoStudios();
    testJournalRecovery();
    testThroughRelay();
    testTwoStudios();
    std::printf("collab studio map tests passed\n");
    return 0;
}
