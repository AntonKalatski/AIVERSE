// Shared terrain nonmonotone interval-search state machine. See the CPU
// oracle MacroBoundedReliefSearch.h for the mathematical contract.
// All callers use their own certified field sampler, not another height
// decoder or material blend. No partial candidate on exhaustion.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::render::macro {
#define AIVERSE_GLSL_MACRO_BOUNDED_RELIEF_SEARCH R"GLSL(
// x=complete ray limit, y=residual Lipschitz bound, z=absolute
// evaluation error allowance, w=maximum accepted root-envelope width.
bool macroPrepareBoundedRelief(float bound,float slope,float rise,float travelRate,
        float maxRay,float error,out vec4 p) {
    if(!(!isnan(bound)&&!isinf(bound))||!(!isnan(slope)&&!isinf(slope))||!(!isnan(rise)&&!isinf(rise))||
       !(!isnan(travelRate)&&!isinf(travelRate))||!(!isnan(maxRay)&&!isinf(maxRay))||!(!isnan(error)&&!isinf(error))||
       !(bound>0.0&&rise>0.0&&maxRay>0.0)||
       slope<0.0||travelRate<0.0||error<0.0)return false;
    float limit=(bound+4.0*error)*1.0001/rise;
    float L=(slope*travelRate+rise)*1.0001;
    float tolerance=max(limit*0.0001,8.0*error/rise);
    if(!(limit>0.0&&limit<maxRay*0.99999&&L>0.0&&
         tolerance>0.0&&tolerance<=limit*0.01)||
       !(!isnan(limit)&&!isinf(limit))||!(!isnan(L)&&!isinf(L))||!(!isnan(tolerance)&&!isinf(tolerance)))return false;
    p=vec4(limit,L,error,tolerance);return true;
}
struct MacroBoundedReliefSearch {
    vec4 p,current,pending[24]; // interval=(a,b,F(a),F(b))
    float possibleUpper;
    int count;
};
bool macroBeginBoundedRelief(vec4 p,float f0,float fhi,out MacroBoundedReliefSearch s) {
    if(!(!isnan(f0)&&!isinf(f0))||!(!isnan(fhi)&&!isinf(fhi))||fhi>=-p.z)return false;
    s.p=p;s.current=vec4(0.0,p.x,f0,fhi);
    s.possibleUpper=-1.0;s.count=0;return true;
}
// One visited interval. 0=request midpoint evaluation; 1=continue;
// 2=hit envelope; 3=certified miss; 4=incomplete. The caller owns the
// existing field sampler and charges at most 128 visited intervals.
int macroStepBoundedRelief(inout MacroBoundedReliefSearch s,
        out float mid,out float witness) {
    mid=0.0;witness=0.0;
    vec4 i=s.current;
    if(s.possibleUpper>=0.0&&s.possibleUpper-i.y>s.p.w)return 4;
    float upper=max(max(i.z,i.w),0.5*(i.z+i.w+s.p.y*(i.y-i.x)))+s.p.z;
    if(!(!isnan(upper)&&!isinf(upper)))return 4;
    if(upper>=0.0){
        mid=i.x+(i.y-i.x)*0.5;
        if(i.y-i.x<=s.p.w*0.25||mid<=i.x||mid>=i.y){
            if(s.possibleUpper<0.0)s.possibleUpper=i.y;
            witness=i.w>s.p.z?i.y:i.z>s.p.z?i.x:-1.0;
            if(witness>0.0&&s.possibleUpper>witness&&s.possibleUpper-witness<=s.p.w)return 2;
        }else{
            if(s.count>=24)return 4;
            return 0;
        }
    }
    if(s.count==0)return s.possibleUpper<0.0?3:4;
    s.current=s.pending[--s.count];return 1;
}
bool macroSplitBoundedRelief(inout MacroBoundedReliefSearch s,float mid,float f) {
    if(!(!isnan(f)&&!isinf(f))||s.count>=24)return false;
    vec4 i=s.current;
    s.pending[s.count++]=vec4(i.x,mid,i.z,f);
    s.current=vec4(mid,i.y,f,i.w);return true;
}
)GLSL"
inline constexpr const char* kBoundedReliefSearchGlsl=AIVERSE_GLSL_MACRO_BOUNDED_RELIEF_SEARCH;
#define AIVERSE_MSL_MACRO_BOUNDED_RELIEF_SEARCH AIVERSE_MSL_SOURCE( \
    "\n" \
    "// x=complete ray limit, y=residual Lipschitz bound, z=absolute\n" \
    "// evaluation error allowance, w=maximum accepted root-envelope width.\n" \
    "static bool macroPrepareBoundedRelief(float bound,float slope,float rise,float travelRate,\n" \
    "        float maxRay,float error,thread float4& p) {\n" \
    "    if(!isfinite(bound)||!isfinite(slope)||!isfinite(rise)||\n" \
    "       !isfinite(travelRate)||!isfinite(maxRay)||!isfinite(error)||\n" \
    "       !(bound>0.0f&&rise>0.0f&&maxRay>0.0f)||\n" \
    "       slope<0.0f||travelRate<0.0f||error<0.0f)return false;\n" \
    "    float limit=(bound+4.0f*error)*1.0001f/rise;\n" \
    "    float L=(slope*travelRate+rise)*1.0001f;\n" \
    "    float tolerance=max(limit*0.0001f,8.0f*error/rise);\n" \
    "    if(!(limit>0.0f&&limit<maxRay*0.99999f&&L>0.0f&&\n" \
    "         tolerance>0.0f&&tolerance<=limit*0.01f)||\n" \
    "       !isfinite(limit)||!isfinite(L)||!isfinite(tolerance))return false;\n" \
    "    p=float4(limit,L,error,tolerance);return true;\n" \
    "}\n" \
    "struct MacroBoundedReliefSearch {\n" \
    "    float4 p,current,pending[24]; // interval=(a,b,F(a),F(b))\n" \
    "    float possibleUpper;\n" \
    "    int count;\n" \
    "};\n" \
    "static bool macroBeginBoundedRelief(float4 p,float f0,float fhi,thread MacroBoundedReliefSearch& s) {\n" \
    "    if(!isfinite(f0)||!isfinite(fhi)||fhi>=-p.z)return false;\n" \
    "    s.p=p;s.current=float4(0.0f,p.x,f0,fhi);\n" \
    "    s.possibleUpper=-1.0f;s.count=0;return true;\n" \
    "}\n" \
    "// One visited interval. 0=request midpoint evaluation; 1=continue;\n" \
    "// 2=hit envelope; 3=certified miss; 4=incomplete. The caller owns the\n" \
    "// existing field sampler and charges at most 128 visited intervals.\n" \
    "static int macroStepBoundedRelief(thread MacroBoundedReliefSearch& s,\n" \
    "        thread float& mid,thread float& witness) {\n" \
    "    mid=0.0f;witness=0.0f;\n" \
    "    float4 i=s.current;\n" \
    "    if(s.possibleUpper>=0.0f&&s.possibleUpper-i.y>s.p.w)return 4;\n" \
    "    float upper=max(max(i.z,i.w),0.5f*(i.z+i.w+s.p.y*(i.y-i.x)))+s.p.z;\n" \
    "    if(!isfinite(upper))return 4;\n" \
    "    if(upper>=0.0f){\n" \
    "        mid=i.x+(i.y-i.x)*0.5f;\n" \
    "        if(i.y-i.x<=s.p.w*0.25f||mid<=i.x||mid>=i.y){\n" \
    "            if(s.possibleUpper<0.0f)s.possibleUpper=i.y;\n" \
    "            witness=i.w>s.p.z?i.y:i.z>s.p.z?i.x:-1.0f;\n" \
    "            if(witness>0.0f&&s.possibleUpper>witness&&s.possibleUpper-witness<=s.p.w)return 2;\n" \
    "        }else{\n" \
    "            if(s.count>=24)return 4;\n" \
    "            return 0;\n" \
    "        }\n" \
    "    }\n" \
    "    if(s.count==0)return s.possibleUpper<0.0f?3:4;\n" \
    "    s.current=s.pending[--s.count];return 1;\n" \
    "}\n" \
    "static bool macroSplitBoundedRelief(thread MacroBoundedReliefSearch& s,float mid,float f) {\n" \
    "    if(!isfinite(f)||s.count>=24)return false;\n" \
    "    float4 i=s.current;\n" \
    "    s.pending[s.count++]=float4(i.x,mid,i.z,f);\n" \
    "    s.current=float4(mid,i.y,f,i.w);return true;\n" \
    "}\n")

inline constexpr const char* kBoundedReliefSearchMsl=AIVERSE_MSL_MACRO_BOUNDED_RELIEF_SEARCH;

} // namespace aiverse::render::macro
