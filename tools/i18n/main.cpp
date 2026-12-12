// aiverse_i18n — string tables for the engine and games.
//
//   aiverse_i18n check   [--project templates/skirmish] [--engine engine/assets]
//       Validates engine tables against English and the game's tables against its data
//       (names in rules/maps/game.json). Exit code 1 if there are errors.
//   aiverse_i18n extract --project templates/skirmish --lang ru [--write]
//       Prints lang/ru.json with every translatable key: existing translations are kept,
//       missing ones get the source text and a // TODO comment. --write saves it.
//   aiverse_i18n languages --project DIR --add site|de,ja,...
//       Adds languages to game.json ("site" = the 9 site languages) and writes their tables.
//   aiverse_i18n status  --project DIR                 translated / TODO / missing per language
//   aiverse_i18n pending --project DIR --lang de [--limit N]
//       JSON batch of strings that still need a translation (for an agent or translator).
//   aiverse_i18n apply   --project DIR --lang de --in answers.json
//       Checks the answers ({key: text | {plural forms}}) and writes them into lang/de.json.
//   aiverse_i18n fonts   --project DIR [--lang de]     characters no UI font can draw (CJK, Arabic...)
//   aiverse_i18n fit     --project DIR [--lang de] [--ratio 1.5]   translations much wider than the source
//   --engine-tables: pending/apply/status/fonts/fit on engine/assets/lang instead of the game.
#include "engine/data/Json.h"
#include "engine/data/JsonCompose.h"
#include "engine/i18n/GameLanguage.h"
#include "engine/i18n/Localization.h"
#include "engine/i18n/ProjectLocalization.h"
#include "engine/i18n/TextDirection.h"
#include "engine/game/Localize.h"

#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <algorithm>
#include <cstdlib>

using namespace aiverse;
namespace fs = std::filesystem;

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
    if (!readFile(p, text)) throw std::runtime_error(p.string() + ": cannot read");
    try { return Json::parse(text); }
    catch (const std::exception& e) { throw std::runtime_error(p.string() + ": " + e.what()); }
}

std::string quote(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += char(c);
        }
    }
    return o + "\"";
}

struct Game {
    fs::path dir;
    Json manifest, rules;
    std::vector<std::pair<std::string, Json>> maps;
    i18n::GameLanguages langs;
    std::vector<game::SourceString> strings;
};

Game loadGame(const fs::path& dir) {
    Game g;
    g.dir = dir;
    g.manifest = parseFile(dir / "game.json");
    g.rules = readComposedJson((dir / g.manifest.getStr("rules", "rules.json")).string(), fileReader());
    for (auto& m : g.manifest["maps"].items()) {
        std::string f = m.getStr("file");
        g.maps.push_back({f, parseFile(dir / f)});
    }
    g.langs = i18n::readGameLanguages(g.manifest);
    g.strings = game::collectSourceStrings(g.manifest, g.rules, g.maps);
    return g;
}

int report(const std::vector<i18n::Issue>& issues, const std::string& file) {
    int errors = 0;
    for (auto& is : issues) {
        if (is.severity == i18n::Issue::Error) ++errors;
        std::printf("%s: %s: %s: %s\n", file.c_str(), is.severity == i18n::Issue::Error ? "error" : "warning",
                    is.key.c_str(), is.message.c_str());
    }
    return errors;
}

// Engine tables: every language checked against English.
int checkEngine(const fs::path& assets, int& warnings) {
    fs::path dir = assets / "lang";
    if (!fs::exists(dir)) return 0;
    i18n::Catalog en;
    en.merge(parseFile(dir / "en.json"));
    int errors = report(i18n::check(en, "en", en, "en"), (dir / "en.json").string());
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir)) if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) {
        std::string tag = f.stem().string();
        if (tag == "en") continue;
        i18n::Catalog c;
        c.merge(parseFile(f));
        if (c.meta().find("@language") == c.meta().end())
            std::printf("%s: warning: no \"@language\" (name of the language in itself)\n", f.string().c_str());
        auto issues = i18n::check(en, "en", c, tag);
        for (auto& i : issues) if (i.severity == i18n::Issue::Warning) ++warnings;
        errors += report(issues, f.string());
    }
    return errors;
}

// UI documents: every {{ 'key' | tr(lang) }} must exist in `table`; visible text written directly
// in markup (outside tags and {{ }}) is reported as not localizable.
int checkMarkup(const fs::path& dir, const i18n::Catalog& table, const std::string& tableName, int& warnings) {
    if (!fs::exists(dir)) return 0;
    int errors = 0;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir)) if (e.path().extension() == ".rml") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) {
        std::string text;
        readFile(f, text);
        for (auto& k : i18n::markupKeys(text))
            if (!table.find(k)) { std::printf("%s: error: key '%s' is not in %s\n", f.string().c_str(), k.c_str(), tableName.c_str()); ++errors; }
        // text nodes: between '>' and '<', minus {{ }} expressions and comments
        // (<title> is the document's internal name, not shown)
        std::string plain;
        bool inTag = false, inComment = false, inTitle = false;
        char quote = 0;
        for (size_t i = 0; i < text.size(); ++i) {
            if (inComment) { if (text.compare(i, 3, "-->") == 0) { inComment = false; i += 2; } continue; }
            if (inTag) {   // attribute values may contain '>' (data-if="a >= 0")
                if (quote) { if (text[i] == quote) quote = 0; }
                else if (text[i] == '"' || text[i] == '\'') quote = text[i];
                else if (text[i] == '>') inTag = false;
                continue;
            }
            if (text.compare(i, 4, "<!--") == 0) { inComment = true; continue; }
            if (text.compare(i, 7, "<title>") == 0) inTitle = true;
            if (text.compare(i, 8, "</title>") == 0) inTitle = false;
            if (text[i] == '<') { inTag = true; plain += ' '; continue; }
            if (inTitle) continue;
            if (text.compare(i, 2, "{{") == 0) { size_t e = text.find("}}", i); i = e == std::string::npos ? text.size() : e + 1; continue; }
            plain += text[i];
        }
        std::istringstream words(plain);
        for (std::string w; words >> w;) {
            bool letters = false;
            // UTF-8 lead bytes of alphabets (Latin-1/Ext, Greek, Cyrillic, ..., CJK), not of symbols
            // such as ✓ or arrows (E2 xx xx), which need no translation
            for (unsigned char c : w)
                if (std::isalpha(c) || (c >= 0xC3 && c <= 0xD5) || (c >= 0xE3 && c <= 0xED)) letters = true;
            if (letters && w.find("&amp;") == std::string::npos) {
                std::printf("%s: warning: hard-coded text '%s' (use {{ 'key' | tr(lang) }})\n", f.string().c_str(), w.c_str());
                ++warnings;
            }
        }
    }
    return errors;
}

int checkGame(const Game& g, const fs::path& assets, int& warnings) {
    // Base = source text from data, overridden by the game's source-language table if any.
    i18n::Catalog base;
    for (auto& s : g.strings) { i18n::Entry e; e.text = s.text; base.set(s.key, e); }
    fs::path srcFile = g.dir / "lang" / (g.langs.source + ".json");
    if (fs::exists(srcFile)) base.merge(parseFile(srcFile));
    int errors = 0;
    for (auto& tag : g.langs.available) {
        if (!fs::exists(assets / "lang" / (tag + ".json")) && tag != "en") {
            std::printf("%s: warning: engine has no '%s' table, menus will fall back to English\n",
                        (g.dir / "game.json").string().c_str(), tag.c_str());
            ++warnings;
        }
        if (tag == g.langs.source) continue;
        fs::path f = g.dir / "lang" / (tag + ".json");
        if (!fs::exists(f)) {
            std::printf("%s: warning: missing (run: aiverse_i18n extract --project %s --lang %s --write)\n",
                        f.string().c_str(), g.dir.string().c_str(), tag.c_str());
            ++warnings;
            continue;
        }
        i18n::Catalog c;
        c.merge(parseFile(f));
        auto issues = i18n::check(base, g.langs.source, c, tag);
        // Keys that override engine strings are legitimate in game tables.
        std::vector<i18n::Issue> kept;
        i18n::Catalog engineEn;
        if (fs::exists(assets / "lang" / "en.json")) engineEn.merge(parseFile(assets / "lang" / "en.json"));
        for (auto& i : issues)
            if (!(i.message.find("stale key") != std::string::npos && engineEn.find(i.key))) kept.push_back(i);
        for (auto& i : kept) if (i.severity == i18n::Issue::Warning) ++warnings;
        errors += report(kept, f.string());
    }
    return errors;
}

int extract(const fs::path& project, const fs::path& assets, const std::string& tagIn, bool write) {
    const i18n::ProjectTables p = i18n::loadProjectTables(project, assets);
    const std::string tag = i18n::normalizeTag(tagIn);
    int todo = 0;
    const std::string text = i18n::extractTable(p, tag, &todo);
    if (write) {
        const fs::path f = p.dir / "lang" / (tag + ".json");
        fs::create_directories(f.parent_path());
        std::ofstream out(f, std::ios::binary | std::ios::trunc);
        out << text;
        std::fprintf(stderr, "%s: %d to translate\n", f.string().c_str(), todo);
    } else {
        std::fputs(text.c_str(), stdout);
        std::fprintf(stderr, "%d to translate\n", todo);
    }
    return 0;
}

std::string codepoints(const std::vector<char32_t>& cps, size_t limit = 24) {
    std::string s;
    for (size_t i = 0; i < cps.size() && i < limit; ++i) s += i18n::encodeUtf8(std::u32string(1, cps[i]));
    if (cps.size() > limit) s += "...";
    return s;
}

std::vector<std::string> langsArg(const i18n::ProjectTables& p, i18n::TableScope scope, const std::string& lang) {
    if (!lang.empty()) return {lang};
    std::vector<std::string> out;
    const std::string base = scope == i18n::TableScope::Engine ? "en" : p.langs.source;
    for (auto& l : i18n::scopeLanguages(p, scope)) if (l != base) out.push_back(l);
    return out;
}

int status(const i18n::ProjectTables& p, i18n::TableScope scope) {
    for (auto& l : langsArg(p, scope, "")) {
        const i18n::Table t = i18n::openTable(p, l, scope);
        const auto st = i18n::languageStatus(t.base, t.target, l, t.todo);
        std::printf("%-6s %4zu/%zu translated, %zu TODO, %zu missing%s\n", l.c_str(), st.translated, st.total, st.todo, st.missing,
                    t.fileText.empty() ? "  (no table yet)" : "");
    }
    return 0;
}

int fonts(const i18n::ProjectTables& p, i18n::TableScope scope, const std::string& lang) {
    int errors = 0;
    for (auto& l : langsArg(p, scope, lang)) {
        const i18n::FontReport r = i18n::checkFonts(p, i18n::openTable(p, l, scope));
        if (r.missing.empty()) { std::printf("%s: ok\n", l.c_str()); continue; }
        ++errors;
        std::string keys;
        for (auto& k : r.keys) keys += (keys.empty() ? "" : ", ") + k;
        std::printf("%s: error: %zu characters have no glyph in any UI font (%s): %s\n  used by: %s\n"
                    "  fix: put a font that covers them (%s) into the game, e.g. fonts/%s.ttf, and add\n"
                    "       \"@font\": \"fonts/%s.ttf\" to lang/%s.json\n",
                    l.c_str(), r.missing.size(), [&] { std::string f; for (auto& n : r.fonts) f += (f.empty() ? "" : ", ") + n; return f; }().c_str(),
                    codepoints(r.missing).c_str(), keys.c_str(), r.suggestion.empty() ? "a Noto Sans family" : r.suggestion.c_str(),
                    l.c_str(), l.c_str(), l.c_str());
    }
    return errors ? 1 : 0;
}

int fit(const i18n::ProjectTables& p, i18n::TableScope scope, const std::string& lang, float ratio) {
    size_t total = 0;
    for (auto& l : langsArg(p, scope, lang)) {
        const auto issues = i18n::estimateFit(p, i18n::openTable(p, l, scope), ratio);
        for (auto& i : issues)
            std::printf("%s: warning: %s is %.0f%% wider than %s (%.0f px vs %.0f px at 16 px): \"%s\"\n", l.c_str(), i.key.c_str(),
                        double((i.ratio - 1) * 100), "the source", double(i.width), double(i.sourceWidth), i.text.c_str());
        total += issues.size();
    }
    std::printf("%zu string(s) much wider than the source; check them on a phone screen (i18n_fit_check)\n", total);
    return 0;
}

int usage() {
    std::fprintf(stderr,
                 "usage: aiverse_i18n check [--project DIR] [--engine DIR]\n"
                 "       aiverse_i18n extract --project DIR --lang TAG [--write]\n"
                 "       aiverse_i18n languages --project DIR --add site|TAG,TAG...\n"
                 "       aiverse_i18n status  --project DIR [--engine-tables]\n"
                 "       aiverse_i18n pending --project DIR --lang TAG [--limit N] [--engine-tables]\n"
                 "       aiverse_i18n apply   --project DIR --lang TAG --in FILE.json [--engine-tables]\n"
                 "       aiverse_i18n fonts   --project DIR [--lang TAG] [--engine-tables]\n"
                 "       aiverse_i18n fit     --project DIR [--lang TAG] [--ratio 1.5] [--engine-tables]\n");
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    std::string cmd = argv[1], project, lang;
#ifdef AIVERSE_SOURCE_DIR
    fs::path assets = fs::path(AIVERSE_SOURCE_DIR) / "engine" / "assets";
#else
    fs::path assets = "engine/assets";
#endif
    bool write = false, engineTables = false;
    std::string add, in;
    size_t limit = 0;
    float ratio = 1.5f;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--project" && i + 1 < argc) project = argv[++i];
        else if (a == "--engine" && i + 1 < argc) assets = argv[++i];
        else if (a == "--lang" && i + 1 < argc) lang = argv[++i];
        else if (a == "--add" && i + 1 < argc) add = argv[++i];
        else if (a == "--in" && i + 1 < argc) in = argv[++i];
        else if (a == "--limit" && i + 1 < argc) limit = size_t(std::max(0L, std::atol(argv[++i])));
        else if (a == "--ratio" && i + 1 < argc) ratio = float(std::atof(argv[++i]));
        else if (a == "--write") write = true;
        else if (a == "--engine-tables") engineTables = true;
        else return usage();
    }
    const i18n::TableScope scope = engineTables ? i18n::TableScope::Engine : i18n::TableScope::Game;
    try {
        if (cmd == "check") {
            int warnings = 0, errors = checkEngine(assets, warnings);
            i18n::Catalog engineEn;
            if (fs::exists(assets / "lang" / "en.json")) engineEn.merge(parseFile(assets / "lang" / "en.json"));
            errors += checkMarkup(assets / "ui", engineEn, "engine/assets/lang/en.json", warnings);
            if (!project.empty()) {   // a game's ui/ overrides may use engine keys and its own
                i18n::Catalog t = engineEn;
                Game g = loadGame(project);
                fs::path own = g.dir / "lang" / (g.langs.source + ".json");
                if (fs::exists(own)) t.merge(parseFile(own));
                errors += checkMarkup(g.dir / "ui", t, "engine en + " + own.string(), warnings);
            }
            if (!project.empty()) errors += checkGame(loadGame(project), assets, warnings);
            std::printf("%d error(s), %d warning(s)\n", errors, warnings);
            return errors ? 1 : 0;
        }
        if (cmd == "extract") {
            if (project.empty() || lang.empty()) return usage();
            return extract(project, assets, lang, write);
        }
        if (!engineTables && project.empty() &&
            (cmd == "languages" || cmd == "status" || cmd == "pending" || cmd == "apply" || cmd == "fonts" || cmd == "fit"))
            return usage();
        if (cmd == "languages") {
            if (add.empty()) return usage();
            i18n::ProjectTables p = i18n::loadProjectTables(project, assets);
            std::vector<std::string> tags;
            for (size_t at = 0; at <= add.size();) {
                size_t c = add.find(',', at);
                if (c == std::string::npos) c = add.size();
                if (c > at) tags.push_back(add.substr(at, c - at));
                at = c + 1;
            }
            const auto added = i18n::addLanguages(p, tags);
            std::string list;
            for (auto& l : p.langs.available) list += (list.empty() ? "" : ", ") + l;
            std::printf("languages: %s (%zu new); tables written to lang/, translate with: aiverse_i18n pending\n", list.c_str(), added.size());
            return 0;
        }
        const i18n::ProjectTables p = i18n::loadProjectTables(project, assets);
        if (cmd == "status") return status(p, scope);
        if (cmd == "fonts") return fonts(p, scope, lang);
        if (cmd == "fit") return fit(p, scope, lang, ratio);
        if (cmd == "pending") {
            if (lang.empty()) return usage();
            const i18n::Table t = i18n::openTable(p, lang, scope);
            const auto items = i18n::pendingStrings(t.base, t.baseLang, t.target, t.language, t.todo);
            std::puts(i18n::pendingBatch(items, t.language, t.baseLang, limit).dump(2).c_str());
            return 0;
        }
        if (cmd == "apply") {
            if (lang.empty() || in.empty()) return usage();
            const i18n::Table t = i18n::openTable(p, lang, scope);
            const i18n::ApplyResult r = i18n::applyTranslations(t.fileText, t.base, t.baseLang, t.language, parseFile(in));
            if (!r.applied.empty()) {
                fs::create_directories(t.file.parent_path());
                std::ofstream out(t.file, std::ios::binary | std::ios::trunc);
                out << r.text;
            }
            report(r.issues, t.file.string());
            std::printf("%zu applied, %zu refused\n", r.applied.size(), r.errors());
            return r.errors() ? 1 : 0;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "aiverse_i18n: %s\n", e.what());
        return 1;
    }
    return usage();
}
