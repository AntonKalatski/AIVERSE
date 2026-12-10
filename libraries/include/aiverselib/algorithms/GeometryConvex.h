#pragma once
#include "GeometryDistance.h"
#include <algorithm>
#include <limits>
#include <span>
#include <vector>
#include <initializer_list>
namespace aiverse::lib::algorithms {
inline Point3d convexSupport(std::span<const Point3d> points,Point3d d){
    // Precondition: nonempty finite point set.
    auto best=points.front();double score=dot(best,d);
    for(auto p:points){double v=dot(p,d);if(v>score){best=p;score=v;}}
    return best;
}
enum class ConvexQuery {Separated,Intersecting,Indeterminate,Invalid};
// GJK intersection via closest simplex reduction. Tolerance is in world units.
// Indeterminate is deliberately distinct from separated.
inline ConvexQuery convexIntersect(std::span<const Point3d> a,std::span<const Point3d> b,double tolerance=1e-8,size_t budget=64,std::array<Point3d,4>* enclosing=nullptr){
    if(a.empty()||b.empty()||a.size()>1000000||b.size()>1000000||!std::isfinite(tolerance)||tolerance<=0||tolerance>1||!budget||budget>1024)return ConvexQuery::Invalid;
    for(auto p:a)if(!finite3(p))return ConvexQuery::Invalid;
    for(auto p:b)if(!finite3(p))return ConvexQuery::Invalid;
    auto support=[&](Point3d d){return convexSupport(a,d)-convexSupport(b,d*(-1));};
    std::vector<Point3d> simplex{support({1,0,0})};
    Point3d nearest=simplex.front();
    for(size_t step=0;step<budget;++step){
        double dist=dot(nearest,nearest);if(dist<=tolerance*tolerance)return ConvexQuery::Intersecting;
        auto d=nearest*(-1),p=support(d);
        if(dot(p,d)<-tolerance*std::sqrt(dist))return ConvexQuery::Separated;
        for(auto q:simplex)if(squaredDistance(p,q)<=tolerance*tolerance)return ConvexQuery::Indeterminate;
        simplex.push_back(p);
        // Check tetrahedron containment, then reduce to closest vertex/edge/face.
        if(simplex.size()==4){
            auto x=simplex[0],u=simplex[1]-x,v=simplex[2]-x,w=simplex[3]-x;
            double det=dot(u,cross(v,w));
            if(det!=0){
                auto q=x*(-1);double i=dot(q,cross(v,w))/det,j=dot(u,cross(q,w))/det,k=dot(u,cross(v,q))/det;
                if(i>=0&&j>=0&&k>=0&&i+j+k<=1){
                    if(enclosing&&i>0&&j>0&&k>0&&i+j+k<1)std::copy(simplex.begin(),simplex.end(),enclosing->begin());
                    return ConvexQuery::Intersecting;
                }
            }
        }
        double best=std::numeric_limits<double>::infinity();std::vector<Point3d> reduced;
        auto consider=[&](Point3d q,std::initializer_list<Point3d> vertices){
            double n=dot(q,q);if(n<best){best=n;nearest=q;reduced.assign(vertices);}
        };
        for(size_t i=0;i<simplex.size();++i)consider(simplex[i],{simplex[i]});
        for(size_t i=0;i<simplex.size();++i)for(size_t j=i+1;j<simplex.size();++j){
            auto x=simplex[i],y=simplex[j];consider(closestPoint(Segment3d{x,y},{}),{x,y});
        }
        for(size_t i=0;i<simplex.size();++i)for(size_t j=i+1;j<simplex.size();++j)for(size_t k=j+1;k<simplex.size();++k){
            auto x=simplex[i],y=simplex[j],z=simplex[k];consider(closestPoint(Triangle3d{x,y,z},{}),{x,y,z});
        }
        simplex.swap(reduced);
        if(best<=tolerance*tolerance)return ConvexQuery::Intersecting;
        if(best>=dist)return ConvexQuery::Indeterminate;
    }return ConvexQuery::Indeterminate;
}
// GJK distance between convex hulls (SPATIUM stage 45). Separated: distance
// and closest points (witnessA on A, witnessB on B). Intersecting: distance 0
// (use convexPenetration for depth). The closest point of the current simplex
// is the smallest-norm closest point over its vertices, edges and triangles,
// with barycentric weights carried to the witnesses. Converges when the
// support gain is below tolerance*|v|. GPU twin: engine/spatial/GpuConvexQuery.h.
struct ConvexDistanceResult {ConvexQuery status=ConvexQuery::Invalid;double distance=0;Point3d witnessA{},witnessB{};size_t iterations=0;};
namespace convex_detail {
// Closest point to the origin on triangle (x,y,z) with barycentric weights (Ericson 5.1.5).
inline Point3d closestOnTriangle(Point3d a,Point3d b,Point3d c,double w[3]){
    const Point3d ab=b-a,ac=c-a,ap=a*(-1);
    const double d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0&&d2<=0){w[0]=1;w[1]=w[2]=0;return a;}
    const Point3d bp=b*(-1);const double d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0&&d4<=d3){w[1]=1;w[0]=w[2]=0;return b;}
    const double vc=d1*d4-d3*d2;
    if(vc<=0&&d1>=0&&d3<=0){const double v=d1/(d1-d3);w[0]=1-v;w[1]=v;w[2]=0;return a+ab*v;}
    const Point3d cp=c*(-1);const double d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0&&d5<=d6){w[2]=1;w[0]=w[1]=0;return c;}
    const double vb=d5*d2-d1*d6;
    if(vb<=0&&d2>=0&&d6<=0){const double v=d2/(d2-d6);w[0]=1-v;w[2]=v;w[1]=0;return a+ac*v;}
    const double va=d3*d6-d5*d4;
    if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0){const double v=(d4-d3)/((d4-d3)+(d5-d6));w[1]=1-v;w[2]=v;w[0]=0;return b+(c-b)*v;}
    const double den=1/(va+vb+vc),v=vb*den,u=vc*den;
    w[0]=1-v-u;w[1]=v;w[2]=u;return a+ab*v+ac*u;
}
} // namespace convex_detail
inline ConvexDistanceResult convexDistance(std::span<const Point3d> a,std::span<const Point3d> b,double tolerance=1e-9,size_t budget=64){
    ConvexDistanceResult r;
    if(a.empty()||b.empty()||a.size()>1000000||b.size()>1000000||!std::isfinite(tolerance)||tolerance<=0||tolerance>1||!budget||budget>1024)return r;
    for(auto p:a)if(!finite3(p))return r;
    for(auto p:b)if(!finite3(p))return r;
    struct V {Point3d w,pa,pb;};
    auto support=[&](Point3d d){V v;v.pa=convexSupport(a,d);v.pb=convexSupport(b,d*(-1));v.w=v.pa-v.pb;return v;};
    V simplex[4];size_t n=1;simplex[0]=support({1,0,0});
    Point3d v=simplex[0].w;double weights[4]={1,0,0,0};
    for(size_t step=0;step<budget;++step){
        r.iterations=step+1;
        const double vv=dot(v,v);
        if(vv<=tolerance*tolerance){r.status=ConvexQuery::Intersecting;return r;}
        const V s=support(v*(-1));
        bool repeat=false;for(size_t i=0;i<n;++i)if(squaredDistance(simplex[i].w,s.w)==0)repeat=true;
        if(repeat||vv-dot(v,s.w)<=tolerance*std::sqrt(vv)){
            Point3d wa{},wb{};for(size_t i=0;i<n;++i){wa=wa+simplex[i].pa*weights[i];wb=wb+simplex[i].pb*weights[i];}
            r.status=ConvexQuery::Separated;r.distance=std::sqrt(vv);r.witnessA=wa;r.witnessB=wb;return r;
        }
        simplex[n++]=s;
        if(n==4){
            const auto x=simplex[0].w,u=simplex[1].w-x,q=simplex[2].w-x,w=simplex[3].w-x;
            const double det=dot(u,cross(q,w));
            if(det!=0){
                const auto o=x*(-1);const double i=dot(o,cross(q,w))/det,j=dot(u,cross(o,w))/det,k=dot(u,cross(q,o))/det;
                if(i>=0&&j>=0&&k>=0&&i+j+k<=1){r.status=ConvexQuery::Intersecting;return r;}
            }
        }
        // Smallest-norm closest point over every face of the simplex.
        double best=std::numeric_limits<double>::infinity();V keep[4];size_t kept=0;double kw[4]={};Point3d bestPoint{};
        auto consider=[&](Point3d c,std::initializer_list<size_t> ids,const double* w){
            const double cn=dot(c,c);if(!(cn<best))return;
            best=cn;bestPoint=c;kept=0;size_t at=0;
            for(size_t id:ids){if(w[at]>0){keep[kept]=simplex[id];kw[kept]=w[at];++kept;}++at;}
            if(!kept){keep[0]=simplex[*ids.begin()];kw[0]=1;kept=1;}
        };
        for(size_t i=0;i<n;++i){const double w[1]={1};consider(simplex[i].w,{i},w);}
        for(size_t i=0;i<n;++i)for(size_t j=i+1;j<n;++j){
            const auto e=simplex[j].w-simplex[i].w;const double ee=dot(e,e);
            const double t=ee>0?std::clamp(-dot(simplex[i].w,e)/ee,0.,1.):0.;
            const double w[2]={1-t,t};consider(simplex[i].w+e*t,{i,j},w);
        }
        for(size_t i=0;i<n;++i)for(size_t j=i+1;j<n;++j)for(size_t k=j+1;k<n;++k){
            double w[3];const auto c=convex_detail::closestOnTriangle(simplex[i].w,simplex[j].w,simplex[k].w,w);consider(c,{i,j,k},w);
        }
        if(!(best<vv)){   // no progress: return the current estimate
            Point3d wa{},wb{};for(size_t i=0;i+1<n;++i){wa=wa+simplex[i].pa*weights[i];wb=wb+simplex[i].pb*weights[i];}
            r.status=ConvexQuery::Separated;r.distance=std::sqrt(vv);r.witnessA=wa;r.witnessB=wb;return r;
        }
        n=kept;for(size_t i=0;i<n;++i){simplex[i]=keep[i];weights[i]=kw[i];}
        v=bestPoint;
    }
    r.status=ConvexQuery::Indeterminate;return r;
}
// Continuous sphere/sphere query with constant velocities, t in [0,maxTime].
inline std::optional<double> sweepSpheres(Sphere3d a,Point3d va,Sphere3d b,Point3d vb,double maxTime){
    if(!valid(a)||!valid(b)||!finite3(va)||!finite3(vb)||!std::isfinite(maxTime)||maxTime<0)return {};
    if(overlaps(a,b))return 0.;
    auto v=va-vb,m=a.center-b.center;double r=a.radius+b.radius;
    double aa=dot(v,v),bb=dot(m,v),cc=dot(m,m)-r*r;
    if(aa==0||bb>=0)return {};
    double disc=bb*bb-aa*cc;if(disc<0)return {};
    double t=cc/(-bb+std::sqrt(disc));if(t<0||t>maxTime)return {};return t;
}
}
