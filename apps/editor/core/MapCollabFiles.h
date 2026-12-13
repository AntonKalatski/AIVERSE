#pragma once
// Studio collaborative session (docs/collab.md, C4): the project's JSON documents under content/ (materials,
// graphs, effect and AI assets, data tables) travel in the session document as {"files": {"content/x.json": <json>}}
// next to the map. Each participant polls its own copies (size + mtime, about once a second), sends what changed,
// and writes what others changed atomically. Merging is per JSON field like the map, so two people editing
// different properties of one material both keep their edits.
//
// Binary assets (models, textures, audio) are not shared here: participants announce the ones they are changing
// with a presence "lease" (shown in the Collaboration panel) and exchange them through their own version control.
//
// Not a compute algorithm (file I/O plumbing); no GPU twin applies.
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include "engine/data/Json.h"

namespace aiverse::editor {

class CollabProjectFiles {
public:
    struct Limits {
        size_t maxFileBytes = 1u << 20;     // larger documents stay local
        size_t maxTotalBytes = 16u << 20;
        size_t maxFiles = 2000;
    };
    CollabProjectFiles() = default;
    explicit CollabProjectFiles(Limits limits) : limits_(limits) {}

    // Binds to a project directory ("" disables sharing). `backupStamp` names the folder that keeps local
    // copies this session replaces or removes: <project>/.aiverse-cache/collab-backup/<stamp>/.
    void reset(const std::string& projectDir, const std::string& backupStamp);
    bool enabled() const { return !root_.empty(); }

    // "content/<...>.json", no hidden or parent segments, no backslashes or colons.
    static bool shareablePath(const std::string& relative);

    // Reads every shareable file that parses as JSON and fits the limits; refreshes the change detector.
    // A file of `shared` that is still on disk but cannot be read right now (half-written, invalid JSON, over a
    // limit) keeps its shared value, so a save in progress never reads as a deletion.
    Json scan(const Json& shared = Json());
    // True when the files on disk differ (by size / mtime / presence) from the last scan or write. Checks at
    // most once per `intervalMs`. A file whose mtime was within the filesystem's timestamp resolution of the
    // moment it was stamped ("racy", as in git's index) is also compared by content hash, so a same-size
    // rewrite inside one timestamp tick is not missed.
    bool changedOnDisk(uint64_t nowMs, uint64_t intervalMs = 1000);

    struct ApplyResult { size_t written = 0, removed = 0, backedUp = 0; std::string error; };
    // Makes the disk match `next` where it differs from `prev`: changed or new files are written atomically,
    // files missing from `next` are moved to the backup folder. With `backupReplaced` (first join) a local file
    // whose content differs is copied to the backup folder before it is replaced. Unsafe paths are skipped.
    ApplyResult apply(const Json& prev, const Json& next, bool backupReplaced);

    const std::filesystem::path& backupDir() const { return backup_; }
    // Total of written + removed files since reset (the host emits workspace.changed when it moves).
    uint64_t revision() const { return revision_; }

private:
    struct Stamp {
        uintmax_t size = 0;
        int64_t mtime = 0;
        uint64_t hash = 0;      // FNV-1a of the bytes, valid when hasHash
        bool hasHash = false;
        bool racy = false;      // mtime too close to the stamping time to trust size + mtime alone
    };
    using Stamps = std::map<std::string, Stamp>;
    Stamps stampAll() const;
    void stampContent(Stamp& s, const std::string& bytes) const;
    bool safeTarget(const std::string& relative, std::filesystem::path& out) const;
    void writeAtomic(const std::filesystem::path& target, const std::string& bytes) const;
    bool backup(const std::filesystem::path& source, const std::string& relative, bool move);

    Limits limits_;
    std::filesystem::path root_, backup_;
    Stamps stamps_;
    uint64_t lastPoll_ = 0;
    uint64_t revision_ = 0;
};

} // namespace aiverse::editor
