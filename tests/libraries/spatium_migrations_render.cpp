// SPATIUM stage 43 parity: every private median-split BVH builder that moved
// onto spatial::buildMedianSplitHierarchy must still produce the identical
// hierarchy (node layout, item order, GPU packets). The legacy builders are
// verbatim copies in spatium_migrations_render_legacy.h.
#include "engine/render/GiGpuChunkBvhCache.h"
#include "engine/render/GiChunkedGeometry.h"
#include "engine/render/StaticPointShadows.h"
#include "engine/render/LumaWeaveHybridSdfBvh.h"
#include "engine/render/MacroSurfaceRayVirtualBvh.h"
#include "engine/bake/MeshDistanceQueries.h"
#include "engine/spatial/SphereCellBins.h"
#include "tests/libraries/spatium_migrations_render_legacy.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using namespace aiverse;
using render::float3;

static int failures=0;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#c);++failures;}}while(0)

template<class A,class B>
static bool sameBytes(const std::vector<A>& a,const std::vector<B>& b){
    static_assert(sizeof(A)==sizeof(B));
    return a.size()==b.size()&&(a.empty()||std::memcmp(a.data(),b.data(),a.size()*sizeof(A))==0);
}

// Coordinates on a coarse lattice so equal centroids (tie-breaks) are common.
static float coord(std::mt19937& rng,int cells){return float(int(rng()%unsigned(cells)))*0.5f-8.f;}
static float3 point(std::mt19937& rng,int cells){return {coord(rng,cells),coord(rng,cells),coord(rng,cells)};}

static void giGpuBvh(){
    for(unsigned seed=1;seed<=12;++seed){
        std::mt19937 rng(seed);
        const size_t count=seed==1?1:seed==2?4:seed==3?5:size_t(rng()%3000+2);
        const int cells=seed%2?8:64;
        std::vector<render::GiGpuBvhTri> now;
        std::vector<render::legacy43_gi::GiGpuBvhTri> old;
        for(size_t i=0;i<count;++i){
            const float3 a=point(rng,cells),b=a+float3{1,0,0},c=a+float3{0,coord(rng,4)+9.f,1};
            const render::float4 albedo{float(i),0,0,0};
            now.push_back({{a.x,a.y,a.z,0},{b.x,b.y,b.z,0},{c.x,c.y,c.z,0},albedo});
            old.push_back({{a.x,a.y,a.z,0},{b.x,b.y,b.z,0},{c.x,c.y,c.z,0},albedo});
        }
        const auto n=render::GiGpuBvh::fromPackedTriangles(now);
        const auto o=render::legacy43_gi::GiGpuBvh::fromPackedTriangles(old);
        CHECK(sameBytes(n.nodes,o.nodes));
        CHECK(sameBytes(n.triangles,o.triangles));
        std::vector<uint32_t> nOrder,oOrder;
        const auto ns=render::GiGpuBvh::fromPackedTrianglesWithSourceOrder(now,nOrder);
        const auto os=render::legacy43_gi::GiGpuBvh::fromPackedTrianglesWithSourceOrder(old,oOrder);
        CHECK(sameBytes(ns.nodes,os.nodes));
        CHECK(sameBytes(ns.triangles,os.triangles));
        CHECK(nOrder==oOrder);
    }
}

static std::vector<render::StaticShadowGeometry::Triangle> chunkTriangles(std::mt19937& rng,size_t count,float3 base){
    std::vector<render::StaticShadowGeometry::Triangle> out;
    for(size_t i=0;i<count;++i){
        const float3 a=base+point(rng,16)*0.25f;
        out.push_back({a,a+float3{0.7f,0,0},a+float3{0,0.6f,0.3f},uint32_t(i%2)});
    }
    return out;
}

static void giChunks(){
    for(unsigned seed=1;seed<=6;++seed){
        std::mt19937 rng(seed*17u);
        render::GiChunkedGeometryBuilder now;
        render::legacy43_chunked::GiChunkedGeometryBuilder old;
        const size_t chunks=seed==1?1:size_t(rng()%60+2);
        for(size_t c=0;c<chunks;++c){
            // Repeated chunk origins create equal centres; ids break the ties.
            const float3 base{float(int(rng()%6))*4.f,float(int(rng()%3))*4.f,float(int(rng()%6))*4.f};
            const auto tris=chunkTriangles(rng,rng()%40+1,base);
            now.replace(c*3+1,tris,{{.5f,.5f,.5f},{.2f,.3f,.4f}});
            old.replace(c*3+1,tris,{{.5f,.5f,.5f},{.2f,.3f,.4f}});
        }
        const auto nSnap=now.publish();
        const auto oSnap=old.publish();
        for(int r=0;r<400;++r){
            const float3 origin=point(rng,60);
            float3 dir{coord(rng,9)+.1f,coord(rng,9)-.3f,coord(rng,9)+.2f};
            dir=render::normalize(dir);
            render::GiChunkedGeometrySnapshot::QueryStats ns{};
            render::legacy43_chunked::GiChunkedGeometrySnapshot::QueryStats os{};
            float3 nn{},na{},on{},oa{};
            const float nd=nSnap.distance(origin,dir,80.f,&nn,&na,&ns);
            const float od=oSnap.distance(origin,dir,80.f,&on,&oa,&os);
            CHECK(std::memcmp(&nd,&od,sizeof nd)==0);
            CHECK(ns.nodes==os.nodes&&ns.chunks==os.chunks);
        }
        // TLAS of the packed chunk cache (same snapshot into both caches).
        render::GiGpuChunkBvhCache nc;
        render::legacy43_gi::GiGpuChunkBvhCache oc;
        nc.refresh(nSnap,render::GiGpuBvh::kMaxPagedTriangles);
        oc.refresh(nSnap,render::GiGpuBvh::kMaxPagedTriangles);
        const auto np=nc.pack();
        const auto op=oc.pack();
        CHECK(sameBytes(np.nodes,op.nodes));
        CHECK(sameBytes(np.triangles,op.triangles));
    }
}

static void staticShadows(){
    for(unsigned seed=1;seed<=8;++seed){
        std::mt19937 rng(seed*31u);
        render::StaticShadowGeometry now;
        render::legacy43_shadow::StaticShadowGeometry old;
        now.triangles=chunkTriangles(rng,seed==1?3:rng()%2500+9,{0,0,0});
        for(const auto& t:now.triangles)old.triangles.push_back({t.a,t.b,t.c,t.surface});
        now.build();old.build();
        CHECK(now.triangles.size()==old.triangles.size());
        for(size_t i=0;i<now.triangles.size();++i){
            const auto& a=now.triangles[i];const auto& b=old.triangles[i];
            CHECK(std::memcmp(&a.a,&b.a,sizeof(float3)*3)==0&&a.surface==b.surface);
        }
        for(int r=0;r<200;++r){
            const float3 origin=point(rng,40);
            const float3 dir=render::normalize(float3{coord(rng,9)+.1f,coord(rng,9)+.2f,coord(rng,9)-.3f});
            const float nd=now.distance(origin,dir,50.f),od=old.distance(origin,dir,50.f);
            CHECK(std::memcmp(&nd,&od,sizeof nd)==0);
        }
    }
}

static void hybridSdf(){
    using namespace render::hybrid;
    for(unsigned seed=1;seed<=8;++seed){
        std::mt19937 rng(seed*7u);
        std::vector<SdfTriangle> tris;
        const size_t count=seed==1?5:rng()%4000+9;
        for(size_t i=0;i<count;++i){
            const float3 p=point(rng,seed%2?6:200);
            const SdfVec3 a{p.x,p.y,p.z};
            tris.push_back({a,a+SdfVec3{1,0,0},a+SdfVec3{0,1,.5}});
        }
        SdfBvh now;legacy43_hybrid::SdfBvh old;
        CHECK(now.build(tris,1ull<<32));
        CHECK(old.build(tris,1ull<<32));
        const auto np=now.exportGpu({1,2,3},1ull<<32);
        const auto op=old.exportGpu({1,2,3},1ull<<32);
        CHECK(np&&op);
        if(np&&op){
            CHECK(sameBytes(np->nodes,op->nodes));
            CHECK(sameBytes(np->triangles,op->triangles));
            CHECK(np->coordinateError==op->coordinateError);
        }
    }
}

static void meshDistance(){
    namespace now=bake::distance_detail;
    namespace old=bake::legacy43_mesh::distance_detail;
    for(unsigned seed=1;seed<=8;++seed){
        std::mt19937 rng(seed*13u);
        std::vector<now::Tri> nt;std::vector<old::Tri> ot;
        const size_t count=seed==1?3:rng()%3000+5;
        for(size_t i=0;i<count;++i){
            const float3 p=point(rng,seed%2?10:120);
            nt.push_back({{p.x,p.y,p.z},{p.x+1,p.y,p.z},{p.x,p.y+1,p.z+.5}});
            ot.push_back({{p.x,p.y,p.z},{p.x+1,p.y,p.z},{p.x,p.y+1,p.z+.5}});
        }
        now::MeshDistanceBvh nb(nt);old::MeshDistanceBvh ob(ot);
        for(int q=0;q<300;++q){
            const float3 p=point(rng,140);
            now::QueryWork nw;nw.limit=1u<<24;
            old::QueryWork ow;ow.limit=1u<<24;
            double nd=0,od=0;
            const bool nok=nb.nearestSquared({p.x,p.y,p.z},nd,nw);
            const bool ook=ob.nearestSquared({p.x,p.y,p.z},od,ow);
            CHECK(nok==ook&&nd==od);
            CHECK(nw.stats.nodeVisits==ow.stats.nodeVisits&&nw.stats.distanceTests==ow.stats.distanceTests);
            bool ni=false,oi=false,nInvalid=false,oInvalid=false;
            const bool nIn=nb.inside({p.x+.25,p.y+.125,p.z+.0625},ni,nw,nInvalid);
            const bool oIn=ob.inside({p.x+.25,p.y+.125,p.z+.0625},oi,ow,oInvalid);
            CHECK(nIn==oIn&&ni==oi&&nInvalid==oInvalid);
            CHECK(nw.stats.nodeVisits==ow.stats.nodeVisits&&nw.stats.rayTests==ow.stats.rayTests);
        }
    }
}

static void macroVirtual(){
    using namespace render::macro;
    for(unsigned seed=1;seed<=40;++seed){
        std::mt19937 rng(seed);
        const size_t count=seed<=3?seed:rng()%maxSurfaceRayVirtualFaces+1;
        std::vector<SurfaceRayVirtualBounds> faces(count);
        for(auto& f:faces){
            const float3 p=point(rng,seed%2?4:40);
            f.lo={p.x,p.y,p.z};f.hi={p.x+coord(rng,3)+8.f,p.y+.5f,p.z+1};
        }
        SurfaceRayVirtualBvh now,old;
        const bool a=buildSurfaceRayVirtualBvh(faces,now);
        const bool b=legacy43::buildSurfaceRayVirtualBvh(faces,old);
        CHECK(a&&b&&now.count==old.count);
        CHECK(std::memcmp(&now,&old,sizeof now)==0);
    }
}

static void lightBins(){
    struct Light{float3 pos;float radius;};
    for(unsigned seed=1;seed<=20;++seed){
        std::mt19937 rng(seed);
        std::vector<Light> lights;
        for(unsigned i=0;i<rng()%200+1;++i)
            lights.push_back({point(rng,64),float(rng()%40)*.25f});
        const float3 lo{-9.f,-8.5f,-9.25f};
        const float cellSize=seed%2?1.f:2.5f;
        const int nx=int(rng()%12+1),ny=int(rng()%12+1),nz=int(rng()%12+1);
        std::vector<std::vector<size_t>> legacy(size_t(nx*ny*nz)),bins(size_t(nx*ny*nz));
        for(size_t i=0;i<lights.size();++i){const auto& l=lights[i];auto a=(l.pos-float3{l.radius,l.radius,l.radius}-lo)*(1.0f/cellSize);auto b=(l.pos+float3{l.radius,l.radius,l.radius}-lo)*(1.0f/cellSize);
            for(int z=std::max(0,int(a.z));z<=std::min(nz-1,int(b.z));++z)
            for(int y=std::max(0,int(a.y));y<=std::min(ny-1,int(b.y));++y)
            for(int x=std::max(0,int(a.x));x<=std::min(nx-1,int(b.x));++x){
                float3 mn=lo+float3{float(x),float(y),float(z)}*cellSize,mx=mn+float3{cellSize,cellSize,cellSize};
                float3 q{std::clamp(l.pos.x,mn.x,mx.x),std::clamp(l.pos.y,mn.y,mx.y),std::clamp(l.pos.z,mn.z,mx.z)};
                if(dot(q-l.pos,q-l.pos)<=l.radius*l.radius)legacy[size_t(x+nx*(y+ny*z))].push_back(i);
            }
        }
        spatial::binSpheresInDenseGrid(lights.size(),[&](size_t i,std::array<float,3>& p,float& r){
            p={lights[i].pos.x,lights[i].pos.y,lights[i].pos.z};r=lights[i].radius;
        },{lo.x,lo.y,lo.z},cellSize,{nx,ny,nz},bins);
        CHECK(bins==legacy);
    }
}

int main(){
    giGpuBvh();
    giChunks();
    staticShadows();
    hybridSdf();
    meshDistance();
    macroVirtual();
    lightBins();
    if(failures){std::fprintf(stderr,"spatium_migrations_render: %d failure(s)\n",failures);return 1;}
    std::puts("spatium_migrations_render: all hierarchies byte-identical");
    return 0;
}
