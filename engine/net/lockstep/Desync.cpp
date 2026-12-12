#include "Desync.h"
#include <algorithm>
#include <bit>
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
    // v2: per-entry mark levels, then values (empty unless captured)
    w.u32(uint32_t(sections.entries.size()));
    for (auto& e : sections.entries) w.u8(e.level);
    w.u32(sections.captureValues ? 1u : 0u);
    if (sections.captureValues) {
        w.u32(uint32_t(sections.labels.size()));
        for (auto& l : sections.labels) w.str(l);
        for (auto& e : sections.entries) {
            w.u32(uint32_t(e.values.size()));
            for (auto& v : e.values) { w.u8(uint8_t(v.kind)); w.u32(v.label); w.u64(v.bits); w.u64(std::bit_cast<uint64_t>(v.num)); }
        }
    }
    return std::string(reinterpret_cast<const char*>(w.buf.data()), w.buf.size());
}

bool DesyncReport::decode(const std::string& bytes, std::string* err) {
    ByteReader r(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (r.u32() != kMagic) { if (err) *err = "not a desync report"; return false; }
    const uint32_t version = r.u32();
    if (version < 1 || version > kVersion) { if (err) *err = "unsupported desync report version"; return false; }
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
    if (version >= 2) {
        const uint32_t nlevels = r.u32();
        if (!r.ok() || nlevels != sections.entries.size()) { if (err) *err = "corrupt desync report"; return false; }
        for (auto& e : sections.entries) e.level = r.u8();
    }
    if (version >= 2 && r.u32() == 1u && r.ok()) {
        sections.captureValues = true;
        const uint32_t nl = r.u32();
        if (nl == 0 || nl > 0xffffu) { if (err) *err = "corrupt desync report"; return false; }
        sections.labels.clear();
        for (uint32_t i = 0; i < nl && r.ok(); ++i) sections.labels.push_back(r.str());
        for (auto& e : sections.entries) {
            const uint32_t nv = r.u32();
            if (!r.ok() || nv > 50'000'000u) { if (err) *err = "corrupt desync report"; return false; }
            e.values.reserve(nv);
            for (uint32_t i = 0; i < nv && r.ok(); ++i) {
                HashSections::Value v;
                v.kind = char(r.u8()); const uint32_t label = r.u32(); v.bits = r.u64(); v.num = std::bit_cast<double>(r.u64());
                if (label >= nl) { if (err) *err = "corrupt desync report"; return false; }
                v.label = uint16_t(label);
                e.values.push_back(v);
            }
        }
    }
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

DesyncReport captureDesync(Simulation& sim, int detail, bool keepState, bool withValues) {
    DesyncReport r;
    r.tick = sim.tick();
    r.checksum = sim.checksum();
    r.seed = sim.config().seed;
    r.sections = sim.checksumSections(detail, withValues);
    if (keepState) r.state = sim.serialize();
    return r;
}

bool captureDesyncFromReplay(const Replay& rep, uint32_t tick, const SimFactory& make, DesyncReport& out, int detail,
                             bool keepState, std::string* err, bool withValues) {
    if (!rep.playableHere(err)) return false;
    std::unique_ptr<Simulation> sim;
    try { sim = make(rep); } catch (const std::exception& e) { if (err) *err = e.what(); return false; }
    if (!sim) { if (err) *err = "cannot build the simulation for this replay"; return false; }
    for (auto& c : rep.commands) sim->submit(c);
    const uint32_t target = std::min(tick, rep.endTick);
    while (sim->tick() < target) sim->step();
    out = captureDesync(*sim, detail, keepState, withValues);
    out.dataHash = rep.dataHash;
    out.seed = rep.seed;
    return true;
}

namespace {
SectionDiff sectionDiff(SectionDiff::Kind kind, const std::string& name, uint64_t id, uint64_t hashA, uint64_t hashB) {
    SectionDiff x;
    x.kind = kind; x.name = name; x.id = id; x.hashA = hashA; x.hashB = hashB;
    return x;
}

// The first primitive that differs between two captured versions of one section (kind, bits or its label).
void firstValueDiff(SectionDiff& x, const HashSections::Entry& ea, const HashSections& sa, const HashSections::Entry& eb,
                    const HashSections& sb) {
    x.valuesA = uint32_t(ea.values.size()); x.valuesB = uint32_t(eb.values.size());
    const auto labelOf = [](const HashSections& s, uint16_t i) -> const std::string& { static const std::string none; return i < s.labels.size() ? s.labels[i] : none; };
    const size_t n = std::max(ea.values.size(), eb.values.size());
    for (size_t i = 0; i < n; ++i) {
        const bool inA = i < ea.values.size(), inB = i < eb.values.size();
        if (inA && inB) {
            const auto &va = ea.values[i], &vb = eb.values[i];
            if (va.kind == vb.kind && va.bits == vb.bits && labelOf(sa, va.label) == labelOf(sb, vb.label)) continue;
        }
        x.hasValue = true; x.valueIndex = uint32_t(i);
        if (inA) x.valueA = ea.values[i];
        if (inB) x.valueB = eb.values[i];
        x.label = inA ? labelOf(sa, ea.values[i].label) : labelOf(sb, eb.values[i].label);
        return;
    }
}
} // namespace

std::string formatHashValue(const HashSections::Value& v) {
    char buf[64];
    switch (v.kind) {
        case 'x': case 'd': std::snprintf(buf, sizeof buf, "%.6g", v.num); break;
        case 'i': std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(int64_t(v.bits))); break;
        case 's': std::snprintf(buf, sizeof buf, "str[%.0f]#%08llx", v.num, static_cast<unsigned long long>(v.bits & 0xffffffffull)); break;
        case 'b': std::snprintf(buf, sizeof buf, "bytes[%.0f]#%08llx", v.num, static_cast<unsigned long long>(v.bits & 0xffffffffull)); break;
        default: std::snprintf(buf, sizeof buf, "%llu", static_cast<unsigned long long>(v.bits)); break;
    }
    return buf;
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
    std::map<Key, const HashSections::Entry*> bEntry;
    std::map<std::pair<std::string, uint64_t>, uint32_t> seen;
    std::vector<Key> bOrder;
    for (auto& e : b.sections.entries) {
        Key k{{e.name, e.id}, seen[{e.name, e.id}]++};
        bHash[k] = e.hash; bEntry[k] = &e; bOrder.push_back(k);
    }
    seen.clear();
    std::map<Key, bool> matched;
    for (auto& e : a.sections.entries) {
        Key k{{e.name, e.id}, seen[{e.name, e.id}]++};
        auto it = bHash.find(k);
        if (it == bHash.end()) { d.sections.push_back(sectionDiff(SectionDiff::Kind::OnlyA, e.name, e.id, e.hash, 0)); continue; }
        matched[k] = true;
        if (it->second != e.hash) {
            SectionDiff x = sectionDiff(SectionDiff::Kind::Changed, e.name, e.id, e.hash, it->second);
            if (a.sections.captureValues && b.sections.captureValues) firstValueDiff(x, e, a.sections, *bEntry[k], b.sections);
            d.sections.push_back(std::move(x));
        }
    }
    for (auto& k : bOrder)
        if (!matched.count(k)) d.sections.push_back(sectionDiff(SectionDiff::Kind::OnlyB, k.first.first, k.first.second, 0, bHash[k]));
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
        if (x.hasValue) {
            const bool inA = x.valueIndex < x.valuesA, inB = x.valueIndex < x.valuesB;
            std::snprintf(line, sizeof line, "            %s value %u: %s vs %s\n", x.label.empty() ? "-" : x.label.c_str(), x.valueIndex,
                          inA ? formatHashValue(x.valueA).c_str() : "(none)", inB ? formatHashValue(x.valueB).c_str() : "(none)");
            s += line;
        }
    }
    return s;
}

} // namespace aiverse::net::lockstep
