#include "examples/spectrafx/functional_fire.h"
#include "engine/fx/SpectraFunctionalGpuData.h"
#include "engine/fx/SpectraVolumeRenderShaders.h"
#include "tests/spectrafx_functional_ray_plan_test.h"
#include "tests/spectrafx_functional_ray_bins_test.h"
#include "tests/spectrafx_functional_screen_quality_test.h"
#include "tests/spectrafx_functional_continuous_quality_test.h"
#include "tests/spectrafx_functional_timing_quality_test.h"
#include "tests/spectrafx_functional_filtered_lod_test.h"
#include "tests/spectrafx_functional_spatial_index_test.h"
#include "tests/spectrafx_functional_batch_test.h"
#include "tests/spectrafx_functional_batch_tiles_test.h"
#include "tests/spectrafx_functional_scene_scheduler_test.h"
#include "tests/spectrafx_functional_asset_test.h"
#include "tests/spectrafx_functional_mixed_presentation_test.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <regex>
using namespace aiverse::spectra::functional;
#if defined(AIVERSE_FUNCTIONAL_REPRO_TRACE_ASSERT)
static const char* activeContract="main";
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline,noclone))
#endif
[[noreturn]] static void failAt(int line,const char* expression){
    std::fprintf(stderr,"functional volume assertion: group=%s line=%d expression=%s\n",
                 activeContract,line,expression);
    std::fflush(stderr);
    std::abort();
}
// Header contract suites use the existing function-pointer callback.
static void check(bool b){if(!b)failAt(0,"suite callback");}
#define AIVERSE_FUNCTIONAL_CONTRACT(name) do { activeContract=#name; \
    aiverse::spectra::functional::tests::name(check); } while(false)
// In the main body every assertion retains its expression and unique failure
// argument, including checks on the same line. Do not rely on a shared abort PC.
#define check(...) do { if(!(__VA_ARGS__))failAt(__LINE__,#__VA_ARGS__); } while(false)
#else
static void check(bool b){if(!b)std::abort();}
#endif
// Metal rejects a kernel local that redeclares a kernel parameter (GLSL
// silently shadows the global buffer instead). Regression for the Mac capture
// where the functional + gas hybrid pipeline never compiled on Metal because
// the ray-bin local was named like the hybrid masks buffer.
static bool kernelLocalsAvoidParameters(const std::string& source,const char* label){
    const auto define=source.find("#define KERNEL_BEGIN ");
    const auto open=source.find('(',define),close=source.find(") {",define);
    const auto body=source.find("\nKERNEL_BEGIN");
    if(define==std::string::npos||open==std::string::npos||close==std::string::npos||body==std::string::npos)return false;
    const std::string params=source.substr(open+1,close-open-1),kernel=source.substr(body);
    static const std::regex name(R"(([A-Za-z_][A-Za-z0-9_]*)\s*\[\[)");
    bool ok=true;
    for(std::sregex_iterator it(params.begin(),params.end(),name),end;it!=end;++it){
        const std::string param=(*it)[1];
        const std::regex local("\\b(?:const\\s+)?(?:u?int[234]?|float[234]?|bool|MediumField)\\s+(?:[A-Za-z_][A-Za-z0-9_]*\\s*(?:=[^,;]*)?,\\s*)*"+param+"\\s*[=;,]");
        if(std::regex_search(kernel,local)){std::fprintf(stderr,"%s kernel local redeclares parameter '%s'\n",label,param.c_str());ok=false;}
    }
    return ok;
}
int main(){
#if defined(AIVERSE_FUNCTIONAL_REPRO_TRACE_ASSERT)
    AIVERSE_FUNCTIONAL_CONTRACT(rayPlanContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(rayBinContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(screenQualityContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(continuousQualityContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(timingQualityContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(filteredLodContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(spatialIndexContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(batchContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(batchTileContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(sceneSchedulerContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(functionalAssetContracts);
    AIVERSE_FUNCTIONAL_CONTRACT(mixedPresentationContracts);
    activeContract="main";
#else
    aiverse::spectra::functional::tests::rayPlanContracts(check);
    aiverse::spectra::functional::tests::rayBinContracts(check);
    aiverse::spectra::functional::tests::screenQualityContracts(check);
    aiverse::spectra::functional::tests::continuousQualityContracts(check);
    aiverse::spectra::functional::tests::timingQualityContracts(check);
    aiverse::spectra::functional::tests::filteredLodContracts(check);
    aiverse::spectra::functional::tests::spatialIndexContracts(check);
    aiverse::spectra::functional::tests::batchContracts(check);
    aiverse::spectra::functional::tests::batchTileContracts(check);
    aiverse::spectra::functional::tests::sceneSchedulerContracts(check);
    aiverse::spectra::functional::tests::functionalAssetContracts(check);
    aiverse::spectra::functional::tests::mixedPresentationContracts(check);
#endif
    Definition d; Part p; p.center={0,0,0};p.radius={1,1,1};
    p.start=1;p.duration=2;p.period=3;p.density=2;p.temperature=3;p.emission={4,2,1};
    p.strength={0,1,0,.5f};d.parts[d.count++]=p;
    Field f; Sample s;
#if defined(AIVERSE_FUNCTIONAL_REPRO_ORIGINAL_ASSERT)
    // Keep the reported expression and layout available for native ARM64
    // reproduction, since diagnostic output can mask the failure.
#if defined(AIVERSE_FUNCTIONAL_REPRO_SPLIT_ASSERT)
    // Keep the original conditions; distinct source lines make the optimized
    // abort location distinguish compile failure from sampling/density.
    check(f.compile(d));
    check(f.sample({},0,0,s)&&s.density==0);
#else
    check(f.compile(d));check(f.sample({},0,0,s)&&s.density==0);
#endif
#else
    // Separate the reported ARM64 GCC Release failure (#340) into stages.
    // No tolerance is appropriate for a temporally inactive part.
    if(!f.compile(d)){std::fputs("functional volume: initial compile failed\n",stderr);std::abort();}
    if(!f.sample({},0,0,s)){std::fputs("functional volume: pre-start sample failed\n",stderr);std::abort();}
    if(s.density!=0){std::fprintf(stderr,"functional volume: pre-start density %.9g (expected zero)\n",double(s.density));std::abort();}
#endif
    check(f.sample({},2,0,s)&&std::abs(s.density-2)<1e-5f);
    check(f.sample({},5,0,s)&&std::abs(s.density-2)<1e-5f);
    check(f.sample({},3.5f,0,s)&&s.density==0);
    check(f.sample({5,0,0},2,0,s)&&s.density==0);
    d.parts[0].radius.x=0;check(!f.compile(d));check(f.sample({},2,0,s)&&s.density==2);
    aiverse::spectra::volume::RayResult ray;
    check(f.march({0,0,-2},{0,0,1},0,4,2,0,32,1,ray)&&ray.alpha>0&&ray.alpha<1&&ray.radiance.x>0);
    check(f.march({0,0,-2},{0,0,1},0,1,2,0,32,1,ray)&&ray.alpha==0);
    check(f.compile(examples::fire()));
    Sample a,b;check(f.sample({0,.2f,0},2.1f,3,a));check(f.sample({0,.2f,0},.2f,0,b));
    check(f.sample({0,.2f,0},2.1f,3,b)&&a.density==b.density&&a.emission.x==b.emission.x);
    check(a.emission.x>0&&std::isfinite(a.temperature));
    check(!f.sample({},0,4,s));
    Definition masked;
    Part hot;hot.duration=10;hot.strength={1,1,1,.5f};hot.density=1;
    masked.parts[masked.count++]=hot;
    Mask cut;cut.radius={.5f,.5f,.5f};cut.invert=true;cut.start=1;
    cut.duration=2;cut.period=0;cut.feather=0;
    masked.masks[masked.maskCount++]=cut;masked.globalMaskBits=1;
    check(f.compile(masked));
    check(f.sample({},0,0,s)&&s.density==1);
    check(f.sample({},1.5f,0,s)&&s.density==0);
    check(f.sample({},3,0,s)&&s.density==1);
    masked.globalMaskBits=0;masked.parts[0].maskBits=1;
    check(f.compile(masked)&&f.sample({},2,0,s)&&s.density==0);
    masked.parts[0].maskBits=2;check(!f.compile(masked));
    Definition column;Part sheet;sheet.shape=PartShape::TaperedColumn;
    sheet.duration=4;sheet.strength={1,1,1,.5f};
    sheet.density=1;sheet.temperature=10;sheet.taper=.8f;
    sheet.thermalKelvin=2400;sheet.thermalGain=8;sheet.cooling=.75f;
    column.parts[column.count++]=sheet;
    check(f.compile(column));
    Sample bottom,top;
    check(f.sample({0,-.4f,0},1,0,bottom)&&f.sample({0,.4f,0},1,0,top));
    check(bottom.temperature>top.temperature&&bottom.emission.x>top.emission.x);
    check(f.sample({.5f,-.4f,0},1,0,s)&&s.density>0);
    check(f.sample({.5f,.4f,0},1,0,s)&&s.density==0);
    column.parts[0].taper=1;check(!f.compile(column));
    check(f.sample({0,0,0},1,0,s)&&s.emission.x>0);
    check(thermalTint(2400).y>thermalTint(1000).y);
    SheetShape flat;flat.folds=0;flat.breakup=0;flat.thickness=.1f;
    check(flat.valid());
    check(sheetSupport(0,0,0,1,0,.7f,flat,0)>.5f);
    check(sheetSupport(0,0,.5f,1,0,.7f,flat,0)==0);
    check(sheetSupport(0,1,0,1,0,.7f,flat,0)==0);
    flat.yaw=1.5707963f;
    check(sheetSupport(.5f,0,0,1,0,.7f,flat,0)==0);
    check(sheetSupport(0,0,.4f,1,0,.7f,flat,0)>0);
    flat.thickness=0;check(!flat.valid());
    check(std::abs(sheetNoise(-1.25f,2.7f,3.8f)-.649325f)<1e-4f);   // golden: stable noise across builds
    check(f.compile(examples::fire()));
    Lighting light;
    light.pointPosition={0,1,0};light.pointColor={1,1,1};
    light.pointIntensity=2;light.pointRadius=3;light.shadowSteps=8;
    check(light.valid());
    const auto unshadowed=scatteringSource(light,{0,0,0},{0,0,1},1,2,[](float3){return 0.f;});
    const auto shadowed=scatteringSource(light,{0,0,0},{0,0,1},1,2,[](float3){return 1.f;});
    check(unshadowed.x>shadowed.x&&shadowed.x>0);
    check(scatteringSource(light,{0,0,0},{0,0,1},0,2,[](float3){return 1.f;}).x==0);
    check(f.march({0,.5f,-2},{0,0,1},0,4,2,1,64,2,ray,light));
    check(std::isfinite(ray.radiance.x)&&ray.radiance.x>=0);
    light.shadowSteps=17;
    check(!f.march({0,.5f,-2},{0,0,1},0,4,2,1,64,2,ray,light));
    Definition packed;
    packed.origin={2,3,4};packed.scale=2;packed.drift={.1f,0,0};
    Part timed;timed.start=1;timed.duration=2;timed.period=3;
    timed.radius={.5f,.5f,.5f};timed.center={1,0,0};
    timed.drift={0,1,0};timed.strength={0,1,0,.5f};timed.maskBits=1;
    packed.parts[packed.count++]=timed;
    Mask moving;moving.drift={0,1,0};moving.invert=true;
    packed.masks[packed.maskCount++]=moving;
    GpuProgram program;
    check(compileGpuProgram(packed,0,0,program)&&program.count==0);
    check(compileGpuProgram(packed,2,0,program)&&program.count==1&&program.maskCount==1);
    check(std::abs(program.parts[0].centerShape.x-4.2f)<1e-5f);
    check(program.parts[0].centerShape.y==5&&program.parts[0].radiusStrength.x==1);
    check(program.parts[0].flags.x==1&&program.masks[0].controls.y==1);
    check(program.lo.y==4&&program.hi.y==6);
    check(program.parts[0].flags.y==1&&program.parts[0].flags.z==1&&program.minFeature==1);
    check(compileGpuProgram(packed,3.5f,0,program)&&program.count==0);
    packed.globalMaskBits=1;
    check(compileGpuProgram(packed,2,0,program)&&program.parts[0].flags.x==0);
    packed.parts[0].minDetail=2;
    check(compileGpuProgram(packed,2,1,program)&&program.count==0);
    check(compileGpuProgram(packed,2,2,program)&&program.count==1);
    check(compileGpuProgram(examples::fire(),2,3,program)&&program.count>0);
    // Compare the conservative packed bounds with the actual CPU sheet support,
    // including rotation, maximum folds, thickness and all detail tiers.
    Definition wide;Part front;
    front.shape=PartShape::Sheet;front.duration=4;front.strength={1,1,1,.5f};
    front.radius={.3f,.6f,.2f};front.sheet={.73f,.8f,.8f,1.f,4.f};
    wide.parts[wide.count++]=front;
    for(uint32_t tier=0;tier<=3;++tier){
        check(compileGpuProgram(wide,1,tier,program)&&program.count==1);
        const auto bounds=program.parts[0].flags;
        check(bounds.y>0&&bounds.y<3&&bounds.z>0&&bounds.z<3);
        check(std::abs(program.minFeature-.028f)<1e-5f);
        for(int y=-9;y<=9;y+=3)for(int z=-29;z<=29;++z)for(int x=-29;x<=29;++x){
            const float xx=.1f*float(x),yy=.1f*float(y),zz=.1f*float(z);
            if(sheetSupport(xx,yy,zz,1,0,front.taper,front.sheet,tier)>0)
                check(std::abs(xx)<bounds.y&&std::abs(zz)<bounds.z);
        }
    }
    using namespace aiverse::spectra::volume::render_shaders;
    check(kFunctionalMetalSource.find("device const float4* cells [[buffer(0)]]")!=std::string::npos);
    check(kFunctionalGLSLSource.find("float4 cells[];")!=std::string::npos);
    check(kFunctionalGLSLSource.find("MediumField functionalAt(float3 p,float3 maskPos FIELD_ARG){")!=std::string::npos);
    check(kGLSLSource.find("Cell cells[];")!=std::string::npos);
    check(kFunctionalGLSLSource.find("volumeUpper(u.domain,n FIELD_PASS)")!=std::string::npos);
    check(kFunctionalMetalSource.find("abs(n.x)>=flags.y")!=std::string::npos);
    HybridSettings hybrid;
    check(hybrid.valid());
    hybrid.heatCoupling=1.1f;check(!hybrid.valid());hybrid.heatCoupling=1;
    hybrid.flowSeconds=-.1f;check(!hybrid.valid());hybrid.flowSeconds=.07f;
    hybrid.maxFlowOffset=2.1f;check(!hybrid.valid());hybrid.maxFlowOffset=.16f;
    hybrid.gasDensity=0;hybrid.gasEmission=0;check(hybrid.valid());
    check(kHybridMetalSource.find("device const float4* parts [[buffer(2)]]")!=std::string::npos);
    check(kHybridMetalSource.find("device const float4* masks [[buffer(3)]]")!=std::string::npos);
    check(kernelLocalsAvoidParameters(kHybridMetalSource,"hybrid Metal")&&
          kernelLocalsAvoidParameters(kFunctionalMetalSource,"functional Metal")&&
          kernelLocalsAvoidParameters(kBatchMetalSource,"batch Metal")&&
          kernelLocalsAvoidParameters(kMetalSource,"gas Metal"));
    check(kHybridGLSLSource.find("binding=14) readonly buffer Parts")!=std::string::npos);
    check(kHybridGLSLSource.find("binding=15) readonly buffer Masks")!=std::string::npos);
    check(kHybridGLSLSource.find("#define PART_BASE 10u")!=std::string::npos);
    check(kHybridGLSLSource.find("functionalAt(p-offset,p FIELD_PASS)")!=std::string::npos);
    check(kHybridGLSLSource.find("maskWeight(maskPos")!=std::string::npos);
    check(reactionHeat(.8f,0,0)==.8f);
    check(std::abs(reactionHeat(.8f,1,.6f)-.8f)<1e-6f);
    check(reactionHeat(.8f,.1f,.6f)<reactionHeat(.8f,.9f,.6f));
    for(unsigned tier=0;tier<=3;++tier)
        for(int x=-12;x<=12;++x)for(int y=-12;y<=12;++y)for(int z=-12;z<=12;++z){
            const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
            const float base=std::max(0.f,1-xx*xx-yy*yy-zz*zz);
            const float s=billowSupport(xx,yy,zz,2,17,.92f,tier);
            check(std::isfinite(s)&&s>=0&&s<=base+1e-6f);
            check(std::abs(billowSupport(xx,yy,zz,2,17,0,tier)-base)<1e-6f);
        }
    Definition optical;Part hotOptical;hotOptical.reactionContrast=.6f;
    optical.parts[optical.count++]=hotOptical;
    check(compileGpuProgram(optical,.25f,3,program)&&program.count==1&&program.parts[0].flags.w==.6f);
    optical.parts[0].reactionContrast=1.01f;check(!f.compile(optical));
    check(kHybridGLSLSource.find("billowSupport(n,time,seed,m.z,detail)")!=std::string::npos);
    check(kFunctionalMetalSource.find("flags.w*(1.0f-smooth01(support))")!=std::string::npos);
    check(kFunctionalMetalSource.find("sheetBand(n,time,seed,m.x,s,v.x,m.y,detail,m.z)")!=std::string::npos);
    Definition twisted;
    Part curled;curled.shape=PartShape::Sheet;curled.duration=4;curled.strength={1,1,1,.5f};
    curled.radius={.3f,.6f,.2f};curled.sheet={.73f,.8f,.8f,1.f,4.f};
    twisted.parts[twisted.count++]=curled;
    for(float twist:{-2.5f,-1.25f,0.f,1.25f,2.5f}){
        twisted.parts[0].sheet.twist=twist;
        for(uint32_t tier=0;tier<=3;++tier){
            check(compileGpuProgram(twisted,1,tier,program)&&program.count==1);
            check(program.parts[0].motion.y==twist);
            const auto bounds=program.parts[0].flags;
            for(int y=-9;y<=9;y+=3)for(int z=-26;z<=26;++z)for(int x=-26;x<=26;++x){
                const float xx=.1f*float(x),yy=.1f*float(y),zz=.1f*float(z);
                const float s=sheetSupport(xx,yy,zz,1,0,curled.taper,twisted.parts[0].sheet,tier);
                check(std::isfinite(s)&&s>=0&&s<=1.00001f);
                if(s>0)check(std::abs(xx)<=bounds.y&&std::abs(zz)<=bounds.z);
            }
        }
    }
    for(float warp:{0.f,.5f,1.f}){
        twisted.parts[0].sheet.twist=0;
        twisted.parts[0].warp=warp;
        for(uint32_t tier=0;tier<=3;++tier){
            check(compileGpuProgram(twisted,1,tier,program)&&program.count==1);
            const auto bounds=program.parts[0].flags;
            for(int y=-9;y<=9;y+=3)for(int z=-26;z<=26;++z)for(int x=-26;x<=26;++x){
                const float xx=.1f*float(x),yy=.1f*float(y),zz=.1f*float(z);
                const float s=sheetSupport(xx,yy,zz,1,0,curled.taper,twisted.parts[0].sheet,tier,warp);
                check(std::isfinite(s)&&s>=0&&s<=1.00001f);
                if(s>0)check(std::abs(xx)<=bounds.y&&std::abs(zz)<=bounds.z);
            }
        }
    }
    twisted.parts[0].sheet.twist=2.51f;check(!compileGpuProgram(twisted,1,3,program));
    const auto clustered=examples::fire();
    check(clustered.count==20&&clustered.valid()&&f.compile(clustered));
    check(f.sample({0,-.05f,0},2.1f,3,s)&&s.density==0);
    Definition plume;Part columnPlume;columnPlume.shape=PartShape::Plume;
    columnPlume.duration=5;columnPlume.strength={1,1,1,.5f};
    columnPlume.taper=.2f;columnPlume.density=1;columnPlume.temperature=8;
    columnPlume.thermalKelvin=2200;columnPlume.thermalGain=6;
    plume.parts[plume.count++]=columnPlume;
    check(f.compile(plume));Sample unfaded,faded;
    check(f.sample({0,-.8f,0},1,0,unfaded)&&unfaded.emission.x>0);
    plume.parts[0].rootFade=1;
    check(f.compile(plume)&&f.sample({0,-.8f,0},1,0,faded));
    check(unfaded.density==faded.density&&unfaded.temperature==faded.temperature&&unfaded.emission.x>faded.emission.x);
    check(compileGpuProgram(plume,1,3,program)&&program.count==1&&program.parts[0].optical.y==1);
    plume.parts[0].rootFade=1.1f;check(!f.compile(plume));
    for(float bend:{0.f,.75f,2.f})for(float warp:{0.f,.5f,1.f})for(unsigned tier=0;tier<=3;++tier){
        plume.parts[0].rootFade=0;plume.parts[0].bend=bend;plume.parts[0].warp=warp;
        check(compileGpuProgram(plume,1,tier,program));
        const auto bounds=program.parts[0].flags;
        for(int y=-10;y<=10;++y)for(int z=-31;z<=31;++z)for(int x=-31;x<=31;++x){
            const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
            const float value=plumeSupport(xx,yy,zz,2.1f,13,.78f,bend,warp,1.3f,tier);
            check(std::isfinite(value)&&value>=0&&value<=1.00001f);
            if(value>0)check(std::abs(xx)<=bounds.y&&std::abs(zz)<=bounds.z);
        }
    }
    check(kFunctionalMetalSource.find("plumeSupport(n,time,seed,m.x,m.y,m.z,v.x,detail,s.x,s.z)")!=std::string::npos);
    check(kHybridGLSLSource.find("float root=1.0f-o.y")!=std::string::npos);
    for(float roll:{-2.5f,-1.f,0.f,1.f,2.5f}){
        plume.parts[0].sheet.twist=roll;plume.parts[0].warp=1;plume.parts[0].bend=1;
        for(unsigned tier=0;tier<=3;++tier){
            check(compileGpuProgram(plume,1,tier,program)&&program.parts[0].sheet0.x==roll);
            for(int y=-9;y<=9;y+=3)for(int z=-21;z<=21;++z)for(int x=-21;x<=21;++x){
                const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
                const float value=plumeSupport(xx,yy,zz,2.1f,13,.78f,1,1,1.3f,tier,roll);
                check(std::isfinite(value)&&value>=0&&value<=1.00001f);
                if(value>0)check(std::abs(xx)<=2&&std::abs(zz)<=2);
                if(tier==0||roll==0){
                    const float neutral=plumeSupport(xx,yy,zz,2.1f,13,.78f,1,1,1.3f,tier);
                    // The same analytic support can be inlined differently at
                    // these two call sites (e.g. contracted vs separate FP ops).
                    // Require identical occupancy and a tight numerical match,
                    // not bit-identical rounding of nonzero optical coefficients.
                    check(std::isfinite(neutral)&&neutral>=0&&neutral<=1.00001f);
                    check((value==0)==(neutral==0));
                    check(std::abs(value-neutral)<=1e-6f);
                }
            }
        }
    }
    for(unsigned i=0;i<=1000;++i){
        const float tr=i/1000.f;
        check(volumeLightVisibility(tr,0)==tr);
        check(volumeLightVisibility(tr,.5f)>=tr&&volumeLightVisibility(tr,.5f)<=1);
    }
    Lighting sun;sun.sunDirection={0,1,0};sun.sunColor={1,1,1};sun.sunIntensity=1;
    sun.sunReach=2;sun.shadowSteps=4;
    check(sun.valid());
    const auto direct=scatteringSource(sun,{0,0,0},{0,0,1},1,2,[](float3){return 1.f;});
    sun.scatterFill=.3f;
    const auto filled=scatteringSource(sun,{0,0,0},{0,0,1},1,2,[](float3){return 1.f;});
    check(filled.x>direct.x&&direct.x>0);
    sun.scatterFill=1.1f;check(!sun.valid());
    check(kFunctionalGLSLSource.find("volumeLightVisibility(atten,u.camera.w)")!=std::string::npos);
    size_t extended=0;
    for(float edge:{0.f,.5f,1.f})for(float bend:{0.f,1.f,2.f}){
        plume.parts[0].plumeEdge=edge;plume.parts[0].bend=bend;plume.parts[0].warp=1;
        for(unsigned tier=0;tier<=3;++tier){
            check(compileGpuProgram(plume,1,tier,program)&&program.parts[0].sheet0.z==edge);
            const auto bounds=program.parts[0].flags;
            for(int y=-9;y<=9;y+=3)for(int z=-37;z<=37;++z)for(int x=-37;x<=37;++x){
                const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
                const float value=plumeSupport(xx,yy,zz,2.1f,13,.78f,bend,1,1.3f,tier,2.5f,edge);
                const float original=plumeSupport(xx,yy,zz,2.1f,13,.78f,bend,1,1.3f,tier,2.5f);
                check(std::isfinite(value)&&value>=0&&value<=1.00001f);
                if(value>0)check(std::abs(xx)<=bounds.y+1e-5f&&std::abs(zz)<=bounds.z+1e-5f);
                if(!tier||edge==0)check(value==original);
                if(value>0&&original==0)++extended;
            }
        }
    }
    check(extended>0);
    plume.parts[0].plumeEdge=1.01f;check(!compileGpuProgram(plume,1,3,program));
    Definition linked;Part heated;
    heated.center={0,1,0};heated.radius={1,1,1};heated.duration=4;heated.strength={1,1,1,.5f};
    heated.density=.2f;heated.thermalKelvin=2200;heated.thermalGain=6;
    linked.parts[linked.count++]=heated;
    check(f.compile(linked));Sample before,after;
    check(f.sample({0,1.3f,0},1,0,before));
    linked.transport.coupling=1;linked.transport.transitionHeight=.5f;linked.transport.sootYield=1;
    check(f.compile(linked)&&f.sample({0,1.3f,0},1,0,after));
    check(after.emission.x<before.emission.x&&after.density>before.density);
    linked.transport.amplitude=.5f;
    check(compileGpuProgram(linked,1,3,program)&&program.lo.x==-1.5f&&program.hi.x==1.5f);
    check(program.transportFlow.x==.5f&&program.transportFlow.w==1);
    check(compileGpuProgram(linked,1,0,program)&&program.lo.x==-1);
    linked.transport.coupling=1.1f;check(!f.compile(linked));
    check(kFunctionalGLSLSource.find("#define TRANSPORT_BASE 2u")!=std::string::npos);
    check(kHybridGLSLSource.find("#define TRANSPORT_BASE 7u")!=std::string::npos);
    check(kFunctionalGLSLSource.find("#define PART_BASE 5u")!=std::string::npos);
    Definition soot=examples::fire();Field legacyOptics,absorbOptics;
    soot.transport.sootAbsorption=0;check(legacyOptics.compile(soot));
    soot.transport.sootAbsorption=1;check(absorbOptics.compile(soot));
    size_t affected=0;
    for(unsigned tier=0;tier<4;++tier)for(int tick=0;tick<3;++tick)
      for(int y=-2;y<=24;++y)for(int x=-8;x<=8;++x)for(int z=-8;z<=8;++z){
        Sample p,q;float3 pos{.1f*x,.1f*y,.1f*z};
        check(legacyOptics.sample(pos,1.8f+.2f*tick,tier,p)&&absorbOptics.sample(pos,1.8f+.2f*tick,tier,q));
        check(p.density==q.density&&p.temperature==q.temperature&&p.emission.x==q.emission.x&&p.emission.y==q.emission.y&&p.emission.z==q.emission.z);
        check(p.scatteringDensity==p.density&&q.scatteringDensity>=0&&q.scatteringDensity<=q.density+1e-5f);
        affected+=q.scatteringDensity<p.scatteringDensity;
      }
    check(affected>0);
    Definition absorber;Part black;black.density=1;black.duration=4;black.strength={1,1,1,.5f};
    absorber.parts[absorber.count++]=black;
    absorber.transport.sootAbsorption=1;
    check(absorbOptics.compile(absorber));
    check(compileGpuProgram(absorber,1,0,program)&&program.transportReaction.w==1);
    Lighting ambientOnly;ambientOnly.ambient={1,1,1};
    aiverse::spectra::volume::RayResult absorbed,scattered;
    check(absorbOptics.march({0,0,-2},{0,0,1},0,4,1,0,64,2,absorbed,ambientOnly));
    check(absorbed.alpha>0&&absorbed.radiance.x==0);
    absorber.transport.sootAbsorption=0;check(legacyOptics.compile(absorber));
    check(legacyOptics.march({0,0,-2},{0,0,1},0,4,1,0,64,2,scattered,ambientOnly));
    check(scattered.alpha==absorbed.alpha&&scattered.radiance.x>0);
    absorber.transport.sootAbsorption=1.1f;check(!absorbOptics.compile(absorber));
    check(kHybridGLSLSource.find("result.scatter=gas.x*weights.y+fn.scatter*weights.w*gate")!=std::string::npos);
    check(kFunctionalMetalSource.find("opacity*scatterRatio")!=std::string::npos);
    Definition forked;
    Part fork;fork.shape=PartShape::BranchSheet;fork.duration=4;fork.strength={1,1,1,.5f};
    fork.sheet={.73f,.25f,.8f,1.f,4.f};fork.sheet.twist=1.5f;fork.warp=.8f;
    forked.parts[forked.count++]=fork;
    for(unsigned tier=0;tier<=3;++tier){
        check(compileGpuProgram(forked,2.1f,tier,program)&&program.count==1);
        check(program.parts[0].centerShape.w==4&&program.parts[0].motion.y==fork.sheet.twist);
        const auto bounds=program.parts[0].flags;
        const float stretch=.83f+.17f*sheetNoise(13+41,2.1f*fork.sheet.rise*.4f,5);
        for(int y=-10;y<=10;++y)for(int z=-33;z<=33;++z)for(int x=-33;x<=33;++x){
            const float xx=.1f*x,yy=.1f*y,zz=.1f*z,h=.5f*(yy+1);
            const float value=branchSupport(xx,yy,zz,2.1f,13,fork.taper,fork.sheet,tier,fork.warp);
            check(std::isfinite(value)&&value>=0&&value<=1.00001f);
            if(value>0)check(std::abs(xx)<=bounds.y+1e-5f&&std::abs(zz)<=bounds.z+1e-5f&&std::abs(yy)<1);
            if(h<=.28f)check(value==sheetSupport(xx,2*h/stretch-1,zz,2.1f,13,fork.taper,fork.sheet,tier,fork.warp));
        }
    }
    const auto branchFire=examples::fire();size_t forkCount=0;
    for(size_t j=0;j<branchFire.count;++j)if(branchFire.parts[j].shape==PartShape::BranchSheet)++forkCount;
    check(branchFire.valid()&&branchFire.count==20&&forkCount==8);
    check(kFunctionalMetalSource.find("return max(primary,secondary*split*gate*detailFade(detail,0.0f))")!=std::string::npos);
    check(kHybridGLSLSource.find("branchSupport(n,time,seed,m.x,s,v.x,m.y,detail,m.z)")!=std::string::npos);
    Definition iso;Part isoPart;isoPart.shape=PartShape::IsoFront;isoPart.duration=5;
    isoPart.strength={1,1,1,.5f};isoPart.sheet.thickness=.18f;isoPart.sheet.folds=.68f;
    isoPart.sheet.breakup=.78f;isoPart.sheet.rise=3.5f;
    iso.parts[iso.count++]=isoPart;
    size_t isoOccupied=0;
    for(float bend:{0.f,1.f,2.f})for(float warp:{0.f,.5f,1.f})for(unsigned tier=0;tier<4;++tier){
        iso.parts[0].bend=bend;iso.parts[0].warp=warp;
        check(compileGpuProgram(iso,2.1f,tier,program)&&program.count==1);
        check(program.parts[0].centerShape.w==5&&program.parts[0].motion.y==bend);
        const auto bounds=program.parts[0].flags;
        for(int y=-10;y<=10;y+=2)for(int z=-31;z<=31;z+=2)for(int x=-31;x<=31;x+=2){
            const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
            const float v=isoFrontSupport(xx,yy,zz,2.1f,13,isoPart.taper,bend,warp,isoPart.sheet,tier);
            check(std::isfinite(v)&&v>=0&&v<=1.00001f);
            if(v>0){++isoOccupied;check(std::abs(xx)<=bounds.y+1e-5f&&std::abs(zz)<=bounds.z+1e-5f&&std::abs(yy)<1);}
        }
    }
    check(isoOccupied>0);
    const auto isoFire=examples::fireIso();size_t isoCount=0;
    for(size_t j=0;j<isoFire.count;++j)if(isoFire.parts[j].shape==PartShape::IsoFront)++isoCount;
    check(isoFire.valid()&&isoFire.count==13&&isoCount==5&&f.compile(isoFire));
    check(f.sample({0,-.05f,0},2.1f,3,s)&&s.density==0);
    check(kFunctionalMetalSource.find("isoFrontSupport(n,time,seed,m.x,m.y,m.z,s,v.x,detail,s.x)")!=std::string::npos);
    check(kHybridGLSLSource.find("isoFrontSupport(n,time,seed,m.x,m.y,m.z,s,v.x,detail,s.x)")!=std::string::npos);
    auto networkFire=examples::fireNetwork();
    check(networkFire.valid()&&networkFire.count==isoFire.count);
    iso.parts[0].isoNetwork=.65f;
    check(compileGpuProgram(iso,2.1f,3,program)&&program.parts[0].sheet0.x==.65f);
    iso.parts[0].isoNetwork=1.1f;check(!compileGpuProgram(iso,2.1f,3,program));
    size_t networkChanged=0;
    for(unsigned tier=0;tier<4;++tier)for(int y=-9;y<=9;++y)for(int z=-15;z<=15;++z)for(int x=-15;x<=15;++x){
        const float xx=.1f*x,yy=.1f*y,zz=.1f*z;
        const float old=isoFrontSupport(xx,yy,zz,2.1f,13,.7f,.5f,.9f,isoPart.sheet,tier);
        const float now=isoFrontSupport(xx,yy,zz,2.1f,13,.7f,.5f,.9f,isoPart.sheet,tier,.65f);
        check(std::isfinite(now)&&now>=0&&now<=1.00001f);
        if(tier==0)check(old==now);
        if(now>0)check(std::abs(xx)<=1.5f&&std::abs(zz)<=1.5f);
        networkChanged+=old!=now;
    }
    check(networkChanged>0);
    check(kFunctionalMetalSource.find("functionalTierAt(p,maskPos,float(lower+1u),partOffset,maskOffset FIELD_PASS)")!=std::string::npos);
    check(kHybridGLSLSource.find("partFlags&65535u")!=std::string::npos);
    check(kFunctionalGLSLSource.find("if(activation<=0.0f)continue;")!=std::string::npos);
    check(kFunctionalMetalSource.find("if((uint(PART_DATA[partOffset].z)&65536u)!=0u)return functionalTierAt(p,maskPos,level,partOffset,maskOffset FIELD_PASS);")!=std::string::npos);
    check(kHybridGLSLSource.find("uint(header.z)&65535u")!=std::string::npos);
    check(kFunctionalMetalSource.find("if(indexed)candidates=spatialCandidates(p,count,partOffset FIELD_PASS)")!=std::string::npos);
    check(kHybridGLSLSource.find("PART_BASE+count*8u")!=std::string::npos);
    check(kHybridMetalSource.find("uint(header.z)&131072u")!=std::string::npos);
    check(kBatchMetalSource.find("#define BATCH_VOLUME 1")!=std::string::npos);
    check(kBatchGLSLSource.find("functionalAtOffset(p,maskPos,uint(lo.w),uint(hi.w) FIELD_PASS)")!=std::string::npos);
    check(kBatchMetalSource.find("functionalBatchMasked(p,p,candidates FIELD_PASS)")!=std::string::npos);
    check(kBatchGLSLSource.find("functionalBatchMasked(p,maskPos,255u FIELD_PASS)")!=std::string::npos);
    check(kBatchGLSLSource.find("PART_DATA[tileBase+tile/4u][tile%4u]")!=std::string::npos);
}
