#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace aiverse::spatial {

// Directional-light shadow-caster culling (SPATIUM stage 42). A caster can
// shadow something the camera sees only if its shadow volume (the box swept
// along the light direction) reaches the camera frustum. Test: projections
// onto the plane perpendicular to the light overlap (2D SAT of convex hulls)
// AND the caster starts no farther along the light than the frustum's far
// extent. Conservative: never drops a caster whose shadow can reach the
// frustum; may keep some that cannot (it ignores receivers' depth).
class DirectionalShadowCull {
public:
    using Vec3=std::array<float,3>;
    using Vec2=std::array<double,2>;
private:
    Vec3 light_{},u_{},v_{};
    std::vector<Vec2> frustum_;
    double frustumFar_=0,eps_=0;
    static double dot(const Vec3& a,const Vec3& b){return double(a[0])*b[0]+double(a[1])*b[1]+double(a[2])*b[2];}
    static double cross(const Vec2& o,const Vec2& a,const Vec2& b){return (a[0]-o[0])*(b[1]-o[1])-(a[1]-o[1])*(b[0]-o[0]);}
    static std::vector<Vec2> hull(std::vector<Vec2> p){
        std::sort(p.begin(),p.end());
        p.erase(std::unique(p.begin(),p.end()),p.end());
        if(p.size()<3)return p;
        std::vector<Vec2> h(2*p.size());
        size_t k=0;
        for(size_t i=0;i<p.size();++i){while(k>=2&&cross(h[k-2],h[k-1],p[i])<=0)--k;h[k++]=p[i];}
        for(size_t i=p.size()-1,t=k+1;i>0;--i){while(k>=t&&cross(h[k-2],h[k-1],p[i-1])<=0)--k;h[k++]=p[i-1];}
        h.resize(k-1);return h;
    }
    // Separating axis among the edge normals of a (convex polygon, CCW).
    bool separated(const std::vector<Vec2>& a,const std::vector<Vec2>& b)const{
        const size_t n=a.size();
        if(n<2)return false;
        for(size_t i=0;i<n;++i){
            const Vec2& p=a[i];const Vec2& q=a[(i+1)%n];
            const Vec2 axis{q[1]-p[1],p[0]-q[0]}; // outward for CCW
            double aMax=-1e300,bMin=1e300;
            for(const auto& x:a)aMax=std::max(aMax,axis[0]*x[0]+axis[1]*x[1]);
            for(const auto& x:b)bMin=std::min(bMin,axis[0]*x[0]+axis[1]*x[1]);
            const double len=std::sqrt(axis[0]*axis[0]+axis[1]*axis[1]);
            if(bMin>aMax+eps_*len)return true;
        }
        return false;
    }
    Vec2 project(const Vec3& p)const{return {dot(p,u_),dot(p,v_)};}
public:
    // corners: the 8 world-space frustum corners; lightDirection: direction
    // the light travels (need not be normalised, non-zero).
    DirectionalShadowCull(const std::array<Vec3,8>& corners,const Vec3& lightDirection){
        const double len=std::sqrt(dot(lightDirection,lightDirection));
        for(int i=0;i<3;++i)light_[i]=float(lightDirection[i]/len);
        const Vec3 helper=std::fabs(light_[0])<0.9f?Vec3{1,0,0}:Vec3{0,1,0};
        auto crossV=[](const Vec3& a,const Vec3& b){return Vec3{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};};
        auto norm=[&](Vec3 a){const double l=std::sqrt(dot(a,a));for(auto& x:a)x=float(x/l);return a;};
        u_=norm(crossV(light_,helper));v_=crossV(light_,u_);
        std::vector<Vec2> pts;double scale=0;frustumFar_=-1e300;
        for(const auto& c:corners){
            pts.push_back(project(c));frustumFar_=std::max(frustumFar_,dot(c,light_));
            for(float x:c)scale=std::max(scale,double(std::fabs(x)));
        }
        frustum_=hull(pts);
        eps_=(scale+1)*1e-5;
    }
    // Projection basis, frustum hull (CCW in (u,v)), far extent along the
    // light and tolerance: the inputs of the GPU twin (GpuCascadedShadowCull).
    const Vec3& light()const{return light_;}
    const Vec3& u()const{return u_;}
    const Vec3& v()const{return v_;}
    const std::vector<Vec2>& frustumHull()const{return frustum_;}
    double frustumFar()const{return frustumFar_;}
    double tolerance()const{return eps_;}
    bool needed(const Vec3& lo,const Vec3& hi)const{
        std::vector<Vec2> pts;pts.reserve(8);
        double nearest=1e300;
        for(int k=0;k<8;++k){
            const Vec3 c{(k&1)?hi[0]:lo[0],(k&2)?hi[1]:lo[1],(k&4)?hi[2]:lo[2]};
            pts.push_back(project(c));nearest=std::min(nearest,dot(c,light_));
        }
        if(nearest>frustumFar_+eps_)return false;
        const auto box=hull(pts);
        return !separated(frustum_,box)&&!separated(box,frustum_);
    }
};

} // namespace aiverse::spatial
