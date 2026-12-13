// Localization fit check: after layout, find text that does not fit its box (UiLayer::textOverflows).
// GPU-TWIN: exempt — walks the RmlUi element tree once per request, control code.
#include "UiInternal.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementText.h>

#include <algorithm>
#include <set>

namespace aiverse::ui {

namespace {

bool isInline(Rml::Element* e) {
    const auto d = e->GetComputedValues().display();
    return d == Rml::Style::Display::Inline;
}

bool clips(Rml::Element* e) {
    const auto& cv = e->GetComputedValues();
    return cv.overflow_x() != Rml::Style::Overflow::Visible || cv.overflow_y() != Rml::Style::Overflow::Visible;
}

bool scrolls(Rml::Style::Overflow o) { return o == Rml::Style::Overflow::Auto || o == Rml::Style::Overflow::Scroll; }

std::string describe(Rml::Element* e) {
    std::string s = e->GetTagName();
    if (!e->GetId().empty()) s += "#" + e->GetId();
    const std::string cls = e->GetClassNames();
    size_t at = 0;
    while (at < cls.size()) {
        size_t end = cls.find(' ', at);
        if (end == std::string::npos) end = cls.size();
        if (end > at) s += "." + cls.substr(at, end - at);
        at = end + 1;
    }
    return s;
}

std::string path(Rml::Element* e) {
    std::string p = describe(e);
    if (Rml::Element* parent = e->GetParentNode(); parent && parent->GetTagName() != "body")
        p = describe(parent) + " > " + p;
    return p;
}

std::string visibleText(Rml::Element* e) {
    std::string out;
    std::vector<Rml::Element*> stack{e};
    while (!stack.empty() && out.size() < 120) {
        Rml::Element* x = stack.back();
        stack.pop_back();
        if (auto* t = dynamic_cast<Rml::ElementText*>(x)) { out += t->GetText(); continue; }
        for (int i = x->GetNumChildren() - 1; i >= 0; --i) stack.push_back(x->GetChild(i));
    }
    // Collapse whitespace.
    std::string s;
    bool space = false;
    for (char c : out) {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') { space = !s.empty(); continue; }
        if (space) s += ' ';
        s += c;
        space = false;
    }
    if (s.size() > 100) s = s.substr(0, 97) + "...";
    return s;
}

} // namespace

std::vector<UiLayer::TextOverflow> collectTextOverflows(Rml::Context& context) {
    std::vector<UiLayer::TextOverflow> out;
    std::set<Rml::Element*> seen;
    const Rml::Vector2f screen{float(context.GetDimensions().x), float(context.GetDimensions().y)};
    auto check = [&](Rml::ElementDocument* doc, Rml::Element* e) {
        if (!seen.insert(e).second || !e->IsVisible(true)) return;
        const auto& cv = e->GetComputedValues();
        UiLayer::TextOverflow o;
        if (!scrolls(cv.overflow_x())) o.overflowX = std::max(0.f, e->GetScrollWidth() - e->GetClientWidth());
        if (!scrolls(cv.overflow_y())) o.overflowY = std::max(0.f, e->GetScrollHeight() - e->GetClientHeight());
        // Cut by a clipping ancestor or the screen: the border box must lie inside.
        const Rml::Vector2f pos = e->GetAbsoluteOffset(Rml::BoxArea::Border);
        const Rml::Vector2f size = e->GetBox().GetSize(Rml::BoxArea::Border);
        const Rml::Vector2f end{pos.x + size.x + o.overflowX, pos.y + size.y + o.overflowY};
        if (size.x > 0 && size.y > 0) {
            // inside a scroll box the player scrolls to it (touch or wheel): the screen cuts only the other axis
            bool scrollX = false, scrollY = false;
            for (Rml::Element* a = e->GetParentNode(); a; a = a->GetParentNode()) {
                scrollX = scrollX || scrolls(a->GetComputedValues().overflow_x());
                scrollY = scrollY || scrolls(a->GetComputedValues().overflow_y());
            }
            if ((!scrollX && (pos.x < -1 || end.x > screen.x + 1)) || (!scrollY && (pos.y < -1 || end.y > screen.y + 1))) o.clipped = true;
            for (Rml::Element* a = e->GetParentNode(); a && !o.clipped; a = a->GetParentNode()) {
                if (!clips(a)) continue;
                const Rml::Vector2f ap = a->GetAbsoluteOffset(Rml::BoxArea::Padding);
                const Rml::Vector2f as = a->GetBox().GetSize(Rml::BoxArea::Padding);
                const bool sx = scrolls(a->GetComputedValues().overflow_x()), sy = scrolls(a->GetComputedValues().overflow_y());
                // A scroll container shows everything after scrolling: only the cross axis can cut text.
                if ((!sx && (pos.x < ap.x - 1 || end.x > ap.x + as.x + 1)) || (!sy && (pos.y < ap.y - 1 || end.y > ap.y + as.y + 1)))
                    o.clipped = true;
            }
        }
        if (o.overflowX <= 1 && o.overflowY <= 1 && !o.clipped) return;
        o.overflowX = o.overflowX > 1 ? o.overflowX : 0;
        o.overflowY = o.overflowY > 1 ? o.overflowY : 0;
        o.document = doc->GetSourceURL();
        o.element = path(e);
        o.text = visibleText(e);
        out.push_back(std::move(o));
    };
    for (int d = 0; d < context.GetNumDocuments(); ++d) {
        Rml::ElementDocument* doc = context.GetDocument(d);
        if (!doc || !doc->IsVisible()) continue;
        std::vector<Rml::Element*> stack{doc};
        while (!stack.empty()) {
            Rml::Element* e = stack.back();
            stack.pop_back();
            if (auto* t = dynamic_cast<Rml::ElementText*>(e)) {
                const std::string& text = t->GetText();
                if (text.find_first_not_of(" \t\r\n") == std::string::npos) continue;
                Rml::Element* box = t->GetParentNode();
                while (box && box != doc && isInline(box)) box = box->GetParentNode();   // the block that holds the line
                if (box && box != doc) check(doc, box);
                continue;
            }
            for (int i = e->GetNumChildren() - 1; i >= 0; --i) stack.push_back(e->GetChild(i));
        }
    }
    return out;
}

} // namespace aiverse::ui
