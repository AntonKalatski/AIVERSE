#pragma once
#include "ConvexHull3.h"
#include <cmath>

namespace aiverse::spatial {

// Approximate convex decomposition (V-HACD-like, SPATIUM stage 45).
//  1. Solid voxelization (voxelizeSolid): the mesh is snapped to a lattice of
//     half voxels (even coordinates); a voxel is inside when the +z ray from
//     its centre (odd coordinates) crosses the surface an odd number of
//     times. Crossings use exact integer barycentrics and a top-left edge
//     rule, so watertight meshes give exact, platform-independent grids.
//     GPU twin: GpuMeshVoxelizer.h (bit-identical).
//  2. Recursive split: a part's concavity is (hull volume - voxel volume) /
//     total voxel volume, the hull being the exact quickhull of its voxels'
//     corners. A part above the threshold is cut by the axis-aligned voxel
//     plane (sampled candidates) that minimises the summed concavity of the
//     two halves (ties: lower axis, lower plane), until the hull budget or
//     depth limit. Output: one convex hull (vertices in mesh units) per part.
struct VoxelGrid {
    uint32_t nx=0,ny=0,nz=0;
    std::array<float,3> origin{};
    float voxel=1;
    std::vector<uint8_t> solid;   // x fastest
    size_t index(uint32_t x,uint32_t y,uint32_t z)const{return (size_t(z)*ny+y)*nx+x;}
    size_t count()const{size_t c=0;for(uint8_t v:solid)c+=v!=0;return c;}
};
// Snapped mesh: integer vertices on the half-voxel lattice (2*voxel units, even).
struct SnappedMesh {
    std::vector<std::array<int32_t,3>> vertices;
    std::vector<std::array<uint32_t,3>> triangles;
};
inline constexpr uint32_t kVoxelizeMaxResolution=1024;
// Snap to the lattice of the grid: lattice = 2*(p-origin)/voxel rounded to even.
inline SnappedMesh snapMeshToVoxels(std::span<const std::array<float,3>> positions,std::span<const uint32_t> indices,const VoxelGrid& g){
    SnappedMesh m;
    for(const auto& p:positions){
        std::array<int32_t,3> q{};
        for(int a=0;a<3;++a)q[size_t(a)]=2*int32_t(std::lround((p[size_t(a)]-g.origin[size_t(a)])/g.voxel));
        m.vertices.push_back(q);
    }
    for(size_t t=0;t+2<indices.size();t+=3)m.triangles.push_back({indices[t],indices[t+1],indices[t+2]});
    return m;
}
namespace voxel_detail {
// Top-left ownership of the directed 2D edge (dx,dy) of a CCW triangle.
inline bool ownsEdge(int64_t dx,int64_t dy){return dy>0||(dy==0&&dx<0);}
// +z crossing of the column through (px,py) above pz (odd lattice coordinates).
inline bool crossesAbove(const SnappedMesh& m,const std::array<uint32_t,3>& t,int64_t px,int64_t py,int64_t pz){
    const auto& A=m.vertices[t[0]];const auto& B=m.vertices[t[1]];const auto& C=m.vertices[t[2]];
    auto orient=[&](const std::array<int32_t,3>& u,const std::array<int32_t,3>& v){
        return (int64_t(v[0])-u[0])*(py-u[1])-(int64_t(v[1])-u[1])*(px-u[0]);
    };
    int64_t w0=orient(B,C),w1=orient(C,A),w2=orient(A,B);
    int64_t area=w0+w1+w2;
    if(area==0)return false;
    const int64_t sgn=area>0?1:-1;
    // Edges in CCW order of the projected triangle.
    const std::array<int32_t,3>* V[3]={&A,&B,&C};
    if(sgn<0){w0=-w0;w1=-w1;w2=-w2;area=-area;std::swap(V[1],V[2]);std::swap(w1,w2);}
    const int64_t w[3]={w0,w1,w2};   // w[i] opposite V[i]: edge V[i+1]->V[i+2]
    for(int i=0;i<3;++i){
        if(w[i]<0)return false;
        if(w[i]==0){
            const auto& u=*V[(i+1)%3];const auto& v=*V[(i+2)%3];
            if(!ownsEdge(int64_t(v[0])-u[0],int64_t(v[1])-u[1]))return false;
        }
    }
    const int64_t num=w[0]*(*V[0])[2]+w[1]*(*V[1])[2]+w[2]*(*V[2])[2];
    return num>pz*area;
}
} // namespace voxel_detail
// Grid of nx*ny*nz voxels of size `voxel` from origin. Lattice coordinates of
// the snapped mesh must stay within +-2^12 (resolution <= 1024 voxels plus margin).
inline void voxelizeSolid(const SnappedMesh& m,VoxelGrid& g){
    if(!g.nx||!g.ny||!g.nz||g.nx>kVoxelizeMaxResolution||g.ny>kVoxelizeMaxResolution||g.nz>kVoxelizeMaxResolution)throw std::invalid_argument("voxel grid");
    for(const auto& v:m.vertices)for(int32_t x:v)if(std::abs(x)>4096)throw std::invalid_argument("snapped mesh exceeds the exact lattice");
    g.solid.assign(size_t(g.nx)*g.ny*g.nz,0);
    for(uint32_t y=0;y<g.ny;++y)for(uint32_t x=0;x<g.nx;++x){
        const int64_t px=2*int64_t(x)+1,py=2*int64_t(y)+1;
        // Triangles whose projection may contain the column, then parity per voxel.
        std::vector<uint32_t> hits;
        for(uint32_t t=0;t<m.triangles.size();++t){
            const auto& tr=m.triangles[t];
            int64_t lo[2]={INT64_MAX,INT64_MAX},hi[2]={INT64_MIN,INT64_MIN};
            for(uint32_t k=0;k<3;++k)for(int a=0;a<2;++a){lo[a]=std::min<int64_t>(lo[a],m.vertices[tr[k]][size_t(a)]);hi[a]=std::max<int64_t>(hi[a],m.vertices[tr[k]][size_t(a)]);}
            if(px<lo[0]||px>hi[0]||py<lo[1]||py>hi[1])continue;
            hits.push_back(t);
        }
        for(uint32_t z=0;z<g.nz;++z){
            const int64_t pz=2*int64_t(z)+1;
            uint32_t c=0;for(uint32_t t:hits)c+=voxel_detail::crossesAbove(m,m.triangles[t],px,py,pz);
            g.solid[g.index(x,y,z)]=uint8_t(c&1u);
        }
    }
}
struct ConvexPart {
    std::vector<std::array<float,3>> vertices;   // hull vertices in mesh units
    std::vector<std::array<uint32_t,3>> faces;   // into vertices, CCW outward
    size_t voxels=0;
    double concavity=0;
};
struct ConvexDecompositionParams {
    double concavity=0.04;   // stop when (hull - voxels) / total <= this
    uint32_t maxHulls=16,maxDepth=8,planesPerAxis=8;
};
namespace decomposition_detail {
struct Part {std::array<uint32_t,3> lo,hi;};   // voxel box, half open
struct Eval {ConvexHull3 hull;std::vector<HullPoint> pts;int64_t vol6=0;size_t voxels=0;};
inline Eval evaluate(const VoxelGrid& g,const Part& p){
    Eval e;
    // Corners of surface voxels only (interior corners cannot be hull vertices).
    std::vector<uint8_t> mark;
    for(uint32_t z=p.lo[2];z<p.hi[2];++z)for(uint32_t y=p.lo[1];y<p.hi[1];++y)for(uint32_t x=p.lo[0];x<p.hi[0];++x){
        if(!g.solid[g.index(x,y,z)])continue;
        ++e.voxels;
        auto in=[&](int64_t a,int64_t b,int64_t c){
            return a>=int64_t(p.lo[0])&&b>=int64_t(p.lo[1])&&c>=int64_t(p.lo[2])&&a<int64_t(p.hi[0])&&b<int64_t(p.hi[1])&&c<int64_t(p.hi[2])&&g.solid[g.index(uint32_t(a),uint32_t(b),uint32_t(c))];
        };
        if(in(x-1,y,z)&&in(x+1,y,z)&&in(x,y-1,z)&&in(x,y+1,z)&&in(x,y,z-1)&&in(x,y,z+1))continue;
        for(int k=0;k<8;++k)e.pts.push_back({int32_t(x+(k&1)),int32_t(y+((k>>1)&1)),int32_t(z+((k>>2)&1))});
    }
    std::sort(e.pts.begin(),e.pts.end());e.pts.erase(std::unique(e.pts.begin(),e.pts.end()),e.pts.end());
    if(e.pts.size()>=4){e.hull=quickhull3(e.pts);e.vol6=hullAbs(hullVolume6(e.pts,e.hull));}
    return e;
}
inline double concavityOf(const Eval& e,size_t total){return total?std::max(0.0,(double(e.vol6)/6.0-double(e.voxels))/double(total)):0.0;}
} // namespace decomposition_detail
inline std::vector<ConvexPart> decomposeVoxels(const VoxelGrid& g,const ConvexDecompositionParams& params={}){
    using namespace decomposition_detail;
    std::vector<ConvexPart> out;
    const size_t total=g.count();
    if(!total)return out;
    struct Task {Part part;uint32_t depth;};
    std::vector<Task> pending{{{{0,0,0},{g.nx,g.ny,g.nz}},0}};
    std::vector<std::pair<Part,Eval>> done;
    while(!pending.empty()){
        const Task t=pending.front();pending.erase(pending.begin());
        Eval e=evaluate(g,t.part);
        if(!e.voxels)continue;
        const double c=concavityOf(e,total);
        const bool budget=done.size()+pending.size()+2>params.maxHulls;
        if(c<=params.concavity||t.depth>=params.maxDepth||budget){done.push_back({t.part,std::move(e)});continue;}
        double best=INFINITY;Part bestA{},bestB{};
        for(int axis=0;axis<3;++axis){
            const uint32_t lo=t.part.lo[size_t(axis)],hi=t.part.hi[size_t(axis)];
            if(hi-lo<2)continue;
            const uint32_t steps=std::min(params.planesPerAxis,hi-lo-1);
            for(uint32_t s=1;s<=steps;++s){
                const uint32_t cut=lo+uint32_t(uint64_t(hi-lo)*s/(steps+1));
                if(cut<=lo||cut>=hi)continue;
                Part a=t.part,b=t.part;a.hi[size_t(axis)]=cut;b.lo[size_t(axis)]=cut;
                const double score=concavityOf(evaluate(g,a),total)+concavityOf(evaluate(g,b),total);
                if(score<best){best=score;bestA=a;bestB=b;}
            }
        }
        if(!(best<c)){done.push_back({t.part,std::move(e)});continue;}
        pending.push_back({bestA,t.depth+1});pending.push_back({bestB,t.depth+1});
    }
    for(auto& [part,e]:done){
        ConvexPart cp;cp.voxels=e.voxels;cp.concavity=concavityOf(e,total);
        std::vector<uint32_t> remap(e.pts.size(),~0u);
        for(uint32_t v:e.hull.vertices){
            remap[v]=uint32_t(cp.vertices.size());
            cp.vertices.push_back({g.origin[0]+g.voxel*float(e.pts[v][0]),g.origin[1]+g.voxel*float(e.pts[v][1]),g.origin[2]+g.voxel*float(e.pts[v][2])});
        }
        for(const auto& f:e.hull.faces)cp.faces.push_back({remap[f[0]],remap[f[1]],remap[f[2]]});
        out.push_back(std::move(cp));
    }
    return out;
}

} // namespace aiverse::spatial
