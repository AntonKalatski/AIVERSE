#pragma once
#include "ShadowCasterCulling.h"
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Cascaded shadow-map caster culling (SPATIUM stage 45). The camera frustum is
// cut into cascades at practical split distances (blend of logarithmic and
// uniform, weight `lambda`); each slice gets a DirectionalShadowCull and a
// stable light-space bound (bounding sphere of the slice, snapped to whole
// shadow texels so the cascade does not shimmer when the camera moves).
// casterMask(lo,hi) returns bit c set when the caster's shadow volume reaches
// cascade c. Conservative per cascade, exactly as DirectionalShadowCull.
// GPU twin: GpuCascadedShadowCull.h (a documented conservative superset).
struct ShadowCamera {
    std::array<float,3> eye{},forward{0,0,-1},up{0,1,0};
    float fovY=1.0f,aspect=1.0f,nearZ=0.1f,farZ=100.0f;
};
// Split distances d[0]=near .. d[count]=far.
inline std::vector<float> practicalCascadeSplits(float nearZ,float farZ,uint32_t count,float lambda){
    if(!(nearZ>0)||!(farZ>nearZ)||!count||count>8||!(lambda>=0&&lambda<=1))throw std::invalid_argument("invalid cascade splits");
    std::vector<float> d(count+1);
    for(uint32_t i=0;i<=count;++i){
        const double f=double(i)/count;
        const double logD=double(nearZ)*std::pow(double(farZ)/nearZ,f),uniD=nearZ+(double(farZ)-nearZ)*f;
        d[i]=float(lambda*logD+(1-lambda)*uniD);
    }
    d[0]=nearZ;d[count]=farZ;
    return d;
}
// The 8 world corners of the camera slice [z0,z1] (near quad then far quad).
inline std::array<std::array<float,3>,8> cameraSliceCorners(const ShadowCamera& c,float z0,float z1){
    auto norm=[](std::array<double,3> a){const double l=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);for(auto& x:a)x/=l;return a;};
    auto cr=[](const std::array<double,3>& a,const std::array<double,3>& b){return std::array<double,3>{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};};
    const auto f=norm({c.forward[0],c.forward[1],c.forward[2]});
    const auto r=norm(cr(f,{c.up[0],c.up[1],c.up[2]}));
    const auto u=cr(r,f);
    const double ty=std::tan(double(c.fovY)*0.5),tx=ty*c.aspect;
    std::array<std::array<float,3>,8> out{};
    for(int k=0;k<8;++k){
        const double z=(k&4)?z1:z0,sx=(k&1)?1:-1,sy=(k&2)?1:-1;
        for(int a=0;a<3;++a)out[size_t(k)][size_t(a)]=float(c.eye[size_t(a)]+f[size_t(a)]*z+r[size_t(a)]*(sx*tx*z)+u[size_t(a)]*(sy*ty*z));
    }
    return out;
}
class CascadedShadowCull {
public:
    using Vec3=DirectionalShadowCull::Vec3;
    struct Cascade {
        float nearZ=0,farZ=0;
        std::array<float,3> centre{};   // light-space (u, v, along light) centre, texel snapped
        float radius=0;                 // orthographic half extent
        DirectionalShadowCull cull;
    };
private:
    std::vector<Cascade> cascades_;
public:
    // resolution: shadow map texels per cascade side (texel snapping).
    CascadedShadowCull(const ShadowCamera& camera,const Vec3& lightDirection,uint32_t count,float lambda=0.7f,uint32_t resolution=2048){
        const auto splits=practicalCascadeSplits(camera.nearZ,camera.farZ,count,lambda);
        for(uint32_t i=0;i<count;++i){
            const auto corners=cameraSliceCorners(camera,splits[i],splits[i+1]);
            DirectionalShadowCull cull(corners,lightDirection);
            // Stable bound: sphere through the slice centre, radius = farthest corner.
            std::array<double,3> mid{};
            for(const auto& c:corners)for(int a=0;a<3;++a)mid[size_t(a)]+=c[size_t(a)]/8.0;
            double rad=0;
            for(const auto& c:corners){double s=0;for(int a=0;a<3;++a){const double e=c[size_t(a)]-mid[size_t(a)];s+=e*e;}rad=std::max(rad,std::sqrt(s));}
            rad=std::ceil(rad*16)/16;   // quantised so small camera turns keep the same size
            const double texel=2*rad/std::max<uint32_t>(resolution,1);
            auto dotd=[&](const Vec3& b){return mid[0]*b[0]+mid[1]*b[1]+mid[2]*b[2];};
            Cascade c{splits[i],splits[i+1],{},float(rad),cull};
            c.centre={float(std::floor(dotd(cull.u())/texel)*texel),float(std::floor(dotd(cull.v())/texel)*texel),float(dotd(cull.light()))};
            cascades_.push_back(std::move(c));
        }
    }
    const std::vector<Cascade>& cascades()const{return cascades_;}
    uint32_t casterMask(const Vec3& lo,const Vec3& hi)const{
        uint32_t m=0;
        for(size_t c=0;c<cascades_.size();++c)if(cascades_[c].cull.needed(lo,hi))m|=1u<<c;
        return m;
    }
};

} // namespace aiverse::spatial
