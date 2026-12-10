#pragma once
// Source-specialization building blocks. The renderer must still own the
// native PSO, exact selected-command receipt, view admission and retirement.
#include "MacroSurfaceRayGpu.h"
#include "MacroReliefShaders.h"

namespace aiverse::render::macro {
inline constexpr size_t maxSurfaceRaySourceVariants=16;
inline constexpr size_t maxSurfaceRaySourceBytes=512u*1024u;

struct SurfaceRayShaderSource {
    const std::string key,msl,glsl;
    explicit SurfaceRayShaderSource(const SurfaceRayProgram& p)
        :key(p.specializationKey()),msl(surfaceRayShaderFunctions(p)),
         glsl(texture_graph::gpu::materializedGlsl(msl)){}
    size_t bytes()const noexcept{return key.size()+msl.size()+glsl.size();}
};

// Owner-thread source cache with a hard, fail-closed budget. No LRU eviction
// or recompilation storm inside a frame. A native PSO cache needs its own
// backend/phase/render-state key and GPU-fenced retirement.
class SurfaceRaySourceCache {
public:
    std::shared_ptr<const SurfaceRayShaderSource> acquire(const SurfaceRayProgram& p){
        const auto key=p.specializationKey();
        for(const auto& v:entries_)if(v->key==key)return v;
        if(entries_.size()>=maxSurfaceRaySourceVariants)return {};
        auto source=std::make_shared<const SurfaceRayShaderSource>(p);
        if(source->bytes()>maxSurfaceRaySourceBytes-bytes_)return {};
        entries_.push_back(source);bytes_+=source->bytes();return source;
    }
    void clear()noexcept{entries_.clear();bytes_=0;}
    size_t size()const noexcept{return entries_.size();}
    size_t bytes()const noexcept{return bytes_;}
private:
    std::vector<std::shared_ptr<const SurfaceRayShaderSource>> entries_;
    size_t bytes_=0;
};

// Extend the exact opaque baked-height PBR permutation. The graph path
// and baked path share the chart validation and depth convention. A
// partial presentation transition uses BOTH certified endpoints only
// in the overlap band; the full-detail and zero-weight paths do not
// evaluate the other ray. This is not a physical field intersection.
inline bool injectSurfaceRayModelShaders(std::string& fs,std::string& msl,
        const SurfaceRayShaderSource& source,bool buildMsl){
    constexpr std::string_view traceDefinition="SurfaceRayShaderResult srTrace(";
    if(fs.find(traceDefinition)!=std::string::npos||(buildMsl&&(msl.find(traceDefinition)!=std::string::npos||
       msl.find("#define AIVERSE_ICB_PBR")!=std::string::npos)))return false;
    std::string g=fs,m;
    if(buildMsl)m=msl;
    if(!injectHeightReliefShaders(g,m,buildMsl))return false;
    const auto initialize=[](std::string& s){
        const std::string from="result.grainHit=false;result.traceComplete=true;";
        const std::string to=from+"result.surfaceGraphHit=false;result.surfaceGraphWeight=0.0f;";
        size_t pos=0,count=0;
        while((pos=s.find(from,pos))!=std::string::npos){
            s.replace(pos,from.size(),to);pos+=to.size();++count;
        }
        return count==2;
    };
    if(!replaceAppearanceAnchor(g,"bool grainHit,traceComplete;","bool grainHit,traceComplete,surfaceGraphHit; float surfaceGraphWeight;")||
       (buildMsl && !replaceAppearanceAnchor(m,"bool grainHit,traceComplete;","bool grainHit,traceComplete,surfaceGraphHit; float surfaceGraphWeight;"))||
       !initialize(g)||(buildMsl&&!initialize(m))||
       !replaceAppearanceAnchor(g,"float macroHeightTexel(",source.glsl+"\nfloat macroHeightTexel(")||
       (buildMsl && !replaceAppearanceAnchor(m,"float macroHeightTexel(",source.msl+"\nfloat macroHeightTexel(")))return false;
    constexpr const char* anchor="    // The full-resolution linear red channel represents signed metres:";
    // Reuse the original chart-frame preamble, not a second hand-written
    // normal/UV/view metric. The baked implementation remains unchanged.
    const std::string direct=R"MSL(
    if(dir.z<.6f||metric.x!=srMetric().x||metric.y!=srMetric().y||relief.w!=srBound())return result;
    float hi=min(srBound()/dir.z,maxRay);
    float graphFp=max(max(length(mx),length(my)),max(abs(uv.x)*metric.x+abs(dir.x)*hi,
        abs(uv.y)*metric.y+abs(dir.y)*hi)*0.0000002384185791015625f);
    float weight=srPresentationWeight(graphFp,dir.z);
    // Exact baked endpoint: no graph field/ray evaluation.
    if(!(weight>0.0f))return result;
    SurfaceRayShaderResult graphRay=srTrace(float4(uv,graphFp,maxRay),float4(dir,0.0f));
    if(graphRay.hit.y==1.0f){result.surfaceGraphWeight=weight;return result;}
    if(graphRay.hit.y==2.0f){
        float3 offset=toward*graphRay.hit.x;
        float3 hitPosition=position+offset;
        float4 clip=viewProj*float4(hitPosition,1.0f);
        if(macroFinite3(clip.xyz)&&srFinite(clip.w)&&clip.w>0.0f){
            float depth=clip.z/clip.w;
            if(shape.z<0.5f)depth=depth*0.5f+0.5f;
            float3 n=normalize(U*graphRay.normal.x+V*graphRay.normal.y+N*graphRay.normal.z);
            if(depth>=0.0f&&depth<=baseDepth&&macroFinite3(n)){
                result.position=hitPosition;result.normal=n;
                result.uv=uv+float2(dot(offset,U),dot(offset,V))/metric.xy;
                result.depth=depth;result.hit=true;result.surfaceGraphHit=true;
                result.rayMetres=graphRay.hit.x;result.surfaceGraphWeight=weight;
                result.localFootprint=graphFp/max(0.05f,dot(graphRay.normal.xyz,dir));
                result.visibility=1.0f;return result;
            }
        }
    }
    // Invalid/indeterminate/near-contact: do not interpolate from an
    // uncertified endpoint. Let the original baked path own the pixel.
    return result;
}
)MSL";
    const std::string wrapper=R"MSL(
    MacroRayHit graph=macroTraceSurfaceGraph(position,normal,uv,dx,dy,ux,uy,eye,front,
        baseDepth,viewProj,metric,relief,shape,view,grainCell,denseAuthored,fineSeed,heightTex);
    float weight=graph.surfaceGraphWeight;
    // Exact full graph endpoint, including a certified miss on the
    // original surface. No second height traversal here.
    if(weight>=1.0f)return graph;
    MacroRayHit baked=macroTraceBakedHeight(position,normal,uv,dx,dy,ux,uy,eye,front,
        baseDepth,viewProj,metric,relief,shape,view,grainCell,denseAuthored,fineSeed,heightTex);
    if(!(weight>0.0f)||!baked.traceComplete||(!baked.hit&&!graph.hit))return baked;
    // Both endpoints are on the SAME original camera ray. Blend the
    // presentation position and matching UV, then project that position
    // for depth. Never interpolate unrelated screen samples or geometry.
    float3 pos=mix(baked.position,graph.position,weight);
    float4 clip=viewProj*float4(pos,1.0f);
    if(!macroFinite3(clip.xyz)||!srFinite(clip.w)||clip.w<=0.0f)return baked;
    float depth=clip.z/clip.w;
    if(shape.z<0.5f)depth=depth*0.5f+0.5f;
    if(!(depth>=0.0f&&depth<=baseDepth))return baked;
    MacroRayHit result=baked;
    result.rayMetres=clamp(baked.rayMetres+(graph.rayMetres-baked.rayMetres)*weight,
        min(baked.rayMetres,graph.rayMetres),max(baked.rayMetres,graph.rayMetres));
    result.position=pos;result.uv=mix(baked.uv,graph.uv,weight);
    result.depth=depth;result.hit=result.rayMetres>0.0f;
    result.normal=graph.normal;result.surfaceGraphHit=graph.surfaceGraphHit;
    result.surfaceGraphWeight=weight;
    float fp=max(length(ux*metric.xy),length(uy*metric.xy));
    result.localFootprint=mix(baked.hit?baked.localFootprint:fp,
        graph.hit?graph.localFootprint:fp,weight);
    result.visibility=mix(baked.visibility,graph.visibility,weight);
    return result;
}
)MSL";
    const auto install=[&](std::string& s,bool metal){
        constexpr const char* definition="MacroRayHit macroTraceHeight(";
        const auto begin=s.find(definition);
        if(begin==std::string::npos||s.find(definition,begin+1)!=std::string::npos)return false;
        const auto end=s.find(anchor,begin),brace=s.find('{',begin);
        if(end==std::string::npos||brace==std::string::npos||brace>=end)return false;
        const std::string signature=s.substr(begin,brace-begin+1);
        std::string graph=s.substr(begin,end-begin);
        if(!replaceAppearanceAnchor(graph,definition,"MacroRayHit macroTraceSurfaceGraph("))return false;
        // The helper deliberately retains the original texture parameter
        // ABI although only the baked function samples it.
        if(!replaceAppearanceAnchor(s,definition,"MacroRayHit macroTraceBakedHeight("))return false;
        graph+=metal?direct:texture_graph::gpu::materializedGlsl(direct);
        graph+=signature;
        graph+=metal?wrapper:texture_graph::gpu::materializedGlsl(wrapper);
        const std::string next=metal?"struct MacroAnalyticOut {":"void main() {";
        return replaceAppearanceAnchor(s,next,graph+"\n"+next);
    };
    constexpr const char* normalG="if(macro_grain.y>=1.0 && macroHit.hit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));";
    constexpr const char* normalM="if(macroAppearance.grain.y>=1.0f && macroHit.hit) n=normalize(mix(n,macroHit.normal,macroHit.visibility));";
    // Existing PBR normal-map sampling uses the blended ray UV and the
    // original chart gradients. At zero weight keep it exactly, at full
    // direct weight use the graph normal. Partial: normalized interpolation
    // with an explicit degenerate-vector guard, not double slope rotation.
    const std::string shade=R"MSL(if(macroHit.surfaceGraphHit){
        if(macroHit.surfaceGraphWeight>=1.0f)n=macroHit.normal;
        else {
            float3 mixedNormal=mix(n,macroHit.normal,macroHit.surfaceGraphWeight);
            if(macroFinite3(mixedNormal)&&dot(mixedNormal,mixedNormal)>1e-8f)n=normalize(mixedNormal);
        }
    })MSL";
    if(!install(g,false)||(buildMsl&&!install(m,true))||
       !replaceAppearanceAnchor(g,normalG,std::string(normalG)+"\n"+texture_graph::gpu::materializedGlsl(shade))||
       (buildMsl && !replaceAppearanceAnchor(m,normalM,std::string(normalM)+"\n"+shade)))return false;
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool injectSurfaceRayModelShaders(std::string& fs,std::string& msl,
        const SurfaceRayShaderSource& source){
    return injectSurfaceRayModelShaders(fs,msl,source,true);
}
inline bool injectSurfaceRayModelGlsl(std::string& fs,const SurfaceRayShaderSource& source){
    std::string unused;return injectSurfaceRayModelShaders(fs,unused,source,false);
}
} // namespace aiverse::render::macro
