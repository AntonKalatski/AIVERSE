// Shared shader selection for the resolved-depth feedback and virtual
// shadow receiver. The host supplies identical clip windows/texel sizes.
// Macros are supplied by the GLSL/MSL source builders and kept local.
#pragma once
namespace aiverse::render::sun_vsm_selection_shader {
inline constexpr char source[]=R"(
VSM_FN vec4 vsmWorld(VSM_MAT inv, vec2 uv,float depth,float zeroToOne) {
    return inv*vec4(uv*2.0-1.0,zeroToOne>.5?depth:2.0*depth-1.0,1.0);
}
VSM_FN bool vsmWorldValid(vec4 p){return VSM_FINITE(p)&&p.w>1.e-8;}
VSM_FN vec3 vsmLight(vec3 w,vec3 r,vec3 u,vec3 s){return vec3(dot(r,w),dot(u,w),dot(s,w));}
VSM_FN float vsmQualityLimit(float d){
    if(d<=50.0)return .02;
    if(d<=400.0)return .02+(d-50.0)*(.04/350.0);
    return .06*(d/400.0);
}
VSM_FN int vsmChooseLevel(vec2 q,float distanceToEye,float footprint,VSM_WINDOWS){
    if(!VSM_FINITE(vec4(q,distanceToEye,footprint))||distanceToEye<0.0||footprint<0.0)return -1;
    float wanted=min(footprint,vsmQualityLimit(distanceToEye));
    int firstLevel=-1,bestLevel=-1;
    for(int l=0;l<8;++l){
        vec4 win=windows[l];
        vec2 cell=floor(q/win.z);
        vec2 local=cell-win.xy;
        if(VSM_OUTSIDE(local))continue;
        if(firstLevel<0)firstLevel=l;
        if(win.w<=wanted)bestLevel=l;
    }
    return bestLevel<0?firstLevel:bestLevel;
}
)";
}
