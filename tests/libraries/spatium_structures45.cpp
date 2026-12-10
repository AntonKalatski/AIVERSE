// SPATIUM stage 45: sparse voxel octree, mesh SDF, SDF primitive BVH, BVH
// rotations, exact quickhull, solid voxelization + convex decomposition and
// exact Delaunay/Voronoi, against brute-force oracles. Standalone (headers only).
#include "engine/spatial/BvhRotations.h"
#include "engine/spatial/ConvexDecomposition.h"
#include "engine/spatial/Delaunay2.h"
#include "engine/spatial/MeshSdf.h"
#include "engine/spatial/SdfPrimitiveBvh.h"
#include "engine/spatial/SparseVoxelOctree.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>
#include <vector>

using namespace aiverse::spatial;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

static void testSvo(){
    std::mt19937 rng(451);
    for(uint32_t L:{3u,6u}){
        const uint32_t s=1u<<L;
        std::vector<uint8_t> occ(size_t(s)*s*s,0);std::vector<uint32_t> val(occ.size(),0);std::vector<SvoVoxel> vox;
        std::uniform_int_distribution<uint32_t> c(0,s-1);
        for(uint32_t k=0;k<s*s/2;++k){const uint32_t x=c(rng),y=c(rng),z=c(rng);const size_t i=(size_t(z)*s+y)*s+x;if(occ[i])continue;occ[i]=1;val[i]=k+1;vox.push_back({{x,y,z},k+1});}
        SparseVoxelOctree o;o.build(L,vox);
        for(uint32_t z=0;z<s;++z)for(uint32_t y=0;y<s;++y)for(uint32_t x=0;x<s;++x){uint32_t v=0;const size_t i=(size_t(z)*s+y)*s+x;CHECK(o.lookup(x,y,z,v)==bool(occ[i]));if(occ[i])CHECK(v==val[i]);}
        std::uniform_real_distribution<float> u(-0.5f*float(s),1.5f*float(s));
        for(int k=0;k<2000;++k){
            GpuSvoRay r;for(int a=0;a<3;++a){r.origin[size_t(a)]=u(rng);r.dir[size_t(a)]=u(rng)-r.origin[size_t(a)];}
            if(k%7==0)r.dir[1]=0;
            r.origin[3]=0;r.dir[3]=1;
            const auto a=o.raycast(r),b=denseRaycastReference(s,occ,val,r);
            CHECK(a.hit==b.hit);if(a.hit&&b.hit){CHECK(a.voxel==b.voxel);CHECK(a.value==b.value);CHECK(a.t==b.t);}
        }
    }
}
static void testMeshSdf(){
    // Icosahedron-free sphere: UV sphere of radius 5; signed distance vs analytic within the chord error.
    std::vector<std::array<float,3>> pos;std::vector<uint32_t> idx;
    const uint32_t nu=64,nv=32;const float pi=3.14159265f;
    pos.push_back({0,0,-5});
    for(uint32_t v=1;v<nv;++v)for(uint32_t u=0;u<nu;++u){const float t=2*pi*float(u)/nu,ph=pi*float(v)/nv;pos.push_back({5*std::sin(ph)*std::cos(t),5*std::sin(ph)*std::sin(t),-5*std::cos(ph)});}
    pos.push_back({0,0,5});
    const uint32_t top=uint32_t(pos.size()-1);
    for(uint32_t u=0;u<nu;++u)idx.insert(idx.end(),{0,1+(u+1)%nu,1+u});
    for(uint32_t v=0;v+2<nv;++v)for(uint32_t u=0;u<nu;++u){const uint32_t a=1+v*nu+u,b=1+v*nu+(u+1)%nu,c=a+nu,d=b+nu;idx.insert(idx.end(),{a,b,d,a,d,c});}
    for(uint32_t u=0;u<nu;++u){const uint32_t base=1+(nv-2)*nu;idx.insert(idx.end(),{base+u,base+(u+1)%nu,top});}
    MeshSdf m;m.build(pos,idx);
    std::mt19937 rng(452);std::uniform_real_distribution<float> u(-9,9);
    size_t inside=0;
    for(int k=0;k<4000;++k){
        const std::array<float,3> p{u(rng),u(rng),u(rng)};
        const float want=std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2])-5,got=m.query(p).distance;
        CHECK(std::abs(got-want)<0.05f);inside+=got<0;
    }
    CHECK(inside>0);
    SdfVolume vol;vol.bake(m,{-8,-8,-8},0.5f,33,33,33);
    for(int k=0;k<1000;++k){const std::array<float,3> p{u(rng)*0.8f,u(rng)*0.8f,u(rng)*0.8f};CHECK(std::abs(vol.sample(p)-m.query(p).distance)<0.1f);}
    const float t=vol.sphereTrace({-8,0.3f,0.2f},{1,0,0},16);
    CHECK(std::abs(t-(8-std::sqrt(25-0.13f)))<0.1f);
}
static void testSdfBvh(){
    std::mt19937 rng(453);std::uniform_real_distribution<float> u(-50,50),r(0.2f,3);
    std::vector<GpuSdfPrimitive> prims(400);
    for(uint32_t k=0;k<prims.size();++k){
        auto& s=prims[k];const float type=float(k%3);
        s.a={u(rng),u(rng),u(rng),type};
        s.b=type==2?std::array<float,4>{s.a[0]+u(rng)*0.1f,s.a[1]+u(rng)*0.1f,s.a[2],0}:std::array<float,4>{r(rng),r(rng),r(rng),0};
        s.c={r(rng)*0.5f,0,0,0};
    }
    SdfPrimitiveBvh b;b.build(prims);
    for(int k=0;k<3000;++k){
        const std::array<float,3> p{u(rng)*1.2f,u(rng)*1.2f,u(rng)*1.2f};
        float best=INFINITY;uint32_t id=~0u;
        for(uint32_t j=0;j<prims.size();++j){const float d=sdfPrimitiveDistance(prims[j],p);if(d<best){best=d;id=j;}}
        const auto h=b.distance(p);CHECK(h.distance==best);CHECK(h.primitive==id);
    }
}
static void testBvhRotations(){
    std::mt19937 rng(454);std::uniform_real_distribution<float> u(0,1000),e(0.5f,20);
    std::vector<std::array<float,6>> boxes(5000);
    for(auto& b:boxes)for(int a=0;a<3;++a){const float c=u(rng),h=e(rng);b[size_t(a)]=c-h;b[size_t(a)+3]=c+h;}
    // Build over shuffled order with a leaf size of 1 after scrambling the centres: a deliberately poor tree.
    FloatBoxHierarchy h;h.build(boxes,2);
    for(auto& b:boxes){const float dx=u(rng)*0.3f-150;b[0]+=dx;b[3]+=dx;}
    for(size_t k=h.nodes.size();k-->0;){
        auto& nd=h.nodes[k];
        if(nd.info[2]==FloatBoxHierarchy::kLeaf){
            for(int a=0;a<3;++a){nd.lo[size_t(a)]=INFINITY;nd.hi[size_t(a)]=-INFINITY;}
            for(uint32_t j=nd.info[0];j<nd.info[0]+nd.info[1];++j)for(int a=0;a<3;++a){nd.lo[size_t(a)]=std::min(nd.lo[size_t(a)],boxes[h.order[j]][size_t(a)]);nd.hi[size_t(a)]=std::max(nd.hi[size_t(a)],boxes[h.order[j]][size_t(a)+3]);}
        }else{const auto un=unionBox(h.nodes[nd.info[2]],h.nodes[nd.info[3]]);nd.lo=un.lo;nd.hi=un.hi;}
    }
    auto nodes=h.nodes;const double before=bvhSurfaceCost(nodes);
    const auto st=optimizeBvhRotations(nodes,8);
    CHECK(bvhSurfaceCost(nodes)<=before);
    // Structure intact: every primitive reachable once, every inner box contains its children.
    std::vector<uint32_t> seen(boxes.size(),0);std::vector<uint32_t> stack{0};
    while(!stack.empty()){
        const auto& nd=nodes[stack.back()];stack.pop_back();
        if(nd.info[2]==FloatBoxHierarchy::kLeaf){for(uint32_t j=nd.info[0];j<nd.info[0]+nd.info[1];++j)++seen[h.order[j]];continue;}
        for(uint32_t c:{nd.info[2],nd.info[3]})for(int a=0;a<3;++a){CHECK(nodes[c].lo[size_t(a)]>=nd.lo[size_t(a)]);CHECK(nodes[c].hi[size_t(a)]<=nd.hi[size_t(a)]);}
        stack.push_back(nd.info[2]);stack.push_back(nd.info[3]);
    }
    for(uint32_t s:seen)CHECK(s==1);
    std::printf("  BVH rotations: %u passes, %u rotations, SAH proxy %.2f -> %.2f\n",st.passes,st.rotations,before,bvhSurfaceCost(nodes));
}
static void testGeometry(){

  std::mt19937 rng(1);
  // hull vs brute planes
  for(int it=0;it<200;++it){
    int n=4+it%40;int R=it%3==0?3:1000;
    std::uniform_int_distribution<int> u(-R,R);
    std::vector<HullPoint> p(n);for(auto&q:p)q={u(rng),u(rng),u(rng)};
    auto h=quickhull3(p);
    std::set<HullPlane> brute;
    for(int i=0;i<n;++i)for(int j=0;j<n;++j)for(int k=0;k<n;++k){if(i==j||j==k||i==k)continue;
      bool pos=false,neg=false;for(int m=0;m<n;++m){auto d=hullOrient(p[i],p[j],p[k],p[m]);pos|=d>0;neg|=d<0;}
      auto pl=hullFacePlane(p[i],p[j],p[k]);if(pl[0]||pl[1]||pl[2])if(!pos&&neg)brute.insert(pl);}
    if(h.flat)continue;
    auto hp=hullPlanes(p,h);
    CHECK(std::vector<HullPlane>(brute.begin(),brute.end())==hp);
    // all points inside
    for(auto&f:h.faces)for(auto&q:p)CHECK(hullOrient(p[f[0]],p[f[1]],p[f[2]],q)<=0);
  }
  {std::vector<HullPoint> c;for(int k=0;k<8;++k)c.push_back({k&1?2:0,k&2?2:0,k&4?2:0});c.push_back({1,1,1});
   auto h=quickhull3(c);CHECK(hullVolume6(c,h)==48);std::printf("  cube vol6=%lld planes=%zu\n",(long long)hullVolume6(c,h),hullPlanes(c,h).size());}
  // Delaunay vs brute empty circle
  for(int it=0;it<60;++it){
    int n=3+it*5;int R=it%4==0?8:5000;std::uniform_int_distribution<int> u(-R,R);
    std::vector<DelaunayPoint> p(n);for(auto&q:p)q={u(rng),u(rng)};
    Delaunay2 d;d.build(p);auto t=d.triangles();
    for(auto&tr:t){CHECK(delaunay_detail::orient(p[tr[0]],p[tr[1]],p[tr[2]])>0);
      for(int m=0;m<n;++m)CHECK(delaunay_detail::incircle(p[tr[0]],p[tr[1]],p[tr[2]],p[m])<=0);}
    // Euler: triangles = 2n - 2 - h for unique points in non-degenerate position (check area sum = hull area)
    // area via 2D hull: sum triangle areas vs hull area by shoelace from fan
    long long area=0;for(auto&tr:t)area+=delaunay_detail::orient(p[tr[0]],p[tr[1]],p[tr[2]]);
    // 2D hull area brute: monotone chain
    std::vector<DelaunayPoint> s=p;std::sort(s.begin(),s.end());s.erase(std::unique(s.begin(),s.end()),s.end());
    std::vector<DelaunayPoint> H(2*s.size());size_t k=0;
    for(size_t i=0;i<s.size();++i){while(k>=2&&delaunay_detail::orient(H[k-2],H[k-1],s[i])<=0)--k;H[k++]=s[i];}
    for(size_t i=s.size()-1,tt=k+1;i>0;--i){while(k>=tt&&delaunay_detail::orient(H[k-2],H[k-1],s[i-1])<=0)--k;H[k++]=s[i-1];}
    long long ha=0;for(size_t i=1;i+1<k;++i)ha+=delaunay_detail::orient(H[0],H[i],H[i+1]);
    CHECK(area==ha);
    if(R==5000){auto f=delaunayFanReference(p);CHECK(f==t);if(f!=t)std::printf("fan %zu vs %zu n=%d\n",f.size(),t.size(),n);}
    auto cells=d.voronoiCells({-6000,-6000},{6000,6000});
    double ca=0;for(auto&c:cells){for(size_t i=0;i<c.size();++i){auto&a=c[i];auto&b=c[(i+1)%c.size()];ca+=a[0]*b[1]-a[1]*b[0];}}
    if(R==5000)CHECK(std::abs(ca/2-144e6)<1);
  }
  // voxelize a box mesh and L shape decomposition
  {
    std::vector<std::array<float,3>> pos;std::vector<uint32_t> idx;
    auto box=[&](float x0,float y0,float z0,float x1,float y1,float z1){uint32_t b=uint32_t(pos.size());
      for(int k=0;k<8;++k)pos.push_back({k&1?x1:x0,k&2?y1:y0,k&4?z1:z0});
      const uint32_t f[12][3]={{0,2,1},{1,2,3},{4,5,6},{5,7,6},{0,1,4},{1,5,4},{2,6,3},{3,6,7},{0,4,2},{2,4,6},{1,3,5},{3,7,5}};
      for(auto&t:f)for(int i=0;i<3;++i)idx.push_back(b+t[i]);};
    box(0,0,0,10,2,2);box(0,2,0,2,10,2);   // L (two touching boxes => internal faces cancel by parity? they coincide; use union shape)
    VoxelGrid g;g.nx=12;g.ny=12;g.nz=4;g.voxel=1;
    auto m=snapMeshToVoxels(pos,idx,g);voxelizeSolid(m,g);
    std::printf("  L voxels=%zu (two boxes, 72 expected)\n",g.count());
    CHECK(g.count()==72);
    auto parts=decomposeVoxels(g);
    std::printf("  parts=%zu\n",parts.size());for(auto&p:parts)std::printf("   part voxels=%zu conc=%.3f verts=%zu\n",p.voxels,p.concavity,p.vertices.size());
    CHECK(parts.size()==2);
  }
  }
int main(){
    testSvo();
    testMeshSdf();
    testSdfBvh();
    testBvhRotations();
    testGeometry();
    if(failures){std::printf("spatium_structures45: %d FAILURES\n",failures);return 1;}
    std::printf("spatium_structures45: all checks passed\n");
    return 0;
}
