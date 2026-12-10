// Precise CPU picking for the geometry actually submitted by HTML5 Studio:
// a rotated unit cube scaled to the document proxy half-extents. The ray is
// transformed into local cube coordinates and intersected with [-half,+half].
// Unlike world AABBs, this never selects the empty corners of a rotated proxy.
#pragma once
#include "apps/studio-native/StudioDocumentVisuals.h"
#include "engine/spatial/SpatialPredicates.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace aiverse::studio {

inline float studioRayMesh(render::float3 origin,render::float3 direction,const render::MeshBuilder& geometry){
    float nearest=std::numeric_limits<float>::infinity();
    const auto& v=geometry.vertices();const auto& idx=geometry.indices();
    for(size_t i=0;i+2<idx.size();i+=3){
        const auto a=v[idx[i]].pos,b=v[idx[i+1]].pos,c=v[idx[i+2]].pos;
        const auto e=b-a,f=c-a,h=render::cross(direction,f);
        const float det=render::dot(e,h);
        if(std::abs(det)<1e-7f)continue;
        const auto s=origin-a;const float u=render::dot(s,h)/det;
        // Shared mesh vertices can round a boundary barycentric weight a few
        // ulps outside the triangle. Include that edge on either incident face.
        constexpr float edgeTolerance=8*std::numeric_limits<float>::epsilon();
        if(u < -edgeTolerance || u > 1+edgeTolerance)continue;
        const auto q=render::cross(s,e);const float w=render::dot(direction,q)/det;
        if(w < -edgeTolerance || u+w > 1+edgeTolerance)continue;
        const float t=render::dot(f,q)/det;
        if(t>=0&&t<nearest)nearest=t;
    }
    return nearest;
}

struct StudioVisualPick {
    std::string id;
    float distance = std::numeric_limits<float>::infinity();
};

inline float studioRayProxyBox(const StudioDocumentProxy& proxy,
                              render::float3 origin, render::float3 direction) {
    const float cosine=std::cos(proxy.yaw),sine=std::sin(proxy.yaw);
    // Inverse rotation of renderer's mat4::rotateY(yaw).
    const render::float3 relative=origin-proxy.center;
    const render::float3 localOrigin{
        cosine*relative.x-sine*relative.z,
        relative.y,
        sine*relative.x+cosine*relative.z
    };
    const render::float3 localDirection{
        cosine*direction.x-sine*direction.z,
        direction.y,
        sine*direction.x+cosine*direction.z
    };
    const auto infinity=std::numeric_limits<float>::infinity();
    const auto half=proxy.half;
    if(!(half.x>0&&half.y>0&&half.z>0))return infinity;
    float nearT=0,farT=0;
    if(!aiverse::spatial::rayAabbPickInterval<aiverse::spatial::RaySlabArithmetic::Divide>(
        std::array<float,3>{-half.x,-half.y,-half.z},std::array<float,3>{half.x,half.y,half.z},
        std::array<float,3>{localOrigin.x,localOrigin.y,localOrigin.z},
        std::array<float,3>{localDirection.x,localDirection.y,localDirection.z},
        -infinity,infinity,1e-8f,nearT,farT)||farT<0)return infinity;
    return nearT>=0 ? nearT : farT; // inside: first visible exiting surface
}

inline StudioVisualPick studioPickVisibleProxy(
    const std::vector<StudioDocumentProxy>& proxies,
    render::float3 origin,render::float3 direction) {
    StudioVisualPick nearest;
    const float length2=render::dot(direction,direction);
    if (!std::isfinite(length2) || length2<1e-12f ||
        !std::isfinite(origin.x)||!std::isfinite(origin.y)||!std::isfinite(origin.z))
        return nearest;
    for (const auto& proxy:proxies) {
        const float distance=studioRayProxyBox(proxy,origin,direction);
        if (distance<nearest.distance) {
            nearest.id=proxy.id;
            nearest.distance=distance;
        }
    }
    return nearest;
}

} // namespace aiverse::studio
