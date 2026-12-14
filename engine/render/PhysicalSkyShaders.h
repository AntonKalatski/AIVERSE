#pragma once
#include "WebShaderSource.h"
namespace aiverse::render::physicalsky {
// One common GLSL/MSL implementation: metres, Y up, linear radiance.
AIVERSE_WEB_SHADER_SOURCE(helpers,
    R"(
float skyHash(vec3 p){p=fract(p*.1031);p+=dot(p,p.yzx+33.33);return fract((p.x+p.y)*p.z);}
float skyNoise(vec3 p){
    vec3 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(mix(skyHash(i),skyHash(i+vec3(1,0,0)),f.x),
                   mix(skyHash(i+vec3(0,1,0)),skyHash(i+vec3(1,1,0)),f.x),f.y),
               mix(mix(skyHash(i+vec3(0,0,1)),skyHash(i+vec3(1,0,1)),f.x),
                   mix(skyHash(i+vec3(0,1,1)),skyHash(i+vec3(1,1,1)),f.x),f.y),f.z);
}
float skyPhase(float mu,float g){return (1.0-g*g)/(12.566371*pow(max(1.0+g*g-2.0*g*mu,.001),1.5));}
vec2 skySphere(vec3 o,vec3 d,float r){float b=dot(o,d),c=dot(o,o)-r*r,h=b*b-c;if(h<0.0)return vec2(1,-1);h=sqrt(h);return vec2(-b-h,-b+h);}
// Stable intersections also for cameras inside/above a cloud layer and horizontal rays.
vec2 skyLayer(vec3 o,vec3 d,vec4 layer,float cap){
    if(abs(d.y)<.00001)return o.y>=layer.x&&o.y<=layer.x+layer.y?vec2(0,cap):vec2(1,-1);
    float a=(layer.x-o.y)/d.y,b=(layer.x+layer.y-o.y)/d.y;
    return vec2(max(0.0,min(a,b)),min(cap,max(a,b)));
}
float skyDensity(vec3 p,vec4 layer,vec4 weather){
    float h=(p.y-layer.x)/layer.y;
    if(h<=0.0||h>=1.0||layer.w<=0.0)return 0.0;
    vec3 q=(p+vec3(weather.x,0,weather.y))/layer.z;
    q.y*=2.0;
    // Value noise is in [0,1] and erosion only removes density.
    // Stop once the remaining octaves cannot reach the coverage threshold.
    float threshold=1.0-layer.w;
    float n=.57*skyNoise(q);
    if(n+.430001<threshold)return 0.0;
    n+=.28*skyNoise(q*2.03);
    if(n+.150001<threshold)return 0.0;
    n+=.15*skyNoise(q*4.11);
    if(n<threshold)return 0.0;
    float shape=smoothstep(0.0,.18,h)*(1.0-smoothstep(.65,1.0,h));
    float erosion=.12*skyNoise(q*9.3);
    return clamp((n-(1.0-layer.w)-erosion)/.2,0.0,1.0)*shape;
}
float skyCloudSun(vec3 p,vec3 sun,vec4 layer,vec4 weather,float samples){
    if(sun.y<=0.0)return 0.0;
    vec2 hit=skyLayer(p,sun,layer,50000.0);
    if(hit.y<=hit.x)return 1.0;
    float stepLen=(hit.y-hit.x)/samples,tau=0.0;
    for(int j=0;j<6;++j){if(float(j)>=samples)break;
        tau+=skyDensity(p+sun*(hit.x+(float(j)+.5)*stepLen),layer,weather)*stepLen*weather.z;
    }
    return exp(-tau);
}
vec3 skySunTransmission(float altitude,vec3 sun,vec4 air,vec4 globe,vec4 aero){
    vec3 p=vec3(0,globe.x+max(altitude,1.0),0);
    if(skySphere(p,sun,globe.x).x>0.0)return vec3(0);
    float ds=max(skySphere(p,sun,globe.y).y,0.0)/8.0;
    vec2 optical=vec2(0);
    for(int j=0;j<8;++j){float h=max(length(p+sun*((float(j)+.5)*ds))-globe.x,0.0);optical+=exp(-h/globe.zw)*ds;}
    return exp(-vec3(.000005802,.000013558,.000033100)*air.x*optical.x-vec3(.000003996)*air.y*1.1*optical.y);
}
// Single scattering in an exponential spherical Earth atmosphere (Rayleigh + Mie).
vec3 skyAtmosphere(vec3 eye,vec3 dir,vec3 sun,vec4 air,vec4 globe,vec4 aero,vec4 albedo,float steps){
    vec3 o=vec3(0,globe.x+max(eye.y,1.0),0);
    vec2 hit=skySphere(o,dir,globe.y);
    if(hit.y<=0.0)return vec3(0);
    vec2 ground=skySphere(o,dir,globe.x);
    float reach=hit.y;
    if(ground.x>0.0)reach=min(reach,ground.x);
    float ds=reach/steps;vec2 optical=vec2(0);vec3 sumR=vec3(0),sumM=vec3(0);
    vec3 betaR=vec3(.000005802,.000013558,.000033100)*air.x;
    vec3 betaM=vec3(.000003996)*air.y;
    vec3 scatterM=betaM*aero.rgb; // aerosol albedo: dust scatters less blue than it extinguishes
    for(int i=0;i<20;++i){if(float(i)>=steps)break;
        vec3 p=o+dir*((float(i)+.5)*ds);float altitude=max(length(p)-globe.x,0.0);
        vec2 den=exp(-altitude/globe.zw);
        optical+=den*ds*.5;
        vec2 sunlight=skySphere(p,sun,globe.y),earth=skySphere(p,sun,globe.x);
        vec2 lightOptical=vec2(0);float ls=max(sunlight.y,0.0)/4.0;
        if(earth.x<=0.0){
            for(int j=0;j<4;++j){float h=max(length(p+sun*((float(j)+.5)*ls))-globe.x,0.0);lightOptical+=exp(-h/globe.zw)*ls;}
            vec3 tr=exp(-betaR*(optical.x+lightOptical.x)-betaM*1.1*(optical.y+lightOptical.y));
            sumR+=tr*(den.x*ds);sumM+=tr*(den.y*ds);
        }
        optical+=den*ds*.5;
    }
    float mu=dot(dir,sun);
    vec3 col=air.z*(sumR*betaR*(.0596831*(1.0+mu*mu))+sumM*scatterM*skyPhase(mu,.76));
    if(ground.x<=0.0){
        float disk=smoothstep(cos(.0049),cos(.0044),mu);
        col+=air.z*disk*exp(-betaR*optical.x-betaM*1.1*optical.y);
    }else if(dot(albedo.rgb,albedo.rgb)>0.0){
        // Rays below the horizon end on the planet's ground: Lambertian albedo lit by the
        // transmitted sun (the far land beyond the drawn scene), seen through the air in front.
        vec3 hitPoint=o+dir*ground.x;vec3 up=normalize(hitPoint);
        float lit=max(dot(up,sun),0.0);
        vec3 sunAtGround=lit>0.0?skySunTransmission(0.0,sun,air,globe,aero):vec3(0);
        col+=air.z*albedo.rgb*(.31830989*lit)*sunAtGround*exp(-betaR*optical.x-betaM*1.1*optical.y);
    }
    return col;
}

// ---- Night sky: stars, Milky Way, moon and airglow in a celestial frame (rows celX/celY/celZ).
float skyFbm(vec3 p){return .5*skyNoise(p)+.25*skyNoise(p*2.07)+.125*skyNoise(p*4.13)+.0625*skyNoise(p*8.21);}
vec3 skyStarColor(float h){
    vec3 c=mix(vec3(.6,.7,1.0),vec3(1.0,.97,.92),smoothstep(0.0,.45,h));
    c=mix(c,vec3(1.0,.84,.64),smoothstep(.74,.9,h));
    return mix(c,vec3(1.0,.64,.46),smoothstep(.95,1.0,h));
}
// One star per accepted grid cell on a one-cell spherical shell; the eight cells around the nearest
// corner are tested. The gaussian footprint never shrinks below the pixel (TAA keeps it stable).
vec3 skyStarLayer(vec3 c,float scale,float density,float sigma,float flux,float seed,float time,float twinkle){
    vec3 q=c*scale;vec3 base=floor(q-.5);vec3 sum=vec3(0);
    float sg=min(sigma*scale,.16);float s2=sg*sg;float cut=min(9.0*s2,.16);
    for(int i=0;i<8;++i){
        vec3 cell=base+vec3(float(i&1),float((i>>1)&1),float((i>>2)&1));
        float h=skyHash(cell+seed);
        if(h>density)continue;
        vec3 j=vec3(skyHash(cell+seed+17.1),skyHash(cell+seed+31.7),skyHash(cell+seed+47.3));
        vec3 sp=cell+.2+.6*j;float r=length(sp);
        if(abs(r-scale)>.5)continue;
        vec3 dv=q-sp*(scale/r);float d2=dot(dv,dv);
        if(d2>cut)continue;
        float m=skyHash(cell+seed+5.9);
        float f=flux*(.012+.1*m*m*m+3.0*pow(m,16.0)); // steep magnitude curve: many faint, few bright
        float tw=1.0+twinkle*(.55*sin(time*(9.0+7.0*j.x)+m*40.0)+.45*sin(time*(15.0+9.0*j.y)+h*90.0));
        sum+=skyStarColor(skyHash(cell+seed+71.3))*(f*max(tw,0.0)*exp(-.5*d2/s2));
    }
    return sum;
}
// rgb: Milky Way radiance (unit intensity), w: band weight that also densifies faint stars.
vec4 skyMilkyWay(vec3 c){
    const vec3 gp=vec3(-.8677,-.1980,.4560);
    const vec3 gc=vec3(-.0550,-.8734,-.4839);
    float b=dot(c,gp),centre=max(dot(c,gc),0.0);
    float width=.1+.14*centre*centre;
    float band=exp(-b*b/(width*width));
    float bulge=exp(-(1.0-dot(c,gc))*35.0);
    float clouds=skyFbm(c*5.0),fine=skyFbm(c*19.0+3.1);
    float glow=(band*(.2+1.2*clouds*clouds)*(.7+.6*centre)+bulge*1.2)*(.5+.7*fine);
    float lane=exp(-b*b/(width*width*.1))*smoothstep(.38,.7,skyFbm(c*8.0+7.3))*(.3+.7*centre);
    glow*=1.0-.9*lane;
    vec3 col=mix(vec3(.62,.7,1.0),vec3(1.0,.86,.7),clamp(centre*centre*centre+bulge,0.0,1.0));
    return vec4(col*glow,band+bulge);
}
// rgb: moon disk radiance, a: coverage (hides stars behind the disk).
vec4 skyMoonDisk(vec3 d,vec3 m,float radius,vec3 sun,float pix){
    vec3 t1=normalize(cross(m,abs(m.y)<.99?vec3(0,1,0):vec3(1,0,0))),t2=cross(m,t1);
    vec2 uv=vec2(dot(d,t1),dot(d,t2))/radius;
    float r=length(uv),aa=max(pix/radius,.002);
    if(dot(d,m)<0.0||r>1.0+aa)return vec4(0);
    float edge=1.0-smoothstep(1.0-aa,1.0+aa,r);
    vec3 n=t1*uv.x+t2*uv.y-m*sqrt(max(1.0-r*r,0.0));
    float mu=dot(n,sun);
    float lit=smoothstep(-.03,.12,mu)*(.35+.65*max(mu,0.0));
    float maria=skyFbm(n*2.2+11.0);
    float albedo=mix(.5,1.0,smoothstep(.43,.58,maria))*(.82+.18*skyNoise(n*21.0))*(.8+.2*skyNoise(n*55.0));
    vec3 col=vec3(1.0,.97,.92)*albedo*lit+vec3(.55,.65,.85)*albedo*.012;
    return vec4(col*edge,edge);
}
// Moonlight colour/intensity reaching the scene (also lights clouds); zero below the horizon.
vec3 skyLunar(vec4 moon,vec4 moonLight,vec4 air,vec4 globe,vec4 aero,float altitude){
    if(moonLight.w<.5||moonLight.z<=0.0)return vec3(0);
    vec3 tr=skySunTransmission(altitude,moon.xyz,air,globe,aero)*moonLight.z;
    // Slightly blue: the eye's night (scotopic) response, the usual look of moonlight.
    return vec3(.72,.84,1.0)*tr*(moonLight.y*pow(moonLight.x,1.5)*.25);
}
vec3 skyNight(vec3 d,float altitude,vec3 atmo,vec4 air,vec4 globe,vec4 aero,vec3 sun,vec3 sunLight,vec4 celX,vec4 celY,vec4 celZ,
              vec4 moon,vec4 moonLight,vec4 night,vec4 night2,float pix,vec3 lunar){
    if(night2.x<=0.0&&night2.z<.5&&moonLight.w<.5)return vec3(0);
    float up=max(d.y,0.0);
    vec3 tr=skySunTransmission(altitude,d,air,globe,aero);
    // Airglow and moonlit air: faint, brighter towards the horizon (longer path). Night extras fade
    // out in daylight (night2.w) and below the horizon, where the atmosphere stands for the ground.
    float horizon=pow(1.0-up,4.0);
    float above=smoothstep(-.04,.01,d.y);
    vec3 col=night2.x*night2.w*(vec3(.0012,.0018,.0034)+vec3(.0022,.0036,.0034)*horizon);
    // Twilight after sunset: multiple scattering that the single-scattering atmosphere lacks — a blue
    // dome and a warm belt towards the set sun, fading out by astronomical night (about -12 degrees).
    float sunLum=clamp(dot(sunLight,vec3(.2126,.7152,.0722)),0.0,4.0);
    float dusk=sunLum*smoothstep(-.21,0.0,sun.y)*(1.0-smoothstep(0.0,.08,sun.y));
    if(dusk>0.0){
        vec2 hz=d.xz/max(length(d.xz),1e-4),sz=sun.xz/max(length(sun.xz),1e-4);
        float towards=max(dot(hz,sz),0.0);
        float belt=pow(1.0-up,6.0)*(.25+.75*towards*towards);
        col+=dusk*dusk*air.z*(vec3(.0016,.0032,.0075)*(.5+.5*pow(1.0-up,2.0))+vec3(.012,.0055,.0022)*belt);
    }
    float lum=dot(lunar,vec3(.2126,.7152,.0722));
    float mu=max(dot(d,moon.xyz),0.0);
    col+=lunar*(vec3(.022,.034,.06)*(.25+.75*horizon)+vec3(.7,.74,.8)*air.y*(.06*pow(mu,24.0)+.5*pow(mu,600.0)));
    col*=above;
    if(pix<=0.0)return col;
    float lumSky=dot(atmo+col,vec3(.2126,.7152,.0722));
    float visible=(1.0/(1.0+lumSky*500.0))*(1.0-.97*min(dusk*1.4,1.0));
    vec3 c=vec3(dot(d,celX.xyz),dot(d,celY.xyz),dot(d,celZ.xyz));
    vec3 stars=vec3(0);
    vec4 galaxy=skyMilkyWay(c);
    if(night2.z>.5){
        float sigma=max(pix*.75,.00035);
        float norm=night.x*(.00085*.00085)/(sigma*sigma);
        float tw=night.w*(.12+.6*horizon);
        float dense=night.y*(1.0+2.5*galaxy.w);
        stars+=skyStarLayer(c,40.0,.14*night.y,sigma,6.0,0.0,night2.y,tw);
        stars+=skyStarLayer(c,95.0,.22*night.y,sigma,1.8,101.0,night2.y,tw);
        stars+=skyStarLayer(c,210.0,clamp(.12*dense,0.0,.95),sigma,.7,211.0,night2.y,tw*.6);
        stars*=norm;
        stars+=galaxy.rgb*(night.z*.32);
    }
    vec3 disk=vec3(0);float cover=0.0;
    if(moonLight.w>.5){
        vec4 m=skyMoonDisk(d,moon.xyz,moon.w,sun,pix);
        disk=m.rgb*(moonLight.y*2.0);cover=m.a;
    }
    // Celestial light is extinguished by the air along the view ray and lost in a bright sky.
    return col+tr*(stars*visible*(1.0-cover)+disk*mix(.35,1.0,visible));
}
)");
AIVERSE_WEB_SHADER_SOURCE(body,
    R"(
    if(shaftGrid.w<0.0){
        vec2 xz=shaftGrid.xy+(s-.5)*shaftGrid.z;
        float tr=skyCloudSun(vec3(xz.x,layer.x,xz.y),sun.xyz,layer,vec4(0,0,weather.zw),budget.z);
        RETURN(vec4(tr,tr,tr,1.0));
    }
    // world.zw: UV offset of the scene depth when an earlier temporal resolve already unjittered the colour.
    vec2 uv=UV(s);vec4 center=COLOR(uv);float z=DEPTH(UV(s+world.zw));
    vec4 nh=invVP*vec4(s*2.0-1.0,1.0-px.w,1.0);
    // Only the clear depth belongs to the sky. A fixed 1e-5 threshold
    // incorrectly erases distant geometry when the near plane is in microns.
    bool cloudPass=options.w<0.0;
    bool skyPixel=cloudPass||z>=1.0;
    float sampleDepth=skyPixel?.99999:z;
    vec4 fh=invVP*vec4(s*2.0-1.0,sampleDepth*px.w+1.0-px.w,1.0);
    vec3 origin=nh.xyz/nh.w,endpoint=fh.xyz/fh.w;
    vec3 direction=normalize(endpoint-origin);
    float reach=skyPixel?50000.0:length(endpoint-origin)*world.x;
    // Keep both ends camera-relative through the subtraction. Only volume
    // and shadow sampling require an absolute world-space position.
    vec3 o=(origin+vec3(celX.w,celY.w,celZ.w))*world.x-vec3(0,world.y,0);
    vec3 sd=sun.xyz;
    vec2 interval=skyLayer(o,direction,layer,reach);
    bool crossesCloud=interval.y>interval.x&&layer.w>0.0;
    bool dayField=abs(options.w)>1.5;
    bool reuseDay=false;
    if(options.w>1.5&&skyPixel&&dot(direction,sd)<.99985&&abs(direction.y)>.012){
        // Sample a clear-sky field only if its shaft samples cannot intersect a
        // sharp local shadow. The affine shadow projection makes each clip axis
        // monotonic along the segment, so an excluded axis is sufficient.
        bool localShadow=false;
        if(options.x>.5&&options.z>.5&&weather.w>0.0){
            float reachAir=min(reach,options.y),halfStep=.5*reachAir/budget.w;
            vec3 start=(o+direction*halfStep+vec3(0,world.y,0))/world.x;
            vec3 end=(o+direction*(reachAir-halfStep)+vec3(0,world.y,0))/world.x;
            vec4 a=lightVP*vec4(start,1),b=lightVP*vec4(end,1);
            vec3 lo=min(a.xyz/a.w,b.xyz/b.w),hi=max(a.xyz/a.w,b.xyz/b.w);
            localShadow=a.w*b.w<=0.0||!(hi.x< -1.0||hi.y< -1.0||hi.z<1.0-px.w||lo.x>1.0||lo.y>1.0||lo.z>1.0);
        }
        reuseDay=!localShadow;
    }
    if(!skyPixel&&!crossesCloud){
        // No visible cloud or sky lies on this segment. Extinction, sun
        // transmission and both shadow terms are bounded by one. Thus
        // optical depth times unattenuated sunlight bounds all shaft radiance.
        float tau=options.x>0.5?min(reach,options.y)*weather.w:0.0;
        vec3 surface=max(center.rgb,vec3(0));
        float scatterBound=tau*skyPhase(dot(direction,sd),.65)*air.z;
        vec3 maxScatter=scatterBound*abs(sunColor.rgb*aero.rgb);
        // Keep the relative error below one quarter of an RGBA16F ULP
        // even at the high end of a binade. Dark channels retain the full path.
        vec3 tolerance=surface*(1.0/16384.0);
        if(maxScatter.x<=tolerance.x&&maxScatter.y<=tolerance.y&&maxScatter.z<=tolerance.z){
            RETURN(vec4(surface*exp(-tau),center.a));
        }
    }
    vec3 solar=o.y<=layer.x?layerSolar:sunColor.rgb*skySunTransmission(o.y,sd,air,globe,aero);
    float sampleOffset=.2+.6*skyHash(vec3(floor(s/px.xy),0));
    vec3 lunar=o.y<=layer.x?layerLunar:skyLunar(moon,moonLight,air,globe,aero,o.y);
    vec3 background=center.rgb;
    if(skyPixel&&(!cloudPass||dayField)){
        vec4 nh2=invVP*vec4((s+vec2(px.x,0.0))*2.0-1.0,1.0-px.w,1.0);
        vec4 fh2=invVP*vec4((s+vec2(px.x,0.0))*2.0-1.0,.99999*px.w+1.0-px.w,1.0);
        vec3 neighbour=normalize(fh2.xyz/fh2.w-nh2.xyz/nh2.w);
        float pix=length(cross(direction,neighbour));
        vec3 atmo=skyAtmosphere(o,direction,sd,air,globe,aero,albedo,budget.x)*sunColor.rgb;
        // Only smooth daytime light enters the angular field. The moon,
        // stars and their angular footprint remain native, including in daylight.
        vec3 celestial=(cloudPass&&dayField)?vec3(0):skyNight(direction,max(o.y,1.0),atmo,air,globe,aero,sd,sunColor.rgb,celX,celY,celZ,moon,moonLight,night,night2,pix,lunar);
        if(reuseDay){vec4 sky=CLOUD_LAYER(uv);RETURN(vec4(sky.rgb+sky.a*celestial,center.a));}
        background=atmo+celestial;
    }
    // Separate near-air interval gives shafts enough samples below a distant cloud deck.
    vec3 rays=vec3(0);float airTransmit=1.0;
    if((!cloudPass||dayField)&&options.x>0.5&&weather.w>0.0){
        float rayReach=min(reach,options.y),ds=rayReach/budget.w;
        float rayCloudTransmit=1.0;
        float phase=skyPhase(dot(direction,sd),.65);
        for(int i=0;i<32;++i){if(float(i)>=budget.w)break;
            vec3 p=o+direction*((float(i)+.5)*ds);
            float visibility=1.0;
            if(options.z>0.5){
                vec3 wp=(p+vec3(0,world.y,0))/world.x;
                vec4 lp=lightVP*vec4(wp,1);vec3 q=lp.xyz/lp.w;
                vec2 suv=UV(q.xy*.5+.5);float sz=q.z/px.w+(px.w-1.0)/px.w;
                if(min(suv.x,suv.y)>0.0&&max(suv.x,suv.y)<1.0&&sz>0.0&&sz<1.0)visibility*=SHADOW(suv,sz);
            }
            if(visibility>0.0){
                bool sampled=false;
                if(shaftGrid.w>0.0&&p.y<=layer.x&&layer.x+layer.y-p.y<50000.0*sd.y){
                    vec2 entry=p.xz+sd.xz*((layer.x-p.y)/sd.y)+weather.xy;
                    vec2 coord=.5+(entry-shaftGrid.xy)/shaftGrid.z;
                    // Inside these centres the bilinear footprint is complete.
                    const float edge=0.5/512.0;
                    if(min(coord.x,coord.y)>=edge&&max(coord.x,coord.y)<=1.0-edge){
                        visibility*=SHAFT_LIGHT(UV(coord));sampled=true;
                    }
                }
                if(!sampled)visibility*=skyCloudSun(p,sd,layer,weather,budget.z);
            }
            float cloudTr=exp(-skyDensity(p,layer,weather)*weather.z*ds);
            rayCloudTransmit*=sqrt(cloudTr);
            float tr=exp(-weather.w*ds);
            rays+=rayCloudTransmit*airTransmit*(1.0-tr)*visibility*phase*air.z*solar*aero.rgb;
            rayCloudTransmit*=sqrt(cloudTr);
            airTransmit*=tr;
        }
    }
    vec3 cloud=vec3(0);float transmit=1.0;
    vec3 cloudAmbient=ambientSky
        +night2.x*night2.w*vec3(.0012,.0018,.003)+lunar*vec3(.012,.016,.024);
    float moonPhaseCloud=.85*skyPhase(dot(direction,moon.xyz),sun.w)+.15*skyPhase(dot(direction,moon.xyz),-.2);
    bool moonClouds=dot(lunar,lunar)>1e-8&&moon.y>0.0;
    // Compose only the cloud slab from this frame's angular samples. The
    // scene, shafts, atmosphere and solar disk are evaluated on native rays.
    // Keep direct integration at the disk and on rays clipped by scene depth.
    if(options.w==1.0&&skyPixel&&crossesCloud&&dot(direction,sd)<.99985){
        vec4 slab=CLOUD_LAYER(uv);cloud=slab.rgb;transmit=slab.a;
    }else if(crossesCloud){
        float ds=(interval.y-interval.x)/budget.y;
        for(int i=0;i<96;++i){if(float(i)>=budget.y||transmit<.005)break;
            vec3 p=o+direction*(interval.x+(float(i)+sampleOffset)*ds);
            float density=skyDensity(p,layer,weather);
            if(density<=.001)continue;
            float tr=exp(-density*weather.z*ds);
            float sunlight=skyCloudSun(p,sd,layer,weather,budget.z);
            float phase=.85*skyPhase(dot(direction,sd),sun.w)+.15*skyPhase(dot(direction,sd),-.2);
            vec3 illumination=solar*air.z*sunlight*phase+cloudAmbient;
            if(moonClouds)illumination+=lunar*moonPhaseCloud*skyCloudSun(p,moon.xyz,layer,weather,budget.z);
            cloud+=transmit*(1.0-tr)*illumination;
            transmit*=tr;
        }
    }
    if(cloudPass&&!dayField){RETURN(vec4(cloud,transmit));}
    // Rays below clouds remain visible; cloud opacity suppresses background radiance.
    vec3 result=(background*transmit+cloud)*airTransmit+rays;
    RETURN(vec4(max(result,vec3(0)),cloudPass?transmit*airTransmit:center.a));
)");
}
