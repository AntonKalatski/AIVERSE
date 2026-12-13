#include "TimeTravel.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include "../../sim/Simulation.h"

namespace aiverse::net::lockstep {

ReplaySession::ReplaySession() = default;
ReplaySession::~ReplaySession() = default;

bool ReplaySession::open(const Replay& rep, const SimFactory& make, std::string* err, uint32_t keyInterval, size_t maxKeys) {
    close();
    if (!rep.playableHere(err)) return false;
    std::unique_ptr<Simulation> sim;
    try { sim = make(rep); } catch (const std::exception& e) { if (err) *err = e.what(); return false; }
    if (!sim) { if (err) *err = "cannot build the simulation for this replay"; return false; }
    for (const auto& c : rep.commands) sim->inject(c);
    rep_ = rep;
    make_ = make;
    sim_ = std::move(sim);
    keys_ = ReplayKeyframes(keyInterval, maxKeys);
    keys_.observe(*sim_);   // the setup tick: every later tick stays reachable
    return true;
}

void ReplaySession::close() {
    sim_.reset();
    keys_.clear();
    rep_ = Replay{};
}

uint32_t ReplaySession::tick() const { return sim_ ? sim_->tick() : 0; }

bool ReplaySession::seek(uint32_t tick) {
    if (!sim_) return false;
    return keys_.seek(*sim_, std::min(tick, rep_.endTick));
}

bool ReplaySession::step(int64_t delta) {
    if (!sim_) return false;
    const int64_t target = std::clamp<int64_t>(int64_t(sim_->tick()) + delta, 0, int64_t(rep_.endTick));
    return seek(uint32_t(target));
}

uint64_t ReplaySession::checksum() { return sim_ ? sim_->checksum() : 0; }

std::optional<uint64_t> ReplaySession::recordedChecksum() const {
    if (!sim_) return std::nullopt;
    const uint32_t t = sim_->tick();
    if (t == rep_.endTick && rep_.endTick) return rep_.finalChecksum;
    auto it = std::lower_bound(rep_.checksums.begin(), rep_.checksums.end(), t,
                               [](const std::pair<uint32_t, uint64_t>& c, uint32_t v) { return c.first < v; });
    if (it != rep_.checksums.end() && it->first == t) return it->second;
    return std::nullopt;
}

DesyncReport ReplaySession::capture(int detail, bool withValues, bool keepState) {
    DesyncReport r = captureDesync(*sim_, detail, keepState, withValues);
    r.dataHash = rep_.dataHash;
    r.seed = rep_.seed;
    return r;
}

std::vector<Command> ReplaySession::commandsIn(uint32_t from, uint32_t to) const {
    std::vector<Command> out;
    for (const auto& c : rep_.commands)
        if (c.tick >= from && c.tick <= to) out.push_back(c);
    return out;
}

namespace {
const char* sameMatch(const Replay& a, const Replay& b) {
    if (a.dataHash != b.dataHash) return "the replays are for different game data";
    if (a.seed != b.seed) return "the replays are for different match seeds";
    if (a.module != b.module) return "the replays are for different game modules";
    return nullptr;
}
} // namespace

Divergence findFirstDivergence(ReplaySession& a, ReplaySession& b, uint32_t from, uint32_t to, uint32_t stride, int detail) {
    Divergence d;
    if (!a.isOpen() || !b.isOpen()) { d.comparable = false; d.problem = "open both replays first"; return d; }
    if (const char* why = sameMatch(a.replay(), b.replay())) { d.comparable = false; d.problem = why; return d; }
    stride = std::max<uint32_t>(stride, 1);
    const uint32_t end = std::min({to, a.endTick(), b.endTick()});
    const uint32_t start = std::min(from, end);
    auto at = [&](uint32_t t) {
        a.seek(t); b.seek(t);
        ++d.comparedTicks;
        d.checksumA = a.checksum(); d.checksumB = b.checksum();
        return d.checksumA == d.checksumB;
    };
    uint32_t equal = start;
    bool found = !at(start);
    if (found) d.tick = start;
    for (uint32_t t = start; !found && t < end;) {
        const uint32_t next = uint32_t(std::min<uint64_t>(uint64_t(t) + stride, end));
        if (at(next)) { equal = next; t = next; continue; }
        // narrow down between the last equal tick and `next`
        for (uint32_t k = equal + 1; k <= next; ++k) {
            if (!at(k)) { d.tick = k; break; }
            equal = k;
        }
        found = true;
    }
    d.lastEqualTick = equal;
    if (!found) { d.tick = end; return d; }
    d.diverged = true;
    const auto ra = a.capture(detail, true), rb = b.capture(detail, true);
    d.diff = diffDesync(ra, rb);
    d.hasDiff = true;
    return d;
}

std::string ChecksumTrace::encode() const {
    ByteWriter w;
    w.u32(kMagic); w.u32(kVersion);
    w.u64(dataHash); w.u64(seed); w.str(buildId); w.str(label);
    w.u32(startTick); w.u32(uint32_t(checksums.size()));
    for (uint64_t c : checksums) w.u64(c);
    return std::string(reinterpret_cast<const char*>(w.buf.data()), w.buf.size());
}

bool ChecksumTrace::decode(const std::string& bytes, std::string* err) {
    ByteReader r(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (r.u32() != kMagic) { if (err) *err = "not a checksum trace"; return false; }
    if (r.u32() != kVersion) { if (err) *err = "unsupported checksum trace version"; return false; }
    dataHash = r.u64(); seed = r.u64(); buildId = r.str(); label = r.str();
    startTick = r.u32();
    const uint32_t n = r.u32();
    if (!r.ok() || n > 100'000'000u || uint64_t(n) * 8 > bytes.size()) { if (err) *err = "corrupt checksum trace"; return false; }
    checksums.resize(n);
    for (auto& c : checksums) c = r.u64();
    if (!r.ok()) { if (err) *err = "truncated checksum trace"; return false; }
    return true;
}

bool ChecksumTrace::save(const std::string& path) const {
    const auto bytes = encode();
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(f);
}

bool ChecksumTrace::load(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot open checksum trace"; return false; }
    return decode(std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()), err);
}

ChecksumTrace traceReplay(ReplaySession& s, uint32_t from, uint32_t to) {
    ChecksumTrace t;
    if (!s.isOpen()) return t;
    t.dataHash = s.replay().dataHash;
    t.seed = s.replay().seed;
    const uint32_t end = std::min(to, s.endTick());
    t.startTick = std::min(from, end);
    t.checksums.reserve(size_t(end - t.startTick) + 1);
    for (uint32_t k = t.startTick;; ++k) {
        s.seek(k);
        t.checksums.push_back(s.checksum());
        if (k == end) break;
    }
    return t;
}

Divergence compareTrace(ReplaySession& s, const ChecksumTrace& other) {
    Divergence d;
    if (!s.isOpen()) { d.comparable = false; d.problem = "open the replay first"; return d; }
    if (other.dataHash != s.replay().dataHash) { d.comparable = false; d.problem = "the trace is for different game data"; return d; }
    if (other.seed != s.replay().seed) { d.comparable = false; d.problem = "the trace is for a different match seed"; return d; }
    bool haveEqual = false;
    for (size_t i = 0; i < other.checksums.size(); ++i) {
        const uint64_t k = uint64_t(other.startTick) + i;
        if (k > s.endTick()) break;
        s.seek(uint32_t(k));
        ++d.comparedTicks;
        d.checksumA = s.checksum(); d.checksumB = other.checksums[i];
        if (d.checksumA == d.checksumB) { d.lastEqualTick = uint32_t(k); haveEqual = true; continue; }
        d.diverged = true;
        d.tick = uint32_t(k);
        if (!haveEqual) d.lastEqualTick = d.tick;
        return d;
    }
    d.tick = s.tick();
    return d;
}

RestoreCheck checkRestore(const Replay& rep, const SimFactory& make, RestoreKind kind, uint32_t every, uint32_t window,
                          uint32_t to, int detail) {
    RestoreCheck out;
    if (!rep.playableHere(&out.problem)) { out.ok = false; return out; }
    std::unique_ptr<Simulation> a, b;
    try { a = make(rep); b = make(rep); } catch (const std::exception& e) { out.ok = false; out.problem = e.what(); return out; }
    if (!a || !b) { out.ok = false; out.problem = "cannot build the simulation for this replay"; return out; }
    for (const auto& c : rep.commands) { a->inject(c); b->inject(c); }
    every = std::max<uint32_t>(every, 1);
    window = std::max<uint32_t>(window, 1);
    every = std::max(every, window);   // A only ever runs straight: the next restore is after this window
    const uint32_t end = std::min(to, rep.endTick);
    while (a->tick() < end) {
        // restore B from A's state at this tick
        const uint32_t at = a->tick();
        if (kind == RestoreKind::Snapshot) {
            SimSnapshot snap;
            a->saveState(snap);
            b->loadState(snap);
        } else {
            const std::string bytes = a->serialize();
            std::string err;
            if (bytes.empty()) { out.ok = false; out.problem = "this game module does not support save states"; return out; }
            if (!b->deserialize(bytes, &err)) { out.ok = false; out.problem = "save state did not load: " + err; return out; }
        }
        ++out.restores;
        const uint32_t stop = std::min(end, at + window);
        while (a->tick() < stop) {
            a->step(); b->step();
            ++out.divergence.comparedTicks;
            const uint64_t ca = a->checksum(), cb = b->checksum();
            if (ca == cb) { out.divergence.lastEqualTick = a->tick(); continue; }
            out.ok = false;
            out.restoredAt = at;
            auto& d = out.divergence;
            d.diverged = true; d.tick = a->tick(); d.checksumA = ca; d.checksumB = cb;
            if (d.lastEqualTick < at) d.lastEqualTick = at;
            const auto ra = captureDesync(*a, detail, false, true), rb = captureDesync(*b, detail, false, true);
            d.diff = diffDesync(ra, rb);
            d.hasDiff = true;
            return out;
        }
        // next restore point: `every` ticks after this one (A keeps running straight)
        const uint32_t next = std::min(end, at + every);
        while (a->tick() < next) a->step();
    }
    out.divergence.tick = a->tick();
    return out;
}

} // namespace aiverse::net::lockstep
