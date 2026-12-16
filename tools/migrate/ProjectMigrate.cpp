#include "ProjectMigrate.h"

#include "engine/core/ApiVersion.h"
#include "engine/data/Json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace aiverse::migrate {

namespace {

bool readText(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

bool writeText(const fs::path& p, const std::string& text) {
    const fs::path tmp = p.string() + ".migrate-tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        if (!f) return false;
    }
    std::error_code ec;
    fs::rename(tmp, p, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}

std::string rel(const fs::path& root, const fs::path& p) {
    std::error_code ec;
    fs::path r = fs::relative(p, root, ec);
    return (ec ? p.filename() : r).generic_string();
}

bool hasExt(const fs::path& p, const char* ext) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return e == ext;
}

// Folders a migration never looks into: build outputs, VCS, tool caches, hidden folders.
bool skippedDir(const fs::path& p) {
    const std::string n = p.filename().string();
    return n.empty() || n[0] == '.' || n == "Builds" || n == "build" || n == "node_modules" || n == "__pycache__";
}

std::vector<fs::path> projectFiles(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_directory(ec)) {
            if (skippedDir(it->path())) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec)) out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());   // deterministic report order
    return out;
}

fs::path findProjectFile(const fs::path& dir) {
    std::vector<fs::path> aiv, legacy;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        if (hasExt(e.path(), ".aiverse")) aiv.push_back(e.path());
        else if (hasExt(e.path(), ".rtsproj")) legacy.push_back(e.path());
    }
    std::sort(aiv.begin(), aiv.end());
    std::sort(legacy.begin(), legacy.end());
    if (!aiv.empty()) return aiv.front();
    if (!legacy.empty()) return legacy.front();
    return {};
}

fs::path resolveDir(const fs::path& in) {
    std::error_code ec;
    fs::path p = fs::absolute(in, ec);
    if (fs::is_regular_file(p, ec)) p = p.parent_path();
    return p;
}

// Skips whitespace and // or /* */ comments from i; returns the next significant index.
size_t skipBlank(const std::string& t, size_t i) {
    while (i < t.size()) {
        const char c = t[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++i; continue; }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '/') {
            while (i < t.size() && t[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            const size_t e = t.find("*/", i + 2);
            i = e == std::string::npos ? t.size() : e + 2;
            continue;
        }
        break;
    }
    return i;
}

// End (one past the closing quote) of the string literal starting at t[i] == '"'.
size_t stringEnd(const std::string& t, size_t i) {
    for (++i; i < t.size(); ++i) {
        if (t[i] == '\\') { ++i; continue; }
        if (t[i] == '"') return i + 1;
    }
    return t.size();
}

} // namespace

int currentProjectFormat() { return kApiVersionMajor; }

int projectFormat(const fs::path& in) {
    const fs::path pf = findProjectFile(resolveDir(in));
    if (pf.empty()) return 4;
    try {
        const int64_t f = Json::parseFile(pf.string()).getInt("format", 1);
        return f < 4 ? 4 : int(f);
    } catch (const std::exception&) {
        return 4;
    }
}

bool renameTopLevelKey(std::string& text, const std::string& from, const std::string& to, std::string* err) {
    int depth = 0;
    size_t fromAt = std::string::npos;
    bool hasTo = false;
    for (size_t i = skipBlank(text, 0); i < text.size(); i = skipBlank(text, i)) {
        const char c = text[i];
        if (c == '"') {
            const size_t end = stringEnd(text, i);
            if (depth == 1) {
                const size_t after = skipBlank(text, end);
                if (after < text.size() && text[after] == ':') {
                    const std::string key = text.substr(i + 1, end - i - 2);
                    if (key == from && fromAt == std::string::npos) fromAt = i;
                    if (key == to) hasTo = true;
                }
            }
            i = end;
            continue;
        }
        if (c == '{' || c == '[') {
            if (depth == 0 && c != '{') return false;   // not an object document
            ++depth;
        } else if (c == '}' || c == ']') {
            --depth;
        }
        ++i;
    }
    if (fromAt == std::string::npos) return false;
    if (hasTo) {
        if (err) *err = "\"" + from + "\" and \"" + to + "\" are both present: keep one of them";
        return false;
    }
    text.replace(fromAt, from.size() + 2, "\"" + to + "\"");
    return true;
}

int replaceIdentifier(std::string& text, const std::string& from, const std::string& to) {
    auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    int n = 0;
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at)) {
        const bool left = at == 0 || !ident(text[at - 1]);
        const size_t end = at + from.size();
        const bool right = end >= text.size() || !ident(text[end]);
        if (left && right) {
            text.replace(at, from.size(), to);
            at += to.size();
            ++n;
        } else {
            at = end;
        }
    }
    return n;
}

Json MigrationReport::toJson() const {
    Json r = Json::object();
    r.set("fromFormat", Json::number(int64_t(fromFormat)));
    r.set("toFormat", Json::number(int64_t(toFormat)));
    r.set("apiVersion", Json::string(kApiVersionString));
    r.set("dryRun", Json::fromBool(dryRun));
    r.set("applied", Json::fromBool(applied));
    Json ch = Json::array();
    for (const auto& c : changes) {
        Json j = Json::object();
        j.set("step", Json::string(c.step));
        j.set("file", Json::string(c.file));
        j.set("what", Json::string(c.what));
        ch.push(std::move(j));
    }
    r.set("changes", std::move(ch));
    Json no = Json::array();
    for (const auto& s : notices) no.push(Json::string(s));
    r.set("notices", std::move(no));
    Json er = Json::array();
    for (const auto& s : errors) er.push(Json::string(s));
    r.set("errors", std::move(er));
    return r;
}

std::string MigrationReport::text() const {
    std::ostringstream o;
    o << "Project format " << fromFormat << " -> " << toFormat << " (API " << kApiVersionString << ")"
      << (dryRun ? ", dry run: nothing written" : applied ? ", applied" : ", not applied") << "\n";
    if (changes.empty()) o << "  no automatic changes\n";
    for (const auto& c : changes) o << "  [" << c.step << "] " << c.file << ": " << c.what << "\n";
    for (const auto& n : notices) o << "  note: " << n << "\n";
    for (const auto& e : errors) o << "  ERROR: " << e << "\n";
    return o.str();
}

MigrationReport migrateProject(const fs::path& in, bool dryRun, const std::string& engineVersion) {
    MigrationReport rep;
    rep.dryRun = dryRun;
    rep.toFormat = currentProjectFormat();
    const fs::path root = resolveDir(in);
    std::error_code ec;
    if (!fs::is_directory(root, ec) || !fs::is_regular_file(root / "game.json", ec)) {
        rep.errors.push_back("not a project folder (no game.json): " + root.filename().string());
        return rep;
    }
    rep.fromFormat = projectFormat(root);
    if (rep.fromFormat > rep.toFormat) {
        rep.errors.push_back("project format " + std::to_string(rep.fromFormat) + " is newer than this engine (" +
                             std::to_string(rep.toFormat) + ")");
        return rep;
    }

    // New text of every file a step edits; written once, at the end, when no step failed.
    std::map<fs::path, std::string> edits;
    auto current = [&](const fs::path& p) -> std::string* {
        auto it = edits.find(p);
        if (it != edits.end()) return &it->second;
        std::string t;
        if (!readText(p, t)) return nullptr;
        return &edits.emplace(p, std::move(t)).first->second;
    };
    std::map<fs::path, std::string> originals;
    bool topDownSeen = false;
    // E4.2 (docs/native-modules.md "Gameplay data"): native hooks and Lua twin hook functions are retired; they need
    // a hand port to components, so the migration only names the files.
    std::vector<std::string> retiredHookFiles;
    static const char* const kRetiredNative[] = {"kHookSpeed", "kHookSend", "kHookDamage", "kHookDeath", "kHookAssault",
                                                 "kHookDefeat", "kNativeHookGarrison", "kNativeHookUpgrade"};
    static const char* const kRetiredLua[] = {"unit_speed", "allow_send", "damage", "unit_died", "assault", "allow_defeat",
                                              "garrison_growth", "upgrade_order"};

    for (const fs::path& p : projectFiles(root)) {
        const std::string name = p.filename().string();
        if (hasExt(p, ".cpp") || hasExt(p, ".h") || hasExt(p, ".hpp") || hasExt(p, ".cc") || hasExt(p, ".lua")) {
            std::string text;
            if (!readText(p, text)) continue;
            bool hit = false;
            if (hasExt(p, ".lua")) {
                for (const char* f : kRetiredLua) {
                    std::string probe = text, fn = std::string("function ") + f;
                    for (size_t at = probe.find(fn); at != std::string::npos && !hit; at = probe.find(fn, at + 1)) {
                        const size_t end = at + fn.size();
                        hit = end < probe.size() && (probe[end] == '(' || probe[end] == ' ');
                    }
                    if (hit) break;
                }
            } else {
                for (const char* h : kRetiredNative) {
                    std::string probe = text;
                    if (replaceIdentifier(probe, h, h)) { hit = true; break; }
                }
            }
            if (hit) retiredHookFiles.push_back(rel(root, p));
            continue;
        }
        if (hasExt(p, ".json")) {
            std::string text;
            if (!readText(p, text) || text.find("\"royale\"") == std::string::npos) {
                if (!topDownSeen && text.find("\"topDown\"") != std::string::npos) topDownSeen = true;
                continue;
            }
            if (!topDownSeen && text.find("\"topDown\"") != std::string::npos) topDownSeen = true;
            std::string* t = current(p);
            if (!t) continue;
            originals.emplace(p, *t);
            std::string err;
            if (renameTopLevelKey(*t, "royale", "lastStanding", &err))
                rep.changes.push_back({"map-royale", rel(root, p), "key \"royale\" -> \"lastStanding\" (actor last-standing mode)"});
            else if (!err.empty())
                rep.errors.push_back(rel(root, p) + ": " + err);
        } else if (name == "CMakeLists.txt" || hasExt(p, ".cmake")) {
            std::string text;
            if (!readText(p, text) || text.find("aiverse_fps") == std::string::npos) continue;
            std::string* t = current(p);
            if (!t) continue;
            originals.emplace(p, *t);
            if (const int n = replaceIdentifier(*t, "aiverse_fps", "aiverse_actor"))
                rep.changes.push_back({"native-target", rel(root, p),
                                       "CMake target aiverse_fps -> aiverse_actor (" + std::to_string(n) + "x)"});
        }
    }

    // Project file last: format and engine version, or a new <name>.aiverse when the project has none.
    const fs::path pf = findProjectFile(root);
    if (rep.fromFormat < rep.toFormat || pf.empty()) {
        Json doc = Json::object();
        fs::path target = pf;
        if (!pf.empty()) {
            try { doc = Json::parseFile(pf.string()); } catch (const std::exception& e) {
                rep.errors.push_back(rel(root, pf) + ": " + e.what());
            }
        } else {
            std::string title = "Game";
            try { title = Json::parseFile((root / "game.json").string()).getStr("name", title); } catch (const std::exception&) {}
            std::string safe;
            for (char c : title) safe += (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                                          c == '>' || c == '|') ? '_' : c;
            target = root / (safe + ".aiverse");
            doc.set("name", Json::string(title));
            doc.set("manifest", Json::string("game.json"));
        }
        doc.set("format", Json::number(int64_t(rep.toFormat)));
        doc.set("engine", Json::string(engineVersion));
        edits[target] = doc.dump(2) + "\n";
        rep.changes.push_back({"project-file", rel(root, target),
                               pf.empty() ? "new project file, format " + std::to_string(rep.toFormat)
                                          : "format " + std::to_string(rep.fromFormat) + " -> " + std::to_string(rep.toFormat) +
                                                ", engine " + engineVersion});
    }

    if (rep.fromFormat < 5) {
        rep.notices.push_back("saves and replays made by 4.x do not load in 5.0 (no converter): finish or drop them before "
                              "switching; new saves are made by 5.0");
        if (topDownSeen)
            rep.notices.push_back("rules \"topDown\" keeps its name in this build; a later 5.0 step renames it and "
                                  "`aiversebuild --migrate` will then rename it in the project too");
    }

    if (!retiredHookFiles.empty()) {
        std::string list;
        for (const auto& f : retiredHookFiles) list += (list.empty() ? "" : ", ") + f;
        rep.notices.push_back("retired gameplay hooks (native kHook* / Lua twin hook functions) in " + list +
                              ": write the components SpeedModifier, SendGate, DamageTaken, DefeatGuard, GarrisonGrowthMod, "
                              "UpgradeModifier and read kEvDied / kEvRemoved / kEvAssault instead (docs/native-modules.md, "
                              "\"Gameplay data\"); this is a hand port");
    }

    if (!rep.errors.empty() || dryRun) return rep;
    for (const auto& [p, text] : edits) {
        auto o = originals.find(p);
        if (o != originals.end() && o->second == text) continue;   // step found nothing to change
        if (!writeText(p, text)) {
            rep.errors.push_back("cannot write " + rel(root, p));
            return rep;
        }
    }
    rep.applied = true;
    return rep;
}

} // namespace aiverse::migrate
