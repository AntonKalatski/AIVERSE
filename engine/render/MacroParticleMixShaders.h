// The two opaque PBR evaluations share this source and the undisplaced surface UV.
// An unresolved footprint integrates both fully shaded endpoints in the HDR target.
#pragma once
#include "MacroCompositeShaders.h"
#include <string>
namespace aiverse::render::macro {
inline constexpr char particleMixKernel[]=R"(
uint mixSiteHash(MIX_I2 c, uint seed) {
    uint h=(uint(c.x)*0x9e3779b9u)^(uint(c.y)*0x85ebca6bu)^seed;
    h^=h>>16u; h*=0x7feb352du; h^=h>>15u; h*=0x846ca68bu; return h^(h>>16u);
}
float mixSiteRank(uint h,float fraction,float weightFootprint) {
    float rank=(float(h>>12u)+0.5)/1048576.0;
    if(weightFootprint<=0.000001)return float(rank<fraction);
    return smoothstep(rank-weightFootprint,rank+weightFootprint,fraction);
}
float particleAnchor(MIX_F2 du,MIX_F2 dv,MIX_F2 metric,float diameter) {
    // At a few pixels per grain the facet contour is below a stable sampling width.
    float pixels=diameter/max(max(length(du*metric),length(dv*metric)),1e-12);
    return smoothstep(4.0,8.0,pixels);
}
float particleCoverage(MIX_F2 uv, MIX_F4 params, float vertexAlpha, float grainAnchor, MIX_I2 grainCell, MIX_F2 cellsPerGrain) {
    float fraction=params.z<0.0?(-params.z-1.0)*vertexAlpha:params.z;
    float weightFootprint=0.5*(abs(MIX_DX(fraction))+abs(MIX_DY(fraction)));
    MIX_F2 p=uv*params.xy;
    float footprint=max(length(MIX_DX(p)),length(MIX_DY(p)));
    if(fraction<=0.0||fraction>=1.0||footprint>=1.25)return clamp(fraction,0.0,1.0);
    uint seed=MIX_BITS(params.w);
    // Anchor the clump lookup at the centre of the actual positive-ray winner.
    // Neighbouring pixels on one sloped facet can have very different base UVs.
    if(grainAnchor>0.0)p=mix(p,(MIX_F2(grainCell)+0.5)*cellsPerGrain,grainAnchor);
    MIX_I2 origin=MIX_I2(floor(p));
    MIX_F2 local=fract(p);
    float d1=9.0,d2=9.0,r1=0.0,r2=0.0;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
        MIX_I2 offset=MIX_I2(x,y);
        uint h=mixSiteHash(origin+offset,seed);
        MIX_F2 jitter=MIX_F2(float(h&1023u),float((h>>10u)&1023u))/1023.0;
        MIX_F2 delta=MIX_F2(offset)+0.25+0.5*jitter-local;
        float d=dot(delta,delta);
        float rank=mixSiteRank(mixSiteHash(origin+offset,seed^0xad90777du),fraction,weightFootprint);
        if(d<d1){d2=d1;r2=r1;d1=d;r1=rank;}
        else if(d<d2){d2=d;r2=rank;}
    }
    float edge=smoothstep(0.0,max(footprint,0.00001),sqrt(d2)-sqrt(d1));
    float resolved=mix(0.5*(r1+r2),r1,max(grainAnchor,edge));
    return mix(resolved,fraction,smoothstep(0.35,1.25,footprint));
}
)";
// Reuse native grain intersection, including the composite height substrate. A second
// namespace is needed only if the two native shader permutations have incompatible ABIs.
inline std::string particleOwnerKernel(bool metal,bool composite){
#if defined(__EMSCRIPTEN__)
    if(metal)return {}; // No Metal source on Web.
#endif
    std::string common=metal?kAppearanceMsl:kAppearanceGlsl;
    common=common.substr(common.find("bool macroFinite2"),common.find("float macroNoise")-common.find("bool macroFinite2"));
    const auto& analytic=metal?kAnalyticMsl:kAnalyticGlsl;
    std::string kernel=common+analytic.substr(0,analytic.find("// Rotate the existing normal-map result"));
    if(composite)kernel+=std::string(metal?kHeightReliefMsl:kHeightReliefGlsl)+(metal?kCompositeMsl:kCompositeGlsl);
    const auto rename=[&](std::string_view from,std::string_view to){
        size_t pos=0;
        while((pos=kernel.find(from,pos))!=std::string::npos){
            kernel.replace(pos,from.size(),to);pos+=to.size();
        }
    };
    if(composite&&!metal)rename("uniform highp sampler2D tex13;","");
    rename("Macro","ParticleOwner");rename("macro","particleOwner");
    rename("AIVERSE_MACRO_COMPOSITE","AIVERSE_PARTICLE_OWNER_COMPOSITE");
    if(composite)kernel="#define AIVERSE_PARTICLE_OWNER_COMPOSITE 1\n"+kernel;
    return kernel;
}
inline bool injectParticleMix(std::string& vertex,std::string& fragmentGlsl,std::string& metalSource,
                              unsigned side,unsigned nativeMode,unsigned ownerMode,
                              unsigned nativeLayout,unsigned ownerLayout,bool buildMsl){
#if defined(__EMSCRIPTEN__)
    if(buildMsl)return false;
#endif
    std::string vs=vertex,fs=fragmentGlsl,msl;
    if(buildMsl)msl=metalSource;
    const auto replace=[](std::string& s,const char* old,const std::string& value){
        const auto i=s.find(old);if(i==std::string::npos)return false;
        s.replace(i,std::char_traits<char>::length(old),value);return true;
    };
    const std::string gl="#define MIX_I2 ivec2\n#define MIX_F2 vec2\n#define MIX_F4 vec4\n#define MIX_DX dFdx\n#define MIX_DY dFdy\n#define MIX_BITS floatBitsToUint\n";
    if(buildMsl){
        const std::string metal="#define MIX_I2 int2\n#define MIX_F2 float2\n#define MIX_F4 float4\n#define MIX_DX dfdx\n#define MIX_DY dfdy\n#define MIX_BITS as_type<uint>\n";
        const auto fragment=msl.rfind("\nfragment ");if(fragment==std::string::npos)return false;
        msl.insert(fragment,"\n"+metal+particleMixKernel);
    }
    if(!replace(vs,"out vec4 v_col;","out vec4 v_col; out vec2 particleUv;")||
       !replace(vs,"v_col = a_col;","v_col = a_col; particleUv=a_uv;")||
       !replace(fs,"in vec4 v_col;","in vec4 v_col; in vec2 particleUv;")||
       !replace(fs,"void main() {",gl+particleMixKernel+"\nvoid main() {")||
       (buildMsl && !replace(msl,"float3 wpos; float3 opos; float3 nrm; float2 uv;","float3 wpos; float3 opos; float3 nrm; float2 uv; float2 particleUv;"))||
       (buildMsl && !replace(msl,"o.col = in.col;","o.col = in.col; o.particleUv=in.uv;")))return false;
    for(const bool isMetal:{false,true}){
        if(isMetal&&!buildMsl)continue;
        auto& source=isMetal?msl:fs;
        const std::string params=isMetal?"m.eyeOptics":"m_eyeOptics";
        const std::string uv=isMetal?"in.particleUv":"particleUv";
        const std::string alphaIn=isMetal?"in.col.a":"v_col.a";
        const char* depth=isMetal?"macroDepth = macroHit.depth;":"gl_FragDepth = macroHit.depth;";
        const auto shapeKeys=[&](const std::string& keys,unsigned layout){
            if(layout<2)return keys;
            return std::string(isMetal?"uint4(":"uvec4(")+keys+".xyz,"+std::to_string(layout)+"u)";
        };
        if(nativeLayout>=2){
            const std::string stem=isMetal?"macroAppearance.":"macro_";
            const std::string args=stem+"metric,"+stem+"keys,";
            if(!replace(source,args.c_str(),stem+"metric,"+shapeKeys(stem+"keys",nativeLayout)+","))return false;
        }
        std::string anchor="// Actor aperture:", setup;
        const std::string generic="0.0,MIX_I2(0),MIX_F2(1.0)";
        const std::string genericWeight="particleCoverage("+uv+","+params+","+alphaIn+","+generic+")";
        const std::string fraction=params+".z<0.0?(-"+params+".z-1.0)*"+alphaIn+":"+params+".z";
        const std::string discard=isMetal?"discard_fragment();":"discard;";
        std::string hit=generic;
        if(ownerMode){
            std::string pitch,metric;
            if(side==1){
                anchor=depth;
                pitch=isMetal?"macroAppearance.grain.x":"macro_grain.x";
                metric=isMetal?"macroAppearance.metric.xy":"macro_metric.xy";
                const std::string chart=isMetal?"in.uv":"v_uv";
                const std::string diameter=isMetal?"macroAppearance.grain.z":"macro_grain.z";
                const std::string early="float ownerFraction="+fraction+";\nif(ownerFraction>=1.0) "+discard+
                    "\nfloat ownerAnchor=particleAnchor(MIX_DX("+chart+"),MIX_DY("+chart+"),"+metric+","+diameter+");\n"+
                    "float particleWeight=0.0;\nif(ownerAnchor<=0.0){particleWeight="+genericWeight+
                    ";if(particleWeight>=1.0) "+discard+"}\n// Actor aperture:";
                if(!replace(source,"// Actor aperture:",early))return false;
                hit="macroHit.grainHit?ownerAnchor:0.0,macroHit.grainCell";
            }else{
                const bool reuse=ownerMode==4?nativeMode==4:(nativeMode==2||nativeMode==3);
                const std::string kernel=reuse?"":particleOwnerKernel(isMetal,ownerMode==4);
                const std::string args=isMetal?"owner.":"pm_";
                const std::string f2=isMetal?"float2":"vec2";
                const std::string function=(reuse?"macro":"particleOwner")+std::string(ownerMode==4?"TraceComposite":"TraceGrains");
                if(isMetal){
                    const auto pos=source.rfind("\nfragment ");
                    source.insert(pos,"\n"+kernel+"\nstruct ParticleOwnerU {float4 metric,detail;uint4 keys;float4 grain,shape,view,pigment,scaleOffset,rotation;};\n");
                    if(!replace(source,"constant LightU& lu [[buffer(6)]],",
                        std::string("constant ParticleOwnerU& owner [[buffer(5)]], texture2d<float> particleNormal [[texture(7)]], sampler particleSampler [[sampler(7)]], ")+(ownerMode==4?"texture2d<float> particleHeight [[texture(15)]], ":"")+"constant LightU& lu [[buffer(6)]],"))return false;
                }else{
                    const std::string block="layout(std140) uniform U4 {vec4 pm_metric,pm_detail;uvec4 pm_keys;vec4 pm_grain,pm_shape,pm_view,pm_pigment,pm_scaleOffset,pm_rotation;};\n";
                    if(!replace(source,"void main() {",kernel+block+"uniform highp sampler2D tex7;\n"+(ownerMode==4?"uniform highp sampler2D tex15;\n":"")+"void main() {"))return false;
                }
                const std::string pos=isMetal?"in.wpos":"v_wpos",norm=isMetal?"in.nrm":"v_nrm";
                setup=f2+" ownerScaled="+uv+"*"+args+"scaleOffset.xy;\n"+
                    f2+" ownerUv="+f2+"(dot(ownerScaled,"+args+"rotation.xy),dot(ownerScaled,"+f2+"(-"+args+"rotation.y,"+args+"rotation.x)))+"+args+"scaleOffset.zw;\n"+
                    "bool ownerGrain=false; MIX_I2 ownerCell=MIX_I2(0);\n"+
                    "MIX_F2 ownerDu=MIX_DX(ownerUv),ownerDv=MIX_DY(ownerUv);\n"+
                    "float ownerAnchor=particleAnchor(ownerDu,ownerDv,"+args+"metric.xy,"+args+"grain.z);\nfloat ownerFraction="+fraction+";\n"+
                    "if(ownerAnchor>0.0&&ownerFraction>0.0&&ownerFraction<1.0&&max(length(MIX_DX("+uv+")*"+params+".xy),length(MIX_DY("+uv+")*"+params+".xy))<1.25){\n"+
                    (reuse?"MacroRayHit":"ParticleOwnerRayHit")+" ownerHit="+function+"("+pos+",normalize("+norm+"),ownerUv,MIX_DX("+pos+"),MIX_DY("+pos+"),ownerDu,ownerDv,"+
                    (isMetal?"f.camPos.xyz,frontFacing,in.pos.z,f.viewProj,":"u_camPos.xyz,gl_FrontFacing,gl_FragCoord.z,u_viewProj,")+
                    args+"metric,"+shapeKeys(args+"keys",ownerLayout)+","+args+"grain,"+args+"shape,"+args+"view,"+
                    (isMetal?"f.sunDir.xyz":"u_sunDir.xyz")+",0.0,"+(isMetal?"particleNormal,particleSampler,owner.rotation.zw":"tex7,pm_rotation.zw")+(ownerMode==4?","+args+"pigment.w"+(isMetal?",particleHeight":",tex15"):"")+");\n"+
                    "ownerGrain=ownerHit.grainHit; ownerCell=ownerHit.grainCell;}\n";
                pitch=args+"grain.x";metric=args+"metric.xy";hit="ownerGrain?ownerAnchor:0.0,ownerCell";
            }
            hit+=","+params+".xy*"+pitch+"/"+metric;
        }
        const std::string weight="particleCoverage("+uv+","+params+","+alphaIn+","+hit+")";
        const std::string assign=side==1&&ownerMode?"if(ownerAnchor>0.0)particleWeight=":"float particleWeight=";
        if(!replace(source,anchor.c_str(),setup+assign+weight+";\n"
            "#if MACRO_PARTICLE_SIDE == 1\n    if(particleWeight>=1.0) "+discard+"\n"
            "#else\n    if(particleWeight<=0.0) "+discard+"\n#endif\n    "+anchor))return false;
        if(source.find(depth)!=std::string::npos)
            replace(source,depth,std::string(depth)+"\n    if(particleWeight>0.0 && particleWeight<1.0) "+
                (isMetal?"macroDepth=in.pos.z;":"gl_FragDepth=gl_FragCoord.z;"));
        const char* alpha=isMetal?"base.a * in.tint.a":"base.a * v_tint.a";
        if(!replace(source,alpha,"(MACRO_PARTICLE_SIDE==2 ? particleWeight : 1.0)"))return false;
    }
    vertex.swap(vs);fragmentGlsl.swap(fs);if(buildMsl)metalSource.swap(msl);
    return true;
}
inline bool injectParticleMix(std::string& vs,std::string& fs,std::string& msl,
                              unsigned side=0,unsigned nativeMode=0,unsigned ownerMode=0,
                              unsigned nativeLayout=0,unsigned ownerLayout=0){
    return injectParticleMix(vs,fs,msl,side,nativeMode,ownerMode,nativeLayout,ownerLayout,true);
}
inline bool injectParticleMixGlsl(std::string& vs,std::string& fs,
                              unsigned side=0,unsigned nativeMode=0,unsigned ownerMode=0,
                              unsigned nativeLayout=0,unsigned ownerLayout=0){
    std::string unused;return injectParticleMix(vs,fs,unused,side,nativeMode,ownerMode,nativeLayout,ownerLayout,false);
}
} // namespace aiverse::render::macro
