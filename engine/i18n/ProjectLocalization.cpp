#include "ProjectLocalization.h"
#include "TextDirection.h"
#include "../data/JsonCompose.h"
#include "../game/Localize.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace aiverse::i18n {

namespace {

bool readFile(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

Json parseFile(const fs::path& p) {
    std::string text;
    if (!readFile(p, text)) throw std::runtime_error(p.generic_string() + ": cannot read");
    try { return Json::parse(text); }
    catch (const std::exception& e) { throw std::runtime_error(p.generic_string() + ": " + e.what()); }
}

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) throw std::runtime_error(p.generic_string() + ": cannot write");
    f << text;
}

std::string quote(const std::string& s) { return Json::string(s).dump(-1); }

std::string pluralValue(const Entry& e) {
    std::string line = "{ ";
    bool first = true;
    for (int p = 0; p < kPluralCount; ++p) {
        if (e.forms[p].empty()) continue;
        line += (first ? "" : ", ") + quote(pluralName(Plural(p))) + ": " + quote(e.forms[p]);
        first = false;
    }
    return line + " }";
}

} // namespace

ProjectTables loadProjectTables(const fs::path& project, const fs::path& engineAssets) {
    ProjectTables p;
    p.dir = project;
    p.engineAssets = engineAssets;
    if (fs::exists(engineAssets / "lang" / "en.json")) p.engineBase.merge(parseFile(engineAssets / "lang" / "en.json"));
    if (project.empty()) return p;
    p.manifest = parseFile(project / "game.json");
    std::string rulesFile = p.manifest.getStr("rules", "rules.json");
    Json rules = Json::object();
    if (fs::exists(project / rulesFile)) rules = readComposedJson((project / rulesFile).string(), fileReader());
    std::vector<std::pair<std::string, Json>> maps;
    for (auto& m : p.manifest["maps"].items()) {
        const std::string f = m.getStr("file");
        if (!f.empty() && fs::exists(project / f)) maps.push_back({f, parseFile(project / f)});
    }
    p.langs = readGameLanguages(p.manifest);
    for (auto& s : game::collectSourceStrings(p.manifest, rules, maps)) {
        p.strings.push_back({s.key, s.text, s.where});
        Entry e;
        e.text = s.text;
        p.base.set(s.key, e);
    }
    const fs::path own = project / "lang" / (p.langs.source + ".json");
    if (fs::exists(own)) p.base.merge(parseFile(own));
    return p;
}

std::vector<std::string> scopeLanguages(const ProjectTables& p, TableScope scope) {
    std::vector<std::string> out;
    if (scope == TableScope::Game) return p.langs.available.empty() ? std::vector<std::string>{p.langs.source} : p.langs.available;
    out.push_back("en");
    std::vector<std::string> rest;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(p.engineAssets / "lang", ec))
        if (e.path().extension() == ".json" && e.path().stem() != "en") rest.push_back(e.path().stem().string());
    std::sort(rest.begin(), rest.end());
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

Table openTable(const ProjectTables& p, const std::string& languageIn, TableScope scope) {
    Table t;
    t.language = normalizeTag(languageIn);
    if (t.language.empty()) throw std::runtime_error("bad language tag '" + languageIn + "'");
    t.scope = scope;
    if (scope == TableScope::Engine) {
        t.file = p.engineAssets / "lang" / (t.language + ".json");
        t.baseLang = "en";
        t.base = p.engineBase;
    } else {
        if (p.dir.empty()) throw std::runtime_error("no project: game tables need --project");
        t.file = p.dir / "lang" / (t.language + ".json");
        t.baseLang = p.langs.source;
        t.base = p.base;
    }
    if (readFile(t.file, t.fileText)) {
        try { t.target.merge(Json::parse(t.fileText)); }
        catch (const std::exception& e) { throw std::runtime_error(t.file.generic_string() + ": " + e.what()); }
        t.todo = todoKeys(t.fileText);
    }
    return t;
}

std::string extractTable(const ProjectTables& p, const std::string& languageIn, int* todoCount) {
    const std::string tag = normalizeTag(languageIn);
    const fs::path f = p.dir / "lang" / (tag + ".json");
    Catalog have;
    std::set<std::string> todoNow;
    {
        std::string raw;
        if (readFile(f, raw)) { have.merge(Json::parse(raw)); todoNow = todoKeys(raw); }
    }
    std::ostringstream o;
    o << "// " << p.manifest.getStr("name") << " — " << tag << ". Keys: see engine/game/Localize.h.\n{\n";
    std::vector<std::string> lines;
    std::string self = have.meta().count("@language") ? have.meta().at("@language") : builtinSelfName(tag);
    if (!self.empty()) lines.push_back("  \"@language\": " + quote(self));
    for (auto& [k, v] : have.meta()) if (k != "@language") lines.push_back("  " + quote(k) + ": " + quote(v));
    std::set<std::string> done;
    int todo = 0;
    std::string lastWhere;
    auto emit = [&](const std::string& key, const Entry& source, const std::string& where) {
        std::string line;
        if (where != lastWhere) { line = std::string(lines.empty() ? "" : "\n") + "  // " + where + "\n"; lastWhere = where; }
        const Entry* e = have.find(key);
        const bool stillTodo = !e || todoNow.count(key);
        line += "  " + quote(key) + ": ";
        if (e && !stillTodo) line += e->plural ? pluralValue(*e) : quote(e->text);
        else { line += source.plural ? pluralValue(source) : quote(source.text); line += "  // TODO"; ++todo; }
        lines.push_back(line);
        done.insert(key);
    };
    for (auto& s : p.strings) {
        Entry e;
        e.text = s.text;
        if (const Entry* own = p.base.find(s.key)) e = *own;   // the source table may reword data text
        emit(s.key, e, s.where);
    }
    // The game's own UI strings (lang/<source>.json keys that are not data names).
    for (auto& [k, e] : p.base.entries())
        if (!done.count(k)) emit(k, e, "UI and scripts (lang/" + p.langs.source + ".json)");
    bool extraHeader = false;
    for (auto& [k, e] : have.entries()) {
        if (done.count(k)) continue;
        std::string line;
        if (!extraHeader) { line = "\n  // other strings\n"; extraHeader = true; }
        line += "  " + quote(k) + ": " + (e.plural ? pluralValue(e) : quote(e.text));
        lines.push_back(line);
    }
    // Commas go before a trailing "// TODO" so the file stays valid.
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string& l = lines[i];
        if (i + 1 < lines.size()) {
            const size_t c = l.rfind("  // TODO");
            if (c != std::string::npos && c + 9 == l.size()) l.insert(c, ",");
            else l += ",";
        }
        o << l << "\n";
    }
    o << "}\n";
    if (todoCount) *todoCount = todo;
    return o.str();
}

std::vector<std::string> addLanguages(ProjectTables& p, const std::vector<std::string>& tagsIn) {
    if (p.dir.empty()) throw std::runtime_error("no project");
    std::vector<std::string> tags;
    for (auto& t : tagsIn) {
        if (t == "site") { tags.insert(tags.end(), siteLanguages().begin(), siteLanguages().end()); continue; }
        const std::string n = normalizeTag(t);
        if (n.empty()) throw std::runtime_error("bad language tag '" + t + "'");
        tags.push_back(n);
    }
    std::vector<std::string> langs = p.langs.available;
    if (langs.empty()) langs.push_back(p.langs.source);
    std::vector<std::string> added;
    for (auto& t : tags)
        if (std::find(langs.begin(), langs.end(), t) == langs.end()) { langs.push_back(t); added.push_back(t); }
    if (!added.empty()) {
        Json arr = Json::array();
        for (auto& l : langs) arr.push(Json::string(l));
        p.manifest.set("languages", arr);
        if (!p.manifest.has("sourceLanguage")) p.manifest.set("sourceLanguage", Json::string(p.langs.source));
        writeFile(p.dir / "game.json", p.manifest.dump(2) + "\n");
        p.langs = readGameLanguages(p.manifest);
    }
    for (auto& t : tags)
        if (t != p.langs.source) writeFile(p.dir / "lang" / (t + ".json"), extractTable(p, t));
    return added;
}

FontSet projectFonts(const ProjectTables& p, const std::string& language, std::vector<std::string>* names) {
    FontSet fonts;
    auto add = [&](const fs::path& file, const std::string& label) {
        std::string bytes;
        if (!readFile(file, bytes) || bytes.empty()) return;
        if (fonts.add(std::move(bytes), label) && names) names->push_back(label);
    };
    if (!p.dir.empty()) add(p.dir / "fonts" / "ui.ttf", "fonts/ui.ttf");
    add(p.engineAssets / "fonts" / "ui.ttf", "engine/fonts/ui.ttf");
    if (!p.dir.empty()) add(p.dir / "fonts" / "title.ttf", "fonts/title.ttf");
    // "@font" of the language chain, game tables first (paths are content paths).
    std::vector<std::string> chain{normalizeTag(language)};
    if (baseLanguage(chain[0]) != chain[0]) chain.push_back(baseLanguage(chain[0]));
    for (auto& tag : chain)
        for (const fs::path& dir : {p.dir.empty() ? fs::path() : p.dir / "lang", p.engineAssets / "lang"}) {
            if (dir.empty()) continue;
            std::string raw;
            if (!readFile(dir / (tag + ".json"), raw)) continue;
            Catalog c;
            try { c.merge(Json::parse(raw)); } catch (const std::exception&) { continue; }
            auto it = c.meta().find("@font");
            if (it == c.meta().end()) continue;
            std::string list = it->second;
            size_t at = 0;
            while (at < list.size()) {
                size_t end = list.find_first_of(",;", at);
                if (end == std::string::npos) end = list.size();
                std::string path = list.substr(at, end - at);
                while (!path.empty() && path.front() == ' ') path.erase(path.begin());
                while (!path.empty() && path.back() == ' ') path.pop_back();
                if (!path.empty()) {
                    // content path: the game folder first, "engine/..." from the engine assets
                    if (path.rfind("engine/", 0) == 0) add(p.engineAssets / path.substr(7), path);
                    else if (!p.dir.empty() && fs::exists(p.dir / path)) add(p.dir / path, path);
                    else add(p.engineAssets / path, path);
                }
                at = end + 1;
            }
        }
    return fonts;
}

FontReport checkFonts(const ProjectTables& p, const Table& t) {
    FontReport r;
    r.language = t.language;
    const FontSet fonts = projectFonts(p, t.language, &r.fonts);
    std::set<char32_t> missing;
    auto scan = [&](const std::string& key, const std::string& text) {
        const auto m = fonts.missing(visibleText(text));
        if (m.empty()) return;
        missing.insert(m.begin(), m.end());
        if (r.keys.size() < 20 && std::find(r.keys.begin(), r.keys.end(), key) == r.keys.end()) r.keys.push_back(key);
    };
    for (auto& [k, v] : t.target.meta()) if (k == "@language") scan(k, v);
    for (auto& [k, e] : t.target.entries()) {
        if (e.plural) { for (auto& f : e.forms) if (!f.empty()) scan(k, f); }
        else scan(k, e.text);
    }
    // A game shows the engine's strings (menu, lobby, HUD) in the same language: their glyphs count too.
    if (t.scope == TableScope::Game && !p.engineAssets.empty()) {
        try {
            const Table engine = openTable(p, t.language, TableScope::Engine);
            for (auto& [k, e] : engine.target.entries()) {
                if (e.plural) { for (auto& f : e.forms) if (!f.empty()) scan("engine:" + k, f); }
                else scan("engine:" + k, e.text);
            }
        } catch (const std::exception&) {}   // a broken engine table is reported by the engine scope itself
    }
    r.missing.assign(missing.begin(), missing.end());
    if (!r.missing.empty()) r.suggestion = suggestedFont(t.language);
    return r;
}

std::vector<FitIssue> estimateFit(const ProjectTables& p, const Table& t, float ratio, size_t limit) {
    std::vector<FitIssue> out;
    const FontSet fonts = projectFonts(p, t.language);
    if (fonts.size() == 0) return out;
    const FontSet baseFonts = projectFonts(p, t.baseLang);
    for (auto& [k, e] : t.target.entries()) {
        if (e.plural || t.todo.count(k)) continue;
        const Entry* be = t.base.find(k);
        if (!be || be->plural || be->text == e.text) continue;
        const std::string src = visibleText(be->text), dst = visibleText(e.text);
        // Multi-line texts wrap: compare the widest line.
        auto widest = [](const FontSet& f, const std::string& s) {
            float w = 0;
            size_t at = 0;
            while (at <= s.size()) {
                size_t nl = s.find('\n', at);
                if (nl == std::string::npos) nl = s.size();
                w = std::max(w, f.measure(std::string_view(s).substr(at, nl - at), 16.0f));
                at = nl + 1;
            }
            return w;
        };
        const float sw = widest(baseFonts, src);
        if (sw < 24) continue;
        const float w = widest(fonts, dst);
        if (w <= sw * ratio) continue;
        out.push_back({k, be->text, e.text, sw, w, w / sw});
    }
    std::sort(out.begin(), out.end(), [](const FitIssue& a, const FitIssue& b) { return a.ratio > b.ratio; });
    if (out.size() > limit) out.resize(limit);
    return out;
}

} // namespace aiverse::i18n
