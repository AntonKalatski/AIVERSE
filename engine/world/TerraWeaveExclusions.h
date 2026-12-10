// TerraWeave CPU foliage exclusion geometry shared by every AIVERSE genre.
// The authoring/collision host converts roads, buildings and water outlines
// into immutable masks; no RTS/FPS-specific dependencies or GPU work.
#pragma once

#include "engine/world/TerraWeave.h"
#include "engine/spatial/BudgetedPointBuckets.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <stdexcept>
#include <vector>

namespace aiverse::terraweave {

struct MaskPointCm {
    int64_t x = 0, z = 0;
};

struct BufferedRoadCm {
    MaskPointCm a{}, b{};
    int32_t halfWidthCm = 150;
};

struct ExclusionPolygonCm {
    // Simple closed polygon. First/last point need not be repeated.
    // Also covers rotated building footprints and irregular water bodies.
    std::vector<MaskPointCm> vertices;
};

class FoliageExclusionMask {
public:
    void addBuilding(RectCm rect) {
        validateRect(rect);
        // RectCm is half-open; the shared integer cell index is inclusive.
        // Retain the old 256-reference per-building limit. Aggregate
        // postings use a bounded fallback rather than silently dropping masks.
        buildings_.push_back(rect);
        buildingIndex_.append({rect.minX,rect.minZ},{rect.maxX-1,rect.maxZ-1});
    }
    void addRoad(BufferedRoadCm road) {
        validate(road.a); validate(road.b);
        if (road.halfWidthCm < 0 || road.halfWidthCm > 100000)
            throw std::invalid_argument("TerraWeave road clearance");
        roads_.push_back(road);
        // Integer coordinates with the supported extent keep projection
        // rounding below one centimetre even on double-only long double.
        const int64_t r=int64_t(road.halfWidthCm)+1;
        roadIndex_.append({std::min(road.a.x,road.b.x)-r,std::min(road.a.z,road.b.z)-r},
                          {std::max(road.a.x,road.b.x)+r,std::max(road.a.z,road.b.z)+r});
    }
    void addWater(ExclusionPolygonCm water) {
        addPolygon(std::move(water), water_,waterIndex_);
    }
    void addFootprint(ExclusionPolygonCm building) {
        addPolygon(std::move(building), footprints_,footprintIndex_);
    }

    bool excludes(int64_t x, int64_t z) const {
        validate({x, z});
        if(buildingIndex_.anyCandidate({x,z},[&](size_t i){
            return buildings_[i].contains(x,z);
        }))return true;
        if(waterIndex_.anyCandidate({x,z},[&](size_t i){return insidePolygon(water_[i].vertices,x,z);}))return true;
        if(footprintIndex_.anyCandidate({x,z},[&](size_t i){return insidePolygon(footprints_[i].vertices,x,z);}))return true;
        if(roadIndex_.anyCandidate({x,z},[&](size_t i){return insideRoad(roads_[i],x,z);}))return true;
        return false;
    }
    size_t shapeCount() const {
        return buildings_.size() + roads_.size() +
               water_.size() + footprints_.size();
    }
private:
    static constexpr int64_t kBucketCm = 6400;
    static void validate(MaskPointCm p) {
        if (p.x < -kWorldLimitCm || p.x > kWorldLimitCm ||
            p.z < -kWorldLimitCm || p.z > kWorldLimitCm)
            throw std::out_of_range("TerraWeave exclusion coordinates");
    }
    static void validateRect(RectCm rect) {
        validate({rect.minX, rect.minZ});
        validate({rect.maxX, rect.maxZ});
        if (rect.maxX <= rect.minX || rect.maxZ <= rect.minZ)
            throw std::invalid_argument("TerraWeave empty building exclusion");
    }
    static void addPolygon(ExclusionPolygonCm p, std::vector<ExclusionPolygonCm>& out,
                           spatial::BudgetedPointBuckets<2>& index) {
        if (p.vertices.size() < 3 || p.vertices.size() > 128)
            throw std::invalid_argument("TerraWeave polygon vertex count");
        for (const auto& v : p.vertices) validate(v);
        auto lo=p.vertices.front(),hi=lo;
        bool degenerate=false;
        for(size_t i=0,j=p.vertices.size()-1;i<p.vertices.size();j=i++){
            const auto& a=p.vertices[j];const auto& b=p.vertices[i];
            degenerate|=a.x==b.x&&a.z==b.z;
            lo.x=std::min(lo.x,b.x);lo.z=std::min(lo.z,b.z);
            hi.x=std::max(hi.x,b.x);hi.z=std::max(hi.z,b.z);
        }
        out.push_back(std::move(p));
        // A zero-length edge makes the legacy boundary test return true
        // everywhere. Preserve that existing behavior via global fallback.
        if(degenerate)index.appendGlobal();
        else index.append({lo.x-1,lo.z-1},{hi.x+1,hi.z+1});
    }
    static bool insideRoad(const BufferedRoadCm& road,int64_t x,int64_t z) {
        // Long-double squared distance is presentation-only: authoritative
        // physics/harvesting use their own deterministic collision policies.
        const long double dx=static_cast<long double>(road.b.x)-road.a.x;
        const long double dz=static_cast<long double>(road.b.z)-road.a.z;
        const long double px=static_cast<long double>(x)-road.a.x;
        const long double pz=static_cast<long double>(z)-road.a.z;
        const long double length2=dx*dx+dz*dz;
        const long double t=length2>0 ?
            std::clamp((px*dx+pz*dz)/length2,0.0L,1.0L) : 0.0L;
        const long double ax=px-t*dx, az=pz-t*dz;
        return ax*ax+az*az<=
            static_cast<long double>(road.halfWidthCm)*road.halfWidthCm;
    }
    static bool insidePolygon(const std::vector<MaskPointCm>& p,int64_t x,int64_t z) {
        // Even-odd test. Include points on the boundary, avoiding narrow
        // water/shoreline slivers of trees from floating-point rounding.
        bool inside=false;
        for(size_t i=0,j=p.size()-1;i<p.size();j=i++) {
            const auto& a=p[j];const auto& b=p[i];
            const long double dx=static_cast<long double>(b.x)-a.x;
            const long double dz=static_cast<long double>(b.z)-a.z;
            const long double px=static_cast<long double>(x)-a.x;
            const long double pz=static_cast<long double>(z)-a.z;
            const long double cross=dx*pz-dz*px;
            if(cross==0 && px*dx+pz*dz>=0 &&
                px*dx+pz*dz<=dx*dx+dz*dz)return true;
            if((a.z>z)!=(b.z>z)) {
                const long double intersection =
                    a.x + (static_cast<long double>(z)-a.z) *
                    (static_cast<long double>(b.x)-a.x) /
                    (static_cast<long double>(b.z)-a.z);
                if(static_cast<long double>(x)<intersection)inside=!inside;
            }
        }
        return inside;
    }
    std::vector<RectCm> buildings_;
    spatial::BudgetedPointBuckets<2> buildingIndex_{{kBucketCm,256,4000000}};
    std::vector<BufferedRoadCm> roads_;
    std::vector<ExclusionPolygonCm> water_, footprints_;
    spatial::BudgetedPointBuckets<2> roadIndex_{{kBucketCm,256,4000000}},
        waterIndex_{{kBucketCm,256,4000000}},footprintIndex_{{kBucketCm,256,4000000}};
};

} // namespace aiverse::terraweave
