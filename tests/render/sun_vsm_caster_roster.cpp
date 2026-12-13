#include "engine/render/SunShadowCasterPages.h"
#include "engine/render/VirtualShadowLocalCasterPages.h"
#include "engine/render/SunShadowRigidPose.h"
#include "engine/render/SunShadowSurfaceSource.h"
#include "engine/render/SunShadowGroundSource.h"
#include "engine/render/SunShadowActorSource.h"
#include "engine/render/SunShadowWindPose.h"
#include "engine/render/SunShadowImpostorSource.h"
#include "engine/render/SunShadowStrataLeaves.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

using namespace aiverse::render;
namespace {
SunVsmCasterDraw record(uint64_t instance,float x,bool stationary=true,uint64_t revision=1){
    SunVsmCasterDraw d;
    d.vertex={1};d.index={2};d.indexCount=6;d.geometryRevision=revision;
    d.materialRevision=1;d.instance=instance;d.staticCaster=stationary;
    AIVERSE_TEST_CHECK(sunVsmSetCasterTransform(d,mat4::translate({x,0,0}),
                                             {0,0,0},{.4f,1,.4f}));
    return d;
}
void bakedActorBounds(){
    Model m;m.vb={1};m.ib={2};m.batching.autoLod=false;
    m.nodes.resize(2);m.nodes[0].mesh=0;m.nodes[0].skin=0;
    m.order={0,1};m.bindWorld.resize(2);m.skins.resize(1);
    m.skins[0].joints={1};m.skins[0].inverseBind.resize(1);
    m.meshes.resize(1);m.meshes[0].deformable=true;m.materials.resize(1);
    m.materials[0].shading=ShadingModel::Pbr;m.materials[0].alpha=AlphaMode::Opaque;
    auto& p=m.meshes[0].primitives.emplace_back();
    p.indexCount=3;p.vertexCount=3;p.jointPalette={0};
    m.vertices.resize(3);m.indices={0,1,2};
    for(size_t i=0;i<3;++i){m.vertices[i].pos={float(i),0,0};m.vertices[i].weights[0]=255;}
    m.morphTex={5};m.morphTexWidth=2048;
    p.morphTargets=1;p.morphDeltas.resize(18);
    for(size_t i=0;i<3;++i)p.morphDeltas[i*6]=2.f;
    m.sunVsmSkinCatalog=captureSunVsmSkinCatalog(m);
    AIVERSE_TEST_CHECK(bool(m.sunVsmSkinCatalog));
    m.vertices.clear();m.indices.clear();
    auto& b=m.baked;b.tex={3};b.skin=0;b.joints=1;b.rows=3;b.fps=1;b.clips={{1,2}};
    b.pending={1,0,0,0,0,1,0,0,0,0,1,0,
               1,0,0,-5,0,1,0,0,0,0,1,0,
               1,0,0,10,0,1,0,0,0,0,1,0};
    m.sunVsmBakedCatalog=captureSunVsmBakedCatalog(m);
    AIVERSE_TEST_CHECK(bool(m.sunVsmBakedCatalog));b.pending.clear();
    BakedSample sample;sample.clipA=sample.clipB=0;sample.timeA=0;sample.timeB=1;
    sample.loopA=sample.loopB=false;sample.mix=.5f;
    ModelDraw d;d.model=&m;d.persistentId=9;d.sunVsmSourceGeneration=1;d.baked=&sample;
    SunVsmWorldBounds box;float4 rows;
    AIVERSE_TEST_CHECK(sunVsmBakedRows(m,sample,rows)&&rows.x==1&&rows.y==2);
    AIVERSE_TEST_CHECK(sunVsmCertifyActorDraw(d,box)&&box.lo.x<=-5&&box.hi.x>=12);
    std::vector<NodePose> morphPose(2);d.pose=&morphPose;
    morphPose[0].w[0]=-2.f;
    AIVERSE_TEST_CHECK(sunVsmCertifySkinActorDraw(d,box)&&box.lo.x<=-9);
    morphPose[0].w[0]=1.5f;
    AIVERSE_TEST_CHECK(sunVsmCertifySkinActorDraw(d,box)&&box.hi.x>=15);
    morphPose[0].w[0]=std::numeric_limits<float>::infinity();
    AIVERSE_TEST_CHECK(!sunVsmCertifySkinActorDraw(d,box));
    morphPose[0].w[0]=0.f;
    ModelDraw transient=d;transient.persistentId=0;transient.sunVsmSourceGeneration=0;
    transient.sunVsmAnimationRevision=0;
    AIVERSE_TEST_CHECK(sunVsmCertifyTransientActorDraw(transient,77,box));
    AIVERSE_TEST_CHECK(!transient.persistentId&&transient.sunVsmSourceGeneration==77&&
        transient.sunVsmAnimationRevision==m.sunVsmBakedCatalog->generation);
    AIVERSE_TEST_CHECK(!sunVsmCertifyTransientActorDraw(transient,78,box));
    sample.loopB=true;
    AIVERSE_TEST_CHECK(sunVsmBakedRows(m,sample,rows)&&rows.y==1);
    sample.timeB=-1;AIVERSE_TEST_CHECK(!sunVsmBakedSampleBounds(m,sample,box));
    sample.timeB=1;b.tex={4};AIVERSE_TEST_CHECK(!sunVsmCertifySkinActorDraw(d,box));
    b.tex={3};m.markGeometryChanged();AIVERSE_TEST_CHECK(!sunVsmBakedSampleBounds(m,sample,box));
}
void morphActorBounds(){
    const SunVsmWorldBounds base{{0,0,0},{1,1,1}};
    const std::array<SunVsmWorldBounds,2> delta{{{{-1,0,0},{2,0,0}},{{0,1,0},{0,3,0}}}};
    const float weights[]={-2.f,1.5f};
    SunVsmWorldBounds box;
    AIVERSE_TEST_CHECK(sunVsmMorphBox(base,delta,weights,box));
    AIVERSE_TEST_CHECK(box.lo.x<=-4&&box.hi.x>=3&&box.lo.y<=1.5f&&box.hi.y>=5.5f);
    const float invalid[]={std::numeric_limits<float>::infinity(),0};
    AIVERSE_TEST_CHECK(!sunVsmMorphBox(base,delta,invalid,box));
    Model m;m.vb={1};m.ib={2};m.morphTex={3};m.morphTexWidth=2048;
    m.batching.autoLod=false;m.nodes.resize(1);m.nodes[0].mesh=0;
    m.order={0};m.bindWorld.resize(1);m.meshes.resize(1);m.meshes[0].deformable=true;
    m.materials.resize(1);m.materials[0].shading=ShadingModel::Pbr;
    m.materials[0].alpha=AlphaMode::Opaque;
    auto& p=m.meshes[0].primitives.emplace_back();
    p.indexCount=3;p.vertexCount=3;p.morphTargets=1;p.morphDeltas.resize(18);
    m.vertices.resize(3);m.indices={0,1,2};
    for(size_t i=0;i<3;++i){m.vertices[i].pos={float(i),0,0};p.morphDeltas[i*6]=2.f;}
    m.sunVsmSkinCatalog=captureSunVsmSkinCatalog(m);
    AIVERSE_TEST_CHECK(bool(m.sunVsmSkinCatalog));
    m.vertices.clear();m.indices.clear();p.morphDeltas.clear();
    m.nodes[0].weights[0]=-2.f;
    ModelDraw d;d.model=&m;d.persistentId=9;d.sunVsmSourceGeneration=1;
    AIVERSE_TEST_CHECK(sunVsmCertifyActorDraw(d,box)&&box.lo.x<=-4&&box.hi.x>=-2);
    m.morphTex={4};AIVERSE_TEST_CHECK(!sunVsmCertifySkinActorDraw(d,box));
}
void skinActorBounds(){
    Model m;m.vb={1};m.ib={2};m.batching.autoLod=false;
    m.nodes.resize(3);m.nodes[0].mesh=0;m.nodes[0].skin=0;
    m.order={0,1,2};m.bindWorld.resize(3);m.skins.resize(1);
    m.skins[0].joints={1,2};m.skins[0].inverseBind.resize(2);
    m.meshes.resize(1);m.meshes[0].deformable=true;m.materials.resize(1);
    m.materials[0].shading=ShadingModel::Pbr;m.materials[0].alpha=AlphaMode::Opaque;
    auto& p=m.meshes[0].primitives.emplace_back();
    p.indexCount=3;p.vertexCount=3;p.jointPalette={0,1};
    m.vertices.resize(3);m.indices={0,1,2};
    for(size_t i=0;i<3;++i){
        auto& v=m.vertices[i];v.pos={float(i),0,0};
        v.joints[0]=0;v.joints[1]=1;v.weights[0]=128;v.weights[1]=127;
    }
    m.sunVsmSkinCatalog=captureSunVsmSkinCatalog(m);
    AIVERSE_TEST_CHECK(bool(m.sunVsmSkinCatalog));
    m.vertices.clear();m.indices.clear();
    auto pose=m.bindWorld;pose[1]=mat4::translate({-5,0,0});pose[2]=mat4::translate({10,0,0});
    ModelDraw d;d.model=&m;d.persistentId=9;d.sunVsmSourceGeneration=1;d.nodeWorld=&pose;
    SunVsmWorldBounds box;
    AIVERSE_TEST_CHECK(sunVsmCertifyActorDraw(d,box)&&d.sunVsmAnimationRevision);
    AIVERSE_TEST_CHECK(box.lo.x<=-5&&box.hi.x>=12);
    m.markGeometryChanged();
    AIVERSE_TEST_CHECK(!sunVsmCertifySkinActorDraw(d,box));
    // Same palette plus signed morph displacement before skinning.
    m.vertices.resize(3);m.indices={0,1,2};
    p.morphTargets=1;p.morphDeltas.assign(18,0.f);
    m.morphTex={3};m.morphTexWidth=2048;
    for(size_t i=0;i<3;++i){
        auto& v=m.vertices[i];v.pos={float(i),0,0};
        v.joints[0]=0;v.joints[1]=1;v.weights[0]=128;v.weights[1]=127;
        p.morphDeltas[i*6]=2.f;
    }
    m.sunVsmSkinCatalog=captureSunVsmSkinCatalog(m);
    AIVERSE_TEST_CHECK(bool(m.sunVsmSkinCatalog));
    m.vertices.clear();m.indices.clear();p.morphDeltas.clear();
    m.nodes[0].weights[0]=-2.f;
    AIVERSE_TEST_CHECK(sunVsmCertifyActorDraw(d,box)&&box.lo.x<=-9&&box.hi.x>=8);
    ++p.morphTexel;
    AIVERSE_TEST_CHECK(!sunVsmCertifySkinActorDraw(d,box));
}
void actorCoverage(){
    SunVsmActorRoster roster;
    const SunVsmWorldBounds domain{{-10,-10,-10},{10,10,10}},inside{{0,0,0},{1,1,1}},outside{{0,0,0},{11,1,1}};
    AIVERSE_TEST_CHECK(!roster.begin({2,2},domain));
    AIVERSE_TEST_CHECK(roster.begin({2,1},domain)&&!roster.complete());
    AIVERSE_TEST_CHECK(!roster.consumeAttachment(1,0,inside));
    AIVERSE_TEST_CHECK(roster.begin({2,1},domain));
    AIVERSE_TEST_CHECK(roster.consume(1,inside)&&!roster.complete());
    AIVERSE_TEST_CHECK(roster.consumeAttachment(1,0,inside));
    AIVERSE_TEST_CHECK(roster.consumeAttachment(1,1,inside));
    AIVERSE_TEST_CHECK(roster.consume(2,inside)&&roster.complete());
    AIVERSE_TEST_CHECK(!roster.consumeAttachment(1,0,inside)&&!roster.complete());
    AIVERSE_TEST_CHECK(roster.begin({2},domain)&&roster.consume(2,inside));
    AIVERSE_TEST_CHECK(!roster.consume(2,inside)&&!roster.complete());
    AIVERSE_TEST_CHECK(roster.begin({1},domain)&&!roster.consume(1,outside));
    AIVERSE_TEST_CHECK(roster.begin({1},domain)&&!roster.consume(2,inside));
    Model m;
    m.vb={1};m.ib={2};m.nodes.resize(1);m.nodes[0].mesh=0;
    m.bindWorld={mat4{}};m.order={0};m.meshes.resize(1);m.materials.resize(1);
    m.batching.autoLod=false;
    m.materials[0].shading=ShadingModel::Pbr;m.materials[0].alpha=AlphaMode::Opaque;
    auto& p=m.meshes[0].primitives.emplace_back();
    p.indexCount=3;p.vertexCount=3;p.material=0;p.boundsMin={0,0,0};p.boundsMax={1,1,1};
    ModelDraw d;d.model=&m;d.persistentId=1;d.sunVsmSourceGeneration=1;
    SunVsmWorldBounds actual;
    AIVERSE_TEST_CHECK(sunVsmRigidActorDrawBounds(d,actual));
    std::vector<mat4> pose{mat4::translate({2,0,0})};d.nodeWorld=&pose;
    AIVERSE_TEST_CHECK(sunVsmRigidActorDrawBounds(d,actual)&&actual.lo.x>=1.99f);
    p.morphTargets=1;AIVERSE_TEST_CHECK(!sunVsmRigidActorDrawBounds(d,actual));
    p.morphTargets=0;d.sunVsmSourceGeneration=0;
    AIVERSE_TEST_CHECK(!sunVsmRigidActorDrawBounds(d,actual));
}
void groundCoverage(){
    const auto a=nextSunVsmGroundMeshGeneration(),b=nextSunVsmGroundMeshGeneration();
    AIVERSE_TEST_CHECK(a&&b>a);
    AIVERSE_TEST_CHECK(sunVsmGroundChunkComplete(true,false,true,false,a));
    AIVERSE_TEST_CHECK(!sunVsmGroundChunkComplete(true,true,true,false,a));
    AIVERSE_TEST_CHECK(!sunVsmGroundChunkComplete(true,false,false,false,a));
    AIVERSE_TEST_CHECK(!sunVsmGroundChunkComplete(true,false,true,false,0));
    AIVERSE_TEST_CHECK(sunVsmGroundChunkComplete(false,true,false,false,0));
    AIVERSE_TEST_CHECK(!sunVsmGroundChunkComplete(false,true,true,false,a));
    AIVERSE_TEST_CHECK(!sunVsmGroundChunkComplete(false,false,false,true,a));
    const std::array<uint8_t,3> authored{0,1,0},stale{0,0,0};
    AIVERSE_TEST_CHECK(sunVsmGroundMemoryMatches(authored,authored,3));
    AIVERSE_TEST_CHECK(!sunVsmGroundMemoryMatches(authored,stale,3));
    AIVERSE_TEST_CHECK(!sunVsmGroundMemoryMatches(authored,authored,2));
}
void rigidSurfaceIdentity(){
    Model m;
    m.vb={1};m.ib={2};m.nodes.resize(1);m.nodes[0].mesh=0;
    m.bindWorld={mat4{}};m.order={0};m.meshes.resize(1);m.materials.resize(2);
    m.batching.autoLod=false;
    m.materials[0].shading=ShadingModel::Pbr;
    m.materials[0].alpha=AlphaMode::Opaque;
    m.materials[1].alpha=AlphaMode::Mask; // unused copied material kit slot
    auto& p=m.meshes[0].primitives.emplace_back();
    p.indexCount=3;p.material=0;p.boundsMin={0,0,0};p.boundsMax={1,1,1};
    SunVsmSurfaceReceipt a,b;
    a.fence=b.fence=3;a.revision=b.revision=4;
    AIVERSE_TEST_CHECK(a.add(&m,mat4{})&&b.add(&m,mat4{})&&a.matches(b));
    b.overlays[0]=42;AIVERSE_TEST_CHECK(!a.matches(b));b.overlays[0]=0;
    Model foam;
    foam.vb={5};foam.ib={6};foam.nodes.resize(1);foam.nodes[0].mesh=0;
    foam.bindWorld={mat4{}};foam.order={0};foam.meshes.resize(1);foam.materials.resize(1);
    foam.batching.autoLod=false;
    foam.materials[0].shading=ShadingModel::Pbr;foam.materials[0].alpha=AlphaMode::Blend;
    foam.materials[0].transparent=true;foam.materials[0].castShadow=false;
    auto& fp=foam.meshes[0].primitives.emplace_back();
    fp.indexCount=3;fp.material=0;fp.boundsMin={0,0,0};fp.boundsMax={1,1,1};
    AIVERSE_TEST_CHECK(!a.add(&foam,mat4{})&&a.addNoncastingBlend(&foam,mat4{})&&!a.matches(b));
    AIVERSE_TEST_CHECK(b.addNoncastingBlend(&foam,mat4{})&&a.matches(b));
    foam.materials[0].castShadow=true;
    AIVERSE_TEST_CHECK(!b.addNoncastingBlend(&foam,mat4{}));
    SunVsmEnvelopeBuilder envelope;SunVsmWorldBounds bounds;
    AIVERSE_TEST_CHECK(a.append(envelope)&&envelope.finish(bounds));
    b.models.clear();AIVERSE_TEST_CHECK(b.add(&m,mat4::translate({1,0,0}))&&!a.matches(b));
    b.models.clear();++m.geometryRevision;
    AIVERSE_TEST_CHECK(b.add(&m,mat4{})&&!a.matches(b));
    p.material=1;AIVERSE_TEST_CHECK(!b.add(&m,mat4{}));
}
void nativeTerrainLodSelection(){
    const auto a=nextSunVsmTerrainUpload(),b=nextSunVsmTerrainUpload();
    AIVERSE_TEST_CHECK(a&&b>a);
    const float3 lo{0,0,0},hi{32,5,32};
    const auto near=sunVsmTerrainLodChoice({16,0,16},lo,hi,4,20);
    const auto far=sunVsmTerrainLodChoice({72,0,16},lo,hi,4,20);
    AIVERSE_TEST_CHECK(near.level==0&&near.morph.start==15&&near.morph.end==20);
    AIVERSE_TEST_CHECK(far.level==2&&far.morph.start==60&&far.morph.end==80);
    const auto last=sunVsmTerrainLodChoice({200,0,16},lo,hi,4,20);
    AIVERSE_TEST_CHECK(last.level==3&&last.morph.start==1e9f);
    const auto fixed=sunVsmFixedTerrainMorph();
    const float3 point{10,2,30};
    AIVERSE_TEST_CHECK(sunVsmSamePoint(fixed.position(point,50),point));
    AIVERSE_TEST_CHECK(sunVsmFixedTerrainEye({8192,0,0})&&!sunVsmFixedTerrainEye({8193,0,0}));
    const auto coarse=[](int k){return k==3;};
    const auto fine=[](int k){return k==0;};
    AIVERSE_TEST_CHECK(sunVsmTerrainResidentLevel(near.level,4,coarse)==3);
    AIVERSE_TEST_CHECK(sunVsmTerrainResidentLevel(far.level,4,fine)==0);
    AIVERSE_TEST_CHECK(sunVsmTerrainResidentLevel(0,4,[](int){return false;})==-1);
    AIVERSE_TEST_CHECK(sunVsmTerrainResidentLevel(4,4,coarse)==-1);
}
void sharedCasterCohort(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto& p=tracker.projection();
    auto a=record(1,0,true),b=record(2,1,false);
    const SunVsmWorldBounds x{{1,1,1},{2,2,2}},y{{3,3,3},{4,4,4}};
    SunVsmCasterRoster primary,secondary;
    primary.begin();
    AIVERSE_TEST_CHECK(primary.add(a)&&primary.add(b)&&primary.exclude(x)&&primary.exclude(y)&&primary.seal(p,envelope,true));
    SunVsmCasterCohort cohort;
    AIVERSE_TEST_CHECK(cohort.capture(primary,10)&&cohort.valid()&&!cohort.hasFixedTerrain());
    secondary.begin();
    AIVERSE_TEST_CHECK(secondary.add(b)&&secondary.add(a)&&secondary.exclude(y)&&secondary.exclude(x));
    AIVERSE_TEST_CHECK(cohort.matches(secondary,10)&&!cohort.matches(secondary,11));
    AIVERSE_TEST_CHECK(cohort.compare(secondary,11)==SunVsmCohortComparison::Fence);
    AIVERSE_TEST_CHECK(cohort.drawCount()==2&&cohort.exclusionCount()==2&&cohort.recordStorageBytes()>0);
    secondary.refuse(SunVsmCasterRefusal::Incomplete);
    AIVERSE_TEST_CHECK(cohort.compare(secondary,10)==SunVsmCohortComparison::Refused);
    secondary.begin();AIVERSE_TEST_CHECK(secondary.add(a)&&secondary.add(b)&&secondary.exclude(x));
    AIVERSE_TEST_CHECK(cohort.compare(secondary,10)==SunVsmCohortComparison::Exclusion);
    secondary.begin();++b.geometryRevision;
    AIVERSE_TEST_CHECK(secondary.add(a)&&secondary.add(b)&&secondary.exclude(x)&&secondary.exclude(y));
    AIVERSE_TEST_CHECK(cohort.compare(secondary,10)==SunVsmCohortComparison::Record);
    auto terrain=record(3,0,false);terrain.layout=SunVsmCasterLayout::Terrain;
    terrain.sourceGeneration=1;terrain.terrainVertexCount=4;terrain.terrainFence=10;
    terrain.terrainMorph={0,5,0,10,20};
    primary.begin();AIVERSE_TEST_CHECK(primary.add(terrain)&&primary.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(!cohort.capture(primary,10)&&!cohort.valid());
    terrain.terrainFixedBase=true;terrain.staticCaster=true;terrain.terrainMorph={0,0,0,1e9f,2e9f};
    primary.begin();AIVERSE_TEST_CHECK(primary.add(terrain)&&primary.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(cohort.capture(primary,10)&&cohort.hasFixedTerrain());
    secondary.begin();AIVERSE_TEST_CHECK(secondary.add(terrain)&&cohort.matches(secondary,10));
    ++terrain.terrainFence;secondary.begin();AIVERSE_TEST_CHECK(secondary.add(terrain)&&!cohort.matches(secondary,10));
}
void nativeTerrainIdentity(){
    auto a=record(1,0,false);
    a.layout=SunVsmCasterLayout::Terrain;a.sourceGeneration=1;
    a.terrainVertexCount=4;a.terrainFence=10;a.terrainMorph={0,5,0,10,20};
    AIVERSE_TEST_CHECK(a.valid()&&!sunVsmBatchableAnimation(a));
    auto b=a;++b.terrainFence;
    AIVERSE_TEST_CHECK(b.valid()&&!(a<b)&&!(b<a));
    b.terrainMorph[0]=1;
    AIVERSE_TEST_CHECK(b.valid()&&((a<b)||(b<a)));
    b=a;b.terrainMorph[4]=21;
    AIVERSE_TEST_CHECK(b.valid()&&((a<b)||(b<a)));
    b=a;++b.geometryRevision;
    AIVERSE_TEST_CHECK(b.valid()&&((a<b)||(b<a)));
    b=a;b.staticCaster=true;AIVERSE_TEST_CHECK(!b.valid());
    b=a;b.terrainFence=0;AIVERSE_TEST_CHECK(!b.valid());
    b=a;b.terrainMorph[4]=b.terrainMorph[3];AIVERSE_TEST_CHECK(!b.valid());
    b=a;b.firstIndex=1;AIVERSE_TEST_CHECK(!b.valid());
    b=a;b.layout=SunVsmCasterLayout::Mesh;AIVERSE_TEST_CHECK(!b.valid());
    b=a;b.world[12]=1;AIVERSE_TEST_CHECK(!b.valid());
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto& p=tracker.projection();
    SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    b=a;++b.terrainFence;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.changes().empty());
    roster.accept(p.spaceRevision);
    ++b.terrainFence;b.terrainMorph[0]=1;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().removed==1&&roster.stats().added==1&&
                       roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    auto fixed=a;fixed.terrainFixedBase=true;fixed.staticCaster=true;
    fixed.terrainMorph={0,0,0,1e9f,2e9f};
    AIVERSE_TEST_CHECK(fixed.valid());
    auto invalid=fixed;invalid.terrainMorph[0]=1;AIVERSE_TEST_CHECK(!invalid.valid());
    invalid=fixed;invalid.staticCaster=false;AIVERSE_TEST_CHECK(!invalid.valid());
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto next=fixed;++next.terrainFence;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(next)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.changes().empty());
    roster.accept(p.spaceRevision);
    ++next.terrainFence;++next.geometryRevision;++next.sourceGeneration;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(next)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.staticChanges().size()==2&&roster.dynamicChanges().empty());
}
void packedWindBounds(){
    float calm=0,strong=0,shortBranch=0;
    AIVERSE_TEST_CHECK(sunVsmPackedWindLocalOffset({0,0,0,0},1.f,calm)&&calm>0);
    AIVERSE_TEST_CHECK(sunVsmPackedWindLocalOffset({.5f,.5f,1.f,1.f},1.f,strong)&&strong>calm);
    AIVERSE_TEST_CHECK(sunVsmPackedWindLocalOffset({.5f,.5f,1.f,1.f},.01f,shortBranch)&&shortBranch>strong);
    const double s=std::sqrt(.5),d=3.*s;
    AIVERSE_TEST_CHECK(shortBranch>=4.*(d+.5*d*d/.01)+.08*s);
    AIVERSE_TEST_CHECK(!sunVsmPackedWindLocalOffset({2,0,0,0},1.f,strong)&&
        !sunVsmPackedWindLocalOffset({0,0,0,2},1.f,strong)&&
        !sunVsmPackedWindLocalOffset({0,0,0,0},0.f,strong));
    const auto first=nextSunVsmWindPublication(),second=nextSunVsmWindPublication();
    AIVERSE_TEST_CHECK(first&&second>first);
    SunVsmPackedWindSource proof;proof.generation=first;proof.minLength=1.f;proof.levels=3;
    proof.meshes={2,4,7};proof.local[0]={{-2,0,-2},{2,5,2}};
    proof.local[1]={{-1,0,-1},{1,4,1}};proof.local[2]={{-.5f,0,-.5f},{.5f,3,.5f}};
    SunVsmWorldBounds high,low;
    AIVERSE_TEST_CHECK(proof.bounds(0,2,{0,0,0,0},high)&&proof.bounds(2,7,{0,0,0,0},low)&&high.hi.y>low.hi.y);
    AIVERSE_TEST_CHECK(!proof.bounds(2,4,{0,0,0,0},low)&&!proof.bounds(3,7,{0,0,0,0},low)&&
        !proof.bounds(-1,2,{0,0,0,0},low));
}
void canopyImpostorBounds(){
    SunVsmWorldBounds local{{-1,0,0},{1,3,.02f}},moved;
    AIVERSE_TEST_CHECK(sunVsmCanopyBounds(local,{.5f,-.2f,1,1},moved)&&
        moved.lo.x<=-1.625f&&moved.hi.z>=.27f&&moved.hi.y>=3.f);
    AIVERSE_TEST_CHECK(!sunVsmCanopyBounds(local,{2,0,0,0},moved));
    SunVsmAnimationPacket packet;packet.canopyWind=true;packet.windParameters={.2f,0,1,.5f};
    AIVERSE_TEST_CHECK(packet.valid());
    packet.windTextures[0]={1};AIVERSE_TEST_CHECK(!packet.valid());packet.windTextures[0]={};
    packet.skin=true;AIVERSE_TEST_CHECK(!packet.valid());packet.skin=false;
    auto card=record(42,0,false);card.layout=SunVsmCasterLayout::Model;
    card.sourceGeneration=1;card.animationRevision=1;card.animationPipeline={3};
    card.animation=std::make_shared<SunVsmAnimationPacket>(packet);
    AIVERSE_TEST_CHECK(!card.valid()); // no alpha certificate
    card.alphaEpoch=1;card.alphaBase={4};card.alphaPipeline={3};
    AIVERSE_TEST_CHECK(card.valid()&&!sunVsmBatchableAnimation(card));
    card.animationInstancedPipeline={5};AIVERSE_TEST_CHECK(!card.valid());
}
void rigidPoseBounds(){
    Model m;
    m.nodes.resize(2);m.nodes[0].mesh=0;m.nodes[1].mesh=0;
    m.meshes.resize(1);m.meshes[0].primitives.resize(1);
    auto& prim=m.meshes[0].primitives[0];
    prim.indexCount=3;prim.boundsMin={-1,0,-1};prim.boundsMax={1,2,1};
    std::vector<mat4> pose{mat4{},mat4::translate({5,0,0})};
    SunVsmWorldBounds actual;
    const SunVsmWorldBounds motion{{-10,-10,-10},{10,10,10}};
    AIVERSE_TEST_CHECK(sunVsmRigidPoseBounds(m,mat4{},pose,actual)&&
        sunVsmPoseInsideEnvelope(actual,motion)&&actual.hi.x>=6);
    pose[1]=mat4::translate({8,0,0});
    AIVERSE_TEST_CHECK(sunVsmRigidPoseBounds(m,mat4{},pose,actual)&&
        sunVsmPoseInsideEnvelope(actual,motion)&&actual.hi.x>=9);
    pose[1]=mat4::translate({11,0,0});
    AIVERSE_TEST_CHECK(sunVsmRigidPoseBounds(m,mat4{},pose,actual)&&
        !sunVsmPoseInsideEnvelope(actual,motion));
    AIVERSE_TEST_CHECK(!sunVsmRigidPoseBounds(m,mat4{},std::span<const mat4>(pose.data(),1),actual));
    prim.morphTargets=1;
    AIVERSE_TEST_CHECK(!sunVsmRigidPoseBounds(m,mat4{},pose,actual));
    prim.morphTargets=0;m.nodes[0].skin=0;
    AIVERSE_TEST_CHECK(!sunVsmRigidPoseBounds(m,mat4{},pose,actual));
    // Native preview admission requires an immutable opaque representation.
    // These are synthetic handles; this is a CPU geometry proof, not GPU QA.
    m.nodes[0].skin=-1;
    m.bindWorld={mat4{},mat4::translate({5,0,0})};
    m.materials.resize(1);m.materials[0].shading=ShadingModel::Pbr;
    m.materials[0].alpha=AlphaMode::Opaque;prim.material=0;
    m.batching.autoLod=false;m.vb={1};m.ib={2};
    AIVERSE_TEST_CHECK(sunVsmOpaqueRigidPreviewBounds(m,actual)&&actual.hi.x>=6);
    m.materials[0].alpha=AlphaMode::Mask;
    AIVERSE_TEST_CHECK(!sunVsmOpaqueRigidPreviewBounds(m,actual));
    m.materials[0].alpha=AlphaMode::Opaque;m.nodes[1].runtimeMutable=true;
    AIVERSE_TEST_CHECK(!sunVsmOpaqueRigidPreviewBounds(m,actual));
    m.nodes[1].runtimeMutable=false;m.batching.autoLod=true;
    AIVERSE_TEST_CHECK(!sunVsmOpaqueRigidPreviewBounds(m,actual));
    m.batching.autoLod=false;prim.material=1;
    AIVERSE_TEST_CHECK(!sunVsmOpaqueRigidPreviewBounds(m,actual));
    prim.material=0;m.vb={};
    AIVERSE_TEST_CHECK(!sunVsmOpaqueRigidPreviewBounds(m,actual));
}
void streamedCoverage(){
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    SunVsmProjectionTracker tracker;
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    const auto frame=p.frameAt({0,0,0});
    SunVsmCasterRoster roster;
    const SunVsmWorldBounds missing{{-.1f,0,-.1f},{.1f,20,.1f}};
    roster.begin();
    AIVERSE_TEST_CHECK(roster.exclude(missing)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().excludedSources==1);
    const auto blocked=frame.pageAt(0,0,0);
    const auto pending=frame.pageAt(-.2,-.2,0);
    const auto clean=frame.pageAt(10,10,0);
    AIVERSE_TEST_CHECK(blocked.valid()&&pending.valid()&&clean.valid()&&blocked!=pending);
    for(int level=0;level<kSunVsmLevels;++level)
        AIVERSE_TEST_CHECK(sunVsmPageExcluded(frame.pageAt(0,0,level),roster.excludedLightBounds()));
    SunVsmPageCache cache;
    AIVERSE_TEST_CHECK(cache.initialize(4)&&cache.setFrame(frame));
    const std::array<SunVsmRequest,3> requests{{{blocked,3},{pending,2},{clean,1}}};
    std::vector<SunVsmJob> jobs;
    cache.plan(requests,3,jobs);
    AIVERSE_TEST_CHECK(jobs.size()==3&&cache.finish(jobs[0],true)&&cache.finish(jobs[2],true));
    AIVERSE_TEST_CHECK(cache.setExcludedBounds(roster.excludedLightBounds()));
    AIVERSE_TEST_CHECK(!cache.resolve(blocked).valid()&&cache.resolve(clean).valid());
    AIVERSE_TEST_CHECK(!cache.finish(jobs[1],true)); // late write cannot reappear
    cache.plan(requests,3,jobs);
    AIVERSE_TEST_CHECK(jobs.empty()&&cache.planStats().excluded==2);
    AIVERSE_TEST_CHECK(cache.setExcludedBounds({}));
    cache.plan(requests,3,jobs);
    AIVERSE_TEST_CHECK(jobs.size()==2&&cache.resolve(clean).valid());
    roster.begin();
    AIVERSE_TEST_CHECK(roster.exclude({{101,0,0},{102,1,1}})&&!roster.seal(p,envelope,true));
    roster.begin();
    for(size_t i=0;i<kSunVsmMaxExcludedBounds;++i)AIVERSE_TEST_CHECK(roster.exclude(missing));
    AIVERSE_TEST_CHECK(!roster.exclude(missing)&&!roster.seal(p,envelope,true));
}
void strataPageLeaves(){
    std::vector<ModelVertex> vertices(6);
    vertices[0].pos={.1f,0,.1f};vertices[1].pos={.3f,0,.1f};vertices[2].pos={.1f,0,.3f};
    vertices[3].pos={10.1f,0,.1f};vertices[4].pos={10.3f,0,.1f};vertices[5].pos={10.1f,0,.3f};
    const std::vector<uint32_t> original{0,1,2,3,4,5};
    strata::Asset asset;
    asset.roots={0,1};asset.nodes.resize(2);asset.bounds.resize(2);
    asset.indices={1,2,0,4,5,3}; // cyclic rotations preserve oriented triangles
    for(size_t n=0;n<2;++n){
        asset.nodes[n].firstIndex=uint32_t(n*3);
        asset.nodes[n].indexCount=3;asset.nodes[n].resident=true;
        const float x=n?10.f:0.f;
        asset.bounds[n]={{x,0,0},{x+.5f,0,.5f}};
    }
    std::vector<SunVsmStrataLeaf> leaves;
    AIVERSE_TEST_CHECK(sunVsmBuildStrataLeaves(asset,original,vertices,leaves)&&leaves.size()==2);
    SunVsmProjectionTracker tracker;
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},{{-20,-20,-20},{20,20,20}},1));
    const auto p=tracker.projection();const auto frame=p.frameAt({0,0,0});
    std::vector<SunVsmBounds> projected;
    AIVERSE_TEST_CHECK(sunVsmProjectStrataLeaves(leaves,mat4{},p,projected));
    const auto q=p.project(vertices[0].pos);
    std::vector<SunVsmStrataPageRange> selected;
    AIVERSE_TEST_CHECK(sunVsmSelectStrataPageRanges(leaves,projected,frame.pageAt(q.x,q.y,0),selected)&&
        selected.size()==1&&selected[0].firstIndex==0&&selected[0].indexCount==3);
    const auto coarse=frame.pageAt(q.x,q.y,7);
    // A wide page can merge contiguous leaf ranges; no simplified parents.
    const std::vector<SunVsmBounds> both{projected[0],projected[0]};
    AIVERSE_TEST_CHECK(sunVsmSelectStrataPageRanges(leaves,both,coarse,selected)&&
        selected.size()==1&&selected[0].indexCount==6);
    const auto empty=frame.pageAt(25,25,0);
    AIVERSE_TEST_CHECK(sunVsmSelectStrataPageRanges(leaves,projected,empty,selected)&&selected.empty());
    // The same exact oriented leaf proof can be projected into a spot or
    // individual cube face. A leaf outside the frustum is not an error.
    for(bool point:{false,true}){
        VirtualShadowMapIdentity id{91,1,1,point?VirtualShadowLightKind::Point:VirtualShadowLightKind::Spot,
            uint8_t(point?3:0)};
        LocalShadowProjection lp;
        AIVERSE_TEST_CHECK(point?localShadowPointProjection(id,{0,5,0},.1f,30,lp):
            localShadowSpotProjection(id,{0,5,0},{0,-1,0},.70710678f,.1f,30,lp));
        LocalVsmStrataProjection projectedLocal;
        AIVERSE_TEST_CHECK(localVsmProjectStrataLeaves(leaves,mat4{},lp,projectedLocal)&&
            projectedLocal.leaves[0].coverage==LocalShadowCoverage::Intersects&&
            projectedLocal.leaves[1].coverage==LocalShadowCoverage::Outside);
        float2 uv;float depth;
        AIVERSE_TEST_CHECK(lp.receiver(vertices[0].pos,uv,depth));
        LocalShadowFrame lf;lf.maps[0]=id;
        const auto page=lf.pageAt(0,uv.x,uv.y);
        size_t remaining=2;
        AIVERSE_TEST_CHECK(localVsmSelectStrataPageRanges(leaves,projectedLocal,page,remaining,selected)&&
            remaining==0&&selected.size()==1&&selected[0].firstIndex==0&&selected[0].indexCount==3);
        AIVERSE_TEST_CHECK(!localVsmSelectStrataPageRanges(leaves,projectedLocal,page,remaining,selected)&&selected.empty());
        remaining=2;
        AIVERSE_TEST_CHECK(localVsmSelectStrataPageRanges(leaves,projectedLocal,lf.pageAt(0,0,0),remaining,selected)&&selected.empty());
        auto other=page;other.map.projectionRevision++;
        remaining=2;
        AIVERSE_TEST_CHECK(!localVsmSelectStrataPageRanges(leaves,projectedLocal,other,remaining,selected)&&selected.empty());
        // Near-plane crossings must never be treated as an empty leaf.
        const std::array<SunVsmStrataLeaf,1> crossing{{{0,3,{{-.1f,4.8f,-.1f},{.1f,5.1f,.1f}}}}};
        AIVERSE_TEST_CHECK(localVsmProjectStrataLeaves(crossing,mat4{},lp,projectedLocal)&&
            projectedLocal.leaves[0].coverage==LocalShadowCoverage::Intersects&&
            projectedLocal.leaves[0].bounds.minX==0&&projectedLocal.leaves[0].bounds.maxX==1);
    }
    std::swap(asset.indices[0],asset.indices[1]);
    AIVERSE_TEST_CHECK(!sunVsmBuildStrataLeaves(asset,original,vertices,leaves)&&leaves.empty());
    std::swap(asset.indices[0],asset.indices[1]);
    asset.bounds[0].max[0]=.15f;
    AIVERSE_TEST_CHECK(!sunVsmBuildStrataLeaves(asset,original,vertices,leaves));
    asset.bounds[0].max[0]=.5f;asset.nodes[0].resident=false;
    AIVERSE_TEST_CHECK(!sunVsmBuildStrataLeaves(asset,original,vertices,leaves));
}
void strataPageTree(){
    // Deliberately permute spatial positions relative to index order.
    // The hierarchy must produce exactly the linear reference ranges.
    std::vector<SunVsmStrataLeaf> leaves;
    std::vector<SunVsmBounds> bounds;
    constexpr size_t count=256;
    for(size_t i=0;i<count;++i){
        const auto j=(i*73)%count;
        const double x=double(j%16)*2-16.0,y=double(j/16)*2-16.0;
        leaves.push_back({uint32_t(i*3),3,{}});
        bounds.push_back({x,y,x+.35,y+.35});
    }
    SunVsmStrataPageTree tree;
    AIVERSE_TEST_CHECK(tree.build(leaves,bounds)&&tree.valid());
    const auto frame=SunVsmFrame::at(0,0,1);
    std::vector<SunVsmStrataPageRange> linear,selected;
    size_t visits=0;
    for(int l=0;l<kSunVsmLevels;++l){
        for(int x=-12;x<=12;x+=3)for(int y=-12;y<=12;y+=3){
            const auto page=frame.pageAt(x,y,l);
            AIVERSE_TEST_CHECK(page.valid());
            AIVERSE_TEST_CHECK(sunVsmSelectStrataPageRanges(leaves,bounds,page,linear));
            AIVERSE_TEST_CHECK(tree.select(leaves,bounds,page,selected,visits));
            AIVERSE_TEST_CHECK(selected.size()==linear.size());
            for(size_t i=0;i<linear.size();++i)
                AIVERSE_TEST_CHECK(selected[i].firstIndex==linear[i].firstIndex&&
                    selected[i].indexCount==linear[i].indexCount);
        }
    }
    const auto near=frame.pageAt(-15.9,-15.9,0);
    AIVERSE_TEST_CHECK(tree.select(leaves,bounds,near,selected,visits)&&
        !selected.empty()&&visits<count);
    AIVERSE_TEST_CHECK(!tree.select(leaves,bounds,near,selected,visits,1)&&
        selected.empty()&&visits==1);
    bounds[0].minX=100;
    AIVERSE_TEST_CHECK(!tree.build(leaves,bounds)&&!tree.valid());
    AIVERSE_TEST_CHECK(!tree.select(leaves,bounds,near,selected,visits)&&selected.empty());
}
void strataStreamRanges(){
    auto leaves=std::make_shared<const std::vector<SunVsmStrataLeaf>>(
        std::vector<SunVsmStrataLeaf>{{0,3,{}},{3,6,{}},{12,3,{}}});
    auto epoch=std::make_shared<const uint8_t>(0);
    SunVsmStrataBinding binding;
    binding.index={2};binding.leaves=leaves;
    binding.residentRanges=std::make_shared<const std::vector<SunVsmStrataPageRange>>(
        std::vector<SunVsmStrataPageRange>{{30,3},{100,6},{}});
    binding.residencyEpoch=epoch;
    std::vector<SunVsmStrataPageRange> result;
    const std::array<SunVsmStrataPageRange,1> joined{{{0,9}}},missing{{{12,3}}};
    AIVERSE_TEST_CHECK(sunVsmResolveStrataRanges(binding,joined,result)&&
        result.size()==2&&result[0].firstIndex==30&&result[1].firstIndex==100);
    AIVERSE_TEST_CHECK(!sunVsmResolveStrataRanges(binding,joined,result,1)&&result.empty());
    AIVERSE_TEST_CHECK(!sunVsmResolveStrataRanges(binding,missing,result)&&result.empty());
    AIVERSE_TEST_CHECK(sunVsmResolveStrataRanges(binding,{},result)&&result.empty());
    binding.residentRanges=std::make_shared<const std::vector<SunVsmStrataPageRange>>(
        std::vector<SunVsmStrataPageRange>{{30,3},{33,6},{200,3}});
    AIVERSE_TEST_CHECK(sunVsmResolveStrataRanges(binding,joined,result)&&
        result.size()==1&&result[0].firstIndex==30&&result[0].indexCount==9);
    epoch.reset();
    AIVERSE_TEST_CHECK(!binding.valid()&&!sunVsmResolveStrataRanges(binding,joined,result)&&result.empty());
    binding.residentRanges.reset();binding.firstIndex=17;
    AIVERSE_TEST_CHECK(sunVsmResolveStrataRanges(binding,joined,result)&&
        result.size()==1&&result[0].firstIndex==17&&result[0].indexCount==9);
}
void strataReceiverDemands(){
    const std::vector<SunVsmStrataLeaf> leaves{
        {0,3,{},10},{3,3,{},11},{6,3,{},12}};
    const std::vector<SunVsmBounds> bounds{
        {.1,.1,.2,.2},{3.1,.1,3.2,.2},{10.1,.1,10.2,.2}};
    const auto frame=SunVsmFrame::at(0,0,1);
    const std::array<SunVsmRequest,2> req{{
        {frame.pageAt(3.1,.1,0),100},{frame.pageAt(.1,.1,0),50}}};
    std::vector<SunVsmStrataDemandHit> hits;
    size_t tests=100;
    AIVERSE_TEST_CHECK(sunVsmCollectStrataDemandHits(leaves,bounds,req,frame,tests,10,hits));
    AIVERSE_TEST_CHECK(hits.size()==2&&hits[0].node==11&&hits[1].node==10&&
        hits[0].priority>hits[1].priority&&hits[0].priority<2.f);
    tests=100;
    AIVERSE_TEST_CHECK(sunVsmCollectStrataDemandHits(leaves,bounds,req,frame,tests,1,hits)&&
        hits.size()==1&&hits[0].node==11);
    tests=1;
    AIVERSE_TEST_CHECK(!sunVsmCollectStrataDemandHits(leaves,bounds,req,frame,tests,10,hits)&&hits.empty());
    const std::array<SunVsmRequest,1> outside{{{SunVsmPage{0,10000,10000},100}}};
    tests=100;
    AIVERSE_TEST_CHECK(sunVsmCollectStrataDemandHits(leaves,bounds,outside,frame,tests,10,hits)&&hits.empty());
}
void predeformedStreamIdentity(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    const auto fixed=record(1,0,true);
    auto stream=record(2,10,false);
    stream.layout=SunVsmCasterLayout::Model;
    stream.sourceGeneration=37;stream.vertexStreamRevision=1;stream.vertexStreamCount=8;
    AIVERSE_TEST_CHECK(stream.valid());
    SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(stream)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto changed=stream;++changed.vertexStreamRevision;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(changed)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(!roster.stats().fullInvalidation&&roster.stats().unchanged==1&&
        roster.stats().removed==1&&roster.stats().added==1&&
        roster.staticChanges().empty()&&roster.dynamicChanges().size()==2);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(changed)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==2&&roster.changes().empty());
    changed.staticCaster=true;AIVERSE_TEST_CHECK(!changed.valid());
    changed.staticCaster=false;changed.vertexStreamCount=0;AIVERSE_TEST_CHECK(!changed.valid());
    changed.vertexStreamCount=8;changed.sourceGeneration=0;AIVERSE_TEST_CHECK(!changed.valid());
}
void shaderAnimationIdentity(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    auto a=record(2,10,false);a.layout=SunVsmCasterLayout::Model;
    a.sourceGeneration=12;a.animationRevision=1;a.animationPipeline={3};
    auto pose=std::make_shared<SunVsmAnimationPacket>();pose->skin=true;
    pose->joints[0]=pose->joints[5]=pose->joints[10]=1;
    a.animation=pose;
    const auto fixed=record(1,0,true);
    SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(a.valid()&&roster.add(fixed)&&roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto b=a;auto next=std::make_shared<SunVsmAnimationPacket>(*pose);next->joints[3]=.25f;b.animation=next;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    b.animation=std::make_shared<const SunVsmAnimationPacket>(*next); // same values, different allocation
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==2&&roster.changes().empty());
    b.staticCaster=true;AIVERSE_TEST_CHECK(!b.valid());b.staticCaster=false;
    b.animationRevision=0;AIVERSE_TEST_CHECK(!b.valid());b.animationRevision=1;
    auto bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->joints[0]=std::numeric_limits<float>::quiet_NaN();
    b.animation=bad;AIVERSE_TEST_CHECK(!b.valid());
    auto morph=std::make_shared<SunVsmAnimationPacket>(*next);morph->morph=true;morph->morphTexture={4};
    morph->weights[0]=.5f;morph->weights[130]=8;morph->weights[131]=1;
    morph->weights[132]=16;morph->weights[133]=1;
    b.animation=morph;AIVERSE_TEST_CHECK(b.valid());
    auto malformed=std::make_shared<SunVsmAnimationPacket>(*morph);
    malformed->weights[128]=-1;b.animation=malformed;AIVERSE_TEST_CHECK(!b.valid());
    malformed=std::make_shared<SunVsmAnimationPacket>(*morph);
    malformed->weights[64]=1;b.animation=malformed;AIVERSE_TEST_CHECK(!b.valid());
    malformed=std::make_shared<SunVsmAnimationPacket>(*morph);
    malformed->weights[133]=1.5f;b.animation=malformed;AIVERSE_TEST_CHECK(!b.valid());
    a.vertexStreamRevision=3;a.vertexStreamCount=8;
    AIVERSE_TEST_CHECK(a.valid()&&!sunVsmBatchableAnimation(a));
    auto combined=a;combined.animation=next;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(combined)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    ++combined.vertexStreamRevision;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(combined)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    combined.animation=morph;AIVERSE_TEST_CHECK(!combined.valid());
    combined.animation=next;combined.animationInstancedPipeline={4};AIVERSE_TEST_CHECK(!combined.valid());
}
void bakedAnimationIdentity(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    auto a=record(2,10,false);a.layout=SunVsmCasterLayout::Model;
    a.sourceGeneration=12;a.animationRevision=1;a.animationPipeline={3};
    auto baked=std::make_shared<SunVsmAnimationPacket>();baked->baked=true;baked->bakedTexture={5};
    baked->bakedJoints=2;baked->bakedRows=8;baked->bakedPaletteCount=2;baked->bakedPalette[1]=1;
    baked->bakedSample={1,4,.25f,0};a.animation=baked;
    const auto fixed=record(1,0,true);SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(a.valid()&&roster.add(fixed)&&roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto b=a;auto next=std::make_shared<SunVsmAnimationPacket>(*baked);next->bakedSample[2]=.75f;b.animation=next;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    b.animation=std::make_shared<const SunVsmAnimationPacket>(*next);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==2&&roster.changes().empty());
    auto bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->bakedSample[0]=8;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->bakedPalette[1]=2;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->skin=true;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->bakedTexture={};b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
}
void animatedMaskIdentity(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    auto a=record(2,10,false);a.layout=SunVsmCasterLayout::Model;
    a.sourceGeneration=12;a.animationRevision=1;a.animationPipeline={3};
    auto pose=std::make_shared<SunVsmAnimationPacket>();pose->skin=true;
    pose->joints[0]=pose->joints[5]=pose->joints[10]=1;
    a.animation=pose;a.alphaEpoch=1;a.alphaBase={4};a.alphaCoverage={5};a.alphaPipeline={3};
    a.alphaU2[3]=1;a.alphaU2[12]=.5f;
    SunVsmCasterRoster roster;const auto fixed=record(1,0,true);
    roster.begin();AIVERSE_TEST_CHECK(a.valid()&&roster.add(fixed)&&roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto b=a;b.alphaU2[12]=.75f;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    ++b.alphaEpoch;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    b.alphaPipeline={6};AIVERSE_TEST_CHECK(!b.valid());
    b.alphaPipeline=b.animationPipeline;b.alphaEpoch=0;AIVERSE_TEST_CHECK(!b.valid());
}
void windAnimationIdentity(){
    SunVsmProjectionTracker tracker;
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    auto a=record(2,10,false);a.layout=SunVsmCasterLayout::Model;
    a.sourceGeneration=12;a.animationRevision=1;a.animationPipeline={3};
    auto wind=std::make_shared<SunVsmAnimationPacket>();wind->windRig=true;
    wind->windTextures={aiverse::gfx::TextureHandle{5},aiverse::gfx::TextureHandle{6}};
    wind->windHeights={1,2};wind->windParameters={.2f,.1f,1.f,.5f};a.animation=wind;
    const auto fixed=record(1,0,true);SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(a.valid()&&roster.add(fixed)&&roster.add(a)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto b=a;auto next=std::make_shared<SunVsmAnimationPacket>(*wind);next->windParameters[2]=2;b.animation=next;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==1&&roster.dynamicChanges().size()==2&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    b.animation=std::make_shared<const SunVsmAnimationPacket>(*next);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(fixed)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==2&&roster.changes().empty());
    auto bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->windHeights[1]=33;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->windTextures[0]={};b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->windParameters[3]=2;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
    bad=std::make_shared<SunVsmAnimationPacket>(*next);bad->skin=true;b.animation=bad;
    AIVERSE_TEST_CHECK(!b.valid());
}
void pageAnimationBatch(){
    auto a=record(1,0,false);a.layout=SunVsmCasterLayout::Model;
    a.sourceGeneration=1;a.animationRevision=1;a.animationPipeline={3};a.animationInstancedPipeline={4};
    auto p=std::make_shared<SunVsmAnimationPacket>();p->baked=true;p->bakedTexture={5};
    p->bakedJoints=1;p->bakedRows=8;p->bakedPaletteCount=1;p->bakedSample={1,2,.25f,0};a.animation=p;
    auto b=a;b.instance=2;auto q=std::make_shared<SunVsmAnimationPacket>(*p);q->bakedSample={3,4,.75f,0};b.animation=q;
    auto c=b;c.instance=3;c.animationRevision=2;
    AIVERSE_TEST_CHECK(a.valid()&&b.valid()&&sunVsmCompatibleAnimationBatch(a,b)&&!sunVsmCompatibleAnimationBatch(a,c));
    auto masked=b;masked.alphaEpoch=1;masked.alphaBase={6};masked.alphaPipeline={3};
    AIVERSE_TEST_CHECK(masked.valid()&&!sunVsmCompatibleAnimationBatch(a,masked));
    auto missing=b;missing.animationInstancedPipeline={};
    AIVERSE_TEST_CHECK(!sunVsmBatchableAnimation(missing));
    size_t singles=0,batches=0;
    SunVsmSingleDraw single=[&](const SunVsmCasterDraw&,const mat4&){++singles;return true;};
    SunVsmInstanceDraw instanced=[&](std::span<const SunVsmCasterDraw* const> members,const mat4&){
        AIVERSE_TEST_CHECK(members.size()==2&&members[0]==&a&&members[1]==&b);
        ++batches;return true;
    };
    SunVsmInstanceBatchStats stats;
    SunVsmPageAnimationBatch batch(single,instanced,2,stats);
    AIVERSE_TEST_CHECK(batch.append(a,mat4{})&&batch.append(b,mat4{})&&batch.append(c,mat4{})&&batch.flush(mat4{}));
    AIVERSE_TEST_CHECK(singles==1&&batches==1&&stats.draws==1&&stats.members==2&&stats.savedDraws==1);
    SunVsmInstanceDraw fail=[](std::span<const SunVsmCasterDraw* const>,const mat4&){return false;};
    SunVsmPageAnimationBatch failing(single,fail,2,stats);
    AIVERSE_TEST_CHECK(failing.append(a,mat4{})&&failing.append(b,mat4{})&&!failing.flush(mat4{}));
    AIVERSE_TEST_CHECK(stats.draws==1&&singles==1);
    AIVERSE_TEST_CHECK(failing.flush(mat4{})); // failed batch never carried to another page
}
void sharedShadowBudget(){
    AIVERSE_TEST_CHECK(VirtualShadowPoolBudget{}.valid());
    const VirtualShadowPoolBudget compact{1024,384,256};
    const VirtualShadowPoolBudget overflow{1023,384,256};
    const VirtualShadowPoolBudget invalid{4097,384,256};
    AIVERSE_TEST_CHECK(compact.valid()&&!overflow.valid()&&!invalid.valid());
    for(size_t total=0;total<=32;++total){
        const auto even=virtualShadowDirectionalQuota(total,true,true,2);
        const auto odd=virtualShadowDirectionalQuota(total,true,true,3);
        AIVERSE_TEST_CHECK(even<=total&&odd<=total&&even+odd==total);
        AIVERSE_TEST_CHECK(virtualShadowDirectionalQuota(total,true,false,2)==total&&
            virtualShadowDirectionalQuota(total,false,true,2)==0);
        for(size_t actual=0;actual<=even;++actual)
            AIVERSE_TEST_CHECK(actual+sunVsmRemainingPageBudget(total,actual)==total);
    }
}
void run(){
    sharedShadowBudget();
    predeformedStreamIdentity();
    shaderAnimationIdentity();
    bakedAnimationIdentity();
    animatedMaskIdentity();
    windAnimationIdentity();
    pageAnimationBatch();
    strataReceiverDemands();
    strataStreamRanges();
    strataPageTree();
    strataPageLeaves();
    rigidPoseBounds();
    packedWindBounds();
    canopyImpostorBounds();
    streamedCoverage();
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(32,false,0,9,false,true)==16);
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(32,true,0,9,false,true)==8);
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(32,true,9,0,true,false)==24);
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(32,true,9,9,false,false)==16);
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(32,true,0,0,false,false)==16);
    AIVERSE_TEST_CHECK(sunVsmSplitStaticBudget(0,true,9,0,true,false)==0);
    for(size_t jobs=0;jobs<=32;++jobs)
        AIVERSE_TEST_CHECK(jobs+sunVsmRemainingPageBudget(32,jobs)==32);
    AIVERSE_TEST_CHECK(sunVsmRemainingPageBudget(32,99)==0);
    const SunVsmWorldBounds envelope{{-100,-100,-100},{100,100,100}};
    SunVsmProjectionTracker tracker;
    AIVERSE_TEST_CHECK(tracker.update({0,1,0},envelope,1));
    const auto p=tracker.projection();
    const auto a=record(1,0),b=record(2,10,false),c=record(3,-10);
    SunVsmCasterRoster roster;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(b)&&roster.add(c));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&roster.stats().fullInvalidation);
    AIVERSE_TEST_CHECK(roster.stats().staticCasters==2&&roster.stats().dynamicCasters==1);
    roster.accept(p.spaceRevision);
    // Reordering and camera pan are not changes to sun-space geometry.
    roster.begin();AIVERSE_TEST_CHECK(roster.add(c)&&roster.add(a)&&roster.add(b));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&!roster.stats().fullInvalidation);
    AIVERSE_TEST_CHECK(roster.stats().unchanged==3&&roster.changes().empty());
    roster.accept(p.spaceRevision);
    const auto moved=record(2,20,false);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(moved));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&!roster.stats().fullInvalidation);
    AIVERSE_TEST_CHECK(roster.stats().removed==2&&roster.stats().added==1&&
                       roster.stats().unchanged==1&&roster.changes().size()==3);
    const auto oldPoint=p.project({10.2f,.5f,.2f}),newPoint=p.project({20.2f,.5f,.2f});
    const auto frame=p.frameAt({0,0,0});
    const auto oldPage=frame.pageAt(oldPoint.x,oldPoint.y,0),newPage=frame.pageAt(newPoint.x,newPoint.y,0);
    bool oldDirty=false,newDirty=false;
    for(const auto& d:roster.changes()){oldDirty|=d.oldBounds.touches(oldPage);newDirty|=d.newBounds.touches(newPage);}
    AIVERSE_TEST_CHECK(oldDirty&&newDirty);
    roster.accept(p.spaceRevision);
    // A replacement may reuse both handle IDs and Model-local revisions.
    // Its owner generation is independent of the global light/world epoch.
    auto replaced=moved;replaced.sourceGeneration=73;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(replaced)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(!roster.stats().fullInvalidation&&roster.stats().unchanged==1&&
        roster.staticChanges().empty()&&roster.dynamicChanges().size()==2);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(moved)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    // Same buffer IDs, changed revision: never accept stale depth.
    roster.begin();AIVERSE_TEST_CHECK(roster.add(record(1,0,true,2))&&roster.add(moved));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&roster.changes().size()==2);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a));
    roster.refuse(SunVsmCasterRefusal::UnsupportedMaterial);
    AIVERSE_TEST_CHECK(!roster.seal(p,envelope,true));
    // Recovery must invalidate every old page, not reuse the incomplete view.
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&roster.stats().fullInvalidation);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(record(5,101)));
    AIVERSE_TEST_CHECK(!roster.seal(p,envelope,true)&&roster.stats().refusal==SunVsmCasterRefusal::Bounds);
    // Exact repeated anonymous draws are a multiset; one removal dirties once.
    roster.begin();auto anonymous=record(0,1);
    AIVERSE_TEST_CHECK(roster.add(anonymous)&&roster.add(anonymous)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(anonymous)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().removed==1&&roster.stats().unchanged==1&&roster.changes().size()==1);
    roster.accept(p.spaceRevision);
    // Alpha identity is exact by value, independent of temporary PSO handles.
    auto mask=record(9,2);mask.layout=SunVsmCasterLayout::Model;
    mask.alphaEpoch=1;mask.alphaBase={3};mask.alphaPipeline={4};
    mask.alphaU2[3]=1;mask.alphaU2[12]=.5f;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(mask)&&roster.seal(p,envelope,true));
    roster.accept(p.spaceRevision);
    auto checkEdit=[&](SunVsmCasterDraw next){
        roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(next)&&roster.seal(p,envelope,true));
        AIVERSE_TEST_CHECK(!roster.stats().fullInvalidation&&roster.stats().unchanged==1&&
                           roster.stats().removed==1&&roster.stats().added==1&&roster.changes().size()==2);
        roster.accept(p.spaceRevision);mask=next;
    };
    auto changed=mask;changed.alphaU2[12]=.75f;checkEdit(changed); // live cutoff
    changed=mask;changed.alphaU2[16]=.25f;checkEdit(changed); // live UV offset
    changed=mask;changed.alphaBase={5};checkEdit(changed); // texture replacement
    changed=mask;changed.alphaCoverage={6};checkEdit(changed); // R8 route
    changed=mask;++changed.alphaEpoch;checkEdit(changed); // in-place content/sampler
    changed=mask;changed.alphaPipeline={7};
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(changed)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().unchanged==2&&roster.changes().empty());
    roster.accept(p.spaceRevision);
    changed.alphaEpoch=0;
    roster.begin();AIVERSE_TEST_CHECK(!roster.add(changed)&&!roster.seal(p,envelope,true));
    // Domain-local changes, reclassification and overflow are independent.
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(b)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().staticFullInvalidation&&roster.stats().dynamicFullInvalidation);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(moved)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.staticChanges().empty()&&roster.dynamicChanges().size()==2&&
                       !roster.stats().staticFullInvalidation&&!roster.stats().dynamicFullInvalidation);
    roster.accept(p.spaceRevision);
    auto promoted=moved;promoted.staticCaster=true;
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(promoted)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.staticChanges().size()==1&&roster.dynamicChanges().size()==1);
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(promoted));
    for(size_t i=0;i<kSunVsmMaxCasterChanges+1;++i)AIVERSE_TEST_CHECK(roster.add(record(i+10,2,false)));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&roster.stats().fullInvalidation&&
        roster.stats().dynamicFullInvalidation&&!roster.stats().staticFullInvalidation&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(roster.add(a)&&roster.add(promoted)&&roster.seal(p,envelope,true));
    AIVERSE_TEST_CHECK(roster.stats().dynamicFullInvalidation&&!roster.stats().staticFullInvalidation&&roster.staticChanges().empty());
    roster.accept(p.spaceRevision);
    // Bounded local invalidation; a mass edit becomes a full refresh.
    roster.begin();for(size_t i=0;i<kSunVsmMaxCasterChanges+1;++i)AIVERSE_TEST_CHECK(roster.add(record(i+10,2)));
    AIVERSE_TEST_CHECK(roster.seal(p,envelope,true)&&roster.stats().fullInvalidation&&roster.changes().empty());
    roster.accept(p.spaceRevision);
    roster.begin();AIVERSE_TEST_CHECK(!roster.seal(p,envelope,false));
}
}
int main(){
    try{bakedActorBounds();morphActorBounds();skinActorBounds();actorCoverage();groundCoverage();rigidSurfaceIdentity();nativeTerrainLodSelection();sharedCasterCohort();nativeTerrainIdentity();run();}
    catch(const std::exception& e){std::fprintf(stderr,"Sun VSM caster roster: %s\n",e.what());return 1;}
    std::puts("Sun VSM exact caster roster, old/new invalidation and coverage refusal OK");return 0;
}
