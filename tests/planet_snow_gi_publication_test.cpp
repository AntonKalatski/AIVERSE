// Native CPU scene/BVH publication test with an explicit refusing target.
// No actual GI GPU/probe update or planet rendering is claimed here.
#include "engine/world/PlanetSnowGiPublication.h"
#include "AlwaysCheck.h"
#include <cstdio>
using namespace aiverse;
namespace tw=aiverse::terraweave;
using Geometry=render::StaticShadowGeometry;
using GiSnapshot=render::GiChunkedGeometrySnapshot;
struct Target {
    bool accept=true,lastFull=false;
    unsigned calls=0;
    uint64_t revision=0;
    std::shared_ptr<const GiSnapshot> snapshot;
    bool publishGeometry(std::shared_ptr<const GiSnapshot> next,uint64_t rev){
        ++calls;if(!accept)return false;
        snapshot=std::move(next);revision=rev;lastFull=true;return true;
    }
    bool publishGeometryRegion(std::shared_ptr<const GiSnapshot> next,uint64_t rev,render::GiBounds){
        ++calls;if(!accept)return false;
        snapshot=std::move(next);revision=rev;lastFull=false;return true;
    }
};
static render::float3 asFloat(Vec3 p){return {float(p.x.toDouble()),float(p.y.toDouble()),float(p.z.toDouble())};}
static constexpr render::float3 substrateAlbedo{.25f,.40f,.60f};
using Key=std::array<float,12>;
static Key key(const Geometry::Triangle& t,render::float3 color){
    return {t.a.x,t.a.y,t.a.z,t.b.x,t.b.y,t.b.z,t.c.x,t.c.y,t.c.z,color.x,color.y,color.z};
}
static std::vector<Key> keys(const Geometry& g){
    std::vector<Key> out;out.reserve(g.triangles.size());
    for(const auto& t:g.triangles){AIVERSE_TEST_CHECK(t.surface<g.albedos.size());out.push_back(key(t,g.albedos[t.surface]));}
    std::sort(out.begin(),out.end());return out;
}
static std::vector<Key> expected(const tw::PlanetSnowRegionMesh& m,const tw::PlanetSnowGiProject& project,bool optical){
    std::vector<Key> out;
    const auto alpha=[&](uint32_t i){
        uint8_t a=0;
        if(optical)AIVERSE_TEST_CHECK(render::macro::snowOpticalByteFromDepth(float(m.vertices[i].sample.depthRaw)/tw::planetSnowMeshOne,{},a));
        return a;
    };
    const auto position=[&](uint32_t i){return project("planet",tw::planetSnowVec3(m.vertices[i].sample.position));};
    for(size_t i=0;i<m.indices.size();i+=3){
        const auto a=m.indices[i],b=m.indices[i+1],c=m.indices[i+2];
        const float w=render::macro::snowTriangleOpticalWeight(alpha(a),alpha(b),alpha(c));
        const auto blend=[&](float x,float tint){return render::macro::snowOpticalBlend(x,tint,w);};
        out.push_back(key({position(a),position(b),position(c),0},{
            blend(substrateAlbedo.x,render::macro::snowOpticalTintR),
            blend(substrateAlbedo.y,render::macro::snowOpticalTintG),
            blend(substrateAlbedo.z,render::macro::snowOpticalTintB)}));
    }
    std::sort(out.begin(),out.end());return out;
}
int main(){
    auto source=std::make_shared<game::Surface>();
    game::BodyDef def;def.id="planet";def.radius=100_fx;def.faceSize=2;
    source->bodies.push_back(def);source->build();
    const auto original=source->corners;
    auto geometry=std::make_shared<game::Surface>(*source);
    for(auto& h:geometry->corners)h=int16_t(h+1);
    const auto& cube=source->cubeOf(0);
    tw::PlanetSnowChord chord;
    for(int y=0;y<2;++y)for(int x=0;x<2;++x){
        const auto radius=def.radius+Real::fromRatio(geometry->corner(0,0,x,y),16);
        chord.top[size_t(y*2+x)]=tw::planetSnowPoint(cube.cornerDir(0,x,y)*radius);
        chord.depthRaw[size_t(y*2+x)]=tw::planetSnowMeshOne/16;
    }
    auto cell=tw::buildPlanetSnowCellMesh(8,0,[&](uint32_t u,uint32_t v){
        const auto up=cube.dirFromFace(0,fromQ16(u),fromQ16(v));
        const int64_t depth=(u&&v&&u<tw::planetSnowMeshOne&&v<tw::planetSnowMeshOne)?-q16(Real::fromRatio(9,160)):0;
        return chord.sample(u,v,tw::planetSnowPoint(up),depth);
    });AIVERSE_TEST_CHECK(cell);
    auto fine=std::make_shared<tw::PlanetSnowFineMeshSet>();fine->geometry=geometry;
    fine->triangleCount=cell->indices.size()/3;
    fine->bodies[0].emplace(tw::PlanetTrackKey{0,0,0},std::make_shared<const tw::PlanetSnowCellMesh>(std::move(*cell)));
    AIVERSE_TEST_CHECK(fine->valid());
    bool partial=false;
    for(const auto& v:fine->bodies.at(0).begin()->second->vertices){
        uint8_t alpha=0;
        AIVERSE_TEST_CHECK(render::macro::snowOpticalByteFromDepth(float(v.depthRaw)/tw::planetSnowMeshOne,{},alpha));
        partial|=alpha>0&&alpha<255;
    }
    AIVERSE_TEST_CHECK(partial);
    auto snow=std::make_shared<tw::PlanetSnowSurfaceSnapshot>();
    snow->geometry=geometry;snow->substrate=source;snow->fine=fine;snow->snowBodies.insert(0);
    auto dry=std::make_shared<tw::PlanetSnowSurfaceSnapshot>();dry->geometry=dry->substrate=source;
    tw::PlanetSnowFineMeshSet baseline;baseline.geometry=source;
    const tw::PlanetSnowGiProject project=[](const std::string& id,Vec3 p){AIVERSE_TEST_CHECK(id=="planet");return asFloat(p);};
    const tw::PlanetSnowGiProject reproject=[](const std::string& id,Vec3 p){
        AIVERSE_TEST_CHECK(id=="planet");return asFloat(p)+render::float3{5,7,9};
    };
    Target target;render::GiGeometryScene scene;
    tw::PlanetSnowGiBindings bindings;
    uint64_t approvedFrame=1;
    bindings.ready=[&](uint64_t frame){return frame==approvedFrame;};
    bindings.owns=[](const tw::PlanetSnowGiRegion& r,const Geometry& old){
        return r.chunkId==100u+uint64_t(r.rect.face)&&!old.triangles.empty();
    };
    bindings.albedo=[](const auto&,const auto&,const auto&,const auto&)->std::optional<render::float3>{return substrateAlbedo;};
    for(int f=0;f<6;++f){
        tw::PlanetSnowRegionRect rect{f,0,0,2,2};bindings.regions.push_back({"planet",rect,100u+uint64_t(f)});
        const auto mesh=tw::buildPlanetSnowSurfaceRegion(baseline,*source,0,rect);AIVERSE_TEST_CHECK(mesh);
        std::vector<Geometry::Triangle> tris;
        for(size_t i=0;i<mesh->indices.size();i+=3){
            const auto v=[&](size_t k){return project("planet",tw::planetSnowVec3(mesh->vertices[mesh->indices[i+k]].sample.position));};
            tris.push_back({v(0),v(1),v(2),0});
        }
        scene.replaceChunk(100u+uint64_t(f),std::move(tris),{substrateAlbedo});
    }
    scene.replaceChunk(999,{{{0,0,0},{1,0,0},{0,1,0},0}},{substrateAlbedo});
    AIVERSE_TEST_CHECK(scene.publish(target).published);
    const auto base=scene.currentShared();const auto unrelated=base->findChunk(999);
    auto incomplete=bindings;incomplete.regions.pop_back();
    tw::PlanetSnowGiPublication missing(scene,target,incomplete);
    AIVERSE_TEST_CHECK(!missing.publish(snow,2,1,project)&&scene.currentShared()==base);
    auto duplicate=bindings;duplicate.regions.back().chunkId=duplicate.regions.front().chunkId;
    tw::PlanetSnowGiPublication repeated(scene,target,duplicate);
    AIVERSE_TEST_CHECK(!repeated.publish(snow,2,1,project)&&scene.currentShared()==base);
    auto limited=bindings;limited.maxTriangles=1;
    tw::PlanetSnowGiPublication capped(scene,target,limited);
    AIVERSE_TEST_CHECK(!capped.publish(snow,2,1,project)&&scene.currentShared()==base);
    tw::PlanetSnowGiPublication publication(scene,target,bindings);
    target.accept=false;
    AIVERSE_TEST_CHECK(!publication.publish(snow,2,1,project)&&!publication.current()&&scene.currentShared()==base&&target.snapshot==base);
    AIVERSE_TEST_CHECK(!publication.publish(dry,2,1,project)); // conflicting same-epoch source
    target.accept=true;
    AIVERSE_TEST_CHECK(publication.publish(snow,2,1,project)&&publication.current()&&target.lastFull);
    AIVERSE_TEST_CHECK(scene.current()->findChunk(999)==unrelated&&scene.chunkCount()==7);
    size_t triangles=0;
    for(const auto& r:bindings.regions){
        const auto mesh=tw::buildPlanetSnowSurfaceRegion(*fine,*source,0,r.rect);AIVERSE_TEST_CHECK(mesh);
        const auto* actual=scene.current()->findChunk(r.chunkId);AIVERSE_TEST_CHECK(actual&&keys(*actual)==expected(*mesh,project,true));
        triangles+=mesh->indices.size()/3;
    }
    AIVERSE_TEST_CHECK(triangles==6*2*2*2-2+fine->triangleCount);
    const auto calls=target.calls;
    AIVERSE_TEST_CHECK(publication.publish(snow,2,1,project)&&target.calls==calls);
    AIVERSE_TEST_CHECK(!publication.publish(snow,2,2,reproject)&&!publication.current());
    // Host reprojects unrelated sources first, under the same exclusive
    // barrier. It must not replace the leased terrain IDs.
    approvedFrame=2;
    scene.replaceChunk(999,{{{5,7,9},{6,7,9},{5,8,9},0}},{substrateAlbedo});
    AIVERSE_TEST_CHECK(scene.publish(target).published);
    const auto rebasedOther=scene.current()->findChunk(999);
    AIVERSE_TEST_CHECK(publication.publish(snow,2,2,reproject)&&target.lastFull&&publication.frameRevision()==2);
    for(const auto& r:bindings.regions){
        const auto mesh=tw::buildPlanetSnowSurfaceRegion(*fine,*source,0,r.rect);
        AIVERSE_TEST_CHECK(mesh&&keys(*scene.current()->findChunk(r.chunkId))==expected(*mesh,reproject,true));
    }
    AIVERSE_TEST_CHECK(scene.current()->findChunk(999)==rebasedOther);
    AIVERSE_TEST_CHECK(!publication.publish(snow,1,2,reproject));
    AIVERSE_TEST_CHECK(publication.publish(dry,3,2,reproject)&&publication.current()&&publication.epoch()==3);
    for(const auto& r:bindings.regions){
        const auto mesh=tw::buildPlanetSnowSurfaceRegion(baseline,*source,0,r.rect);
        AIVERSE_TEST_CHECK(mesh&&keys(*scene.current()->findChunk(r.chunkId))==expected(*mesh,reproject,false));
    }
    AIVERSE_TEST_CHECK(source->corners==original&&scene.current()->findChunk(999)==rebasedOther);
    // A foreign writer touching a leased ID must be detected, not erased.
    scene.replaceChunk(100,{{{0,0,0},{1,0,0},{0,1,0},0}},{substrateAlbedo});
    AIVERSE_TEST_CHECK(scene.publish(target).published&&!publication.current());
    const auto foreign=scene.currentShared();
    AIVERSE_TEST_CHECK(!publication.publish(dry,4,2,reproject)&&scene.currentShared()==foreign);
    std::printf("Planet snow GI publication: PASS (%zu physical terrain triangles)\n",triangles);
}
