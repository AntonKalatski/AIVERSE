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
    struct Entry { std::string name; uint64_t id = 0; uint64_t hash = 0; };
    int detail = 1;               // 1: coarse sections (systems, pools); 2: also one section per entity / element
    std::vector<Entry> entries;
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
        open_ = true;
    }
    // True in a sectioned pass: build dynamic section names only then (no allocation in normal checksums).
    bool sectioning() const { return sections_ != nullptr; }
    // Ends a sectioned pass: the last open section is written out.
    void finishSections() { if (sections_) closeSection(); }

    void bytes(const void* data, size_t n) {
        auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; ++i) { h_ ^= p[i]; h_ *= 0x100000001b3ull; }
    }
    // Feed integers byte-by-byte in little-endian order so the hash is endian-independent.
    void u64(uint64_t v) { for (int i = 0; i < 8; ++i) { uint8_t b = uint8_t(v >> (i * 8)); bytes(&b, 1); } }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) { uint8_t b = uint8_t(v >> (i * 8)); bytes(&b, 1); } }
    void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void fx(Fixed f) { i64(f.raw); }
    void fx(FloatReal f) { u64(f.bits()); }  // float numeric mode: IEEE bits, same-build checksums only
    template <class S> void v3(const BasicVec3<S>& v) { fx(v.x); fx(v.y); fx(v.z); }
    void str(std::string_view s) { u32(uint32_t(s.size())); bytes(s.data(), s.size()); }
    uint64_t value() const { return h_; }

private:
    static constexpr uint64_t kSeed = 0xcbf29ce484222325ull;
    void closeSection() {
        if (open_) sections_->entries.back().hash = h_;
        else if (h_ != kSeed) sections_->entries.push_back({"(start)", 0, h_});   // bytes before the first mark
        h_ = kSeed; open_ = false;
    }
    uint64_t h_ = kSeed;
    HashSections* sections_ = nullptr;
    bool open_ = false;
};

} // namespace aiverse
