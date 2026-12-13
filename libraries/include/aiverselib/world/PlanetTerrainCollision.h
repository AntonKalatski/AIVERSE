// Native projection of the canonical immutable Surface into the existing
// Box3D Scene. No terrain state or new physics world. Bounded full-body
// or owner-declared streamed residency.
#pragma once
#include "PlanetTerrainResidency.h"
#include "engine/world/PlanetSnowFineMeshSet.h"
#include "engine/physics/PhysisBox3D.h"
#include <algorithm>
#include <memory>
#include <vector>

namespace aiverse::lib::worldprocess {
class PlanetTerrainCollision {
public:
    size_t count()const{return entries_.size();}
    physics::BodyHandle handle(int face,int x,int y)const{
        for(const auto& e:entries_)if(e.face==face&&e.x==x&&e.y==y)return e.handle;
        return physics::kNoBody;
    }
    bool publish(physics::Scene& scene,std::shared_ptr<const game::Surface> surface,
                 int body,uint64_t revision,PlanetTerrainCollisionConfig config={},
                 std::shared_ptr<const terraweave::PlanetSnowFineMeshSet> fine={}){
        if(!surface||!surface->tab||body<0||size_t(body)>=surface->bodies.size())return false;
        const auto& def=surface->bodies[size_t(body)];const int n=def.faceSize;
        if(n<2||n>PlanetTerrainCollisionConfig::maxStreamedFaceSize||
           surface->cubeOf(body).faceSize()!=n)return false;
        const size_t per=size_t(n+1)*size_t(n+1);
        if(def.cornerBase>surface->corners.size()||6*per>surface->corners.size()-def.cornerBase)return false;
        if(scene_&&(scene_!=&scene||body!=body_||surface->tab!=surface_->tab||
           revision<revision_))return false;
        for(const auto& e:entries_)if(!scene.valid(e.handle))return false;
        if(fine&&(fine->geometry!=surface||(fine!=fine_&&!fine->valid())))return false;
        if(scene_&&revision==revision_&&(fine!=fine_||
            (surface!=surface_&&surface->corners!=surface_->corners)))return false;
        const auto requested=planPlanetTerrainTiles(*surface,body,config);
        if(!requested)return false;
        const auto& cube=surface->cubeOf(body);
        std::vector<Entry> next;next.reserve(requested->size());
        std::vector<physics::BodyDesc> descriptions;descriptions.reserve(requested->size());
        std::vector<size_t> changed;changed.reserve(requested->size());
        std::set<physics::BodyHandle> retained;
        constexpr int tile=PlanetTerrainCollisionConfig::tileSize;
        for(const auto& key:*requested){
            const auto [f,x,y]=key;
            Entry e;e.face=f;e.x=x;e.y=y;
            const int w=std::min(tile,n-x),h=std::min(tile,n-y);
            e.heights.reserve(size_t(w+1)*size_t(h+1));
            for(int j=0;j<=h;++j)for(int i=0;i<=w;++i){
                const int cx=x+i,cy=y+j;
                const auto height=surface->corner(body,f,cx,cy);
                const auto radius=def.radius+Real::fromRatio(height,16);
                if(radius<=Real{}||radius>Real::fromInt(1500))return false;
                if(cx==0||cx==n||cy==0||cy==n){
                    int ids[3];const int count=cube.cornerDuplicates(f,cx,cy,ids);
                    for(int k=0;k<count;++k)
                        if(surface->corners[def.cornerBase+size_t(ids[k])]!=height)return false;
                }
                e.heights.push_back(height);
            }
            if(fine)for(int j=0;j<h;++j)for(int i=0;i<w;++i){
                const terraweave::PlanetTrackKey cell{f,x+i,y+j};
                if(const auto* mesh=fine->cell(body,cell))e.fineCells.emplace(cell,*mesh);
            }
            const size_t index=next.size();
            const auto old=std::lower_bound(entries_.begin(),entries_.end(),key,
                [](const Entry& entry,const PlanetTerrainTileKey& k){
                    return PlanetTerrainTileKey{entry.face,entry.x,entry.y}<k;
                });
            if(old!=entries_.end()&&PlanetTerrainTileKey{old->face,old->x,old->y}==key&&old->heights==e.heights&&old->fineCells==e.fineCells){
                e.handle=old->handle;retained.insert(e.handle);
            }else{
                physics::BodyDesc d;d.motion=physics::Motion::Static;d.shape=physics::ShapeKind::Mesh;
                if(e.fineCells.empty()){
                    // Original coarse path and indices stay byte-compatible.
                    d.vertices.reserve(e.heights.size());d.indices.reserve(size_t(w)*h*6);
                    for(int j=0;j<=h;++j)for(int i=0;i<=w;++i){
                        const auto radius=def.radius+Real::fromRatio(surface->corner(body,f,x+i,y+j),16);
                        d.vertices.push_back(physics::physisB3(cube.cornerDir(f,x+i,y+j)*radius));
                    }
                    for(int j=0;j<h;++j)for(int i=0;i<w;++i){
                        const int32_t a=j*(w+1)+i,b=a+1,c=a+w+1,q=c+1;
                        d.indices.insert(d.indices.end(),{a,c,q,a,q,b});
                    }
                }else{
                    // Match Scene's existing mesh admission limits, and
                    // weld exact body-local points within this tile. The
                    // tile's original coarse triangles are REPLACED, not
                    // layered beneath the detailed contact geometry.
                    constexpr size_t maxVertices=65536,maxTriangles=131072;
                    std::map<terraweave::PlanetSnowPoint,int32_t> welded;
                    auto vertex=[&](const terraweave::PlanetSnowPoint& point)->int32_t{
                        if(const auto it=welded.find(point);it!=welded.end())return it->second;
                        if(d.vertices.size()>=maxVertices)return -1;
                        const auto id=int32_t(d.vertices.size());
                        d.vertices.push_back(physics::physisB3(terraweave::planetSnowVec3(point)));
                        welded.emplace(point,id);return id;
                    };
                    auto triangle=[&](int32_t a,int32_t b,int32_t c){
                        if(a<0||b<0||c<0||a==b||b==c||a==c||d.indices.size()/3>=maxTriangles)return false;
                        const auto& A=d.vertices[size_t(a)];const auto& B=d.vertices[size_t(b)];const auto& C=d.vertices[size_t(c)];
                        const double ux=double(B.x)-A.x,uy=double(B.y)-A.y,uz=double(B.z)-A.z;
                        const double vx=double(C.x)-A.x,vy=double(C.y)-A.y,vz=double(C.z)-A.z;
                        if((uy*vz-uz*vy)*A.x+(uz*vx-ux*vz)*A.y+(ux*vy-uy*vx)*A.z<=0)return false;
                        d.indices.insert(d.indices.end(),{a,b,c});return true;
                    };
                    auto coarse=[&](int i,int j){
                        const auto r=def.radius+Real::fromRatio(surface->corner(body,f,i,j),16);
                        return vertex(terraweave::planetSnowPoint(cube.cornerDir(f,i,j)*r));
                    };
                    for(int j=0;j<h;++j)for(int i=0;i<w;++i){
                        const auto it=e.fineCells.find({f,x+i,y+j});
                        if(it==e.fineCells.end()){
                            const auto a=coarse(x+i,y+j),b=coarse(x+i+1,y+j),
                                       c=coarse(x+i,y+j+1),q=coarse(x+i+1,y+j+1);
                            if(!triangle(a,c,q)||!triangle(a,q,b))return false;
                        }else{
                            const auto& mesh=*it->second;
                            if(mesh.indices.size()/3>maxTriangles-d.indices.size()/3)return false;
                            std::vector<int32_t> remap;remap.reserve(mesh.vertices.size());
                            for(const auto& v:mesh.vertices){
                                const auto id=vertex(v.position);if(id<0)return false;remap.push_back(id);
                            }
                            for(size_t k=0;k<mesh.indices.size();k+=3)
                                if(!triangle(remap[mesh.indices[k]],remap[mesh.indices[k+1]],remap[mesh.indices[k+2]]))return false;
                        }
                    }
                }
                changed.push_back(index);descriptions.push_back(std::move(d));
            }
            next.push_back(std::move(e));
        }
        if(changed.size()>scene.maxBodies()-scene.bodyCount())return false;
        // All allocating mesh preparation happens before side effects.
        // Retain old colliders until EVERY new collider is successfully made.
        std::vector<physics::BodyHandle> created;created.reserve(changed.size());
        auto discard=[&](){for(auto handle:created)scene.destroy(handle);};
        try{
            for(size_t i=0;i<changed.size();++i){
                const auto handle=scene.create(descriptions[i]);
                if(handle==physics::kNoBody){discard();return false;}
                created.push_back(handle);next[changed[i]].handle=handle;
            }
        }catch(...){discard();throw;}
        // Exclusive serialized scene ownership: all old handles were
        // validated, no query/step is allowed while versions overlap.
        for(const auto& old:entries_)if(!retained.contains(old.handle))scene.destroy(old.handle);
        entries_=std::move(next);surface_=std::move(surface);fine_=std::move(fine);
        scene_=&scene;body_=body;revision_=revision;return true;
    }
    // Admission for a position and its immediate seam-aware neighbor cells.
    // Not a swept-volume proof: caller must pin the complete query region.
    bool covers(Vec3 position)const{
        if(!scene_||!surface_)return false;
        const int cell=planetTerrainCell(*surface_,body_,position);
        if(cell<0)return false;
        const auto covered=[&](int index){
            if(index<0)return true; // cube-corner missing diagonal
            const auto key=planetTerrainTile(*surface_,body_,index);
            return key&&scene_->valid(handle(key->face,key->x,key->y));
        };
        if(!covered(cell))return false;
        for(int k=0;k<8;++k)if(!covered(surface_->neighbor(cell,k)))return false;
        return true;
    }
    bool reset(physics::Scene& scene){
        if(scene_&&scene_!=&scene)return false;
        for(const auto& e:entries_)if(scene.valid(e.handle))scene.destroy(e.handle);
        entries_.clear();surface_.reset();fine_.reset();scene_=nullptr;body_=-1;revision_=0;return true;
    }
private:
    struct Entry {
        int face=0,x=0,y=0;std::vector<int16_t> heights;
        terraweave::PlanetSnowFineMeshSet::Cells fineCells;
        physics::BodyHandle handle=physics::kNoBody;
    };
    std::vector<Entry> entries_;
    std::shared_ptr<const game::Surface> surface_;
    std::shared_ptr<const terraweave::PlanetSnowFineMeshSet> fine_;
    physics::Scene* scene_=nullptr;
    int body_=-1;uint64_t revision_=0;
};
} // namespace aiverse::lib::worldprocess
