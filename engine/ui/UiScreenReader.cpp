// Screen reader for RmlUi documents (VOCE S5). Control code (a few UI elements per frame): out of GPU-twin scope.
#include "engine/ui/UiScreenReader.h"
#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <RmlUi/Core/Elements/ElementFormControlSelect.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace aiverse::ui {

namespace {
struct Words { const char* role; const char* en; const char* ru; };
constexpr Words kRoles[] = {
    {"button", "button", "кнопка"}, {"link", "link", "ссылка"}, {"checkbox", "checkbox", "флажок"},
    {"radio", "radio button", "переключатель"}, {"slider", "slider", "ползунок"}, {"textbox", "edit text", "поле ввода"},
    {"combobox", "list", "список"}, {"option", "option", "вариант"}, {"heading", "heading", "заголовок"},
    {"image", "image", "изображение"}, {"tab", "tab", "вкладка"}, {"menuitem", "menu item", "пункт меню"},
    {"dialog", "dialog", "окно"}, {"progressbar", "progress", "индикатор"}, {"switch", "switch", "выключатель"},
};
bool ru(std::string_view lang) { return lang.substr(0, 2) == "ru"; }

std::string collapse(const std::string& s) {
    std::string out;
    bool space = false;
    for (char c : s) {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') { space = !out.empty(); continue; }
        if (space) out += ' ';
        space = false;
        out += c;
    }
    return out;
}
std::string attr(Rml::Element* e, const char* name) { return e->GetAttribute<Rml::String>(name, ""); }

void collectText(Rml::Element* e, std::string& out) {
    if (ScreenReader::hidden(e)) return;
    if (auto* t = dynamic_cast<Rml::ElementText*>(e)) { out += t->GetText(); out += ' '; return; }
    const std::string alt = attr(e, "alt");
    if (!alt.empty() && e->GetTagName() == "img") { out += alt; out += ' '; return; }
    for (int i = 0; i < e->GetNumChildren(); ++i) collectText(e->GetChild(i), out);
}
std::string textOf(Rml::Element* e) { std::string s; collectText(e, s); return collapse(s); }

std::string roleOf(Rml::Element* e) {
    std::string role = attr(e, "role");
    if (!role.empty()) return role;
    const std::string tag = e->GetTagName();
    if (tag == "button") return "button";
    if (tag == "a") return "link";
    if (tag == "img") return "image";
    if (tag == "select") return "combobox";
    if (tag == "option") return "option";
    if (tag == "progress" || tag == "progressbar") return "progressbar";
    if (tag == "textarea") return "textbox";
    if (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') return "heading";
    if (tag == "input") {
        const std::string type = attr(e, "type");
        if (type == "checkbox") return "checkbox";
        if (type == "radio") return "radio";
        if (type == "range") return "slider";
        if (type == "button" || type == "submit") return "button";
        return "textbox";
    }
    if (e->HasAttribute("onclick") || e->HasAttribute("data-event-click")) return "button";
    return "text";
}
} // namespace

std::string roleWord(std::string_view role, std::string_view lang) {
    for (const auto& w : kRoles) if (role == w.role) return ru(lang) ? w.ru : w.en;
    return {};
}

std::string describeNode(const UiNodeInfo& n, std::string_view lang) {
    const bool r = ru(lang);
    std::string out = n.name;
    auto add = [&](const std::string& s) { if (s.empty()) return; if (!out.empty()) out += ", "; out += s; };
    std::string role = roleWord(n.role, lang);
    if (n.role == "heading" && n.level > 0) role += " " + std::to_string(n.level);
    add(role);
    if (n.checkable) add(n.checked ? (r ? "отмечен" : "checked") : (r ? "не отмечен" : "not checked"));
    if (n.password) add(n.value.empty() ? std::string() : (r ? "скрытый текст" : "hidden text"));
    else if (!n.value.empty() && n.value != n.name) add(n.value);
    if (n.disabled) add(r ? "недоступно" : "unavailable");
    add(n.description);
    return out;
}

bool ScreenReader::hidden(Rml::Element* e) {
    for (Rml::Element* p = e; p; p = p->GetParentNode())
        if (p->GetAttribute<Rml::String>("aria-hidden", "") == "true") return true;
    return false;
}

UiNodeInfo ScreenReader::describeElement(Rml::Element* e) {
    UiNodeInfo n;
    if (!e) return n;
    n.role = roleOf(e);
    n.name = collapse(attr(e, "aria-label"));
    if (n.name.empty()) {
        const std::string by = attr(e, "aria-labelledby");
        if (!by.empty())
            if (Rml::ElementDocument* d = e->GetOwnerDocument())
                if (Rml::Element* l = d->GetElementById(by)) n.name = textOf(l);
    }
    if (const std::string by = attr(e, "aria-describedby"); !by.empty())
        if (Rml::ElementDocument* d = e->GetOwnerDocument())
            if (Rml::Element* l = d->GetElementById(by)) {
                n.description = textOf(l);
                while (!n.description.empty() && (n.description.back() == ':' || n.description.back() == ' ')) n.description.pop_back();
            }
    if (n.name.empty()) n.name = collapse(attr(e, "alt"));
    if (n.name.empty()) n.name = collapse(attr(e, "title"));
    const bool field = n.role == "textbox" || n.role == "slider" || n.role == "combobox" || n.role == "checkbox" || n.role == "radio";
    if (n.name.empty() && !field) n.name = textOf(e);
    if (n.name.empty() && field) n.name = collapse(attr(e, "placeholder"));
    if (n.role == "heading") n.level = e->GetTagName().size() == 2 ? e->GetTagName()[1] - '0' : std::max(0, std::atoi(attr(e, "aria-level").c_str()));
    if (auto* fc = dynamic_cast<Rml::ElementFormControl*>(e)) {
        n.disabled = fc->IsDisabled();
        if (n.role == "checkbox" || n.role == "radio") { n.checkable = true; n.checked = e->HasAttribute("checked"); }
        else if (auto* sel = dynamic_cast<Rml::ElementFormControlSelect*>(e)) {
            const int i = sel->GetSelection();
            if (i >= 0 && i < sel->GetNumOptions()) if (Rml::Element* o = sel->GetOption(i)) n.value = textOf(o);
        } else if (n.role == "slider") {
            const double v = std::atof(fc->GetValue().c_str());
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", v);
            n.value = buf;
        } else {
            n.value = collapse(fc->GetValue());
            n.password = attr(e, "type") == "password";
        }
    } else {
        n.disabled = e->HasAttribute("disabled") || attr(e, "aria-disabled") == "true";
        const std::string checked = attr(e, "aria-checked");
        if (!checked.empty()) { n.checkable = true; n.checked = checked == "true"; }
        const std::string now = attr(e, "aria-valuenow");
        if (!now.empty()) n.value = attr(e, "aria-valuetext").empty() ? now : attr(e, "aria-valuetext");
    }
    return n;
}

void ScreenReader::setSettings(const ScreenReaderSettings& s) {
    const bool turnedOn = s.enabled && !settings_.enabled;
    settings_ = s;
    if (turnedOn) {
        primed_ = false;
        speak(ru(s.lang) ? "Экранный диктор включён" : "Screen reader on", true);
    }
}

void ScreenReader::speak(const std::string& text, bool interrupt) {
    if (text.empty() || !narrator_) return;
    last_ = text;
    narrator_(text, interrupt);
}

bool ScreenReader::announce(const std::string& text, bool interrupt) {
    if (!settings_.enabled || text.empty()) return false;
    speak(text, interrupt);
    return true;
}

void ScreenReader::readAgain() {
    if (settings_.enabled && !lastElement_.empty()) speak(lastElement_, true);
}

void ScreenReader::readScreen(Rml::Context* c) {
    if (!c || !settings_.enabled) return;
    std::string all;
    for (int i = c->GetNumDocuments() - 1; i >= 0; --i) {
        Rml::ElementDocument* d = c->GetDocument(i);
        if (!d || !d->IsVisible()) continue;
        const std::string t = textOf(d);
        if (t.empty()) continue;
        if (!all.empty()) all += ". ";
        all += t;
    }
    if (!all.empty()) speak(all, true);
}

void ScreenReader::forget(const Rml::Element* e) {
    if (e == focus_) focus_ = nullptr;
    if (e == hover_) hover_ = nullptr;
    live_.erase(e);
}

void ScreenReader::reset() {
    focus_ = hover_ = nullptr;
    live_.clear();
    primed_ = false;
}

void ScreenReader::update(Rml::Context* c) {
    if (!c || !settings_.enabled) return;
    // Focus: keyboard / gamepad navigation and scripts. The document element itself is not a control.
    Rml::Element* f = c->GetFocusElement();
    if (f && (f == f->GetOwnerDocument() || hidden(f))) f = nullptr;
    const std::string ft = f ? describeNode(describeElement(f), settings_.lang) : std::string();
    if (f != focus_ || (f && ft != focusText_)) {
        const bool moved = f != focus_;
        focus_ = f;
        focusText_ = ft;
        // A changed value of the same control (slider, checkbox) is read after what is playing; typing is not echoed.
        if (f && !ft.empty() && (moved || roleOf(f) != "textbox")) { lastElement_ = ft; speak(ft, moved); }
    }
    // Hover: the nearest ancestor that is a control or has a name of its own.
    Rml::Element* h = nullptr;
    if (settings_.hover)
        for (Rml::Element* p = c->GetHoverElement(); p && p != p->GetOwnerDocument(); p = p->GetParentNode()) {
            if (hidden(p)) { h = nullptr; break; }
            const std::string role = roleOf(p);
            if (role != "text" || p->HasAttribute("aria-label") || p->HasAttribute("title")) { h = p; break; }
        }
    if (h != hover_) {
        hover_ = h;
        if (h && h != focus_) {
            const std::string t = describeNode(describeElement(h), settings_.lang);
            if (!t.empty()) { lastElement_ = t; speak(t, true); }
        }
    }
    // Live regions: read changed text; the first frame after turning on only records the current text.
    if (!settings_.live) return;
    std::unordered_map<const Rml::Element*, std::string> seen;
    for (int i = 0; i < c->GetNumDocuments(); ++i) {
        Rml::ElementDocument* d = c->GetDocument(i);
        if (!d || !d->IsVisible()) continue;
        Rml::ElementList list;
        d->QuerySelectorAll(list, "[aria-live]");
        for (Rml::Element* e : list) {
            const std::string mode = attr(e, "aria-live");
            if (mode == "off" || hidden(e)) continue;
            std::string t = textOf(e);
            auto it = live_.find(e);
            if (primed_ && (it == live_.end() || it->second != t) && !t.empty()) speak(t, mode == "assertive");
            seen[e] = std::move(t);
        }
    }
    live_ = std::move(seen);
    primed_ = true;
}

} // namespace aiverse::ui
