#include "engine/render/SunShadowReceiverFeedback.h"
#include "engine/render/VirtualShadowLocalFeedback.h"
#include "engine/render/VirtualShadowLightRegistry.h"
#include "engine/render/VirtualShadowLegacyGroundDemand.h"
#include "engine/render/VirtualShadowLightMapShader.h"
#include "engine/render/VirtualShadowSurfaceShaders.h"
#include "engine/render/Shaders.h"
#include "engine/render/ModelShaders.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <cmath>
#include <vector>

using namespace aiverse::render;
using namespace aiverse::gfx;
namespace {
void multiViewDemand(){
    const SunVsmWorldBounds bounds{{-250,-10,-150},{250,60,150}};
    SunVsmProjectionTracker primaryTracker,secondaryTracker;
    const SunVsmAudience a{1,3,1,UINT32_MAX,0},b{1,4,1,UINT32_MAX,0},d{1,5,1,UINT32_MAX,0};
    AIVERSE_TEST_CHECK(primaryTracker.update({0,1,0},bounds,9,a));
    AIVERSE_TEST_CHECK(secondaryTracker.update({1,1,0},bounds,9,b));
    AIVERSE_TEST_CHECK(secondaryTracker.update({0,1,0},bounds,9,b));
    const auto p=primaryTracker.projection(),q=secondaryTracker.projection();
    const auto f=p.frameAt({0,0,0}),g=q.frameAt({0,0,0});
    AIVERSE_TEST_CHECK(p.spaceRevision!=q.spaceRevision);
    const SunVsmPage p0{0,0,0},p1{0,1,0},p2{0,2,0},p3{0,3,0},p4{0,4,0};
    const std::vector<SunVsmRequest> primary{{p0,100},{p1,99},{p2,98}};
    SunVsmViewDemand second{q,g,10,{{p0,1000},{p3,999},{p1,998}}};
    auto third=second;third.projection.audience=d;third.requests={{p4,1},{p3,1}};
    SunVsmSecondaryDemand batch{{third,second}};
    SunVsmMultiViewStats stats;std::vector<SunVsmRequest> out,repeat;
    AIVERSE_TEST_CHECK(second.sourceDevice==nullptr);
    AIVERSE_TEST_CHECK(sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats,4));
    AIVERSE_TEST_CHECK(stats.acceptedViews==2&&stats.duplicateRequests==3&&stats.omittedRequests==1);
    AIVERSE_TEST_CHECK(out.size()==4&&out[0].page==p0&&out[1].page==p3&&out[2].page==p4&&out[3].page==p1);
    for(size_t i=1;i<out.size();++i)AIVERSE_TEST_CHECK(out[i-1].priority>out[i].priority);
    // Exercise the real cache's re-sort, residency and single shared job cap.
    SunVsmPageCache cache;
    AIVERSE_TEST_CHECK(cache.initialize(4)&&cache.setFrame(f));
    std::vector<SunVsmJob> jobs;
    cache.plan(out,2,jobs);
    AIVERSE_TEST_CHECK(jobs.size()==2&&jobs[0].page==p0&&jobs[1].page==p3);
    for(const auto& job:jobs)AIVERSE_TEST_CHECK(cache.finish(job,true));
    cache.plan(out,1,jobs);
    AIVERSE_TEST_CHECK(jobs.size()==1&&jobs[0].page==p4&&cache.resolve(p0).valid()&&cache.resolve(p3).valid());
    AIVERSE_TEST_CHECK(cache.finish(jobs[0],true));
    cache.plan(out,0,jobs);
    AIVERSE_TEST_CHECK(jobs.empty()&&cache.planStats().deferred==1);
    std::reverse(batch.views.begin(),batch.views.end());
    AIVERSE_TEST_CHECK(sunVsmMergeViewDemand(p,f,primary,batch,11,repeat,stats,4));
    for(size_t i=0;i<out.size();++i)AIVERSE_TEST_CHECK(out[i].page==repeat[i].page&&out[i].priority==repeat[i].priority);
    // Duplicate view identities, stale fences, incompatible policy and basis.
    batch.views={second,second};
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats)&&out.empty()&&stats.rejectedViews==2);
    batch.views={second};
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,19,out,stats));
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,10,out,stats));
    batch.views[0].projection.audience.policyRevision++;
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats));
    batch.views[0]=second;batch.views[0].projection.minLightZ-=64;
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats));
    // Same wrapped key in another window must never alias the primary page.
    batch.views[0]=second;batch.views[0].frame=SunVsmFrame::at(128*sunVsmPageSpan(0),0,q.spaceRevision);
    batch.views[0].requests={{{0,128,0},100}};
    AIVERSE_TEST_CHECK(sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats)&&stats.outsideRequests==1);
    AIVERSE_TEST_CHECK(out.size()==primary.size()&&out[0].page==p0);
    batch.views.resize(kSunVsmMaxSecondaryViews+1);
    AIVERSE_TEST_CHECK(!sunVsmMergeViewDemand(p,f,primary,batch,11,out,stats)&&out.empty());
}
void envelope() {
    SunVsmEnvelopeBuilder b;
    SunVsmWorldBounds out;
    AIVERSE_TEST_CHECK(!b.finish(out));
    const SunVsmWorldBounds local{{-1,-2,-3},{1,2,3}};
    AIVERSE_TEST_CHECK(b.append(local)&&b.append(local,mat4::translate({20,4,-10})*
        mat4::scale({-2,1,1})));
    AIVERSE_TEST_CHECK(b.count()==2&&b.finish(out)&&out.lo.x<=-1&&out.lo.z<=-13&&
        out.hi.x>=22&&out.hi.y>=6&&out.hi.z>=3&&out.lo.x>-1.02f&&out.hi.x<22.02f);
    const auto saved=out;
    AIVERSE_TEST_CHECK(!b.append(local,mat4::translate({9000,0,0}))&&!b.finish(out));
    AIVERSE_TEST_CHECK(out.lo.x==saved.lo.x&&out.hi.x==saved.hi.x&&!b.append(local));
    SunVsmEnvelopeBuilder affine;
    mat4 invalid;invalid.m[3]=.1f;
    AIVERSE_TEST_CHECK(!affine.append(local,invalid)&&!affine.finish(out));
    SunVsmEnvelopeBuilder malformed;
    AIVERSE_TEST_CHECK(!malformed.append({{1,0,0},{0,1,1}})&&!malformed.finish(out));
    SunVsmEnvelopeBuilder bounded;
    for(size_t i=0;i<65536;++i)AIVERSE_TEST_CHECK(bounded.append(local));
    AIVERSE_TEST_CHECK(!bounded.append(local)&&!bounded.finish(out));
}
void projection() {
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds bounds{{-250,-10,-150},{250,60,150}};
    AIVERSE_TEST_CHECK(tracker.update({.3f,1,.4f},bounds,9));
    const auto p=tracker.projection();
    const auto a=p.frameAt({0,0,0}),b=p.frameAt({40,0,20});
    AIVERSE_TEST_CHECK(a.valid()&&b.valid()&&a.spaceRevision==b.spaceRevision);
    AIVERSE_TEST_CHECK(tracker.update({.3f,1,.4f},bounds,9)&&tracker.projection().spaceRevision==p.spaceRevision);
    const float3 world{4,5,6};
    const auto q=p.project(world);
    const auto page=a.pageAt(q.x,q.y,0);
    mat4 gl,metal;
    AIVERSE_TEST_CHECK(page.valid()&&p.pageMatrix(page,false,gl)&&p.pageMatrix(page,true,metal));
    const auto g=gl*float4{world.x,world.y,world.z,1},m=metal*float4{world.x,world.y,world.z,1};
    AIVERSE_TEST_CHECK(std::abs(g.x-m.x)<1e-6f&&std::abs(g.y-m.y)<1e-6f);
    AIVERSE_TEST_CHECK(std::abs(g.z*.5f+.5f-p.depth01(world))<1e-5f&&
                       std::abs(m.z-p.depth01(world))<1e-5f);
    AIVERSE_TEST_CHECK(std::abs(g.x)<=1.0001f&&std::abs(g.y)<=1.0001f);
    const auto projected=p.projectBounds(bounds);
    AIVERSE_TEST_CHECK(projected.valid()&&projected.minX<q.x&&projected.maxX>q.x);
    AIVERSE_TEST_CHECK(tracker.update({.3f,1,.4f},bounds,10)&&tracker.projection().spaceRevision!=p.spaceRevision);
    const auto revision=tracker.projection().spaceRevision;
    AIVERSE_TEST_CHECK(tracker.update({.5f,1,.4f},bounds,10)&&tracker.projection().spaceRevision!=revision);
    AIVERSE_TEST_CHECK(!tracker.update({},bounds,10)&&!tracker.projection().valid());
    AIVERSE_TEST_CHECK(!tracker.update({0,1,0},{{-9000,0,0},{0,1,1}},10));
}
void receiver() {
    SunVsmProjectionTracker tracker;
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},{{-500,-500,-500},{500,500,500}},1));
    const auto p=tracker.projection();const auto f=p.frameAt({0,0,0});
    Camera cam;cam.target={0,0,0};cam.distance=50;cam.pitch=.7f;cam.zNear=.5f;cam.zFar=1000;
    for(bool zeroToOne:{false,true}){
        const auto vp=cam.proj(1920.f/1080,zeroToOne)*cam.view();
        const auto clip=vp*float4{0,0,0,1};
        const float depth=zeroToOne?clip.z/clip.w:clip.z/clip.w*.5f+.5f;
        float3 w;
        AIVERSE_TEST_CHECK(sunVsmReconstructReceiver(vp.inverse(),{.5f,.5f},depth,zeroToOne,w));
        AIVERSE_TEST_CHECK(length(w)<.002f);
        const auto sel=sunVsmReceiverSelection(p,f,vp.inverse(),cam.eye(),{.5f,.5f},depth,1920,1080,zeroToOne);
        AIVERSE_TEST_CHECK(sel.page.valid()&&sel.withinQualityLimit&&sel.texelMetres<=.02);
        SunVsmFeedbackUniforms u;
        AIVERSE_TEST_CHECK(sunVsmMakeFeedbackUniforms(p,f,vp,cam.eye(),1920,1080,zeroToOne,u));
        AIVERSE_TEST_CHECK(u.source.x==1920&&u.source.y==1080&&u.source.z==(zeroToOne?1:0));
        AIVERSE_TEST_CHECK(u.grid.x==1920&&u.grid.y==1080&&u.grid.z==0&&u.grid.w==0);
        for(unsigned phase=0;phase<4;++phase){
            AIVERSE_TEST_CHECK(sunVsmMakeFeedbackUniforms(p,f,vp,cam.eye(),1920,1080,zeroToOne,u,960,540,phase));
            AIVERSE_TEST_CHECK(u.source.x==1920&&u.source.y==1080&&u.grid.x==960&&u.grid.y==540&&
                u.grid.z==((phase&1u)?.25f:-.25f)&&u.grid.w==((phase&2u)?.25f:-.25f));
        }
        AIVERSE_TEST_CHECK(sunVsmMakeFeedbackUniforms(p,f,vp,cam.eye(),1920,1080,zeroToOne,u,960,1080,3));
        AIVERSE_TEST_CHECK(u.grid.z==.25f&&u.grid.w==0);
        AIVERSE_TEST_CHECK(!sunVsmMakeFeedbackUniforms(p,f,vp,cam.eye(),1920,1080,zeroToOne,u,1921,540,0));
        AIVERSE_TEST_CHECK(!sunVsmReceiverSelection(p,f,vp.inverse(),cam.eye(),{.5f,.5f},1,1920,1080,zeroToOne).page.valid());
    }
    std::vector<VirtualTextureVisibleRegion> regions;
    const auto page=f.pageAt(-.2,.2,0);const auto key=page.key();
    VirtualTextureVisibleRegion r;r.u0=double(key.x)/128;r.v0=double(key.y)/128;r.layer=0;r.desiredMip=0;r.priority=80;
    regions.push_back(r);std::vector<SunVsmRequest> req;SunVsmReceiverFeedbackStats stats;
    const auto current=p.frameAt({1,0,0});
    AIVERSE_TEST_CHECK(sunVsmSameFeedbackFrame(f,f)&&!sunVsmSameFeedbackFrame(f,current)&&
        !sunVsmSameFeedbackFrame(f,SunVsmFrame::at(0,0,p.spaceRevision+1))&&
        !sunVsmSameFeedbackFrame(f,SunVsmFrame{}));
    sunVsmExpandReceiverRequests(regions,f,current,req,stats);
    AIVERSE_TEST_CHECK(req.size()==9&&req[0].page==page&&stats.receiverRequests==1);
    for(size_t i=1;i<req.size();++i)AIVERSE_TEST_CHECK(req[i].priority==10&&current.contains(req[i].page));
    sunVsmExpandReceiverRequests(regions,f,SunVsmFrame::at(0,0,p.spaceRevision+1),req,stats);
    AIVERSE_TEST_CHECK(req.empty()&&stats.staleRequests==1);
    // Adjacent signed pages cross the toroidal wrap (127 -> 0).
    // Two 3x3 halos union to 12 pages rather than 18 entries.
    auto regionFor=[](SunVsmPage p,int priority){
        const auto k=p.key();VirtualTextureVisibleRegion v;
        v.u0=double(k.x)/128;v.v0=double(k.y)/128;v.layer=k.layer;
        v.desiredMip=0;v.priority=priority;return v;
    };
    const SunVsmPage other{page.level,page.x+1,page.y};
    regions={regionFor(page,10),regionFor(other,80),regionFor(page,40)};
    SunVsmRequestScratch scratch;
    sunVsmExpandReceiverRequests(regions,f,current,req,stats,scratch);
    AIVERSE_TEST_CHECK(req.size()==12&&stats.receiverRequests==2&&
        stats.expandedRequests==12&&stats.duplicateRequests==7&&stats.omittedRequests==0);
    AIVERSE_TEST_CHECK(req[0].page==other&&req[0].priority==80&&req[1].page==page&&req[1].priority==40);
    for(size_t i=0;i<req.size();++i)for(size_t j=0;j<i;++j)
        AIVERSE_TEST_CHECK(req[i].page!=req[j].page);
    const auto expected=req;
    std::reverse(regions.begin(),regions.end());
    sunVsmExpandReceiverRequests(regions,f,current,req,stats,scratch);
    for(size_t i=0;i<expected.size();++i)
        AIVERSE_TEST_CHECK(req[i].page==expected[i].page&&req[i].priority==expected[i].priority);
    sunVsmExpandReceiverRequests(regions,f,current,req,stats,scratch,3);
    AIVERSE_TEST_CHECK(req.size()==3&&stats.receiverRequests==2&&stats.omittedRequests==9&&req[2].priority==10);
    sunVsmExpandReceiverRequests(regions,f,current,req,stats,scratch,1);
    AIVERSE_TEST_CHECK(req.size()==1&&req[0].page==other&&stats.omittedRequests==11);
    AIVERSE_TEST_CHECK(sunVsmFeedbackFresh(10,10)&&sunVsmFeedbackFresh(10,18)&&
        !sunVsmFeedbackFresh(10,19)&&!sunVsmFeedbackFresh(10,9)&&!sunVsmFeedbackFresh(0,1));
    static_assert(SunShadowReceiverFeedback::targetBytes==960u*540u*8u);
    static_assert(SunShadowReceiverFeedback::readbackBytes==960u*540u*4u);
    const auto glsl=sun_vsm_feedback_shader::glsl(),msl=sun_vsm_feedback_shader::metal();
    AIVERSE_TEST_CHECK(glsl.find("aiverseEncodeFeedback")!=std::string::npos&&
                       msl.find("aiverse_encode_feedback")!=std::string::npos);
}
void localReceiver(){
    LocalShadowProjectionSet set;
    set.frame.maps[0]={31,1,1,VirtualShadowLightKind::Spot,0};
    AIVERSE_TEST_CHECK(localShadowSpotProjection(set.frame.maps[0],{0,0,2},{0,0,-1},
        .70710678f,.1f,20,set.projections[0]));
    for(int face=0;face<6;++face){
        const auto layer=size_t(face+3);
        set.frame.maps[layer]={32,1,1,VirtualShadowLightKind::Point,uint8_t(face)};
        AIVERSE_TEST_CHECK(localShadowPointProjection(set.frame.maps[layer],{},.1f,20,set.projections[layer]));
    }
    LocalShadowFeedbackUniforms u;
    AIVERSE_TEST_CHECK(localShadowMakeFeedbackUniforms(set,mat4{},1920,1080,480,270,true,true,5,u));
    AIVERSE_TEST_CHECK(u.control.x==7&&u.control.y==5&&u.layers[0].x==0&&u.layers[1].x==3&&
        u.layers[6].x==8&&u.grid.z==.25f&&u.grid.w==-.25f);
    AIVERSE_TEST_CHECK(!localShadowMakeFeedbackUniforms(set,mat4{},1920,1080,1921,270,true,true,5,u));
    auto region=[](int layer,int x,int y,int priority){
        VirtualTextureVisibleRegion v;v.layer=layer;v.desiredMip=0;
        v.u0=double(x)/128;v.v0=double(y)/128;v.priority=priority;return v;
    };
    std::vector<VirtualTextureVisibleRegion> regions{region(0,64,64,90),region(0,64,64,30)};
    std::vector<LocalShadowRequest> requests;
    LocalShadowFeedbackStats stats;
    localShadowExpandRequests(regions,set,set,requests,stats);
    AIVERSE_TEST_CHECK(stats.direct==1&&requests.size()==9&&requests[0].priority==90);
    regions.push_back(region(3,64,127,100)); // +X upper edge crosses to +Y
    localShadowExpandRequests(regions,set,set,requests,stats);
    AIVERSE_TEST_CHECK(stats.direct==2&&requests[0].page.layer==3);
    bool seam=false;
    for(const auto& r:requests){
        seam|=r.page.layer==5;
        AIVERSE_TEST_CHECK(set.frame.contains(r.page));
    }
    AIVERSE_TEST_CHECK(seam);
    localShadowExpandRequests(regions,set,set,requests,stats,1);
    AIVERSE_TEST_CHECK(requests.size()==1&&requests[0].page.layer==3&&stats.omitted>0);
    auto changed=set;
    changed.frame.maps[0].projectionRevision=2;
    changed.projections[0].map=changed.frame.maps[0];
    localShadowExpandRequests(regions,set,changed,requests,stats);
    AIVERSE_TEST_CHECK(stats.direct==1&&stats.stale==2);
    changed=set;changed.projections[0].position.x+=1;
    localShadowExpandRequests(regions,set,changed,requests,stats);
    AIVERSE_TEST_CHECK(stats.direct==1&&stats.stale==2); // same identity, changed matrix
    const auto glsl=local_vsm_feedback_shader::glsl(),msl=local_vsm_feedback_shader::metal();
    AIVERSE_TEST_CHECK(glsl.find("aiverseEncodeFeedback")!=std::string::npos&&
                       msl.find("aiverse_encode_feedback")!=std::string::npos);
}
void localSurfacePacket(){
    PointLight spot;spot.key=11;spot.virtualShadowLifetime=1;
    spot.pos={0,5,0};spot.radius=10;spot.makeSpot({0,-1,0},80);
    PointLight point;point.key=12;point.virtualShadowLifetime=1;
    point.pos={1,4,0};point.radius=10;
    PointLight off;off.key=13;off.pos={0,1,1};off.shadowMode=ShadowVisibilityMode::Off;
    std::vector<PointLight> lights{spot,point,off};
    VirtualShadowLightRegistry registry;
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},19,7));
    const auto set=registry.projections();
    LocalShadowRasterBank::Binding binding;
    binding.atlas={1};binding.table={2};binding.frame=set.frame;binding.frameFence=31;
    binding.layout=VirtualShadowAtlasLayout::make(8);
    LocalVsmSurfacePacket packet;
    auto pack=[&](uint64_t fence=31){
        return packLocalVsmSurfaceLights(lights,binding,set,fence,0,mat4{},512,true,false,{3},packet);
    };
    AIVERSE_TEST_CHECK(pack()&&packet.valid()&&packet.uniforms.info.x==3&&packet.uniforms.info.y==2);
    AIVERSE_TEST_CHECK(packet.uniforms.lights[0].control.x==1&&packet.uniforms.lights[0].map.position.w==1&&
        packet.uniforms.lights[1].map.position.w==2&&packet.uniforms.lights[2].control.y==1&&
        packet.uniforms.lights[2].map.position.w==0);
    AIVERSE_TEST_CHECK(!pack(32)&&!packet.valid());
    lights[1].virtualShadowLifetime++;
    AIVERSE_TEST_CHECK(pack()&&packet.uniforms.info.y==1&&packet.uniforms.lights[1].map.position.w==0);
    lights[0].pos.x+=1;
    AIVERSE_TEST_CHECK(!pack()&&!packet.valid());
    lights[0]=spot;lights[1]=point;
    lights.resize(9,off);
    AIVERSE_TEST_CHECK(!pack()&&!packet.valid()); // never silently truncate a ninth light
    std::string fs=shaders::kLitFS,msl=shaders::kLitMSL;
    AIVERSE_TEST_CHECK(local_vsm_surface_shader::injectMesh(fs,msl));
    AIVERSE_TEST_CHECK(fs.find("localSurfaceDirect(v_wpos,n,V")!=std::string::npos&&
        msl.find("localSurfaceDirect(in.wpos,n,V")!=std::string::npos&&
        fs.find("float ambientVisibility;vec3 local=dynamicLightAmbient(v_wpos")==std::string::npos&&
        msl.find("constant LocalSurfaceU& localU [[buffer(4)]]")!=std::string::npos);
}
void localSurfaceModelShader(){
    std::string fs=shaders::kModelFS,msl=shaders::kModelMSL;
    AIVERSE_TEST_CHECK(local_vsm_surface_shader::injectModel(fs,msl));
    AIVERSE_TEST_CHECK(fs.find("uniform U7 {")!=std::string::npos&&
        msl.find("constant LocalSurfaceU& localU [[buffer(8)]]")!=std::string::npos&&
        fs.find("uniform U6 { vec4 u_environment; }")!=std::string::npos&&
        fs.find("uniform U6 { vec4 u_dynamicGiOrigin;")!=std::string::npos&&
        msl.find("constant float4& environment [[buffer(7)]]")!=std::string::npos&&
        msl.find("constant GiDynamicU& dgi [[buffer(DYNAMIC_GI_BUFFER)]]")!=std::string::npos&&
        fs.find("localSurfacePbr(v_wpos,n,V,rough")!=std::string::npos&&
        msl.find("localSurfacePbr(in.wpos,n,V,rough")!=std::string::npos&&
        fs.find("dynLight(v_wpos,n,V,rough,dd,ds,ambientVisibility,ao);")==std::string::npos&&
        msl.find("dynLight(lu,tex9,s9,in.wpos,n,V,rough,dd,ds,ambientVisibility,ao);")==std::string::npos);
    const auto goodFs=fs,goodMsl=msl;
    AIVERSE_TEST_CHECK(!local_vsm_surface_shader::injectModel(fs,msl)&&fs==goodFs&&msl==goodMsl);
    fs=shaders::kModelFS;msl="invalid";
    const auto original=fs;
    AIVERSE_TEST_CHECK(!local_vsm_surface_shader::injectModel(fs,msl)&&fs==original&&msl=="invalid");
}
void combinedSurfaceShaders(){
    AIVERSE_TEST_CHECK(localVsmSurfaceSlotsFit(28,false)&&!localVsmSurfaceSlotsFit(27,false)&&
        !localVsmSurfaceSlotsFit(31,true)&&localVsmSurfaceSlotsFit(32,true));
    for(bool model:{false,true})for(bool split:{false,true}){
        std::string vs=model?shaders::kModelVS:shaders::kLitVS;
        std::string fs=model?shaders::kModelFS:shaders::kLitFS;
        std::string msl=model?shaders::kModelMSL:shaders::kLitMSL;
        AIVERSE_TEST_CHECK(local_vsm_surface_shader::injectCombined(vs,fs,msl,model,split));
        AIVERSE_TEST_CHECK(fs.find("sampler2D tex25;")!=std::string::npos&&
            fs.find("sampler2DArray tex26;")!=std::string::npos&&
            fs.find("sampler2D tex29;")!=std::string::npos&&
            fs.find("sampler2DArray tex30;")!=std::string::npos&&
            fs.find("sampler2DShadow tex31;")!=std::string::npos&&
            msl.find("tex31 [[texture(31)]]")!=std::string::npos&&
            msl.find("constexpr sampler localSurfaceSpotCompare")!=std::string::npos&&
            msl.find("[[sampler(31)]]")==std::string::npos&&msl.find("[[sampler(27)]]")==std::string::npos&&
            (fs.find("sampler2DArray tex28;")!=std::string::npos)==split);
        if(model)AIVERSE_TEST_CHECK(fs.find("uniform U7 {")!=std::string::npos&&
            msl.find("constant LocalSurfaceU& localU [[buffer(8)]]")!=std::string::npos);
        const auto v=vs,g=fs,m=msl;
        AIVERSE_TEST_CHECK(!local_vsm_surface_shader::injectCombined(vs,fs,msl,model,split)&&vs==v&&fs==g&&msl==m);
    }
}
void legacyGroundFeedback(){
    PointLight spot;spot.key=11;spot.virtualShadowLifetime=1;spot.shadowMode=ShadowVisibilityMode::Hybrid;
    spot.pos={0,5,0};spot.groundY=0;spot.radius=10;spot.makeSpot({0,-1,0},80);
    PointLight point;point.key=12;point.virtualShadowLifetime=1;point.shadowMode=ShadowVisibilityMode::Hybrid;
    point.pos={1,4,0};point.groundY=0;point.radius=10;
    std::vector<PointLight> lights{spot,point};
    VirtualShadowLightRegistry registry;
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},19,7));
    const auto set=registry.projections();
    std::vector<LocalShadowRequest> requests,repeat;
    AIVERSE_TEST_CHECK(legacyLocalShadowGroundRequests(lights,set,-8,-8,16,256,requests)&&!requests.empty());
    AIVERSE_TEST_CHECK(legacyLocalShadowGroundRequests(lights,set,-8,-8,16,256,repeat)&&requests.size()==repeat.size());
    bool haveSpot=false,havePoint=false;
    for(size_t i=0;i<requests.size();++i){
        const auto& r=requests[i];
        AIVERSE_TEST_CHECK(set.frame.contains(r.page)&&r.priority>0&&r.page==repeat[i].page&&r.priority==repeat[i].priority);
        haveSpot|=r.page.map.light==11;havePoint|=r.page.map.light==12;
    }
    AIVERSE_TEST_CHECK(haveSpot&&havePoint&&requests.size()<=2*64*16);
    lights[0].pos.x+=1;lights[1].virtualShadowLifetime++;
    AIVERSE_TEST_CHECK(legacyLocalShadowGroundRequests(lights,set,-8,-8,16,256,requests)&&requests.empty());
    AIVERSE_TEST_CHECK(!legacyLocalShadowGroundRequests(lights,set,0,0,0,256,requests)&&requests.empty());
    const auto glsl=local_vsm_light_map_shader::glsl(),msl=local_vsm_light_map_shader::metal();
    AIVERSE_TEST_CHECK(!glsl.empty()&&!msl.empty()&&
        glsl.find("sampler2DArray tex2")!=std::string::npos&&
        msl.find("texture2d_array<float,access::read> tex2")!=std::string::npos&&
        glsl.find("visibility < 0.0 && v_src.w")!=std::string::npos&&
        msl.find("visibility < 0.0 && in.src.w")!=std::string::npos);
}
void localLightRegistry(){
    auto spot=[](uint32_t key,float power,float3 p){
        PointLight l;l.key=key;l.virtualShadowLifetime=1;l.pos=p;l.intensity=power;
        l.radius=10;l.makeSpot({0,0,-1},60);return l;
    };
    auto point=spot(3,10,{});
    point.cosOuter=-2;point.cosInner=-2;
    std::vector<PointLight> lights{spot(1,5,{}),spot(2,4,{}),point};
    VirtualShadowLightRegistry registry;
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8));
    AIVERSE_TEST_CHECK(registry.stats().selectedLights==3&&registry.stats().selectedFaces==8);
    const auto first=registry.projections();
    std::reverse(lights.begin(),lights.end());
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8)&&
        registry.projections().frame.maps==first.frame.maps&&registry.stats().retainedFaces==8);
    // Radiometric changes do not change a light's projection identity.
    for(auto& l:lights)if(l.key==1){l.intensity=2;l.color={.9f,.8f,.7f};}
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8)&&registry.projections().frame.maps==first.frame.maps);
    for(auto& l:lights)if(l.key==2)l.pos.x+=1;
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8)&&registry.stats().retainedFaces==7);
    auto moved=registry.projections();
    for(size_t i=0;i<moved.frame.maps.size();++i){
        if(first.frame.maps[i].light==2)AIVERSE_TEST_CHECK(moved.frame.maps[i]!=first.frame.maps[i]);
        else AIVERSE_TEST_CHECK(moved.frame.maps[i]==first.frame.maps[i]);
    }
    for(auto& l:lights)if(l.key==3)++l.virtualShadowLifetime;
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8)&&registry.stats().retainedFaces==2);
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,5)&&registry.stats().selectedFaces==2&&
        registry.stats().budgetDeclined==1); // never admit a partial cube
    lights.push_back(lights.front()); // duplicates refuse that key
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},1,8)&&registry.stats().duplicateKeys==2);
    // World replacement invalidates even identical projection parameters.
    const auto old=registry.projections();
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},2,8)&&registry.stats().retainedFaces==0);
    for(const auto& a:old.frame.maps)if(a.valid())
        for(const auto& b:registry.projections().frame.maps)if(b.valid())AIVERSE_TEST_CHECK(a!=b);
    // Stress one bank with the entire existing LightSystem submission cap.
    lights.clear();
    for(uint32_t i=1;i<=LightSystem::kMaxLights;++i)
        lights.push_back(spot(i,float(i),{}));
    AIVERSE_TEST_CHECK(registry.prepare(lights,{},3,16)&&registry.stats().eligible==1024&&
        registry.stats().selectedLights==16&&registry.stats().budgetDeclined==1008);
    for(const auto& m:registry.projections().frame.maps)AIVERSE_TEST_CHECK(m.light>=1009);
    AIVERSE_TEST_CHECK(!registry.prepare(lights,{},3,0)&&!registry.projections().valid());
}
}
int main(){
    try{multiViewDemand();envelope();projection();receiver();localReceiver();localLightRegistry();legacyGroundFeedback();localSurfacePacket();localSurfaceModelShader();combinedSurfaceShaders();}
    catch(const std::exception& e){std::fprintf(stderr,"Sun VSM receiver feedback: %s\n",e.what());return 1;}
    std::puts("Sun VSM stable projection and receiver selection contract OK");return 0;
}
