#include "apps/editor/core/MapCollabJournal.h"
#include <system_error>
#include "apps/editor/core/ProjectFileEdits.h"
#include "engine/collab/Document.h"

namespace aiverse::editor {
namespace fs = std::filesystem;

namespace {
constexpr const char* kType = "aiverse-collab-journal";
Json headerJson(const std::string& mapPath, int64_t started, int64_t now, const Json& document) {
    Json h = Json::object();
    h.set("type", Json::string(kType));
    h.set("v", Json::number(int64_t(1)));
    h.set("map", Json::string(mapPath));
    h.set("started", Json::number(started));
    h.set("written", Json::number(now));
    h.set("doc", document);
    return h;
}
CollabHistoryEntry entryFor(uint64_t seq, const collab::Change& c, const std::string& name, int64_t now) {
    CollabHistoryEntry e;
    e.seq = seq; e.timeMs = now; e.actor = c.actor; e.name = name; e.by = c.by; e.label = c.label;
    return e;
}
} // namespace

fs::path CollabJournal::pathFor(const std::string& projectDir) {
    return fs::path(projectDir) / ".aiverse-cache" / "collab-journal.jsonl";
}

bool CollabJournal::exists(const std::string& projectDir) {
    std::error_code ec;
    return !projectDir.empty() && fs::is_regular_file(fs::symlink_status(pathFor(projectDir), ec));
}

void CollabJournal::discard(const std::string& projectDir) {
    std::error_code ec;
    if (exists(projectDir)) fs::remove(pathFor(projectDir), ec);
}

void CollabJournal::writeHeader(const fs::path& file, const Json& document, int64_t nowMs) {
    const fs::path temp = file.parent_path() / ".collab-journal.jsonl.tmp";
    {
        std::ofstream t(temp, std::ios::binary | std::ios::trunc);
        if (!t) throw std::runtime_error("cannot write the session journal");
        t << headerJson(mapPath_, started_, nowMs, document).dump(-1) << '\n';
        t.flush();
        if (!t) throw std::runtime_error("cannot write the session journal");
    }
    syncProjectFilePath(temp);
    renameProjectFilePath(temp, file, true);
}

bool CollabJournal::open(const std::string& projectDir, const std::string& mapPath, const Json& document, int64_t nowMs) {
    close(false);
    history_.clear();
    sinceCompact_ = 0;
    if (projectDir.empty()) return false;
    std::error_code ec;
    const fs::path file = pathFor(projectDir);
    fs::create_directories(file.parent_path(), ec);
    if (ec || fs::is_symlink(fs::symlink_status(file.parent_path(), ec))) return false;
    mapPath_ = mapPath;
    started_ = nowMs;
    try { writeHeader(file, document, nowMs); }
    catch (const std::exception&) { return false; }
    out_.open(file, std::ios::binary | std::ios::app);
    if (!out_) return false;
    path_ = file;
    return true;
}

void CollabJournal::append(uint64_t seq, const collab::Change& change, const std::string& authorName, int64_t nowMs,
                           const Json& current) {
    history_.push_back(entryFor(seq, change, authorName, nowMs));
    while (history_.size() > maxHistory) history_.pop_front();
    if (!out_.is_open()) return;
    if (++sinceCompact_ >= compactEvery) {   // `current` already contains this change
        out_.close();
        try { writeHeader(path_, current, nowMs); } catch (const std::exception&) {}
        out_.open(path_, std::ios::binary | std::ios::app);
        sinceCompact_ = 0;
        return;
    }
    Json line = Json::object();
    line.set("seq", Json::number(int64_t(seq)));
    line.set("t", Json::number(nowMs));
    line.set("name", Json::string(authorName));
    line.set("change", collab::encodeChange(change));
    out_ << line.dump(-1) << '\n';
    out_.flush();
}

void CollabJournal::close(bool discard) {
    if (out_.is_open()) out_.close();
    if (discard && !path_.empty()) { std::error_code ec; fs::remove(path_, ec); }
    path_.clear();
}

bool CollabJournal::read(const std::string& projectDir, Recovered& out, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return false; };
    if (!exists(projectDir)) return fail("no session journal");
    std::ifstream in(pathFor(projectDir), std::ios::binary);
    if (!in) return fail("cannot read the session journal");
    std::string text((std::istreambuf_iterator<char>(in)), {});
    Recovered r;
    size_t start = 0, lineNo = 0;
    const collab::Limits limits;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        const bool torn = end == std::string::npos;   // no newline: written partly when the host stopped
        const std::string line = text.substr(start, torn ? std::string::npos : end - start);
        start = torn ? text.size() : end + 1;
        if (line.empty()) continue;
        Json j;
        try { j = Json::parse(line); }
        catch (const std::exception&) {
            if (torn) break;
            return fail("session journal line " + std::to_string(lineNo + 1) + " is damaged");
        }
        if (lineNo++ == 0) {
            if (j.getStr("type") != kType || j.getInt("v") != 1 || !j["doc"].isObject())
                return fail("not a session journal");
            r.mapPath = j.getStr("map");
            r.startedMs = j.getInt("started");
            r.lastMs = j.getInt("written");
            r.document = j["doc"];
            continue;
        }
        collab::Change c;
        std::string why;
        if (!decodeChange(j["change"], c, limits, &why)) return fail("session journal change: " + why);
        c.actor = collab::ActorId(j["change"].getInt("actor"));
        for (const auto& op : c.ops) collab::apply(r.document, op);
        r.lastSeq = uint64_t(j.getInt("seq"));
        r.lastMs = j.getInt("t");
        ++r.changes;
        r.history.push_back(entryFor(r.lastSeq, c, j.getStr("name"), r.lastMs));
        while (r.history.size() > 1000) r.history.pop_front();
    }
    if (lineNo == 0) return fail("empty session journal");
    out = std::move(r);
    return true;
}

Json collabHistoryJson(const std::deque<CollabHistoryEntry>& history, size_t limit) {
    Json a = Json::array();
    const size_t from = history.size() > limit ? history.size() - limit : 0;
    for (size_t i = history.size(); i-- > from;) {   // newest first
        const auto& e = history[i];
        Json j = Json::object();
        j.set("seq", Json::number(int64_t(e.seq)));
        j.set("time", Json::number(e.timeMs));
        j.set("actor", Json::number(int64_t(e.actor)));
        j.set("name", Json::string(e.name));
        if (!e.by.empty()) j.set("by", Json::string(e.by));
        j.set("label", Json::string(e.label));
        a.push(std::move(j));
    }
    return a;
}

} // namespace aiverse::editor
