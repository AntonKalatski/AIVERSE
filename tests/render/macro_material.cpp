#include "engine/render/Macro.h"
#include "engine/render/MacroNormalBake.h"
#include "engine/render/MacroResidentNormalBake.h"
#include "engine/render/MacroReliefGpu.h"
#include "engine/render/MacroProjectedDetail.h"
#include "engine/render/MacroParticleMixShaders.h"
#include "engine/render/ModelShaders.h"
#include "engine/render/SubsurfaceShaders.h"
#include "engine/render/MacroCompositeShaders.h"
#include "engine/render/MacroSedimentSampling.h"
#include "engine/render/MacroFocus.h"
#include "engine/render/MacroMaterialAuthoring.h"
#include "engine/render/MacroSurfaceGraph.h"
#include "engine/render/MacroSurfaceRayGpu.h"
#include "engine/render/MacroSurfaceRayPlanarReplay.h"
#include "engine/render/MacroSurfaceRayTriangleReplay.h"
#include "engine/render/PrismaMacroPlanarResolveShaders.h"
#include "engine/render/PrismaMacroTriangleResolveShaders.h"
#include "engine/render/PrismaMacroTriangleLargeResolveShaders.h"
#include "engine/render/MacroSurfaceRayVirtualPage.h"
#include "engine/render/PrismaMacroTriangleVirtualResolveShaders.h"
#include "MacroRendererTestScene.h"
#include "MacroSurfaceRayPairFixture.h"
#include "engine/render/MacroSurfaceRayModelShaders.h"
#include "engine/render/MacroTileModelShaders.h"
#include "engine/render/PrismaMacroReceiverShaders.h"
#include "engine/render/MacroSurfaceRayRasterBudget.h"
#include "engine/render/MacroSelectedCommands.h"
#include "engine/render/ModelShaders.h"
#include "engine/render/graph/TextureGraphTemplates.h"
#include "engine/render/graph/TextureGraphGpu.h"
#include "engine/render/ModelMerge.h"
#include <algorithm>
#include "../AlwaysCheck.h"
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::macro;

static std::vector<uint8_t> flat(uint32_t w,uint32_t h) {
    std::vector<uint8_t> pixels(size_t(w)*h*4);
    for(size_t i=0;i<pixels.size();i+=4){
        pixels[i]=128;pixels[i+1]=128;pixels[i+2]=255;pixels[i+3]=255;
    }
    return pixels;
}
static uint8_t encode(float x) {return uint8_t(std::lround((std::clamp(x,-1.f,1.f)+1.f)*127.5f));}
static bool near(float a,float b,float e=1e-6f){return std::abs(a-b)<=e;}
static std::string tga(uint8_t r,uint8_t g,uint8_t b) {
    std::string image(18,'\0');
    image[2]=2;image[12]=2;image[14]=2;image[16]=32;image[17]=0x28;
    for(int i=0;i<4;++i){
        image+=char(b);image+=char(g);image+=char(r);image+=char(255);
    }
    return image;
}

static std::unique_ptr<Model> importMaterial(const std::string& material,std::vector<std::string>& warnings) {
    const std::string gltf=R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":60,"uri":"mesh.bin"}],
        "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
        {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"}],
        "images":[{"uri":"normal.tga"},{"uri":"height.tga"}],"textures":[{"source":0},{"source":1}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0}]}],
        "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"materials":[)"+material+"]}";
    const float data[]={0,0,0,1,0,0,0,1,0,0,0,1,0,0,1};
    return loadGltf("macro.gltf",gltf,[&](const std::string& path,std::string& out){
        if(path=="mesh.bin")out.assign(reinterpret_cast<const char*>(data),sizeof(data));
        else if(path=="normal.tga")out=tga(128,128,255);
        else if(path=="height.tga")out=tga(255,0,0);
        else return false;
        return true;
    },&warnings);
}

static void testMacroFocus(){
    const auto defaults=automaticMacroFocusSettings();
    AIVERSE_TEST_CHECK(defaults.enabled&&defaults.focalPlaneSlope<0.f&&defaults.gradualFarDefocus);
    AIVERSE_TEST_CHECK(!MacroFocusSettings{}.gradualFarDefocus);
    // Focal distance 50 mm, a protected 2 mm on the far side of the slab.
    AIVERSE_TEST_CHECK(macroFarDefocus(.051f,.05f,.004f,.05f)==0.f);
    float previousCoc=0.f;
    for(int mm=3;mm<=150;++mm){
        const float coc=macroFarDefocus(.05f+.001f*float(mm),.05f,.004f,.05f);
        AIVERSE_TEST_CHECK(coc>previousCoc&&coc-previousCoc<.025f);
        previousCoc=coc;
    }
    AIVERSE_TEST_CHECK(std::abs(macroFarDefocus(.102f,.05f,.004f,.05f)-.5f)<.0001f);
    AIVERSE_TEST_CHECK(macroFarDefocus(10.f,.05f,.004f,.05f)>.99f);
    MacroFocusFrame defaultFrame{3,.012f,2.f,false,true};
    const auto closeDefault=planMacroFocus(defaultFrame,defaults,.0001f,65.f);
    AIVERSE_TEST_CHECK(closeDefault.valid&&closeDefault.referenceRadiusPixels>1.f);
    AIVERSE_TEST_CHECK(macroFocusAtDistance(closeDefault,2.f).radiusPixels==0.f);
    MacroFocusFrame frame{0,1.f,50.f,true,true};
    MacroFocusSettings settings;
    AIVERSE_TEST_CHECK(!planMacroFocus(frame,settings,-200.f,1000.f).valid);
    float previousRadius=0.f;
    for(uint8_t tier=1;tier<=3;++tier){
        frame.tier=tier;
        const auto plan=planMacroFocus(frame,settings,-200.f,1000.f);
        AIVERSE_TEST_CHECK(plan.valid&&plan.autofocus&&plan.tier==tier&&
            plan.referenceRadiusPixels>previousRadius&&plan.referenceRadiusPixels<=settings.maxBlurPixels);
        previousRadius=plan.referenceRadiusPixels;
        AIVERSE_TEST_CHECK(macroFarDefocus(.5f,1.f,.004f)==0.f);
        AIVERSE_TEST_CHECK(macroFarDefocus(1.f,1.f,.004f)==0.f);
        AIVERSE_TEST_CHECK(macroFarDefocus(1.001f,1.f,.004f)==0.f);
        AIVERSE_TEST_CHECK(macroFarDefocus(1.004f,1.f,.004f)>.49f&&macroFarDefocus(1.004f,1.f,.004f)<.51f);
        AIVERSE_TEST_CHECK(macroFarDefocus(1.1f,1.f,.004f)==1.f);
    }
    const auto close=planMacroFocus(frame,settings,-200.f,1000.f);
    frame.projectionY=2.f;
    const auto wide=planMacroFocus(frame,settings,-200.f,1000.f);
    AIVERSE_TEST_CHECK(wide.referenceRadiusPixels<close.referenceRadiusPixels&&
        wide.referenceSharpRange>close.referenceSharpRange);
    frame.orthographic=false;frame.projectionY=2.f;frame.targetDistanceMetres=.02f;
    const auto perspective=planMacroFocus(frame,settings,.001f,100.f);
    AIVERSE_TEST_CHECK(perspective.valid&&macroFocusAtDistance(perspective,.01f).radiusPixels>=
        macroFocusAtDistance(perspective,1.f).radiusPixels);
    settings.focusDistanceMetres=.04f;
    const auto fixed=planMacroFocus(frame,settings,.001f,100.f);
    AIVERSE_TEST_CHECK(fixed.valid&&!fixed.autofocus&&fixed.focusDistance==.04f);
    settings.enabled=false;AIVERSE_TEST_CHECK(!planMacroFocus(frame,settings,.001f,100.f).valid);
    settings.enabled=true;settings.strength=0;AIVERSE_TEST_CHECK(!planMacroFocus(frame,settings,.001f,100.f).valid);
    settings.strength=1;settings.maxBlurPixels=1000;
    AIVERSE_TEST_CHECK(planMacroFocus(frame,settings,.001f,100.f).radiusCapPixels==24.f);
    AIVERSE_TEST_CHECK(settings.bokehMode==MacroBokehMode::AdaptiveDisk);
    settings.bokehMode=static_cast<MacroBokehMode>(255);
    AIVERSE_TEST_CHECK(sanitizeMacroFocusSettings(settings).bokehMode==MacroBokehMode::AdaptiveDisk);
    settings.bokehMode=MacroBokehMode::AdaptiveDisk;
    AIVERSE_TEST_CHECK(macroFocusBokehTapLimit(MacroBokehMode::LegacyRings)==24&&
        macroFocusBokehTapLimit(MacroBokehMode::UniformDisk)==24&&macroFocusBokehTapLimit(settings.bokehMode)==48);
    AIVERSE_TEST_CHECK(macroFocusBokehExtraWeight(8.f,settings.bokehMode)==0.f&&
        macroFocusBokehExtraWeight(12.f,settings.bokehMode)==.5f&&
        macroFocusBokehExtraWeight(16.f,settings.bokehMode)==1.f&&
        macroFocusBokehExtraWeight(24.f,MacroBokehMode::UniformDisk)==0.f);
    AIVERSE_TEST_CHECK(macroFocusBokehMix(.25f)==0.f&&macroFocusBokehMix(.75f)==.5f&&macroFocusBokehMix(1.25f)==1.f);
    AIVERSE_TEST_CHECK(settings.bokehBudget==MacroBokehBudget::Automatic);
    const auto hd=planMacroBokeh(settings,1920,1080,true);
    const auto uhd=planMacroBokeh(settings,3840,2160,true);
    AIVERSE_TEST_CHECK(hd.tapLimit==48&&hd.compactSmallRadius&&uhd.tapLimit==24&&uhd.compactSmallRadius);
    AIVERSE_TEST_CHECK(macroBokehTimingAdaptive(settings,hd)&&macroBokehTimingAdaptive(settings,uhd));
    AIVERSE_TEST_CHECK(!macroBokehTimingFresh(0,1,1)&&!macroBokehTimingFresh(1,0,1)&&
        !macroBokehTimingFresh(1,10,9)&&!macroBokehTimingFresh(1,10,19)&&macroBokehTimingFresh(1,10,18));
    MacroBokehGovernor governor{},other{};
    governor.reset(48,16.f,10);other.reset(24,16.f,10);
    AIVERSE_TEST_CHECK(!governor.observe(10,25.,true)&&governor.cap==48);
    AIVERSE_TEST_CHECK(governor.observe(11,25.,true)&&governor.cap==48);
    AIVERSE_TEST_CHECK(!governor.observe(11,25.,true)&&governor.slowSamples==1);
    AIVERSE_TEST_CHECK(governor.observe(12,25.,true)&&governor.cap==48);
    AIVERSE_TEST_CHECK(governor.observe(13,25.,true)&&governor.cap==24&&governor.cooldown==4);
    AIVERSE_TEST_CHECK(other.cap==24&&other.lastSequence==10);
    for(uint64_t seq=14;seq<=17;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,25.,true)&&governor.cap==24);
    AIVERSE_TEST_CHECK(governor.observe(18,25.,true));
    AIVERSE_TEST_CHECK(!governor.observe(19,25.,false)&&governor.slowSamples==0);
    AIVERSE_TEST_CHECK(governor.observe(20,25.,true)&&governor.slowSamples==1);
    AIVERSE_TEST_CHECK(governor.observe(22,25.,true)&&governor.slowSamples==1); // sequence gap
    AIVERSE_TEST_CHECK(governor.observe(23,25.,true)&&governor.cap==24);
    AIVERSE_TEST_CHECK(governor.observe(24,25.,true)&&governor.cap==12);
    for(uint64_t seq=25;seq<=28;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,8.,true)&&governor.cap==12);
    for(uint64_t seq=29;seq<40;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,8.,true)&&governor.cap==12);
    AIVERSE_TEST_CHECK(governor.observe(40,8.,true)&&governor.cap==24);
    AIVERSE_TEST_CHECK(!governor.observe(41,8.,false)&&governor.cap==24);
    for(uint64_t seq=42;seq<=45;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,8.,true)&&governor.cap==24);
    for(uint64_t seq=46;seq<57;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,8.,true)&&governor.cap==24);
    AIVERSE_TEST_CHECK(governor.observe(57,8.,true)&&governor.cap==48);
    governor.reset(24,16.f,57);
    for(uint64_t seq=58;seq<=85;++seq)AIVERSE_TEST_CHECK(governor.observe(seq,8.,true)&&governor.cap==24);
    governor.reset(48,16.f,85);
    AIVERSE_TEST_CHECK(governor.observe(86,25.,true)&&governor.observe(87,16.,true)&&governor.slowSamples==0);
    settings.bokehTargetGpuMs=0.f;
    AIVERSE_TEST_CHECK(!macroBokehTimingAdaptive(settings,hd));
    settings.bokehTargetGpuMs=100.f;
    AIVERSE_TEST_CHECK(sanitizeMacroFocusSettings(settings).bokehTargetGpuMs==50.f);
    settings.bokehTargetGpuMs=std::numeric_limits<float>::quiet_NaN();
    AIVERSE_TEST_CHECK(sanitizeMacroFocusSettings(settings).bokehTargetGpuMs==16.67f);
    settings.bokehTargetGpuMs=16.67f;
    AIVERSE_TEST_CHECK(planMacroBokeh(settings,7680,4320,true).tapLimit==12);
    AIVERSE_TEST_CHECK(planMacroBokeh(settings,1920,1080,false).tapLimit==24);
    AIVERSE_TEST_CHECK(planMacroBokeh(settings,3840,2160,false).tapLimit==12);
    AIVERSE_TEST_CHECK(planMacroBokeh(settings,0,1080,true).tapLimit==0);
    AIVERSE_TEST_CHECK(macroFocusBokehMiddleWeight(3.f,hd)==0.f&&macroFocusBokehMiddleWeight(4.5f,hd)==.5f&&macroFocusBokehMiddleWeight(6.f,hd)==1.f);
    AIVERSE_TEST_CHECK(macroFocusBokehPixelTapLimit(.2f,hd,settings.bokehMode)==0);
    AIVERSE_TEST_CHECK(macroFocusBokehPixelTapLimit(3.f,hd,settings.bokehMode)==12);
    AIVERSE_TEST_CHECK(macroFocusBokehPixelTapLimit(6.f,hd,settings.bokehMode)==24);
    AIVERSE_TEST_CHECK(macroFocusBokehPixelTapLimit(9.f,hd,settings.bokehMode)==48);
    AIVERSE_TEST_CHECK(macroFocusBokehPixelTapLimit(24.f,uhd,settings.bokehMode)==24);
    settings.bokehBudget=MacroBokehBudget::Economy;
    const auto economy=planMacroBokeh(settings,3840,2160,true);
    AIVERSE_TEST_CHECK(economy.tapLimit==12&&macroFocusBokehPixelTapLimit(24.f,economy,settings.bokehMode)==12);
    settings.bokehBudget=MacroBokehBudget::MaximumQuality;
    const auto maximum=planMacroBokeh(settings,3840,2160,false);
    AIVERSE_TEST_CHECK(maximum.tapLimit==48&&!maximum.compactSmallRadius&&macroFocusBokehPixelTapLimit(1.f,maximum,settings.bokehMode)==24);
    settings.bokehMode=MacroBokehMode::UniformDisk;
    AIVERSE_TEST_CHECK(planMacroBokeh(settings,3840,2160,false).tapLimit==24);
    settings.bokehMode=MacroBokehMode::AdaptiveDisk;
    settings.bokehBudget=static_cast<MacroBokehBudget>(255);
    AIVERSE_TEST_CHECK(sanitizeMacroFocusSettings(settings).bokehBudget==MacroBokehBudget::Automatic);
    settings.bokehBudget=MacroBokehBudget::Automatic;
    for(unsigned group=0;group<2;++group){
        float r2=0,sx=0,sy=0;
        for(unsigned j=0;j<12;++j){
            const auto v=macroFocusDiskTap(2*j+group);
            r2+=v[0]*v[0]+v[1]*v[1];sx+=v[0];sy+=v[1];
        }
        AIVERSE_TEST_CHECK(std::abs(r2/12.f-.5f)<.03f&&std::abs(sx/12.f)<.1f&&std::abs(sy/12.f)<.1f);
    }
    for(unsigned n:{24u,48u}){
        float sx=0,sy=0,xx=0,yy=0;
        for(unsigned i=0;i<n;++i){
            const auto v=macroFocusDiskTap(i);
            const float rr=v[0]*v[0]+v[1]*v[1];
            AIVERSE_TEST_CHECK(rr>0.f&&rr<1.f&&std::abs(rr-(float(i%24u)+.5f)/24.f)<1e-5f);
            sx+=v[0];sy+=v[1];xx+=v[0]*v[0];yy+=v[1]*v[1];
        }
        AIVERSE_TEST_CHECK(std::abs(sx/n)<.03f&&std::abs(sy/n)<.03f);
        AIVERSE_TEST_CHECK(std::abs((xx+yy)/n-.5f)<1e-5f&&std::abs(xx-yy)/n<.03f);
    }
    AIVERSE_TEST_CHECK(macroFocusSpotRadius(settings,96,96)==3.f);
    AIVERSE_TEST_CHECK(macroFocusSpotRadius(settings,4,10)==1.f&&macroFocusSpotRadius(settings,2,96)==0.f);
    settings.autofocusSpotPixels=100.f;
    AIVERSE_TEST_CHECK(macroFocusSpotRadius(settings,96,96)==8.f);
    settings.autofocusSpotPixels=std::numeric_limits<float>::quiet_NaN();
    AIVERSE_TEST_CHECK(macroFocusSpotRadius(settings,96,96)==3.f);
    std::array<float,9> spot{};spot.fill(.8f);
    spot[0]=.2f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==.8f);
    spot[3]=.21f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==.21f);
    AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot,false)==.8f);
    spot[4]=.1f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==.1f);
    spot.fill(1.f);spot[0]=.2f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==1.f);
    spot[1]=.25f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==.25f);
    spot[0]=std::numeric_limits<float>::quiet_NaN();spot[2]=-1.f;
    AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==1.f);
    spot[4]=.6f;AIVERSE_TEST_CHECK(macroFocusSpotDepth(spot)==.6f);
    AIVERSE_TEST_CHECK(macroFocusHistoryContinuous(0.)&&macroFocusHistoryContinuous(2.)&&!macroFocusHistoryContinuous(2.01));
    AIVERSE_TEST_CHECK(macroFocusResponseAlpha(0.,.15f)==0.f&&macroFocusResponseAlpha(.1,0.f)==1.f);
    AIVERSE_TEST_CHECK(macroFocusResponseAlpha(3.,.15f)==1.f);
    const float alpha=macroFocusResponseAlpha(.016,.15f);
    AIVERSE_TEST_CHECK(alpha>0.f&&alpha<1.f&&macroFocusResponseAlpha(.032,.15f)>alpha);
    const auto first=filterMacroFocusSample(.01f,4.5f,{},alpha,false);
    const auto farther=filterMacroFocusSample(.04f,18.f,first,alpha,true);
    AIVERSE_TEST_CHECK(farther.filteredDistance>first.filteredDistance&&farther.filteredDistance<farther.rawDistance);
    AIVERSE_TEST_CHECK(farther.radiusCap>4.5f&&farther.radiusCap<18.f);
    AIVERSE_TEST_CHECK(macroFocusProtectionDistance(farther)==.04f&&macroFarDefocus(.04f,macroFocusProtectionDistance(farther),.002f)==0.f);
    const auto closer=filterMacroFocusSample(.005f,2.f,farther,alpha,true);
    AIVERSE_TEST_CHECK(closer.radiusCap==2.f&&macroFocusProtectionDistance(closer)==closer.filteredDistance);
    AIVERSE_TEST_CHECK(filterMacroFocusSample(.04f,18.f,first,alpha,false).filteredDistance==.04f);
    settings.responseSeconds=-1.f;AIVERSE_TEST_CHECK(sanitizeMacroFocusSettings(settings).responseSeconds==0.f);
    frame.projectionY=std::numeric_limits<float>::quiet_NaN();
    AIVERSE_TEST_CHECK(!planMacroFocus(frame,settings,.001f,100.f).valid);
}
static void testProjectedDetail(){
    MaterialProfile p;p.mode=MaterialMode::Granular;p.maxDetail=3;
    p.tileMetresU=p.tileMetresV=.04f;p.maxDisplacementMetres=.00035f;
    p.grain.cellMetres=.001f;p.grain.minDiameter=.00065f;p.grain.maxDiameter=.00095f;
    p.grain.maxHeight=.00035f;p.appearance.strength=.8f;p.appearance.firstScaleMetres=.008f;
    AIVERSE_TEST_CHECK(validMaterialProfile(p));
    const auto ortho=mat4::ortho(-.018f,.018f,-.018f,.018f,.01f,100.f,true);
    const auto scale=[&](int size){return projectedDetailPixelsPerMetre(ortho,mat4::identity(),
        {-.02f,-.02f,-1.f},{.02f,.02f,-1.f},size,size);};
    AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(8),32,32)==0);
    auto sediment=p;sediment.appearance.pattern=AppearancePattern::SedimentDark;
    AIVERSE_TEST_CHECK(projectedDetailMask(sediment,scale(8),32,32)==screenDetailColour);
    AIVERSE_TEST_CHECK(projectedDetailMask(sediment,10.,32,32)==0);
    AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(16),32,32)==screenDetailColour);
    AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(48),32,32)==(screenDetailColour|screenDetailHeight));
    AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(96),32,32)==screenDetailAll);
    AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(8),0,0)==screenDetailHeight);
    // Batch union is independent of member order; a distant leader cannot
    // downgrade a close surface and unknown GPU bounds preserve the cap.
    const auto distant=projectedDetailMask(p,scale(8),32,32);
    const auto close=projectedDetailMask(p,scale(96),32,32);
    AIVERSE_TEST_CHECK((distant|close)==screenDetailAll&&(close|distant)==screenDetailAll);
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(true,true,0,0));
    AIVERSE_TEST_CHECK(!gpuIcbScreenModeAllowed(true,false,0,0));
    AIVERSE_TEST_CHECK(!gpuIcbScreenModeAllowed(true,true,screenDetailGrains,0));
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(true,true,screenDetailColour,1));
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(true,true,screenDetailGrains,2));
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(true,true,screenDetailHeight,3));
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(true,true,screenDetailHeight|screenDetailGrains,4));
    AIVERSE_TEST_CHECK(!gpuIcbScreenModeAllowed(true,true,screenDetailHeight,4));
    AIVERSE_TEST_CHECK(!gpuIcbScreenModeAllowed(false,true,screenDetailAll,4));
    AIVERSE_TEST_CHECK(gpuIcbScreenModeAllowed(false,false,screenDetailAll,0));
    AIVERSE_TEST_CHECK(std::abs(scale(96)/scale(48)-2.)<1e-6);
    const auto perspective=mat4::perspective(1.f,1.f,.01f,100.f,true);
    const auto near=projectedDetailPixelsPerMetre(perspective,mat4::identity(),{-.01f,-.01f,-1.f},{.01f,.01f,-1.f},96,96);
    const auto far=projectedDetailPixelsPerMetre(perspective,mat4::identity(),{-.01f,-.01f,-10.f},{.01f,.01f,-10.f},96,96);
    AIVERSE_TEST_CHECK(std::isfinite(near)&&std::isfinite(far)&&near>9.*far);
    const auto eye=projectedDetailPixelsPerMetre(perspective,mat4::identity(),{-.01f,-.01f,-1.f},{.01f,.01f,1.f},96,96);
    AIVERSE_TEST_CHECK(!std::isfinite(eye)&&projectedDetailMask(p,eye,32,32)==screenDetailAll);
    AIVERSE_TEST_CHECK(!std::isfinite(projectedDetailPixelsPerMetre(ortho,mat4::identity(),{1,1,1},{0,0,0},96,96)));
    p.maxDetail=2;AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(96),32,32)==(screenDetailColour|screenDetailHeight));
    p.maxDetail=1;AIVERSE_TEST_CHECK(projectedDetailMask(p,scale(96),32,32)==screenDetailColour);
    p.mode=MaterialMode::Off;AIVERSE_TEST_CHECK(projectedDetailMask(p,eye,32,32)==0);
    AIVERSE_TEST_CHECK(logicalScreenDetail(0)==0&&logicalScreenDetail(1)==1&&logicalScreenDetail(3)==2&&
           logicalScreenDetail(2)==3&&logicalScreenDetail(4)==3);
}

static void testThinMacroShaderComposition(){
    // Exercise the real paired injection anchors, not isolated snippets.
    using Inject = bool(*)(std::string&,std::string&);
    const Inject modes[]={injectAppearanceShaders,injectAnalyticShaders,
                          injectHeightReliefShaders,injectCompositeReliefShaders};
    for(size_t i=0;i<4;++i){
        std::string g=shaders::kModelFS,m=shaders::kModelMSL;
        AIVERSE_TEST_CHECK(subsurface::injectGlsl(g)&&subsurface::injectMsl(m));
        AIVERSE_TEST_CHECK(modes[i](g,m));
        AIVERSE_TEST_CHECK(injectSedimentSampling(g,m));
        AIVERSE_TEST_CHECK(g.find("textureGrad(t,p,x,y)")!=std::string::npos);
        AIVERSE_TEST_CHECK(m.find("t.sample(smp,p,gradient2d(x,y))")!=std::string::npos);
        AIVERSE_TEST_CHECK(g.find("AiverseSss sss =")!=std::string::npos);
        AIVERSE_TEST_CHECK(m.find("AiverseSss sss =")!=std::string::npos);
        if(i>0){
            AIVERSE_TEST_CHECK(g.find("sssT = m_sss4.y > 1.5 ? textureGrad")!=std::string::npos);
            AIVERSE_TEST_CHECK(m.find("sssT = m.sss4.y > 1.5f ? tex2.sample(s2, macroHit.uv, gradient2d")!=std::string::npos);
            AIVERSE_TEST_CHECK(g.find("gl_FragDepth = macroHit.depth")!=std::string::npos);
            AIVERSE_TEST_CHECK(m.find("fragment MacroAnalyticOut fs_main(")!=std::string::npos);
        }
    }
}

static void testParticleLayoutSpecialization(){
    for(unsigned side : {1u,2u}){
        std::string v=shaders::kModelVS,g=shaders::kModelFS,m=shaders::kModelMSL;
        AIVERSE_TEST_CHECK(injectCompositeReliefShaders(g,m));
        const unsigned native=side==1?10:3;
        auto glVertex=v,glFragment=g;
        AIVERSE_TEST_CHECK(injectParticleMix(v,g,m,side,4,4,native,10));
        AIVERSE_TEST_CHECK(injectParticleMixGlsl(glVertex,glFragment,side,4,4,native,10));
        AIVERSE_TEST_CHECK(glVertex==v&&glFragment==g);
        AIVERSE_TEST_CHECK(g.find("uvec4(macro_keys.xyz,"+std::to_string(native)+"u)")!=std::string::npos);
        AIVERSE_TEST_CHECK(m.find("uint4(macroAppearance.keys.xyz,"+std::to_string(native)+"u)")!=std::string::npos);
        if(side==2){
            AIVERSE_TEST_CHECK(g.find("uvec4(pm_keys.xyz,10u)")!=std::string::npos);
            AIVERSE_TEST_CHECK(m.find("uint4(owner.keys.xyz,10u)")!=std::string::npos);
        }
    }
}

static void testParticleMixImport(){
    const auto load=[](const std::string& fields,const std::string& secondary="{}"){
        std::vector<std::string> warnings;
        return importMaterial(R"({"extras":{"aiverseMacroParticleMix":)"+fields+"}},"+secondary,warnings);
    };
    auto pair=load(R"({"version":1,"material":1,"fraction":0.25,"weightSource":"COLOR_0.a","cellMetres":0.002,"seed":4294967295})");
    AIVERSE_TEST_CHECK(pair&&pair->materials.size()>=2);
    const auto& mix=pair->materials[0].macroParticleMix;
    AIVERSE_TEST_CHECK(mix.material==1&&mix.vertexAlpha&&mix.seed==UINT32_MAX&&mix.fraction==.25f&&near(mix.cellMetres,.002f));
    AIVERSE_TEST_CHECK(pair->materials[0].macro.tileMetresU==1.f&&pair->materials[0].macro.tileMetresV==1.f);
    AIVERSE_TEST_CHECK(mergeStaticPrimitives(*pair,{}).reason=="MACRO surface identity");
    for(const char* fields:{
        R"({"version":1,"material":0})", R"({"version":1,"material":2})",
        R"({"version":2,"material":1})", R"({"version":1,"material":1,"fraction":1.1})",
        R"({"version":1,"material":1,"cellMetres":0})", R"({"version":1,"material":1,"seed":-1})",
        R"({"version":1,"material":1,"weightSource":"invalid"})"}){
        pair=load(fields);
        AIVERSE_TEST_CHECK(pair&&pair->materials[0].macroParticleMix.material==-1);
    }
    for(const char* second:{R"({"alphaMode":"BLEND"})",R"({"extras":{"aiverseMacroParticleMix":{"version":1,"material":0}}})"}){
        pair=load(R"({"version":1,"material":1})",second);
        AIVERSE_TEST_CHECK(pair&&pair->materials[0].macroParticleMix.material==-1);
    }
}
static void testSurfaceGraph(){
    namespace tg=aiverse::render::texture_graph;
    for(auto name:tg::macroMorphNames){
        const auto s=tg::macroMorphSpec(name,Json::object());
        float lo=1.f,hi=0.f;
        for(int y=0;y<32;++y)for(int x=0;x<32;++x){
            const float u=float(x)/32,v=float(y)/32;
            const float a=tg::sampleMacroMorph(s,u,v,256);
            AIVERSE_TEST_CHECK(a>=0&&a<=1&&std::isfinite(a));
            AIVERSE_TEST_CHECK(near(a,tg::sampleMacroMorph(s,u+1,v-1,256),2e-5f));
            lo=std::min(lo,a);hi=std::max(hi,a);
        }
        AIVERSE_TEST_CHECK(hi>lo+.05f);
        AIVERSE_TEST_CHECK(tg::sampleMacroMorph(s,.23f,.27f,8)==0.f);
    }
    AIVERSE_TEST_CHECK(tg::properties("macroHeight")["amplitudeMetres"]["default"].toDouble()>0);
    AIVERSE_TEST_CHECK(tg::properties("macroGrains")["featureMetresU"]["min"].toDouble()>0);
    bool threw=false;
    try{(void)tg::macroMorphSpec("macroGrains",Json::parse(R"({"featureMetresU":0.003})"));}
    catch(const std::invalid_argument&){threw=true;}AIVERSE_TEST_CHECK(threw);
    Json g=Json::parse(R"({"version":1,"size":64,"nodes":[
        {"id":"f","op":"macroFibres","inputs":[],"properties":{"tileMetresU":0.01,"tileMetresV":0.01,"featureMetresU":0.005,"featureMetresV":0.001}},
        {"id":"h","op":"macroHeight","inputs":["f"],"properties":{"amplitudeMetres":0.0004,"reliefBoundMetres":0.001}},
        {"id":"n","op":"normal","inputs":["h"],"properties":{"normalMetric":"physical","tileMetresU":0.01,"tileMetresV":0.01,"reliefBoundMetres":0.001}}
        ],"outputs":{"height":"h","normal":"n"}})");
    const auto p=tg::compile(g);Json profile;std::string error;
    AIVERSE_TEST_CHECK(surfaceGraphProfile(p,profile,&error));
    AIVERSE_TEST_CHECK(profile.getStr("mode")=="normalHeight"&&near(float(profile["tileMetres"][0].toDouble()),.01f));
    const auto images=tg::evaluateMany(p,{p.outputs.at("height"),p.outputs.at("normal")});
    const auto repeated=tg::evaluateMany(p,{p.outputs.at("height"),p.outputs.at("normal")});
    AIVERSE_TEST_CHECK(images.size()==2&&images[0].rgba==repeated[0].rgba&&images[1].rgba==repeated[1].rgba);
    const auto& h=images[0].rgba;const auto& n=images[1].rgba;
    bool relief=false,normal=false;
    for(size_t i=0;i<h.size();i+=4){AIVERSE_TEST_CHECK(h[i]>=127&&h[i]<=179);relief|=h[i]>140;normal|=std::abs(int(n[i])-128)>4||std::abs(int(n[i+1])-128)>4;}
    AIVERSE_TEST_CHECK(relief&&normal);
    for(int y=0;y<64;++y)for(int x=0;x<64;++x){
        const auto height=[&](int a,int b){return float(h[(size_t((b+64)%64)*64+size_t((a+64)%64))*4])/255.f;};
        const float dx=(height(x+1,y)-height(x-1,y))*6.4f,dy=(height(x,y+1)-height(x,y-1))*6.4f;
        const float len=std::sqrt(dx*dx+dy*dy+1);
        const size_t k=(size_t(y)*64+x)*4;
        AIVERSE_TEST_CHECK(std::abs(int(n[k])-int(std::lround((.5f-.5f*dx/len)*255.f)))<=1);
        AIVERSE_TEST_CHECK(std::abs(int(n[k+1])-int(std::lround((.5f-.5f*dy/len)*255.f)))<=1);
    }
    const auto fused=tg::gpu::compile(p,p.outputs.at("normal"),64);
    const auto plan=tg::gpu::plan(p,p.outputs.at("normal"),64);
    const auto materialized=tg::gpu::compileMaterializedNode(p,p.outputs.at("normal"),64);
    AIVERSE_TEST_CHECK(fused.msl.find("mgMorph")!=std::string::npos&&fused.glsl.find("vec2")!=std::string::npos);
    AIVERSE_TEST_CHECK(plan.twoPass&&plan.second.msl.find("float kx=")!=std::string::npos&&
           materialized.msl.find("float kx=")!=std::string::npos);
    MaterialProfile authored;AIVERSE_TEST_CHECK(parseMaterialProfile(profile,0,authored,&error));
    Model m;Material material;material.alpha=AlphaMode::Mask;material.doubleSided=true;material.thinTransmission=.5f;
    AIVERSE_TEST_CHECK(prepareMacroSurfaceGraph(m,material,g,authored,&error));
    AIVERSE_TEST_CHECK(m.images.size()==2&&material.normalTex==1&&material.macro.heightTex==0&&
           material.alpha==AlphaMode::Mask&&material.doubleSided&&material.thinTransmission==.5f);
    const auto hp=macroImagePixels(m.images[0]),np=macroImagePixels(m.images[1]);
    AIVERSE_TEST_CHECK(std::equal(hp.begin(),hp.end(),images[0].rgba.begin(),images[0].rgba.end())&&
           std::equal(np.begin(),np.end(),images[1].rgba.begin(),images[1].rgba.end()));
    AIVERSE_TEST_CHECK(material.macroSurfaceRay&&!surfaceRayMaterialBinding(m,material));
    Material opaque=material;opaque.alpha=AlphaMode::Opaque;opaque.doubleSided=false;opaque.thinTransmission=0;
    const auto binding=surfaceRayMaterialBinding(m,opaque);
    AIVERSE_TEST_CHECK(binding&&binding==material.macroSurfaceRay&&binding->side==64);
    // Source-only command validation: no fake GPU execution. A bounded
    // STRATA receipt uses its indirect buffer, not default CPU fields.
    SelectedOpaqueCommand command;
    command.kind=SelectedOpaqueKind::StrataIndirect;
    command.sourceSlot=0;command.owner=selectedOpaqueOwner(false,0);
    command.pipeline.id=1;command.vertex.id=2;command.index.id=3;command.gpuArguments.id=4;
    command.gpuDrawCount=2;command.gpuStride=sizeof(gfx::DrawIndexedIndirectCommand);
    command.macroMode=3;command.surfaceRay=binding;
    command.surfaceRaySource=std::make_shared<const SurfaceRayShaderSource>(binding->program);
    command.surfaceRayIndexBound=12;
    AIVERSE_TEST_CHECK(command.cpu.instanceCount==1&&validSelectedOpaqueCommand(command));
    auto invalid=command;invalid.surfaceRayIndexBound=0;AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(invalid));
    invalid=command;invalid.surfaceRayIndexBound=11;AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(invalid));
    invalid=command;invalid.surfaceRaySource.reset();AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(invalid));
    invalid=command;invalid.kind=SelectedOpaqueKind::GpuIndirect;invalid.gpuDrawCount=1;
    AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(invalid));
    invalid=command;invalid.gpuOffset=4;AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(invalid));
    auto mdi=command;mdi.kind=SelectedOpaqueKind::CpuMdi;mdi.surfaceRayIndexBound=0;
    mdi.gpuArguments={};mdi.gpuDrawCount=mdi.gpuStride=0;mdi.cpu={6,2,0,0,0};mdi.instanceOrdinal=1;
    AIVERSE_TEST_CHECK(validSelectedOpaqueCommand(mdi));
    mdi.instanceOrdinal=2;AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(mdi));
    auto icb=command;icb.kind=SelectedOpaqueKind::GpuIcb;icb.icbToken=1;icb.gpuDrawCount=1;
    icb.surfaceRayIndexBound=6;icb.icbSourceReplay=true;
    AIVERSE_TEST_CHECK(validSelectedOpaqueCommand(icb));icb.icbSourceReplay=false;AIVERSE_TEST_CHECK(!validSelectedOpaqueCommand(icb));
    auto saved=m.images[0].sharedRgba;
    m.images[0].sharedRgba=std::make_shared<const std::vector<uint8_t>>(*saved);
    AIVERSE_TEST_CHECK(!surfaceRayMaterialBinding(m,opaque)); // same bytes, different immutable generation
    m.images[0].sharedRgba=saved;
    AIVERSE_TEST_CHECK(surfaceRayMaterialBinding(m,opaque)==binding);
    auto changed=opaque;changed.normalScale=.5f;AIVERSE_TEST_CHECK(!surfaceRayMaterialBinding(m,changed));
    changed=opaque;changed.macro.maxDisplacementMetres*=2;AIVERSE_TEST_CHECK(!surfaceRayMaterialBinding(m,changed));
    changed=opaque;changed.macro.heightTex=changed.normalTex;AIVERSE_TEST_CHECK(!surfaceRayMaterialBinding(m,changed));
    changed=opaque;setImportedMaterialImage(changed,&Material::normalTex,changed.normalTex);
    AIVERSE_TEST_CHECK(!changed.macroSurfaceRay&&!surfaceRayMaterialBinding(m,changed));
    AIVERSE_TEST_CHECK(surfaceRayMaterialBinding(m,opaque)==binding);
    auto wrong=authored;wrong.tileMetresU=.02f;Material other;
    AIVERSE_TEST_CHECK(!prepareMacroSurfaceGraph(m,other,g,wrong,&error)&&m.images.size()==2&&other.normalTex<0);
    auto mismatch=g;mismatch.member("nodes").at(2).member("properties").set("reliefBoundMetres",Json::number(.002));
    Json ignored;AIVERSE_TEST_CHECK(!surfaceGraphProfile(tg::compile(mismatch),ignored,&error));
    unsigned templates=0;
    const auto allTemplates=tg::templates();
    for(const auto& row:allTemplates.items())if(row.getStr("name").starts_with("macro_")){
        AIVERSE_TEST_CHECK(surfaceGraphProfile(tg::compile(row["graph"]),ignored,&error));++templates;
    }
    AIVERSE_TEST_CHECK(templates==16);
    Json scatter=Json::object();scatter.set("jitter",Json::number(2.0));
    for(auto op:tg::macroMorphNames){
        bool allowed=op=="macroPores"||op=="macroGrains"||op=="macroFlakes";
        try{AIVERSE_TEST_CHECK(tg::macroMorphSpec(op,scatter).jitter==2.f&&allowed);}
        catch(const std::invalid_argument&){AIVERSE_TEST_CHECK(!allowed);}
    }
    scatter.set("jitter",Json::number(2.01));
    try{(void)tg::macroMorphSpec("macroPores",scatter);AIVERSE_TEST_CHECK(false);}
    catch(const std::invalid_argument&){}
    auto extra=profile;extra.set("surfaceGraph",g);
    Json materialJson=Json::parse(R"({"alphaMode":"MASK","doubleSided":true})");
    Json extras=Json::object();extras.set("aiverseMacro",extra);materialJson.set("extras",std::move(extras));
    std::vector<std::string> warnings;
    auto model=importMaterial(materialJson.dump(-1),warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::NormalHeight&&
           model->materials[0].normalTex>=0&&model->materials[0].alpha==AlphaMode::Mask);
}

// CPU-only oracle. Native depths below are independently produced by
// the two chart-ray traces, not evidence of physical GPU acceptance.
static void testSurfaceRayPlanarReplay(const SurfaceRayProgram& program){
    Model model;MeshDef mesh;
    const auto& metric=program.metric();
    macro_fixture::addQuad(model,mesh,-metric.tileU*.5f,metric.tileU*.5f,
        -metric.tileV*.5f,metric.tileV*.5f,0.f,0);
    model.meshes.push_back(std::move(mesh));
    SurfaceRayPlanarChart chart;
    AIVERSE_TEST_CHECK(certifySurfaceRayPlanarChart(model,0,0,chart)&&chart.indexCount==6);
    auto badChart=chart;
    model.vertices[3].pos.z=.0001f;
    AIVERSE_TEST_CHECK(!certifySurfaceRayPlanarChart(model,0,0,badChart));
    model.vertices[3].pos.z=0.f;
    model.vertices[3].uv.x+=.1f;
    AIVERSE_TEST_CHECK(!certifySurfaceRayPlanarChart(model,0,0,badChart));
    model.vertices[3].uv.x-=.1f;
    model.vertices[3].nrm={0,1,0};
    AIVERSE_TEST_CHECK(!certifySurfaceRayPlanarChart(model,0,0,badChart));
    model.vertices[3].nrm={0,0,1};
    const auto sharedChart=std::make_shared<const SurfaceRayPlanarChart>(chart);
    const auto sharedProgram=std::make_shared<const SurfaceRayProgram>(program);
    auto makeSource=[&](const Camera& cam,uint32_t owner){
        TemporalReceiverSource s;
        s.key={71,1,0,0,0,0,6,false};s.revision=123;s.world=mat4::identity();
        s.owner=owner;s.mode=3;s.historyEligible=false;s.graphCurrentOnly=true;
        auto& p=s.graphHistory;
        p.generation=sharedProgram;p.planarProgram=sharedProgram;p.planarChart=sharedChart;
        p.projection=cam.proj(1.f,true)*cam.view();p.ray=cam.eye();p.featureMetres=program.minFeature();
        p.vertex.id=1;p.index.id=2;p.geometryRevision=3;p.materialRevision=4;
        p.indexCount=6;p.width=96;p.height=96;p.orthographic=false;p.zeroToOne=true;
        return s;
    };
    Camera a;
    a.target={.001f,.0005f,0};a.distance=.01f;a.pitch=0;a.yaw=0;a.ortho=false;
    a.fovY=.3f;a.zNear=.004f;a.zFar=.04f;
    auto b=a;b.target.x+=.000001f;b.target.z+=.0000002f;
    const auto previous=makeSource(a,9),current=makeSource(b,7);
    AIVERSE_TEST_CHECK(sameSurfaceRayPlanarSource(previous,current));
    // Stage 20O2: actual point mapping admission, independent paired
    // uniform layout and a hard, deterministic native-site budget.
    const std::array<TemporalReceiverSource,1> currentTable{{current}},previousTable{{previous}};
    const GraphReceiverMappingContext graph{current.graphHistory.projection,96,96,true};
    ReceiverMotionMappings mappings{};
    uint32_t graphs=0,points=0;
    AIVERSE_TEST_CHECK(buildReceiverMotionMappings(currentTable,previousTable,previous.graphHistory.projection,
        mappings,&graph,&graphs,&points)==1&&graphs==1&&points==1);
    SurfaceRayPlanarResolvePlan plan;
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarResolvePlan(currentTable,previousTable,mappings,96,96,plan));
    AIVERSE_TEST_CHECK(plan.program==sharedProgram.get()&&plan.uniforms.gate.x==7.f&&plan.uniforms.gate.y==9.f&&
        plan.uniforms.gate.w==96.f&&plan.uniforms.metric.z==3.f&&plan.uniforms.metric.w==96.f&&
        plan.sites>0&&plan.sites<=maxSurfaceRayPlanarResolveSites);
    const auto stride=uint32_t(plan.uniforms.gate.z);
    uint32_t scheduled=0;
    for(uint32_t y=0;y<96;++y)for(uint32_t x=0;x<96;++x)
        scheduled+=surfaceRayPlanarResolveSite(x,y,96,96,stride);
    AIVERSE_TEST_CHECK(scheduled==plan.sites&&!surfaceRayPlanarResolveSite(96,0,96,96,stride));
    for(auto extent:std::array<std::array<uint32_t,2>,5>{{{{1,1}},{{96,96}},{{1920,1080}},{{1280,720}},{{1,2049}}}}){
        const auto w=extent[0],h=extent[1],s=surfaceRayPlanarResolveStride(w,h);
        AIVERSE_TEST_CHECK(s&&(uint64_t(w)*h+s-1)/s<=maxSurfaceRayPlanarResolveSites);
    }
    AIVERSE_TEST_CHECK(!surfaceRayPlanarResolveStride(0,96)&&!surfaceRayPlanarResolveStride(3840,2160));
    // Every residue of the rotating row permutation covers disjoint
    // pixels; the union at constant stride covers the entire native extent.
    const auto rotating=makeSurfaceRayPlanarSchedule(12,7,11,0,true);
    AIVERSE_TEST_CHECK(rotating.stride==8&&rotating.phaseCode==1&&rotating.sites==11);
    std::array<unsigned,84> visits{};
    for(uint32_t phase=0;phase<rotating.stride;++phase){
        const auto schedule=makeSurfaceRayPlanarSchedule(12,7,11,phase,true);
        uint32_t count=0;
        for(uint32_t y=0;y<7;++y)for(uint32_t x=0;x<12;++x)
            if(surfaceRayPlanarScheduledSite(x,y,12,7,schedule.stride,schedule.phaseCode)){
                ++count;++visits[y*12+x];
            }
        AIVERSE_TEST_CHECK(count==schedule.sites&&count<=11);
    }
    for(auto count:visits)AIVERSE_TEST_CHECK(count==1);
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarSchedule(0,7,11).stride&&
           !makeSurfaceRayPlanarSchedule(3840,2160,8192).stride&&
           !makeSurfaceRayPlanarSchedule(96,96,8193).stride&&
           !surfaceRayPlanarScheduledSite(0,0,12,7,8,9));
    for(auto cap:{512u,1024u,2048u,4096u,8192u}){
        const auto schedule=makeSurfaceRayPlanarSchedule(1920,1080,cap,47,true);
        AIVERSE_TEST_CHECK(schedule.stride&&schedule.sites<=cap&&schedule.phaseCode<=schedule.stride);
    }
    auto expandedPlan=plan;
    AIVERSE_TEST_CHECK(applySurfaceRayPlanarResolveSchedule(expandedPlan,96,96,8192,1,true)&&
        expandedPlan.sites==4608&&expandedPlan.uniforms.gate.z==2.f&&expandedPlan.uniforms.n.w==2.f&&
        expandedPlan.uniforms.gate.x==plan.uniforms.gate.x&&expandedPlan.program==plan.program);
    AIVERSE_TEST_CHECK(!applySurfaceRayPlanarResolveSchedule(expandedPlan,95,96,8192,1,true));
    SurfaceRayPlanarBudgetGovernor budget,otherBudget;
    AIVERSE_TEST_CHECK(!budget.observe(100,5.,1,1,16.)&&budget.cap==2048);
    AIVERSE_TEST_CHECK(!budget.observe(100,5.,2,2,16.)&&budget.cap==2048);
    for(uint64_t seq=101;seq<=103;++seq)AIVERSE_TEST_CHECK(budget.observe(seq,5.,seq,seq,16.));
    AIVERSE_TEST_CHECK(budget.cap==4096);
    for(uint64_t seq=104;seq<=106;++seq)AIVERSE_TEST_CHECK(budget.observe(seq,5.,seq,seq,16.));
    AIVERSE_TEST_CHECK(budget.cap==8192);
    AIVERSE_TEST_CHECK(!otherBudget.observe(106,5.,106,106,16.)&&otherBudget.cap==2048);
    AIVERSE_TEST_CHECK(budget.observe(107,18.,107,107,16.)&&budget.cap==4096);
    AIVERSE_TEST_CHECK(!budget.observe(107,18.,107,116,16.)&&budget.cap==2048);
    for(uint64_t seq=108;seq<=112;++seq)AIVERSE_TEST_CHECK(budget.observe(seq,18.,seq,seq,16.));
    AIVERSE_TEST_CHECK(budget.cap==512&&!budget.observe(113,5.,113,122,16.)&&budget.cap==512);
    budget.encoded();AIVERSE_TEST_CHECK(budget.ordinal==1);
    AIVERSE_TEST_CHECK(!budget.observe(114,5.,114,114,20.)&&budget.cap==2048&&budget.ordinal==0);
    std::vector<std::string> pairFields;appendSurfaceRayPlanarResolveFields(pairFields);
    AIVERSE_TEST_CHECK(pairFields.size()*16u==sizeof(SurfaceRayPlanarResolveUniforms)&&
        pairFields.front()=="pairGate"&&pairFields.back()=="pairPreviousI3");
    auto badRows=mappings;badRows[0].previousProjection[0]+=.01f;
    SurfaceRayPlanarResolvePlan rejected;
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(currentTable,previousTable,badRows,96,96,rejected));
    badRows=mappings;badRows[1].previousProjection[0]+=.01f;
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(currentTable,previousTable,badRows,96,96,rejected));
    badRows=mappings;badRows[1].owners[0]=1.f;
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(currentTable,previousTable,badRows,96,96,rejected));
    auto staleTable=previousTable;staleTable[0].graphHistory.planarChart.reset();
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(currentTable,staleTable,mappings,96,96,rejected));
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(currentTable,previousTable,mappings,95,96,rejected));
    badRows=mappings;
    AIVERSE_TEST_CHECK(disableSurfaceRayPlanarResolveRow(plan,badRows)&&badRows[0].owners[0]==0.f&&
        badRows[1].previousProjection[0]==0.f);
    // Stage 20O3: both actual projected native jitter phases must agree
    // with frame admission; the selected plan carries explicit route 4.
    auto jitterCurrent=currentTable,jitterPrevious=previousTable;
    const auto applyPhase=[](TemporalReceiverSource& s,float2 phase){
        auto& p=s.graphHistory;p.nativeJitterGrid=true;p.jitterUv=phase;
        p.projection=mat4::translate({2.f*phase.x,2.f*phase.y,0.f})*p.projection;
    };
    const float2 phaseA{.001f,-.001f},phaseB{-.001f,.002f};
    applyPhase(jitterPrevious[0],phaseA);applyPhase(jitterCurrent[0],phaseB);
    GraphReceiverMappingContext jitterGraph{jitterCurrent[0].graphHistory.projection,
        96,96,true,true,phaseB,phaseA};
    ReceiverMotionMappings jitterRows{};
    AIVERSE_TEST_CHECK(buildReceiverMotionMappings(jitterCurrent,jitterPrevious,jitterPrevious[0].graphHistory.projection,
        jitterRows,&jitterGraph,&graphs,&points)==1&&graphs==1&&points==1);
    SurfaceRayPlanarResolvePlan jitterPlan;
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarResolvePlan(jitterCurrent,jitterPrevious,jitterRows,96,96,jitterPlan)&&
        jitterPlan.uniforms.metric.z==4.f&&jitterPlan.uniforms.metric.w==96.f&&jitterPlan.sites==plan.sites);
    AIVERSE_TEST_CHECK(!makeSurfaceRayPlanarResolvePlan(jitterCurrent,previousTable,jitterRows,96,96,rejected));
    auto wrongPhase=jitterGraph;wrongPhase.previousJitterUv=phaseB;
    AIVERSE_TEST_CHECK(!buildReceiverMotionMappings(jitterCurrent,jitterPrevious,jitterPrevious[0].graphHistory.projection,
        jitterRows,&wrongPhase,&graphs,&points)&&!points);
    wrongPhase=jitterGraph;wrongPhase.currentJitterUv={};
    AIVERSE_TEST_CHECK(!buildReceiverMotionMappings(jitterCurrent,jitterPrevious,jitterPrevious[0].graphHistory.projection,
        jitterRows,&wrongPhase,&graphs,&points)&&!points);
    // Stage 20O5: rank certified rows independently of table order.
    // The second row uses the same global schedule, not an additional cap.
    auto c2=current,p2=previous,c3=current,p3=previous;
    c2.key.entity=p2.key.entity=72;c2.owner=8;p2.owner=10;
    c3.key.entity=p3.key.entity=73;c3.owner=6;p3.owner=11;
    c3.world=p3.world=mat4::translate({.03f,0,0}); // off-screen chart
    const std::array<TemporalReceiverSource,3> multiCurrent{{c3,c2,current}},multiPrevious{{p3,p2,previous}};
    ReceiverMotionMappings multiRows{};
    AIVERSE_TEST_CHECK(buildReceiverMotionMappings(multiCurrent,multiPrevious,previous.graphHistory.projection,
        multiRows,&graph,&graphs,&points)==3&&points==3);
    SurfaceRayPlanarResolvePlan firstPlan,otherPlan;
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarResolvePlan(multiCurrent,multiPrevious,multiRows,96,96,firstPlan,0,true));
    AIVERSE_TEST_CHECK(firstPlan.uniforms.gate.x==7.f&&firstPlan.estimatedPixels>0);
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarResolvePlan(multiCurrent,multiPrevious,multiRows,96,96,otherPlan,
        uint32_t(firstPlan.uniforms.gate.x),true)&&otherPlan.uniforms.gate.x==8.f);
    // Ordinary and exact-grid rows never consume a paired slot or get
    // removed by the point-only overflow policy.
    multiRows[6].owners[0]=12.f;multiRows[6].owners[2]=13.f;
    multiRows[7].owners[0]=14.f;multiRows[7].owners[2]=-15.f;
    multiRows[7].previousProjection[3]=1.f;
    AIVERSE_TEST_CHECK(restrictSurfaceRayPlanarPointRows(multiRows,firstPlan,otherPlan)==1);
    AIVERSE_TEST_CHECK(restrictSurfaceRayPlanarPointRows(multiRows,firstPlan,otherPlan)==0&&
        multiRows[6].owners[2]==13.f&&multiRows[7].owners[2]==-15.f);
    auto malformedChart=*current.graphHistory.planarChart;malformedChart.indexCount=9;
    SurfaceRayPlanarReplayView malformedView;
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarReplayView(current,malformedView));
    malformedView.chart=&malformedChart;
    AIVERSE_TEST_CHECK(!surfaceRayPlanarProjectedPixels(malformedView));
    AIVERSE_TEST_CHECK(applySurfaceRayPlanarResolveSchedule(firstPlan,96,96,8192,2,true)&&
        applySurfaceRayPlanarResolveSchedule(otherPlan,96,96,8192,2,true)&&
        firstPlan.sites==otherPlan.sites&&firstPlan.uniforms.n.w==otherPlan.uniforms.n.w);
    std::vector<std::string> dualFields;appendSurfaceRayPlanarResolveFields(dualFields);
    appendSurfaceRayPlanarResolveFields(dualFields,true);
    AIVERSE_TEST_CHECK(dualFields.size()==54&&dualFields[27]=="pair2Gate"&&dualFields.back()=="pair2PreviousI3");
    const auto secondGraph=prisma::macroPlanarSecondGraph(program);
    const auto secondHelpers=prisma::macroPlanarSecondSymbols(prisma::kMacroPlanarResolveHelpers);
    const auto dualBody=prisma::macroPlanarReceiverResolveBody(true);
    AIVERSE_TEST_CHECK(!secondGraph.empty()&&secondGraph.find("mp2_srTrace(")!=std::string::npos&&
        secondGraph.find("struct mp2_SurfaceRayShaderResult")!=std::string::npos&&
        secondGraph.find("float mgFract(")==std::string::npos&&
        secondHelpers.find("mp2_srReintersect(")!=std::string::npos&&
        dualBody.find("else if(graphPointHistory&&receiver.y==pair2Gate.x")!=std::string::npos&&
        dualBody.find("keep=mp2_srPlanarReintersection(")!=std::string::npos&&
        dualBody.find("pair2N.w")!=std::string::npos);
    AIVERSE_TEST_CHECK(prisma::macroPlanarSecondSymbols("srTrace notsrTrace SrPlanarView pairGate otherPairGate",true)==
        "mp2_srTrace notsrTrace mp2_SrPlanarView pair2Gate otherPairGate");
    const auto pairedBody=prisma::macroPlanarReceiverResolveBody();
    const std::string pairedHelpers=prisma::kMacroPlanarResolveHelpers;
    AIVERSE_TEST_CHECK(!pairedBody.empty()&&pairedBody.find("linear%uint(pairGate.z)==0u")!=std::string::npos&&
        pairedBody.find("receiver.w==pairMetric.z")!=std::string::npos&&
        pairedBody.find("slot%stride==uint(pairN.w)-1u")!=std::string::npos&&
        pairedBody.find("nativeGraphSample?nativeGraphPixel:floor(sampleS/inputPx.xy)")!=std::string::npos&&
        pairedBody.find("graphRayHistory?FETCH1(priorStorage)")!=std::string::npos&&
        pairedBody.find("graphRayHistory?FETCH6(priorStorage)")!=std::string::npos&&
        pairedBody.find("keep=srPlanarReintersection(")!=std::string::npos&&
        pairedBody.find("oldReceiver.w!=receiver.w")!=std::string::npos&&
        pairedBody.find("graphPointHistory?0.25:0.98")!=std::string::npos&&
        pairedBody.find("float keep=graphRayHistory")==std::string::npos);
    AIVERSE_TEST_CHECK(pairedHelpers.find("srReintersect(q.chart,q.toward,p.chart,p.toward)")!=std::string::npos&&
        pairedHelpers.find("d.z==actual")!=std::string::npos&&
        pairedHelpers.find("srPlanarRootDepth(b,p,pair.previous,priorDepth")!=std::string::npos);
    SurfaceRayPlanarReplayView cv,pv;
    AIVERSE_TEST_CHECK(makeSurfaceRayPlanarReplayView(current,cv)&&makeSurfaceRayPlanarReplayView(previous,pv));
    SurfaceRayPlanarRasterQuery cq,pq;
    AIVERSE_TEST_CHECK(surfaceRayPlanarRasterQuery(cv,45,48,cq));
    AIVERSE_TEST_CHECK(!surfaceRayPlanarRasterQuery(cv,0,48,pq));
    const auto currentHit=program.trace(cq.query);
    float currentDepth=1.f,previousDepth=1.f;
    AIVERSE_TEST_CHECK(surfaceRayPlanarRootDepth(cv,cq,currentHit,currentDepth));
    SurfaceRayPlanarRasterSample c{45,48,{currentDepth,7,0,3},currentDepth};
    SurfaceRayPointCandidate candidate;
    AIVERSE_TEST_CHECK(surfaceRayPlanarPreviousCandidate(current,previous,c,candidate));
    AIVERSE_TEST_CHECK(surfaceRayPlanarRasterQuery(pv,candidate.x,candidate.y,pq));
    AIVERSE_TEST_CHECK(surfaceRayPlanarRootDepth(pv,pq,program.trace(pq.query),previousDepth));
    SurfaceRayPlanarRasterSample old{candidate.x,candidate.y,{previousDepth,9,0,3},previousDepth};
    SurfaceRayPairResult result;
    AIVERSE_TEST_CHECK(verifySurfaceRayPlanarReintersection(current,previous,c,old,result));
    AIVERSE_TEST_CHECK(result.status()==SurfaceRayPairStatus::Match&&result.match.y+result.match.z<=result.match.w);
    auto wrong=old;wrong.metadata.y=7.f;
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,previous,c,wrong,result));
    wrong=old;++wrong.x;
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,previous,c,wrong,result));
    wrong=old;wrong.metadata.w=2.f;
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,previous,c,wrong,result));
    wrong=old;
    for(int i=0;i<8;++i)wrong.nativeDepth=std::nextafter(wrong.nativeDepth,1.f);
    wrong.metadata.x=wrong.nativeDepth;
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,previous,c,wrong,result));
    auto stale=previous;++stale.graphHistory.geometryRevision;
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,stale,c,old,result));
    stale=previous;stale.graphHistory.planarChart=std::make_shared<const SurfaceRayPlanarChart>(chart);
    AIVERSE_TEST_CHECK(!verifySurfaceRayPlanarReintersection(current,stale,c,old,result));
    // Stage 20P1: independent affine faces on a bent indexed primitive.
    // The native-depth samples in this CPU test are synthetic roots.
    macro_fixture::foldMetricQuad(model,.06f);
    AIVERSE_TEST_CHECK(!certifySurfaceRayPlanarChart(model,0,0,badChart));
    SurfaceRayTrianglePatch patch;
    AIVERSE_TEST_CHECK(certifySurfaceRayTrianglePatch(model,0,0,patch)&&validSurfaceRayTrianglePatch(patch)&&
        patch.faces.size()==2&&dot(patch.faces[0].chart.n,patch.faces[1].chart.n)<.999f);
    auto patchOwner=std::make_shared<const SurfaceRayTrianglePatch>(patch);
    auto foldedCamera=a;foldedCamera.target={0,0,0};
    auto foldedMoved=foldedCamera;foldedMoved.target.x+=.0000005f;
    auto fc=makeSource(foldedMoved,7),fp=makeSource(foldedCamera,9);
    for(auto* s:{&fc,&fp}){s->graphHistory.planarChart.reset();s->graphHistory.trianglePatch=patchOwner;}
    AIVERSE_TEST_CHECK(sameSurfaceRayTriangleSource(fp,fc)&&!validSurfaceRayPlanarSource(fc));
    // Stage 20P2: select the complete immutable patch from an actual
    // admitted point row and verify the shared UBO/schedule layout.
    const std::array<TemporalReceiverSource,1> foldedCurrent{{fc}},foldedPrevious{{fp}};
    const GraphReceiverMappingContext foldedGraph{fc.graphHistory.projection,96,96,true};
    ReceiverMotionMappings foldedRows{};
    AIVERSE_TEST_CHECK(buildReceiverMotionMappings(foldedCurrent,foldedPrevious,fp.graphHistory.projection,
        foldedRows,&foldedGraph,&graphs,&points)==1&&points==1);
    SurfaceRayTriangleResolvePlan trianglePlan;
    AIVERSE_TEST_CHECK(makeSurfaceRayTriangleResolvePlan(foldedCurrent,foldedPrevious,foldedRows,96,96,trianglePlan)&&
        trianglePlan.base.program==sharedProgram.get()&&trianglePlan.base.uniforms.gate.x==7.f&&
        trianglePlan.base.uniforms.gate.y==9.f&&trianglePlan.extra.firstNormals[0].w==2.f&&
        trianglePlan.extra.origin.w==1.f&&trianglePlan.base.sites<=maxSurfaceRayPlanarResolveSites);
    AIVERSE_TEST_CHECK(applySurfaceRayPlanarResolveSchedule(trianglePlan.base,96,96,512,3,true)&&trianglePlan.base.sites<=512);
    auto staleFoldRows=foldedRows;staleFoldRows[1].previousProjection[0]+=.01f;
    SurfaceRayTriangleResolvePlan rejectedTriangle;
    AIVERSE_TEST_CHECK(!makeSurfaceRayTriangleResolvePlan(foldedCurrent,foldedPrevious,staleFoldRows,96,96,rejectedTriangle));
    auto larger=patch;larger.indexCount=9;larger.faces.push_back(larger.faces[1]);
    larger.faces.back().chart.firstIndex+=3u;
    AIVERSE_TEST_CHECK(validSurfaceRayTrianglePatch(larger));
    const auto largerPatch=std::make_shared<const SurfaceRayTrianglePatch>(larger);
    auto lc=fc,lp=fp;
    for(auto* s:{&lc,&lp}){s->key.indexCount=9;s->graphHistory.indexCount=9;s->graphHistory.trianglePatch=largerPatch;}
    const std::array<TemporalReceiverSource,1> largeCurrent{{lc}},largePrevious{{lp}};
    AIVERSE_TEST_CHECK(sameSurfaceRayTriangleSource(lp,lc));
    AIVERSE_TEST_CHECK(!makeSurfaceRayTriangleResolvePlan(largeCurrent,largePrevious,foldedRows,96,96,rejectedTriangle));
    // Stage 20P3: certify a real sixteen-face metric grid, not a
    // truncated patch, and pack the whole chart into the compact ABI.
    Model grid;grid.meshes.emplace_back();
    macro_fixture::makeMetricBentGrid(grid,metric.tileU,metric.tileV,std::min(metric.tileU,metric.tileV)*.4f);
    SurfaceRayTrianglePatch gridPatch;
    AIVERSE_TEST_CHECK(certifySurfaceRayTrianglePatch(grid,0,0,gridPatch)&&gridPatch.faces.size()==16&&
        validSurfaceRayTrianglePatch(gridPatch));
    const auto gridProof=std::make_shared<const SurfaceRayTrianglePatch>(gridPatch);
    auto gc=fc,gp=fp;
    for(auto* s:{&gc,&gp}){s->key.indexCount=48;s->graphHistory.indexCount=48;s->graphHistory.trianglePatch=gridProof;}
    const std::array<TemporalReceiverSource,1> gridCurrent{{gc}},gridPrevious{{gp}};
    AIVERSE_TEST_CHECK(!makeSurfaceRayTriangleResolvePlan(gridCurrent,gridPrevious,foldedRows,96,96,rejectedTriangle));
    SurfaceRayTriangleResolvePlan largePlan;
    AIVERSE_TEST_CHECK(makeSurfaceRayTriangleResolvePlan(gridCurrent,gridPrevious,foldedRows,96,96,largePlan,
        maxSurfaceRayTriangleLargeFaces)&&largePlan.patch==gridProof.get());
    SurfaceRayTriangleLargeExtra packed;
    AIVERSE_TEST_CHECK(packSurfaceRayTriangleLargePatch(largePlan,packed)&&packed.count.x==16.f&&
        packed.faces[15].origin.w==1.f&&packed.faces[15].u.w==gridPatch.faces[15].chart.originUv.x);
    AIVERSE_TEST_CHECK(!packSurfaceRayTriangleLargePatch(trianglePlan,packed));
    auto sparseRows=foldedRows;
    sparseRows[6].owners[0]=12.f;sparseRows[6].owners[2]=13.f;
    sparseRows[9].owners[0]=14.f;sparseRows[9].owners[2]=-15.f;sparseRows[9].previousProjection[3]=1.f;
    SurfaceRayTriangleLargeMappings compact{};
    AIVERSE_TEST_CHECK(compactSurfaceRayTriangleMappings(sparseRows,compact)&&compact[0].owners[0]==7.f&&
        compact[1].previousProjection[0]==foldedRows[1].previousProjection[0]&&
        compact[2].owners[0]==12.f&&compact[3].owners[0]==14.f);
    auto tooMany=sparseRows;
    for(uint32_t i=10;i<15;++i){tooMany[i].owners[0]=float(i+6);tooMany[i].owners[2]=float(i+7);}
    AIVERSE_TEST_CHECK(!compactSurfaceRayTriangleMappings(tooMany,compact)&&compact[0].owners[0]==0.f);
    AIVERSE_TEST_CHECK(surfaceRayTriangleLargeSiteCap(8192,16)==1024&&surfaceRayTriangleLargeSiteCap(2048,16)==1024&&
        surfaceRayTriangleLargeSiteCap(512,16)==512&&!surfaceRayTriangleLargeSiteCap(8192,17));
    for(uint32_t faces=3;faces<=16;++faces)for(auto cap:{512u,1024u,2048u,4096u,8192u}){
        const auto bounded=surfaceRayTriangleLargeSiteCap(cap,faces);
        AIVERSE_TEST_CHECK(bounded<=cap&&18u*faces*bounded<=maxSurfaceRayTriangleCompetitorTests);
    }
    std::vector<std::string> largeFields;
    prisma::appendMacroReceiverFields(largeFields,uint32_t(maxSurfaceRayTriangleLargeMappingRows));
    appendSurfaceRayPlanarResolveFields(largeFields);appendSurfaceRayTriangleLargeFields(largeFields);
    AIVERSE_TEST_CHECK((largeFields.size()+13u)*16u==3856u&&largeFields[39]=="receiverP7_3"&&
        largeFields[67]=="triLargeCount"&&largeFields.back()=="triLarge15_N2");
    const auto largeBody=prisma::macroTriangleLargeReceiverResolveBody();
    const std::string largeHelpers=prisma::kMacroTriangleLargeResolveHelpers;
    AIVERSE_TEST_CHECK(!largeBody.empty()&&largeBody.find("receiverKey7")!=std::string::npos&&
        largeBody.find("receiverKey8")==std::string::npos&&largeBody.find("triFaces[15]=")!=std::string::npos&&
        largeBody.find("keep=srTriangleLargeReintersection(")!=std::string::npos&&
        largeHelpers.find("for(int i=0;i<16;++i)")!=std::string::npos&&
        largeHelpers.find("if(p.face!=q.face)return false")!=std::string::npos&&
        largeHelpers.find("srPlanarQuery(")==std::string::npos);
    // Stage 20P4c: complete actual 128-face metric grid, not duplicated
    // synthetic faces; default legacy capture still rejects this size.
    Model virtualGrid;virtualGrid.meshes.emplace_back();
    macro_fixture::makeMetricBentGrid(virtualGrid,metric.tileU,metric.tileV,std::min(metric.tileU,metric.tileV)*.6f,8,8);
    SurfaceRayTrianglePatch virtualPatch;
    AIVERSE_TEST_CHECK(!certifySurfaceRayTrianglePatch(virtualGrid,0,0,virtualPatch));
    AIVERSE_TEST_CHECK(certifySurfaceRayTrianglePatch(virtualGrid,0,0,virtualPatch,maxSurfaceRayVirtualFaces)&&
        virtualPatch.faces.size()==128);
    SurfaceRayVirtualPage virtualPage;
    AIVERSE_TEST_CHECK(packSurfaceRayVirtualPage(virtualPatch,virtualPage)&&virtualPage.info.x==128.f&&
        virtualPage.info.y==255.f&&virtualPage.info.z==64.f&&virtualPage.info.w==28.f&&
        virtualPage.texels.size()*16u==maxSurfaceRayVirtualPageBytes);
    std::array<uint32_t,128> virtualVisits{};
    for(uint32_t i=0;i<virtualPage.bvh.count;++i){
        const auto& node=virtualPage.bvh.nodes[i];AIVERSE_TEST_CHECK(node.skip>i&&node.skip<=virtualPage.bvh.count);
        if(node.face){AIVERSE_TEST_CHECK(node.face<=128&&node.skip==i+1);++virtualVisits[node.face-1];}
    }
    for(auto count:virtualVisits)AIVERSE_TEST_CHECK(count==1);
    auto invalidVirtual=virtualPatch;invalidVirtual.faces[0].chart.corners[0].x=100.f;
    AIVERSE_TEST_CHECK(!packSurfaceRayVirtualPage(invalidVirtual,virtualPage)&&virtualPage.texels.empty());
    const auto virtualProof=std::make_shared<const SurfaceRayTrianglePatch>(virtualPatch);
    auto vc=fc,vp=fp;
    for(auto* s:{&vc,&vp}){s->key.indexCount=384;s->graphHistory.indexCount=384;s->graphHistory.trianglePatch=virtualProof;}
    const std::array<TemporalReceiverSource,1> virtualCurrent{{vc}},virtualPrevious{{vp}};
    SurfaceRayTriangleResolvePlan virtualPlan;
    AIVERSE_TEST_CHECK(!makeSurfaceRayTriangleResolvePlan(virtualCurrent,virtualPrevious,foldedRows,96,96,virtualPlan,maxSurfaceRayTriangleLargeFaces));
    AIVERSE_TEST_CHECK(makeSurfaceRayTriangleResolvePlan(virtualCurrent,virtualPrevious,foldedRows,96,96,virtualPlan,maxSurfaceRayVirtualFaces)&&
        virtualPlan.patch==virtualProof.get());
    const auto virtualBody=prisma::macroTriangleVirtualReceiverResolveBody();
    const std::string virtualHelpers=prisma::kMacroTriangleVirtualResolveHelpers;
    AIVERSE_TEST_CHECK(!virtualBody.empty()&&virtualBody.find("keep=srVirtualReintersection(ca,cb,tex7,triVirtualInfo")!=std::string::npos&&
        virtualHelpers.find("for(int visit=0;visit<64;++visit)")!=std::string::npos&&
        virtualHelpers.find("++leafVisits>16")!=std::string::npos&&virtualHelpers.find("if(node!=nodes)")!=std::string::npos&&
        virtualHelpers.find("reserve+slack+0.0000001<0.00005")!=std::string::npos&&
        virtualHelpers.find("if(p.face!=q.face)return false")!=std::string::npos);
    std::vector<std::string> triangleFields;appendSurfaceRayPlanarResolveFields(triangleFields);
    appendSurfaceRayTriangleResolveFields(triangleFields);
    AIVERSE_TEST_CHECK(triangleFields.size()==40&&triangleFields[27]=="triFirstN0"&&triangleFields.back()=="triSecondN2");
    const auto triangleBody=prisma::macroTriangleReceiverResolveBody();
    const std::string triangleHelpers=prisma::kMacroTriangleResolveHelpers;
    AIVERSE_TEST_CHECK(!triangleBody.empty()&&triangleBody.find("keep=srTriangleReintersection(")!=std::string::npos&&
        triangleBody.find("keep=srPlanarReintersection(")==std::string::npos&&
        triangleBody.find("graphRayHistory?FETCH6(priorStorage)")!=std::string::npos&&
        triangleHelpers.find("x.x+y.x!=1.0")!=std::string::npos&&
        triangleHelpers.find("if(p.face!=q.face)return false")!=std::string::npos&&
        triangleHelpers.find("q.reserve+hit.normal.w+0.0000001")!=std::string::npos);
    // Stage 20P5b: immutable logical node identity survives an actual
    // sidecar range relocation; never author an exact-grid or approximate
    // history row from it. A different patch owner is not a match.
    auto sc=fc,sp=fp;
    for(auto* s:{&sc,&sp}){
        s->key.strataCluster=true;s->graphHistory.strataPairedOnly=true;
        s->key.modelNamespace=uint64_t(reinterpret_cast<uintptr_t>(s->graphHistory.trianglePatch.get()));
    }
    sc.graphHistory.index.id=31;sc.graphHistory.firstIndex=123;
    sp.graphHistory.index.id=32;sp.graphHistory.firstIndex=567;
    AIVERSE_TEST_CHECK(sameSurfaceRayTriangleSource(sp,sc));
    float2 noGrid;
    AIVERSE_TEST_CHECK(!surfaceRayHistoryPixelShift(sp.graphHistory,sc.graphHistory,sp.world,sc.world,noGrid));
    auto otherCluster=sp;otherCluster.graphHistory.trianglePatch=std::make_shared<const SurfaceRayTrianglePatch>(patch);
    AIVERSE_TEST_CHECK(!sameSurfaceRayTriangleSource(otherCluster,sc));
    AIVERSE_TEST_CHECK(!validSurfaceRayTriangleSource(otherCluster));
    auto wrongInstance=sp;++wrongInstance.key.entity;
    AIVERSE_TEST_CHECK(!sameSurfaceRayTriangleSource(wrongInstance,sc));
    AIVERSE_TEST_CHECK(!sameSurfaceRayHistoryGeneration(fc.graphHistory,sc.graphHistory));
    const std::array<TemporalReceiverSource,1> strataCurrent{{sc}},strataPrevious{{sp}};
    const GraphReceiverMappingContext strataGraph{sc.graphHistory.projection,96,96,true};
    ReceiverMotionMappings strataRows{};
    AIVERSE_TEST_CHECK(buildReceiverMotionMappings(strataCurrent,strataPrevious,sp.graphHistory.projection,
        strataRows,&strataGraph,&graphs,&points)==1&&points==1);
    SurfaceRayTriangleResolvePlan strataPlan;
    AIVERSE_TEST_CHECK(makeSurfaceRayTriangleResolvePlan(strataCurrent,strataPrevious,strataRows,96,96,strataPlan));
    auto deniedRows=strataRows;
    AIVERSE_TEST_CHECK(restrictSurfaceRayStrataPointRows(deniedRows,strataCurrent,{})==1&&deniedRows[0].owners[0]==0.f);
    AIVERSE_TEST_CHECK(restrictSurfaceRayStrataPointRows(strataRows,strataCurrent,strataPlan.base)==0);
    SurfaceRayTriangleReplayView fcv,fpv;
    AIVERSE_TEST_CHECK(makeSurfaceRayTriangleReplayView(fc,fcv)&&makeSurfaceRayTriangleReplayView(fp,fpv));
    std::array<uint32_t,2> hits{};uint32_t rejectedSeam=0;
    for(uint32_t y=4;y<92;y+=3)for(uint32_t x=4;x<92;x+=3){
        SurfaceRayTriangleRasterQuery q,r;
        if(!surfaceRayTriangleRasterQuery(fcv,x,y,q)){++rejectedSeam;continue;}
        float ad=1.f,bd=1.f;
        if(!surfaceRayTriangleRootDepth(fcv,q,program.trace(q.ray.query),x,y,ad))continue;
        SurfaceRayPlanarRasterSample as{x,y,{ad,7,0,3},ad};
        SurfaceRayPointCandidate cp;
        if(!surfaceRayTrianglePreviousCandidate(fc,fp,as,cp)||
           !surfaceRayTriangleRasterQuery(fpv,cp.x,cp.y,r)||
           !surfaceRayTriangleRootDepth(fpv,r,program.trace(r.ray.query),cp.x,cp.y,bd))continue;
        SurfaceRayPlanarRasterSample bs{cp.x,cp.y,{bd,9,0,3},bd};
        SurfaceRayPairResult match;uint32_t face=0;
        if(!verifySurfaceRayTriangleReintersection(fc,fp,as,bs,match,&face))continue;
        AIVERSE_TEST_CHECK(face==q.face&&face==r.face&&face<2);++hits[face];
        auto invalid=bs;invalid.metadata.y=7.f;
        AIVERSE_TEST_CHECK(!verifySurfaceRayTriangleReintersection(fc,fp,as,invalid,match));
        invalid=bs;for(int ulp=0;ulp<8;++ulp)invalid.nativeDepth=std::nextafter(invalid.nativeDepth,1.f);
        invalid.metadata.x=invalid.nativeDepth;
        AIVERSE_TEST_CHECK(!verifySurfaceRayTriangleReintersection(fc,fp,as,invalid,match));
    }
    AIVERSE_TEST_CHECK(hits[0]>0&&hits[1]>0&&rejectedSeam>0);
    // Keep an otherwise certified hit but force the displaced graph UV
    // outside the actual indexed face. It must not be replayed as a seam.
    bool edgeRootChecked=false;
    for(uint32_t y=8;y<88&&!edgeRootChecked;y+=8)for(uint32_t x=8;x<88&&!edgeRootChecked;x+=8){
        SurfaceRayTriangleRasterQuery q;
        if(!surfaceRayTriangleRasterQuery(fcv,x,y,q))continue;
        const auto hit=program.trace(q.ray.query);float d=1.f;
        if(!surfaceRayTriangleRootDepth(fcv,q,hit,x,y,d))continue;
        q.ray.query.chart.x+=2.f;
        AIVERSE_TEST_CHECK(!surfaceRayTriangleRootDepth(fcv,q,hit,x,y,d));
        edgeRootChecked=true;
    }
    AIVERSE_TEST_CHECK(edgeRootChecked);
    auto stalePatch=fp;stalePatch.graphHistory.trianglePatch=std::make_shared<const SurfaceRayTrianglePatch>(patch);
    AIVERSE_TEST_CHECK(!sameSurfaceRayTriangleSource(stalePatch,fc));
    auto overlapping=patch;overlapping.faces[1]=overlapping.faces[0];
    overlapping.faces[1].chart.firstIndex+=3u;
    AIVERSE_TEST_CHECK(validSurfaceRayTrianglePatch(overlapping));
    auto ambiguous=fcv;ambiguous.patch=&overlapping;
    uint32_t unique=0;
    AIVERSE_TEST_CHECK(!surfaceRayTriangleLocate(ambiguous,48,48,unique));
    auto badPatch=patch;badPatch.faces[1].chart.firstIndex=0;
    AIVERSE_TEST_CHECK(!validSurfaceRayTrianglePatch(badPatch));
    model.indices[5]=model.indices[4];
    AIVERSE_TEST_CHECK(!certifySurfaceRayTrianglePatch(model,0,0,badPatch));
    Material material;
    AIVERSE_TEST_CHECK(surfaceRayIdentityUv(material));material.uvOffset.x=.01f;
    AIVERSE_TEST_CHECK(!surfaceRayIdentityUv(material));
}
static void testSurfaceRayProgram(){
    namespace tg=aiverse::render::texture_graph;
    const auto graph=Json::parse(R"({"version":1,"size":64,"nodes":[
        {"id":"g","op":"macroGrains","inputs":[],"properties":{"tileMetresU":0.01,"tileMetresV":0.01,"featureMetresU":0.001,"featureMetresV":0.001,"jitter":0}},
        {"id":"h","op":"macroHeight","inputs":["g"],"properties":{"amplitudeMetres":0.0004,"reliefBoundMetres":0.001}},
        {"id":"n","op":"normal","inputs":["h"],"properties":{"normalMetric":"physical","tileMetresU":0.01,"tileMetresV":0.01,"reliefBoundMetres":0.001}}
    ],"outputs":{"height":"h","normal":"n"}})");
    std::string error;
    const auto p=SurfaceRayProgram::compile(tg::compile(graph),&error);
    AIVERSE_TEST_CHECK(p&&error.empty()&&p->instructions().size()==2&&p->periodU()==10);
    AIVERSE_TEST_CHECK(p->maxMorphFeature()>0&&p->potentiallyVisible(.51/p->maxMorphFeature())&&
           !p->potentiallyVisible(.49/p->maxMorphFeature())&&
           p->potentiallyVisible(std::numeric_limits<double>::infinity()));
    const float feature=p->maxMorphFeature();
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(feature*2,1)==0.f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(feature,1)==0.f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(feature/4,1)==1.f);
    AIVERSE_TEST_CHECK(std::abs(p->presentationBlendWeight(feature/2,1)-.5f)<1e-6f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(feature/4,.6f)==0.f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(feature/4,.8f)==1.f);
    AIVERSE_TEST_CHECK(std::abs(p->presentationBlendWeight(feature/4,.7f)-.5f)<1e-6f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(-1,1)==0.f);
    AIVERSE_TEST_CHECK(p->presentationBlendWeight(std::numeric_limits<float>::infinity(),1)==0.f);
    // Continuous, monotonic transition at fixed physical feature size,
    // with exact zero and one endpoints. No sampled screen noise.
    float previous=0.f;
    for(unsigned i=0;i<=400;++i){
        const float pixels=.01f*float(i);
        const float w=p->presentationBlendWeight(pixels>0?feature/pixels:feature*1e6f,1);
        AIVERSE_TEST_CHECK(w>=previous&&w<=1.f&&w-previous<=.008f);
        previous=w;
    }
    AIVERSE_TEST_CHECK(previous==1.f);
    AIVERSE_TEST_CHECK(surfaceRayBlendDistance(.001f,0.f,0.f)==.001f&&surfaceRayBlendDistance(.001f,0.f,1.f)==0.f);
    AIVERSE_TEST_CHECK(std::abs(surfaceRayBlendDistance(.001f,0.f,.5f)-.0005f)<1e-9f);
    AIVERSE_TEST_CHECK(std::abs(surfaceRayBlendDistance(0.f,.001f,.5f)-.0005f)<1e-9f);
    SurfaceRayQuery query;query.chart={.05f,.05f,0.f,.01f};
    const auto expected=(2.f*p->field({.05f,.05f},{},0.f).value-1.f)*.001f;
    const auto actual=p->trace(query);
    AIVERSE_TEST_CHECK(expected>.0002f&&(actual.status()==SurfaceRayStatus::Hit||actual.status()==SurfaceRayStatus::NearContact));
    AIVERSE_TEST_CHECK(std::abs(actual.hit.x-expected)<1e-6f&&actual.hit.w<1e-6f&&actual.normal.z>.99f);
    auto small=graph;small.set("size",Json::number(int64_t(8)));
    const auto other=SurfaceRayProgram::compile(tg::compile(small));
    AIVERSE_TEST_CHECK(other&&other->field({.05f,.05f},{},0.f).value==p->field({.05f,.05f},{},0.f).value);
    SurfaceRaySourceCache cache;
    auto sourceVariant=cache.acquire(*p);
    AIVERSE_TEST_CHECK(sourceVariant&&other->specializationKey()==p->specializationKey()&&
           cache.acquire(*other)==sourceVariant&&cache.size()==1);
    std::string rasterG=shaders::kModelFS,rasterM=shaders::kModelMSL;
    AIVERSE_TEST_CHECK(injectSurfaceRayModelShaders(rasterG,rasterM,*sourceVariant));
    {
        std::string glOnly=shaders::kModelFS;
        AIVERSE_TEST_CHECK(injectSurfaceRayModelGlsl(glOnly,*sourceVariant));
        AIVERSE_TEST_CHECK(glOnly==rasterG);
    }
    AIVERSE_TEST_CHECK(rasterG.find("gl_FragDepth = macroHit.depth;")!=std::string::npos&&
           rasterM.find("macroDepth = macroHit.depth;")!=std::string::npos&&
           rasterG.find("if(graphRay.hit.y==2.0f)")!=std::string::npos&&
           rasterG.find("macroTraceBakedHeight(")!=std::string::npos&&
           rasterM.find("macroTraceSurfaceGraph(")!=std::string::npos&&
           rasterG.find("if(weight>=1.0f)return graph;")!=std::string::npos&&
           rasterM.find("if(!(weight>0.0f)||!baked.traceComplete")!=std::string::npos&&
           rasterG.find("if(macroHit.surfaceGraphWeight>=1.0f)n=macroHit.normal;")!=std::string::npos&&
           rasterM.find("if(macroHit.surfaceGraphWeight>=1.0f)n=macroHit.normal;")!=std::string::npos&&
           rasterG.find("macroHeightTexel(heightTex")!=std::string::npos);
    // Graph metadata is only tagged in the opt-in native-centre U7 route.
    // Candidate/local tile ABI is unchanged. Generated PRISMA shader must
    // use the disjoint tag and strict native depth, not a tolerant tap.
    std::string nativeV=shaders::kModelVS,nativeG=rasterG,nativeM=rasterM;
    AIVERSE_TEST_CHECK(injectTileModelShaders(nativeV,nativeG,nativeM,TileModelPass::NativeCentre,3));
    AIVERSE_TEST_CHECK(nativeG.find("macroTileOwner.w==1.0 && macroHit.hit")!=std::string::npos&&
           nativeM.find("macroTileState=3.0f")!=std::string::npos&&
           nativeG.find("macroTileOwner.w==2.0 && macroHit.hit")!=std::string::npos&&
           nativeM.find("macroTileState=4.0f")!=std::string::npos);
    const auto receiverBody=prisma::macroReceiverResolveBody();
    const std::string pointHelpers=prisma::kMacroReceiverHelpers;
    AIVERSE_TEST_CHECK(pointHelpers.find("vec4 terms=abs(a*clip.x)+abs(b*clip.y)+abs(c*clip.z)+abs(d)")!=std::string::npos&&
           pointHelpers.find("2.0*(now.w+old.w)+max(cl.w,ch.w)+max(ol.w,oh.w)")!=std::string::npos);
    AIVERSE_TEST_CHECK(!receiverBody.empty()&&receiverBody.find("jitteredFrame?(graphPointHistory&&nativeGraphSample&&receiver.w==4.0")!=std::string::npos&&
           receiverBody.find("macroReceiverDepthAgrees(oldReceiver.x,depth)")!=std::string::npos&&
           receiverBody.find("graphGridHistory?floor(sampleS/inputPx.xy)+prev.xy")!=std::string::npos&&
           receiverBody.find("macroReceiverPointAgrees(")!=std::string::npos&&
           receiverBody.find("macroReceiverDepthAgrees(oldReceiver.x,expected)")!=std::string::npos&&
           receiverBody.find("graphPointHistory?floor(pixel+vec2(0.5))")!=std::string::npos&&
           receiverBody.find("graphPointHistory?prev.xy/prev.w*0.5+0.5")!=std::string::npos&&
           receiverBody.find("macroReceiverNativeJitterPhase(jitter.zw,px.xy)")!=std::string::npos&&
           receiverBody.find("nativeGraphPixel.x==stableGraphPixel.x")!=std::string::npos&&
           receiverBody.find("FETCH0(macroReceiverStoragePixel(nativeGraphPixel")!=std::string::npos&&
           receiverBody.find("FETCH5(macroReceiverStoragePixel(nativeGraphPixel")!=std::string::npos&&
           receiverBody.find("priorStorage=macroReceiverStoragePixel(base,px.xy,px.z)")!=std::string::npos&&
           receiverBody.find("graphRayHistory?FETCH1(priorStorage)")!=std::string::npos&&
           receiverBody.find("graphRayHistory?FETCH6(priorStorage)")!=std::string::npos&&
           prisma::macroReceiverStoreBody().find("receiver.w!=4.0||nativeGraphSample")!=std::string::npos&&
           receiverBody.find("graphPointHistory?0.25:0.98")!=std::string::npos&&
           receiverBody.find("if(graphRayHistory&&(x!=0||y!=0))continue;")!=std::string::npos);
    const auto stableG=rasterG,stableM=rasterM;
    AIVERSE_TEST_CHECK(!injectSurfaceRayModelShaders(rasterG,rasterM,*sourceVariant)&&
           rasterG==stableG&&rasterM==stableM);
    for(size_t i=0;i<maxSurfaceRaySourceVariants*2;++i){
        auto changedGraph=graph;
        changedGraph.member("nodes").at(0).member("properties").set("seed",Json::number(int64_t(100+i)));
        auto variant=SurfaceRayProgram::compile(tg::compile(changedGraph));
        AIVERSE_TEST_CHECK(variant&&variant->specializationKey()!=p->specializationKey());
        (void)cache.acquire(*variant);
        AIVERSE_TEST_CHECK(cache.size()<=maxSurfaceRaySourceVariants&&cache.bytes()<=maxSurfaceRaySourceBytes);
    }
    AIVERSE_TEST_CHECK(cache.acquire(*p)==sourceVariant&&cache.size()>1);
    SurfaceRayRasterBudget budget;budget.reset(20000);
    AIVERSE_TEST_CHECK(budget.charge(100,50,6)&&budget.remainingSites()==10000&&budget.stats.attempts==1);
    AIVERSE_TEST_CHECK(!budget.charge(100,50,9)&&budget.remainingSites()==10000&&budget.stats.budgetRejected==1);
    AIVERSE_TEST_CHECK(!budget.charge(UINT32_MAX,UINT32_MAX,UINT32_MAX)&&budget.remainingSites()==10000);
    AIVERSE_TEST_CHECK(!budget.charge(100,50,7)&&budget.remainingSites()==10000);
    AIVERSE_TEST_CHECK(budget.charge(100,50,6)&&!budget.remainingSites()&&!budget.charge(1,1,3));
    budget.reset(maxSurfaceRayRasterSites*2);AIVERSE_TEST_CHECK(budget.remainingSites()==maxSurfaceRayRasterSites);
    for(uint32_t i=0;i<maxSurfaceRayRasterDraws;++i)AIVERSE_TEST_CHECK(budget.charge(1,1,3));
    AIVERSE_TEST_CHECK(!budget.charge(1,1,3)&&budget.stats.attempts==maxSurfaceRayRasterDraws);
    const std::array<gfx::DrawIndexedIndirectCommand,2> mdi{{{6,3,0,0,0},{9,2,6,0,3}}};
    uint64_t indices=0;AIVERSE_TEST_CHECK(surfaceRayMdiIndexCount(mdi,5,indices)&&indices==36);
    budget.reset(1200);AIVERSE_TEST_CHECK(budget.charge(10,10,indices,5)&&budget.stats.attempts==5&&budget.stats.chargedSites==1200);
    auto malformed=mdi;malformed[1].firstInstance=2;
    AIVERSE_TEST_CHECK(!surfaceRayMdiIndexCount(malformed,5,indices)&&indices==36);
    AIVERSE_TEST_CHECK(!surfaceRayMdiIndexCount(mdi,4,indices)&&indices==36);
    budget.reset(1200);AIVERSE_TEST_CHECK(!budget.charge(10,10,36,65)&&budget.remainingSites()==1200);
    AIVERSE_TEST_CHECK(!budget.charge(UINT32_MAX,UINT32_MAX,UINT64_MAX)&&budget.remainingSites()==1200);
    // Whole-tile ray preflight leaves both counters unchanged. Base is
    // ordinary; exactly native-centre and candidate need graph work.
    budget.reset(10000);
    AIVERSE_TEST_CHECK(budget.admitReplay(100,400,60,10)&&budget.remainingSites()==10000&&budget.remainingMembers()==64);
    AIVERSE_TEST_CHECK(!budget.admitReplay(100,401,60,10)&&budget.stats.replayBudgetRejected==1);
    AIVERSE_TEST_CHECK(!budget.admitReplay(1,1,6,33)&&!budget.admitReplay(UINT64_MAX,1,6,1));
    AIVERSE_TEST_CHECK(!budget.admitReplay(10,10,7,1)&&!budget.admitReplay(10,10,6,0));
    AIVERSE_TEST_CHECK(budget.admitReplay(100,400,0,0)&&budget.remainingSites()==10000);
    AIVERSE_TEST_CHECK(budget.charge(10,10,60,10)&&budget.charge(20,20,60,10)&&!budget.remainingSites());
    budget.reset(10000);
    AIVERSE_TEST_CHECK(budget.admitTemporalReceivers(500,60,10)&&budget.remainingSites()==10000&&budget.remainingMembers()==64);
    AIVERSE_TEST_CHECK(!budget.admitTemporalReceivers(501,60,10)&&budget.stats.temporalReceiverBudgetRejected==1);
    AIVERSE_TEST_CHECK(!budget.admitTemporalReceivers(1,6,65)&&!budget.admitTemporalReceivers(UINT64_MAX,6,1));
    AIVERSE_TEST_CHECK(!budget.admitTemporalReceivers(1,7,1)&&!budget.admitTemporalReceivers(1,6,0));
    AIVERSE_TEST_CHECK(budget.admitTemporalReceivers(0,0,0)&&budget.remainingSites()==10000);
    AIVERSE_TEST_CHECK(budget.charge(20,25,60,10)&&!budget.remainingSites());
    // Completed-scope policy samples below are synthetic CPU oracle
    // inputs, not GPU measurements or device acceptance.
    SurfaceRayBudgetGovernor a,b;
    constexpr uint64_t cap=defaultSurfaceRayRasterSites;
    auto first=a.observe(100,100,cap,1,100,30.,1,1);
    AIVERSE_TEST_CHECK(first.adaptive&&!first.timingFresh&&first.sites==cap);
    AIVERSE_TEST_CHECK(b.observe(100,100,cap,1,50,5.,1,1).sites==cap);
    SurfaceRayBudgetLimits limits;
    for(uint64_t frame=2;frame<=5;++frame)
        limits=a.observe(100,100,cap,frame,99+frame,30.,frame,frame);
    AIVERSE_TEST_CHECK(limits.timingFresh&&limits.tier==ReplayLoadTier::Medium&&limits.sites==cap/2&&limits.memberLimit==32);
    // Same frame and repeated sequence cannot add a pressure sample.
    auto duplicate=a.observe(100,100,cap,5,104,30.,5,5);
    AIVERSE_TEST_CHECK(duplicate.sites==cap/2&&duplicate.sampleSequence==limits.sampleSequence);
    for(uint64_t frame=6;frame<=15;++frame)
        limits=a.observe(100,100,cap,frame,99+frame,30.,frame,frame);
    AIVERSE_TEST_CHECK(limits.tier==ReplayLoadTier::Low&&limits.sites==cap/4&&limits.memberLimit==16);
    const auto stale=a.observe(100,100,cap,16,114,30.,15,30);
    AIVERSE_TEST_CHECK(!stale.timingFresh&&stale.sites==cap/4);
    // A long fast streak can recover but never exceed the authored cap.
    for(uint64_t frame=17;frame<=130;++frame)
        limits=a.observe(100,100,cap,frame,99+frame,5.,frame,frame);
    AIVERSE_TEST_CHECK(limits.sites==cap&&limits.memberLimit==64);
    AIVERSE_TEST_CHECK(b.observe(100,100,cap,130,51,5.,130,130).sites==cap);
    const auto resized=a.observe(200,100,cap,131,230,30.,131,131);
    AIVERSE_TEST_CHECK(!resized.timingFresh&&resized.sites==cap);
    const auto changedCap=a.observe(200,100,cap/2,132,231,30.,132,132);
    AIVERSE_TEST_CHECK(!changedCap.timingFresh&&changedCap.sites==cap/2);
    a.reset();AIVERSE_TEST_CHECK(!a.observe(200,100,cap,133,232,30.,133,133).timingFresh);
    auto excessive=fixedSurfaceRayLimits(maxSurfaceRayRasterSites);excessive.memberLimit=999;
    budget.begin(1000,excessive);
    AIVERSE_TEST_CHECK(budget.stats.limits.requestedSites==1000&&budget.remainingSites()==1000&&budget.remainingMembers()==64);
    auto reduced=fixedSurfaceRayLimits(500);reduced.memberLimit=2;
    budget.begin(1000,reduced);
    AIVERSE_TEST_CHECK(!budget.charge(1,1,9,3)&&budget.remainingSites()==500&&budget.remainingMembers()==2);
    cache.clear();AIVERSE_TEST_CHECK(!cache.size()&&!cache.bytes()&&sourceVariant->key==p->specializationKey());
    const auto same=other->trace(query);
    AIVERSE_TEST_CHECK(same.hit.x==actual.hit.x&&same.hit.y==actual.hit.y);
    // Unresolved features vanish at a real physical footprint, not at a
    // fixed bake resolution. Negative relief retains original coverage.
    query.chart.z=.01f;AIVERSE_TEST_CHECK(p->trace(query).status()==SurfaceRayStatus::Miss);
    query.chart.z=0;query.chart.x+=1;query.chart.y-=1;
    AIVERSE_TEST_CHECK(std::abs(p->trace(query).hit.x-actual.hit.x)<1e-6f);
    auto recessed=graph;
    recessed.member("nodes").at(1).member("properties").set("amplitudeMetres",Json::number(-.0004,12));
    auto negative=SurfaceRayProgram::compile(tg::compile(recessed));
    AIVERSE_TEST_CHECK(negative&&negative->trace(query).status()==SurfaceRayStatus::Miss);
    auto constant=graph;
    auto& constantNode=constant.member("nodes").at(1);
    constantNode.set("op",Json::string("constant"));constantNode.set("inputs",Json::array());
    constantNode.set("properties",Json::parse(R"({"value":0.75})"));
    const auto baseline=SurfaceRayProgram::compile(tg::compile(constant));
    AIVERSE_TEST_CHECK(baseline&&baseline->potentiallyVisible(.001)&&baseline->farPositive());
    AIVERSE_TEST_CHECK(baseline->presentationBlendWeight(100.f,1.f)==1.f);
    AIVERSE_TEST_CHECK(baseline->presentationBlendWeight(100.f,.6f)==0.f);
    query.toward={0,0,-1,0};AIVERSE_TEST_CHECK(p->trace(query).status()==SurfaceRayStatus::Miss);
    query.toward={0,0,2,0};AIVERSE_TEST_CHECK(p->trace(query).status()==SurfaceRayStatus::Invalid);
    query.toward={0,0,1,0};query.chart.w=actual.hit.x*.5f;
    AIVERSE_TEST_CHECK(p->trace(query).status()==SurfaceRayStatus::Miss);
    // A discontinuous threshold is fine in the existing baked graph but
    // cannot be certified by the bounded analytic interval solver.
    auto unsupported=graph;unsupported.member("nodes").at(1).set("op",Json::string("threshold"));
    unsupported.member("nodes").at(1).set("properties",Json::object());
    AIVERSE_TEST_CHECK(!SurfaceRayProgram::compile(tg::compile(unsupported),&error)&&!error.empty());
    MaterialProfile unsupportedProfile;Json fallbackProfile;
    AIVERSE_TEST_CHECK(surfaceGraphProfile(tg::compile(unsupported),fallbackProfile,&error)&&
           parseMaterialProfile(fallbackProfile,0,unsupportedProfile,&error));
    Model fallbackModel;Material fallbackMaterial;
    AIVERSE_TEST_CHECK(prepareMacroSurfaceGraph(fallbackModel,fallbackMaterial,unsupported,unsupportedProfile,&error)&&
           !fallbackMaterial.macroSurfaceRay&&fallbackModel.images.size()==2);
    // Exercise the same interval envelope across all morphological types,
    // including periodic boundaries and narrow pores.
    for(auto name:tg::macroMorphNames){
        const auto s=tg::macroMorphSpec(name,Json::object());
        for(float fade:{.25f,1.f})for(int i=0;i<64;++i){
            const float u=float(i)*.037f-.25f,v=float(i)*.019f-.1f;
            const float2 radius{.0002f,.0003f};
            const float centre=tg::sampleMacroMorphFiltered(s,u,v,fade);
            const float variation=SurfaceRayProgram::morphError(s,radius,fade,centre);
            for(int y=-2;y<=2;++y)for(int x=-2;x<=2;++x){
                const float val=tg::sampleMacroMorphFiltered(s,u+radius.x*x*.5f,v+radius.y*y*.5f,fade);
                AIVERSE_TEST_CHECK(std::abs(val-centre)<=variation+2e-5f);
            }
        }
    }
    const auto all=tg::templates();unsigned accepted=0;
    for(const auto& row:all.items())if(row.getStr("name").starts_with("macro_")){
        const auto recipe=SurfaceRayProgram::compile(tg::compile(row["graph"]));
        AIVERSE_TEST_CHECK(recipe&&recipe->instructions().size()<=maxSurfaceRayInstructions);++accepted;
        const auto field=recipe->field({.234f,.456f},{.0001f,.0002f},0.f);
        AIVERSE_TEST_CHECK(std::isfinite(field.value)&&field.value>=0&&field.value<=1&&field.error>=0&&field.error<=1);
        float lo=1.f,hi=0.f;
        for(int y=0;y<32;++y)for(int x=0;x<32;++x){
            const float u=(x+.375f)/32.f,v=(y+.625f)/32.f;
            auto sample=[&](float a,float b){return recipe->field({a,b},{0.f,0.f},0.f).value;};
            const float h=sample(u,v);
            AIVERSE_TEST_CHECK(std::isfinite(h)&&h>=0.f&&h<=1.f&&sample(u,v)==h);
            AIVERSE_TEST_CHECK(std::abs(sample(u+1.f,v)-h)<1e-4f&&std::abs(sample(u,v-1.f)-h)<1e-4f);
            lo=std::min(lo,h);hi=std::max(hi,h);
        }
        AIVERSE_TEST_CHECK(hi-lo>.01f);
    }
    AIVERSE_TEST_CHECK(accepted==16);
    // Stage 20O: two actual graph intersections, including unwrapped
    // periodic positions and distinct camera-ray directions.
    namespace pairFixture=aiverse::tests::macro_pair_fixture;
    const auto pairProgram=SurfaceRayProgram::compile(tg::compile(pairFixture::constantGraph(graph)));
    AIVERSE_TEST_CHECK(pairProgram);
    testSurfaceRayPlanarReplay(*pairProgram);
    const auto pairQueries=pairFixture::constantQueries(*pairProgram);
    for(size_t i=0;i<pairQueries.size();++i){
        const auto result=reintersectSurfaceRayPair(*pairProgram,pairQueries[i]);
        AIVERSE_TEST_CHECK(result.status()==pairFixture::constantStatuses[i]);
        if(result.status()==SurfaceRayPairStatus::Match)
            AIVERSE_TEST_CHECK(result.match.y+result.match.z<=result.match.w&&
                   result.current.status()==SurfaceRayStatus::Hit&&result.previous.status()==SurfaceRayStatus::Hit);
    }
    const auto crossRay=reintersectSurfaceRayPair(*pairProgram,pairQueries[0]);
    AIVERSE_TEST_CHECK(std::abs(crossRay.current.hit.x-crossRay.previous.hit.x)>1e-6f);
    SurfaceRayPairQuery grainPair;
    AIVERSE_TEST_CHECK(pairFixture::movingGrainPair(*p,grainPair));
    AIVERSE_TEST_CHECK(reintersectSurfaceRayPair(*p,grainPair).status()==SurfaceRayPairStatus::Match);
    grainPair.previous.chart.x+=1.f;
    AIVERSE_TEST_CHECK(reintersectSurfaceRayPair(*p,grainPair).status()!=SurfaceRayPairStatus::Match);
    const auto pairSource=compileSurfaceRayPairCompute(*p,2);
    AIVERSE_TEST_CHECK(pairSource.msl.find("srReintersect(")!=std::string::npos&&
           pairSource.glsl.find("vec3 delta=vec3((b.x-a.x)")!=std::string::npos&&
           pairSource.glsl.find("binding=13")!=std::string::npos&&
           pairSource.msl.find("results[b+4u]=r.match")!=std::string::npos);
    bool pairRefused=false;
    try{(void)compileSurfaceRayPairCompute(*p,maxSurfaceRayPairBatch+1);}
    catch(const std::invalid_argument&){pairRefused=true;}
    AIVERSE_TEST_CHECK(pairRefused);
    const auto source=compileSurfaceRayCompute(*p,7);
    AIVERSE_TEST_CHECK(source.msl.find("srTrace")!=std::string::npos&&source.msl.find("mgMorphField")!=std::string::npos);
    AIVERSE_TEST_CHECK(source.glsl.find("vec2 srField")!=std::string::npos&&source.glsl.find("binding=13")!=std::string::npos);
    AIVERSE_TEST_CHECK(source.msl.find("texture2d")==std::string::npos&&source.glsl.find("sampler2D")==std::string::npos);
    bool refused=false;try{(void)compileSurfaceRayCompute(*p,maxSurfaceRayBatch+1);}catch(const std::invalid_argument&){refused=true;}AIVERSE_TEST_CHECK(refused);
}

int main(){
    testSurfaceRayProgram();
    testSurfaceGraph();
    testParticleMixImport();
    testParticleLayoutSpecialization();
    {
        std::vector<std::string> warnings;
        auto model=importMaterial(R"({"normalTexture":{"index":0},"extras":{"aiverseMacro":{"version":1,"mode":"granular","tileMetres":[0.04,0.04],"heightTexture":{"index":1}}}})",warnings);
        AIVERSE_TEST_CHECK(model&&warnings.empty());
        const auto& m=model->materials[0];
        AIVERSE_TEST_CHECK(m.macro.mode==MaterialMode::Granular&&m.macro.heightTex==1&&m.macroDerivedHeightTex<0);
        NormalHeightTile tile;AIVERSE_TEST_CHECK(prepareMaterialRelief(*model,m,tile)&&tile.explicitHeight);
        AIVERSE_TEST_CHECK(near(tile.heights[0],m.macro.maxDisplacementMetres));
        AnalyticGpuParams u;AIVERSE_TEST_CHECK(packCompositeReliefGpu(m.macro,{0,0,1},true,true,u)&&u.shape[3]<0.f);
        AIVERSE_TEST_CHECK(packHeightReliefGpu(m.macro,{0,0,1},true,true,u)&&u.grain[0]==0.f);
        AIVERSE_TEST_CHECK(!residentNormalReliefRequested(m));
    }
    testProjectedDetail();
    testThinMacroShaderComposition();
    testMacroFocus();
    NormalTileInput in;
    in.width=32;in.height=16;
    in.tileMetresU=.32f;in.tileMetresV=.16f;in.maxDisplacementMetres=.02f;
    auto rgba=flat(in.width,in.height);
    in.normalRgba=rgba;
    NormalHeightTile result;
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result));
    for(auto h:result.heights)AIVERSE_TEST_CHECK(h==0.f);
    AIVERSE_TEST_CHECK(!result.explicitHeight);

    // Nontrivial analytic periodic height, unequal texture dimensions,
    // quantized normal input and metric slope integration.
    constexpr float tau=6.28318530718f;
    double sum=0;
    for(uint32_t y=0;y<in.height;++y)for(uint32_t x=0;x<in.width;++x){
        const float u=tau*(float(x)+.5f)/in.width,v=tau*(float(y)+.5f)/in.height;
        const float sx=.005f*tau/in.tileMetresU*std::cos(u);
        const float sy=.003f*tau/in.tileMetresV*std::cos(v);
        const auto n=normalize(float3{-sx,-sy,1});
        const auto i=(size_t(y)*in.width+x)*4;
        rgba[i]=encode(n.x);rgba[i+1]=encode(n.y);rgba[i+2]=encode(n.z);
    }
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result));
    for(uint32_t y=0;y<in.height;++y)for(uint32_t x=0;x<in.width;++x){
        const float u=tau*(float(x)+.5f)/in.width,v=tau*(float(y)+.5f)/in.height;
        const double expected=.005*std::sin(u)+.003*std::sin(v);
        const double error=result.heights[size_t(y)*in.width+x]-expected;
        sum+=error*error;
    }
    AIVERSE_TEST_CHECK(std::sqrt(sum/result.heights.size())<.0003);
    ReliefSample a,b;
    AIVERSE_TEST_CHECK(sampleNormalHeight(result,{.125f,.25f},a));
    AIVERSE_TEST_CHECK(sampleNormalHeight(result,{-1.875f,2.25f},b));
    AIVERSE_TEST_CHECK(near(a.heightMetres,b.heightMetres)&&near(a.tangentNormal.x,b.tangentNormal.x));
    in.maxDisplacementMetres=.001f;
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result)&&result.appliedHeightScale<1.f);
    for(auto h:result.heights)AIVERSE_TEST_CHECK(std::abs(h)<=.001001f);
    in.normalXY=true;
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result)); // BC5-style decoded XY
    in.normalXY=false;
    in.normalScale=0;
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result));
    for(auto h:result.heights)AIVERSE_TEST_CHECK(h==0);
    in.normalScale=1;

    auto height=flat(in.width,in.height);
    for(size_t i=0;i<height.size();i+=4)height[i]=255;
    in.heightRgba=height;
    AIVERSE_TEST_CHECK(buildNormalHeightTile(in,result)&&result.explicitHeight);
    for(auto h:result.heights)AIVERSE_TEST_CHECK(near(h,in.maxDisplacementMetres));
    const auto old=result.heights;
    in.heightRgba=std::span<const uint8_t>(height.data(),height.size()-1);
    AIVERSE_TEST_CHECK(!buildNormalHeightTile(in,result)&&result.heights==old);
    MaterialProfile granular;granular.mode=MaterialMode::Granular;
    Patch reliefPatch;reliefPatch.surfaceId=11;reliefPatch.sideCells=8;
    AIVERSE_TEST_CHECK(configureGranularPatch(granular,reliefPatch));
    Grain base;AIVERSE_TEST_CHECK(sampleGrain(reliefPatch,1,2,base));
    MaterialGrainSample sample;
    AIVERSE_TEST_CHECK(sampleMaterialGrain(granular,reliefPatch,1,2,result,{.25f,.5f},sample)==GrainSampleStatus::Present);
    AIVERSE_TEST_CHECK(sample.grain.hash==base.hash&&near(sample.grain.localCentre.y,base.localCentre.y+in.maxDisplacementMetres));
    granular.density=0;
    AIVERSE_TEST_CHECK(sampleMaterialGrain(granular,reliefPatch,1,2,result,{.25f,.5f},sample)==GrainSampleStatus::Absent);
    granular.density=1;
    reliefPatch.maxSurfaceDisplacementMetres=0;
    AIVERSE_TEST_CHECK(sampleMaterialGrain(granular,reliefPatch,1,2,result,{.25f,.5f},sample)==GrainSampleStatus::Invalid);

    MaterialProfile p;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[0.3,0.2],"mode":"granular","maxDetail":2,"grain":{"seed":"18446744073709551615"}})"),-1,p));
    AIVERSE_TEST_CHECK(p.mode==MaterialMode::Granular&&p.grain.seed==std::numeric_limits<uint64_t>::max()&&p.maxDetail==2);
    AIVERSE_TEST_CHECK(p.grain.layoutVersion==1);
    MaterialProfile layout;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":2}})"),-1,layout));
    AIVERSE_TEST_CHECK(layout.grain.layoutVersion==2);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":3}})"),-1,layout));
    AIVERSE_TEST_CHECK(layout.grain.layoutVersion==3);
    AIVERSE_TEST_CHECK(layout.grain.microShadowStrength==0.f);
    MaterialProfile packed;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":4}})"),-1,packed));
    AIVERSE_TEST_CHECK(packed.grain.layoutVersion==4);
    MaterialProfile dense,fine;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[0.032,0.032],"grain":{"layoutVersion":5,"cellMetres":0.00016,"minDiameter":0.00024,"maxDiameter":0.00032,"maxHeight":0.00022}})"),-1,dense));
    AIVERSE_TEST_CHECK(dense.grain.layoutVersion==10&&analyticSurfaceEnabled(dense));
    MaterialProfile currentDense;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[0.032,0.032],"grain":{"layoutVersion":10,"cellMetres":0.00016,"minDiameter":0.00024,"maxDiameter":0.00032,"maxHeight":0.00022}})"),-1,currentDense));
    AIVERSE_TEST_CHECK(currentDense.grain==dense.grain);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"normalHeight","tileMetres":[0.007,0.016],"maxDisplacementMetres":0.00004,"fineRelief":{"subdivisionsU":4,"subdivisionsV":2,"amplitudeMetres":0.000005,"twoSided":true}})"),1,fine));
    AIVERSE_TEST_CHECK(fine.fineRelief.twoSided&&fine.fineRelief.subdivisionsU==4&&fine.fineRelief.subdivisionsV==2);
    AnalyticGpuParams fineGpu;
    AIVERSE_TEST_CHECK(packHeightReliefGpu(fine,{0,0,1},true,true,fineGpu)&&fineGpu.grain[1]==4.f&&fineGpu.shape[0]==2.f&&fineGpu.shape[1]==1.f);
    auto invalidFine=fine;invalidFine.fineRelief.amplitudeMetres=fine.maxDisplacementMetres;
    AIVERSE_TEST_CHECK(!validMaterialProfile(invalidFine));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":4,"maxDiameter":0.0006}})"),-1,packed));
    MaterialProfile shaded;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":3,"microShadowStrength":0.65}})"),-1,shaded));
    AIVERSE_TEST_CHECK(shaded.grain.microShadowStrength==.65f);
    for(const char* bad:{"-0.1","1.1","\"0.5\""}){
        const std::string source=std::string(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"microShadowStrength":)")+bad+"}}";
        AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(source),-1,shaded)&&shaded.grain.microShadowStrength==.65f);
    }
    for(const char* invalid:{"0","11","1.5","\"2\""}){
        const std::string source=std::string(R"({"version":1,"mode":"granular","tileMetres":[1,1],"grain":{"layoutVersion":)")+invalid+"}}";
        AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(source),-1,layout)&&layout.grain.layoutVersion==3);
    }
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"mode":"normal","tileMetres":[0,1]})"),-1,p));
    AIVERSE_TEST_CHECK(p.mode==MaterialMode::Granular);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"mode":"normal","tileMetres":[1,1],"maxDetail":2.5})"),-1,p));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"mode":"normalHeight","tileMetres":[1,1]})"),-1,p));

    MaterialProfile appearance;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"strength":0.6,"chroma":0.3,"firstScaleMetres":0.002,"minScaleMetres":0.0000001,"persistence":0.9,"maxOctaves":20,"grainMix":0.8,"grainTint":0.4}})"),-1,appearance));
    AIVERSE_TEST_CHECK(near(appearance.appearance.strength,.6f)&&appearance.appearance.maxOctaves==20);
    AIVERSE_TEST_CHECK(near(appearance.appearance.grainMix,.8f)&&near(appearance.appearance.grainTint,.4f));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"grainMix":-0.1}})"),-1,appearance));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"maxOctaves":25}})"),-1,appearance));
    AIVERSE_TEST_CHECK(appearance.appearance.maxOctaves==20);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"strength":1.1}})"),-1,appearance));

    // Presets expand to existing geometry/appearance routes, never PBR optics.
    for(unsigned i=0;i<=uint8_t(MicrostructurePreset::ClearIceSlab);++i){
        auto kind=static_cast<MicrostructurePreset>(i);
        auto preset=microstructurePreset(kind);
        AIVERSE_TEST_CHECK(validMaterialProfile(preset));
        MicrostructurePreset parsed{};
        AIVERSE_TEST_CHECK(parseMicrostructurePreset(microstructurePresetName(kind),parsed)&&parsed==kind);
        if(preset.mode==MaterialMode::Granular)
            AIVERSE_TEST_CHECK(analyticSurfaceEnabled(preset));
    }
    MaterialProfile wood,metal,glass,sand,legacy;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[0.3,0.2]})"),-1,wood));
    AIVERSE_TEST_CHECK(wood.mode==MaterialMode::Granular&&wood.maxDetail==3&&wood.grain.layoutVersion==5&&wood.appearance.pattern==AppearancePattern::FibresU);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"brushedMetal","tileMetres":[1,1],"appearance":{"pattern":"brushedV","strength":0.2}})"),-1,metal));
    AIVERSE_TEST_CHECK(metal.maxDetail==1&&metal.appearance.pattern==AppearancePattern::BrushedV&&metal.appearance.strength==.2f);
    AIVERSE_TEST_CHECK(metal.appearance.roughnessVariation==.45f&&metal.appearance.anisotropy==.8f);
    MaterialProfile optical;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"maxDetail":1,"appearance":{"strength":0,"roughnessVariation":0.5,"anisotropy":0.8,"pattern":"brushedV"}})"),-1,optical));
    AIVERSE_TEST_CHECK(optical.appearance.strength==0.f&&appearanceEnabled(optical)&&microfacetEnabled(optical));
    AIVERSE_TEST_CHECK(projectedDetailMask(optical,4./optical.appearance.firstScaleMetres,64,64)&screenDetailColour);
    AIVERSE_TEST_CHECK(!(projectedDetailMask(optical,1./optical.appearance.firstScaleMetres,64,64)&screenDetailColour));
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"brushedMetal","tileMetres":[1,1],"appearance":{"strength":0,"roughnessVariation":0.6,"anisotropy":0.7}})"),optical));
    AIVERSE_TEST_CHECK(optical.appearance.roughnessVariation==.6f&&optical.appearance.anisotropy==.7f);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"anisotropy":1.1}})"),-1,optical));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"roughnessVariation":-0.1}})"),-1,optical));
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"mode":"off","appearance":{"anisotropy":"0.5"}})"),optical));
    AIVERSE_TEST_CHECK(optical.appearance.anisotropy==.7f);
    MaterialProfile dielectric;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"maxDetail":1,"appearance":{"strength":0,"dielectricIor":1.31,"diffuseCoupling":0.65}})"),-1,dielectric));
    AIVERSE_TEST_CHECK(appearanceEnabled(dielectric)&&microOpticsEnabled(dielectric)&&!microfacetEnabled(dielectric));
    AIVERSE_TEST_CHECK(projectedDetailMask(dielectric,4./dielectric.appearance.firstScaleMetres,64,64)&screenDetailColour);
    AIVERSE_TEST_CHECK(!(projectedDetailMask(dielectric,1./dielectric.appearance.firstScaleMetres,64,64)&screenDetailColour));
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"frostedGlass","tileMetres":[1,1]})"),dielectric));
    AIVERSE_TEST_CHECK(dielectric.mode==MaterialMode::Normal&&dielectric.maxDetail==1&&dielectric.appearance.dielectricIor==1.5f);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"dielectricIor":0.9}})"),-1,dielectric));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"dielectricIor":2.6}})"),-1,dielectric));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"appearance":{"diffuseCoupling":1.1}})"),-1,dielectric));
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"mode":"off","appearance":{"dielectricIor":"1.31"}})"),dielectric));
    AIVERSE_TEST_CHECK(dielectric.appearance.dielectricIor==1.5f);
    MaterialProfile slab;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"transmission":{"thicknessMetres":0.012,"absorptionR":20}})"),-1,slab));
    AIVERSE_TEST_CHECK(transmissionEnabled(slab)&&!appearanceEnabled(slab)&&slab.maxDetail==1&&slab.transmission.ior==1.5f&&slab.transmission.absorptionR==20.f);
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"clearIceSlab","tileMetres":[1,1]})"),slab));
    AIVERSE_TEST_CHECK(slab.transmission.ior==1.31f&&transmissionEnabled(slab));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"maxDetail":2})"),-1,slab));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"transmission":{"ior":0.9}})"),-1,slab));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"transmission":{"thicknessMetres":1.1}})"),-1,slab));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"transmission":{"absorptionB":-1}})"),-1,slab));
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"transmission":{"unknown":1}})"),slab));
    AIVERSE_TEST_CHECK(slab.transmission.ior==1.31f);
    MaterialProfile coated;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"coating":{"kind":"snow","coverage":0.65,"thicknessMetres":0.005,"scaleMetres":0.01}})"),-1,coated));
    AIVERSE_TEST_CHECK(coated.mode==MaterialMode::Granular&&coated.grain.layoutVersion==5&&
        coatingEnabled(coated)&&coated.coating.kind==CoatingKind::Snow&&coated.coating.coverage==.65f);
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"maxDetail":1,"coating":{"kind":"wet","coverage":0.8,"thicknessMetres":0.0001}})"),coated));
    AIVERSE_TEST_CHECK(appearanceEnabled(coated)&&coatingEnabled(coated)&&coated.appearance.strength==0.f);
    AIVERSE_TEST_CHECK(projectedDetailMask(coated,1.,64,64)&screenDetailColour);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"coating":{"kind":"unknown","coverage":1}})"),-1,coated));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"coating":{"kind":"dust","coverage":1.1}})"),-1,coated));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"coating":{"kind":"snow","thicknessMetres":0.06}})"),-1,coated));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1],"coating":{"kind":"dust","scaleMetres":0.000001}})"),-1,coated));
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"mode":"off","coating":{"kind":"rust","coverage":"0.5"}})"),coated));
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"clearGlassSlab","tileMetres":[1,1],"coating":{"kind":"dust","coverage":1}})"),coated));
    AIVERSE_TEST_CHECK(coated.coating.kind==CoatingKind::Wet);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"glass"})"),-1,glass)&&glass.mode==MaterialMode::Off);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"mode":"off"})"),-1,glass)&&glass.mode==MaterialMode::Off);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","mode":"off"})"),-1,glass)&&glass.mode==MaterialMode::Off);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"sand","tileMetres":[1,1]})"),-1,sand)&&analyticSurfaceEnabled(sand));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"tileMetres":[1,1]})"),-1,legacy)&&legacy.appearance.pattern==AppearancePattern::Isotropic);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"unknown","tileMetres":[1,1]})"),-1,wood));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"appearance":{"pattern":2}})"),-1,wood));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"appearance":{"pattern":"unknown"}})"),-1,wood));
    AIVERSE_TEST_CHECK(wood.appearance.pattern==AppearancePattern::FibresU);
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"appearance":{"pattern":"fibresV"}})"),wood));
    AIVERSE_TEST_CHECK(wood.appearance.pattern==AppearancePattern::FibresV);
    AIVERSE_TEST_CHECK(!validateLibraryMacroProfile(Json::parse(R"({"version":1,"mode":"off","preset":"wood","appearance":{"pattern":"bad"}})"),wood));

    MaterialProfile fibre;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"grain":{"layoutVersion":6}})"),-1,fibre));
    AIVERSE_TEST_CHECK(fibre.grain.layoutVersion==6&&analyticSurfaceEnabled(fibre));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"grain":{"minAspect":0.3}})"),-1,fibre));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"grain":{"maxDiameter":0.002}})"),-1,fibre));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"wood","tileMetres":[1,1],"grain":{"minAspect":0.01}})"),-1,fibre));
    AIVERSE_TEST_CHECK(fibre.grain.layoutVersion==6);
    auto colourless=fibre;colourless.appearance.strength=0;
    const double ppm=3./fibre.grain.maxDiameter;
    AIVERSE_TEST_CHECK(!(projectedDetailMask(colourless,ppm,64,64)&screenDetailGrains));
    AIVERSE_TEST_CHECK(projectedDetailMask(colourless,4./grainMaximumTransverseMetres(fibre.grain),64,64)&screenDetailGrains);

    MaterialProfile pore,snow,packedSnow,frost,ice;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"porousStone","tileMetres":[1,1]})"),-1,pore));
    AIVERSE_TEST_CHECK(pore.grain.layoutVersion==7&&poreLayout(pore.grain.layoutVersion)&&analyticSurfaceEnabled(pore));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"porousConcrete","tileMetres":[1,1]})"),-1,pore)&&pore.grain.layoutVersion==7);
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"leather","tileMetres":[1,1]})"),-1,pore)&&pore.grain.layoutVersion==7);
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"leather","tileMetres":[1,1],"grain":{"maxDiameter":0.001}})"),-1,pore));
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"porousStone","tileMetres":[1,1]})"),pore));
    const auto rimWidth=grainMaximumTransverseMetres(pore.grain);
    AIVERSE_TEST_CHECK(near(rimWidth,pore.grain.maxDiameter*poreRimWidthRatio));
    AIVERSE_TEST_CHECK(!(projectedDetailMask(pore,3./pore.grain.maxDiameter,64,64)&screenDetailGrains));
    AIVERSE_TEST_CHECK(projectedDetailMask(pore,4./rimWidth,64,64)&screenDetailGrains);
    Patch porePatch;porePatch.surfaceId=12;porePatch.sideCells=8;porePatch.profile=pore.grain;
    AIVERSE_TEST_CHECK(validatePatch(porePatch));
    Grain solidProxy;
    AIVERSE_TEST_CHECK(!sampleGrain(porePatch,0,0,solidProxy));
    ViewConfig poreView;poreView.frustumCull=false;
    ViewPlan porePlan;
    AIVERSE_TEST_CHECK(planView(porePatch,poreView,porePlan)&&porePlan.aggregateGrains==64&&porePlan.explicitGrains==0);
    AIVERSE_TEST_CHECK(!configureGranularPatch(pore,porePatch));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"snow","tileMetres":[1,1]})"),-1,snow));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"packedSnow","tileMetres":[1,1]})"),-1,packedSnow));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"frost","tileMetres":[1,1]})"),-1,frost));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"ice"})"),-1,ice));
    AIVERSE_TEST_CHECK(analyticSurfaceEnabled(snow)&&analyticSurfaceEnabled(frost)&&snow.grain.cellMetres>frost.grain.cellMetres);
    AIVERSE_TEST_CHECK(snow.appearance.chroma==0.f&&snow.grain.microShadowStrength<sand.grain.microShadowStrength);
    AIVERSE_TEST_CHECK(packedSnow.mode==MaterialMode::Normal&&packedSnow.maxDetail==2&&!analyticSurfaceEnabled(packedSnow));
    AIVERSE_TEST_CHECK(ice.mode==MaterialMode::Off&&frost.grain.layoutVersion==8);
    AIVERSE_TEST_CHECK(snow.appearance.dielectricIor==1.31f&&frost.appearance.dielectricIor==1.31f&&packedSnow.appearance.diffuseCoupling>0.f);
    MaterialProfile crystals,flakes;
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"iceCrystals","tileMetres":[0.1,0.1]})"),-1,crystals));
    AIVERSE_TEST_CHECK(parseMaterialProfile(Json::parse(R"({"version":1,"preset":"snowflakes","tileMetres":[0.1,0.1]})"),-1,flakes));
    AIVERSE_TEST_CHECK(crystals.grain.layoutVersion==8&&flakes.grain.layoutVersion==9&&
        analyticSurfaceEnabled(crystals)&&analyticSurfaceEnabled(flakes));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"snowflakes","tileMetres":[1,1],"grain":{"minAspect":0.8}})"),-1,flakes));
    AIVERSE_TEST_CHECK(!parseMaterialProfile(Json::parse(R"({"version":1,"preset":"snowflakes","tileMetres":[1,1],"grain":{"maxDiameter":0.003}})"),-1,flakes));
    AIVERSE_TEST_CHECK(validateLibraryMacroProfile(Json::parse(R"({"version":1,"preset":"snowflakes","tileMetres":[1,1]})"),flakes));
    const auto branchWidth=grainMaximumTransverseMetres(flakes.grain);
    AIVERSE_TEST_CHECK(near(branchWidth,flakes.grain.maxDiameter*snowflakeFeatureRatio));
    AIVERSE_TEST_CHECK(!(projectedDetailMask(flakes,3./flakes.grain.maxDiameter,64,64)&screenDetailGrains));
    AIVERSE_TEST_CHECK(projectedDetailMask(flakes,4./branchWidth,64,64)&screenDetailGrains);
    auto crystalPatch=porePatch;crystalPatch.profile=flakes.grain;
    AIVERSE_TEST_CHECK(validatePatch(crystalPatch)&&!sampleGrain(crystalPatch,0,0,solidProxy));
    ViewPlan crystalPlan;
    AIVERSE_TEST_CHECK(planView(crystalPatch,poreView,crystalPlan)&&crystalPlan.aggregateGrains==64&&crystalPlan.explicitGrains==0);
    AIVERSE_TEST_CHECK(!configureGranularPatch(flakes,crystalPatch));

    // Derived RG16 chart: zero is exactly representable and all physical
    // values round trip within half a quantization step.
    const float bound=.002f;
    AIVERSE_TEST_CHECK(encodeDerivedRelief(0,bound)==32768);
    AIVERSE_TEST_CHECK(decodeDerivedRelief(128,0,bound)==0);
    AIVERSE_TEST_CHECK(encodeDerivedRelief(-bound,bound)==1&&encodeDerivedRelief(bound,bound)==65535);
    for(int i=-1000;i<=1000;++i){
        const float h=bound*float(i)/1000.f;
        const auto code=encodeDerivedRelief(h,bound);
        AIVERSE_TEST_CHECK(std::abs(decodeDerivedRelief(uint8_t(code>>8),uint8_t(code),bound)-h)<=bound/32767.f*.501f+1e-10f);
    }

    for(uint32_t code=1;code<=65535;++code){
        const auto h=decodeDerivedRelief(uint8_t(code>>8),uint8_t(code&255),bound);
        AIVERSE_TEST_CHECK(encodeDerivedRelief(h,bound)==code);
    }
    Model bakedModel;
    bakedModel.images.resize(1);
    bakedModel.images[0].width=32;bakedModel.images[0].height=16;
    bakedModel.images[0].rgba=rgba;
    Material baked;baked.normalTex=0;baked.macro.mode=MaterialMode::Normal;
    baked.macro.tileMetresU=.32f;baked.macro.tileMetresV=.16f;
    baked.macro.maxDisplacementMetres=.02f;
    NormalHeightTile reference;
    AIVERSE_TEST_CHECK(prepareMaterialRelief(bakedModel,baked,reference));
    std::string bakeError;
    AIVERSE_TEST_CHECK(prepareNormalReliefImage(bakedModel,baked,&bakeError)&&bakeError.empty());
    AIVERSE_TEST_CHECK(baked.macro.heightTex==-1&&baked.macroDerivedHeightTex==1&&bakedModel.images.size()==2);
    const auto& derived=bakedModel.images[1];
    AIVERSE_TEST_CHECK(derived.nearest&&derived.repeat&&!derived.preserveAlphaCoverage);
    AIVERSE_TEST_CHECK(!derived.textureCache&&!derived.borrowedTexture&&derived.textureKey.empty()&&derived.macroNormalRelief);
    AIVERSE_TEST_CHECK(derivedMacroReliefMatches(derived,bakedModel.images[0],baked));
    for(size_t i=0;i<reference.heights.size();++i)
        AIVERSE_TEST_CHECK(std::abs(decodeDerivedRelief(derived.rgba[i*4],derived.rgba[i*4+1],baked.macro.maxDisplacementMetres)-
               reference.heights[i])<=baked.macro.maxDisplacementMetres/32767.f*.501f+1e-9f);
    // The resident library path uses the identical normal solver and
    // RG16 encoding, but only the generation actually uploaded, not a
    // later decode of the same filename. No real GPU handle is used here.
    {
        Image source;source.name="content/textures/normal.png";
        source.width=32;source.height=16;source.tex={301};
        source.sharedRgba=std::make_shared<const std::vector<uint8_t>>(rgba);
        source.sourcePixelGeneration=source.sharedRgba;
        Image resident;
        AIVERSE_TEST_CHECK(makeResidentNormalReliefImage(source,baked,source.name,resident,&bakeError));
        AIVERSE_TEST_CHECK(resident.rgba==derived.rgba&&derivedMacroReliefMatches(resident,source,baked));
        AIVERSE_TEST_CHECK(!resident.tex.valid()&&!resident.textureCache&&resident.nearest&&resident.repeat);
        const auto saved=resident.rgba;
        AIVERSE_TEST_CHECK(!makeResidentNormalReliefImage(source,baked,"content/textures/other.png",resident,&bakeError));
        source.borrowedTexture=true;
        AIVERSE_TEST_CHECK(!makeResidentNormalReliefImage(source,baked,source.name,resident));
        source.textureLease=std::make_shared<int>(0);
        AIVERSE_TEST_CHECK(makeResidentNormalReliefImage(source,baked,source.name,resident));
        source.gpuCompressed=true;
        AIVERSE_TEST_CHECK(!makeResidentNormalReliefImage(source,baked,source.name,resident));
        source.gpuCompressed=false;
        source.sharedRgba.reset();AIVERSE_TEST_CHECK(source.sourcePixelGeneration.expired());
        AIVERSE_TEST_CHECK(derivedMacroReliefMatches(resident,source,baked));
        // A newly decoded file without proof that these bytes were
        // uploaded must not resurrect the evicted generation.
        source.sharedRgba=std::make_shared<const std::vector<uint8_t>>(rgba);
        AIVERSE_TEST_CHECK(!makeResidentNormalReliefImage(source,baked,source.name,resident,&bakeError));
        AIVERSE_TEST_CHECK(resident.rgba==saved&&!bakeError.empty());
        source.sourcePixelGeneration=source.sharedRgba;
        AIVERSE_TEST_CHECK(!derivedMacroReliefMatches(resident,source,baked));
        AIVERSE_TEST_CHECK(makeResidentNormalReliefImage(source,baked,source.name,resident));
        AIVERSE_TEST_CHECK(derivedMacroReliefMatches(resident,source,baked));
    }
    Material copy=baked;copy.macroDerivedHeightTex=-1;
    AIVERSE_TEST_CHECK(prepareNormalReliefImage(bakedModel,copy)&&copy.macroDerivedHeightTex==1&&bakedModel.images.size()==2);
    copy.normalScale=.5f;
    AIVERSE_TEST_CHECK(prepareNormalReliefImage(bakedModel,copy)&&copy.macroDerivedHeightTex==2&&bakedModel.images.size()==3);
    AIVERSE_TEST_CHECK(!derivedMacroReliefMatches(bakedModel.images[1],bakedModel.images[0],copy));
    auto& normalSource=bakedModel.images[0];
    normalSource.tex={201};bakedModel.images[1].tex={202};
    AIVERSE_TEST_CHECK(resolvedHeightReliefTexture(bakedModel,baked).id==202);
    const auto savedGeneration=normalSource.sourcePixelGeneration;
    normalSource.sharedRgba.reset(); // normal upload can evict CPU pixels
    AIVERSE_TEST_CHECK(normalSource.sourcePixelGeneration.expired());
    AIVERSE_TEST_CHECK(resolvedHeightReliefTexture(bakedModel,baked).id==202);
    normalSource.sharedRgba=std::make_shared<const std::vector<uint8_t>>(rgba);
    normalSource.sourcePixelGeneration=normalSource.sharedRgba;
    AIVERSE_TEST_CHECK(!sameImagePixelGeneration(savedGeneration,normalSource.sourcePixelGeneration));
    AIVERSE_TEST_CHECK(!resolvedHeightReliefTexture(bakedModel,baked).valid());
    normalSource.sourcePixelGeneration=savedGeneration;
    auto stale=baked;stale.macro.maxDisplacementMetres*=.5f;
    AIVERSE_TEST_CHECK(!resolvedHeightReliefTexture(bakedModel,stale).valid());
    stale=baked;setImportedMaterialImage(stale,&Material::normalTex,-1);
    AIVERSE_TEST_CHECK(stale.macroDerivedHeightTex==-1);
    stale=baked;stale.macro.maxDetail=1;
    AIVERSE_TEST_CHECK(!heightReliefMaterialEnabled(stale));
    AIVERSE_TEST_CHECK(!prepareNormalReliefImage(bakedModel,stale,&bakeError)&&!bakeError.empty());
    AIVERSE_TEST_CHECK(bakedModel.findImage(bakedModel.images[1].name)==-1);
    Material badBinding;badBinding.baseTex=1;badBinding.normalTex=1;badBinding.graphTextures[0]=1;
    AIVERSE_TEST_CHECK(!resolveMaterialImage(bakedModel,badBinding,&Material::baseTex));
    AIVERSE_TEST_CHECK(!resolveMaterialImage(bakedModel,badBinding,&Material::normalTex));
    AIVERSE_TEST_CHECK(!resolvedGraphSourceTexture(bakedModel,badBinding,0).valid());

    Model limited;limited.images.resize(1);limited.images[0].width=limited.images[0].height=2;
    limited.images[0].rgba=flat(2,2);
    Material tiny;tiny.normalTex=0;tiny.macro.mode=MaterialMode::Normal;
    for(uint32_t i=0;i<maxDerivedReliefImages;++i){
        tiny.normalScale=float(i)*.1f;
        AIVERSE_TEST_CHECK(prepareNormalReliefImage(limited,tiny));
    }
    tiny.normalScale=4.f;
    AIVERSE_TEST_CHECK(!prepareNormalReliefImage(limited,tiny)&&tiny.macroDerivedHeightTex==-1);
    AIVERSE_TEST_CHECK(limited.images.size()==size_t(maxDerivedReliefImages)+1);

    std::vector<std::string> warnings;
    auto model=importMaterial(R"({"normalTexture":{"index":0},"extras":{"aiverseMacro":{"version":1,"mode":"normal","tileMetres":[0.2,0.2]}}})",warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::Normal);
    AIVERSE_TEST_CHECK(prepareMaterialRelief(*model,model->materials[0],result)&&!result.explicitHeight);
    const auto& importedNormal=model->materials[0];
    AIVERSE_TEST_CHECK(importedNormal.macro.heightTex==-1&&importedNormal.macroDerivedHeightTex>=0);
    const auto& importedRelief=model->images[size_t(importedNormal.macroDerivedHeightTex)];
    AIVERSE_TEST_CHECK(importedRelief.macroNormalRelief&&importedRelief.rgba.size()==16);
    for(size_t i=0;i<importedRelief.rgba.size();i+=4)
        AIVERSE_TEST_CHECK(decodeDerivedRelief(importedRelief.rgba[i],importedRelief.rgba[i+1],
            importedNormal.macro.maxDisplacementMetres)==0);
    model=importMaterial(R"({"normalTexture":{"index":0},"extras":{"aiverseMacro":{"version":1,"mode":"normalHeight","tileMetres":[0.2,0.2],"heightTexture":{"index":1}}}})",warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::NormalHeight);
    AIVERSE_TEST_CHECK(model->materials[0].macroDerivedHeightTex==-1);
    AIVERSE_TEST_CHECK(prepareMaterialRelief(*model,model->materials[0],result)&&result.explicitHeight);
    AIVERSE_TEST_CHECK(near(result.heights[0],model->materials[0].macro.maxDisplacementMetres));
    AIVERSE_TEST_CHECK(mergeStaticPrimitives(*model,{}).reason=="MACRO surface identity");
    model=importMaterial(R"({"normalTexture":{"index":0},"extras":{"aiverseMacro":{"version":1,"mode":"granular","tileMetres":[0.2,0.2]}}})",warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::Granular);
    const auto& importedGrains=model->materials[0];
    AIVERSE_TEST_CHECK(importedGrains.macro.heightTex==-1&&importedGrains.macroDerivedHeightTex>=0);
    AIVERSE_TEST_CHECK(model->images[size_t(importedGrains.macroDerivedHeightTex)].macroNormalRelief);
    AIVERSE_TEST_CHECK(analyticSurfaceEnabled(importedGrains.macro)&&heightReliefMaterialEnabled(importedGrains));

    model=importMaterial(R"({"extras":{"aiverseMacro":{"version":1,"mode":"normal","tileMetres":[0.2,0.2]}}})",warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::Off&&!warnings.empty());
    AIVERSE_TEST_CHECK(!prepareMaterialRelief(*model,model->materials[0],result));
    model=importMaterial(R"({"normalTexture":{"index":0}})",warnings);
    AIVERSE_TEST_CHECK(model&&model->materials[0].macro.mode==MaterialMode::Off);

    Patch patch;patch.surfaceId=1;patch.sideCells=8;
    ViewConfig view;view.frustumCull=false;view.orthographic=true;view.pixelScale=30000;
    ViewPlan plan;
    Material material;material.macro.mode=MaterialMode::Normal;material.macro.maxDetail=1;
    view=materialViewConfig(material,view);
    AIVERSE_TEST_CHECK(view.maxDetail==DetailLevel::Macro1);
    AIVERSE_TEST_CHECK(planView(patch,view,plan)&&plan.regions.size()==1&&plan.regions[0].detailLevel()==DetailLevel::Macro1);
    view.maxDetail=DetailLevel::Macro2;
    AIVERSE_TEST_CHECK(planView(patch,view,plan)&&plan.regions[0].detailLevel()==DetailLevel::Macro2);
    view.maxDetail=DetailLevel::Base;
    AIVERSE_TEST_CHECK(planView(patch,view,plan)&&plan.explicitGrains==0&&plan.aggregateGrains==64);
    return 0;
}
