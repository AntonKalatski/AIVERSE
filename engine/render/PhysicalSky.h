// Presentation only. PHYSIS remains the owner of authoritative weather.
#pragma once
#include <array>
#include "Math3D.h"
#include "../data/Json.h"
#include "../gfx/Gfx.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::render {
struct PostFrame;
struct PhysicalSkySettings {
    bool enabled=false, clouds=true, godRays=true;
    float metersPerUnit=1, seaLevel=0;
    float rayleigh=1, mie=1, sunRadiance=20;
    float cloudBase=1500, cloudThickness=1500, cloudScale=2400;
    float coverage=.45f, extinction=.003f, anisotropy=.65f;
    float windX=12, windZ=4, haze=.00001f, rayDistance=8000;
    // Night sky: procedural stars, Milky Way, airglow and a phased moon. Celestial motion
    // follows the main sun (hour angle around the pole), so any day/night driver moves them.
    bool stars=true, moon=true;
    float starBrightness=1, starDensity=1, twinkle=1, milkyWay=1, nightGlow=1;
    float latitude=45, north=0, starRotation=0;          // degrees; north: azimuth of north from +Z towards +X
    float moonPhase=.4f, moonSize=2.5f, moonBrightness=1, moonTilt=5; // phase 0 new .. .5 full .. 1 new
    // The planet: ground radius and air shell thickness, exponential scale heights of the gas
    // (Rayleigh) and of the aerosols (Mie), metres; aerosol single-scattering albedo per channel
    // (1,1,1 grey water haze; orange dust scatters less blue than it absorbs). Earth by default.
    float planetRadius=6360000, atmosphereHeight=100000, rayleighHeight=8000, mieHeight=1200;
    std::array<float,3> mieTint{1,1,1};
    // Albedo of the planet's ground where view rays end below the horizon (land beyond the drawn
    // scene), linear 0..1. {0,0,0}: no ground radiance (the former look, a dark band below the horizon).
    std::array<float,3> groundAlbedo{0,0,0};
};
// CPU evaluation shared by the shader uniforms, hosts (moon as a night key light) and tests.
struct PhysicalSkyCelestial {
    float3 pole{0,1,0};          // celestial north pole, world space
    float3 axisX{1,0,0},axisY{0,0,1}; // world -> celestial frame rows together with pole (rotates with sidereal time)
    float3 moonDir{0,1,0};       // unit direction to the moon
    float moonIllumination=0;    // lit fraction of the disk, 0..1
    float moonRadius=.0072f;     // angular radius in radians
};
inline float3 physicalSkyRotate(float3 v,float3 axis,float angle) {
    const float c=std::cos(angle),s=std::sin(angle);
    return v*c+cross(axis,v)*s+axis*(dot(axis,v)*(1-c));
}
inline PhysicalSkyCelestial evaluatePhysicalSkyCelestial(const PhysicalSkySettings& s,float3 sunDir) {
    constexpr float deg=3.14159265f/180.f;
    PhysicalSkyCelestial c;
    const float az=s.north*deg,lat=std::clamp(s.latitude,-89.9f,89.9f)*deg;
    const float3 up{0,1,0},northDir{std::sin(az),0,std::cos(az)};
    c.pole=normalize(northDir*std::cos(lat)+up*std::sin(lat));
    // Meridian reference: the zenith projected onto the celestial equator plane.
    const float3 meridian=normalize(up-c.pole*dot(up,c.pole));
    // Right-handed, Y up: north x up = east. Positive rotation about the pole points east;
    // the sky turns west, i.e. negative rotation, as the hour angle grows.
    const float3 east=cross(c.pole,meridian);
    const float sunLen=length(sunDir);
    const float3 sun=sunLen>1e-6f&&std::isfinite(sunLen)?sunDir*(1/sunLen):float3{0,1,0};
    const float hourAngle=std::atan2(-dot(sun,east),dot(sun,meridian)); // west positive
    // Stars turn with the sun; starRotation adds the seasonal (sidereal) offset.
    const float spin=hourAngle+s.starRotation*deg;
    c.axisX=physicalSkyRotate(meridian,c.pole,-spin);
    c.axisY=physicalSkyRotate(east,c.pole,-spin);
    // Moon: on the great circle through the sun towards the east (a full moon is opposite the sun,
    // with the opposite declination), tilted off that circle like the lunar orbit off the ecliptic.
    const float phase=s.moonPhase-std::floor(s.moonPhase),elongation=phase*6.2831853f;
    float3 axis=c.pole-sun*dot(c.pole,sun);
    axis=length(axis)>1e-4f?normalize(axis):meridian;
    float3 moon=physicalSkyRotate(sun,axis,elongation); // waxing: east of the sun, sets after it
    moon=physicalSkyRotate(moon,sun,s.moonTilt*deg);
    c.moonDir=normalize(moon);
    c.moonIllumination=.5f*(1-std::cos(elongation));
    c.moonRadius=.0045f*s.moonSize;
    return c;
}
// CPU twin of the pass's clear-sky single scattering (skyAtmosphere in PhysicalSkyShaders.h):
// radiance towards `dir` seen from `altitude` metres, for a unit sun along `sunDir`, before the
// sun colour, intensity and sunRadiance. Hosts use it to match fog, ambient and sky colours of
// forward shading to the drawn atmosphere (physicalSkyRadiance(s,sun,{0,0,1}) is the horizon).
inline float3 physicalSkyRadiance(const PhysicalSkySettings& s,float3 sunDir,float3 dir,
                                  float altitude=1,int steps=16,int lightSteps=4) {
    const float r0=s.planetRadius,r1=s.planetRadius+s.atmosphereHeight;
    const float hr=s.rayleighHeight,hm=s.mieHeight;
    auto mul=[](float3 a,float3 b){return float3{a.x*b.x,a.y*b.y,a.z*b.z};};
    auto unit=[](float3 v){const float l=length(v);return l>1e-6f&&std::isfinite(l)?v*(1/l):float3{0,1,0};};
    const float3 d=unit(dir),sun=unit(sunDir);
    auto sphere=[](float3 o,float3 v,float r,float& t0,float& t1){
        const float b=dot(o,v),c=dot(o,o)-r*r,h=b*b-c;
        if(h<0){t0=1;t1=-1;return;}
        const float q=std::sqrt(h);t0=-b-q;t1=-b+q;
    };
    const float3 o{0,r0+std::max(altitude,1.f),0};
    float a0,a1,g0,g1;
    sphere(o,d,r1,a0,a1);
    if(a1<=0)return {};
    sphere(o,d,r0,g0,g1);
    const float reach=g0>0?std::min(a1,g0):a1,ds=reach/float(std::max(steps,1));
    const float3 betaR=float3{5.802e-6f,13.558e-6f,33.1e-6f}*s.rayleigh;
    const float betaM=3.996e-6f*s.mie;
    const float3 scatterM=float3{s.mieTint[0],s.mieTint[1],s.mieTint[2]}*betaM;
    float odR=0,odM=0;float3 sumR{},sumM{};
    for(int i=0;i<steps;++i){
        const float3 p=o+d*((float(i)+.5f)*ds);
        const float h=std::max(length(p)-r0,0.f);
        const float dr=std::exp(-h/hr),dm=std::exp(-h/hm);
        odR+=dr*ds*.5f;odM+=dm*ds*.5f;
        float l0,l1,e0,e1;
        sphere(p,sun,r1,l0,l1);sphere(p,sun,r0,e0,e1);
        if(e0<=0){
            const float ls=std::max(l1,0.f)/float(std::max(lightSteps,1));
            float lr=0,lm=0;
            for(int j=0;j<lightSteps;++j){
                const float hj=std::max(length(p+sun*((float(j)+.5f)*ls))-r0,0.f);
                lr+=std::exp(-hj/hr)*ls;lm+=std::exp(-hj/hm)*ls;
            }
            const float3 tau=betaR*(odR+lr)+float3{1,1,1}*(betaM*1.1f*(odM+lm));
            const float3 tr{std::exp(-tau.x),std::exp(-tau.y),std::exp(-tau.z)};
            sumR+=tr*(dr*ds);sumM+=tr*(dm*ds);
        }
        odR+=dr*ds*.5f;odM+=dm*ds*.5f;
    }
    const float mu=dot(d,sun),g=.76f;
    const float phaseM=(1-g*g)/(12.566371f*std::pow(std::max(1+g*g-2*g*mu,.001f),1.5f));
    float3 col=mul(sumR,betaR)*(.0596831f*(1+mu*mu))+mul(sumM,scatterM)*phaseM;
    if(g0>0&&(s.groundAlbedo[0]>0||s.groundAlbedo[1]>0||s.groundAlbedo[2]>0)){
        // The ground below the horizon: Lambertian albedo under the transmitted sun.
        const float3 hit=o+d*g0,up=unit(hit);
        const float lit=std::max(dot(up,sun),0.f);
        if(lit>0){
            float l0,l1;sphere(float3{0,r0+1,0},sun,r1,l0,l1);
            const float ls=std::max(l1,0.f)/8.f;float lr=0,lm=0;
            for(int j=0;j<8;++j){const float hj=std::max(length(float3{0,r0+1,0}+sun*((float(j)+.5f)*ls))-r0,0.f);
                lr+=std::exp(-hj/hr)*ls;lm+=std::exp(-hj/hm)*ls;}
            const float3 sunTau=betaR*lr+float3{1,1,1}*(betaM*1.1f*lm),viewTau=betaR*odR+float3{1,1,1}*(betaM*1.1f*odM);
            const float3 t{std::exp(-sunTau.x-viewTau.x),std::exp(-sunTau.y-viewTau.y),std::exp(-sunTau.z-viewTau.z)};
            col+=mul(float3{s.groundAlbedo[0],s.groundAlbedo[1],s.groundAlbedo[2]},t)*(.31830989f*lit);
        }
    }
    return col*s.sunRadiance;
}
struct PhysicalSkyBudget { int atmosphereSteps, cloudSteps, lightSteps, raySteps; };
inline PhysicalSkyBudget physicalSkyBudget(int quality) {
    if(quality<=0)return {};
    if(quality==1)return {8,24,3,8};
    if(quality==2)return {12,48,4,16};
    return {20,96,6,32};
}
inline PhysicalSkySettings sanitizePhysicalSky(PhysicalSkySettings s) {
    const PhysicalSkySettings d;
    auto finite=[](float v,float fallback,float lo,float hi) {
        return std::isfinite(v)?std::clamp(v,lo,hi):fallback;
    };
#define SKY_LIMIT(field,lo,hi) s.field=finite(s.field,d.field,lo,hi)
    SKY_LIMIT(metersPerUnit,.001f,1000.f); SKY_LIMIT(seaLevel,-100000.f,100000.f);
    SKY_LIMIT(rayleigh,0.f,8.f); SKY_LIMIT(mie,0.f,8.f); SKY_LIMIT(sunRadiance,0.f,100.f);
    SKY_LIMIT(cloudBase,100.f,15000.f); SKY_LIMIT(cloudThickness,100.f,8000.f);
    SKY_LIMIT(cloudScale,100.f,50000.f); SKY_LIMIT(coverage,0.f,1.f);
    SKY_LIMIT(extinction,0.f,.1f); SKY_LIMIT(anisotropy,-.9f,.9f);
    SKY_LIMIT(windX,-200.f,200.f); SKY_LIMIT(windZ,-200.f,200.f);
    SKY_LIMIT(haze,0.f,.002f); SKY_LIMIT(rayDistance,1.f,50000.f);
    SKY_LIMIT(starBrightness,0.f,20.f); SKY_LIMIT(starDensity,0.f,4.f); SKY_LIMIT(twinkle,0.f,4.f);
    SKY_LIMIT(milkyWay,0.f,8.f); SKY_LIMIT(nightGlow,0.f,10.f);
    SKY_LIMIT(latitude,-90.f,90.f); SKY_LIMIT(north,-360.f,360.f); SKY_LIMIT(starRotation,-360.f,360.f);
    SKY_LIMIT(moonPhase,0.f,1.f); SKY_LIMIT(moonSize,.2f,8.f); SKY_LIMIT(moonBrightness,0.f,20.f);
    SKY_LIMIT(moonTilt,-30.f,30.f);
    SKY_LIMIT(planetRadius,100000.f,100000000.f); SKY_LIMIT(rayleighHeight,100.f,200000.f);
    SKY_LIMIT(mieHeight,10.f,50000.f);
    // The shell must hold several scale heights of gas; never thinner than 6 H.
    s.atmosphereHeight=finite(s.atmosphereHeight,d.atmosphereHeight,1000.f,2000000.f);
    s.atmosphereHeight=std::max(s.atmosphereHeight,6*std::max(s.rayleighHeight,s.mieHeight));
    for(auto& c:s.mieTint)c=finite(c,1.f,0.f,1.f);
    for(auto& c:s.groundAlbedo)c=finite(c,0.f,0.f,1.f);
#undef SKY_LIMIT
    return s;
}
// Each postfx.physicalSky block overlays the previous scope. Missing blocks reset
// to defaults on configure, preventing atmosphere leakage on project/map switches.
inline PhysicalSkySettings parsePhysicalSky(const Json& game,const Json& map,
                                            std::vector<std::string>* issues=nullptr) {
    PhysicalSkySettings s;
    for(const Json* scope:{&game,&map}) {
        const auto& j=(*scope)["physicalSky"];
        if(j.isNull())continue;
        if(!j.isObject()){if(issues)issues->push_back("physicalSky: expected object");continue;}
        for(const auto& [key,value]:j.members()) {
            bool known=false;
#define SKY_BOOL(field) if(key==#field){known=true;if(value.type()==Json::Type::Bool)s.field=value.boolean();else if(issues)issues->push_back("physicalSky."+key+": expected boolean");}
            SKY_BOOL(enabled) SKY_BOOL(clouds) SKY_BOOL(godRays) SKY_BOOL(stars) SKY_BOOL(moon)
#undef SKY_BOOL
#define SKY_FLOAT(field) if(key==#field){known=true;if(value.isNumber())s.field=float(value.toDouble());else if(issues)issues->push_back("physicalSky."+key+": expected number");}
            SKY_FLOAT(metersPerUnit) SKY_FLOAT(seaLevel) SKY_FLOAT(rayleigh) SKY_FLOAT(mie)
            SKY_FLOAT(sunRadiance) SKY_FLOAT(cloudBase) SKY_FLOAT(cloudThickness)
            SKY_FLOAT(cloudScale) SKY_FLOAT(coverage) SKY_FLOAT(extinction) SKY_FLOAT(anisotropy)
            SKY_FLOAT(windX) SKY_FLOAT(windZ) SKY_FLOAT(haze) SKY_FLOAT(rayDistance)
            SKY_FLOAT(starBrightness) SKY_FLOAT(starDensity) SKY_FLOAT(twinkle) SKY_FLOAT(milkyWay)
            SKY_FLOAT(nightGlow) SKY_FLOAT(latitude) SKY_FLOAT(north) SKY_FLOAT(starRotation)
            SKY_FLOAT(moonPhase) SKY_FLOAT(moonSize) SKY_FLOAT(moonBrightness) SKY_FLOAT(moonTilt)
            SKY_FLOAT(planetRadius) SKY_FLOAT(atmosphereHeight) SKY_FLOAT(rayleighHeight) SKY_FLOAT(mieHeight)
#undef SKY_FLOAT
            for(auto [name,rgb]:{std::pair<const char*,std::array<float,3>*>{"mieTint",&s.mieTint},{"groundAlbedo",&s.groundAlbedo}})
                if(key==name){
                    known=true;
                    if(value.isArray()&&value.size()==3&&value[0].isNumber()&&value[1].isNumber()&&value[2].isNumber())
                        for(int i=0;i<3;++i)(*rgb)[i]=float(value[i].toDouble());
                    else if(issues)issues->push_back("physicalSky."+key+": expected [r, g, b]");
                }
            if(!known&&issues)issues->push_back("physicalSky: unknown key '"+key+"'");
        }
    }
    return sanitizePhysicalSky(s);
}
class PhysicalSky {
public:
    void shutdown(gfx::Device&);
    bool draw(gfx::Device&,const PostFrame&,const PhysicalSkySettings&,int quality,double seconds,
              gfx::TextureHandle source,gfx::TextureHandle depth,
              gfx::TextureHandle target,gfx::TextureHandle scratchDepth,gfx::BufferHandle triangle,
              const float2* displacementMeters=nullptr);
    const std::string& lastError()const{return error_;}
private:
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    gfx::TextureHandle shaftLight_,shaftDepth_;
    gfx::TextureHandle cloudLight_,cloudDepth_;
    int cloudWidth_=0,cloudHeight_=0;
    float2 shaftCenter_{};
    std::array<float,9> shaftKey_{};
    bool shaftReady_=false,shaftUnavailable_=false;
    bool failed_=false;
    std::string error_;
};
}
