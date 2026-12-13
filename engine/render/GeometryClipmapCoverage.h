// Conservative, presentation-only hybrid coverage routing for a whole
// clipmap rectangle. Existing terrain/flat/volume/STRATA owners are unchanged.
// A partial tile or uncertified seam is NEVER replaced by this version.
#pragma once
#include "engine/render/GeometryClipmapDrawData.h"
#include <map>

namespace aiverse::render {

struct GeometryClipmapTileKey {
    int32_t x=0,z=0;
    auto operator<=>(const GeometryClipmapTileKey&)const=default;
};
enum class GeometryClipmapSurfaceKind:uint8_t {
    Unknown, Empty, Heightfield, FlatQuad, ClippedOrVolume, Strata, AuthoredMesh
};
enum class GeometryClipmapSide:uint8_t {West,East,North,South};

// A point on the EXISTING drawn fallback boundary, in absolute centimetres.
// Along = Z for W/E, X for N/S. Actual visual (not collision) heights,
// after the existing mesh's own edge stitching. Strict integer-profile
// certificates are optional; missing/uncertified boundaries fail closed.
struct GeometryClipmapBoundaryPoint {
    int64_t alongCm=0;
    int32_t heightCm=0;
};
struct GeometryClipmapCoverageTile {
    GeometryClipmapTileKey key{};
    GeometryClipmapSurfaceKind kind=GeometryClipmapSurfaceKind::Unknown;
    GeometryClipmapHeightStamp stamp{};
    bool ready=false;
    uint32_t triangles=0,drawCalls=0;
    std::array<std::span<const GeometryClipmapBoundaryPoint>,4> edges{};
};

enum class GeometryClipmapRouteMode:uint8_t {Disabled,Auto,PreferClipmap};
enum class GeometryClipmapRouteReason:uint8_t {
    Selected,Disabled,NoCompleteRoster,StaleHeight,Unaligned,TooManyTiles,
    MissingTile,ProtectedSurface,UnreadyTile,BoundaryMismatch,Cost
};
struct GeometryClipmapRouteSettings {
    GeometryClipmapRouteMode mode=GeometryClipmapRouteMode::Auto;
    uint32_t maxTiles=65536;
    // In Auto both counters must fit the measured fallback draw's geometry
    // envelope; no inferred GPU timings or game-specific thresholds.
    uint32_t maxTrianglePermille=1000;
    uint32_t maxDrawPermille=1000;
};
struct GeometryClipmapCoveragePlan {
    GeometryClipmapHeightWindow window{};
    uint64_t coverageVersion=0;
    int64_t tileSpanCm=0;
    GeometryClipmapRouteReason reason=GeometryClipmapRouteReason::Disabled;
    std::vector<GeometryClipmapTileKey> suppressed;
    uint64_t fallbackTriangles=0,fallbackDrawCalls=0;
    uint64_t clipmapTriangles=0,clipmapDrawCalls=0;
    bool selected()const noexcept{return reason==GeometryClipmapRouteReason::Selected;}
    bool suppresses(GeometryClipmapTileKey key)const {
        return selected()&&std::binary_search(suppressed.begin(),suppressed.end(),key);
    }
};

inline uint64_t geometryClipmapTriangleCount(const GeometryClipmapPlan& p) {
    validateGeometryClipmapQuarter(p.quarterCells);
    if(!p.count||p.count>kGeometryClipmapMaxLevels)
        throw std::invalid_argument("GeometryClipmap coverage count");
    const uint64_t q=p.quarterCells,m=4*q;
    const uint64_t centre=2*m*m-2*m; // removed odd outer-border vertices
    const uint64_t ring=centre-8*q*q;
    return centre+uint64_t(p.count-1)*ring;
}

namespace clipmap_coverage_detail {
constexpr int64_t maxHeightCm=1000000; // same as native Terra collision range
inline bool validHeight(int64_t h){return h>=-maxHeightCm&&h<=maxHeightCm;}
inline int64_t interpNumerator(int64_t a,int64_t b,int64_t lo,int64_t hi,int64_t x) {
    return a*(hi-x)+b*(x-lo);
}
inline bool validProfile(std::span<const GeometryClipmapBoundaryPoint> edge,
                         int64_t lo,int64_t hi) {
    if(edge.size()<2||edge.size()>1025||edge.front().alongCm!=lo||edge.back().alongCm!=hi)
        return false;
    for(size_t i=0;i<edge.size();++i)
        if(!validHeight(edge[i].heightCm)||(i&&edge[i].alongCm<=edge[i-1].alongCm))
            return false;
    return true;
}
inline bool knownCurrent(const GeometryClipmapCoverageTile& t,GeometryClipmapHeightStamp stamp) {
    return t.ready&&t.stamp==stamp&&t.kind!=GeometryClipmapSurfaceKind::Unknown;
}
}

// Check a complete exterior mesh edge against the clipmap's actual outer
// piecewise-linear boundary, including every breakpoint in either profile.
// All terms fit int64 under the validated 1e9 cm world and 1e6 cm height
// limits. Finer collinear subdivisions are allowed; mismatched height,
// missing endpoints, gaps or an omitted kink are rejected.
template<class Sample>
bool geometryClipmapBoundaryMatches(const GeometryClipmapLevel& outer,
        GeometryClipmapSide side,int64_t lo,int64_t hi,
        std::span<const GeometryClipmapBoundaryPoint> edge,Sample&& sample) {
    using namespace clipmap_coverage_detail;
    const bool vertical=side==GeometryClipmapSide::West||side==GeometryClipmapSide::East;
    if(side!=GeometryClipmapSide::West&&side!=GeometryClipmapSide::East&&
       side!=GeometryClipmapSide::North&&side!=GeometryClipmapSide::South)
        return false;
    if(outer.spacingCm<=0||outer.spacingCm>kGeometryClipmapLimitCm||
       outer.extentCm<=0||outer.extentCm>2*kGeometryClipmapLimitCm||
       outer.originXcm< -kGeometryClipmapLimitCm||outer.originZcm< -kGeometryClipmapLimitCm||
       outer.originXcm>kGeometryClipmapLimitCm-outer.extentCm||
       outer.originZcm>kGeometryClipmapLimitCm-outer.extentCm)
        return false;
    const int64_t start=vertical?outer.originZcm:outer.originXcm;
    const int64_t end=start+outer.extentCm,step=2*outer.spacingCm;
    if(lo<start||hi>end||lo>=hi||outer.extentCm%step||
       outer.extentCm/step>128||!validProfile(edge,lo,hi))
        return false;
    const int64_t fixed=vertical?
        outer.originXcm+(side==GeometryClipmapSide::East?outer.extentCm:0):
        outer.originZcm+(side==GeometryClipmapSide::South?outer.extentCm:0);
    const auto at=[&](int64_t t)->int64_t {
        return vertical?sample(fixed,t):sample(t,fixed);
    };
    for(const auto& v:edge) {
        const int64_t a=start+((v.alongCm-start)/step)*step;
        if(a==end) {
            const auto h=at(end);
            if(!validHeight(h)||h!=v.heightCm)return false;
        }else {
            const int64_t ha=at(a),hb=at(a+step);
            if(!validHeight(ha)||!validHeight(hb)||
               interpNumerator(ha,hb,a,a+step,v.alongCm)!=int64_t(v.heightCm)*step)
                return false;
        }
    }
    size_t i=1;
    for(int64_t knot=start+((lo-start)/step+1)*step;knot<hi;knot+=step) {
        while(i<edge.size()&&edge[i].alongCm<knot)++i;
        if(i==edge.size())return false;
        const auto& a=edge[i-1];const auto& b=edge[i];
        const int64_t h=at(knot);
        if(!validHeight(h)||
           interpNumerator(a.heightCm,b.heightCm,a.alongCm,b.alongCm,knot)!=
           h*(b.alongCm-a.alongCm))
            return false;
    }
    return true;
}

// The roster must include every occupied OR explicitly empty tile touching
// the full rectangle, including its one-tile exterior collar and corners.
// The same stamp/version must describe actual resident geometry and the
// authoritative sampler. No inferred occupancy from camera visibility.
// A Selected result is a CPU geometry/ownership certificate, not a GPU
// pass-parity certificate. The host still needs a matching live atlas lease
// and exclusive routing of every affected pass before suppressing meshes.
template<class Sample>
GeometryClipmapCoveragePlan planGeometryClipmapCoverage(
        const GeometryClipmapHeightWindow& window,GeometryClipmapHeightStamp current,
        uint64_t coverageVersion,int64_t tileSpanCm,
        std::span<const GeometryClipmapCoverageTile> roster,Sample&& sample,
        GeometryClipmapRouteSettings settings={}) {
    using namespace clipmap_coverage_detail;
    GeometryClipmapCoveragePlan out;
    out.window=window;out.coverageVersion=coverageVersion;out.tileSpanCm=tileSpanCm;
    const auto reject=[&](GeometryClipmapRouteReason reason) {
        out.reason=reason;out.suppressed.clear();return out;
    };
    if(settings.mode==GeometryClipmapRouteMode::Disabled)return out;
    if(settings.mode!=GeometryClipmapRouteMode::Auto&&settings.mode!=GeometryClipmapRouteMode::PreferClipmap)
        throw std::invalid_argument("GeometryClipmap route mode");
    if(!settings.maxTiles||settings.maxTiles>65536||
       !settings.maxTrianglePermille||settings.maxTrianglePermille>4000||
       !settings.maxDrawPermille||settings.maxDrawPermille>4000||
       tileSpanCm<1||tileSpanCm>409600)
        throw std::invalid_argument("GeometryClipmap coverage settings");
    if(!coverageVersion||roster.empty())return reject(GeometryClipmapRouteReason::NoCompleteRoster);
    if(roster.size()>65536)return reject(GeometryClipmapRouteReason::TooManyTiles);
    if(!current.epoch||window.stamp!=current)return reject(GeometryClipmapRouteReason::StaleHeight);
    const auto& p=window.plan;
    validateGeometryClipmapHeightPlan(p,kGeometryClipmapLimitCm);
    // Also enforce actual nested-ring topology and parent coverage.
    const std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(uint32_t i=0;i<p.count;++i)(void)makeGeometryClipmapDrawUniforms(p,i,identity,{},0);
    const auto& outer=p.levels[p.count-1];
    if(outer.originXcm%tileSpanCm||outer.originZcm%tileSpanCm||outer.extentCm%tileSpanCm)
        return reject(GeometryClipmapRouteReason::Unaligned);
    const int64_t n=outer.extentCm/tileSpanCm;
    if(n<=0||n>254||uint64_t(n)*n>settings.maxTiles)
        return reject(GeometryClipmapRouteReason::TooManyTiles);
    const int64_t x0=outer.originXcm/tileSpanCm,z0=outer.originZcm/tileSpanCm;
    const int64_t x1=x0+n,z1=z0+n; // exclusive
    // A one-tile collar must also fit in the supported world.
    if(outer.originXcm< -kGeometryClipmapLimitCm+tileSpanCm||
       outer.originZcm< -kGeometryClipmapLimitCm+tileSpanCm||
       outer.originXcm+outer.extentCm>kGeometryClipmapLimitCm-tileSpanCm||
       outer.originZcm+outer.extentCm>kGeometryClipmapLimitCm-tileSpanCm)
        return reject(GeometryClipmapRouteReason::Unaligned);
    std::map<GeometryClipmapTileKey,const GeometryClipmapCoverageTile*> lookup;
    for(const auto& t:roster)
        if(!lookup.emplace(t.key,&t).second)
            throw std::invalid_argument("GeometryClipmap duplicate coverage tile");
    const auto get=[&](int64_t x,int64_t z)->const GeometryClipmapCoverageTile* {
        auto it=lookup.find({int32_t(x),int32_t(z)});
        return it==lookup.end()?nullptr:it->second;
    };
    out.suppressed.reserve(size_t(n*n));
    for(int64_t x=x0;x<x1;++x)for(int64_t z=z0;z<z1;++z) {
        const auto* t=get(x,z);
        if(!t)return reject(GeometryClipmapRouteReason::MissingTile);
        if(t->kind!=GeometryClipmapSurfaceKind::Heightfield)
            return reject(GeometryClipmapRouteReason::ProtectedSurface);
        if(!knownCurrent(*t,current)||!t->triangles||!t->drawCalls)
            return reject(GeometryClipmapRouteReason::UnreadyTile);
        out.suppressed.push_back(t->key);
        out.fallbackTriangles+=t->triangles;out.fallbackDrawCalls+=t->drawCalls;
    }
    // Require explicit emptiness or a compatible actual visual boundary.
    // Unknown or absent collar tiles are not assumed to be empty.
    for(int64_t x=x0-1;x<=x1;++x)for(int64_t z=z0-1;z<=z1;++z) {
        const bool west=x<x0,east=x>=x1,north=z<z0,south=z>=z1;
        if(!west&&!east&&!north&&!south)continue;
        const auto* t=get(x,z);
        if(!t)return reject(GeometryClipmapRouteReason::MissingTile);
        if(!knownCurrent(*t,current))return reject(GeometryClipmapRouteReason::UnreadyTile);
        if(t->kind==GeometryClipmapSurfaceKind::Empty)continue;
        if((west||east)&&(north||south)) {
            // Diagonal contact: require the actual facing edge endpoint.
            const auto face=west?GeometryClipmapSide::East:GeometryClipmapSide::West;
            const auto edge=t->edges[size_t(face)];
            const int64_t lo=z*tileSpanCm,hi=lo+tileSpanCm;
            if(!validProfile(edge,lo,hi))
                return reject(GeometryClipmapRouteReason::BoundaryMismatch);
            const int64_t wx=(west?x0:x1)*tileSpanCm,wz=(north?z0:z1)*tileSpanCm;
            const auto h=sample(wx,wz);
            if(!validHeight(h)||(north?edge.back().heightCm:edge.front().heightCm)!=h)
                return reject(GeometryClipmapRouteReason::BoundaryMismatch);
        } else {
            const auto side=west?GeometryClipmapSide::West:east?GeometryClipmapSide::East:
                            north?GeometryClipmapSide::North:GeometryClipmapSide::South;
            const auto face=west?GeometryClipmapSide::East:east?GeometryClipmapSide::West:
                            north?GeometryClipmapSide::South:GeometryClipmapSide::North;
            const int64_t lo=(west||east?z:x)*tileSpanCm;
            if(!geometryClipmapBoundaryMatches(outer,side,lo,lo+tileSpanCm,t->edges[size_t(face)],sample))
                return reject(GeometryClipmapRouteReason::BoundaryMismatch);
        }
    }
    out.clipmapTriangles=geometryClipmapTriangleCount(p);
    out.clipmapDrawCalls=p.count;
    if(settings.mode==GeometryClipmapRouteMode::Auto&&
       (out.clipmapTriangles*1000>out.fallbackTriangles*settings.maxTrianglePermille||
        out.clipmapDrawCalls*1000>out.fallbackDrawCalls*settings.maxDrawPermille))
        return reject(GeometryClipmapRouteReason::Cost);
    // x,z traversal matches key comparison. No duplicate or partial coverage.
    out.reason=GeometryClipmapRouteReason::Selected;
    return out;
}

} // namespace aiverse::render
