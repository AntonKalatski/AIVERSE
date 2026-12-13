// LivePatch Stage 38: UI file overlay patches (Kind Ui). Address rules, text validation and the Session
// preview -> rollback -> accept order against a fake UI owner (no RmlUi).
#include "engine/livepatch/UiPatch.h"
#include <cstdlib>
#include <iostream>
#include <map>

using namespace aiverse::livepatch;
static void check(bool b, const char* what) { if (!b) { std::cerr << "ui_patch: " << what << "\n"; std::abort(); } }
static std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
struct Allow final : Verifier { bool verify(const Envelope&, std::span<const std::uint8_t>) noexcept override { return true; } };

int main() {
    check(parseUiAddress("ui:hud.rml") == std::string("ui/hud.rml"), "flat address");
    check(parseUiAddress("ui:hud:score.rml") == std::string("ui/hud/score.rml"), "nested address");
    check(parseUiAddress("ui:screens:shop.rcss") == std::string("ui/screens/shop.rcss"), "rcss");
    check(parseUiAddress("ui:lib:panel.lua") == std::string("ui/lib/panel.lua"), "ui lua");
    for (const char* bad : {"ui:", "ui:main.lua", "ui:..:x.rml", "ui:a..b.rml", "ui:.hidden.rml", "ui:hud.png",
                            "ui:hud/x.rml", "ui:a::b.rml", "ui:hud.rml:", "rules", "ui:a b.rml", "ui:x\\y.rml"})
        check(!parseUiAddress(bad), bad);
    check(validUiText(bytes("<rml><body>Привет</body></rml>")), "utf-8 text");
    check(!validUiText(bytes(std::string("a\0b", 3))), "NUL refused");
    check(!validUiText(bytes("\xC3")), "truncated UTF-8 refused");
    check(!validUiText(bytes("\xFF")), "invalid byte refused");
    check(!validUiText({}), "empty refused");
    check(!validUiText(std::vector<std::uint8_t>(MaxUiText + 1, 'a')), "oversize refused");

    // Fake UI owner: files on disk, an overlay, a reload that fails when the HUD text says so.
    std::map<std::string, std::string> disk{{"ui/hud.rml", "<rml>v1</rml>"}};
    std::map<std::string, UiPatchHost::Text> overlay;
    bool paused = true;
    int reloads = 0;
    auto shown = [&](const std::string& p) { auto it = overlay.find(p); return it != overlay.end() ? *it->second : disk.at(p); };
    UiPatchHost host{
        [&] { return paused; },
        [&](const std::string& p) { return disk.count(p) > 0 || overlay.count(p) > 0; },
        [&](const std::string& p) { auto it = overlay.find(p); return it == overlay.end() ? nullptr : it->second; },
        [&](const std::string& p, UiPatchHost::Text t) { if (t) overlay[p] = t; else overlay.erase(p); },
        [&] { ++reloads; return shown("ui/hud.rml").find("BROKEN") == std::string::npos; }};
    UiPatchAdapter adapter(host);
    check(adapter.supports(Kind::Ui, "ui:hud.rml") && !adapter.supports(Kind::Logic, "ui:hud.rml"), "supports");

    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 7};
    const Barrier barrier{scope, 42, true, true, true};
    Allow allow;
    auto payload = bytes("<rml>v2</rml>");
    Envelope e{scope, std::string(32, 'd'), std::string(64, 'e'), 0, 42, Kind::Ui, "ui:hud.rml"};
    check(!adapter.prepare(Envelope{scope, e.patchId, e.payloadSha256, 0, 42, Kind::Ui, "ui:missing.rml"}, payload),
          "unknown file refused");
    paused = false;
    check(!adapter.prepare(e, payload), "running refused");
    paused = true;

    Session s;
    check(s.open(barrier) == Result::Ok, "open");
    check(s.stage(barrier, e, payload, allow, adapter) == Result::Ok, "stage");
    check(shown("ui/hud.rml") == "<rml>v1</rml>" && reloads == 0, "staging changes nothing");
    check(s.preview(barrier, e.patchId) == Result::Ok, "preview");
    check(shown("ui/hud.rml") == "<rml>v2</rml>" && reloads == 1 && !s.resumeAllowed(), "preview shows v2");
    check(s.rollback(barrier, e.patchId) == Result::Ok, "rollback");
    check(shown("ui/hud.rml") == "<rml>v1</rml>" && overlay.empty() && reloads == 2 && s.resumeAllowed(), "rollback");

    // Accept keeps the overlay; a second patch on top rolls back to the first one's text.
    e.patchId = std::string(32, 'f');
    e.baseRevision = 2;
    check(s.stage(barrier, e, payload, allow, adapter) == Result::Ok && s.preview(barrier, e.patchId) == Result::Ok, "v2 again");
    check(s.accept(barrier, e.patchId) == Result::Ok && shown("ui/hud.rml") == "<rml>v2</rml>", "accept keeps v2");
    auto v3 = bytes("<rml>v3</rml>");
    e.patchId = std::string(32, '1');
    e.baseRevision = 3;
    check(s.stage(barrier, e, v3, allow, adapter) == Result::Ok && s.preview(barrier, e.patchId) == Result::Ok, "v3");
    check(s.rollback(barrier, e.patchId) == Result::Ok && shown("ui/hud.rml") == "<rml>v2</rml>", "back to v2");

    // A document that fails to load is put back and reported as unchanged (nothing published).
    auto broken = bytes("<rml>BROKEN</rml>");
    auto prepared = adapter.prepare(e, broken);
    check(prepared && prepared->publish() == Mutation::Unchanged && shown("ui/hud.rml") == "<rml>v2</rml>", "broken put back");
    std::cout << "ui_patch: ok\n";
    return 0;
}
