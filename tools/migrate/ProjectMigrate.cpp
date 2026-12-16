#include "engine/data/ProjectKeys.h"
#include "ProjectMigrate.h"

#include "engine/core/ApiVersion.h"
#include "engine/data/Json.h"
#include "engine/data/JsonCompose.h"
#include "engine/platform/EnhancedInputConfig.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string_view>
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

std::vector<fs::path> projectFiles(const fs::path& root, MigrationReport& rep) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const auto status = it->symlink_status(ec);
        if (ec) break;
        const auto& path = it->path();
        if (fs::is_directory(status)) {
            if (skippedDir(path)) it.disable_recursion_pending();
        } else if (fs::is_regular_file(status)) {
            out.push_back(path);
        } else if (fs::is_symlink(status) && (hasExt(path, ".json") || hasExt(path, ".cmake") ||
                   path.filename() == "CMakeLists.txt" || hasExt(path, ".aiverse") || hasExt(path, ".rtsproj"))) {
            rep.errors.push_back("Use a regular file instead of a link: " + path.lexically_relative(root).generic_string());
        }
    }
    if (ec) rep.errors.push_back("Cannot inspect all project files. Check folder permissions.");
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
                    if (key == from && fromAt != std::string::npos) {
                        if (err) *err = "duplicate legacy key " + from;
                        return false;
                    }
                    if (key == from) fromAt = i;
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

namespace {
struct LinkName { const char* oldName; const char* current; };
constexpr LinkName links[] = {
    {"aiverse_fps", "aiverse_actor"},
    {"AIVERSE::fps", "AIVERSE::actor"},
    {"aiverse_fps_bots", "aiverse_combatant_bots"},
    {"AIVERSE::fps_bots", "AIVERSE::combatant_bots"},
    {"AIVERSE::lib_battle_royale", "AIVERSE::lib_last_standing"},
    {"battle-royale", "last-standing"}
};

// CMake bracket comments and bracket literals can contain quotes, parentheses
// and several lines. Never treat their examples or prose as build commands.
size_t bracketEnd(const std::string& text, size_t at) {
    if (at >= text.size() || text[at] != '[') return at;
    size_t i = at + 1;
    while (i < text.size() && text[i] == '=') ++i;
    if (i == text.size() || text[i] != '[') return at;
    const auto end = text.find("]" + std::string(i-at-1, '=') + "]", i+1);
    return end == std::string::npos ? text.size() : end + i - at + 1;
}

void migrateLinks(std::string& text, const std::string& file, MigrationReport& rep) {
    int count[std::size(links)]{};
    std::string command;
    size_t depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < text.size();) {
        const char ch = text[i];
        if (ch == '\\') { i += 2; continue; }
        if (ch == '"') { quoted = !quoted; ++i; continue; }
        if (!quoted && ch == '#') {
            const size_t end = bracketEnd(text, i+1);
            i = end == i+1 ? text.find('\n', i) : end;
            continue;
        }
        if (!quoted && ch == '[') {
            const size_t end = bracketEnd(text, i);
            if (end != i) { i = end; continue; }
        }
        if (!quoted && ch == '(') { ++depth; ++i; continue; }
        if (!quoted && ch == ')') { if (depth && !--depth) command.clear(); ++i; continue; }
        if (!depth) {
            if (!(std::isalpha(static_cast<unsigned char>(ch)) || ch == '_')) { ++i; continue; }
            const auto begin = i++;
            while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_')) ++i;
            command = text.substr(begin, i-begin);
            std::transform(command.begin(), command.end(), command.begin(), [](unsigned char c){ return char(std::tolower(c)); });
            continue;
        }
        if (command != "target_link_libraries" && command != "aiverse_native_module" &&
            command != "aiverse_native_use_libraries" && command != "link_libraries" &&
            command != "set" && command != "list" && command != "if" && command != "elseif") {
            ++i;
            continue;
        }
        auto delimiter = [](char c) {
            return std::isspace(static_cast<unsigned char>(c)) || c == '(' || c == ')' || c == '"' ||
                   c == ';' || c == ',' || c == '>';
        };
        // Include generator-expression payloads, but never suffixes of other namespaces.
        if (i && !delimiter(text[i-1]) && !(text[i-1] == ':' && i > 1 && text[i-2] != ':')) { ++i; continue; }
        bool replaced = false;
        for (size_t k = 0; k < std::size(links); ++k) {
            const auto [oldName, current] = links[k];
            if (std::string_view(oldName) == "battle-royale" && command != "aiverse_native_use_libraries") continue;
            const size_t n = std::char_traits<char>::length(oldName);
            if (text.compare(i, n, oldName) || (i+n < text.size() && !delimiter(text[i+n]))) continue;
            text.replace(i, n, current);
            i += std::char_traits<char>::length(current);
            ++count[k];
            replaced = true;
            break;
        }
        if (!replaced) ++i;
    }
    for (size_t k = 0; k < std::size(links); ++k)
        if (count[k]) rep.changes.push_back({"native-target", file,
            std::string("CMake: ") + links[k].oldName + " -> " + links[k].current + " (" + std::to_string(count[k]) + "x)"});
}

// Find a direct member without rewriting unrelated object levels, strings or comments.
size_t memberValue(const std::string& text, const std::string& name) {
    int depth = 0;
    for (size_t i = skipBlank(text, 0); i < text.size(); i = skipBlank(text, i)) {
        const char c = text[i];
        if (c == '"') {
            const size_t end = stringEnd(text, i);
            if (depth == 1 && text.compare(i, end-i, "\"" + name + "\"") == 0) {
                const size_t colon = skipBlank(text, end);
                if (colon < text.size() && text[colon] == ':') return skipBlank(text, colon+1);
            }
            i = end;
            continue;
        }
        if (c == '[' || c == '{') ++depth;
        if (c == ']' || c == '}') --depth;
        ++i;
    }
    return std::string::npos;
}

size_t objectEnd(const std::string& text, size_t at) {
    if (at >= text.size() || text[at] != '{') return std::string::npos;
    size_t end = at;
    int depth = 0;
    do {
        if (text[end] == '"') end = stringEnd(text, end);
        else {
            if (text[end] == '{') ++depth;
            if (text[end] == '}') --depth;
            ++end;
        }
        if (!depth) break;
        end = skipBlank(text, end);
    } while (end < text.size());
    return depth ? std::string::npos : end;
}

// Share InputFlow's version checks, canonical names and conflict detection.
// Only splice the affected string literals to preserve comments and controls.
void migrateInput(std::string& text, const std::string& file, MigrationReport& rep) {
    namespace input = platform::enhanced_config;
    Json doc;
    try { doc = Json::parse(text); }
    catch (const std::exception&) {
        rep.errors.push_back(file + ": cannot parse input data");
        return;
    }
    const bool asset = doc.has("contexts") && doc.has("actions");
    if (doc.getInt("version") != 1 || (!asset && !doc.has("rebindings"))) return;
    const std::string array = asset ? "contexts" : "rebindings";
    const std::string key = asset ? "name" : "context";
    const auto& entries = doc[array].items();
    if (std::none_of(entries.begin(), entries.end(), [&](const Json& item) {
            const auto name = item.getStr(key);
            return name != input::canonicalContextName(name);
        })) return;

    std::string error;
    input::Asset actions;
    input::Profile profile;
    if (!(asset ? input::readAsset(doc, actions, &error) : input::readProfile(doc, profile, &error))) {
        rep.errors.push_back(file + ": " + error);
        return;
    }
    auto unique = [](const Json& obj, const std::string& field) {
        return std::count_if(obj.members().begin(), obj.members().end(),
            [&](const auto& member) { return member.first == field; }) == 1;
    };
    auto ambiguous = [&]() { rep.errors.push_back(file + ": ambiguous input field in " + array); };
    size_t at = memberValue(text, array);
    if (!unique(doc, array) || at >= text.size() || text[at] != '[') return ambiguous();
    size_t cursor = 0, count = 0;
    std::string updated;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (at >= text.size() || text[at] != (i ? ',' : '[')) return ambiguous();
        at = skipBlank(text, at+1);
        const auto end = objectEnd(text, at);
        if (end == std::string::npos || !unique(entries[i], key)) return ambiguous();
        const auto& canonical = asset ? actions.contexts[i].context.name : profile.rebindings[i].context;
        if (canonical != entries[i].getStr(key)) {
            const auto offset = memberValue(text.substr(at, end-at), key);
            if (offset >= end-at || text[at+offset] != '"') return ambiguous();
            updated.append(text, cursor, at+offset-cursor);
            updated += Json::string(canonical).dump();
            cursor = stringEnd(text, at+offset);
            ++count;
        }
        at = skipBlank(text, end);
    }
    updated.append(text, cursor);
    text.swap(updated);
    rep.changes.push_back({"input-context", file, "InputFlow " + array + ": update " +
                           std::to_string(count) + " legacy context name(s)"});
}

// A map can patch the control block under "rules". Only edit direct
// members so descriptions, arbitrary subobjects and comments survive.
void migrateControl(std::string& text, const std::string& file, bool map, MigrationReport& rep) {
    auto upgrade = [&](std::string& obj, const std::string& prefix) {
        std::string error;
        if (renameTopLevelKey(obj, project_keys::oldControl, project_keys::directControl, &error))
            rep.changes.push_back({"direct-control", file, prefix + "topDown -> " + prefix + "directControl"});
        else if (!error.empty()) rep.errors.push_back(file + ": " + prefix + error);
    };
    if (!map) { upgrade(text, ""); return; }
    const auto at = memberValue(text, "rules");
    if (at >= text.size() || text[at] != '{') return;
    const auto end = objectEnd(text, at);
    if (end == std::string::npos) { rep.errors.push_back(file + ": unterminated rules block"); return; }
    auto patch = text.substr(at, end-at);
    upgrade(patch, "rules.");
    text.replace(at, end-at, patch);
}

void migrateActor(std::string& text, const std::string& file, MigrationReport& rep) {
    const auto at = memberValue(text, "actor");
    if (at >= text.size() || text[at] != '{') return;
    const auto end = objectEnd(text, at);
    if (end == std::string::npos) { rep.errors.push_back(file + ": unterminated actor block"); return; }
    std::string actor = text.substr(at, end-at);
    const bool old = memberValue(actor, "royale") != std::string::npos;
    const bool current = memberValue(actor, "lastStanding") != std::string::npos;
    if ((old || current) && memberValue(text, "lastStanding") != std::string::npos) {
        rep.errors.push_back(file + ": keep lastStanding at the top level or inside actor, not both");
        return;
    }
    std::string error;
    if (renameTopLevelKey(actor, "royale", "lastStanding", &error))
        rep.changes.push_back({"actor-royale", file, "actor.royale -> actor.lastStanding"});
    else if (!error.empty()) rep.errors.push_back(file + ": actor: " + error);
    const auto mode = memberValue(actor, "mode");
    constexpr std::string_view legacy = "\"battleRoyale\"";
    if (mode != std::string::npos && actor.compare(mode, legacy.size(), legacy) == 0) {
        actor.replace(mode, legacy.size(), "\"lastStanding\"");
        rep.changes.push_back({"actor-mode", file, "actor.mode: battleRoyale -> lastStanding"});
    }
    text.replace(at, end-at, actor);
}
} // namespace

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

static MigrationReport runMigration(const fs::path& in, bool dryRun, const std::string& engineVersion,
                                    std::vector<MigrationEdit>* review) {
    MigrationReport rep;
    rep.dryRun = dryRun;
    rep.toFormat = currentProjectFormat();
    const fs::path root = resolveDir(in);
    std::error_code ec;
    if (!fs::is_directory(root, ec) || !fs::is_regular_file(root / "game.json", ec)) {
        rep.errors.push_back("not a project folder (no game.json): " + root.filename().string());
        return rep;
    }
    const auto files = projectFiles(root, rep);
    if (!rep.errors.empty()) return rep;
    rep.fromFormat = projectFormat(root);
    if (rep.fromFormat > rep.toFormat) {
        rep.errors.push_back("project format " + std::to_string(rep.fromFormat) + " is newer than this engine (" +
                             std::to_string(rep.toFormat) + ")");
        return rep;
    }

    // New text of every file a step edits; written once, at the end, when no step failed.
    std::map<fs::path, std::string> edits;
    std::map<fs::path, std::string> originals;
    // E4.2 (docs/native-modules.md "Gameplay data"): native hooks and Lua twin hook functions are retired; they need
    // a hand port to components, so the migration only names the files.
    std::vector<std::string> retiredHookFiles;
    static const char* const kRetiredNative[] = {"kHookSpeed", "kHookSend", "kHookDamage", "kHookDeath", "kHookAssault",
                                                 "kHookDefeat", "kNativeHookGarrison", "kNativeHookUpgrade"};
    static const char* const kRetiredLua[] = {"unit_speed", "allow_send", "damage", "unit_died", "assault", "allow_defeat",
                                              "garrison_growth", "upgrade_order"};

    Json game;
    try {
        game = Json::parseFile((root / "game.json").string());
        if (!game.isObject()) throw JsonError("expected an object");
    } catch (const std::exception&) {
        rep.errors.push_back("Cannot parse project manifest game.json");
        return rep;
    }
    std::set<fs::path> maps;
    for (const auto& map : game["maps"].items())
        maps.insert((root / map.str(map.getStr("file"))).lexically_normal());
    const auto rules = (root / game.getStr("rules", "rules.json")).lexically_normal();
    std::set<fs::path> controls{root / "game.json"};
    // Follow the same include graph as the loader. Never follow an unlisted
    // path, even if a project references a symlink or an external file.
    bool checkedRules = false;
    auto inspectRules = [&] {
        checkedRules = true;
        if (!std::binary_search(files.begin(), files.end(), rules)) return;
        auto read = [&](const std::string& name, std::string& out) {
            const auto path = (root / name).lexically_normal();
            if (!std::binary_search(files.begin(), files.end(), path)) return false;
            controls.insert(path);
            return readText(path, out);
        };
        try {
            const auto data = composeJson(rules.lexically_relative(root).generic_string(), read);
            if (data.has(project_keys::oldControl) && data.has(project_keys::directControl))
                rep.errors.push_back(rel(root, rules) + ": composed rules contain both topDown and directControl");
        } catch (const JsonError&) {
            rep.errors.push_back(rel(root, rules) + ": cannot compose rules for review");
        }
    };

    for (const fs::path& p : files) {
        const bool json = hasExt(p, ".json");
        const bool lua = hasExt(p, ".lua");
        const bool source = lua || hasExt(p, ".cpp") || hasExt(p, ".h") || hasExt(p, ".hpp") || hasExt(p, ".cc");
        if (!source && !json && p.filename() != "CMakeLists.txt" && !hasExt(p, ".cmake")) continue;
        std::string text;
        if (!readText(p, text)) {
            rep.errors.push_back("Cannot read " + rel(root, p));
            continue;
        }
        if (source) {
            bool hit = false;
            if (lua) {
                for (const char* f : kRetiredLua) {
                    const std::string fn = std::string("function ") + f;
                    for (size_t at = text.find(fn); at != std::string::npos && !hit; at = text.find(fn, at + 1)) {
                        const size_t end = at + fn.size();
                        hit = end < text.size() && (text[end] == '(' || text[end] == ' ');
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
        if (json && *p.lexically_relative(root).begin() == "input") {
            if (text.find("\"contexts\"") != std::string::npos || text.find("\"rebindings\"") != std::string::npos) {
                std::string next = text;
                migrateInput(next, rel(root, p), rep);
                if (next != text) {
                    originals.emplace(p, std::move(text));
                    edits.emplace(p, std::move(next));
                }
            }
            continue;
        }
        const bool map = maps.count(p) || *p.lexically_relative(root).begin() == "maps";
        const bool candidate = json && text.find("\"topDown\"") != std::string::npos;
        if (candidate && !checkedRules) inspectRules();
        const bool control = candidate && (controls.count(p) || map);
        if (json && !control && text.find("\"royale\"") == std::string::npos &&
            text.find("\"battleRoyale\"") == std::string::npos) continue;
        if (!json && std::none_of(std::begin(links), std::end(links), [&](const LinkName& link){
                return text.find(link.oldName) != std::string::npos;
            })) continue;
        originals.emplace(p, text);
        auto& next = edits.emplace(p, std::move(text)).first->second;
        if (json) {
            std::string err;
            if (renameTopLevelKey(next, "royale", "lastStanding", &err))
                rep.changes.push_back({"map-royale", rel(root, p), "key \"royale\" -> \"lastStanding\" (actor last-standing mode)"});
            else if (!err.empty())
                rep.errors.push_back(rel(root, p) + ": " + err);
            migrateActor(next, rel(root, p), rep);
            if (control) migrateControl(next, rel(root, p), map, rep);
        } else {
            migrateLinks(next, rel(root, p), rep);
        }
    }

    // Project file last: format and engine version, or a new <name>.aiverse when the project has none.
    const fs::path pf = findProjectFile(root);
    if (rep.fromFormat < rep.toFormat || pf.empty()) {
        Json doc = Json::object();
        fs::path target = pf;
        if (!pf.empty()) {
            std::string source;
            if (!readText(pf, source)) {
                rep.errors.push_back("Cannot read " + rel(root, pf));
                return rep;
            }
            try { doc = Json::parse(source); } catch (const std::exception&) {
                rep.errors.push_back("Cannot parse " + rel(root, pf));
                return rep;
            }
            if (!doc.isObject() || (doc.has("format") &&
                (!doc["format"].isNumber() || doc["format"].numberLiteral() != std::to_string(doc.getInt("format")))) ||
                (doc.has("engine") && !doc["engine"].isString())) {
                rep.errors.push_back("Invalid project metadata in " + rel(root, pf));
                return rep;
            }
            originals.emplace(pf, std::move(source));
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
        if (pf.empty()) edits[target] = doc.dump(2) + "\n";
        else {
            // Preserve project comments, line endings and unrelated literals.
            auto& text = edits[target] = originals.at(pf);
            for (const char* key : {"format", "engine"}) {
                const auto at = memberValue(text, key);
                const auto value = doc[key].dump();
                if (at == std::string::npos) {
                    const auto begin = skipBlank(text, 0) + 1;
                    const bool empty = text[skipBlank(text, begin)] == '}';
                    text.insert(begin, Json::string(key).dump() + ": " + value + (empty ? "" : ", "));
                } else {
                    const auto end = text[at] == '"' ? stringEnd(text, at) : text.find_first_not_of("-0123456789", at);
                    text.replace(at, end - at, value);
                }
            }
            try {
                const auto updated = Json::parse(text);
                if (updated.getInt("format") != rep.toFormat || updated.getStr("engine") != engineVersion)
                    throw JsonError("invalid version");
            } catch (const JsonError&) {
                rep.errors.push_back("Cannot update project metadata in " + rel(root, pf));
                return rep;
            }
        }
        rep.changes.push_back({"project-file", rel(root, target),
                               pf.empty() ? "new project file, format " + std::to_string(rep.toFormat)
                                          : "format " + std::to_string(rep.fromFormat) + " -> " + std::to_string(rep.toFormat) +
                                                ", engine " + engineVersion});
    }

    if (rep.fromFormat < 5) {
        rep.notices.push_back("saves and replays made by 4.x do not load in 5.0 (no converter): finish or drop them before "
                              "switching; new saves are made by 5.0");
    }

    if (!retiredHookFiles.empty()) {
        std::string list;
        for (const auto& f : retiredHookFiles) list += (list.empty() ? "" : ", ") + f;
        rep.notices.push_back("retired gameplay hooks (native kHook* / Lua twin hook functions) in " + list +
                              ": write the components SpeedModifier, SendGate, DamageTaken, DefeatGuard, GarrisonGrowthMod, "
                              "UpgradeModifier and read kEvDied / kEvRemoved / kEvAssault instead (docs/native-modules.md, "
                              "\"Gameplay data\"); this is a hand port");
    }

    if (!rep.errors.empty() || (dryRun && !review)) return rep;
    for (auto& [p, text] : edits) {
        auto o = originals.find(p);
        if (o != originals.end() && o->second == text) continue;   // step found nothing to change
        if (review) {
            const bool create = o == originals.end();
            review->push_back({p, create ? std::string{} : std::move(o->second), std::move(text), create});
            continue;
        }
        if (!writeText(p, text)) {
            rep.errors.push_back("cannot write " + rel(root, p));
            return rep;
        }
    }
    rep.applied = !dryRun;
    return rep;
}

MigrationReport migrateProject(const fs::path& in, bool dryRun, const std::string& engineVersion) {
    return runMigration(in, dryRun, engineVersion, nullptr);
}

MigrationPlan reviewProject(const fs::path& dir, const std::string& engineVersion) {
    MigrationPlan plan;
    plan.report = runMigration(dir, true, engineVersion, &plan.edits);
    return plan;
}

} // namespace aiverse::migrate
