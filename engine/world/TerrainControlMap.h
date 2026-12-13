// Game-independent terrain material authoring data. No physics/navigation
// holes, ECS simulation, GPU handles or camera-dependent state in this owner.
// Existing authored splat maps remain a separate legacy presentation path.
#pragma once
#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::terrain {

inline constexpr int64_t kTerrainControlWorldLimitCm=1000000000;
inline constexpr size_t kTerrainControlMaxOverrides=1048576;
inline constexpr size_t kTerrainControlMaxStroke=65536;
inline constexpr uint32_t kTerrainControlValidMask=0x03ffffffu;
inline constexpr uint32_t kTerrainControlVersion=1;

// 5+5+8+4+3+1 bits, six reserved bits MUST be zero in schema 1.
// Slots are stable palette IDs, never transient texture array layer numbers.
struct TerrainControlFields {
    uint8_t base=0,overlay=0,blend=0,rotation=0,scale=3;
    bool noDetile=false;
    bool operator==(const TerrainControlFields&)const=default;
};
inline uint32_t packTerrainControl(TerrainControlFields f) {
    if(f.base>31||f.overlay>31||f.rotation>15||f.scale>7)
        throw std::invalid_argument("TerrainControl invalid field");
    return uint32_t(f.base)|(uint32_t(f.overlay)<<5)|(uint32_t(f.blend)<<10)|
           (uint32_t(f.rotation)<<18)|(uint32_t(f.scale)<<22)|(uint32_t(f.noDetile)<<25);
}
inline TerrainControlFields unpackTerrainControl(uint32_t word) {
    if(word&~kTerrainControlValidMask)throw std::invalid_argument("TerrainControl reserved bits");
    return {uint8_t(word&31u),uint8_t((word>>5)&31u),uint8_t((word>>10)&255u),
            uint8_t((word>>18)&15u),uint8_t((word>>22)&7u),bool((word>>25)&1u)};
}
// Explicit little-endian bytes: independent of CPU endian; RGBA8 linear,
// nearest integer texel lookup, never sRGB/filter/mipmap or float bit-cast.
inline std::array<uint8_t,4> terrainControlBytes(uint32_t word) {
    (void)unpackTerrainControl(word);
    return {uint8_t(word),uint8_t(word>>8),uint8_t(word>>16),uint8_t(word>>24)};
}
inline uint32_t terrainControlWord(std::array<uint8_t,4> bytes) {
    const uint32_t word=uint32_t(bytes[0])|(uint32_t(bytes[1])<<8)|
                        (uint32_t(bytes[2])<<16)|(uint32_t(bytes[3])<<24);
    (void)unpackTerrainControl(word);return word;
}

// Material assets keep their existing content/package identifiers. An
// immutable palette slot can refer to an existing PBR material package or
// project resource. Runtime texture resolution is a separate render adapter.
struct TerrainMaterialSlot {
    std::string materialAsset;
    uint32_t repeatCm=100; // world centimetres per repeat at neutral scale
    // Colour/AO/normal/roughness use the sub-tile stochastic lattice
    // (engine/render/StochasticTileSampling.h) instead of the 4-tile detile,
    // removing the tile-period response of sediment/gravel/sand maps. Height
    // keeps the legacy taps (relief, displacement and CPU queries agree).
    // Cells with the control noDetile bit keep the plain repeat.
    bool stochasticTiling=false;
    bool operator==(const TerrainMaterialSlot&)const=default;
};
using TerrainMaterialPalette=std::array<std::optional<TerrainMaterialSlot>,32>;

inline void validateTerrainMaterialPalette(const TerrainMaterialPalette& palette) {
    for(const auto& s:palette)if(s) {
        if(s->materialAsset.empty()||s->materialAsset.size()>1024||
           s->materialAsset.find('\0')!=std::string::npos||
           !s->repeatCm||s->repeatCm>1000000)
            throw std::invalid_argument("TerrainControl invalid material slot");
    }
}
inline void validateTerrainControlWord(uint32_t word,const TerrainMaterialPalette& palette) {
    const auto f=unpackTerrainControl(word);
    if(!palette[f.base]||!palette[f.overlay])
        throw std::invalid_argument("TerrainControl unresolved palette slot");
}

struct TerrainControlCell {
    int32_t x=0,z=0;
    auto operator<=>(const TerrainControlCell&)const=default;
};
inline int64_t terrainControlFloorDiv(int64_t a,int64_t b) {
    return a/b-(a%b<0?1:0);
}
inline uint32_t terrainControlMod(int64_t a,uint32_t b) {
    const auto r=a%int64_t(b);return uint32_t(r<0?r+b:r);
}
struct TerrainControlStamp {
    uint64_t epoch=0,revision=0;
    bool operator==(const TerrainControlStamp&)const=default;
};
struct TerrainControlRect {
    int32_t minX=0,minZ=0,maxX=0,maxZ=0; // inclusive grid cells
    bool contains(int32_t x,int32_t z)const noexcept {
        return x>=minX&&x<=maxX&&z>=minZ&&z<=maxZ;
    }
};
struct TerrainControlEdit {
    TerrainControlCell cell{};
    uint32_t before=0,after=0;
    bool operator==(const TerrainControlEdit&)const=default;
};
struct TerrainControlChange {
    TerrainControlStamp before{},after{};
    std::vector<TerrainControlEdit> edits;
    std::optional<TerrainControlRect> dirty;
};
struct TerrainControlSnapshot {
    uint32_t version=kTerrainControlVersion,spacingCm=0,defaultWord=0;
    TerrainMaterialPalette palette;
    uint64_t revision=0;
    std::vector<std::pair<TerrainControlCell,uint32_t>> overrides;
};

class TerrainControlMap final {
public:
    TerrainControlMap(uint32_t spacingCm,TerrainMaterialPalette palette,uint32_t defaultWord)
        : spacingCm_(spacingCm),palette_(std::move(palette)),defaultWord_(defaultWord) {
        if(spacingCm_<10||spacingCm_>100000)
            throw std::invalid_argument("TerrainControl grid spacing");
        validateTerrainMaterialPalette(palette_);
        validateTerrainControlWord(defaultWord_,palette_);
    }
    TerrainControlMap(const TerrainControlMap&)=delete;
    TerrainControlMap& operator=(const TerrainControlMap&)=delete;

    uint32_t spacingCm()const noexcept{return spacingCm_;}
    uint32_t defaultWord()const noexcept{return defaultWord_;}
    TerrainControlStamp stamp()const noexcept{return stamp_;}
    const TerrainMaterialPalette& palette()const noexcept{return palette_;}
    size_t overrideCount()const noexcept{return cells_.size();}
    // Immutable until the next owner-thread edit/restore.
    const std::optional<TerrainControlChange>& lastChange()const noexcept{return last_;}

    bool validCell(TerrainControlCell c)const noexcept {
        const auto lo=terrainControlFloorDiv(-kTerrainControlWorldLimitCm,spacingCm_);
        const auto hi=terrainControlFloorDiv(kTerrainControlWorldLimitCm-1,spacingCm_);
        return c.x>=lo&&c.x<=hi&&c.z>=lo&&c.z<=hi;
    }
    TerrainControlCell cellAt(int64_t xCm,int64_t zCm)const {
        if(xCm< -kTerrainControlWorldLimitCm||xCm>=kTerrainControlWorldLimitCm||
           zCm< -kTerrainControlWorldLimitCm||zCm>=kTerrainControlWorldLimitCm)
            throw std::out_of_range("TerrainControl world extent");
        return {int32_t(terrainControlFloorDiv(xCm,spacingCm_)),
                int32_t(terrainControlFloorDiv(zCm,spacingCm_))};
    }
    uint32_t wordAt(TerrainControlCell cell)const {
        if(!validCell(cell))throw std::out_of_range("TerrainControl cell extent");
        const auto it=cells_.find(cell);return it==cells_.end()?defaultWord_:it->second;
    }
    uint32_t sampleCm(int64_t x,int64_t z)const{return wordAt(cellAt(x,z));}

    // Read-only deterministic iteration at the same owner-thread barrier as
    // the source stamp. Visitors must not edit/restore the map or retain
    // references to its nodes. No copy of the authoritative sparse map.
    template<class Visitor>
    void visitOverrides(Visitor&& visit)const {
        for(const auto& [cell,word]:cells_)visit(cell,word);
    }

    // One edit transaction/undo/replay. No duplicate cells or stale before
    // values. Validate and allocate before commit. No-op edits do not change
    // the revision or invalidate observers. Sorted change records are stable.
    TerrainControlChange apply(std::span<const TerrainControlEdit> edits,TerrainControlStamp expected) {
        if(expected!=stamp_||edits.size()>kTerrainControlMaxStroke)
            throw std::invalid_argument("TerrainControl stale or oversized transaction");
        TerrainControlChange change{stamp_,stamp_,{},{}};
        change.edits.assign(edits.begin(),edits.end());
        std::sort(change.edits.begin(),change.edits.end(),[](const auto& a,const auto& b){return a.cell<b.cell;});
        for(size_t i=0;i<change.edits.size();++i) {
            const auto& e=change.edits[i];
            if((i&&change.edits[i-1].cell==e.cell)||wordAt(e.cell)!=e.before)
                throw std::invalid_argument("TerrainControl duplicate/conflicting edit");
            validateTerrainControlWord(e.after,palette_);
        }
        std::erase_if(change.edits,[](const auto& e){return e.before==e.after;});
        if(change.edits.empty())return change;
        if(stamp_.revision==std::numeric_limits<uint64_t>::max())
            throw std::overflow_error("TerrainControl revision exhausted");
        // Stage only changed non-default nodes, not a second full world map.
        // std::map node merge with identical allocator and nonthrowing key
        // comparison commits without further allocations.
        std::map<TerrainControlCell,uint32_t> staged;
        size_t nextCount=cells_.size();
        for(const auto& e:change.edits) {
            if(e.before==defaultWord_)++nextCount;
            if(e.after==defaultWord_)--nextCount;
            else staged.emplace(e.cell,e.after);
            if(!change.dirty)change.dirty=TerrainControlRect{e.cell.x,e.cell.z,e.cell.x,e.cell.z};
            else {
                auto& d=*change.dirty;
                d.minX=std::min(d.minX,e.cell.x);d.minZ=std::min(d.minZ,e.cell.z);
                d.maxX=std::max(d.maxX,e.cell.x);d.maxZ=std::max(d.maxZ,e.cell.z);
            }
        }
        if(nextCount>kTerrainControlMaxOverrides)throw std::length_error("TerrainControl sparse budget");
        change.after.revision++;
        auto retained=change; // all potentially throwing allocation before mutation
        for(const auto& e:change.edits)cells_.erase(e.cell);
        cells_.merge(staged);
        stamp_=change.after;last_=std::move(retained);
        return change;
    }

    TerrainControlSnapshot snapshot()const {
        TerrainControlSnapshot out;
        out.spacingCm=spacingCm_;out.defaultWord=defaultWord_;out.palette=palette_;
        out.revision=stamp_.revision;out.overrides.assign(cells_.begin(),cells_.end());
        return out;
    }
    // Same immutable configuration only. Restore/rollback always changes
    // epoch even if the numeric revision matches; atlas caches refresh.
    void restore(const TerrainControlSnapshot& s) {
        if(s.version!=kTerrainControlVersion||s.spacingCm!=spacingCm_||
           s.defaultWord!=defaultWord_||s.palette!=palette_||
           s.overrides.size()>kTerrainControlMaxOverrides||
           stamp_.epoch==std::numeric_limits<uint64_t>::max())
            throw std::invalid_argument("TerrainControl incompatible snapshot");
        std::map<TerrainControlCell,uint32_t> next;
        for(const auto& [cell,word]:s.overrides) {
            if(!validCell(cell)||word==defaultWord_||!next.emplace(cell,word).second)
                throw std::invalid_argument("TerrainControl malformed snapshot");
            validateTerrainControlWord(word,palette_);
        }
        cells_.swap(next);stamp_={stamp_.epoch+1,s.revision};last_.reset();
    }
private:
    uint32_t spacingCm_;
    TerrainMaterialPalette palette_;
    uint32_t defaultWord_;
    TerrainControlStamp stamp_{1,0};
    std::map<TerrainControlCell,uint32_t> cells_;
    std::optional<TerrainControlChange> last_;
};
} // namespace aiverse::terrain
