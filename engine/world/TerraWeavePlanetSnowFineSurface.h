#pragma once
// Optional fine snow capture at the existing serialized PHYSIS barrier.
// Uses the same coarse triangle diagonal and committed contact residual;
// no mutation of the canonical Surface or simulation snow volume.
#include "TerraWeavePlanetSnowSurface.h"
#include "TerraWeavePlanetSnowTrackField.h"

namespace aiverse::terraweave {
static_assert(planetSnowMeshOne==Fixed::kOne);
struct PlanetSnowFineConfig {
    // Explicit physical resolution. A 128x grid can resolve the centres
    // of 64 power-of-two contact bins. Smaller settings may miss traces.
    uint32_t factor=16;
    size_t maxTriangles=planetSnowMeshMaxTriangles;
    size_t maxMarkedCells=4096;
};
using PlanetSnowChartCoord=std::tuple<int,int64_t,int64_t>;
// Exact rational alias selection BEFORE the spatial::CubeSphere direction query.
inline PlanetSnowChartCoord canonicalPlanetSnowChart(int n,int face,int64_t a,int64_t b){
    const int64_t extent=int64_t(n)*planetSnowMeshOne;
    const auto& f=spatial::kSphereFaces[face];
    const PlanetSnowPoint p{
        f.n.x*extent+f.u.x*(2*a-extent)+f.v.x*(2*b-extent),
        f.n.y*extent+f.u.y*(2*a-extent)+f.v.y*(2*b-extent),
        f.n.z*extent+f.u.z*(2*a-extent)+f.v.z*(2*b-extent)};
    const auto dot=[&](spatial::IVec3 axis){return p[0]*axis.x+p[1]*axis.y+p[2]*axis.z;};
    for(int g=0;g<6;++g){
        const auto& h=spatial::kSphereFaces[g];
        if(dot(h.n)==extent)return {g,(dot(h.u)+extent)/2,(dot(h.v)+extent)/2};
    }
    return {face,a,b};
}
inline std::shared_ptr<const PlanetSnowSurfaceSnapshot> freezePlanetSnowFineSurface(
        const World& world,std::shared_ptr<const game::Surface> substrate,
        PlanetSnowFineConfig config={},std::shared_ptr<const PlanetSnowSurfaceSnapshot> previous={}){
    if(!validPlanetSnowMeshFactor(config.factor)||!config.maxTriangles||
       config.maxTriangles>planetSnowMeshMaxTriangles||!config.maxMarkedCells||config.maxMarkedCells>4096)return {};
    auto coarse=freezePlanetSnowSurface(world,substrate,previous);
    auto field=freezePlanetSnowTrackField(world,substrate,config.maxMarkedCells);
    if(!coarse||!field||coarse->climateTick!=field->climateTick)return {};
    if(field->bodies.empty())return coarse;
    auto fine=std::make_shared<PlanetSnowFineMeshSet>();fine->geometry=coarse->geometry;
    // Admit the complete all-body count before any fine mesh allocation.
    for(const auto& [id,body]:field->bodies){
        const auto b=substrate->findBody(id);
        if(b<0||body.faceSize<2||body.faceSize>512||body.faceSize!=substrate->bodies[size_t(b)].faceSize)return {};
        for(const auto& [key,flags]:body.marks){
            (void)flags;
            const auto count=planetSnowMeshTriangleCount(config.factor,body.fineEdges(key));
            if(!count||count>config.maxTriangles-fine->triangleCount)return {};
            fine->triangleCount+=count;
        }
    }
    for(const auto& [id,body]:field->bodies){
        const auto b=substrate->findBody(id);const auto& cube=substrate->cubeOf(b);
        const auto& def=substrate->bodies[size_t(b)];const int n=body.faceSize;
        using SeamValue=std::pair<PlanetSnowPoint,uint32_t>;
        std::map<PlanetSnowChartCoord,SeamValue> boundary;
        auto& cells=fine->bodies[b];
        for(const auto& [key,flags]:body.marks){
            (void)flags;
            PlanetSnowChord chord;
            for(int y=0;y<2;++y)for(int x=0;x<2;++x){
                const int i=key.x+x,j=key.y+y,k=y*2+x;
                const auto original=substrate->corner(b,key.face,i,j);
                const auto height=coarse->geometry->corner(b,key.face,i,j);
                const auto depth=int32_t(height)-original;
                const auto radius=def.radius+Fixed::fromRatio(height,16);
                if(depth<0||depth>3200||radius<=Fixed{}||radius>Fixed::fromInt(1500))return {};
                // Match existing coarse collision points exactly.
                chord.top[size_t(k)]=planetSnowPoint(cube.cornerDir(key.face,i,j)*radius);
                chord.depthRaw[size_t(k)]=uint32_t(depth)*(planetSnowMeshOne/16);
            }
            auto mesh=buildPlanetSnowCellMesh(config.factor,body.fineEdges(key),
                [&](uint32_t u,uint32_t v)->std::optional<PlanetSnowMeshVertex>{
                    const auto a=int64_t(key.x)*planetSnowMeshOne+u,bb=int64_t(key.y)*planetSnowMeshOne+v;
                    const auto [f,ca,cb]=canonicalPlanetSnowChart(n,key.face,a,bb);
                    const auto up=planetSnowPoint(cube.dirFromFace(f,Fixed::fromRaw(ca),Fixed::fromRaw(cb)));
                    const auto residual=field->residualRaw(id,f,Fixed::fromRaw(ca),Fixed::fromRaw(cb));
                    auto point=chord.sample(u,v,up,residual);if(!point)return {};
                    const auto& p=point->position;
                    const double radiusSquared=double(p[0])*p[0]+double(p[1])*p[1]+double(p[2])*p[2];
                    // Existing body-local physical extent, with two raw
                    // units of allowance for canonical fixed rounding.
                    constexpr double limit=double(planetSnowMeshExtent)+2;
                    if(radiusSquared>limit*limit)return {};
                    const bool ue=u==0||u==planetSnowMeshOne,ve=v==0||v==planetSnowMeshOne;
                    if(ue||ve){
                        // All marked neighbors must use the exact same
                        // position and optical depth, even on reversed seams.
                        const auto value=SeamValue{point->position,point->depthRaw};
                        const auto [it,inserted]=boundary.emplace(PlanetSnowChartCoord{f,ca,cb},value);
                        if(!inserted&&it->second!=value)return {};
                    }
                    if(ue&&ve){
                        // A corner incident to an unmarked cell must stay
                        // at the original coarse position and depth.
                        bool adjacentCoarse=false;
                        if(!field->chart.incident(n,key.face,2*(key.x+int(u!=0)),2*(key.y+int(v!=0)),
                                [&](PlanetTrackKey k){adjacentCoarse|=!body.marks.contains(k);}))return {};
                        const auto corner=size_t((v!=0?2:0)+(u!=0?1:0));
                        if(adjacentCoarse&&(point->position!=chord.top[corner]||point->depthRaw!=chord.depthRaw[corner]))return {};
                    }
                    return point;
                });
            if(!mesh)return {};
            std::shared_ptr<const PlanetSnowCellMesh> shared;
            if(previous&&previous->fine){
                const auto* old=previous->fine->cell(b,key);
                if(old&&*old&&**old==*mesh)shared=*old;
            }
            if(!shared)shared=std::make_shared<const PlanetSnowCellMesh>(std::move(*mesh));
            cells.emplace(key,std::move(shared));
        }
    }
    if(!fine->valid())return {};
    auto result=std::make_shared<PlanetSnowSurfaceSnapshot>(*coarse);
    for(const auto& [body,cells]:fine->bodies){(void)cells;result->snowBodies.insert(body);}
    if(previous&&previous->fine&&previous->fine->geometry==fine->geometry&&
       previous->fine->bodies==fine->bodies)result->fine=previous->fine;
    else result->fine=std::move(fine);
    return result;
}
} // namespace aiverse::terraweave
