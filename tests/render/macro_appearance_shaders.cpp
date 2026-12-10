#include "engine/render/MacroAppearanceShaders.h"
#include "engine/render/MacroSlabTransmissionShaders.h"
#include "engine/render/MacroMicroOptics.h"
#include "engine/render/MacroCompositeShaders.h"
#include "engine/render/MacroTileModelShaders.h"
#include "engine/gfx/GpuIcbMacroContract.h"
#include "engine/render/MacroTileMeshShaders.h"
#include "engine/render/GpuMaterialState.h"
#include "engine/render/ModelShaders.h"
#include "engine/render/SurfaceGBuffer.h"
#if defined(AIVERSE_MACRO_GLSLANG)
#include "glslang/Public/ShaderLang.h"
#include "glslang/Public/ResourceLimits.h"
#include "engine/gfx/ColorSpace.h"
#include "engine/gfx/vulkan/VkShaderCompiler.h"
#endif
#include "../AlwaysCheck.h"
#include <cstdio>
#include <string>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::macro;

#if defined(AIVERSE_MACRO_GLSLANG)
static bool compileFragment(const std::string& source,int version,EProfile profile){
    glslang::TShader shader(EShLangFragment);
    const char* text=source.c_str();shader.setStrings(&text,1);
    const bool ok=shader.parse(GetDefaultResources(),version,profile,false,true,EShMsgDefault);
    if(!ok)std::fprintf(stderr,"%s\n",shader.getInfoLog());
    return ok;
}
#endif

int main(){
    // Every optional graph/VT texture has a lower ID than the far cascade.
    const std::string modelSource=shaders::kModelMSL;
    const auto argsBegin=modelSource.find("struct IcbPbrTextures {");
    const auto argsEnd=modelSource.find("};",argsBegin);
    AIVERSE_TEST_CHECK(argsBegin!=std::string::npos&&argsEnd!=std::string::npos);
    const auto farShadow=modelSource.find("tex24 [[id(48)]]",argsBegin);
    AIVERSE_TEST_CHECK(farShadow<argsEnd);
    AIVERSE_TEST_CHECK(modelSource.rfind("tex13 [[id(26)]]",argsEnd)<farShadow);
    AIVERSE_TEST_CHECK(modelSource.rfind("tex18 [[id(36)]]",argsEnd)<farShadow);
    MaterialProfile p;p.mode=MaterialMode::Normal;
    AppearanceGpuParams params;
    AIVERSE_TEST_CHECK(!packAppearanceGpu(p,0,params));
    p.appearance.strength=.6f;p.appearance.chroma=.3f;p.appearance.persistence=.5f;
    p.appearance.firstScaleMetres=.004f;p.appearance.minScaleMetres=.001f;
    p.appearance.maxOctaves=16;p.grain.seed=0x9abcdeff12345678ULL;
    AIVERSE_TEST_CHECK(packAppearanceGpu(p,0,params));
    AIVERSE_TEST_CHECK(params.keys[1]==3&&params.keys[2]==3&&params.detail[3]==1.75f);
    AIVERSE_TEST_CHECK(params.keys[0]==appearanceSeed(p.grain.seed,0));
    AppearanceGpuParams other;
    AIVERSE_TEST_CHECK(packAppearanceGpu(p,1,other)&&other.keys[0]!=params.keys[0]);
    AIVERSE_TEST_CHECK(equivalentAppearance(p,p));
    auto q=p;q.grain.seed++;
    AIVERSE_TEST_CHECK(!equivalentAppearance(p,q));

    // No collision between authored procedural material and an ordinary
    // material, and no blending of different procedural profile uniforms.
    Model model;Material a,b;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b));
    const auto legacy=gpuMaterialStateHash(model,a);
    a.macro=p;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b));
    AIVERSE_TEST_CHECK(gpuMaterialStateHash(model,a)!=legacy);
    b.macro=p;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b));
    AIVERSE_TEST_CHECK(gpuMaterialStateHash(model,a)==gpuMaterialStateHash(model,b));
    b.macro=q;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b));
    AIVERSE_TEST_CHECK(!equivalentGpuIcbPbrPipelineMaterial(a,a));
    a.macro.appearance.strength=0;b.macro={};
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b));
    AIVERSE_TEST_CHECK(gpuMaterialStateHash(model,a)==legacy);
    a.macro=p;a.macro.appearance.strength=0.f;
    a.macro.appearance.anisotropy=.8f;a.macro.appearance.roughnessVariation=.5f;
    b.macro=a.macro;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==gpuMaterialStateHash(model,b));
    b.macro.appearance.anisotropy=.2f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    b.macro=a.macro;b.macro.appearance.roughnessVariation=.1f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    b.macro={};
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b));

    a.macro=p;a.macro.appearance.strength=0.f;a.macro.appearance.dielectricIor=1.31f;
    b.macro=a.macro;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==gpuMaterialStateHash(model,b));
    b.macro.appearance.dielectricIor=1.5f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    b.macro=a.macro;b.macro.appearance.diffuseCoupling=.65f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    a.macro.appearance.dielectricIor=0.f;b.macro={};
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==legacy);

    a.macro=microstructurePreset(MicrostructurePreset::ClearGlassSlab);
    b.macro=a.macro;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==gpuMaterialStateHash(model,b));
    b.macro.transmission.thicknessMetres=.01f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    a.macro.transmission.strength=0.f;b.macro={};
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==legacy);

    a.macro=p;a.macro.appearance.strength=0.f;
    a.macro.coating={CoatingKind::Rust,.7f,.002f,.01f};b.macro=a.macro;
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==gpuMaterialStateHash(model,b));
    b.macro.coating.coverage=.2f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    b.macro=a.macro;b.macro.coating.thicknessMetres=.001f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    b.macro=a.macro;b.macro.coating.scaleMetres=.02f;
    AIVERSE_TEST_CHECK(!equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)!=gpuMaterialStateHash(model,b));
    a.macro.coating.coverage=0.f;b.macro={};
    AIVERSE_TEST_CHECK(equivalentGpuMaterial(model,a,model,b)&&gpuMaterialStateHash(model,a)==legacy);

    const std::string source=shaders::kModelFS,metal=shaders::kModelMSL;
    std::string fs=source,msl=metal;
    AIVERSE_TEST_CHECK(injectAppearanceShaders(fs,msl));
    std::string glOnly=source;
    AIVERSE_TEST_CHECK(injectAppearanceGlsl(glOnly)&&glOnly==fs);
    AIVERSE_TEST_CHECK(!injectAppearanceGlsl(glOnly)&&glOnly==fs);
    std::string noMetal="sentinel",glWithUnused=source;
    AIVERSE_TEST_CHECK(injectAppearanceShaders(glWithUnused,noMetal,false));
    AIVERSE_TEST_CHECK(glWithUnused==fs&&noMetal=="sentinel");
    AIVERSE_TEST_CHECK(fs.find("uniform U6 {")!=std::string::npos);
    AIVERSE_TEST_CHECK(msl.find("constant MacroAppearanceU& macroAppearance [[buffer(7)]]")!=std::string::npos);
    AIVERSE_TEST_CHECK(fs.find("base.rgb = macroRefineAlbedo(")<fs.find("base.rgb *= v_tint.rgb;"));
    AIVERSE_TEST_CHECK(msl.find("base.rgb = macroRefineAlbedo(")<msl.find("base.rgb *= in.tint.rgb;"));
    AIVERSE_TEST_CHECK(fs.find("macroRefineAlbedo")!=std::string::npos&&msl.find("macroRefineAlbedo")!=std::string::npos);
    for(const auto* body:{&fs,&msl}){
        AIVERSE_TEST_CHECK(body->find("macroMicrofacetDirect(D,vis,rough,macroFacet.y")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("rough=macroRefineRoughness(rough,macroFacet.x)")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("macroOpticsF0(macroOptics)")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("macroCoatingWeight(macroCoatingUv,macroFacetUvDx,macroFacetUvDy,")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("macroApplyCoating(layerBase,rough,metallic,")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("F=macroOpticsFresnel(F,macroOptics")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("direct*=macroOpticsDiffuse(macroOptics,ndl,ndv)")!=std::string::npos);
        AIVERSE_TEST_CHECK(body->find("macroFacetPosDx,macroFacetPosDy,macroFacetUvDx,macroFacetUvDy")!=std::string::npos);
    }
    // The WebGL path must produce exactly the same GLSL as paired generation.
    for(int mode=2;mode<=4;++mode){
        std::string pairedG=source,pairedM=metal,onlyG=source,unusedM="untouched";
        const bool paired=mode==2?injectAnalyticShaders(pairedG,pairedM):
                          mode==3?injectHeightReliefShaders(pairedG,pairedM):
                                  injectCompositeReliefShaders(pairedG,pairedM);
        const bool single=mode==2?injectAnalyticShaders(onlyG,unusedM,false):
                          mode==3?injectHeightReliefShaders(onlyG,unusedM,false):
                                  injectCompositeReliefShaders(onlyG,unusedM,false);
        AIVERSE_TEST_CHECK(paired&&single&&pairedG==onlyG&&unusedM=="untouched");
        const auto once=onlyG;
        AIVERSE_TEST_CHECK(!(mode==2?injectAnalyticGlsl(onlyG):
                             mode==3?injectHeightReliefGlsl(onlyG):
                                     injectCompositeReliefGlsl(onlyG)));
        AIVERSE_TEST_CHECK(onlyG==once);
    }
    auto again=fs,againMetal=msl;
    AIVERSE_TEST_CHECK(!injectAppearanceShaders(again,againMetal)&&again==fs&&againMetal==msl);
    std::string broken=source,brokenMetal="invalid";
    AIVERSE_TEST_CHECK(!injectAppearanceShaders(broken,brokenMetal)&&broken==source&&brokenMetal=="invalid");
    AIVERSE_TEST_CHECK(std::string(shaders::kModelFS)==source&&std::string(shaders::kModelMSL)==metal);

#if defined(AIVERSE_MACRO_GLSLANG)
    glslang::InitializeProcess();
#endif
    for(int qLevel:{1,2})for(int inst:{1,8})for(int mrt:{0,1,2}){
        const std::string defs="#define AIVERSE_INST "+std::to_string(inst)+
            "\n#define AIVERSE_Q "+std::to_string(qLevel)+"\n#define NORMALMAP 1\n";
        std::string fragment=defs+source,mslBody=defs+metal;
        AIVERSE_TEST_CHECK(injectAppearanceShaders(fragment,mslBody));
        if(mrt){
            AIVERSE_TEST_CHECK(gbuffer::injectModelGlsl(fragment)&&gbuffer::injectModelMsl(mslBody));
            if(mrt==2)AIVERSE_TEST_CHECK(gbuffer::injectSpecularGlsl(fragment)&&gbuffer::injectSpecularMsl(mslBody));
        }
#if defined(AIVERSE_MACRO_GLSLANG)
        const auto vertex=defs+shaders::kModelVS;
        AIVERSE_TEST_CHECK(compileFragment("#version 300 es\nprecision highp float;\nprecision highp int;\n"+
                               gfx::colorShaderPrefix(false,mrt!=0)+fragment,300,EEsProfile));
        AIVERSE_TEST_CHECK(compileFragment("#version 330 core\n"+gfx::colorShaderPrefix(false,mrt!=0)+fragment,330,ECoreProfile));
        gfx::vk::SpirvProgram spv;
        const bool ok=gfx::vk::compileProgram(vertex,fragment,mrt!=0,spv);
        if(!ok)std::fprintf(stderr,"%s\n",spv.error.c_str());
        AIVERSE_TEST_CHECK(ok);
#endif
    }
    // Independent slab and sediment paths produce identical GLSL.
    {
        std::string g=source,m=metal,only=source;
        AIVERSE_TEST_CHECK(injectSlabTransmissionShaders(g,m));
        AIVERSE_TEST_CHECK(injectSlabTransmissionGlsl(only)&&only==g);
    }
    // Slab uses a separate U6 contract, never a depth-writing MACRO mode.
    for(int qLevel:{1,2}){
        const std::string defs="#define AIVERSE_INST 1\n#define AIVERSE_Q "+std::to_string(qLevel)+"\n#define NORMALMAP 1\n";
        std::string fragment=defs+source,mslBody=defs+metal;
        AIVERSE_TEST_CHECK(injectSlabTransmissionShaders(fragment,mslBody));
        AIVERSE_TEST_CHECK(fragment.find("macroSlabTransmission(u_viewProj")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("macroSlabTransmission(tex11,s11,tex12,s12")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("texelFetch(tex12,index,0)")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("sceneDepth.sample(depthSampler,centre)")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("gl_FragDepth")==std::string::npos&&mslBody.find("[[depth(any)]]")==std::string::npos);
        auto copy=fragment,copyMetal=mslBody;
        AIVERSE_TEST_CHECK(!injectSlabTransmissionShaders(copy,copyMetal)&&copy==fragment&&copyMetal==mslBody);
#if defined(AIVERSE_MACRO_GLSLANG)
        AIVERSE_TEST_CHECK(compileFragment("#version 300 es\nprecision highp float;\nprecision highp int;\n"+
                               gfx::colorShaderPrefix(false,true)+fragment,300,EEsProfile));
        AIVERSE_TEST_CHECK(compileFragment("#version 330 core\n"+gfx::colorShaderPrefix(false,true)+fragment,330,ECoreProfile));
        gfx::vk::SpirvProgram spv;
        AIVERSE_TEST_CHECK(gfx::vk::compileProgram(defs+shaders::kModelVS,fragment,true,spv));
#endif
    }
    // Real model source permutations: mode 0/1 ordinary shading and
    // mode 2/3/4 analytic hits; base intentionally excludes depth modes.
    for(const auto pass:{TileModelPass::NativeCentre,TileModelPass::Base,TileModelPass::Candidate})
        for(uint8_t mode=0;mode<=4;++mode){
            if(pass==TileModelPass::Base&&mode>=2)continue;
            for(bool mask:{false,true}){
                if(mask&&mode!=0)continue; // native analytical admission rejects cutouts
                const std::string defs="#define AIVERSE_INST 1\n#define AIVERSE_Q 2\n#define NORMALMAP 1\n"+
                    std::string(mask?"#define ALPHAMASK 1\n":"");
                std::string vertex=defs+shaders::kModelVS,fragment=defs+source,mslBody=defs+metal;
                if(mode==1)AIVERSE_TEST_CHECK(injectAppearanceShaders(fragment,mslBody));
                if(mode==2)AIVERSE_TEST_CHECK(injectAnalyticShaders(fragment,mslBody));
                if(mode==3)AIVERSE_TEST_CHECK(injectHeightReliefShaders(fragment,mslBody));
                if(mode==4)AIVERSE_TEST_CHECK(injectCompositeReliefShaders(fragment,mslBody));
                AIVERSE_TEST_CHECK((fragment.find("loamFootprint")!=std::string::npos)==(mode==4));
                AIVERSE_TEST_CHECK((mslBody.find("loamFootprint")!=std::string::npos)==(mode==4));
                const auto originalVertex=vertex,originalFragment=fragment,originalMetal=mslBody;
                auto invalid=mslBody;invalid+="\nstruct MacroTileU {};\n";
                auto untouchedVertex=vertex,untouchedFragment=fragment;
                AIVERSE_TEST_CHECK(!injectTileModelShaders(untouchedVertex,untouchedFragment,invalid,pass,mode));
                AIVERSE_TEST_CHECK(untouchedVertex==vertex&&untouchedFragment==fragment);
                auto glVertex=vertex,glFragment=fragment;
                AIVERSE_TEST_CHECK(injectTileModelShaders(vertex,fragment,mslBody,pass,mode));
                AIVERSE_TEST_CHECK(injectTileModelGlsl(glVertex,glFragment,pass,mode));
                AIVERSE_TEST_CHECK(glVertex==vertex&&glFragment==fragment);
                AIVERSE_TEST_CHECK(vertex.find("gl_Position = u_viewProj * wp;")!=std::string::npos);
                AIVERSE_TEST_CHECK(vertex.find("gl_Position.xy = gl_Position.xy * macroTileCrop.xy")!=std::string::npos);
                AIVERSE_TEST_CHECK(mslBody.find("o.pos = f.viewProj * wp;")!=std::string::npos);
                AIVERSE_TEST_CHECK(mslBody.find("macroTile.screen.xy + in.pos.xy * macroTile.screen.z")!=std::string::npos);
                AIVERSE_TEST_CHECK(mslBody.find("macroOut.metadata = float4(macroDepth, macroTile.owner.xy, macroTileState)")!=std::string::npos);
                const bool native=pass==TileModelPass::NativeCentre;
                AIVERSE_TEST_CHECK(fragment.find(native?"layout(location=0) out vec4 macroTileMetadata;":
                    "layout(location=1) out vec4 macroTileMetadata;")!=std::string::npos);
                AIVERSE_TEST_CHECK(mslBody.find(native?"metadata [[color(0)]]":"metadata [[color(1)]]")!=std::string::npos);
                AIVERSE_TEST_CHECK((fragment.find("macroTileMetadata.x = macroHit.depth")!=std::string::npos)==(mode>=2));
                AIVERSE_TEST_CHECK((fragment.find("macroTileMetadata.w = (macroHit.hit && macroHit.traceComplete")!=std::string::npos)==
                       (mode>=2&&pass==TileModelPass::Candidate));
                AIVERSE_TEST_CHECK(!injectTileModelShaders(vertex,fragment,mslBody,pass,mode));
                AIVERSE_TEST_CHECK(originalVertex!=vertex&&originalFragment!=fragment&&originalMetal!=mslBody);
#if defined(AIVERSE_MACRO_GLSLANG)
                AIVERSE_TEST_CHECK(compileFragment("#version 300 es\nprecision highp float;\nprecision highp int;\n"+
                    gfx::colorShaderPrefix(false,true)+fragment,300,EEsProfile));
                AIVERSE_TEST_CHECK(compileFragment("#version 330 core\n"+gfx::colorShaderPrefix(false,true)+fragment,330,ECoreProfile));
                gfx::vk::SpirvProgram tileSpv;
                const bool tileOk=gfx::vk::compileProgram(vertex,fragment,true,tileSpv);
                if(!tileOk)std::fprintf(stderr,"%s\n",tileSpv.error.c_str());
                AIVERSE_TEST_CHECK(tileOk);
#endif
            }
        }
    // GPU-authored ICB physical modes retain the ordinary GPU-instance
    // vertex and shared fragment U6. MRT adds only colour(1)/owner.
    for(uint8_t mode=1;mode<=4;++mode){
        const std::string defs="#define AIVERSE_INST 32\n#define AIVERSE_Q 2\n#define NORMALMAP 1\n#define GPU_INSTANCE_BUFFER 1\n"+
            gfx::gpuIcbMacroModeDefine(mode);
        std::string vertex=defs+shaders::kModelVS,fragment=defs+source,mslBody=defs+metal;
        if(mode==1)AIVERSE_TEST_CHECK(injectAppearanceShaders(fragment,mslBody));
        if(mode==2)AIVERSE_TEST_CHECK(injectAnalyticShaders(fragment,mslBody));
        if(mode==3)AIVERSE_TEST_CHECK(injectHeightReliefShaders(fragment,mslBody));
        if(mode==4)AIVERSE_TEST_CHECK(injectCompositeReliefShaders(fragment,mslBody));
        const auto v=vertex;
        AIVERSE_TEST_CHECK(gfx::gpuIcbMacroShaderMode(mslBody)==mode);
        AIVERSE_TEST_CHECK(mslBody.find("constant MacroAppearanceU& macroAppearance [[buffer(7)]]")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("constant IcbPbrTextures& icbTextures [[buffer(8)]]")!=std::string::npos);
        AIVERSE_TEST_CHECK((mslBody.find("[[depth(any)]]")!=std::string::npos)==(mode>=2));
        AIVERSE_TEST_CHECK((mslBody.find("#define AIVERSE_MACRO_MDI_HEIGHT 1")!=std::string::npos)==(mode>=3));
        AIVERSE_TEST_CHECK(injectTileModelShaders(vertex,fragment,mslBody,TileModelPass::NativeReceiver,mode));
        AIVERSE_TEST_CHECK(vertex==v&&gfx::gpuIcbMacroShaderMode(mslBody)==mode);
        AIVERSE_TEST_CHECK(mslBody.find("macroNativeReceiverPack(macroDepth,in.lod.z,")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("constant MacroTileU&")==std::string::npos);
    }
    // Native colour MRT is a separate fragment-only transform; unlike
    // scratch tile replay it never modifies the original vertex projection.
    for(const unsigned instances:{1u,32u})for(uint8_t mode=0;mode<=4;++mode){
        const std::string defs="#define AIVERSE_INST "+std::to_string(instances)+"\n#define AIVERSE_Q 2\n#define NORMALMAP 1\n";
        std::string vertex=defs+shaders::kModelVS,fragment=defs+source,mslBody=defs+metal;
        if(mode==1)AIVERSE_TEST_CHECK(injectAppearanceShaders(fragment,mslBody));
        if(mode==2)AIVERSE_TEST_CHECK(injectAnalyticShaders(fragment,mslBody));
        if(mode==3)AIVERSE_TEST_CHECK(injectHeightReliefShaders(fragment,mslBody));
        if(mode==4)AIVERSE_TEST_CHECK(injectCompositeReliefShaders(fragment,mslBody));
        const auto originalVertex=vertex;
        AIVERSE_TEST_CHECK(injectTileModelShaders(vertex,fragment,mslBody,TileModelPass::NativeReceiver,mode));
        AIVERSE_TEST_CHECK(vertex==originalVertex);
        AIVERSE_TEST_CHECK(fragment.find("uniform U7 {")==std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("constant MacroTileU&")==std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("#define AIVERSE_MACRO_NATIVE_RECEIVER_ICB 1")!=std::string::npos);
        AIVERSE_TEST_CHECK((mslBody.find("#define AIVERSE_MACRO_MDI_HEIGHT 1")!=std::string::npos)==(mode>=3));
        if(mode>=3){
            AIVERSE_TEST_CHECK(mslBody.find("#if !defined(AIVERSE_ICB_PBR)\n                        texture2d<float> tex13 [[texture(13)]],\n#endif")!=std::string::npos);
            AIVERSE_TEST_CHECK(mslBody.find("#if defined(DYNAMIC_GI) || defined(AIVERSE_MACRO_MDI_HEIGHT)\n    texture2d<float> tex13 [[id(26)]];")!=std::string::npos);
            AIVERSE_TEST_CHECK(mslBody.find("#if defined(DYNAMIC_GI) || defined(AIVERSE_MACRO_MDI_HEIGHT)\n#define tex13 icbTextures.tex13")!=std::string::npos);
        }
        AIVERSE_TEST_CHECK(fragment.find(std::string("macroNativeReceiverPack(gl_FragCoord.z,v_lod.z,")+
            (mode>=2?"2.0);":"1.0);"))!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find(std::string("macroNativeReceiverPack(macroDepth,in.lod.z,")+
            (mode>=2?"2.0f);":"1.0f);"))!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("layout(location=1) out vec4 macroTileMetadata;")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("macroNativeReceiverPack(gl_FragCoord.z,v_lod.z")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("macroNativeReceiverPack(gl_FragCoord.z,macroTileOwner.x")==std::string::npos);
        AIVERSE_TEST_CHECK((fragment.find("macroNativeReceiverPack(macroHit.depth")!=std::string::npos)==(mode>=2));
        AIVERSE_TEST_CHECK(mslBody.find("metadata [[color(1)]]")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("macroOut.metadata = macroNativeReceiverPack(macroDepth,in.lod.z")!=std::string::npos);
        AIVERSE_TEST_CHECK(mslBody.find("macroNativeReceiverPack(macroDepth,macroTile.owner.x")==std::string::npos);
        AIVERSE_TEST_CHECK((mslBody.find("[[depth(any)]]")!=std::string::npos)==(mode>=2));
        AIVERSE_TEST_CHECK(!injectTileModelShaders(vertex,fragment,mslBody,TileModelPass::NativeReceiver,mode));
#if defined(AIVERSE_MACRO_GLSLANG)
        AIVERSE_TEST_CHECK(compileFragment("#version 300 es\nprecision highp float;\nprecision highp int;\n"+
            gfx::colorShaderPrefix(false,true)+fragment,300,EEsProfile));
        AIVERSE_TEST_CHECK(compileFragment("#version 330 core\n"+gfx::colorShaderPrefix(false,true)+fragment,330,ECoreProfile));
        gfx::vk::SpirvProgram nativeSpv;
        const bool ok=gfx::vk::compileProgram(vertex,fragment,true,nativeSpv);
        if(!ok)std::fprintf(stderr,"%s\n",nativeSpv.error.c_str());
        AIVERSE_TEST_CHECK(ok);
#endif
    }
    // Existing lit Mesh shader: same native projection and fixed-function
    // depth, ordinary owners at native/base, never an eligible candidate.
    for(const auto pass:{TileModelPass::NativeCentre,TileModelPass::Base,TileModelPass::Candidate}){
        std::string vertex=shaders::kLitVS,fragment=shaders::kLitFS,metalBody=shaders::kLitMSL;
        const auto originalVertex=vertex,originalFragment=fragment,originalMetal=metalBody;
        std::string bad="missing fs_main";
        AIVERSE_TEST_CHECK(!injectTileMeshShaders(vertex,fragment,bad,pass));
        AIVERSE_TEST_CHECK(vertex==originalVertex&&fragment==originalFragment&&bad=="missing fs_main");
        AIVERSE_TEST_CHECK(injectTileMeshShaders(vertex,fragment,metalBody,pass));
        const bool native=pass==TileModelPass::NativeCentre;
        const bool candidate=pass==TileModelPass::Candidate;
        AIVERSE_TEST_CHECK(vertex.find("gl_Position = u_viewProj * wp;")!=std::string::npos);
        AIVERSE_TEST_CHECK(vertex.find("gl_Position.xy = gl_Position.xy * macroTileCrop.xy")!=std::string::npos);
        AIVERSE_TEST_CHECK(metalBody.find("o.pos = f.viewProj * wp;")!=std::string::npos);
        AIVERSE_TEST_CHECK(metalBody.find("macroTile.screen.xy + in.pos.xy * macroTile.screen.z")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find(native?"layout(location=0) out vec4 macroTileMetadata;":
            "layout(location=1) out vec4 macroTileMetadata;")!=std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find(candidate?"macroTileOwner.xy, 0.0":"macroTileOwner.xy, 1.0")!=std::string::npos);
        AIVERSE_TEST_CHECK(metalBody.find(candidate?"macroTile.owner.xy, 0.0f":"macroTile.owner.xy, 1.0f")!=std::string::npos);
        AIVERSE_TEST_CHECK(metalBody.find("[[depth(any)]]")==std::string::npos);
        AIVERSE_TEST_CHECK(fragment.find("gl_FragDepth")==std::string::npos);
        AIVERSE_TEST_CHECK(!injectTileMeshShaders(vertex,fragment,metalBody,pass));
        AIVERSE_TEST_CHECK(std::string(shaders::kLitMSL)==originalMetal);
#if defined(AIVERSE_MACRO_GLSLANG)
        AIVERSE_TEST_CHECK(compileFragment("#version 300 es\nprecision highp float;\nprecision highp int;\n"+
            gfx::colorShaderPrefix(false,true)+fragment,300,EEsProfile));
        AIVERSE_TEST_CHECK(compileFragment("#version 330 core\n"+gfx::colorShaderPrefix(false,true)+fragment,330,ECoreProfile));
        gfx::vk::SpirvProgram tileSpv;
        const bool ok=gfx::vk::compileProgram(vertex,fragment,true,tileSpv);
        if(!ok)std::fprintf(stderr,"%s\n",tileSpv.error.c_str());
        AIVERSE_TEST_CHECK(ok);
#endif
    }
#if defined(AIVERSE_MACRO_GLSLANG)
    glslang::FinalizeProcess();
    std::puts("MACRO appearance GLSL ES/GL33/Vulkan shader compile fixtures completed");
#else
    std::puts("MACRO appearance shader source/ABI checks only; no GLSL compiler linked");
#endif
    return 0;
}
