#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Exact 3D convex hull (quickhull, SPATIUM stage 45) of integer points with
// |coordinate| <= kHullCoordLimit, so every orientation determinant is an
// exact int64. Quickhull: start from an extreme tetrahedron, give every
// outside point to one face it sees, repeatedly take a face's farthest
// conflict point (largest exact determinant, ties lowest index), carve the
// faces it sees and fan the horizon. Faces are CCW seen from outside;
// coplanar faces are triangulated, so compare hulls by hullPlanes() (unique
// gcd-normalised supporting planes), not by the triangle list.
// Degenerate input (all points coplanar or fewer than 4 distinct) gives an
// empty hull with `flat` set. GPU twin: GpuConvexHull.h.
inline constexpr int32_t kHullCoordLimit=1<<17;
using HullPoint=std::array<int32_t,3>;
struct ConvexHull3 {
    std::vector<std::array<uint32_t,3>> faces;   // input indices, CCW outward
    std::vector<uint32_t> vertices;              // sorted input indices on the hull
    bool flat=false;
};
inline int64_t hullAbs(int64_t x){return x<0?-x:x;}
// det[b-a; c-a; d-a] (positive: d above the plane of a,b,c with CCW normal).
inline int64_t hullOrient(const HullPoint& a,const HullPoint& b,const HullPoint& c,const HullPoint& d){
    const int64_t bx=int64_t(b[0])-a[0],by=int64_t(b[1])-a[1],bz=int64_t(b[2])-a[2];
    const int64_t cx=int64_t(c[0])-a[0],cy=int64_t(c[1])-a[1],cz=int64_t(c[2])-a[2];
    const int64_t dx=int64_t(d[0])-a[0],dy=int64_t(d[1])-a[1],dz=int64_t(d[2])-a[2];
    return dx*(by*cz-bz*cy)+dy*(bz*cx-bx*cz)+dz*(bx*cy-by*cx);
}
inline ConvexHull3 quickhull3(std::span<const HullPoint> pts){
    ConvexHull3 out;
    for(const auto& p:pts)for(int32_t x:p)if(x<-kHullCoordLimit||x>kHullCoordLimit)throw std::invalid_argument("hull coordinate limit");
    const uint32_t n=uint32_t(pts.size());
    if(n<4){out.flat=true;return out;}
    // Initial tetrahedron: extreme x pair, farthest from that line, farthest from that plane.
    uint32_t i0=0,i1=0;
    for(uint32_t i=1;i<n;++i){if(pts[i]<pts[i0])i0=i;if(pts[i1]<pts[i])i1=i;}
    if(pts[i0]==pts[i1]){out.flat=true;return out;}
    auto crossLen2=[&](uint32_t k){
        const int64_t ux=int64_t(pts[i1][0])-pts[i0][0],uy=int64_t(pts[i1][1])-pts[i0][1],uz=int64_t(pts[i1][2])-pts[i0][2];
        const int64_t vx=int64_t(pts[k][0])-pts[i0][0],vy=int64_t(pts[k][1])-pts[i0][1],vz=int64_t(pts[k][2])-pts[i0][2];
        const int64_t a=uy*vz-uz*vy,b=uz*vx-ux*vz,c=ux*vy-uy*vx;
        return std::array<int64_t,3>{a,b,c};
    };
    uint32_t i2=n;std::array<int64_t,3> best{};
    auto bigger=[](const std::array<int64_t,3>& a,const std::array<int64_t,3>& b){   // |a|^2 > |b|^2 without overflow: compare per max component
        const auto m=[](const std::array<int64_t,3>& v){int64_t r=0;for(auto x:v)r=std::max(r,hullAbs(x));return r;};
        return m(a)>m(b);
    };
    for(uint32_t k=0;k<n;++k){const auto c=crossLen2(k);if((c[0]||c[1]||c[2])&&(i2==n||bigger(c,best))){best=c;i2=k;}}
    if(i2==n){out.flat=true;return out;}
    uint32_t i3=n;int64_t bestD=0;
    for(uint32_t k=0;k<n;++k){const int64_t d=hullAbs(hullOrient(pts[i0],pts[i1],pts[i2],pts[k]));if(d>bestD){bestD=d;i3=k;}}
    if(i3==n){out.flat=true;return out;}
    struct Face {uint32_t v[3];bool alive=true;std::vector<uint32_t> outside;};
    std::vector<Face> faces;
    auto addFace=[&](uint32_t a,uint32_t b,uint32_t c){faces.push_back({{a,b,c},true,{}});return uint32_t(faces.size()-1);};
    if(hullOrient(pts[i0],pts[i1],pts[i2],pts[i3])>0)std::swap(i1,i2);   // i3 below (i0,i1,i2)
    addFace(i0,i1,i2);addFace(i0,i3,i1);addFace(i1,i3,i2);addFace(i2,i3,i0);
    auto above=[&](const Face& f,uint32_t p){return hullOrient(pts[f.v[0]],pts[f.v[1]],pts[f.v[2]],pts[p]);};
    // Assign every point to the first face that sees it.
    auto assign=[&](uint32_t p,const std::vector<uint32_t>& candidates){
        for(uint32_t f:candidates)if(faces[f].alive&&above(faces[f],p)>0){faces[f].outside.push_back(p);return;}
    };
    {std::vector<uint32_t> all{0,1,2,3};for(uint32_t p=0;p<n;++p)if(p!=i0&&p!=i1&&p!=i2&&p!=i3)assign(p,all);}
    for(size_t guard=0;guard<size_t(n)*8+64;++guard){
        uint32_t fi=uint32_t(faces.size());
        for(uint32_t f=0;f<faces.size();++f)if(faces[f].alive&&!faces[f].outside.empty()){fi=f;break;}
        if(fi==faces.size())break;
        uint32_t eye=faces[fi].outside[0];int64_t far=above(faces[fi],eye);
        for(uint32_t p:faces[fi].outside){const int64_t d=above(faces[fi],p);if(d>far||(d==far&&p<eye)){far=d;eye=p;}}
        // Visible set (connected through edges, exact test).
        std::vector<uint32_t> visible,orphans;
        for(uint32_t f=0;f<faces.size();++f)if(faces[f].alive&&above(faces[f],eye)>0)visible.push_back(f);
        // Horizon: directed edges of visible faces whose twin is not visible.
        std::vector<std::pair<uint32_t,uint32_t>> edges;
        for(uint32_t f:visible)for(int k=0;k<3;++k)edges.push_back({faces[f].v[k],faces[f].v[(k+1)%3]});
        std::vector<std::pair<uint32_t,uint32_t>> horizon;
        for(const auto& e:edges)if(std::find(edges.begin(),edges.end(),std::pair<uint32_t,uint32_t>{e.second,e.first})==edges.end())horizon.push_back(e);
        for(uint32_t f:visible){faces[f].alive=false;for(uint32_t p:faces[f].outside)if(p!=eye)orphans.push_back(p);faces[f].outside.clear();}
        std::vector<uint32_t> fresh;
        for(const auto& e:horizon)fresh.push_back(addFace(e.first,e.second,eye));
        std::sort(orphans.begin(),orphans.end());
        for(uint32_t p:orphans)assign(p,fresh);
    }
    for(const auto& f:faces)if(f.alive){out.faces.push_back({f.v[0],f.v[1],f.v[2]});for(uint32_t v:f.v)out.vertices.push_back(v);}
    std::sort(out.vertices.begin(),out.vertices.end());
    out.vertices.erase(std::unique(out.vertices.begin(),out.vertices.end()),out.vertices.end());
    return out;
}
// Supporting plane n.x = d of face (a,b,c), outward normal, gcd-normalised.
using HullPlane=std::array<int64_t,4>;
inline HullPlane hullFacePlane(const HullPoint& a,const HullPoint& b,const HullPoint& c){
    const int64_t ux=int64_t(b[0])-a[0],uy=int64_t(b[1])-a[1],uz=int64_t(b[2])-a[2];
    const int64_t vx=int64_t(c[0])-a[0],vy=int64_t(c[1])-a[1],vz=int64_t(c[2])-a[2];
    HullPlane p{uy*vz-uz*vy,uz*vx-ux*vz,ux*vy-uy*vx,0};
    p[3]=p[0]*a[0]+p[1]*a[1]+p[2]*a[2];
    int64_t g=0;for(auto x:p)g=std::gcd(g,hullAbs(x));
    if(g>1)for(auto& x:p)x/=g;
    return p;
}
inline std::vector<HullPlane> hullPlanes(std::span<const HullPoint> pts,const ConvexHull3& h){
    std::vector<HullPlane> planes;
    for(const auto& f:h.faces)planes.push_back(hullFacePlane(pts[f[0]],pts[f[1]],pts[f[2]]));
    std::sort(planes.begin(),planes.end());
    planes.erase(std::unique(planes.begin(),planes.end()),planes.end());
    return planes;
}
// Six times the hull volume (exact).
inline int64_t hullVolume6(std::span<const HullPoint> pts,const ConvexHull3& h){
    if(h.faces.empty())return 0;
    const HullPoint& o=pts[h.faces[0][0]];
    int64_t v=0;
    for(const auto& f:h.faces)v+=hullOrient(o,pts[f[0]],pts[f[1]],pts[f[2]]);
    return v;   // faces CCW outward: every tetra (o, face) has non-negative orientation
}

} // namespace aiverse::spatial
