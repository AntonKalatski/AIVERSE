#pragma once
// Immutable shared triangle source for the existing terrain owner. The
// native collision consumer need not include the PHYSIS capture adapter.
#include "PlanetSnowRegionMesh.h"
#include "TerraWeavePlanetSnowTrackLattice.h"
#include "engine/spatial/Surface.h"
#include <memory>

namespace aiverse::terraweave {
struct PlanetSnowFineMeshSet {
    using Cells=std::map<PlanetTrackKey,std::shared_ptr<const PlanetSnowCellMesh>>;
    std::shared_ptr<const game::Surface> geometry;
    std::map<int,Cells> bodies;
    size_t triangleCount=0;
    const Cells* cells(int body)const noexcept{
        const auto it=bodies.find(body);return it==bodies.end()?nullptr:&it->second;
    }
    const std::shared_ptr<const PlanetSnowCellMesh>* cell(int body,PlanetTrackKey key)const noexcept{
        const auto* c=cells(body);if(!c)return nullptr;
        const auto it=c->find(key);return it==c->end()?nullptr:&it->second;
    }
    bool valid()const noexcept{
        if(!geometry||!geometry->tab||bodies.empty()||!triangleCount||
           triangleCount>planetSnowMeshMaxTriangles)return false;
        size_t count=0,cellsSeen=0;
        for(const auto& [body,entries]:bodies){
            if(body<0||size_t(body)>=geometry->bodies.size()||entries.empty())return false;
            const auto& def=geometry->bodies[size_t(body)];
            const auto n=def.faceSize;
            if(n<2||n>512||!def.hasSurface())return false;
            for(const auto& [key,mesh]:entries){
                if(++cellsSeen>4096||key.face<0||key.face>=6||key.x<0||key.x>=n||key.y<0||key.y>=n||!mesh)return false;
                const auto triangles=planetSnowMeshTriangleCount(mesh->factor,mesh->fineEdges);
                if(!triangles||triangles>triangleCount-count||mesh->indices.size()!=size_t(triangles)*3||
                   mesh->vertices.empty()||mesh->vertices.size()>size_t(mesh->factor+1)*(mesh->factor+1))return false;
                for(const auto& v:mesh->vertices)if(!validPlanetSnowPoint(v.position)||v.depthRaw>planetSnowMeshMaxDepth||
                    v.uRaw>planetSnowMeshOne||v.vRaw>planetSnowMeshOne)return false;
                for(const auto index:mesh->indices)if(index>=mesh->vertices.size())return false;
                count+=triangles;
            }
        }
        return count==triangleCount;
    }
};
inline Vec3 planetSnowVec3(const PlanetSnowPoint& p)noexcept{
    return {fromQ16(p[0]),fromQ16(p[1]),fromQ16(p[2])};
}
inline PlanetSnowPoint planetSnowPoint(Vec3 p)noexcept{return {q16(p.x),q16(p.y),q16(p.z)};}
// One read-only projection of an existing fine snapshot. Coarse cells use
// exactly the same fixed corner positions and diagonal as Box3D; per-vertex
// physical snow depth is retained for later material/GI consumers.
inline std::optional<PlanetSnowRegionMesh> buildPlanetSnowSurfaceRegion(
        const PlanetSnowFineMeshSet& fine,const game::Surface& substrate,int body,PlanetSnowRegionRect region){
    if(!fine.geometry||!fine.geometry->tab||fine.geometry->tab!=substrate.tab||
       fine.geometry->corners.size()!=substrate.corners.size()||body<0||
       size_t(body)>=fine.geometry->bodies.size()||size_t(body)>=substrate.bodies.size())return {};
    const auto& geometry=*fine.geometry;
    const auto& def=geometry.bodies[size_t(body)];const auto& base=substrate.bodies[size_t(body)];
    const int n=def.faceSize;
    if(!validPlanetSnowRegionRect(n,region)||!def.hasSurface()||def.id!=base.id||
       def.radius!=base.radius||n!=base.faceSize||def.cornerBase!=base.cornerBase)return {};
    const size_t count=6*size_t(n+1)*size_t(n+1);
    if(def.cornerBase>geometry.corners.size()||count>geometry.corners.size()-def.cornerBase||
       geometry.cubeOf(body).faceSize()!=n)return {};
    const auto& cube=geometry.cubeOf(body);
    const auto coarse=[&](int face,int x,int y)->std::optional<PlanetSnowRegionSample>{
        const auto h=geometry.corner(body,face,x,y),original=substrate.corner(body,face,x,y);
        const int depth=int(h)-original;const auto radius=def.radius+Real::fromRatio(h,16);
        if(depth<0||depth>3200||radius<=Real{}||radius>Real::fromInt(1500))return {};
        if(x==0||x==n||y==0||y==n){
            int ids[3];const int aliases=cube.cornerDuplicates(face,x,y,ids);
            if(aliases<1||aliases>3)return {};
            for(int i=0;i<aliases;++i){
                if(ids[i]<0||size_t(ids[i])>=count)return {};
                const size_t index=def.cornerBase+size_t(ids[i]);
                if(geometry.corners[index]!=h||substrate.corners[index]!=original)return {};
            }
        }
        return PlanetSnowRegionSample{planetSnowPoint(cube.cornerDir(face,x,y)*radius),
                                     uint32_t(depth)*(planetSnowMeshOne/16)};
    };
    return buildPlanetSnowRegionMesh(n,region,coarse,[&](int face,int x,int y)->const PlanetSnowCellMesh*{
        const auto* mesh=fine.cell(body,{face,x,y});return mesh?mesh->get():nullptr;
    });
}
} // namespace aiverse::terraweave
