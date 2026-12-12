// Player mods (docs/mods.md): a game accepts content, data, UI and logic changes from its players.
//
// A mod is a folder `<id>/` with `mod.json` (format aiverse-game-mod-1), its files and an optional signature
// `mod.sig`. The game decides in game.json "mods" whether it accepts mods at all, what a mod may change, and whose
// signatures it trusts. Trust works like Studio plugins (docs/handoff/studio-html5/plugin-extensions.md, P6): an
// Ed25519 signature by an author the game lists makes a mod *trusted* (every permission the game allows); any
// other mod runs *sandboxed* (only the permissions the game opens to unsigned mods, by default assets and data).
//
// Mods change content through an overlay of the game's content reader (platform::setContentOverlay):
//   files/<path>       replaces or adds the content file <path> (models, textures, sounds, maps, UI documents...)
//   patches/<path>     JSON merge patch (RFC 7386) applied to the content JSON file <path> (rules, types, maps)
//   logic/<module>.twin.lua  replaces the gameplay hooks of the game's native module <module> with its Lua twin
//                      (engine/game/NativeLua.h): the deterministic simulation Lua the engine already runs for
//                      LivePatch. Mods never ship native code: shipped games load no code on any platform.
// Never moddable: game.json, native/, mods/, protected-keys/ and, in a protected build, every file of the game's
// encrypted pack (docs/protected-build.md): mods may add files there but cannot replace or patch the game's own.
//
// Load order: the player's order (mods/order.json), then id; `requires` and `loadAfter` move a mod after the mods
// it names, `loadBefore` before. Later mods win: a file two mods replace, a JSON key two mods patch and a module two
// mods give logic to are reported as conflicts (the later one wins). A mod listed in another active mod's
// `conflicts` (or that lists it) is turned off, as is a mod with a missing, disabled or out-of-range requirement.
// The active set has an identity (setHash): multiplayer peers and replays compare it like the content pack hash.
// GPU-TWIN: exempt — start-up file resolution and overlay lookups (control / I/O, no bulk computation).
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Ed25519.h"
#include "engine/data/Json.h"

namespace aiverse::mods {

inline constexpr const char* kModAbi = "aiverse-game-mod-1";

enum Permission : uint32_t {
    kAssets = 1u << 0,   // files/: non-JSON content (models, textures, sounds, fonts, UI images)
    kData = 1u << 1,     // files/ JSON and patches/: rules, types, maps and other data
    kUi = 1u << 2,       // files/ui/ and patches/ui/: UI documents and UI Lua
    kLogic = 1u << 3,    // logic/: Lua twins of the game's native modules (simulation)
};
inline constexpr uint32_t kAllPermissions = kAssets | kData | kUi | kLogic;
uint32_t permissionFromName(const std::string& name);   // 0 for an unknown name
std::vector<std::string> permissionNames(uint32_t bits);

struct Manifest {
    std::string id, version, title, author, description;
    std::string game;          // game id the mod is for (game.json "id")
    std::string gameRange;     // game versions, semver range (">=1.2.0 <2.0.0"); empty = any
    std::vector<std::pair<std::string, std::string>> requirements;   // "requires": id, range
    std::vector<std::string> conflicts, loadAfter, loadBefore;
    uint32_t permissions = 0;                     // what the mod asks for
    std::map<std::string, std::string> files;     // mod-relative path -> sha256 (lower-case hex)
    std::map<std::string, std::string> logic;     // native module id -> mod-relative path of its twin
};
// Parses and validates mod.json. Every file under files/, patches/ and logic/ must be listed with its digest and
// match the permissions it needs; paths are mod-relative, '/'-separated, without '..'.
bool parseManifest(const std::string& text, Manifest& out, std::string* why);
// The permission one listed mod file needs (0 when the file may never be shipped by a mod).
uint32_t permissionForFile(const std::string& modPath);
// Content paths no mod may replace or patch.
bool reservedContentPath(const std::string& contentPath);

struct Author {
    std::string name;
    std::vector<PublicKey> keys;
};

struct Policy {
    bool enabled = false;                        // game.json mods.enabled
    uint32_t allow = kAllPermissions;            // mods.allow: what trusted mods may do
    uint32_t sandbox = kAssets | kData;          // mods.sandbox: what unsigned / unknown-author mods may do
    bool unsigned_ = true;                       // mods.allowUnsigned: false = only trusted mods run
    std::vector<Author> authors;                 // mods.authors + mods.trust file (verified-authors.json schema)
    std::string gameId, gameVersion;
    size_t maxMods = 64;
    uint64_t maxBytes = 512ull << 20;            // all active mods' files together
    uint64_t maxFileBytes = 64ull << 20;
};
// game.json -> Policy. `trustFile` is the text of mods.trust (a content file in the verified-authors.json format,
// schema 3: {"schema":3,"authors":[{"name","github","keys":[base64...]}]}), empty when absent.
Policy policyFromGame(const Json& game, const std::string& trustFile, std::string* warning = nullptr);
bool validPolicyBlock(const Json& modsBlock, std::string* why);

// What the author signs: aiverse-mod-1 \n game \n id \n version \n sha256(mod.json bytes).
std::string signedMessage(const std::string& game, const std::string& id, const std::string& version,
                          const std::string& manifestSha256);

// The player's choices: <mods folder>/order.json {"schema":1,"order":[ids...],"disabled":[ids...]}.
struct UserOrder {
    std::vector<std::string> order, disabled;
};
UserOrder parseUserOrder(const std::string& text);   // empty for damaged text
std::string dumpUserOrder(const UserOrder& order);

enum class Trust { Sandboxed, Trusted };

struct ModState {
    Manifest manifest;
    std::string dir;              // the mod folder (absolute or as given)
    std::string manifestSha256;
    Trust trust = Trust::Sandboxed;
    std::string signedBy;         // author name when trusted
    uint32_t granted = 0;         // permissions the mod actually has
    bool enabled = true;          // not disabled by the player
    bool active = false;          // loaded
    std::string error;            // why it is not active
    std::vector<std::string> warnings;
};

struct Conflict {
    std::string kind;   // "file", "key", "logic"
    std::string target; // content path, "path#/json/pointer" or module id
    std::string winner, loser;
};

using FileReader = std::function<bool(const std::string& path, std::string& out)>;
FileReader diskReader();   // std::ifstream, at most 64 MiB per file

class ModSet {
public:
    std::vector<ModState> mods;          // load order; inactive mods keep their place
    std::vector<Conflict> conflicts;
    std::string setHash;                 // empty when no mod is active
    std::vector<std::string> errors;     // folder-level problems (unreadable mods folder, too many mods)

    bool empty() const;                  // no active mod
    size_t activeCount() const;
    // Overlay read of content path `rel`. `base` reads the game's own content. False when no active mod touches
    // the path (the caller then reads its own content). Patches of a file the game does not have start from {}.
    bool read(const std::string& rel, const FileReader& base, std::string& out) const;
    bool touches(const std::string& rel) const;
    // Lua twin sources by native module id (the winning mod's), for engine/game/Native.cpp ("modTwin").
    const std::map<std::string, std::string>& logic() const { return logic_; }
    Json report() const;                 // JSON for MCP / Studio / logs

private:
    friend ModSet resolve(const Policy&, const std::vector<std::string>&, const UserOrder&, const FileReader&);
    struct Layer { size_t mod; std::string file; bool patch; };   // mod index, path of the file, merge patch or replacement
    std::map<std::string, std::vector<Layer>> overlay_;           // content path -> layers in load order
    std::map<std::string, std::string> logic_;
    FileReader reader_;
};

// Finds the mods in `folders` (each holds mod sub-folders), checks manifests, digests, signatures, permissions,
// requirements, conflicts and order. `read` reads absolute mod files (diskReader() by default).
ModSet resolve(const Policy& policy, const std::vector<std::string>& folders, const UserOrder& order,
               const FileReader& read = diskReader());

// RFC 7386 JSON merge patch.
Json mergePatch(Json target, const Json& patch);
// Adds "modTwin" (the twin source) to every nativeModules entry of a rules JSON text whose id has logic.
// Returns false when the text has no nativeModules array that changes.
bool injectLogic(const std::map<std::string, std::string>& logic, std::string& jsonText);

// Semver: "1.2.3" against a range of ">=", ">", "<=", "<", "=" terms joined by spaces (Studio plugin syntax).
bool versionInRange(const std::string& version, const std::string& range);
bool validRange(const std::string& range);

} // namespace aiverse::mods
