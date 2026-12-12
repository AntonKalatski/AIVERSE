// Incremental 64-bit FNV-1a used for simulation checksums (desync detection, replay verification).
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include "Fixed.h"

namespace aiverse {

// Per-section hashes of one checksum pass (desync diagnosis, engine/net/lockstep). Each entry hashes only the bytes
// fed since the previous section mark, so two machines' lists differ exactly in the sections whose state differs.
struct HashSections {
    // One primitive fed to the hash in a value-capturing pass (time-travel debugger, docs/time-travel.md).
    // kind: 'u' u32/u64, 'i' i32/i64, 'x' fixed point, 'd' float numeric mode, 's' string (bits = its FNV hash),
    // 'b' raw bytes (bits = their FNV hash, num = length). label indexes `labels` (0 = none): the component or
    // part named by the last Hasher::label() inside the section.
    struct Value { char kind = 'u'; uint16_t label = 0; uint64_t bits = 0; double num = 0; };
    // level: the detail of the mark (2 = one entry per entity / element, so `id` names it even when it is 0).
    struct Entry { std::string name; uint64_t id = 0; uint64_t hash = 0; std::vector<Value> values = {}; uint8_t level = 1; };
    int detail = 1;               // 1: coarse sections (systems, pools); 2: also one section per entity / element
    bool captureValues = false;   // also record every primitive per section (costly; diagnosis only)
    std::vector<Entry> entries;
    std::vector<std::string> labels{std::string()};   // labels[0] = "" (no label)
};

class Hasher {
public:
    Hasher() = default;
    // Sectioned pass: section() closes the running section into `out` and starts the next one from the FNV seed.
    // value() is then NOT the normal checksum; use it only for diagnosis.
    explicit Hasher(HashSections& out) : sections_(&out) {}

    // Marks the start of a named part of the state. A no-op in a normal pass, so checksums never change.
    // detail 2 marks (per entity) are recorded only when the collector asks for them.
    void section(std::string_view name, uint64_t id = 0, int detail = 1) {
        if (!sections_ || detail > sections_->detail) return;
        closeSection();
        sections_->entries.push_back({std::string(name), id, 0});
        sections_->entries.back().level = uint8_t(detail < 1 ? 1 : detail > 255 ? 255 : detail);
        open_ = true;
    }
    // Names the component / part whose primitives follow, inside the current section. Never changes a hash; recorded
    // only in a value-capturing pass, so a normal checksum pays one branch.
    void label(std::string_view name) {
        if (!sections_ || !sections_->captureValues) return;
        auto& l = sections_->labels;
        for (size_t i = 0; i < l.size(); ++i) if (l[i] == name) { label_ = uint16_t(i); return; }
        if (l.size() >= 0xffff) return;
        label_ = uint16_t(l.size());
        l.emplace_back(name);
    }
    // True in a sectioned pass: build dynamic section names only then (no allocation in normal checksums).
    bool sectioning() const { return sections_ != nullptr; }
    // Ends a sectioned pass: the last open section is written out.
    void finishSections() { if (sections_) closeSection(); }

    void bytes(const void* data, size_t n) {
        if (capturing()) { uint64_t c = kSeed; auto* p = static_cast<const uint8_t*>(data); for (size_t i = 0; i < n; ++i) { c ^= p[i]; c *= 0x100000001b3ull; } record('b', c, double(n)); }
        feed(data, n);
    }
    // Feed integers byte-by-byte in little-endian order so the hash is endian-independent.
    void u64(uint64_t v) { if (capturing()) record('u', v, double(v)); feed64(v); }
    void u32(uint32_t v) { if (capturing()) record('u', v, double(v)); feed32(v); }
    void i64(int64_t v) { if (capturing()) record('i', uint64_t(v), double(v)); feed64(static_cast<uint64_t>(v)); }
    void i32(int32_t v) { if (capturing()) record('i', uint64_t(int64_t(v)), double(v)); feed32(static_cast<uint32_t>(v)); }
    void fx(Fixed f) { if (capturing()) record('x', f.bits(), f.toDouble()); feed64(f.bits()); }
    void fx(FloatReal f) { if (capturing()) record('d', f.bits(), f.toDouble()); feed64(f.bits()); }  // float numeric mode: IEEE bits, same-build checksums only
    template <class S> void v3(const BasicVec3<S>& v) { fx(v.x); fx(v.y); fx(v.z); }
    void str(std::string_view s) {
        if (capturing()) { uint64_t c = kSeed; for (unsigned char ch : s) { c ^= ch; c *= 0x100000001b3ull; } record('s', c, double(s.size())); }
        feed32(uint32_t(s.size())); feed(s.data(), s.size());
    }
    uint64_t value() const { return h_; }

private:
    static constexpr uint64_t kSeed = 0xcbf29ce484222325ull;
    void feed(const void* data, size_t n) {
        auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; ++i) { h_ ^= p[i]; h_ *= 0x100000001b3ull; }
    }
    void feed64(uint64_t v) { for (int i = 0; i < 8; ++i) { uint8_t b = uint8_t(v >> (i * 8)); feed(&b, 1); } }
    void feed32(uint32_t v) { for (int i = 0; i < 4; ++i) { uint8_t b = uint8_t(v >> (i * 8)); feed(&b, 1); } }
    bool capturing() const { return sections_ && sections_->captureValues; }
    void record(char kind, uint64_t bits, double num) {
        auto& dst = open_ ? sections_->entries.back().values : pending_;
        dst.push_back({kind, label_, bits, num});
    }
    void closeSection() {
        if (open_) sections_->entries.back().hash = h_;
        else if (h_ != kSeed) {   // bytes before the first mark
            sections_->entries.push_back({"(start)", 0, h_});
            sections_->entries.back().values = std::move(pending_);
        }
        pending_.clear();
        h_ = kSeed; open_ = false; label_ = 0;
    }
    uint64_t h_ = kSeed;
    HashSections* sections_ = nullptr;
    bool open_ = false;
    uint16_t label_ = 0;
    std::vector<HashSections::Value> pending_;
};

} // namespace aiverse
