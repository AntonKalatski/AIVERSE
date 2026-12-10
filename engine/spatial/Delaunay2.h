#pragma once
#include "Tetrahedralization.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Exact 2D Delaunay triangulation and Voronoi cells (SPATIUM stage 45) of
// integer points with |coordinate| <= kDelaunayCoordLimit. Bowyer-Watson
// insertion in Morton order with a visibility walk; orientation and incircle
// signs are exact (the expansion predicates of Tetrahedralization.h, incircle
// as orient3d of points lifted to the paraboloid). The enclosing triangle has
// vertices at 2^100, far outside every circumcircle an integer triangle can
// have, so dropping it leaves exactly the Delaunay triangulation of the
// input. Cocircular inputs get one valid triangulation (no flips on ties).
// Duplicates are skipped (the first index is kept).
//
// delaunayFanReference: the per-point formulation the GPU twin runs
// (GpuDelaunay2.h): from each point, walk its Delaunay fan from the nearest
// neighbour with exact 64-bit predicates (|coordinate| <= kGpuDelaunayCoordLimit).
// Equal to the triangulation for points in general position; a repeated
// point is represented by its first copy.
// For float sites and approximate Voronoi on a grid see JumpFlood.h; the
// aiverselib `delaunay` is the floating-point variant kept for its callers.
inline constexpr int32_t kDelaunayCoordLimit=1<<20;
inline constexpr int32_t kGpuDelaunayCoordLimit=1<<13;
using DelaunayPoint=std::array<int32_t,2>;
using DelaunayTriangle=std::array<uint32_t,3>;   // CCW, smallest index first

namespace delaunay_detail {
inline std::array<double,3> lift(double x,double y){return {x,y,x*x+y*y};}
} // namespace delaunay_detail

class Delaunay2 {
    struct Tri {uint32_t v[3];uint32_t n[3];bool alive=true;};
    std::vector<std::array<double,2>> p_;   // input points + 3 super vertices
    std::vector<Tri> tris_;
    std::vector<uint32_t> free_;
    uint32_t n_=0,last_=0;
    static constexpr uint32_t kNone=0xffffffffu;
    int orient(uint32_t a,uint32_t b,uint32_t c)const{
        return exact_predicates::orient2dExact({p_[a][0],p_[a][1],0},{p_[b][0],p_[b][1],0},{p_[c][0],p_[c][1],0},0,1);
    }
    // > 0: d strictly inside the circumcircle of CCW (a,b,c).
    int incircle(uint32_t a,uint32_t b,uint32_t c,uint32_t d)const{
        using delaunay_detail::lift;
        return -exact_predicates::orient3d(lift(p_[a][0],p_[a][1]),lift(p_[b][0],p_[b][1]),lift(p_[c][0],p_[c][1]),lift(p_[d][0],p_[d][1]));
    }
    uint32_t make(uint32_t a,uint32_t b,uint32_t c){
        Tri t{{a,b,c},{kNone,kNone,kNone},true};
        if(!free_.empty()){const uint32_t i=free_.back();free_.pop_back();tris_[i]=t;return i;}
        tris_.push_back(t);return uint32_t(tris_.size()-1);
    }
    uint32_t locate(uint32_t q)const{
        uint32_t t=last_;
        if(!tris_[t].alive)for(t=0;!tris_[t].alive;++t){}
        for(size_t guard=0;guard<tris_.size()*4+16;++guard){
            const Tri& T=tris_[t];bool moved=false;
            for(int i=0;i<3;++i)if(orient(T.v[(i+1)%3],T.v[(i+2)%3],q)<0&&T.n[i]!=kNone){t=T.n[i];moved=true;break;}
            if(!moved)return t;
        }
        return t;
    }
    bool insert(uint32_t q){
        const uint32_t t0=locate(q);
        for(uint32_t v:tris_[t0].v)if(p_[v]==p_[q])return false;
        std::vector<uint32_t> cavity{t0},stack{t0};
        std::vector<uint8_t> in(tris_.size(),0);in[t0]=1;
        while(!stack.empty()){
            const uint32_t t=stack.back();stack.pop_back();
            for(uint32_t nb:tris_[t].n){
                if(nb==kNone||in[nb])continue;
                const Tri& N=tris_[nb];
                if(incircle(N.v[0],N.v[1],N.v[2],q)>0){in[nb]=1;cavity.push_back(nb);stack.push_back(nb);}
                else in[nb]=2;
            }
        }
        struct Edge {uint32_t a,b,outside;};
        std::vector<Edge> boundary;
        for(uint32_t t:cavity)for(int i=0;i<3;++i){
            const uint32_t nb=tris_[t].n[i];
            if(nb==kNone||in[nb]!=1)boundary.push_back({tris_[t].v[(i+1)%3],tris_[t].v[(i+2)%3],nb});
        }
        for(uint32_t t:cavity){tris_[t].alive=false;free_.push_back(t);}
        std::vector<std::pair<uint32_t,uint32_t>> byStart,byEnd;   // vertex -> new triangle
        for(const auto& e:boundary){
            const uint32_t nt=make(e.a,e.b,q);
            tris_[nt].n[2]=e.outside;
            if(e.outside!=kNone){
                Tri& O=tris_[e.outside];
                for(int i=0;i<3;++i)if(O.v[(i+1)%3]==e.b&&O.v[(i+2)%3]==e.a)O.n[i]=nt;
            }
            byStart.push_back({e.a,nt});byEnd.push_back({e.b,nt});
        }
        auto find=[](const std::vector<std::pair<uint32_t,uint32_t>>& m,uint32_t v){for(const auto& [k,t]:m)if(k==v)return t;return kNone;};
        for(const auto& [a,nt]:byStart){
            Tri& T=tris_[nt];
            T.n[0]=find(byStart,T.v[1]);   // across (b, q): the triangle starting at b
            T.n[1]=find(byEnd,a);          // across (q, a): the triangle ending at a
        }
        last_=byStart.front().second;
        return true;
    }
public:
    void build(std::span<const DelaunayPoint> points){
        n_=uint32_t(points.size());p_.clear();tris_.clear();free_.clear();last_=0;
        for(const auto& q:points){
            if(std::abs(q[0])>kDelaunayCoordLimit||std::abs(q[1])>kDelaunayCoordLimit)throw std::invalid_argument("delaunay coordinate limit");
            p_.push_back({double(q[0]),double(q[1])});
        }
        const double S=std::ldexp(1.0,100);
        p_.push_back({-S,-S});p_.push_back({2*S,-S});p_.push_back({-S,2*S});
        make(n_,n_+1,n_+2);
        std::vector<uint32_t> order(n_);
        for(uint32_t i=0;i<n_;++i)order[i]=i;
        auto morton=[&](uint32_t i){
            const uint32_t x=uint32_t(points[i][0]+kDelaunayCoordLimit),y=uint32_t(points[i][1]+kDelaunayCoordLimit);
            uint64_t k=0;for(int b=0;b<22;++b)k|=(uint64_t((x>>b)&1u)<<(2*b))|(uint64_t((y>>b)&1u)<<(2*b+1));
            return k;
        };
        std::stable_sort(order.begin(),order.end(),[&](uint32_t a,uint32_t b){return morton(a)<morton(b);});
        for(uint32_t q:order)insert(q);
    }
    // Triangles over input points: CCW, rotated so the smallest index is first, sorted.
    std::vector<DelaunayTriangle> triangles()const{
        std::vector<DelaunayTriangle> out;
        for(const auto& t:tris_){
            if(!t.alive||t.v[0]>=n_||t.v[1]>=n_||t.v[2]>=n_)continue;
            DelaunayTriangle d{t.v[0],t.v[1],t.v[2]};
            while(d[0]>d[1]||d[0]>d[2])d={d[1],d[2],d[0]};
            out.push_back(d);
        }
        std::sort(out.begin(),out.end());
        return out;
    }
    // Sorted Delaunay neighbours of every input point.
    std::vector<std::vector<uint32_t>> neighbors()const{
        std::vector<std::vector<uint32_t>> nb(n_);
        for(const auto& t:triangles())for(int i=0;i<3;++i){nb[t[size_t(i)]].push_back(t[size_t((i+1)%3)]);nb[t[size_t(i)]].push_back(t[size_t((i+2)%3)]);}
        for(auto& v:nb){std::sort(v.begin(),v.end());v.erase(std::unique(v.begin(),v.end()),v.end());}
        return nb;
    }
    // Voronoi cell of every input point clipped to [lo, hi] (CCW polygon, double).
    std::vector<std::vector<std::array<double,2>>> voronoiCells(std::array<double,2> lo,std::array<double,2> hi)const{
        const auto nb=neighbors();
        std::vector<std::vector<std::array<double,2>>> cells(n_);
        for(uint32_t i=0;i<n_;++i){
            std::vector<std::array<double,2>> poly{{lo[0],lo[1]},{hi[0],lo[1]},{hi[0],hi[1]},{lo[0],hi[1]}};
            for(uint32_t j:nb[i]){
                if(p_[j]==p_[i])continue;
                // keep x with (x - m).(pj - pi) <= 0, m the midpoint
                const double nx=p_[j][0]-p_[i][0],ny=p_[j][1]-p_[i][1];
                const double c=nx*(p_[i][0]+p_[j][0])*0.5+ny*(p_[i][1]+p_[j][1])*0.5;
                std::vector<std::array<double,2>> next;
                for(size_t k=0;k<poly.size();++k){
                    const auto& a=poly[k];const auto& b=poly[(k+1)%poly.size()];
                    const double da=nx*a[0]+ny*a[1]-c,db=nx*b[0]+ny*b[1]-c;
                    if(da<=0)next.push_back(a);
                    if((da<=0)!=(db<=0)){const double t=da/(da-db);next.push_back({a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t});}
                }
                poly.swap(next);
                if(poly.empty())break;
            }
            cells[i]=std::move(poly);
        }
        return cells;
    }
};

namespace delaunay_detail {
inline int64_t orient(const DelaunayPoint& a,const DelaunayPoint& b,const DelaunayPoint& c){
    return (int64_t(b[0])-a[0])*(int64_t(c[1])-a[1])-(int64_t(b[1])-a[1])*(int64_t(c[0])-a[0]);
}
inline int64_t incircle(const DelaunayPoint& a,const DelaunayPoint& b,const DelaunayPoint& c,const DelaunayPoint& d){
    const int64_t ax=int64_t(a[0])-d[0],ay=int64_t(a[1])-d[1],bx=int64_t(b[0])-d[0],by=int64_t(b[1])-d[1],cx=int64_t(c[0])-d[0],cy=int64_t(c[1])-d[1];
    const int64_t al=ax*ax+ay*ay,bl=bx*bx+by*by,cl=cx*cx+cy*cy;
    return al*(bx*cy-by*cx)-bl*(ax*cy-ay*cx)+cl*(ax*by-ay*bx);
}
} // namespace delaunay_detail
// Per-point fan walk (the GPU formulation). Returns the triangles whose
// smallest index is the walking point, CCW, sorted.
inline std::vector<DelaunayTriangle> delaunayFanReference(std::span<const DelaunayPoint> pts,uint32_t maxFan=64){
    using namespace delaunay_detail;
    std::vector<DelaunayTriangle> out;
    const uint32_t n=uint32_t(pts.size());
    for(uint32_t i=0;i<n;++i){
        uint32_t j0=~0u;int64_t best=0;bool shadowed=false;
        for(uint32_t m=0;m<n;++m){
            if(m==i)continue;
            if(pts[m]==pts[i]){shadowed|=m<i;continue;}
            const int64_t dx=int64_t(pts[m][0])-pts[i][0],dy=int64_t(pts[m][1])-pts[i][1],d=dx*dx+dy*dy;
            if(j0==~0u||d<best){best=d;j0=m;}
        }
        if(j0==~0u||shadowed)continue;   // a duplicate defers to its first copy (as Delaunay2 does)
        auto emit=[&](uint32_t a,uint32_t b,uint32_t c){if(a<b&&a<c)out.push_back({a,b,c});};
        uint32_t cur=j0;bool closed=false;
        for(uint32_t s=0;s<maxFan;++s){   // counter-clockwise
            uint32_t k=~0u;
            for(uint32_t m=0;m<n;++m){
                if(m==i||m==cur||orient(pts[i],pts[cur],pts[m])<=0)continue;
                if(k==~0u||incircle(pts[i],pts[cur],pts[k],pts[m])>0)k=m;
            }
            if(k==~0u)break;
            emit(i,cur,k);cur=k;
            if(cur==j0){closed=true;break;}
        }
        if(closed)continue;
        cur=j0;
        for(uint32_t s=0;s<maxFan;++s){   // clockwise, from the nearest neighbour to the hull
            uint32_t k=~0u;
            for(uint32_t m=0;m<n;++m){
                if(m==i||m==cur||orient(pts[i],pts[cur],pts[m])>=0)continue;
                if(k==~0u||incircle(pts[i],pts[k],pts[cur],pts[m])>0)k=m;
            }
            if(k==~0u)break;
            emit(i,k,cur);cur=k;
        }
    }
    for(auto& d:out)while(d[0]>d[1]||d[0]>d[2])d={d[1],d[2],d[0]};
    std::sort(out.begin(),out.end());
    out.erase(std::unique(out.begin(),out.end()),out.end());
    return out;
}

} // namespace aiverse::spatial
