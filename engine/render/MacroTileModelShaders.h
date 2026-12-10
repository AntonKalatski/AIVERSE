#pragma once
// Phase-specific metadata outputs on the existing model PBR sources.
// The original projection remains available to shading and ray tracing;
// only the vertex output clip xy is cropped. Native-centre metadata
// comes from the actual original analytic mode, base has no depth relief,
// and candidate publishes a hit only after a complete analytic trace.
#include "MacroAnalyticShaders.h"
#include <cstdint>
#include <string>

namespace aiverse::render::macro {

enum class TileModelPass : uint8_t { None, NativeCentre, Base, Candidate, NativeReceiver };

struct alignas(16) TileModelUniforms {
    float crop[4]{}; // scale xy, bias zw times clip.w
    float screen[4]{}; // original physical pixel origin xy, reciprocal sample rate, reserved
    float owner[4]{}; // exact uint32 low/high words, source eligible (0/1), graph-history tag opt-in
};
static_assert(sizeof(TileModelUniforms)==48&&alignof(TileModelUniforms)==16);

inline bool validTileModelPass(TileModelPass p) noexcept {
    return p==TileModelPass::NativeCentre||p==TileModelPass::Base||p==TileModelPass::Candidate||
        p==TileModelPass::NativeReceiver;
}

inline bool replaceTileModelAll(std::string& s,const std::string& from,const std::string& to){
    size_t pos=0;bool found=false;
    while((pos=s.find(from,pos))!=std::string::npos){
        s.replace(pos,from.size(),to);pos+=to.size();found=true;
    }
    return found;
}

// Main-view native MRT: leave the vertex shader and fragment colour
// expressions alone. Only add an owner output to the same depth-tested
// fragment. Native direct AND CPU-instanced draws carry the frame-local
// owner in the existing flat instance lod.z (the palette lane is reserved
// for mutually exclusive permutations). No new varying or instance ABI.
// Both attachments are RGBA16F; exact numeric integer packing matches
// MacroTemporalReceivers.h and PrismaMacroReceiverShaders.h.
inline bool injectNativeReceiverModelShaders(std::string& fs,std::string& msl,uint8_t mode,bool buildMsl){
    if(mode>4||fs.find("macroTileMetadata")!=std::string::npos||
       (buildMsl&&(msl.find("MacroTileU")!=std::string::npos||
       msl.find("macroNativeReceiverPack")!=std::string::npos)))return false;
    const bool analytic=mode>=2;
    std::string g=fs,m;
    if(buildMsl)m=msl;
    // Route is determined by the certified shader permutation itself, not
    // mutable per-draw state. Native MRT has no U7; Metal's CPU ICB PBR
    // argument table owns fragment buffer 8.
    const std::string routeG=analytic?"2.0":"1.0",routeM=analytic?"2.0f":"1.0f";
    if(buildMsl&&mode>=3&&m.find("#define AIVERSE_MACRO_MDI_HEIGHT 1")==std::string::npos)return false;
    if(buildMsl)m.insert(0,"#define AIVERSE_MACRO_NATIVE_RECEIVER_ICB 1\n");
    const std::string packG=R"(
vec4 macroNativeReceiverPack(float d,float owner,float route){
    if(!(d>=0.0&&d<1.0&&owner>=1.0&&owner<=32.0&&floor(owner)==owner&&
        (route==1.0||route==2.0)))return vec4(0.0);
    uint bits=floatBitsToUint(d==0.0?0.0:d);
    return vec4(float(bits&2047u),float((bits>>11u)&2047u),float(bits>>22u),owner*2.0+route-1.0);
}
)";
    const std::string packM=buildMsl?R"(
inline float4 macroNativeReceiverPack(float d,float owner,float route){
    if(!(d>=0.0f&&d<1.0f&&owner>=1.0f&&owner<=32.0f&&floor(owner)==owner&&
        (route==1.0f||route==2.0f)))return float4(0.0f);
    uint bits=as_type<uint>(d==0.0f?0.0f:d);
    return float4(float(bits&2047u),float((bits>>11u)&2047u),float(bits>>22u),owner*2.0f+route-1.0f);
}
)":"";
    const std::string gBase="macroTileMetadata = macroNativeReceiverPack(gl_FragCoord.z,v_lod.z,"+routeG+");";
    const std::string gHit="macroTileMetadata = macroNativeReceiverPack(macroHit.depth,v_lod.z,"+routeG+");";
    if(!replaceAppearanceAnchor(g,"out vec4 o_color;",
            "layout(location=0) out vec4 o_color;\nlayout(location=1) out vec4 macroTileMetadata;")||
       !replaceAppearanceAnchor(g,"void main() {",packG+"\nvoid main() {\n    "+gBase))return false;
    if(analytic&&!replaceAppearanceAnchor(g,"gl_FragDepth = macroHit.depth;",
            "gl_FragDepth = macroHit.depth;\n    "+gHit))return false;
    if(buildMsl&&!analytic&&!analyticMslDepthOutput(m))return false;
    if((buildMsl && !replaceAppearanceAnchor(m,"fragment MacroAnalyticOut fs_main(",
            packM+"\nfragment MacroAnalyticOut fs_main(")))return false;
    const std::string oldStruct="struct MacroAnalyticOut { float4 color [[color(0)]]; float depth [[depth(any)]]; };";
    const std::string newStruct=analytic?
        "struct MacroAnalyticOut { float4 color [[color(0)]]; float4 metadata [[color(1)]]; float depth [[depth(any)]]; };":
        "struct MacroAnalyticOut { float4 color [[color(0)]]; float4 metadata [[color(1)]]; };";
    // Ordinary opaque receivers keep their native fixed-function depth;
    // only analytical modes retain the programmable depth output.
    if((buildMsl && !replaceAppearanceAnchor(m,oldStruct,newStruct))||
       (buildMsl && !replaceTileModelAll(m,"macroOut.depth = macroDepth; return macroOut;",
           std::string("macroOut.metadata = macroNativeReceiverPack(macroDepth,in.lod.z,")+routeM+"); "+
           (analytic?"macroOut.depth = macroDepth; ":"")+"return macroOut;")))return false;
    fs.swap(g);if(buildMsl)msl.swap(m);return true;
}
inline bool injectNativeReceiverModelShaders(std::string& fs,std::string& msl,uint8_t mode){
    return injectNativeReceiverModelShaders(fs,msl,mode,true);
}

// Call AFTER existing MACRO appearance/analytic injection, but never
// combine with another MRT transform. Scratch phases reserve U7 (Metal
// buffer 8); NativeReceiver deliberately does not use it.
inline bool injectTileModelShaders(std::string& vs,std::string& fs,std::string& msl,
                                  TileModelPass phase,uint8_t macroMode,bool buildMsl) {
    if(phase==TileModelPass::NativeReceiver)
        return injectNativeReceiverModelShaders(fs,msl,macroMode,buildMsl);
    if(!validTileModelPass(phase)||macroMode>4||
       (phase==TileModelPass::Base&&macroMode>=2)||
       vs.find("macroTileCrop")!=std::string::npos||
       fs.find("macroTileMetadata")!=std::string::npos||
       (buildMsl&&msl.find("MacroTileU")!=std::string::npos))return false;
    const bool native=phase==TileModelPass::NativeCentre;
    const bool candidate=phase==TileModelPass::Candidate;
    const bool analytic=macroMode>=2;
    const bool graphG=fs.find("float surfaceGraphWeight;")!=std::string::npos;
    const bool graphM=buildMsl&&msl.find("float surfaceGraphWeight;")!=std::string::npos;
    if(buildMsl&&graphG!=graphM)return false;
    const bool graphNative=native&&macroMode==3&&graphG;
    std::string v=vs,g=fs,m;
    if(buildMsl)m=msl;
    const std::string block="layout(std140) uniform U7 { vec4 macroTileCrop; vec4 macroTileScreen; vec4 macroTileOwner; };\n";
    v.insert(0,block);g.insert(0,block);
    if(!replaceAppearanceAnchor(v,"gl_Position = u_viewProj * wp;",
         "gl_Position = u_viewProj * wp;\n    gl_Position.xy = gl_Position.xy * macroTileCrop.xy + gl_Position.w * macroTileCrop.zw;")||
       (buildMsl && !replaceAppearanceAnchor(m,"struct VOut {",
         "struct MacroTileU { float4 crop,screen,owner; };\nstruct VOut {"))||
       (buildMsl && !replaceAppearanceAnchor(m,"vertex VOut vs_main(VERTEX_ARGS)",
         "vertex VOut vs_main(VERTEX_ARGS, constant MacroTileU& macroTile [[buffer(8)]])"))||
       (buildMsl && !replaceAppearanceAnchor(m,"o.pos = f.viewProj * wp;",
         "o.pos = f.viewProj * wp;\n    o.pos.xy = o.pos.xy * macroTile.crop.xy + o.pos.w * macroTile.crop.zw;"))||
       (buildMsl && !replaceAppearanceAnchor(m,"constant LightU& lu [[buffer(6)]],",
         "constant LightU& lu [[buffer(6)]],\n                        constant MacroTileU& macroTile [[buffer(8)]],")))
        return false;
    // Keep pixel-based shadow/dither addressing in the original view.
    // Native uses rate 1; supersamples use their fractional native site.
    replaceTileModelAll(g,"gl_FragCoord.xy","(macroTileScreen.xy + gl_FragCoord.xy * macroTileScreen.z)");
    if(buildMsl)replaceTileModelAll(m,"in.pos.xy","(macroTile.screen.xy + in.pos.xy * macroTile.screen.z)");
    if(!replaceAppearanceAnchor(g,"out vec4 o_color;",
        native?"vec4 o_color;\nlayout(location=0) out vec4 macroTileMetadata;":
        "layout(location=0) out vec4 o_color;\nlayout(location=1) out vec4 macroTileMetadata;"))return false;
    const std::string state=candidate?"0.0":"(1.0 + macroTileOwner.z)";
    const std::string stateM=candidate?"0.0f":"(1.0f + macroTile.owner.z)";
    if(!replaceAppearanceAnchor(g,"void main() {",
        "void main() {\n    macroTileMetadata = vec4(gl_FragCoord.z, macroTileOwner.xy, "+state+");"))return false;
    // Nonanalytic MSL uses the same return rewriter, with base depth
    // initialized to in.pos.z. All early returns publish valid metadata
    // without changing discard_fragment semantics.
    if(buildMsl&&!analytic&&!analyticMslDepthOutput(m))return false;
    if((buildMsl && !replaceAppearanceAnchor(m,"float macroDepth = in.pos.z;",
        "float macroDepth = in.pos.z;\n    float macroTileState = "+stateM+";")))return false;
    if(analytic){
        const std::string gs="gl_FragDepth = macroHit.depth;\n    macroTileMetadata.x = macroHit.depth;"+
            (candidate?std::string("\n    macroTileMetadata.w = (macroHit.hit && macroHit.traceComplete && macroTileOwner.z == 1.0) ? 1.0 : 0.0;"):std::string())+
            (graphNative?std::string("\n    if(macroTileOwner.w==1.0 && macroHit.hit && macroHit.traceComplete && macroHit.surfaceGraphHit && macroHit.surfaceGraphWeight>=1.0) macroTileMetadata.w=3.0;\n    if(macroTileOwner.w==2.0 && macroHit.hit && macroHit.traceComplete && macroHit.surfaceGraphHit && macroHit.surfaceGraphWeight>=1.0) macroTileMetadata.w=4.0;"):std::string());
        const std::string ms="macroDepth = macroHit.depth;"+
            (candidate?std::string("\n    macroTileState = (macroHit.hit && macroHit.traceComplete && macroTile.owner.z == 1.0f) ? 1.0f : 0.0f;"):std::string())+
            (graphNative?std::string("\n    if(macroTile.owner.w==1.0f && macroHit.hit && macroHit.traceComplete && macroHit.surfaceGraphHit && macroHit.surfaceGraphWeight>=1.0f) macroTileState=3.0f;\n    if(macroTile.owner.w==2.0f && macroHit.hit && macroHit.traceComplete && macroHit.surfaceGraphHit && macroHit.surfaceGraphWeight>=1.0f) macroTileState=4.0f;"):std::string());
        if(!replaceAppearanceAnchor(g,"gl_FragDepth = macroHit.depth;",gs)||
           (buildMsl && !replaceAppearanceAnchor(m,"macroDepth = macroHit.depth;",ms)))return false;
    }
    const std::string oldStruct="struct MacroAnalyticOut { float4 color [[color(0)]]; float depth [[depth(any)]]; };";
    const std::string newStruct=native?
        "struct MacroAnalyticOut { float4 metadata [[color(0)]]; float depth [[depth(any)]]; };":
        "struct MacroAnalyticOut { float4 color [[color(0)]]; float4 metadata [[color(1)]]; float depth [[depth(any)]]; };";
    if((buildMsl && !replaceAppearanceAnchor(m,oldStruct,newStruct)))return false;
    if(buildMsl&&native){
        // Native metadata pass has no colour output. Keep the existing
        // PBR expressions in a local variable, including every early return.
        if((buildMsl && !replaceTileModelAll(m,"macroOut.color = (","float4 macroTileDiscardedColor = (")))return false;
        if((buildMsl && !replaceTileModelAll(m,"); macroOut.depth = macroDepth; return macroOut;",
            "); (void)macroTileDiscardedColor; macroOut.metadata = float4(macroDepth, macroTile.owner.xy, macroTileState); macroOut.depth = macroDepth; return macroOut;")))return false;
    }else if(buildMsl&&(buildMsl && !replaceTileModelAll(m,"macroOut.depth = macroDepth; return macroOut;",
        "macroOut.metadata = float4(macroDepth, macroTile.owner.xy, macroTileState); macroOut.depth = macroDepth; return macroOut;")))return false;
    vs.swap(v);fs.swap(g);if(buildMsl)msl.swap(m);return true;
}

inline bool injectTileModelShaders(std::string& vs,std::string& fs,std::string& msl,
                                  TileModelPass phase,uint8_t macroMode){
    return injectTileModelShaders(vs,fs,msl,phase,macroMode,true);
}
inline bool injectTileModelGlsl(std::string& vs,std::string& fs,TileModelPass phase,uint8_t macroMode){
    std::string unused;return injectTileModelShaders(vs,fs,unused,phase,macroMode,false);
}

} // namespace aiverse::render::macro
