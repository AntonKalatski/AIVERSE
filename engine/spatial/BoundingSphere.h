#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Bounding spheres for float points.
//   minimalBoundingSphere: smallest enclosing sphere, Welzl's algorithm in
//     Gaertner's iterative move-to-front form (support set <= 4 points, no
//     random shuffle: the visiting order is the input order plus
//     deterministic move-to-front, so the result is reproducible). Support
//     spheres are solved in double; a support point that is affinely
//     dependent on the current support (singular Gram system) is not pushed.
//   ritterBoundingSphere: Ritter's fast approximation (start from the
//     farthest pair found from point 0, then grow in input order; ties take
//     the lowest index). Typically 5-20% larger than the optimum.
//   mergeBoundingSpheres / boundingSphereOfSpheres: exact two-sphere union
//     sphere, and an incremental (order-dependent, approximate) union of many.
// Every returned sphere is conservative in float: the centre is rounded to
// float and the radius is then grown (nextafter) until every input lies
// within it in double arithmetic. Empty or non-finite input returns an
// invalid sphere (radius < 0).
struct BoundingSphere {
    std::array<float,3> center{};
    float radius=-1;
    bool valid()const{return radius>=0;}
};

namespace bounding_sphere_detail {
using D3=std::array<double,3>;
inline double dist2(const D3& a,const D3& b){
    const double x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return x*x+y*y+z*z;
}
inline D3 toD(const std::array<float,3>& p){return {p[0],p[1],p[2]};}
// Rounds centre to float and grows the radius until every point (offset by
// its own radius) is inside in double arithmetic.
template<class Item>
BoundingSphere conservative(const D3& c,std::size_t count,Item&& item){
    BoundingSphere s;
    s.center={float(c[0]),float(c[1]),float(c[2])};
    const D3 cf=toD(s.center);
    double need=0;   // largest required radius
    for(std::size_t i=0;i<count;++i){
        D3 p;double r;item(i,p,r);
        need=std::max(need,std::sqrt(dist2(cf,p))+r);
    }
    float rf=float(need);
    while(double(rf)<need)rf=std::nextafter(rf,std::numeric_limits<float>::infinity());
    // Squared containment check, as callers usually test it.
    for(std::size_t i=0;i<count;++i){
        D3 p;double r;item(i,p,r);
        if(r==0)while(double(rf)*double(rf)<dist2(cf,p))rf=std::nextafter(rf,std::numeric_limits<float>::infinity());
    }
    s.radius=rf;
    return s;
}

class Welzl {
public:
    explicit Welzl(const std::vector<D3>& p):pts_(p),next_(p.size()),prev_(p.size()){
        const uint32_t n=uint32_t(p.size());
        for(uint32_t i=0;i<n;++i){next_[i]=i+1;prev_[i]=i?i-1:kEnd;}
        head_=n?0:kEnd;end_=n;
    }
    void run(){mtf(end_);}
    const D3& center()const{return c_;}
    double radiusSquared()const{return r2_;}

private:
    static constexpr uint32_t kEnd=0xffffffffu;
    void mtf(uint32_t end){
        computeBall();
        if(support_.size()==4)return;
        for(uint32_t it=head_;it!=end&&it!=kEnd&&it!=end_;){
            const uint32_t nextIt=next_[it];
            if(excess(pts_[it])>0&&push(it)){
                mtf(it);
                support_.pop_back();
                moveToFront(it);
            }
            it=nextIt;
        }
    }
    double excess(const D3& p)const{
        if(r2_<0)return 1;
        const double d=dist2(p,c_);
        return d-r2_-r2_*1e-12;
    }
    bool push(uint32_t id){
        support_.push_back(id);
        if(!solvable()){support_.pop_back();return false;}
        return true;
    }
    bool solvable()const{
        D3 c;double r2;
        return circumBall(c,r2);
    }
    void computeBall(){
        if(!circumBall(c_,r2_)){c_={0,0,0};r2_=-1;}
    }
    // Smallest sphere with all support points on its boundary.
    bool circumBall(D3& c,double& r2)const{
        const std::size_t k=support_.size();
        if(!k){c={0,0,0};r2=-1;return true;}
        const D3& q0=pts_[support_[0]];
        if(k==1){c=q0;r2=0;return true;}
        const std::size_t m=k-1;
        double a[3][3]={},g[3][4]={};
        double scaleRef=0;
        for(std::size_t i=0;i<m;++i)for(int d=0;d<3;++d){a[i][d]=pts_[support_[i+1]][std::size_t(d)]-q0[std::size_t(d)];}
        for(std::size_t i=0;i<m;++i){
            for(std::size_t j=0;j<m;++j)g[i][j]=a[i][0]*a[j][0]+a[i][1]*a[j][1]+a[i][2]*a[j][2];
            g[i][m]=0.5*g[i][i];
            scaleRef=std::max(scaleRef,g[i][i]);
        }
        if(!(scaleRef>0))return false;
        for(std::size_t col=0;col<m;++col){
            std::size_t piv=col;
            for(std::size_t r=col+1;r<m;++r)if(std::fabs(g[r][col])>std::fabs(g[piv][col]))piv=r;
            if(std::fabs(g[piv][col])<=1e-12*scaleRef)return false;
            if(piv!=col)for(std::size_t j=0;j<=m;++j)std::swap(g[piv][j],g[col][j]);
            for(std::size_t r=0;r<m;++r){
                if(r==col)continue;
                const double f=g[r][col]/g[col][col];
                for(std::size_t j=col;j<=m;++j)g[r][j]-=f*g[col][j];
            }
        }
        c=q0;
        for(std::size_t i=0;i<m;++i){
            const double lambda=g[i][m]/g[i][i];
            for(int d=0;d<3;++d)c[std::size_t(d)]+=lambda*a[i][d];
        }
        r2=0;
        for(std::size_t i=0;i<k;++i)r2=std::max(r2,dist2(c,pts_[support_[i]]));
        return true;
    }
    void moveToFront(uint32_t it){
        if(it==head_)return;
        const uint32_t p=prev_[it],n=next_[it];
        next_[p]=n;
        if(n!=end_)prev_[n]=p;
        next_[it]=head_;prev_[it]=kEnd;prev_[head_]=it;head_=it;
    }

    const std::vector<D3>& pts_;
    std::vector<uint32_t> next_,prev_;
    uint32_t head_=kEnd,end_=0;
    std::vector<uint32_t> support_;
    D3 c_{};double r2_=-1;
};
} // namespace bounding_sphere_detail

inline BoundingSphere minimalBoundingSphere(std::span<const std::array<float,3>> points){
    using namespace bounding_sphere_detail;
    if(points.empty()||points.size()>=std::size_t(0xffffffffu))return {};
    std::vector<D3> p;p.reserve(points.size());
    for(const auto& q:points){
        if(!std::isfinite(q[0])||!std::isfinite(q[1])||!std::isfinite(q[2]))return {};
        p.push_back(toD(q));
    }
    Welzl w(p);w.run();
    return conservative(w.center(),p.size(),[&](std::size_t i,D3& o,double& r){o=p[i];r=0;});
}

inline BoundingSphere ritterBoundingSphere(std::span<const std::array<float,3>> points){
    using namespace bounding_sphere_detail;
    if(points.empty())return {};
    for(const auto& q:points)if(!std::isfinite(q[0])||!std::isfinite(q[1])||!std::isfinite(q[2]))return {};
    const auto farthest=[&](const D3& from){
        std::size_t best=0;double bd=-1;
        for(std::size_t i=0;i<points.size();++i){const double d=dist2(from,toD(points[i]));if(d>bd){bd=d;best=i;}}
        return best;
    };
    const D3 y=toD(points[farthest(toD(points[0]))]);
    const D3 z=toD(points[farthest(y)]);
    D3 c{(y[0]+z[0])*0.5,(y[1]+z[1])*0.5,(y[2]+z[2])*0.5};
    double r=std::sqrt(dist2(y,z))*0.5;
    for(const auto& q:points){
        const D3 p=toD(q);
        const double d=std::sqrt(dist2(c,p));
        if(d<=r)continue;
        const double nr=(r+d)*0.5,shift=(nr-r)/d;
        for(int k=0;k<3;++k)c[std::size_t(k)]+=(p[std::size_t(k)]-c[std::size_t(k)])*shift;
        r=nr;
    }
    return conservative(c,points.size(),[&](std::size_t i,D3& o,double& rr){o=toD(points[i]);rr=0;});
}

// Smallest sphere containing both spheres (invalid inputs are ignored).
inline BoundingSphere mergeBoundingSpheres(const BoundingSphere& a,const BoundingSphere& b){
    using namespace bounding_sphere_detail;
    if(!a.valid())return b;
    if(!b.valid())return a;
    const D3 ca=toD(a.center),cb=toD(b.center);
    const double d=std::sqrt(dist2(ca,cb));
    if(d+b.radius<=a.radius)return a;
    if(d+a.radius<=b.radius)return b;
    const double r=(d+a.radius+b.radius)*0.5;
    const double t=(r-a.radius)/d;
    const D3 c{ca[0]+(cb[0]-ca[0])*t,ca[1]+(cb[1]-ca[1])*t,ca[2]+(cb[2]-ca[2])*t};
    const BoundingSphere* s[2]={&a,&b};
    return conservative(c,2,[&](std::size_t i,D3& o,double& rr){o=toD(s[i]->center);rr=s[i]->radius;});
}

// Incremental union in input order (approximate; invalid spheres skipped).
inline BoundingSphere boundingSphereOfSpheres(std::span<const BoundingSphere> spheres){
    BoundingSphere out;
    for(const auto& s:spheres){
        if(!s.valid())continue;
        if(!std::isfinite(s.center[0])||!std::isfinite(s.center[1])||!std::isfinite(s.center[2])||!std::isfinite(s.radius))return {};
        out=mergeBoundingSpheres(out,s);
    }
    return out;
}

} // namespace aiverse::spatial
