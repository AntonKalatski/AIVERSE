#pragma once
// Studio collaborative session (docs/collab.md, C7): the hosting Studio's journal of the session.
//
// <project>/.aiverse-cache/collab-journal.jsonl holds a header with the session document at the start (or at the
// last compaction) and one line per change the host accepted: sequence, time, author name, agent name, label and
// operations. Every line is flushed as it is written, so after a crash the host can restore the session's map and
// files exactly as of its last accepted change and host again. A clean "Leave session" deletes it. The same lines
// give the full session history with authors (studio.collabHistory).
//
// The session key is never written. Not a compute algorithm (file I/O); no GPU twin applies.
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include "engine/collab/Session.h"

namespace aiverse::editor {

struct CollabHistoryEntry {
    uint64_t seq = 0;
    int64_t timeMs = 0;
    uint32_t actor = 0;
    std::string name, by, label;
};

class CollabJournal {
public:
    static std::filesystem::path pathFor(const std::string& projectDir);

    // Starts a journal for a new hosted session (replaces an older one). False (journal off) when the project has
    // no writable .aiverse-cache folder.
    bool open(const std::string& projectDir, const std::string& mapPath, const Json& document, int64_t nowMs);
    bool isOpen() const { return out_.is_open(); }
    // Appends one accepted change. Every `compactEvery` changes the file is rewritten from `current` (atomic).
    void append(uint64_t seq, const collab::Change& change, const std::string& authorName, int64_t nowMs,
                const Json& current);
    // Clean end: deletes the file when `discard`, otherwise keeps it for recovery.
    void close(bool discard);

    // History of this session, oldest first, at most `maxHistory` entries (recent ones kept).
    const std::deque<CollabHistoryEntry>& history() const { return history_; }

    struct Recovered {
        std::string mapPath;
        Json document;
        uint64_t changes = 0, lastSeq = 0;
        int64_t startedMs = 0, lastMs = 0;
        std::deque<CollabHistoryEntry> history;
    };
    // Reads a journal left by a session that did not end cleanly. A torn last line (crash mid-write) is ignored;
    // any other damage fails with `error`.
    static bool read(const std::string& projectDir, Recovered& out, std::string* error);
    static bool exists(const std::string& projectDir);
    static void discard(const std::string& projectDir);

    size_t compactEvery = 2000;
    size_t maxHistory = 1000;

private:
    void writeHeader(const std::filesystem::path& file, const Json& document, int64_t nowMs);
    std::filesystem::path path_;
    std::ofstream out_;
    std::string mapPath_;
    int64_t started_ = 0;
    size_t sinceCompact_ = 0;
    std::deque<CollabHistoryEntry> history_;
};

Json collabHistoryJson(const std::deque<CollabHistoryEntry>& history, size_t limit);

} // namespace aiverse::editor
