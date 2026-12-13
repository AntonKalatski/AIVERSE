#include "apps/editor/core/MapCollabFiles.h"
#include <chrono>
#include <fstream>
#include <system_error>
#include "apps/editor/core/ProjectFileEdits.h"
#include "engine/collab/Document.h"

namespace aiverse::editor {
namespace fs = std::filesystem;

namespace {
bool readBytes(const fs::path& p, std::string& out, size_t limit) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(p, ec))) return false;
    const auto size = fs::file_size(p, ec);
    if (ec || size > limit) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    out.assign(size_t(size), '\0');
    return size == 0 || bool(in.read(out.data(), std::streamsize(size)));
}
uint64_t fnv1a(const std::string& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : bytes) { h ^= c; h *= 1099511628211ull; }
    return h;
}
// Coarse filesystems (HFS+ 1 s, FAT 2 s) and lazily updated mtimes: a stamp taken this close to the file's
// mtime can be followed by a same-size rewrite that keeps the same mtime.
constexpr auto kRacyWindow = std::chrono::seconds(3);
bool racyNow(int64_t mtime) {
    const auto now = fs::file_time_type::clock::now().time_since_epoch();
    const auto window = std::chrono::duration_cast<fs::file_time_type::duration>(kRacyWindow).count();
    return int64_t(now.count()) - mtime < window;
}
bool parseJson(const std::string& bytes, Json& out) {
    try { out = Json::parse(bytes); return true; }
    catch (const std::exception&) { return false; }
}
} // namespace

void CollabProjectFiles::reset(const std::string& projectDir, const std::string& backupStamp) {
    stamps_.clear();
    lastPoll_ = 0;
    revision_ = 0;
    root_.clear();
    backup_.clear();
    if (projectDir.empty()) return;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(projectDir, ec);
    if (ec || !fs::is_directory(root)) return;
    root_ = root;
    std::string stamp;
    for (char c : backupStamp) if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-') stamp += c;
    backup_ = root_ / ".aiverse-cache" / "collab-backup" / (stamp.empty() ? std::string("session") : stamp);
}

bool CollabProjectFiles::shareablePath(const std::string& relative) {
    if (relative.size() < 14 || relative.size() > 512 || relative.rfind("content/", 0) != 0) return false;
    if (relative.compare(relative.size() - 5, 5, ".json") != 0) return false;
    if (relative.find('\\') != std::string::npos || relative.find(':') != std::string::npos ||
        relative.find('\0') != std::string::npos || relative.find("//") != std::string::npos)
        return false;
    size_t start = 0;
    while (start <= relative.size()) {
        const size_t end = relative.find('/', start);
        const std::string seg = relative.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (seg.empty() || seg[0] == '.') return false;   // hidden, ".", ".." and temp files
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

CollabProjectFiles::Stamps CollabProjectFiles::stampAll() const {
    Stamps out;
    if (root_.empty()) return out;
    std::error_code ec;
    const fs::path content = root_ / "content";
    if (!fs::is_directory(fs::symlink_status(content, ec))) return out;
    fs::recursive_directory_iterator it(content, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const auto status = it->symlink_status(ec);
        if (ec) break;
        const std::string name = it->path().filename().string();
        if (fs::is_symlink(status) || (!name.empty() && name[0] == '.')) {
            if (fs::is_directory(status) || fs::is_symlink(status)) it.disable_recursion_pending();
            continue;
        }
        if (!fs::is_regular_file(status)) continue;
        const std::string rel = it->path().lexically_relative(root_).generic_string();
        if (!shareablePath(rel)) continue;
        Stamp s;
        s.size = fs::file_size(it->path(), ec);
        if (ec) { ec.clear(); continue; }
        if (s.size > limits_.maxFileBytes) continue;
        s.mtime = int64_t(fs::last_write_time(it->path(), ec).time_since_epoch().count());
        if (ec) { ec.clear(); continue; }
        s.racy = racyNow(s.mtime);
        out.emplace(rel, s);
        if (out.size() >= limits_.maxFiles) break;
    }
    return out;
}

Json CollabProjectFiles::scan(const Json& shared) {
    Json files = Json::object();
    if (root_.empty()) return files;
    stamps_ = stampAll();
    size_t total = 0;
    for (const auto& [rel, stamp] : stamps_) {
        if (total + stamp.size > limits_.maxTotalBytes) continue;
        std::string bytes;
        Json value;
        if (!readBytes(root_ / rel, bytes, limits_.maxFileBytes)) continue;
        stampContent(stamps_[rel], bytes);
        if (!parseJson(bytes, value)) continue;
        total += bytes.size();
        files.set(rel, std::move(value));
    }
    if (shared.isObject())
        for (const auto& [rel, value] : shared.members()) {
            if (files.has(rel)) continue;
            fs::path target;
            std::error_code ec;
            if (safeTarget(rel, target) && fs::exists(fs::symlink_status(target, ec))) files.set(rel, value);
        }
    return files;
}

bool CollabProjectFiles::changedOnDisk(uint64_t nowMs, uint64_t intervalMs) {
    if (root_.empty()) return false;
    if (lastPoll_ != 0 && nowMs - lastPoll_ < intervalMs) return false;
    lastPoll_ = nowMs ? nowMs : 1;
    const Stamps now = stampAll();
    if (now.size() != stamps_.size()) return true;
    auto b = stamps_.begin();
    for (auto a = now.cbegin(); a != now.cend(); ++a, ++b)
        if (a->first != b->first || a->second.size != b->second.size || a->second.mtime != b->second.mtime) return true;
    // Same size and mtime: for racy stamps compare content too. Once the mtime is old enough the stamp stops
    // being racy, so the extra read happens only for files touched in the last few seconds.
    for (auto& [rel, stamp] : stamps_) {
        if (!stamp.racy) continue;
        std::string bytes;
        if (!readBytes(root_ / rel, bytes, limits_.maxFileBytes)) return true;
        const uint64_t h = fnv1a(bytes);
        if (!stamp.hasHash || h != stamp.hash) return true;
        stamp.racy = racyNow(stamp.mtime);
    }
    return false;
}

void CollabProjectFiles::stampContent(Stamp& s, const std::string& bytes) const {
    s.hash = fnv1a(bytes);
    s.hasHash = true;
}

bool CollabProjectFiles::safeTarget(const std::string& relative, fs::path& out) const {
    if (root_.empty() || !shareablePath(relative)) return false;
    fs::path p = root_;
    std::error_code ec;
    for (const auto& seg : fs::path(relative)) {
        p /= seg;
        const auto st = fs::symlink_status(p, ec);
        if (ec) { ec.clear(); continue; }          // does not exist yet
        if (fs::is_symlink(st)) return false;
    }
    const auto st = fs::symlink_status(p, ec);
    if (!ec && fs::exists(st) && !fs::is_regular_file(st)) return false;
    out = p;
    return true;
}

void CollabProjectFiles::writeAtomic(const fs::path& target, const std::string& bytes) const {
    fs::create_directories(target.parent_path());
    const fs::path temp = target.parent_path() / (".aiverse-collab-" + target.filename().string() + ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + target.filename().string());
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.flush();
        if (!out) throw std::runtime_error("cannot write " + target.filename().string());
    }
    syncProjectFilePath(temp);
    renameProjectFilePath(temp, target, true);
}

bool CollabProjectFiles::backup(const fs::path& source, const std::string& relative, bool move) {
    std::error_code ec;
    fs::path dest = backup_ / relative;
    for (int n = 1; fs::exists(fs::symlink_status(dest, ec)) && n < 100; ++n)
        dest = backup_ / (relative + "." + std::to_string(n));
    fs::create_directories(dest.parent_path(), ec);
    if (ec) return false;
    if (move) fs::rename(source, dest, ec);
    else fs::copy_file(source, dest, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

CollabProjectFiles::ApplyResult CollabProjectFiles::apply(const Json& prev, const Json& next, bool backupReplaced) {
    ApplyResult r;
    if (root_.empty()) return r;
    auto touched = [&](const std::string& rel, const fs::path& p, const std::string& bytes) {
        std::error_code ec;
        Stamp s;
        s.size = fs::file_size(p, ec);
        if (!ec) s.mtime = int64_t(fs::last_write_time(p, ec).time_since_epoch().count());
        if (ec) { stamps_.erase(rel); return; }
        s.racy = racyNow(s.mtime);
        stampContent(s, bytes);
        stamps_[rel] = s;
    };
    auto note = [&](const std::string& why) { if (r.error.empty()) r.error = why; };
    if (next.isObject()) {
        for (const auto& [rel, value] : next.members()) {
            if (prev.isObject() && prev.has(rel) && collab::equivalent(prev[rel], value)) continue;
            fs::path target;
            if (!safeTarget(rel, target)) { note("skipped unsafe shared path " + rel); continue; }
            std::string bytes;
            Json local;
            const bool exists = readBytes(target, bytes, limits_.maxFileBytes * 4);
            if (exists && parseJson(bytes, local) && collab::equivalent(local, value)) continue;
            try {
                if (exists && backupReplaced && backup(target, rel, false)) ++r.backedUp;
                const std::string text = value.dump(2) + "\n";
                writeAtomic(target, text);
                touched(rel, target, text);
                ++r.written;
            } catch (const std::exception& e) { note(rel + ": " + e.what()); }
        }
    }
    if (prev.isObject()) {
        for (const auto& [rel, value] : prev.members()) {
            (void)value;
            if (next.isObject() && next.has(rel)) continue;
            fs::path target;
            std::error_code ec;
            if (!safeTarget(rel, target) || !fs::is_regular_file(fs::symlink_status(target, ec))) continue;
            if (backup(target, rel, true)) { stamps_.erase(rel); ++r.removed; ++r.backedUp; }
            else note("could not move removed file " + rel);
        }
    }
    revision_ += r.written + r.removed;
    return r;
}

} // namespace aiverse::editor
