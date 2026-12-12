#include "Desync.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <utility>
#include "../../sim/Simulation.h"

namespace aiverse::net::lockstep {

std::string DesyncReport::encode() const {
    ByteWriter w;
    w.u32(kMagic); w.u32(kVersion);
    w.u32(tick); w.u64(checksum); w.u64(dataHash); w.u64(seed);
    w.str(buildId); w.str(label);
    w.u32(uint32_t(sections.detail));
    w.u32(uint32_t(sections.entries.size()));
    for (auto& e : sections.entries) { w.str(e.name); w.u64(e.id); w.u64(e.hash); }
    w.str(state);
    return std::string(reinterpret_cast<const char*>(w.buf.data()), w.buf.size());
}

bool DesyncReport::decode(const std::string& bytes, std::string* err) {
    ByteReader r(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (r.u32() != kMagic) { if (err) *err = "not a desync report"; return false; }
    if (r.u32() != kVersion) { if (err) *err = "unsupported desync report version"; return false; }
    tick = r.u32(); checksum = r.u64(); dataHash = r.u64(); seed = r.u64();
    buildId = r.str(); label = r.str();
    sections = HashSections{};
    sections.detail = int(r.u32());
    const uint32_t n = r.u32();
    if (n > 50'000'000u) { if (err) *err = "corrupt desync report"; return false; }
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        HashSections::Entry e;
        e.name = r.str(); e.id = r.u64(); e.hash = r.u64();
        sections.entries.push_back(std::move(e));
    }
    state = r.str();
    if (!r.ok()) { if (err) *err = "truncated desync report"; return false; }
    return true;
}

bool DesyncReport::save(const std::string& path) const {
    const auto bytes = encode();
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(f);
}

bool DesyncReport::load(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot open desync report"; return false; }
    return decode(std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()), err);
}

DesyncReport captureDesync(Simulation& sim, int detail, bool keepState) {
    DesyncReport r;
    r.tick = sim.tick();
    r.checksum = sim.checksum();
    r.seed = sim.config().seed;
    r.sections = sim.checksumSections(detail);
    if (keepState) r.state = sim.serialize();
    return r;
}

bool captureDesyncFromReplay(const Replay& rep, uint32_t tick, const SimFactory& make, DesyncReport& out, int detail,
                             bool keepState, std::string* err) {
    if (!rep.playableHere(err)) return false;
    std::unique_ptr<Simulation> sim;
    try { sim = make(rep); } catch (const std::exception& e) { if (err) *err = e.what(); return false; }
    if (!sim) { if (err) *err = "cannot build the simulation for this replay"; return false; }
    for (auto& c : rep.commands) sim->submit(c);
    const uint32_t target = std::min(tick, rep.endTick);
    while (sim->tick() < target) sim->step();
    out = captureDesync(*sim, detail, keepState);
    out.dataHash = rep.dataHash;
    out.seed = rep.seed;
    return true;
}

DesyncDiff diffDesync(const DesyncReport& a, const DesyncReport& b) {
    DesyncDiff d;
    if (a.tick != b.tick) { d.comparable = false; d.problem = "reports are for different ticks"; }
    else if (a.dataHash != b.dataHash) { d.comparable = false; d.problem = "reports are for different game data"; }
    else if (a.seed != b.seed) { d.comparable = false; d.problem = "reports are for different match seeds"; }
    d.checksumsDiffer = a.checksum != b.checksum;
    // Key = (name, id, occurrence): repeated marks with the same name and id keep their order.
    using Key = std::pair<std::pair<std::string, uint64_t>, uint32_t>;
    std::map<Key, uint64_t> bHash;
    std::map<std::pair<std::string, uint64_t>, uint32_t> seen;
    std::vector<Key> bOrder;
    for (auto& e : b.sections.entries) {
        Key k{{e.name, e.id}, seen[{e.name, e.id}]++};
        bHash[k] = e.hash; bOrder.push_back(k);
    }
    seen.clear();
    std::map<Key, bool> matched;
    for (auto& e : a.sections.entries) {
        Key k{{e.name, e.id}, seen[{e.name, e.id}]++};
        auto it = bHash.find(k);
        if (it == bHash.end()) { d.sections.push_back({SectionDiff::Kind::OnlyA, e.name, e.id, e.hash, 0}); continue; }
        matched[k] = true;
        if (it->second != e.hash) d.sections.push_back({SectionDiff::Kind::Changed, e.name, e.id, e.hash, it->second});
    }
    for (auto& k : bOrder)
        if (!matched.count(k)) d.sections.push_back({SectionDiff::Kind::OnlyB, k.first.first, k.first.second, 0, bHash[k]});
    return d;
}

std::string formatDesyncDiff(const DesyncDiff& d, size_t limit) {
    std::string s;
    char line[256];
    if (!d.comparable) s += "not comparable: " + d.problem + "\n";
    if (d.sections.empty()) {
        s += d.checksumsDiffer ? "checksums differ but no section does (state outside the sectioned pass)\n"
                               : "no difference\n";
        return s;
    }
    std::snprintf(line, sizeof line, "%zu section(s) differ (in hashing order):\n", d.sections.size());
    s += line;
    size_t shown = 0;
    for (auto& x : d.sections) {
        if (shown++ == limit) { s += "...\n"; break; }
        const char* kind = x.kind == SectionDiff::Kind::Changed ? "changed" : x.kind == SectionDiff::Kind::OnlyA ? "only in A" : "only in B";
        if (x.id) std::snprintf(line, sizeof line, "  %-9s %s #%llx\n", kind, x.name.c_str(), static_cast<unsigned long long>(x.id));
        else std::snprintf(line, sizeof line, "  %-9s %s\n", kind, x.name.c_str());
        s += line;
    }
    return s;
}

} // namespace aiverse::net::lockstep
