// Localization operations (MCP and Studio "Локализация" window): languages of the game, what still needs
// a translation, the agent translation round trip (i18n_pending -> translate -> i18n_apply), fonts for
// CJK / Arabic / Hebrew, and whether translated text fits the screens (estimate and real client layout).
// Shared logic: engine/i18n/ProjectLocalization.h, engine/i18n/Translation.h. Guide: docs/localization.md.
#include "LocalizationOps.h"
#include "UiOps.h"

#include "engine/i18n/ProjectLocalization.h"
#include "engine/i18n/TextDirection.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace aiverse::editor {

namespace {

using i18n::TableScope;

TableScope scopeOf(const Json& p) {
    const std::string s = p.getStr("scope", "game");
    if (s == "game") return TableScope::Game;
    if (s == "engine") return TableScope::Engine;
    throw std::runtime_error("scope is \"game\" or \"engine\"");
}

fs::path engineAssets(const Workspace& ws) { return fs::path(ws.engineDir) / "engine" / "assets"; }

i18n::ProjectTables tables(const Workspace& ws, TableScope scope) {
    if (scope == TableScope::Game && ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
    return i18n::loadProjectTables(scope == TableScope::Game ? fs::path(ws.project.dir) : fs::path(), engineAssets(ws));
}

std::string baseOf(const i18n::ProjectTables& p, TableScope scope) { return scope == TableScope::Engine ? "en" : p.langs.source; }

std::vector<std::string> targetLanguages(const i18n::ProjectTables& p, TableScope scope, const Json& params) {
    if (params.has("lang")) return {i18n::normalizeTag(params.getStr("lang"))};
    std::vector<std::string> out;
    for (auto& l : i18n::scopeLanguages(p, scope)) if (l != baseOf(p, scope)) out.push_back(l);
    return out;
}

Json issuesJson(const std::vector<i18n::Issue>& issues) {
    Json a = Json::array();
    for (auto& i : issues) {
        Json o = Json::object();
        o.set("severity", Json::string(i.severity == i18n::Issue::Error ? "error" : "warning"));
        o.set("key", Json::string(i.key));
        o.set("message", Json::string(i.message));
        a.push(o);
    }
    return a;
}

std::string cps(const std::vector<char32_t>& v, size_t limit = 40) {
    std::string s;
    for (size_t i = 0; i < v.size() && i < limit; ++i) s += i18n::encodeUtf8(std::u32string(1, v[i]));
    return s;
}

void writeText(const fs::path& f, const std::string& text) {
    fs::create_directories(f.parent_path());
    std::ofstream o(f, std::ios::binary | std::ios::trunc);
    if (!o) throw std::runtime_error("cannot write " + f.filename().string());
    o << text;
}

const char* kScope = R"("scope": {"type": "string", "enum": ["game", "engine"], "description": "game tables (default) or engine/assets/lang"})";

} // namespace

Json localizationStatus(Workspace& ws, const Json& p) {
    const TableScope scope = scopeOf(p);
    const auto t = tables(ws, scope);
    Json langs = Json::array();
    size_t pendingTotal = 0;
    for (auto& l : i18n::scopeLanguages(t, scope)) {
        Json o = Json::object();
        o.set("language", Json::string(l));
        o.set("name", Json::string(i18n::builtinSelfName(l)));
        o.set("direction", Json::string(i18n::isRtlLanguage(l) ? "rtl" : "ltr"));
        if (l == baseOf(t, scope)) {
            o.set("source", Json::fromBool(true));
            o.set("total", Json::number(int64_t(scope == TableScope::Engine ? t.engineBase.entries().size() : t.base.entries().size())));
        } else {
            const i18n::Table tb = i18n::openTable(t, l, scope);
            const auto st = i18n::languageStatus(tb.base, tb.target, l, tb.todo);
            o.set("total", Json::number(int64_t(st.total)));
            o.set("translated", Json::number(int64_t(st.translated)));
            o.set("todo", Json::number(int64_t(st.todo)));
            o.set("missing", Json::number(int64_t(st.missing)));
            o.set("hasTable", Json::fromBool(!tb.fileText.empty()));
            const auto fr = i18n::checkFonts(t, tb);
            o.set("missingGlyphs", Json::number(int64_t(fr.missing.size())));
            if (!fr.suggestion.empty()) o.set("suggestedFont", Json::string(fr.suggestion));
            pendingTotal += st.todo + st.missing;
        }
        langs.push(o);
    }
    Json r = Json::object();
    r.set("scope", Json::string(scope == TableScope::Engine ? "engine" : "game"));
    r.set("sourceLanguage", Json::string(baseOf(t, scope)));
    r.set("languages", langs);
    Json site = Json::array();
    for (auto& l : i18n::siteLanguages()) site.push(Json::string(l));
    r.set("siteLanguages", site);
    r.set("summary", Json::string("Языков: " + std::to_string(langs.size()) + ", строк без перевода: " + std::to_string(pendingTotal)));
    return r;
}

void registerLocalizationOps(Workspace& ws) {
    ws.registerOp({"i18n_status",
        "Localization overview: languages of the game (or of the engine tables with scope \"engine\"), per language "
        "translated / TODO / missing strings, direction (rtl for ar, he, fa...), characters no UI font can draw, the 9 site "
        "languages. Start here, then i18n_languages_add, i18n_pending + i18n_apply, i18n_fonts, i18n_fit_check.",
        Json::parse(std::string(R"({"properties": {)") + kScope + "}}"),
        [&ws](const Json& p) { return localizationStatus(ws, p); }});

    ws.registerOp({"i18n_languages_add",
        "Add languages to the game: game.json \"languages\" (one Undo step) and lang/<tag>.json for each with every "
        "translatable key (missing ones are copies of the source marked // TODO). \"site\" adds the 9 site languages "
        "(en, ru, zh-CN, ja, ko, es, pt-BR, de, fr). Then translate with i18n_pending / i18n_apply.",
        Json::parse(R"({"properties": {"languages": {"type": "array", "items": {"type": "string"},
            "description": "BCP 47 tags (de, pt-BR, zh-CN, ar) or \"site\""}}, "required": ["languages"]})"),
        [&ws](const Json& p) {
            auto t = tables(ws, TableScope::Game);
            std::vector<std::string> tags;
            for (auto& l : p["languages"].items()) {
                if (l.str() == "site") { tags.insert(tags.end(), i18n::siteLanguages().begin(), i18n::siteLanguages().end()); continue; }
                const std::string n = i18n::normalizeTag(l.str());
                if (n.empty()) throw std::runtime_error("bad language tag '" + l.str() + "'");
                tags.push_back(n);
            }
            if (tags.empty()) throw std::runtime_error("languages is empty");
            std::vector<std::string> langs = t.langs.available;
            if (langs.empty()) langs.push_back(t.langs.source);
            Json added = Json::array();
            for (auto& l : tags)
                if (std::find(langs.begin(), langs.end(), l) == langs.end()) { langs.push_back(l); added.push(Json::string(l)); }
            if (added.size()) {
                Json arr = Json::array();
                for (auto& l : langs) arr.push(Json::string(l));
                ws.project.manifest.set("languages", arr);
                if (!ws.project.manifest.has("sourceLanguage")) ws.project.manifest.set("sourceLanguage", Json::string(t.langs.source));
                ws.project.manifestDirty = true;
                std::string err;
                if (!ws.project.saveManifest(&err, "Языки игры")) throw std::runtime_error(err);
                t = tables(ws, TableScope::Game);
            }
            Json written = Json::array();
            for (auto& l : tags) {
                if (l == t.langs.source) continue;
                int todo = 0;
                writeText(fs::path(ws.project.dir) / "lang" / (l + ".json"), i18n::extractTable(t, l, &todo));
                Json o = Json::object();
                o.set("language", Json::string(l));
                o.set("todo", Json::number(int64_t(todo)));
                written.push(o);
            }
            Json r = Json::object();
            r.set("added", added);
            r.set("tables", written);
            r.set("summary", Json::string("Добавлено языков: " + std::to_string(added.size()) + "; таблицы обновлены: " + std::to_string(written.size())));
            return r;
        }});

    ws.registerOp({"i18n_pending",
        "Strings of one language that still need a translation, as a batch for the agent: language, direction, plural "
        "forms the language needs, rules (keep {placeholders}, short UI text), and strings [{key, source, placeholders, "
        "forms}]. Translate them yourself and send {key: text | {one, few, many, other}} to i18n_apply. 'limit' "
        "returns a chunk (\"remaining\" tells how many are left).",
        Json::parse(std::string(R"({"properties": {"lang": {"type": "string"}, "limit": {"type": "integer"}, )") + kScope +
                    R"(}, "required": ["lang"]})"),
        [&ws](const Json& p) {
            const TableScope scope = scopeOf(p);
            const auto t = tables(ws, scope);
            const auto tb = i18n::openTable(t, p.getStr("lang"), scope);
            if (tb.language == tb.baseLang) throw std::runtime_error(tb.language + " is the source language");
            const auto items = i18n::pendingStrings(tb.base, tb.baseLang, tb.target, tb.language, tb.todo);
            Json r = i18n::pendingBatch(items, tb.language, tb.baseLang, size_t(std::max<int64_t>(0, p["limit"].integer(0))));
            r.set("summary", Json::string(tb.language + ": к переводу " + std::to_string(items.size())));
            return r;
        }});

    ws.registerOp({"i18n_apply",
        "Write translations into lang/<lang>.json (or engine/assets/lang with scope \"engine\"). Every answer is checked: "
        "the key exists in the source, {placeholders} are the same, plural keys have every form the language needs, "
        "text is not empty. Accepted answers are written in place (comments and other keys kept, // TODO removed); "
        "refused ones come back in 'issues' to fix and resend.",
        Json::parse(std::string(R"({"properties": {"lang": {"type": "string"}, "translations": {"type": "object",
            "description": "{key: text} or {key: {one: .., other: ..}}"}, )") + kScope + R"(}, "required": ["lang", "translations"]})"),
        [&ws](const Json& p) {
            const TableScope scope = scopeOf(p);
            const auto t = tables(ws, scope);
            const auto tb = i18n::openTable(t, p.getStr("lang"), scope);
            const auto res = i18n::applyTranslations(tb.fileText, tb.base, tb.baseLang, tb.language, p["translations"]);
            if (!res.applied.empty()) writeText(tb.file, res.text);
            const auto after = i18n::openTable(t, tb.language, scope);
            const auto st = i18n::languageStatus(after.base, after.target, after.language, after.todo);
            Json r = Json::object();
            Json applied = Json::array();
            for (auto& k : res.applied) applied.push(Json::string(k));
            r.set("applied", applied);
            r.set("issues", issuesJson(res.issues));
            r.set("remaining", Json::number(int64_t(st.todo + st.missing)));
            r.set("summary", Json::string(tb.language + ": записано " + std::to_string(res.applied.size()) + ", отклонено " +
                                          std::to_string(res.errors()) + ", осталось " + std::to_string(st.todo + st.missing)));
            return r;
        }});

    ws.registerOp({"i18n_fonts",
        "Characters of each language that no UI font can draw (they would show as empty boxes): CJK, Arabic, Hebrew, "
        "Thai... Fonts checked: the game's fonts/ui.ttf, the engine UI font (Noto Sans: Latin, Cyrillic, Greek), "
        "fonts/title.ttf and the language's \"@font\" fallback fonts. Fix: add a font file to the game (e.g. Noto Sans SC) "
        "and \"@font\": \"fonts/<file>\" to lang/<tag>.json.",
        Json::parse(std::string(R"({"properties": {"lang": {"type": "string"}, )") + kScope + "}}"),
        [&ws](const Json& p) {
            const TableScope scope = scopeOf(p);
            const auto t = tables(ws, scope);
            Json out = Json::array();
            size_t bad = 0;
            for (auto& l : targetLanguages(t, scope, p)) {
                const auto fr = i18n::checkFonts(t, i18n::openTable(t, l, scope));
                Json o = Json::object();
                o.set("language", Json::string(l));
                o.set("missingCount", Json::number(int64_t(fr.missing.size())));
                if (!fr.missing.empty()) {
                    ++bad;
                    o.set("missing", Json::string(cps(fr.missing)));
                    Json keys = Json::array();
                    for (auto& k : fr.keys) keys.push(Json::string(k));
                    o.set("keys", keys);
                    if (!fr.suggestion.empty()) o.set("suggestedFont", Json::string(fr.suggestion));
                }
                Json fonts = Json::array();
                for (auto& f : fr.fonts) fonts.push(Json::string(f));
                o.set("fonts", fonts);
                out.push(o);
            }
            Json r = Json::object();
            r.set("languages", out);
            r.set("summary", Json::string(bad ? "Нет глифов в шрифтах для языков: " + std::to_string(bad) : std::string("Шрифты покрывают все языки")));
            return r;
        }});

    ws.registerOp({"i18n_fit_estimate",
        "Quick width check without running the game: translations wider than the source by more than 'ratio' (default 1.5) "
        "at the UI size, measured with the real fonts, widest first. Candidates for shorter wording; confirm on screens "
        "with i18n_fit_check.",
        Json::parse(std::string(R"({"properties": {"lang": {"type": "string"}, "ratio": {"type": "number"}, )") + kScope + "}}"),
        [&ws](const Json& p) {
            const TableScope scope = scopeOf(p);
            const auto t = tables(ws, scope);
            const float ratio = p.has("ratio") ? float(p["ratio"].toDouble(1.5)) : 1.5f;
            Json out = Json::array();
            for (auto& l : targetLanguages(t, scope, p))
                for (auto& i : i18n::estimateFit(t, i18n::openTable(t, l, scope), ratio, 30)) {
                    Json o = Json::object();
                    o.set("language", Json::string(l));
                    o.set("key", Json::string(i.key));
                    o.set("source", Json::string(i.source));
                    o.set("text", Json::string(i.text));
                    o.set("ratio", Json::number(double(i.ratio), 2));
                    out.push(o);
                }
            Json r = Json::object();
            r.set("wide", out);
            r.set("summary", Json::string("Заметно длиннее исходника: " + std::to_string(out.size())));
            return r;
        }});

    ws.registerOp({"i18n_fit_check",
        "Does the translated text fit? Runs the real game client per language on a screen and device (like ui_preview) "
        "and reports every text that overflows its box or is cut by a clipping parent or the screen edge, after the "
        "real layout with the real fonts. 'langs' (default: every language of the game plus \"qps\", the pseudo-locale "
        "that makes text ~35% longer), 'screens' (default: the start screen), 'device' (default iphone-se, a small "
        "phone), 'landscape'. 'screenshots': true adds a PNG of each run that has problems. Needs a display (desktop).",
        Json::parse(R"({"properties": {"langs": {"type": "array", "items": {"type": "string"}}, "screens": {"type": "array",
            "items": {"type": "string"}}, "device": {"type": "string"}, "landscape": {"type": "boolean"},
            "screenshots": {"type": "boolean"}, "frames": {"type": "integer"}}})"),
        [&ws](const Json& p) {
            const auto t = tables(ws, TableScope::Game);
            std::vector<std::string> langs;
            for (auto& l : p["langs"].items()) langs.push_back(l.str());
            if (langs.empty()) {
                langs = i18n::scopeLanguages(t, TableScope::Game);
                langs.push_back("qps");
            }
            std::vector<std::string> screens;
            for (auto& s : p["screens"].items()) screens.push_back(s.str());
            if (screens.empty()) screens.push_back("");
            Json runs = Json::array();
            size_t problems = 0;
            for (auto& lang : langs)
                for (auto& screen : screens) {
                    Json q = Json::object();
                    q.set("lang", Json::string(lang));
                    q.set("device", Json::string(p.getStr("device", "iphone-se")));
                    if (p.has("landscape")) q.set("landscape", Json::fromBool(p.getBool("landscape")));
                    if (!screen.empty()) q.set("screen", Json::string(screen));
                    q.set("frames", Json::number(int64_t(p["frames"].integer(40))));
                    const fs::path report = fs::temp_directory_path() /
                        ("aiverse-fit-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
                    Json run = Json::object();
                    run.set("language", Json::string(lang));
                    run.set("screen", Json::string(screen.empty() ? "start" : screen));
                    try {
                        Json shot = runUiPreview(ws, q, report.string());
                        std::ifstream f(report, std::ios::binary);
                        std::stringstream ss;
                        ss << f.rdbuf();
                        std::error_code ec;
                        fs::remove(report, ec);
                        if (ss.str().empty()) throw std::runtime_error("the client wrote no text report (old AiverseGame build?)");
                        const Json rep = Json::parse(ss.str());
                        run.set("overflows", rep["overflows"]);
                        problems += rep["overflows"].size();
                        if (rep["overflows"].size() && p.getBool("screenshots")) run.set("png_base64", shot["png_base64"]);
                        if (shot["log"].size()) run.set("log", shot["log"]);
                    } catch (const std::exception& e) {
                        run.set("error", Json::string(e.what()));
                    }
                    runs.push(run);
                }
            Json r = Json::object();
            r.set("runs", runs);
            r.set("problems", Json::number(int64_t(problems)));
            r.set("summary", Json::string(problems ? "Текст не влезает: " + std::to_string(problems) + " мест" : std::string("Весь текст влезает")));
            return r;
        }});
}

} // namespace aiverse::editor
