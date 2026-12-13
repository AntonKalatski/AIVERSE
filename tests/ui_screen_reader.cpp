// VOCE S5: the UI screen reader (engine/ui/UiScreenReader.h) over real RmlUi documents.
#include "engine/ui/UiLayer.h"
#include "engine/ui/UiScreenReader.h"
#include <RmlUi/Core.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aiverse::ui;

int testScreenReader(UiLayer& ui) {
    int errors = 0;
    auto check = [&](bool ok, const char* name) { if (!ok) { std::fprintf(stderr, "FAIL screen reader: %s\n", name); ++errors; } };
    // pure description
    UiNodeInfo b; b.role = "button"; b.name = "Play";
    check(describeNode(b, "en") == "Play, button", "button en");
    b.name = "Играть";
    check(describeNode(b, "ru") == "Играть, кнопка", "button ru");
    UiNodeInfo cb; cb.role = "checkbox"; cb.name = "Subtitles"; cb.checkable = true; cb.checked = true; cb.disabled = true;
    check(describeNode(cb, "en") == "Subtitles, checkbox, checked, unavailable", "checkbox state");
    UiNodeInfo h; h.role = "heading"; h.name = "Settings"; h.level = 2;
    check(describeNode(h, "en") == "Settings, heading 2", "heading level");
    UiNodeInfo pw; pw.role = "textbox"; pw.name = "Password"; pw.value = "secret"; pw.password = true;
    check(describeNode(pw, "en").find("secret") == std::string::npos, "password never read");

    Rml::Context* c = ui.context();
    if (!c) return errors + 1;
    Rml::ElementDocument* d = c->LoadDocumentFromMemory(R"rml(<rml><head><style>
        body { margin: 0; } button, input, div { display: block; width: 200px; height: 30px; } #toast { height: 20px; }
        </style></head><body>
        <h1 id="title">Main menu</h1>
        <button id="play">Play <span aria-hidden="true">&gt;&gt;</span></button>
        <button id="icon" aria-label="Settings"><img src="none.png"/></button>
        <span id="reader-label">Screen reader:</span>
        <button id="reader-on" aria-describedby="reader-label">on</button>
        <span id="vol-label">Music volume</span>
        <input id="vol" type="range" min="0" max="100" value="40" aria-labelledby="vol-label"/>
        <input id="subs" type="checkbox" title="Subtitles" checked=""/>
        <input id="name" type="text" placeholder="Your name" value="Ann"/>
        <div id="toast" aria-live="polite"></div>
        <div id="alert" aria-live="assertive"></div>
        </body></rml>)rml");
    check(d != nullptr, "document");
    if (!d) return errors;
    d->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    d->PullToFront();   // over the other test documents, for the hover check
    ScreenReader& sr = ui.screenReader();
    struct Line { std::string text; bool interrupt; };
    std::vector<Line> said;
    sr.setNarrator([&](const std::string& t, bool i) { said.push_back({t, i}); });
    ui.update();
    check(said.empty(), "silent while off");
    check(!sr.announce("hello"), "announce refused while off");
    ScreenReaderSettings s; s.enabled = true; s.hover = true; s.lang = "en";
    sr.setSettings(s);
    check(said.size() == 1 && said[0].text == "Screen reader on", "turning on is announced");
    ui.update();
    said.clear();
    auto focus = [&](const char* id) { said.clear(); d->GetElementById(id)->Focus(); ui.update(); const std::string t = said.empty() ? std::string() : said.back().text; if (std::getenv("SR_DEBUG")) std::fprintf(stderr, "focus %s -> [%s]\n", id, t.c_str()); return t; };
    check(focus("play") == "Play, button", "button text, aria-hidden child skipped");
    check(!said.empty() && said.back().interrupt, "moving focus interrupts");
    check(focus("icon") == "Settings, button", "aria-label");
    check(focus("reader-on") == "on, button, Screen reader", "aria-describedby read last, colon dropped");
    check(focus("vol") == "Music volume, slider, 40", "aria-labelledby + slider value");
    said.clear();
    d->GetElementById("vol")->SetAttribute("value", "55"); ui.update();
    check(!said.empty() && said.back().text == "Music volume, slider, 55" && !said.back().interrupt, "value change read, queued");
    check(focus("subs") == "Subtitles, checkbox, checked", "title + checked");
    check(focus("name") == "Your name, edit text, Ann", "placeholder + value");
    said.clear();
    d->GetElementById("name")->SetAttribute("value", "Anna"); ui.update();
    check(said.empty(), "typing is not echoed");
    sr.readAgain();
    check(!said.empty() && said.back().text == "Your name, edit text, Ann", "read again");
    // live regions
    said.clear();
    d->GetElementById("toast")->SetInnerRML("Game saved"); ui.update();
    check(!said.empty() && said.back().text == "Game saved" && !said.back().interrupt, "polite live region");
    said.clear(); ui.update();
    check(said.empty(), "unchanged live region is quiet");
    d->GetElementById("alert")->SetInnerRML("Base under attack"); ui.update();
    check(!said.empty() && said.back().text == "Base under attack" && said.back().interrupt, "assertive interrupts");
    // hover reads controls under the pointer
    said.clear();
    d->GetElementById("name")->Blur(); ui.update(); said.clear();
    Rml::Element* play = d->GetElementById("play");
    const auto pos = play->GetAbsoluteOffset(Rml::BoxArea::Border);
    c->ProcessMouseMove(300, 600, 0); ui.update(); said.clear();   // off every control first
    c->ProcessMouseMove(int(pos.x) + 5, int(pos.y) + 5, 0); ui.update();
    check(!said.empty() && said.back().text == "Play, button", "hover");
    said.clear();
    sr.readScreen(c);
    check(!said.empty() && said.back().text.find("Main menu") != std::string::npos && said.back().text.find("Base under attack") != std::string::npos
          && said.back().text.find(">>") == std::string::npos, "read the whole screen");
    // Russian role words and announce
    s.lang = "ru"; sr.setSettings(s);
    check(focus("subs") == "Subtitles, флажок, отмечен", "ru role words");
    said.clear();
    check(sr.announce("Новое задание", true) && said.back().text == "Новое задание", "announce");
    s.enabled = false; sr.setSettings(s); said.clear();
    focus("play");
    check(said.empty(), "off again");
    d->Close(); ui.update();
    std::printf("screen reader: %d failures\n", errors);
    return errors;
}
