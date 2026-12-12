// LivePatch terrain edits on a paused frame (Kind Logic, target "terrain"): the Session preview -> rollback ->
// accept order against a fake terrain owner, refusals, and that the paused edit equals the shared brush kernel.
#include "engine/livepatch/TerrainPatch.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::livepatch;
namespace tb = aiverse::world::terrain_brush;
static void check(bool b, const char* what) { if (!b) { std::cerr << "terrain_patch: " << what << "\n"; std::abort(); } }
static std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
struct Allow final : Verifier { bool verify(const Envelope&, std::span<const std::uint8_t>) noexcept override { return true; } };

int main() {
    // Fake owner: a 16 x 12 cell map, k = 4, flat at height 2 (32 steps); no splat yet.
    TerrainState live;
    live.w = 16; live.h = 12; live.k = 4;
    live.heights.assign(size_t(live.sw()) * size_t(live.sh()), 32);
    const TerrainState original = live;
    bool paused = true;
    int installs = 0;
    TerrainPatchHost host{
        [&] { return paused; },
        [&](TerrainState& out, std::string*) { out = live; return true; },
        [&](const TerrainState& s) { live = s; ++installs; return true; }};
    TerrainPatchAdapter adapter(host);
    check(adapter.supports(Kind::Logic, "terrain") && !adapter.supports(Kind::Logic, "rules") && !adapter.supports(Kind::Ui, "terrain"),
          "supports");

    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 7};
    const Barrier barrier{scope, 42, true, true, true};
    Allow allow;
    const std::string text = R"({"strokes":[{"tool":"sculpt","op":"raise","points":[[8,6]],"radius":3,"strength":1.5,"hardness":0.4},
        {"tool":"paint","layer":2,"points":[[8,6]],"radius":2,"strength":1}]})";
    auto payload = bytes(text);
    Envelope e{scope, std::string(32, 'd'), std::string(64, 'e'), 0, 42, Kind::Logic, "terrain"};

    paused = false;
    check(!adapter.prepare(e, payload), "running refused");
    paused = true;
    check(!adapter.prepare(e, bytes(R"({"strokes":[{"tool":"sculpt","op":"raise","points":[[500,500]],"radius":2}]})")),
          "stroke outside the map refused");
    check(!adapter.prepare(e, bytes(R"({"strokes":[{"tool":"paint","layer":7,"points":[[1,1]],"radius":2}]})")), "bad layer refused");

    Session s;
    check(s.open(barrier) == Result::Ok, "open");
    check(s.stage(barrier, e, payload, allow, adapter) == Result::Ok, "stage");
    check(live.heights == original.heights && installs == 0, "staging changes nothing");
    check(s.preview(barrier, e.patchId) == Result::Ok, "preview");
    check(installs == 1 && live.heights != original.heights && !live.splat.empty() && !s.resumeAllowed(), "preview shows the edit");
    // the paused edit is exactly the shared kernel's dab
    {
        std::vector<int16_t> expect = original.heights;
        tb::Dab d;
        d.op = tb::Op::Raise; d.x = 8; d.z = 6; d.radius = 3; d.strength = 1.5f; d.hardness = 0.4f;
        tb::applyDab({expect.data(), original.sw(), original.sh(), original.k}, d);
        check(expect == live.heights, "same result as the brush kernel");
        const size_t centre = (size_t(6 * 4) * size_t(original.sw()) + size_t(8 * 4)) * 4;
        check(live.splat[centre + 2] == 255 && live.splat[centre] == 0, "painted layer 2 at the centre");
    }
    check(s.rollback(barrier, e.patchId) == Result::Ok, "rollback");
    check(live.heights == original.heights && live.splat.empty() && s.resumeAllowed(), "rollback restores the exact terrain");

    // accept keeps it; a second patch rolls back to the first one's result
    e.patchId = std::string(32, 'f'); e.baseRevision = 2;
    check(s.stage(barrier, e, payload, allow, adapter) == Result::Ok && s.preview(barrier, e.patchId) == Result::Ok, "again");
    check(s.accept(barrier, e.patchId) == Result::Ok, "accept");
    const TerrainState accepted = live;
    e.patchId = std::string(32, '1'); e.baseRevision = 3;
    auto flatten = bytes(R"({"strokes":[{"tool":"sculpt","op":"flatten","points":[[8,6],[9,6]],"radius":4,"strength":1}]})");
    check(s.stage(barrier, e, flatten, allow, adapter) == Result::Ok && s.preview(barrier, e.patchId) == Result::Ok, "flatten");
    check(live.heights != accepted.heights, "flatten changed heights");
    check(s.rollback(barrier, e.patchId) == Result::Ok && live.heights == accepted.heights && live.splat == accepted.splat, "back to accepted");

    // an owner that refuses the install (heightfield map, heights changed) leaves everything unchanged
    TerrainPatchHost refusing = host;
    refusing.install = [&](const TerrainState&) { return false; };
    TerrainPatchAdapter strict(refusing);
    auto p = strict.prepare(e, payload);
    check(p && p->publish() == Mutation::Unchanged && live.heights == accepted.heights, "refused install is unchanged");
    std::cout << "terrain_patch: ok\n";
    return 0;
}
