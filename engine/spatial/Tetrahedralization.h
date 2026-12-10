#pragma once
#include "SpaceFillingCurve.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Exact geometric predicates on double coordinates (every float converts to
// double exactly). A double evaluation with a conservative error bound
// decides the clear cases; the rest is evaluated exactly with Shewchuk-style
// floating-point expansions (two-sum / fma two-product, zero-eliminated,
// nonoverlapping), so the returned sign is the exact sign of the determinant
// on every platform. Inputs must be finite and below ~1e60 in magnitude so
// the fifth-degree insphere terms neither overflow nor underflow.
//
// orient3d(a,b,c,d) = det[b-a; c-a; d-a]: positive when d lies on the side
// of triangle (a,b,c) its normal (b-a)x(c-a) points to.
// insphere(a,b,c,d,e) = det of rows [p-e, |p-e|^2] for p = a,b,c,d: for a
// tetrahedron with orient3d(a,b,c,d) > 0 it is negative when e lies strictly
// inside the circumsphere, positive when strictly outside, zero on it.
namespace exact_predicates {

using Expansion=std::vector<double>;

inline void twoSum(double a,double b,double& x,double& y){
    x=a+b;const double bv=x-a;const double av=x-bv;y=(a-av)+(b-bv);
}
inline void twoProduct(double a,double b,double& x,double& y){x=a*b;y=std::fma(a,b,-x);}
inline Expansion difference(double a,double b){
    double x,y;twoSum(a,-b,x,y);
    Expansion e;if(y!=0)e.push_back(y);if(x!=0)e.push_back(x);
    return e;
}
inline void growInto(Expansion& e,double b){
    double q=b;std::size_t out=0;
    for(std::size_t i=0;i<e.size();++i){
        double qn,h;twoSum(q,e[i],qn,h);
        if(h!=0)e[out++]=h;
        q=qn;
    }
    e.resize(out);
    if(q!=0)e.push_back(q);
}
inline Expansion add(Expansion e,const Expansion& f){for(double x:f)growInto(e,x);return e;}
inline Expansion negate(Expansion e){for(double& x:e)x=-x;return e;}
inline Expansion sub(const Expansion& e,const Expansion& f){return add(e,negate(f));}
inline Expansion scale(const Expansion& e,double b){
    Expansion h;
    if(e.empty()||b==0)return h;
    double q,hh;twoProduct(e[0],b,q,hh);
    if(hh!=0)h.push_back(hh);
    for(std::size_t i=1;i<e.size();++i){
        double p1,p0,s;
        twoProduct(e[i],b,p1,p0);
        twoSum(q,p0,s,hh);if(hh!=0)h.push_back(hh);
        twoSum(p1,s,q,hh);if(hh!=0)h.push_back(hh);
    }
    if(q!=0)h.push_back(q);
    return h;
}
inline Expansion mul(const Expansion& e,const Expansion& f){
    Expansion r;
    for(double x:f)r=add(std::move(r),scale(e,x));
    return r;
}
inline int sign(const Expansion& e){return e.empty()?0:(e.back()>0?1:-1);}

using P3=std::array<double,3>;
using Row=std::array<Expansion,3>;
inline Expansion det3(const Row& r0,const Row& r1,const Row& r2){
    const Expansion c0=sub(mul(r1[1],r2[2]),mul(r1[2],r2[1]));
    const Expansion c1=sub(mul(r1[0],r2[2]),mul(r1[2],r2[0]));
    const Expansion c2=sub(mul(r1[0],r2[1]),mul(r1[1],r2[0]));
    return add(sub(mul(r0[0],c0),mul(r0[1],c1)),mul(r0[2],c2));
}
inline Row rowDiff(const P3& p,const P3& o){return {difference(p[0],o[0]),difference(p[1],o[1]),difference(p[2],o[2])};}

inline int orient3dExact(const P3& a,const P3& b,const P3& c,const P3& d){
    return sign(det3(rowDiff(b,a),rowDiff(c,a),rowDiff(d,a)));
}
inline int insphereExact(const P3& a,const P3& b,const P3& c,const P3& d,const P3& e){
    const Row r[4]={rowDiff(a,e),rowDiff(b,e),rowDiff(c,e),rowDiff(d,e)};
    Expansion total;
    for(int i=0;i<4;++i){
        const Expansion lift=add(add(mul(r[i][0],r[i][0]),mul(r[i][1],r[i][1])),mul(r[i][2],r[i][2]));
        int o[3],k=0;for(int j=0;j<4;++j)if(j!=i)o[k++]=j;
        const Expansion term=mul(lift,det3(r[o[0]],r[o[1]],r[o[2]]));
        total=(i&1)?add(std::move(total),term):sub(total,term);   // (-1)^(i+3)
    }
    return sign(total);
}
// Exact sign of (b-a) x (c-a) restricted to the coordinate plane (i, j).
inline int orient2dExact(const P3& a,const P3& b,const P3& c,int i,int j){
    return sign(sub(mul(difference(b[i],a[i]),difference(c[j],a[j])),mul(difference(b[j],a[j]),difference(c[i],a[i]))));
}

inline int orient3d(const P3& a,const P3& b,const P3& c,const P3& d){
    const double m[3][3]={{b[0]-a[0],b[1]-a[1],b[2]-a[2]},{c[0]-a[0],c[1]-a[1],c[2]-a[2]},{d[0]-a[0],d[1]-a[1],d[2]-a[2]}};
    const double x0=m[1][1]*m[2][2],x1=m[1][2]*m[2][1],y0=m[1][0]*m[2][2],y1=m[1][2]*m[2][0],z0=m[1][0]*m[2][1],z1=m[1][1]*m[2][0];
    const double det=m[0][0]*(x0-x1)-m[0][1]*(y0-y1)+m[0][2]*(z0-z1);
    const double perm=std::fabs(m[0][0])*(std::fabs(x0)+std::fabs(x1))+std::fabs(m[0][1])*(std::fabs(y0)+std::fabs(y1))
                     +std::fabs(m[0][2])*(std::fabs(z0)+std::fabs(z1));
    const double bound=1e-14*perm;
    if(det>bound)return 1;
    if(det<-bound)return -1;
    return orient3dExact(a,b,c,d);
}
inline int insphere(const P3& a,const P3& b,const P3& c,const P3& d,const P3& e){
    const P3* p[4]={&a,&b,&c,&d};
    double r[4][3],l[4];
    for(int i=0;i<4;++i){
        for(int k=0;k<3;++k)r[i][k]=(*p[i])[k]-e[k];
        l[i]=r[i][0]*r[i][0]+r[i][1]*r[i][1]+r[i][2]*r[i][2];
    }
    double det=0,perm=0;
    for(int i=0;i<4;++i){
        int o[3],k=0;for(int j=0;j<4;++j)if(j!=i)o[k++]=j;
        const double* A=r[o[0]];const double* B=r[o[1]];const double* C=r[o[2]];
        const double x0=B[1]*C[2],x1=B[2]*C[1],y0=B[0]*C[2],y1=B[2]*C[0],z0=B[0]*C[1],z1=B[1]*C[0];
        const double minor=A[0]*(x0-x1)-A[1]*(y0-y1)+A[2]*(z0-z1);
        const double pm=std::fabs(A[0])*(std::fabs(x0)+std::fabs(x1))+std::fabs(A[1])*(std::fabs(y0)+std::fabs(y1))
                       +std::fabs(A[2])*(std::fabs(z0)+std::fabs(z1));
        det+=((i&1)?1.0:-1.0)*l[i]*minor;
        perm+=l[i]*pm;
    }
    const double bound=1e-13*perm;
    if(det>bound)return 1;
    if(det<-bound)return -1;
    return insphereExact(a,b,c,d,e);
}

} // namespace exact_predicates

// 3D Delaunay tetrahedralization (Bowyer-Watson with an infinite vertex /
// ghost cells for the convex hull) for light probes, volumetric
// interpolation and meshing.
//
// Robustness: all orientation and insphere decisions use the exact
// predicates above. Cospherical ties (lattices of probes are full of them)
// are broken by symbolic perturbation of the lifted coordinate |p|^2: the
// point that is lexicographically smaller by (x, y, z) gets the larger
// infinitesimal lift, so the result is the unique regular triangulation of
// the perturbed points. The tetrahedra are therefore a function of the point
// set alone (not of input order or insertion order), there are no flat
// tetrahedra, and no input point lies strictly inside any circumsphere.
// Duplicates: points with identical coordinates are merged into the lowest
// index (representative()); only representatives are vertices.
// Failure: fewer than four distinct points (TooFewPoints), all points
// collinear or coplanar (Degenerate), non-finite coordinates (NonFinite).
// Output: finite tetrahedra only, each rotated by an even permutation so its
// vertices ascend except possibly the last two (orient3d > 0 is kept), and
// sorted lexicographically. n[i] is the tetrahedron across the face opposite
// v[i], or kNone on the convex hull.
class DelaunayTetrahedralization {
public:
    static constexpr uint32_t kNone=0xffffffffu;
    enum class Status {NotBuilt,Ok,TooFewPoints,Degenerate,NonFinite,TooManyPoints};
    struct Tetrahedron {
        std::array<uint32_t,4> v{};
        std::array<uint32_t,4> n{};
    };
    struct HullFace {uint32_t tet=kNone;uint32_t slot=0;};
    // Point location result. inside: p lies in the closed tetrahedron `tet`
    // and weights are its barycentric coordinates (sum 1, >= 0). Otherwise p
    // is outside the hull: vertices[0..2] / weights[0..2] describe the
    // closest point on the nearest hull face (vertices[3] = kNone, weight 0)
    // and distance is the distance to it. valid is false only without a
    // built triangulation.
    struct Location {
        bool valid=false;
        bool inside=false;
        uint32_t tet=kNone;
        std::array<uint32_t,4> vertices{kNone,kNone,kNone,kNone};
        std::array<float,4> weights{};
        float distance=0;
        uint32_t steps=0;
    };

    Status build(std::span<const std::array<float,3>> points){
        clear();
        if(points.size()>=std::size_t(0x3fffffff)){status_=Status::TooManyPoints;return status_;}
        const uint32_t n=uint32_t(points.size());
        pts_.resize(n);rep_.resize(n);
        for(uint32_t i=0;i<n;++i){
            for(int k=0;k<3;++k){
                if(!std::isfinite(points[i][k])){clear();status_=Status::NonFinite;return status_;}
                pts_[i][std::size_t(k)]=points[i][std::size_t(k)];
            }
        }
        std::vector<uint32_t> byCoord(n);
        for(uint32_t i=0;i<n;++i)byCoord[i]=i;
        std::sort(byCoord.begin(),byCoord.end(),[&](uint32_t a,uint32_t b){
            if(pts_[a]!=pts_[b])return pts_[a]<pts_[b];
            return a<b;
        });
        rank_.assign(n,0);
        for(std::size_t i=0,next=0;i<byCoord.size();++i){
            const uint32_t id=byCoord[i];
            rep_[id]=(i&&pts_[byCoord[i-1]]==pts_[id])?rep_[byCoord[i-1]]:id;
            if(rep_[id]==id)rank_[id]=uint32_t(next++);
        }
        std::vector<uint32_t> order;
        for(uint32_t i=0;i<n;++i)if(rep_[i]==i)order.push_back(i);
        uniqueCount_=order.size();
        if(order.size()<4){status_=Status::TooFewPoints;return status_;}
        spatialSort(order);
        // Initial tetrahedron: first point, second, first non-collinear, first non-coplanar.
        const uint32_t a=order[0],b=order[1];
        std::size_t ci=0,di=0;
        for(std::size_t i=2;i<order.size()&&!ci;++i){
            const auto& c=pts_[order[i]];
            if(exact_predicates::orient2dExact(pts_[a],pts_[b],c,0,1)||exact_predicates::orient2dExact(pts_[a],pts_[b],c,1,2)
               ||exact_predicates::orient2dExact(pts_[a],pts_[b],c,2,0))ci=i;
        }
        if(!ci){status_=Status::Degenerate;return status_;}
        for(std::size_t i=2;i<order.size()&&!di;++i)
            if(i!=ci&&orient(a,b,order[ci],order[i])!=0)di=i;
        if(!di){status_=Status::Degenerate;return status_;}
        initialize(a,b,order[ci],order[di]);
        for(std::size_t i=2;i<order.size();++i)if(i!=ci&&i!=di)insert(order[i]);
        finalize();
        status_=Status::Ok;
        return status_;
    }

    void clear(){
        pts_.clear();rep_.clear();rank_.clear();cells_.clear();alive_.clear();free_.clear();stamp_.clear();state_.clear();
        tets_.clear();hull_.clear();status_=Status::NotBuilt;uniqueCount_=0;epoch_=0;last_=0;
    }
    Status status()const{return status_;}
    const std::vector<Tetrahedron>& tetrahedra()const{return tets_;}
    const std::vector<HullFace>& hullFaces()const{return hull_;}
    std::size_t pointCount()const{return pts_.size();}
    std::size_t vertexCount()const{return uniqueCount_;}
    uint32_t representative(uint32_t id)const{return id<rep_.size()?rep_[id]:kNone;}
    const std::array<double,3>& point(uint32_t id)const{return pts_[id];}

    // Face opposite v[slot], ordered so orient3d(face, q) > 0 for q outside the tetrahedron.
    static std::array<uint32_t,3> outwardFace(const Tetrahedron& t,uint32_t slot){
        std::array<uint32_t,3> f{};int k=0;
        for(uint32_t i=0;i<4;++i)if(i!=slot)f[std::size_t(k++)]=t.v[i];
        if((3-slot)%2==0)std::swap(f[1],f[2]);
        return f;
    }

    // Visibility walk from hintTet (exact orientation tests, faces in slot
    // order), with a linear-scan fallback after tetrahedra().size()+16 steps.
    Location locate(const std::array<float,3>& point,uint32_t hintTet=0)const{
        Location out;
        if(tets_.empty())return out;
        out.valid=true;
        const P3 p{point[0],point[1],point[2]};
        uint32_t c=hintTet<tets_.size()?hintTet:0;
        const std::size_t budget=tets_.size()+16;
        bool found=false,outside=false;
        for(std::size_t step=0;step<budget;++step){
            out.steps=uint32_t(step+1);
            int exit=-1;
            for(int i=0;i<4;++i)if(orientWith(tets_[c],i,p)<0){exit=i;break;}
            if(exit<0){found=true;break;}
            const uint32_t nb=tets_[c].n[std::size_t(exit)];
            if(nb==kNone){outside=true;break;}
            c=nb;
        }
        if(!found&&!outside){
            for(uint32_t t=0;t<tets_.size()&&!found;++t){
                bool in=true;
                for(int i=0;i<4&&in;++i)in=orientWith(tets_[t],i,p)>=0;
                if(in){found=true;c=t;}
            }
        }
        if(found){
            const Tetrahedron& t=tets_[c];
            out.inside=true;out.tet=c;out.vertices=t.v;
            const double whole=orientDouble(pts_[t.v[0]],pts_[t.v[1]],pts_[t.v[2]],pts_[t.v[3]]);
            double w[4],sum=0;
            for(int i=0;i<4;++i){
                std::array<P3,4> q{pts_[t.v[0]],pts_[t.v[1]],pts_[t.v[2]],pts_[t.v[3]]};
                q[std::size_t(i)]=p;
                w[i]=std::max(0.0,orientDouble(q[0],q[1],q[2],q[3])/whole);
                sum+=w[i];
            }
            for(int i=0;i<4;++i)out.weights[std::size_t(i)]=float(sum>0?w[i]/sum:0.25);
            return out;
        }
        double best=-1;
        for(const HullFace& h:hull_){
            const auto f=outwardFace(tets_[h.tet],h.slot);
            double bary[3];
            const double d2=closestOnTriangle(p,pts_[f[0]],pts_[f[1]],pts_[f[2]],bary);
            if(best<0||d2<best){
                best=d2;out.tet=h.tet;
                out.vertices={f[0],f[1],f[2],kNone};
                out.weights={float(bary[0]),float(bary[1]),float(bary[2]),0.0f};
            }
        }
        out.distance=float(std::sqrt(best));
        return out;
    }

private:
    using P3=std::array<double,3>;
    static constexpr uint32_t kInf=0xfffffffeu;
    struct Cell {std::array<uint32_t,4> v{};std::array<uint32_t,4> n{};};

    static double orientDouble(const P3& a,const P3& b,const P3& c,const P3& d){
        const double u[3]={b[0]-a[0],b[1]-a[1],b[2]-a[2]},v[3]={c[0]-a[0],c[1]-a[1],c[2]-a[2]},w[3]={d[0]-a[0],d[1]-a[1],d[2]-a[2]};
        return u[0]*(v[1]*w[2]-v[2]*w[1])-u[1]*(v[0]*w[2]-v[2]*w[0])+u[2]*(v[0]*w[1]-v[1]*w[0]);
    }
    // Ericson, Real-Time Collision Detection 5.1.5; returns squared distance.
    static double closestOnTriangle(const P3& p,const P3& a,const P3& b,const P3& c,double bary[3]){
        const auto sub=[](const P3& x,const P3& y){return P3{x[0]-y[0],x[1]-y[1],x[2]-y[2]};};
        const auto dot=[](const P3& x,const P3& y){return x[0]*y[0]+x[1]*y[1]+x[2]*y[2];};
        const P3 ab=sub(b,a),ac=sub(c,a),ap=sub(p,a);
        double u=1,v=0,w=0;
        const double d1=dot(ab,ap),d2=dot(ac,ap);
        if(d1<=0&&d2<=0){u=1;v=0;w=0;}
        else{
            const P3 bp=sub(p,b);const double d3=dot(ab,bp),d4=dot(ac,bp);
            const P3 cp=sub(p,c);const double d5=dot(ab,cp),d6=dot(ac,cp);
            const double vc=d1*d4-d3*d2,vb=d5*d2-d1*d6,va=d3*d6-d5*d4;
            if(d3>=0&&d4<=d3){u=0;v=1;w=0;}
            else if(vc<=0&&d1>=0&&d3<=0){const double t=d1/(d1-d3);u=1-t;v=t;w=0;}
            else if(d6>=0&&d5<=d6){u=0;v=0;w=1;}
            else if(vb<=0&&d2>=0&&d6<=0){const double t=d2/(d2-d6);u=1-t;v=0;w=t;}
            else if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0){const double t=(d4-d3)/((d4-d3)+(d5-d6));u=0;v=1-t;w=t;}
            else{const double den=1/(va+vb+vc);v=vb*den;w=vc*den;u=1-v-w;}
        }
        bary[0]=u;bary[1]=v;bary[2]=w;
        double d=0;
        for(int k=0;k<3;++k){const double q=u*a[std::size_t(k)]+v*b[std::size_t(k)]+w*c[std::size_t(k)]-p[std::size_t(k)];d+=q*q;}
        return d;
    }
    int orientWith(const Tetrahedron& t,int slot,const P3& p)const{
        const P3* q[4]={&pts_[t.v[0]],&pts_[t.v[1]],&pts_[t.v[2]],&pts_[t.v[3]]};
        q[slot]=&p;
        return exact_predicates::orient3d(*q[0],*q[1],*q[2],*q[3]);
    }
    int orient(uint32_t a,uint32_t b,uint32_t c,uint32_t d)const{
        return exact_predicates::orient3d(pts_[a],pts_[b],pts_[c],pts_[d]);
    }
    // insphere with symbolic perturbation of the lift (never 0 for a non-flat tetrahedron).
    int insphereSoS(const std::array<uint32_t,4>& t,uint32_t e)const{
        const int s=exact_predicates::insphere(pts_[t[0]],pts_[t[1]],pts_[t[2]],pts_[t[3]],pts_[e]);
        if(s)return s;
        const uint32_t rows[5]={t[0],t[1],t[2],t[3],e};
        int byId[5]={0,1,2,3,4};
        std::sort(byId,byId+5,[&](int x,int y){return rank_[rows[x]]<rank_[rows[y]];});
        for(int r:byId){
            uint32_t q[4];int k=0;
            for(int j=0;j<5;++j)if(j!=r)q[k++]=rows[j];
            const int o=orient(q[0],q[1],q[2],q[3]);
            if(o){
                // Cofactor of the lift column in the 5x5 [p |p|^2 1] matrix: (-1)^(r+3) * (-orient).
                return ((r+3)&1)?o:-o;
            }
        }
        return 0;
    }
    bool isGhost(uint32_t c)const{const auto& v=cells_[c].v;return v[0]==kInf||v[1]==kInf||v[2]==kInf||v[3]==kInf;}
    int infSlot(uint32_t c)const{for(int i=0;i<4;++i)if(cells_[c].v[std::size_t(i)]==kInf)return i;return -1;}
    bool conflict(uint32_t c,uint32_t p)const{
        const int k=infSlot(c);
        if(k<0)return insphereSoS(cells_[c].v,p)<0;
        auto v=cells_[c].v;v[std::size_t(k)]=p;
        const int o=orient(v[0],v[1],v[2],v[3]);
        if(o)return o>0;
        return conflict(cells_[c].n[std::size_t(k)],p);
    }
    uint32_t allocate(const Cell& cell){
        uint32_t id;
        if(!free_.empty()){id=free_.back();free_.pop_back();cells_[id]=cell;alive_[id]=1;}
        else{id=uint32_t(cells_.size());cells_.push_back(cell);alive_.push_back(1);stamp_.push_back(0);state_.push_back(0);}
        return id;
    }
    void spatialSort(std::vector<uint32_t>& order)const{
        P3 lo=pts_[order[0]],hi=lo;
        for(uint32_t id:order)for(int k=0;k<3;++k){lo[std::size_t(k)]=std::min(lo[std::size_t(k)],pts_[id][std::size_t(k)]);hi[std::size_t(k)]=std::max(hi[std::size_t(k)],pts_[id][std::size_t(k)]);}
        std::vector<std::pair<uint64_t,uint32_t>> keyed;keyed.reserve(order.size());
        for(uint32_t id:order){
            std::array<uint32_t,3> q{};
            for(int k=0;k<3;++k){
                const double ext=hi[std::size_t(k)]-lo[std::size_t(k)];
                const double t=ext>0?(pts_[id][std::size_t(k)]-lo[std::size_t(k)])/ext:0.0;
                q[std::size_t(k)]=uint32_t(std::clamp(t,0.0,1.0)*65535.0);
            }
            keyed.push_back({hilbertKey<3>(q,16),id});
        }
        std::sort(keyed.begin(),keyed.end());
        for(std::size_t i=0;i<order.size();++i)order[i]=keyed[i].second;
    }
    void linkNewCells(const std::vector<uint32_t>& created,uint32_t apex){
        struct Entry {uint32_t a,b,cell,slot;};
        std::vector<Entry> entries;entries.reserve(created.size()*3);
        for(uint32_t c:created){
            const auto& v=cells_[c].v;
            for(uint32_t i=0;i<4;++i){
                if(v[i]==apex)continue;
                uint32_t e[2];int k=0;
                for(uint32_t j=0;j<4;++j)if(j!=i&&v[j]!=apex)e[k++]=v[j];
                entries.push_back({std::min(e[0],e[1]),std::max(e[0],e[1]),c,i});
            }
        }
        std::sort(entries.begin(),entries.end(),[](const Entry& x,const Entry& y){
            if(x.a!=y.a)return x.a<y.a;
            if(x.b!=y.b)return x.b<y.b;
            if(x.cell!=y.cell)return x.cell<y.cell;
            return x.slot<y.slot;
        });
        for(std::size_t i=0;i+1<entries.size();i+=2){
            cells_[entries[i].cell].n[entries[i].slot]=entries[i+1].cell;
            cells_[entries[i+1].cell].n[entries[i+1].slot]=entries[i].cell;
        }
    }
    void initialize(uint32_t a,uint32_t b,uint32_t c,uint32_t d){
        if(orient(a,b,c,d)<0)std::swap(c,d);
        Cell t;t.v={a,b,c,d};t.n={kNone,kNone,kNone,kNone};
        const uint32_t root=allocate(t);
        std::vector<uint32_t> ghosts;
        for(uint32_t k=0;k<4;++k){
            Cell g=t;g.v[k]=kInf;
            uint32_t s[3];int m=0;for(uint32_t j=0;j<4;++j)if(j!=k)s[m++]=j;
            std::swap(g.v[s[0]],g.v[s[1]]);
            g.n={kNone,kNone,kNone,kNone};g.n[k]=root;
            const uint32_t id=allocate(g);
            cells_[root].n[k]=id;
            ghosts.push_back(id);
        }
        linkNewCells(ghosts,kInf);
        last_=root;
    }
    uint32_t findConflict(uint32_t p){
        uint32_t c=last_;
        if(!alive_[c])c=0;
        while(!alive_[c])++c;
        if(isGhost(c))c=cells_[c].n[std::size_t(infSlot(c))];
        const std::size_t budget=4*cells_.size()+64;
        for(std::size_t step=0;step<budget;++step){
            if(isGhost(c))return c;
            int exit=-1;
            for(int i=0;i<4;++i){
                auto v=cells_[c].v;v[std::size_t(i)]=p;
                if(orient(v[0],v[1],v[2],v[3])<0){exit=i;break;}
            }
            if(exit<0)return c;
            c=cells_[c].n[std::size_t(exit)];
        }
        for(uint32_t i=0;i<cells_.size();++i)if(alive_[i]&&conflict(i,p))return i;
        return kNone;
    }
    void insert(uint32_t p){
        const uint32_t start=findConflict(p);
        if(start==kNone)return;
        ++epoch_;
        cavity_.clear();boundary_.clear();
        cavity_.push_back(start);stamp_[start]=epoch_;state_[start]=1;
        for(std::size_t i=0;i<cavity_.size();++i){
            const uint32_t c=cavity_[i];
            for(uint32_t j=0;j<4;++j){
                const uint32_t nb=cells_[c].n[j];
                if(stamp_[nb]!=epoch_){
                    stamp_[nb]=epoch_;
                    state_[nb]=conflict(nb,p)?1:2;
                    if(state_[nb]==1)cavity_.push_back(nb);
                }
                if(state_[nb]==2)boundary_.push_back({c,j});
            }
        }
        created_.clear();
        for(const auto& [c,j]:boundary_){
            Cell nc;nc.v=cells_[c].v;nc.v[j]=p;nc.n={kNone,kNone,kNone,kNone};
            const uint32_t nb=cells_[c].n[j];
            nc.n[j]=nb;
            const uint32_t id=allocate(nc);
            for(uint32_t s=0;s<4;++s)if(cells_[nb].n[s]==c){cells_[nb].n[s]=id;break;}
            created_.push_back(id);
        }
        linkNewCells(created_,p);
        for(uint32_t c:cavity_){alive_[c]=0;free_.push_back(c);}
        last_=created_.front();
    }
    void finalize(){
        std::vector<uint32_t> finite;
        for(uint32_t i=0;i<cells_.size();++i)if(alive_[i]&&!isGhost(i))finite.push_back(i);
        struct Canon {std::array<uint32_t,4> v;uint32_t cell;};
        std::vector<Canon> canon;canon.reserve(finite.size());
        for(uint32_t c:finite){
            std::array<uint32_t,4> v=cells_[c].v;
            int swaps=0;
            for(int i=0;i<4;++i)for(int j=0;j<3-i;++j)if(v[std::size_t(j)]>v[std::size_t(j+1)]){std::swap(v[std::size_t(j)],v[std::size_t(j+1)]);++swaps;}
            if(swaps&1)std::swap(v[2],v[3]);
            canon.push_back({v,c});
        }
        std::sort(canon.begin(),canon.end(),[](const Canon& x,const Canon& y){return x.v<y.v;});
        std::vector<uint32_t> remap(cells_.size(),kNone);
        for(uint32_t i=0;i<canon.size();++i)remap[canon[i].cell]=i;
        tets_.resize(canon.size());
        for(uint32_t i=0;i<canon.size();++i){
            Tetrahedron& t=tets_[i];t.v=canon[i].v;
            const Cell& cell=cells_[canon[i].cell];
            for(uint32_t s=0;s<4;++s){
                uint32_t j=0;while(cell.v[j]!=t.v[s])++j;
                const uint32_t nb=cell.n[j];
                t.n[s]=isGhost(nb)?kNone:remap[nb];
                if(t.n[s]==kNone)hull_.push_back({i,s});
            }
        }
        cells_.clear();alive_.clear();free_.clear();stamp_.clear();state_.clear();
        cells_.shrink_to_fit();
    }

    std::vector<P3> pts_;
    std::vector<uint32_t> rep_,rank_;
    std::vector<Cell> cells_;
    std::vector<uint8_t> alive_;
    std::vector<uint32_t> free_;
    std::vector<uint32_t> stamp_;
    std::vector<uint8_t> state_;
    std::vector<uint32_t> cavity_,created_;
    std::vector<std::pair<uint32_t,uint32_t>> boundary_;
    std::vector<Tetrahedron> tets_;
    std::vector<HullFace> hull_;
    Status status_=Status::NotBuilt;
    std::size_t uniqueCount_=0;
    uint32_t epoch_=0,last_=0;
};

} // namespace aiverse::spatial
