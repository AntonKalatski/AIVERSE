#include "Mods.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "engine/core/Graphs.h"
#include "engine/pack/Pack.h"
#include "engine/pack/Sha256.h"

namespace aiverse::mods {

namespace {
namespace fs = std::filesystem;

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
bool endsWith(const std::string& s, const std::string& x) {
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}
std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool validId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (i > 0 && (c == '-' || c == '_' || c == '.'));
        if (!ok) return false;
    }
    return true;
}

bool parseVersion(const std::string& v, int64_t out[3]) {
    out[0] = out[1] = out[2] = 0;
    std::string core = v.substr(0, v.find_first_of("-+"));
    if (core.empty()) return false;
    int part = 0;
    std::string digits;
    for (size_t i = 0; i <= core.size(); ++i) {
        if (i == core.size() || core[i] == '.') {
            if (digits.empty() || digits.size() > 9 || part > 2) return false;
            out[part++] = std::stoll(digits);
            digits.clear();
        } else if (core[i] >= '0' && core[i] <= '9') {
            digits += core[i];
        } else {
            return false;
        }
    }
    return part >= 1;
}

int compareVersions(const int64_t a[3], const int64_t b[3]) {
    for (int i = 0; i < 3; ++i) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

bool validModPath(const std::string& p) {
    if (p.empty() || p.size() > 240 || p.front() == '/' || p.back() == '/') return false;
    for (const char c : p) if (c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return false;
    size_t a = 0;
    while (a <= p.size()) {
        size_t b = p.find('/', a);
        if (b == std::string::npos) b = p.size();
        const std::string seg = p.substr(a, b - a);
        if (seg.empty() || seg == "." || seg == "..") return false;
        a = b + 1;
    }
    return true;
}

std::string hexDigest(const std::string& bytes) {
    const auto d = pack::sha256(bytes.data(), bytes.size());
    return pack::toHex(d.data(), d.size());
}

std::vector<std::string> stringList(const Json& j) {
    std::vector<std::string> out;
    for (const auto& item : j.items()) if (item.isString()) out.push_back(item.str());
    return out;
}

void leafPointers(const Json& patch, const std::string& prefix, std::set<std::string>& out) {
    if (!patch.isObject() || patch.size() == 0) { out.insert(prefix.empty() ? "/" : prefix); return; }
    for (const auto& [k, v] : patch.members()) {
        std::string key;
        for (const char c : k) key += c == '~' ? "~0" : c == '/' ? "~1" : std::string(1, c);
        leafPointers(v, prefix + "/" + key, out);
    }
}

bool overlaps(const std::string& a, const std::string& b) {
    // One pointer is the other or a parent of it.
    auto parent = [](const std::string& p, const std::string& c) { return c.size() > p.size() && c.compare(0, p.size(), p) == 0 && c[p.size()] == '/'; };
    return a == b || a == "/" || b == "/" || parent(a, b) || parent(b, a);
}
} // namespace

uint32_t permissionFromName(const std::string& name) {
    if (name == "assets") return kAssets;
    if (name == "data") return kData;
    if (name == "ui") return kUi;
    if (name == "logic") return kLogic;
    return 0;
}

std::vector<std::string> permissionNames(uint32_t bits) {
    std::vector<std::string> out;
    if (bits & kAssets) out.push_back("assets");
    if (bits & kData) out.push_back("data");
    if (bits & kUi) out.push_back("ui");
    if (bits & kLogic) out.push_back("logic");
    return out;
}

bool reservedContentPath(const std::string& p) {
    const std::string l = lower(p);
    return l == "game.json" || startsWith(l, "native/") || startsWith(l, "mods/") || startsWith(l, "protected-keys/") ||
           endsWith(l, ".rpak") || endsWith(l, ".rpkc");
}

uint32_t permissionForFile(const std::string& modPath) {
    if (!validModPath(modPath)) return 0;
    const std::string l = lower(modPath);
    if (startsWith(l, "files/")) {
        const std::string content = modPath.substr(6);
        if (content.empty() || reservedContentPath(content)) return 0;
        if (startsWith(lower(content), "ui/")) return kUi;
        if (endsWith(l, ".lua")) return 0;   // gameplay Lua outside ui/ is not allowed: logic goes through twins
        if (endsWith(l, ".json")) return kData;
        return kAssets;
    }
    if (startsWith(l, "patches/")) {
        const std::string content = modPath.substr(8);
        if (content.empty() || reservedContentPath(content) || !endsWith(l, ".json")) return 0;
        return startsWith(lower(content), "ui/") ? kUi : kData;
    }
    if (startsWith(l, "logic/")) {
        const std::string name = modPath.substr(6);
        if (name.find('/') != std::string::npos || !endsWith(name, ".twin.lua")) return 0;
        return validId(name.substr(0, name.size() - 9)) ? uint32_t(kLogic) : 0u;
    }
    return 0;
}

bool validRange(const std::string& range) {
    std::istringstream in(range);
    std::string term;
    while (in >> term) {
        size_t n = 0;
        if (startsWith(term, ">=") || startsWith(term, "<=")) n = 2;
        else if (term[0] == '>' || term[0] == '<' || term[0] == '=') n = 1;
        int64_t v[3];
        if (!parseVersion(term.substr(n), v)) return false;
    }
    return true;
}

bool versionInRange(const std::string& version, const std::string& range) {
    int64_t have[3];
    if (!parseVersion(version, have)) return false;
    std::istringstream in(range);
    std::string term;
    while (in >> term) {
        std::string op;
        if (startsWith(term, ">=") || startsWith(term, "<=")) op = term.substr(0, 2);
        else if (term[0] == '>' || term[0] == '<' || term[0] == '=') op = term.substr(0, 1);
        int64_t want[3];
        if (!parseVersion(term.substr(op.size()), want)) return false;
        const int c = compareVersions(have, want);
        if (op == ">=" ? c < 0 : op == ">" ? c <= 0 : op == "<=" ? c > 0 : op == "<" ? c >= 0 : c != 0) return false;
    }
    return true;
}

bool parseManifest(const std::string& text, Manifest& m, std::string* why) {
    auto fail = [&](const std::string& r) { if (why) *why = r; return false; };
    Json j;
    try { j = Json::parse(text); } catch (const std::exception& e) { return fail(std::string("mod.json: ") + e.what()); }
    if (!j.isObject()) return fail("mod.json must be an object");
    if (j.getStr("abi") != kModAbi) return fail(std::string("mod.json: abi must be \"") + kModAbi + "\"");
    m = Manifest{};
    m.id = j.getStr("id");
    if (!validId(m.id)) return fail("mod.json: id must be 1-64 characters a-z 0-9 - _ . starting with a letter or digit");
    m.version = j.getStr("version");
    int64_t v[3];
    if (!parseVersion(m.version, v)) return fail("mod.json: version must be a semantic version (1.0.0)");
    m.title = j.getStr("title", m.id);
    m.author = j.getStr("author");
    m.description = j.getStr("description");
    const Json& game = j["game"];
    if (game.isString()) m.game = game.str();
    else if (game.isObject()) { m.game = game.getStr("id"); m.gameRange = game.getStr("version"); }
    if (m.game.empty()) return fail("mod.json: game (the game id, or {\"id\", \"version\"}) is required");
    if (!validRange(m.gameRange)) return fail("mod.json: game.version is not a valid range");
    if (j.has("requires")) {
        if (!j["requires"].isObject()) return fail("mod.json: requires must be an object {id: range}");
        for (const auto& [id, range] : j["requires"].members()) {
            if (!validId(id) || !range.isString() || !validRange(range.str())) return fail("mod.json: requires." + id + " is invalid");
            m.requirements.emplace_back(id, range.str());
        }
    }
    for (const char* key : {"conflicts", "loadAfter", "loadBefore"}) {
        if (j.has(key) && !j[key].isArray()) return fail(std::string("mod.json: ") + key + " must be an array of mod ids");
        auto list = stringList(j[key]);
        for (const auto& id : list) if (!validId(id)) return fail(std::string("mod.json: ") + key + " has an invalid id");
        (std::string(key) == "conflicts" ? m.conflicts : std::string(key) == "loadAfter" ? m.loadAfter : m.loadBefore) = list;
    }
    for (const auto& name : stringList(j["permissions"])) {
        const uint32_t bit = permissionFromName(name);
        if (!bit) return fail("mod.json: unknown permission '" + name + "' (assets, data, ui, logic)");
        m.permissions |= bit;
    }
    if (!j["files"].isObject()) return fail("mod.json: files must list every file with its SHA-256");
    if (j["files"].size() > 20000) return fail("mod.json: more than 20000 files");
    for (const auto& [path, digest] : j["files"].members()) {
        if (!validModPath(path)) return fail("mod.json: invalid file path '" + path + "'");
        const std::string d = lower(digest.str());
        if (d.size() != 64 || d.find_first_not_of("0123456789abcdef") != std::string::npos)
            return fail("mod.json: files['" + path + "'] must be a SHA-256 hex digest");
        const bool mounted = startsWith(path, "files/") || startsWith(path, "patches/") || startsWith(path, "logic/");
        if (mounted) {
            const uint32_t need = permissionForFile(path);
            if (!need) return fail("mod.json: a mod may not ship '" + path + "' (game.json, native/, mods/, packs and gameplay Lua "
                                   "outside ui/ are never moddable; logic goes in logic/<module>.twin.lua)");
            if (!(m.permissions & need))
                return fail("mod.json: '" + path + "' needs the permission '" + permissionNames(need)[0] + "'");
        } else if (path.find('/') != std::string::npos || path == "mod.json" || path == "mod.sig") {
            return fail("mod.json: '" + path + "' is outside files/, patches/ and logic/");
        }
        m.files[path] = d;
    }
    for (const auto& [path, _] : m.files)
        if (startsWith(path, "logic/")) {
            const std::string name = path.substr(6);
            m.logic[name.substr(0, name.size() - 9)] = path;
        }
    return true;
}

bool validPolicyBlock(const Json& b, std::string* why) {
    auto fail = [&](const std::string& r) { if (why) *why = r; return false; };
    if (b.isNull()) return true;
    if (!b.isObject()) return fail("mods must be an object");
    for (const auto& [k, _] : b.members()) {
        static const std::set<std::string> known = {"enabled", "allow", "sandbox", "allowUnsigned", "authors", "trust", "maxMods", "maxMegabytes"};
        if (!known.count(k)) return fail("mods." + k + " is not a known setting");
    }
    for (const char* key : {"allow", "sandbox"}) {
        if (!b.has(key)) continue;
        if (!b[key].isArray()) return fail(std::string("mods.") + key + " must be an array of permissions");
        for (const auto& p : b[key].items())
            if (!permissionFromName(p.str())) return fail(std::string("mods.") + key + ": unknown permission '" + p.str() + "'");
    }
    if (b.has("authors")) {
        if (!b["authors"].isArray()) return fail("mods.authors must be an array");
        for (const auto& a : b["authors"].items()) {
            if (!a.isObject() || !a["keys"].isArray()) return fail("mods.authors[] needs keys (base64 Ed25519 public keys)");
            for (const auto& k : a["keys"].items())
                if (!publicKeyFromBase64(k.str())) return fail("mods.authors: '" + k.str() + "' is not a base64 Ed25519 public key");
        }
    }
    if (b.has("trust") && (!b["trust"].isString() || !validModPath(b["trust"].str()))) return fail("mods.trust must be a content path");
    if (b.has("maxMods") && (b.getInt("maxMods") < 1 || b.getInt("maxMods") > 1024)) return fail("mods.maxMods must be 1-1024");
    if (b.has("maxMegabytes") && (b.getInt("maxMegabytes") < 1 || b.getInt("maxMegabytes") > 16384)) return fail("mods.maxMegabytes must be 1-16384");
    return true;
}

Policy policyFromGame(const Json& game, const std::string& trustFile, std::string* warning) {
    Policy p;
    p.gameId = game.getStr("id");
    p.gameVersion = game.getStr("version", "0.0.0");
    const Json& b = game["mods"];
    std::string why;
    if (!validPolicyBlock(b, &why)) {
        if (warning) *warning = why + " (mods are off)";
        return p;
    }
    if (!b.isObject()) return p;
    p.enabled = b.getBool("enabled", false);
    auto bits = [](const Json& list, uint32_t def) {
        if (!list.isArray()) return def;
        uint32_t r = 0;
        for (const auto& item : list.items()) r |= permissionFromName(item.str());
        return r;
    };
    p.allow = bits(b["allow"], kAllPermissions);
    p.sandbox = bits(b["sandbox"], kAssets | kData) & p.allow;
    p.unsigned_ = b.getBool("allowUnsigned", true);
    p.maxMods = size_t(b.getInt("maxMods", 64));
    p.maxBytes = uint64_t(b.getInt("maxMegabytes", 512)) << 20;
    auto addAuthors = [&](const Json& list) {
        for (const auto& a : list.items()) {
            Author author;
            author.name = a.getStr("name", a.getStr("github"));
            for (const auto& k : a["keys"].items())
                if (auto key = publicKeyFromBase64(k.str())) author.keys.push_back(*key);
            if (!author.keys.empty()) p.authors.push_back(std::move(author));
        }
    };
    addAuthors(b["authors"]);
    if (!trustFile.empty()) {
        try {
            const Json t = Json::parse(trustFile);
            addAuthors(t["authors"]);
        } catch (const std::exception& e) {
            if (warning) *warning = std::string("mods.trust: ") + e.what();
        }
    }
    return p;
}

std::string signedMessage(const std::string& game, const std::string& id, const std::string& version, const std::string& sha) {
    return "aiverse-mod-1\n" + game + "\n" + id + "\n" + version + "\n" + sha;
}

UserOrder parseUserOrder(const std::string& text) {
    UserOrder o;
    try {
        const Json j = Json::parse(text);
        for (const auto& id : stringList(j["order"])) if (validId(id)) o.order.push_back(id);
        for (const auto& id : stringList(j["disabled"])) if (validId(id)) o.disabled.push_back(id);
    } catch (const std::exception&) {}
    return o;
}

std::string dumpUserOrder(const UserOrder& o) {
    Json j = Json::object();
    j.set("schema", Json::number(int64_t(1)));
    Json order = Json::array(), disabled = Json::array();
    for (const auto& id : o.order) order.push(Json::string(id));
    for (const auto& id : o.disabled) disabled.push(Json::string(id));
    j.set("order", order);
    j.set("disabled", disabled);
    return j.dump(2) + "\n";
}

FileReader diskReader() {
    return [](const std::string& path, std::string& out) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.seekg(0, std::ios::end);
        const auto size = f.tellg();
        if (size < 0 || uint64_t(size) > (64ull << 20)) return false;
        f.seekg(0);
        out.assign(size_t(size), '\0');
        return bool(f.read(out.data(), size)) || size == 0;
    };
}

Json mergePatch(Json target, const Json& patch) {
    if (!patch.isObject()) return patch;
    if (!target.isObject()) target = Json::object();
    for (const auto& [k, v] : patch.members()) {
        if (v.isNull()) { target.erase(k); continue; }
        Json* existing = target.find(k);
        target.set(k, mergePatch(existing ? *existing : Json(), v));
    }
    return target;
}

bool injectLogic(const std::map<std::string, std::string>& logic, std::string& text) {
    if (logic.empty() || text.find("nativeModules") == std::string::npos) return false;
    Json j;
    try { j = Json::parse(text); } catch (const std::exception&) { return false; }
    Json* list = j.isObject() ? j.find("nativeModules") : nullptr;
    if (!list || !list->isArray()) return false;
    bool changed = false;
    for (auto& item : list->itemsMut()) {
        if (!item.isObject()) continue;
        const auto it = logic.find(item.getStr("id"));
        if (it == logic.end()) continue;
        item.set("modTwin", Json::string(it->second));
        changed = true;
    }
    if (changed) text = j.dump(-1);
    return changed;
}

bool ModSet::empty() const { return activeCount() == 0; }
size_t ModSet::activeCount() const {
    size_t n = 0;
    for (const auto& m : mods) n += m.active ? 1 : 0;
    return n;
}

bool ModSet::touches(const std::string& rel) const {
    return overlay_.count(pack::normalizePath(rel)) != 0 || (!logic_.empty() && endsWith(lower(rel), ".json"));
}

bool ModSet::read(const std::string& relIn, const FileReader& base, std::string& out) const {
    const std::string rel = pack::normalizePath(relIn);
    if (reservedContentPath(rel)) return false;
    const auto it = overlay_.find(rel);
    const bool json = endsWith(lower(rel), ".json");
    if (it == overlay_.end()) {
        if (logic_.empty() || !json) return false;
        if (!base(rel, out)) return false;
        injectLogic(logic_, out);
        return true;
    }
    const auto& layers = it->second;
    size_t start = 0;
    bool have = false;   // a replacement: the layers before the last one do not matter
    for (size_t i = layers.size(); i-- > 0;)
        if (!layers[i].patch) { start = i; have = true; break; }
    std::string text;
    if (have) {
        if (!reader_(layers[start].file, text)) return false;
        ++start;
    } else {
        start = 0;
        if (!base(rel, text)) text.clear();
    }
    bool patched = false;
    if (start < layers.size()) {
        Json doc;
        try { doc = text.empty() ? Json::object() : Json::parse(text); } catch (const std::exception&) { doc = Json::object(); }
        for (size_t i = start; i < layers.size(); ++i) {
            std::string p;
            if (!reader_(layers[i].file, p)) continue;
            try { doc = mergePatch(std::move(doc), Json::parse(p)); patched = true; } catch (const std::exception&) {}
        }
        if (patched) text = doc.dump(-1);
    }
    if (json) injectLogic(logic_, text);
    out = std::move(text);
    return true;
}

Json ModSet::report() const {
    Json r = Json::object();
    r.set("setHash", Json::string(setHash));
    r.set("active", Json::number(int64_t(activeCount())));
    Json list = Json::array();
    for (const auto& m : mods) {
        Json e = Json::object();
        e.set("id", Json::string(m.manifest.id));
        e.set("version", Json::string(m.manifest.version));
        e.set("title", Json::string(m.manifest.title));
        if (!m.manifest.author.empty()) e.set("author", Json::string(m.manifest.author));
        e.set("folder", Json::string(fs::path(m.dir).filename().string()));
        e.set("trust", Json::string(m.trust == Trust::Trusted ? "trusted" : "sandboxed"));
        if (!m.signedBy.empty()) e.set("signedBy", Json::string(m.signedBy));
        Json req = Json::array(), granted = Json::array();
        for (const auto& n : permissionNames(m.manifest.permissions)) req.push(Json::string(n));
        for (const auto& n : permissionNames(m.granted)) granted.push(Json::string(n));
        e.set("permissions", req);
        e.set("granted", granted);
        e.set("enabled", Json::fromBool(m.enabled));
        e.set("active", Json::fromBool(m.active));
        if (!m.error.empty()) e.set("error", Json::string(m.error));
        if (!m.warnings.empty()) {
            Json w = Json::array();
            for (const auto& s : m.warnings) w.push(Json::string(s));
            e.set("warnings", w);
        }
        Json logic = Json::array();
        for (const auto& [mod, _] : m.manifest.logic) logic.push(Json::string(mod));
        if (logic.size()) e.set("logic", logic);
        e.set("files", Json::number(int64_t(m.manifest.files.size())));
        list.push(std::move(e));
    }
    r.set("mods", list);
    Json conflicts = Json::array();
    for (const auto& c : this->conflicts) {
        Json e = Json::object();
        e.set("kind", Json::string(c.kind));
        e.set("target", Json::string(c.target));
        e.set("winner", Json::string(c.winner));
        e.set("loser", Json::string(c.loser));
        conflicts.push(std::move(e));
    }
    r.set("conflicts", conflicts);
    Json errors = Json::array();
    for (const auto& e : this->errors) errors.push(Json::string(e));
    r.set("errors", errors);
    return r;
}

ModSet resolve(const Policy& policy, const std::vector<std::string>& folders, const UserOrder& order, const FileReader& read) {
    ModSet set;
    set.reader_ = read;
    // 1. Discover mod folders (sorted by name for a stable result on every platform).
    std::vector<std::string> dirs;
    for (const auto& folder : folders) {
        std::error_code ec;
        if (folder.empty() || !fs::is_directory(folder, ec)) continue;
        std::vector<std::string> here;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec)) here.push_back(it->path().generic_string());
        std::sort(here.begin(), here.end());
        dirs.insert(dirs.end(), here.begin(), here.end());
    }
    if (dirs.size() > 4096) { set.errors.push_back("more than 4096 mod folders; only the first 4096 are read"); dirs.resize(4096); }
    std::set<std::string> ids;
    std::set<std::string> disabled(order.disabled.begin(), order.disabled.end());
    for (const auto& dir : dirs) {
        ModState s;
        s.dir = dir;
        std::string text;
        if (!read(dir + "/mod.json", text)) continue;   // not a mod folder
        std::string why;
        if (!parseManifest(text, s.manifest, &why)) {
            s.manifest.id = fs::path(dir).filename().string();
            s.error = why;
            set.mods.push_back(std::move(s));
            continue;
        }
        s.manifestSha256 = hexDigest(text);
        s.enabled = !disabled.count(s.manifest.id);
        auto& m = s.manifest;
        if (!ids.insert(m.id).second) s.error = "another mod folder already has the id '" + m.id + "'";
        else if (!policy.gameId.empty() && m.game != policy.gameId) s.error = "made for the game '" + m.game + "', not '" + policy.gameId + "'";
        else if (!m.gameRange.empty() && !versionInRange(policy.gameVersion, m.gameRange))
            s.error = "needs game version " + m.gameRange + " (this is " + policy.gameVersion + ")";
        // Signature: trusted only with a valid signature by an author the game lists.
        if (s.error.empty()) {
            std::string sigText;
            if (read(dir + "/mod.sig", sigText)) {
                try {
                    const Json sig = Json::parse(sigText);
                    const auto key = publicKeyFromBase64(sig.getStr("key"));
                    const auto signature = signatureFromBase64(sig.getStr("signature"));
                    const std::string msg = signedMessage(m.game, m.id, m.version, s.manifestSha256);
                    if (!key || !signature) s.error = "mod.sig is damaged";
                    else if (!ed25519Verify(*key, msg, *signature)) s.error = "mod.sig does not match this mod (changed after signing?)";
                    else {
                        for (const auto& a : policy.authors)
                            for (const auto& k : a.keys)
                                if (k == *key) { s.trust = Trust::Trusted; s.signedBy = a.name; }
                        if (s.trust != Trust::Trusted) s.warnings.push_back("signed by a key this game does not list: runs sandboxed");
                    }
                } catch (const std::exception&) { s.error = "mod.sig is not valid JSON"; }
            }
        }
        if (s.error.empty()) {
            const uint32_t can = s.trust == Trust::Trusted ? policy.allow : policy.sandbox;
            if (s.trust != Trust::Trusted && !policy.unsigned_) s.error = "this game runs only mods signed by its trusted authors";
            else if (m.permissions & ~can) {
                std::string missing;
                for (const auto& n : permissionNames(m.permissions & ~can)) missing += (missing.empty() ? "" : ", ") + n;
                s.error = std::string("needs ") + missing + (s.trust == Trust::Trusted || !(policy.allow & m.permissions & ~can) ? ", which this game does not allow" : ", which this game gives only to signed mods");
            } else s.granted = m.permissions;
        }
        set.mods.push_back(std::move(s));
    }
    // 2. Digests and sizes of every listed file.
    uint64_t total = 0;
    for (auto& s : set.mods) {
        if (!s.error.empty() || !s.enabled) continue;
        uint64_t bytes = 0;
        for (const auto& [path, digest] : s.manifest.files) {
            std::string data;
            if (!read(s.dir + "/" + path, data)) { s.error = "missing file " + path; break; }
            if (data.size() > policy.maxFileBytes) { s.error = path + " is larger than the game allows for one file"; break; }
            if (hexDigest(data) != digest) { s.error = path + " does not match its SHA-256 in mod.json"; break; }
            bytes += data.size();
        }
        if (s.error.empty() && total + bytes > policy.maxBytes) s.error = "the active mods together exceed the game's size limit";
        if (s.error.empty()) total += bytes;
    }
    // 3. Base order: the player's order, then id.
    std::map<std::string, size_t> pos;
    for (size_t i = 0; i < order.order.size(); ++i) pos.emplace(order.order[i], i);
    std::stable_sort(set.mods.begin(), set.mods.end(), [&](const ModState& a, const ModState& b) {
        const size_t pa = pos.count(a.manifest.id) ? pos[a.manifest.id] : SIZE_MAX, pb = pos.count(b.manifest.id) ? pos[b.manifest.id] : SIZE_MAX;
        return pa != pb ? pa < pb : a.manifest.id < b.manifest.id;
    });
    for (auto& s : set.mods) s.active = s.enabled && s.error.empty();
    if (!policy.enabled)
        for (auto& s : set.mods) if (s.active) { s.active = false; s.error = "this game does not accept mods"; }
    auto find = [&](const std::string& id) -> ModState* {
        for (auto& s : set.mods) if (s.manifest.id == id && s.error.find("another mod folder") == std::string::npos) return &s;
        return nullptr;
    };
    // 4. Requirements (cascading) and declared conflicts (the later mod in order is turned off).
    for (bool changed = true; changed;) {
        changed = false;
        for (auto& s : set.mods) {
            if (!s.active) continue;
            for (const auto& [id, range] : s.manifest.requirements) {
                const ModState* dep = find(id);
                std::string why;
                if (!dep) why = "requires the mod '" + id + "', which is not installed";
                else if (!dep->active) why = "requires the mod '" + id + "', which is " + (dep->enabled ? "not loaded" : "disabled");
                else if (!versionInRange(dep->manifest.version, range)) why = "requires " + id + " " + range + " (installed " + dep->manifest.version + ")";
                if (!why.empty()) { s.active = false; s.error = why; changed = true; break; }
            }
        }
    }
    for (size_t i = 0; i < set.mods.size(); ++i) {
        auto& a = set.mods[i];
        if (!a.active) continue;
        for (size_t k = 0; k < i; ++k) {
            const auto& b = set.mods[k];
            if (!b.active) continue;
            const bool clash = std::count(a.manifest.conflicts.begin(), a.manifest.conflicts.end(), b.manifest.id) ||
                               std::count(b.manifest.conflicts.begin(), b.manifest.conflicts.end(), a.manifest.id);
            if (clash) { a.active = false; a.error = "conflicts with the mod '" + b.manifest.id + "', which loads first"; break; }
        }
    }
    // 5. Load order: requires / loadAfter / loadBefore as edges, ties by the base order (Kahn).
    std::vector<size_t> act;
    for (size_t i = 0; i < set.mods.size(); ++i) if (set.mods[i].active) act.push_back(i);
    std::map<std::string, size_t> index;
    for (size_t i : act) index[set.mods[i].manifest.id] = i;
    std::map<size_t, std::set<size_t>> after;   // node -> nodes that must come before it
    for (size_t i : act) {
        const auto& m = set.mods[i].manifest;
        for (const auto& [id, _] : m.requirements) if (index.count(id)) after[i].insert(index[id]);
        for (const auto& id : m.loadAfter) if (index.count(id)) after[i].insert(index[id]);
        for (const auto& id : m.loadBefore) if (index.count(id)) after[index[id]].insert(i);
    }
    // A mod on a cycle of these edges is turned off; the rest are ordered by the engine's graph core (min-index Kahn,
    // engine/core/Graphs.h). Nodes are numbered by (earliest base position among the mod and the mods that must follow
    // it, own position), so a mod moves only as far as its edges require and everything else keeps the player's order.
    std::set<size_t> cyclic;
    for (size_t i : act) {
        std::vector<size_t> stack(after[i].begin(), after[i].end());
        std::set<size_t> seen;
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back();
            if (k == i) { cyclic.insert(i); break; }
            if (seen.insert(k).second) stack.insert(stack.end(), after[k].begin(), after[k].end());
        }
    }
    std::vector<size_t> nodes;
    for (size_t i : act) if (!cyclic.count(i)) nodes.push_back(i);
    std::map<size_t, size_t> key;   // mod -> earliest base position of itself and everything that must follow it
    for (size_t i : nodes) key[i] = i;
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t i : nodes)
            for (size_t d : after[i])
                if (key.count(d) && key[i] < key[d]) { key[d] = key[i]; changed = true; }
    }
    std::sort(nodes.begin(), nodes.end(), [&](size_t a, size_t b) { return key[a] != key[b] ? key[a] < key[b] : a < b; });
    std::map<size_t, size_t> number;
    for (size_t n = 0; n < nodes.size(); ++n) number[nodes[n]] = n;
    lib::Graph edges(nodes.size());
    for (size_t i : nodes)
        for (size_t d : after[i])
            if (number.count(d)) edges[number[d]].push_back(number[i]);
    std::vector<size_t> sorted;
    std::set<size_t> placed;
    if (const auto order = lib::topological(edges))
        for (size_t n : *order) { sorted.push_back(nodes[n]); placed.insert(nodes[n]); }
    for (size_t i : act)
        if (!placed.count(i)) { set.mods[i].active = false; set.mods[i].error = "circular load order (requires / loadAfter / loadBefore)"; }
    std::vector<ModState> ordered;
    for (size_t i : sorted) ordered.push_back(set.mods[i]);
    size_t activeN = 0;
    for (auto& s : ordered)
        if (++activeN > policy.maxMods) { s.active = false; s.error = "more active mods than the game allows"; }
    for (size_t i = 0; i < set.mods.size(); ++i) if (!placed.count(i)) ordered.push_back(set.mods[i]);
    set.mods = std::move(ordered);
    // 6. Overlay, logic and conflicts.
    std::map<std::string, std::vector<std::pair<size_t, std::set<std::string>>>> patchKeys;
    std::map<std::string, size_t> logicOwner;
    for (size_t i = 0; i < set.mods.size(); ++i) {
        const auto& s = set.mods[i];
        if (!s.active) continue;
        for (const auto& [path, _] : s.manifest.files) {
            const bool replace = startsWith(path, "files/"), patch = startsWith(path, "patches/");
            if (!replace && !patch) continue;
            const std::string content = pack::normalizePath(path.substr(replace ? 6 : 8));
            auto& layers = set.overlay_[content];
            const ModSet::Layer layer{i, s.dir + "/" + path, patch};
            if (replace) {
                for (size_t k = layers.size(); k-- > 0;)
                    if (layers[k].mod != i) { set.conflicts.push_back({"file", content, s.manifest.id, set.mods[layers[k].mod].manifest.id}); break; }
                patchKeys[content].clear();
                layers.push_back(layer);
            } else {
                std::string text;
                std::set<std::string> keys;
                try { if (read(layer.file, text)) leafPointers(Json::parse(text), "", keys); } catch (const std::exception&) {}
                for (const auto& [other, otherKeys] : patchKeys[content]) {
                    if (other == i) continue;
                    for (const auto& k : keys) {
                        const auto hit = std::find_if(otherKeys.begin(), otherKeys.end(), [&](const std::string& o) { return overlaps(o, k); });
                        if (hit != otherKeys.end()) { set.conflicts.push_back({"key", content + "#" + k, s.manifest.id, set.mods[other].manifest.id}); break; }
                    }
                }
                patchKeys[content].emplace_back(i, std::move(keys));
                layers.push_back(layer);
            }
        }
        for (const auto& [module, path] : s.manifest.logic) {
            std::string source;
            if (!read(s.dir + "/" + path, source)) continue;
            if (logicOwner.count(module)) set.conflicts.push_back({"logic", module, s.manifest.id, set.mods[logicOwner[module]].manifest.id});
            logicOwner[module] = i;
            set.logic_[module] = source;
        }
    }
    // 7. Identity of the active set.
    std::string id;
    for (const auto& s : set.mods)
        if (s.active) id += s.manifest.id + "\n" + s.manifest.version + "\n" + s.manifestSha256 + "\n" + std::to_string(s.granted) + "\n";
    if (!id.empty()) set.setHash = hexDigest("aiverse-modset-1\n" + id);
    return set;
}

} // namespace aiverse::mods
