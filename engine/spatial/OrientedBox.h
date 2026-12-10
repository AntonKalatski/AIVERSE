#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace aiverse::spatial {

// Oriented bounding boxes (SPATIUM stage 44). Header-only, scalar T
// (float or double), deterministic: fixed operation order, no hashing, no
// threads. Axes are the box's local x,y,z directions in world space (the
// columns of its local-to-world rotation); callers supply orthonormal axes
// (obbAxesOrthonormal checks). Dot products are evaluated as
// a0*b0+a1*b1+a2*b2 and lengths as sqrt(dot(v,v)), so owners that used that
// convention keep bit-identical results.
template<class T> using ObbVec=std::array<T,3>;
template<class T> using ObbAxes=std::array<ObbVec<T>,3>;

template<class T>
struct OrientedBox {
    ObbVec<T> center{};
    ObbAxes<T> axes{{{1,0,0},{0,1,0},{0,0,1}}};
    ObbVec<T> halfExtents{};
};

namespace obb_detail {
template<class T> inline T dot(const ObbVec<T>& a,const ObbVec<T>& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
template<class T> inline ObbVec<T> cross(const ObbVec<T>& a,const ObbVec<T>& b){
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
template<class T> inline ObbVec<T> sub(const ObbVec<T>& a,const ObbVec<T>& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
template<class T> inline T length(const ObbVec<T>& a){return std::sqrt(dot(a,a));}
template<class T> inline constexpr ObbAxes<T> identity(){return {{{1,0,0},{0,1,0},{0,0,1}}};}
} // namespace obb_detail

// Orthonormal, right-handed, finite: |ai.aj - delta_ij| <= tolerance and
// |(a0 x a1).a2 - 1| <= tolerance.
template<class T>
inline bool obbAxesOrthonormal(const ObbAxes<T>& a,T tolerance){
    using namespace obb_detail;
    for(const auto& u:a)for(T v:u)if(!std::isfinite(v))return false;
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)
        if(std::abs(dot(a[i],a[j])-(i==j?T(1):T(0)))>tolerance)return false;
    return std::abs(dot(cross(a[0],a[1]),a[2])-T(1))<=tolerance;
}

// Support radius of the box along direction n (n need not be unit).
template<class T>
inline T obbProjectedRadius(const ObbAxes<T>& a,const ObbVec<T>& h,const ObbVec<T>& n){
    using obb_detail::dot;
    return h[0]*std::abs(dot(a[0],n))+h[1]*std::abs(dot(a[1],n))+h[2]*std::abs(dot(a[2],n));
}

// Separating-axis core: 3 + 3 face axes, then 9 edge cross products, each
// normalized; axes with length <= parallelLength are skipped (parallel
// edges are covered by the face axes). separated(rA+rB, |delta.n|).
template<class T,class Separated>
inline bool obbSatSeparated(const OrientedBox<T>& a,const OrientedBox<T>& b,
                            T parallelLength,Separated&& separated){
    using namespace obb_detail;
    const ObbVec<T> delta=sub(b.center,a.center);
    const auto test=[&](const ObbVec<T>& axis){
        const T len=std::sqrt(dot(axis,axis));
        if(len<=parallelLength)return false;
        const ObbVec<T> n{axis[0]/len,axis[1]/len,axis[2]/len};
        return bool(separated(obbProjectedRadius(a.axes,a.halfExtents,n)+
                              obbProjectedRadius(b.axes,b.halfExtents,n),std::abs(dot(delta,n))));
    };
    for(const auto& n:a.axes)if(test(n))return true;
    for(const auto& n:b.axes)if(test(n))return true;
    for(const auto& u:a.axes)for(const auto& v:b.axes)if(test(cross(u,v)))return true;
    return false;
}

// Closed boxes overlap (touching counts as overlap).
template<class T>
inline bool obbOverlap(const OrientedBox<T>& a,const OrientedBox<T>& b,
                       T parallelLength=T(1e-6)){
    return !obbSatSeparated(a,b,parallelLength,[](T r,T d){return r<d;});
}

// Interiors overlap by more than `tolerance` on every axis (shared faces and
// tolerance-sized noise do not count). Two boxes with exact world axes use
// the interval test instead (no normalization noise). This is the physics
// static-box rule (tolerance 1e-9, parallel 1e-12), kept bit-identical.
template<class T>
inline bool obbInteriorsOverlap(const OrientedBox<T>& a,const OrientedBox<T>& b,
                                T tolerance,T parallelLength){
    const auto& c=a.center;const auto& h=a.halfExtents;
    const auto& d=b.center;const auto& k=b.halfExtents;
    if(a.axes==obb_detail::identity<T>()&&b.axes==obb_detail::identity<T>()){
        for(int i=0;i<3;++i)
            if(std::min(c[i]+h[i],d[i]+k[i])-std::max(c[i]-h[i],d[i]-k[i])<=tolerance)return false;
        return true;
    }
    return !obbSatSeparated(a,b,parallelLength,[&](T r,T dist){return r-dist<=tolerance;});
}

template<class T>
inline OrientedBox<T> obbFromAabb(const ObbVec<T>& lo,const ObbVec<T>& hi){
    OrientedBox<T> box;
    for(int i=0;i<3;++i){box.center[i]=(lo[i]+hi[i])*T(.5);box.halfExtents[i]=(hi[i]-lo[i])*T(.5);}
    return box;
}
// Closed OBB vs closed AABB [lo,hi].
template<class T>
inline bool obbAabbOverlap(const OrientedBox<T>& box,const ObbVec<T>& lo,const ObbVec<T>& hi,
                           T parallelLength=T(1e-6)){
    return obbOverlap(box,obbFromAabb(lo,hi),parallelLength);
}

// Tight world AABB half extent: extent_j = sum_i |axes[i][j]| * h[i]
// (accumulated from 0 in i order).
template<class T>
inline ObbVec<T> obbWorldExtent(const ObbAxes<T>& axes,const ObbVec<T>& h){
    ObbVec<T> extent{};
    for(int j=0;j<3;++j){
        T e=0;
        for(int i=0;i<3;++i)e+=std::abs(axes[i][j])*h[i];
        extent[j]=e;
    }
    return extent;
}
template<class T>
inline void obbWorldAabb(const OrientedBox<T>& box,ObbVec<T>& lo,ObbVec<T>& hi){
    const ObbVec<T> e=obbWorldExtent(box.axes,box.halfExtents);
    for(int j=0;j<3;++j){lo[j]=box.center[j]-e[j];hi[j]=box.center[j]+e[j];}
}

template<class T>
inline ObbVec<T> obbToLocal(const OrientedBox<T>& box,const ObbVec<T>& p){
    using namespace obb_detail;
    const ObbVec<T> q=sub(p,box.center);
    return {dot(q,box.axes[0]),dot(q,box.axes[1]),dot(q,box.axes[2])};
}

// Closed containment with an absolute tolerance per local axis.
template<class T>
inline bool obbContains(const OrientedBox<T>& box,const ObbVec<T>& p,T tolerance=T(0)){
    const ObbVec<T> l=obbToLocal(box,p);
    for(int i=0;i<3;++i)if(!(std::abs(l[i])<=box.halfExtents[i]+tolerance))return false;
    return true;
}

// Exact box SDF: negative inside (distance to the nearest face), Euclidean
// outside. Op order: d_i=|(p-c).a_i|-h_i; length(max(d,0))+min(max(d),0).
template<class T>
inline T obbSignedDistance(const OrientedBox<T>& box,const ObbVec<T>& point){
    using namespace obb_detail;
    const ObbVec<T> p=sub(point,box.center);
    const ObbVec<T> d{std::abs(dot(p,box.axes[0]))-box.halfExtents[0],
                      std::abs(dot(p,box.axes[1]))-box.halfExtents[1],
                      std::abs(dot(p,box.axes[2]))-box.halfExtents[2]};
    return length(ObbVec<T>{std::max(d[0],T(0)),std::max(d[1],T(0)),std::max(d[2],T(0))})+
           std::min(std::max({d[0],d[1],d[2]}),T(0));
}
// Unsigned distance (0 inside) and the closest point on/in the box.
template<class T>
inline ObbVec<T> obbClosestPoint(const OrientedBox<T>& box,const ObbVec<T>& p){
    const ObbVec<T> l=obbToLocal(box,p);
    ObbVec<T> out=box.center;
    for(int i=0;i<3;++i){
        const T t=std::clamp(l[i],-box.halfExtents[i],box.halfExtents[i]);
        for(int j=0;j<3;++j)out[j]+=box.axes[i][j]*t;
    }
    return out;
}
template<class T>
inline T obbDistance(const OrientedBox<T>& box,const ObbVec<T>& p){
    return std::max(obbSignedDistance(box,p),T(0));
}

// Ray/segment vs closed box: slab test in box-local space. Returns false or
// the clipped parameter range [t0,t1] within [tMin,tMax] (t0 is the entry,
// or tMin when the origin is inside). Local direction components with
// |d| < parallelEpsilon are treated as parallel (inside-slab check only).
template<class T>
struct ObbRayHit { T t0=0, t1=0; };
template<class T>
inline bool obbRay(const OrientedBox<T>& box,const ObbVec<T>& origin,const ObbVec<T>& direction,
                   T tMin,T tMax,ObbRayHit<T>& hit,T parallelEpsilon=T(1e-12)){
    using obb_detail::dot;
    for(int i=0;i<3;++i)if(!std::isfinite(origin[i])||!std::isfinite(direction[i]))return false;
    if(std::isnan(tMin)||std::isnan(tMax))return false;
    const ObbVec<T> o=obbToLocal(box,origin);
    T lo=tMin,hi=tMax;
    for(int i=0;i<3;++i){
        const T d=dot(direction,box.axes[i]),h=box.halfExtents[i];
        if(std::abs(d)<parallelEpsilon){
            if(o[i]<-h||o[i]>h)return false;
            continue;
        }
        T a=(-h-o[i])/d,b=(h-o[i])/d;
        if(a>b)std::swap(a,b);
        lo=std::max(lo,a);hi=std::min(hi,b);
        if(lo>hi)return false;
    }
    if(!(lo<=hi))return false;
    hit={lo,hi};
    return true;
}

// Conservative frustum rejection: planes are inward (a,b,c,d), a point x is
// inside when a*x+b*y+c*z+d >= 0. True means the box is entirely outside
// one plane. Never rejects a box that intersects the frustum; may keep
// boxes near frustum corners (plane-only test). NaN keeps the box.
template<class T,std::size_t N>
inline bool obbFrustumOutside(const std::array<std::array<T,4>,N>& planes,const OrientedBox<T>& box){
    using obb_detail::dot;
    for(const auto& p:planes){
        const ObbVec<T> n{p[0],p[1],p[2]};
        const T r=obbProjectedRadius(box.axes,box.halfExtents,n);
        if(dot(n,box.center)+p[3]< -r)return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Fit from points. PCA (covariance in double, cyclic Jacobi with a fixed
// sweep cap), canonical signs (largest |component| positive, earliest index
// on ties), right-handed. Refinement: for each PCA axis, the two other axes
// are rotated around it over a fixed angle lattice (coarse then fine); the
// world axes are a further candidate. Minimum volume wins, first candidate
// on ties, so the result never exceeds the AABB volume. Half extents are
// padded by a few ulps of T so every input point is contained after
// rounding. Bounded: at most obbFitMaxPoints points.
inline constexpr std::size_t obbFitMaxPoints=std::size_t(1)<<22;

namespace obb_detail {
inline void jacobiEigen(std::array<std::array<double,3>,3> m,std::array<double,3>& values,
                        std::array<std::array<double,3>,3>& vectors){
    std::array<std::array<double,3>,3> v{{{1,0,0},{0,1,0},{0,0,1}}}; // columns are eigenvectors
    for(int sweep=0;sweep<64;++sweep){
        const double off=std::abs(m[0][1])+std::abs(m[0][2])+std::abs(m[1][2]);
        const double scale=std::abs(m[0][0])+std::abs(m[1][1])+std::abs(m[2][2]);
        if(off<=1e-300||off<=scale*1e-17)break;
        for(int p=0;p<2;++p)for(int q=p+1;q<3;++q){
            if(m[p][q]==0)continue;
            const double theta=(m[q][q]-m[p][p])/(2*m[p][q]);
            const double t=(theta>=0?1.0:-1.0)/(std::abs(theta)+std::sqrt(theta*theta+1));
            const double c=1/std::sqrt(t*t+1),s=t*c;
            for(int k=0;k<3;++k){
                const double mkp=m[k][p],mkq=m[k][q];
                m[k][p]=c*mkp-s*mkq;m[k][q]=s*mkp+c*mkq;
            }
            for(int k=0;k<3;++k){
                const double mpk=m[p][k],mqk=m[q][k];
                m[p][k]=c*mpk-s*mqk;m[q][k]=s*mpk+c*mqk;
            }
            for(int k=0;k<3;++k){
                const double vkp=v[k][p],vkq=v[k][q];
                v[k][p]=c*vkp-s*vkq;v[k][q]=s*vkp+c*vkq;
            }
        }
    }
    for(int i=0;i<3;++i){values[i]=m[i][i];vectors[i]={v[0][i],v[1][i],v[2][i]};}
}
inline ObbVec<double> unit(ObbVec<double> a){
    const double l=length(a);
    return {a[0]/l,a[1]/l,a[2]/l};
}
inline ObbVec<double> canonicalSign(ObbVec<double> a){
    int k=0;
    for(int i=1;i<3;++i)if(std::abs(a[i])>std::abs(a[k]))k=i;
    if(a[k]<0)for(auto& x:a)x=-x;
    return a;
}
// Orthonormal right-handed frame from a (nearly) orthogonal pair.
inline ObbAxes<double> frame(const ObbVec<double>& x,const ObbVec<double>& y){
    const ObbVec<double> a0=unit(x);
    const ObbVec<double> a2=unit(cross(a0,y));
    return {a0,cross(a2,a0),a2};
}
template<class T>
inline double volume(std::span<const ObbVec<T>> pts,const ObbAxes<double>& a,
                     ObbVec<double>& lo,ObbVec<double>& hi){
    lo={std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity()};
    hi={-lo[0],-lo[1],-lo[2]};
    for(const auto& p:pts){
        const ObbVec<double> q{double(p[0]),double(p[1]),double(p[2])};
        for(int i=0;i<3;++i){const double t=dot(q,a[i]);lo[i]=std::min(lo[i],t);hi[i]=std::max(hi[i],t);}
    }
    return (hi[0]-lo[0])*(hi[1]-lo[1])*(hi[2]-lo[2]);
}
} // namespace obb_detail

template<class T>
inline bool fitOrientedBox(std::span<const ObbVec<T>> points,OrientedBox<T>& out){
    using namespace obb_detail;
    if(points.empty()||points.size()>obbFitMaxPoints)return false;
    for(const auto& p:points)for(T v:p)if(!std::isfinite(v))return false;
    ObbVec<double> mean{};
    for(const auto& p:points)for(int i=0;i<3;++i)mean[i]+=double(p[i]);
    for(auto& m:mean)m/=double(points.size());
    std::array<std::array<double,3>,3> cov{};
    for(const auto& p:points){
        const ObbVec<double> d{double(p[0])-mean[0],double(p[1])-mean[1],double(p[2])-mean[2]};
        for(int i=0;i<3;++i)for(int j=0;j<3;++j)cov[i][j]+=d[i]*d[j];
    }
    std::array<double,3> values{};ObbAxes<double> vecs{};
    jacobiEigen(cov,values,vecs);
    std::array<int,3> order{0,1,2};
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return values[a]>values[b];});
    const ObbAxes<double> pca=frame(canonicalSign(vecs[order[0]]),canonicalSign(vecs[order[1]]));

    ObbAxes<double> best=identity<double>();
    ObbVec<double> bestLo,bestHi;
    double bestVolume=volume<T>(points,best,bestLo,bestHi);
    const auto consider=[&](const ObbAxes<double>& a){
        ObbVec<double> lo,hi;
        const double v=volume<T>(points,a,lo,hi);
        if(v<bestVolume){bestVolume=v;best=a;bestLo=lo;bestHi=hi;}
    };
    consider(pca);
    constexpr int coarse=32,fine=16;
    constexpr double quarter=1.5707963267948966;
    for(int k=0;k<3;++k){
        const ObbVec<double>& axis=pca[size_t(k)];
        const ObbVec<double>& u=pca[size_t((k+1)%3)];
        const ObbVec<double>& w=pca[size_t((k+2)%3)];
        const auto rotated=[&](double angle){
            const double c=std::cos(angle),s=std::sin(angle);
            const ObbVec<double> x{u[0]*c+w[0]*s,u[1]*c+w[1]*s,u[2]*c+w[2]*s};
            return frame(x,axis); // x, then axis x x completes; order irrelevant for volume
        };
        double bestAngle=0,bestLocal=std::numeric_limits<double>::infinity();
        for(int i=0;i<coarse;++i){
            const double angle=quarter*i/coarse;
            ObbVec<double> lo,hi;
            const double v=volume<T>(points,rotated(angle),lo,hi);
            if(v<bestLocal){bestLocal=v;bestAngle=angle;}
        }
        const double step=quarter/coarse;
        for(int i=-fine;i<=fine;++i)consider(rotated(bestAngle+step*i/fine));
    }
    OrientedBox<T> box;
    const double eps=double(std::numeric_limits<T>::epsilon());
    double scale=0;
    for(const auto& p:points)for(T v:p)scale=std::max(scale,std::abs(double(v)));
    for(int i=0;i<3;++i){
        const ObbVec<double> a=best[size_t(i)];
        for(int j=0;j<3;++j)box.axes[size_t(i)][size_t(j)]=T(a[size_t(j)]);
        const double half=(bestHi[size_t(i)]-bestLo[size_t(i)])*.5;
        box.halfExtents[size_t(i)]=T(half+(half+scale)*eps*16);
    }
    ObbVec<double> c{};
    for(int i=0;i<3;++i){
        const double mid=(bestLo[size_t(i)]+bestHi[size_t(i)])*.5;
        for(int j=0;j<3;++j)c[size_t(j)]+=best[size_t(i)][size_t(j)]*mid;
    }
    for(int j=0;j<3;++j)box.center[size_t(j)]=T(c[size_t(j)]);
    out=box;
    return true;
}

} // namespace aiverse::spatial
