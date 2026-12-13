#include "Translation.h"
#include "TextDirection.h"
#include "../data/Json.h"

#include <algorithm>

namespace aiverse::i18n {

namespace {

std::string jsonQuoted(const std::string& s) { return Json::string(s).dump(-1); }

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return std::string(s.substr(a, b - a));
}

// The value part of a line with its trailing "// comment" removed (outside of strings).
std::string withoutComment(std::string_view line) {
    bool inStr = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (inStr) {
            if (c == '\\') ++i;
            else if (c == '"') inStr = false;
        } else if (c == '"') inStr = true;
        else if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') return trim(line.substr(0, i));
    }
    return trim(line);
}

// Key of a `"key": value` line (unescaped), empty when the line is no such line.
std::string lineKey(std::string_view line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (i >= line.size() || line[i] != '"') return {};
    std::string key;
    for (++i; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) { key += line[++i]; continue; }
        if (line[i] == '"') break;
        key += line[i];
    }
    if (i >= line.size()) return {};
    ++i;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    return i < line.size() && line[i] == ':' ? key : std::string();
}

std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) { lines.emplace_back(text.substr(at)); break; }
        lines.emplace_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    return lines;
}

std::vector<std::string> sortedPlaceholders(const Entry& e) {
    std::vector<std::string> out;
    if (e.plural) { for (auto& f : e.forms) if (!f.empty()) for (auto& n : placeholders(f)) out.push_back(n); }
    else out = placeholders(e.text);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::string joinNames(const std::vector<std::string>& v) {
    std::string s;
    for (auto& x : v) s += (s.empty() ? "{" : ", {") + x + "}";
    return s.empty() ? std::string("none") : s;
}

bool balanced(std::string_view p) {
    for (size_t i = 0; i < p.size(); ++i) {
        if ((p[i] == '{' || p[i] == '}') && i + 1 < p.size() && p[i + 1] == p[i]) { ++i; continue; }
        if (p[i] == '}') return false;
        if (p[i] == '{') {
            const size_t e = p.find_first_of("{}", i + 1);
            if (e == std::string_view::npos || p[e] != '}') return false;
            i = e;
        }
    }
    return true;
}

} // namespace

const std::vector<std::string>& siteLanguages() {
    static const std::vector<std::string> k = {"en", "ru", "zh-CN", "ja", "ko", "es", "pt-BR", "de", "fr"};
    return k;
}

std::string builtinSelfName(std::string_view tag) {
    static const std::pair<const char*, const char*> k[] = {
        {"en", "English"}, {"ru", "Русский"}, {"zh-CN", "简体中文"}, {"zh-TW", "繁體中文"}, {"zh", "中文"}, {"ja", "日本語"},
        {"ko", "한국어"}, {"es", "Español"}, {"pt-BR", "Português (Brasil)"}, {"pt", "Português"}, {"de", "Deutsch"},
        {"fr", "Français"}, {"it", "Italiano"}, {"pl", "Polski"}, {"uk", "Українська"}, {"tr", "Türkçe"}, {"ar", "العربية"},
        {"he", "עברית"}, {"fa", "فارسی"}, {"hi", "हिन्दी"}, {"th", "ไทย"}, {"vi", "Tiếng Việt"}, {"id", "Bahasa Indonesia"},
        {"nl", "Nederlands"}, {"sv", "Svenska"}, {"cs", "Čeština"}, {"qps", "Pseudo"}};
    const std::string t = normalizeTag(tag);
    for (auto& [code, name] : k) if (t == code) return name;
    const std::string b = baseLanguage(t);
    for (auto& [code, name] : k) if (b == code) return name;
    return {};
}

std::set<std::string> todoKeys(std::string_view raw) {
    std::set<std::string> out;
    for (auto& line : splitLines(raw)) {
        const std::string t = trim(line);
        if (t.size() < 7 || t.compare(t.size() - 7, 7, "// TODO") != 0) continue;
        if (auto k = lineKey(line); !k.empty()) out.insert(k);
    }
    return out;
}

std::vector<PendingString> pendingStrings(const Catalog& base, const std::string& baseLang, const Catalog& target,
                                          const std::string& targetLang, const std::set<std::string>& todo) {
    std::vector<PendingString> out;
    const bool same = baseLanguage(baseLang) == baseLanguage(targetLang);
    for (auto& [key, be] : base.entries()) {
        const Entry* te = target.find(key);
        if (te && !todo.count(key)) continue;
        if (same && !te) continue;
        PendingString p;
        p.key = key;
        p.source = be;
        p.placeholders = sortedPlaceholders(be);
        if (be.plural) p.forms = requiredPlurals(targetLang);
        p.missing = te == nullptr;
        if (te && !te->plural) p.current = te->text;
        out.push_back(std::move(p));
    }
    return out;
}

Json pendingBatch(const std::vector<PendingString>& items, const std::string& targetLang, const std::string& baseLang, size_t limit) {
    Json b = Json::object();
    b.set("language", Json::string(targetLang));
    if (auto n = builtinSelfName(targetLang); !n.empty()) b.set("languageName", Json::string(n));
    b.set("sourceLanguage", Json::string(baseLang));
    b.set("direction", Json::string(isRtlLanguage(targetLang) ? "rtl" : "ltr"));
    Json forms = Json::array();
    for (Plural p : requiredPlurals(targetLang)) forms.push(Json::string(pluralName(p)));
    b.set("pluralForms", forms);
    Json rules = Json::array();
    for (const char* r : {
             "Translate the meaning for a game UI: short, natural, the register players expect in this language.",
             "Keep every {placeholder} exactly as written; you may move it inside the sentence. {{ and }} are literal braces.",
             "Plural keys: answer an object with every form listed in pluralForms (e.g. {\"one\": ..., \"other\": ...}).",
             "Keep markup, line breaks (\\n) and leading/trailing spaces; do not add quotes or explanations.",
             "Prefer a length close to the source: UI buttons and labels have fixed widths.",
             "Answer with {\"<key>\": \"<translation>\", ...} and pass it to i18n_apply (or aiverse_i18n apply)."})
        rules.push(Json::string(r));
    b.set("rules", rules);
    Json strings = Json::array();
    const size_t n = limit ? std::min(limit, items.size()) : items.size();
    for (size_t i = 0; i < n; ++i) {
        const PendingString& p = items[i];
        Json s = Json::object();
        s.set("key", Json::string(p.key));
        if (p.source.plural) {
            Json src = Json::object();
            for (int f = 0; f < kPluralCount; ++f)
                if (!p.source.forms[f].empty()) src.set(pluralName(Plural(f)), Json::string(p.source.forms[f]));
            s.set("source", src);
            Json need = Json::array();
            for (Plural f : p.forms) need.push(Json::string(pluralName(f)));
            s.set("forms", need);
        } else {
            s.set("source", Json::string(p.source.text));
        }
        if (!p.placeholders.empty()) {
            Json ph = Json::array();
            for (auto& x : p.placeholders) ph.push(Json::string(x));
            s.set("placeholders", ph);
        }
        strings.push(s);
    }
    b.set("strings", strings);
    b.set("count", Json::number(int64_t(n)));
    b.set("remaining", Json::number(int64_t(items.size() - n)));
    return b;
}

size_t ApplyResult::errors() const {
    return size_t(std::count_if(issues.begin(), issues.end(), [](const Issue& i) { return i.severity == Issue::Error; }));
}

ApplyResult applyTranslations(std::string_view raw, const Catalog& base, const std::string& baseLang,
                              const std::string& targetLang, const Json& answersIn) {
    ApplyResult r;
    auto issue = [&](Issue::Severity s, const std::string& key, std::string msg) { r.issues.push_back({s, targetLang, key, std::move(msg)}); };
    // Normalize the answers to {key: value}.
    std::vector<std::pair<std::string, Json>> answers;
    if (answersIn.has("strings") && answersIn["strings"].isArray()) {
        for (auto& s : answersIn["strings"].items())
            if (s.has("translation")) answers.emplace_back(s.getStr("key"), s["translation"]);
    } else if (answersIn.isObject()) {
        for (auto& [k, v] : answersIn.members()) if (!k.empty() && k[0] != '@') answers.emplace_back(k, v);
    }
    // Validate each answer and render its value as JSON text.
    std::vector<std::pair<std::string, std::string>> accepted;
    for (auto& [key, v] : answers) {
        const Entry* be = base.find(key);
        if (!be) { issue(Issue::Error, key, "not a key of " + baseLang + " (typo, or the key was removed)"); continue; }
        const auto want = sortedPlaceholders(*be);
        Entry got;
        if (v.isString()) {
            got.text = v.str();
            if (be->plural) {
                const auto need = requiredPlurals(targetLang);
                if (need.size() == 1 && need[0] == Plural::Other) { got.plural = true; got.forms[int(Plural::Other)] = got.text; }
                else { issue(Issue::Error, key, "plural key: answer an object with forms " + [&] {
                           std::string s; for (Plural p : need) s += (s.empty() ? "" : ", ") + std::string(pluralName(p)); return s; }()); continue; }
            }
        } else if (v.isObject()) {
            got.plural = true;
            bool bad = false;
            for (auto& [f, t] : v.members()) {
                Plural p;
                if (!parsePlural(f, p) || !t.isString()) { bad = true; break; }
                got.forms[int(p)] = t.str();
            }
            if (bad) { issue(Issue::Error, key, "plural forms are zero/one/two/few/many/other with text values"); continue; }
            if (!be->plural) { issue(Issue::Error, key, "a plain string is expected (the source is not plural)"); continue; }
            bool missingForm = false;
            for (Plural p : requiredPlurals(targetLang))
                if (got.forms[int(p)].empty()) { issue(Issue::Error, key, std::string("missing plural form '") + pluralName(p) + "'"); missingForm = true; }
            if (missingForm) continue;
        } else {
            issue(Issue::Error, key, "the translation must be a string or an object of plural forms");
            continue;
        }
        // Placeholders: the same set as the source (a plural form may drop {count}, e.g. "one": "a unit").
        bool ok = true, empty = true;
        std::vector<std::string> patterns;
        if (got.plural) { for (auto& f : got.forms) if (!f.empty()) patterns.push_back(f); }
        else patterns.push_back(got.text);
        std::vector<std::string> used;
        for (auto& p : patterns) {
            if (!trim(p).empty()) empty = false;
            if (!balanced(p)) { issue(Issue::Error, key, "unbalanced braces (use {{ and }} for literal braces)"); ok = false; }
            for (auto& n : placeholders(p)) {
                used.push_back(n);
                if (!std::binary_search(want.begin(), want.end(), n)) {
                    issue(Issue::Error, key, "unknown placeholder {" + n + "} (" + baseLang + " has " + joinNames(want) + ")");
                    ok = false;
                }
            }
        }
        if (empty) { issue(Issue::Error, key, "empty translation"); continue; }
        std::sort(used.begin(), used.end());
        for (auto& n : want)
            if (!std::binary_search(used.begin(), used.end(), n) && !(got.plural && n == "count")) {
                issue(Issue::Error, key, "placeholder {" + n + "} is missing");
                ok = false;
            }
        if (!ok) continue;
        std::string value;
        if (got.plural) {
            value = "{ ";
            bool first = true;
            for (int f = 0; f < kPluralCount; ++f) {
                if (got.forms[f].empty()) continue;
                value += (first ? "" : ", ") + jsonQuoted(pluralName(Plural(f))) + ": " + jsonQuoted(got.forms[f]);
                first = false;
            }
            value += " }";
        } else {
            value = jsonQuoted(got.text);
        }
        accepted.emplace_back(key, std::move(value));
    }
    // Patch the file text: replace a key's line in place, append new keys before the closing brace.
    std::vector<std::string> lines = splitLines(raw);
    const bool blank = trim(raw).empty();
    if (blank) {
        lines = {"{"};
        if (auto self = builtinSelfName(targetLang); !self.empty()) lines.push_back("  \"@language\": " + jsonQuoted(self));
        lines.push_back("}");
        lines.push_back("");
    }
    std::vector<std::pair<std::string, std::string>> appended;
    for (auto& [key, value] : accepted) {
        bool done = false;
        for (auto& line : lines) {
            if (lineKey(line) != key) continue;
            const std::string body = withoutComment(line);
            const bool comma = !body.empty() && body.back() == ',';
            const size_t indent = line.find_first_not_of(" \t");
            line = line.substr(0, indent) + jsonQuoted(key) + ": " + value + (comma ? "," : "");
            done = true;
            break;
        }
        if (done) r.applied.push_back(key);
        else appended.emplace_back(key, value);
    }
    if (!appended.empty()) {
        size_t close = lines.size();
        while (close > 0 && trim(lines[close - 1]).rfind('}', 0) != 0) --close;
        if (close == 0) { issue(Issue::Error, "", "the table has no closing brace"); r.text = std::string(raw); return r; }
        --close;
        // The previous value line needs a comma now.
        for (size_t i = close; i > 0; --i) {
            std::string& prev = lines[i - 1];
            const std::string body = withoutComment(prev);
            if (body.empty()) continue;
            if (body == "{") break;
            if (body.back() != ',') {
                const size_t at = prev.find(body) + body.size();
                prev.insert(at, ",");
            }
            break;
        }
        std::vector<std::string> add;
        for (size_t i = 0; i < appended.size(); ++i) {
            add.push_back("  " + jsonQuoted(appended[i].first) + ": " + appended[i].second + (i + 1 < appended.size() ? "," : ""));
            r.applied.push_back(appended[i].first);
        }
        lines.insert(lines.begin() + std::ptrdiff_t(close), add.begin(), add.end());
    }
    for (size_t i = 0; i < lines.size(); ++i) r.text += lines[i] + (i + 1 < lines.size() ? "\n" : "");
    // The result must still be a valid table.
    try {
        Catalog check;
        check.merge(Json::parse(r.text));
    } catch (const std::exception& e) {
        issue(Issue::Error, "", std::string("patched table does not parse: ") + e.what());
        r.text = std::string(raw);
        r.applied.clear();
    }
    return r;
}

LanguageStatus languageStatus(const Catalog& base, const Catalog& target, const std::string& targetLang, const std::set<std::string>& todo) {
    LanguageStatus s;
    s.language = targetLang;
    for (auto& [key, be] : base.entries()) {
        (void)be;
        ++s.total;
        if (!target.find(key)) ++s.missing;
        else if (todo.count(key)) ++s.todo;
        else ++s.translated;
    }
    return s;
}

} // namespace aiverse::i18n
