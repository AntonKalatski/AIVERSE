#pragma once
#include <string>
#include <string_view>

namespace aiverse::render::macro {
// Three neighbouring sites of an equilateral lattice choose independent texture
// phases. Every PBR channel uses the same sites. Squared barycentric weights
// are continuous across triangle edges and preserve compact gravel features.
inline bool injectSedimentSampling(std::string& glsl,std::string& msl,bool buildMsl){
    const auto inject=[](std::string& src,bool metal){
        const auto before=[&](std::string_view anchor,const std::string& code){
            const auto at=src.find(anchor);if(at==std::string::npos)return false;
            src.insert(at,code);return true;
        };
        std::string helpers=metal?
            "#define SP2 float2\n#define SP3 float3\n#define SP4 float4\n#define SPI int2\n#define SPT texture2d<float> t,sampler smp\n#define SP_READ(p,x,y) t.sample(smp,p,gradient2d(x,y))\n":
            "#define SP2 vec2\n#define SP3 vec3\n#define SP4 vec4\n#define SPI ivec2\n#define SPT sampler2D t\n#define SP_READ(p,x,y) textureGrad(t,p,x,y)\n";
        helpers+=R"SHADER(
struct SedimentChart { SP4 site[3]; SP3 weight; float amount; };
SP2 sedimentRotate(SP2 v,SP2 cs){return SP2(cs.x*v.x-cs.y*v.y,cs.y*v.x+cs.x*v.y);}
SedimentChart sedimentChart(SP2 uv,SP2 du,SP2 dv,uint seed){
    SedimentChart chart;
    float footprint=max(length(du),length(dv));
    // Fade back to the authored PBR coordinates before the relief becomes
    // resolvable and after an entire texture period falls under the pixel.
    chart.amount=smoothstep(.0015,.008,footprint)*(1.0-smoothstep(.45,1.0,footprint));
    if(chart.amount<=0.0||max(abs(uv.x),abs(uv.y))>262144.0){chart.amount=0.0;return chart;}
    SP2 grid=SP2(uv.x-.577350269*uv.y,1.154700538*uv.y)*2.1;
    SPI cell=SPI(floor(grid));SP2 f=fract(grid);
    bool upper=f.x+f.y>1.0;
    SPI corner=upper?cell+SPI(1,1):cell;
    int stepSign=upper?-1:1;
    if(upper)f=1.0-f;
    SP3 w=SP3(1.0-f.x-f.y,f.x,f.y);w*=w;
    chart.weight=w/dot(w,SP3(1.0));
    for(int i=0;i<3;++i){
        SPI latticeSite=corner+(i==1?SPI(stepSign,0):(i==2?SPI(0,stepSign):SPI(0)));
        uint h=macroMix32(seed^(uint(latticeSite.x)*0x9e3779b9u)^(uint(latticeSite.y)*0x85ebca6bu));
        // Quarter turns allow exact inverse orientation of tangent normals.
        uint rot=h>>30u;
        SP2 cs=rot==0u?SP2(1,0):rot==1u?SP2(0,1):rot==2u?SP2(-1,0):SP2(0,-1);
        SP2 phase=SP2(float(h&32767u),float((h>>15u)&32767u))/32768.0;
        chart.site[i]=SP4(sedimentRotate(uv,cs)+phase,cs);
    }
    return chart;
}
SP4 sedimentRead(SPT,SedimentChart chart,SP2 dx,SP2 dy,bool normal){
    SP4 value=SP4(0.0);
    for(int i=0;i<3;++i){
        SP4 site=chart.site[i];SP2 cs=site.zw;
        SP4 sampleValue=SP_READ(site.xy,sedimentRotate(dx,cs),sedimentRotate(dy,cs));
        if(normal)sampleValue.xy=.5+.5*sedimentRotate(2.0*sampleValue.xy-1.0,SP2(cs.x,-cs.y));
        value+=chart.weight[i]*sampleValue;
    }
    return value;
}
#undef SP_READ
#undef SPT
#undef SPI
#undef SP4
#undef SP3
#undef SP2
)SHADER";
        const auto shaderBody=metal?src.rfind("\nfragment "):src.find("void main() {");
        if(shaderBody==std::string::npos)return false;
        src.insert(shaderBody, "\n"+helpers+"\n");
        const auto read=[&](int slot,const char* dx,const char* dy,bool normal=false){
            const auto n=std::to_string(slot);
            return "sedimentRead(tex"+n+(metal?",s"+n:"")+",sediment,"+dx+","+dy+","+(normal?"true":"false")+")";
        };
        // These anchors are after the native M1/M2/M3 permutation is built.
        // The unwrapped chart derivatives do not include discontinuities between grains.
        const auto declare="    SedimentChart sediment=sedimentChart(macroCoatingUv,macroFacetUvDx,macroFacetUvDy,"+
            std::string(metal?"macroAppearance.keys.x":"macro_keys.x")+");\n";
        const auto tb=src.find(metal?"float4 tb = ":"vec4 tb = ");
        if(tb==std::string::npos)return false;
        const auto end=src.find(';',tb);if(end==std::string::npos)return false;
        src.insert(end+1,"\n"+declare+"    if(sediment.amount>0.0)tb=mix(tb,"+read(1,"macroFacetUvDx","macroFacetUvDy")+",sediment.amount);\n");
        if(!before(metal?"if(fmod(m.misc.w,64.0f)>=32.0f)tn.z=":"if(mod(m_misc.w,64.0)>=32.0)tn.z=",
                   "if(sediment.amount>0.0)tn=mix(tn,2.0*"+read(3,"dx*normalFilter","dy*normalFilter",true)+".xyz-1.0,sediment.amount);\n        "))return false;
        if(!before("    rough *= mr.g;","    if(sediment.amount>0.0)mr=mix(mr,"+read(2,"macroFacetUvDx","macroFacetUvDy")+",sediment.amount);\n"))return false;
        return before("    // SG_SURFACE", "#if AIVERSE_Q >= 2\n    if(sediment.amount>0.0)ao=mix(ao,mix(1.0,"+read(4,"macroFacetUvDx","macroFacetUvDy")+".r,"+(metal?"m.pbr.w":"m_pbr.w")+"),sediment.amount);\n#endif\n");
    };
    auto g=glsl;std::string m;
    if(buildMsl)m=msl;
    if(!inject(g,false)||(buildMsl&&!inject(m,true)))return false;
    glsl.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool injectSedimentSampling(std::string& glsl,std::string& msl){
    return injectSedimentSampling(glsl,msl,true);
}
inline bool injectSedimentGlsl(std::string& glsl){
    std::string unused;return injectSedimentSampling(glsl,unused,false);
}
}
