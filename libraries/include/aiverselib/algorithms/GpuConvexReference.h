#pragma once
// CPU reference for the SPATIUM GJK/EPA GPU twin (engine/spatial/GpuConvexQuery.h):
// convexDistance + convexPenetrationExpanded in double, written in the GPU result layout.
#include "engine/spatial/GpuConvexQuery.h"
#include "GeometryEPA.h"
#include <span>
namespace aiverse::spatial {
inline GpuConvexResult gpuConvexReference(std::span<const lib::algorithms::Point3d> a,std::span<const lib::algorithms::Point3d> b){
    using namespace lib::algorithms;
    GpuConvexResult r;
    const auto dist=convexDistance(a,b,1e-9,64);
    r.info[1]=uint32_t(dist.iterations);
    if(dist.status==ConvexQuery::Separated){
        r.info[0]=1;
        r.a={float(dist.witnessA.x),float(dist.witnessA.y),float(dist.witnessA.z),float(dist.distance)};
        r.b={float(dist.witnessB.x),float(dist.witnessB.y),float(dist.witnessB.z),0};
        return r;
    }
    if(dist.status!=ConvexQuery::Intersecting){r.info[0]=dist.status==ConvexQuery::Invalid?0:3;return r;}
    const auto pen=convexPenetrationExpanded(a,b,1e-7,64,128);
    if(pen.status!=ConvexQuery::Intersecting){r.info[0]=3;return r;}
    r.info[0]=2;r.a={float(pen.normal.x),float(pen.normal.y),float(pen.normal.z),float(pen.depth)};
    return r;
}
} // namespace aiverse::spatial
