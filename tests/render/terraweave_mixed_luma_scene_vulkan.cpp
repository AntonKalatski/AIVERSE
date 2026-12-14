// Native mixed-scene integration: actual loaded WorldScene, selected GeometryScene,
// hierarchy-derived ECS ModelDraw, masked terrain and the checked Luma receiver.
// Native framebuffer probes also exercise the displaced receiver paths.
#include "engine/world/TerraWeaveNativeSceneDraw.h"
#include "engine/world/TerraWeaveClipmapHeightSource.h"
#include "engine/render/EcsLumaModelRender.h"
#include "engine/render/Prisma.h"
#include "engine/render/StrataModelAdapter.h"
#include "engine/render/TerrainControlMacroAssetPublication.h"
#include "engine/render/TerrainControlRasterPackage.h"
#include "engine/render/TerrainControlRasterGraph.h"
#include "engine/render/MacroResidentNormalBake.h"
#include "engine/buildings/BuildingRenderer3DScene.h"
#if !defined(AIVERSE_TERRAIN_TEST_METAL)
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#if defined(AIVERSE_TERRAIN_TEST_CAVERNS)
#include "FlatCaveLumaFixture.h"
#endif
#include "tests/AlwaysCheck.h"
#include "tests/render/TerraWeaveReceiverPixels.h"
#include "tests/render/TerraWeaveStreamedHeightPixels.h"
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <string_view>
#include <thread>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::terraweave;
#define CHECK(x) AIVERSE_TEST_CHECK(x)

namespace {
constexpr int kSize=16,kWidth=128,kHeight=128;
constexpr world::Cell kOriginCell{1,0,0};
constexpr GeometryClipmapRenderOriginCm kOrigin{1600,0,0};
constexpr world::Cell kReplaced{1,0,0},kFallback{5,0,0};
constexpr char kChunk[]="{\"terrain\":{\"resolution\":2,\"heights\":[2,2,2,2]}}";

std::unique_ptr<Model> makeQuad(const char* name){
    auto m=std::make_unique<Model>();m->path=name;m->batching.autoLod=false;
    m->vertices.resize(4);
    for(size_t i=0;i<4;++i){
        auto& v=m->vertices[i];
        v.pos={(i&1)?1.f:0.f,(i&2)?1.f:0.f,0.f};v.nrm={0,0,1};
        v.uv={(i&1)?1.f:0.f,(i&2)?1.f:0.f};
    }
    m->indices={0,1,2,1,3,2};
    m->materials.emplace_back();m->materials[0].shading=ShadingModel::Pbr;
    m->materials[0].doubleSided=true;
    Primitive p{};p.material=0;p.indexCount=6;p.vertexCount=4;
    p.boundsMin={0,0,0};p.boundsMax={1,1,0};
    MeshDef mesh;mesh.boundsMin=p.boundsMin;mesh.boundsMax=p.boundsMax;
    mesh.primitives.push_back(p);m->meshes.push_back(std::move(mesh));
    Node node;node.mesh=0;m->nodes.push_back(node);m->finalize();
    return m;
}

Json worldManifest(){
    return Json::parse(R"({"async":true,"version":1,"cellSize":16,"retainLumaCasterGeometry":true,
       "terraweaveGeometryClipmap":{"mode":"preferClipmap","quarterCells":4,"levels":2,"baseSpacingCm":100},
       "assets":{"probe.json":"f7caf1e0d145d69ff89300bf1110654130d45bf41b8194ebd38c47ff80191ea4"},
       "chunks":[{"cell":[1,0,0],"file":"probe.json","reservedBytes":65536},
                 {"cell":[4,0,0],"file":"probe.json","reservedBytes":65536}]})");
}
Json geometryManifest(){
    // GeometryScene instance matrices are in the presentation origin's
    // coordinates, including the deliberately off-camera second instance.
    return Json::parse(R"({"version":1,"retainLumaCasterGeometry":true,
      "strata":{"enabled":true,"select":"all"},
      "instances":[{"id":"near","model":"probe","position":[4,2,5]},
                   {"id":"offcamera","model":"probe","position":[900,2,5]}]})");
}
Camera cameraFor(unsigned index){
    Camera c;c.target={8,0,8};c.distance=18;c.pitch=.8f;
    c.yaw=index%2?.4f:0.f;c.zNear=.1f;c.zFar=100.f;return c;
}
std::string terrainRasterTga(uint8_t side,std::array<uint8_t,4> rgba){
    std::string bytes(18,'\0');bytes[2]=2;bytes[12]=bytes[14]=char(side);
    bytes[16]=32;bytes[17]=40;
    for(int i=0;i<side*side;++i)for(auto channel:{2,1,0,3})bytes.push_back(char(rgba[channel]));
    return bytes;
}
void waitPost(gfx::Device& dev,LumaWeavePostProcess& post,bool gpu){
    CHECK(dev.waitForResourceIdle());
    LumaWeaveScreenMetal::Completion completion;
    for(int i=0;i<12&&!completion.completed;++i){
        dev.beginFrame(kWidth,kHeight);completion=post.pollGpu();dev.endFrame();
    }
    CHECK(completion.completed&&completion.success&&!post.screen().busy());
    CHECK(completion.gpuCasterStatusGated==gpu);
    if(gpu)CHECK(completion.gpuCasterStatusKnown);
}

void run(gfx::Device& dev,bool gpuRoute,bool flatCave=false){
    if(!gpuRoute&&!flatCave)test::streamedTerrainHeightPixels(dev);
    Renderer3D renderer;CHECK(renderer.init(dev));
    renderer.setModelLodEnabled(false);renderer.setTraceEnabled(false);
    renderer.setModelReflectionsEnabled(false);renderer.setReflectionProbesEnabled(false);
    renderer.setRayTracingScene(false);renderer.setSurfaceGBufferRequested(false);
    renderer.setShadowQuality(ShadowQuality::Off);
    renderer.setModelInstancingEnabled(false);renderer.setModelMultiDrawEnabled(false);
    renderer.setGpuAuthoredDrawEnabled(false);
    renderer.lights.setQuality(LightQuality::Off);
    Prisma downstream;CHECK(downstream.init(dev));
    PrismaSettings hdr;hdr.hdr=HdrMode::On;downstream.setSettings(hdr);
    downstream.setEnabled(true);downstream.setQuality(PrismaQuality::High);
    LumaWeavePostProcess post(downstream,renderer.lights);CHECK(post.initialize(dev));
    CHECK(post.screen().pbrAvailable());
    post.setEnabled(true);post.setQuality(LumaWeaveQuality::High);

    // Nonlinear, nonconstant centimetre samples exercise genuine
    // parent interpolation in the selected tile, not a flat invariant.
    EarthworksLayer earth(100,[](int64_t x,int64_t z){
        const int64_t i=(x/100)%7;
        return int32_t(x/100+z/100+i*i);
    });
    TerrainMutationCoordinator terrain(earth,kSize,3);terrain.setLumaCasterGeometryRetention(true);
    SparseTerrainAuthoring occupancy(earth,kSize);
    CHECK(occupancy.ensure(1700,100)&&occupancy.ensure(8100,100));
    world::SpatialWorld spatial;
    const std::vector<world::Cell> residents{kReplaced,kFallback};
    const auto ids=[](world::Cell c){return uint32_t(1000+c.x*100);};
    world::WorldScene worldScene(worldManifest(),[](const std::string& path,std::string& out){
        if(path!="probe.json")return false;out=kChunk;return true;
    });
    const std::array<Vec3,2> observers{{{Real::fromInt(24),{},Real::fromInt(8)},
                                      {Real::fromInt(72),{},Real::fromInt(8)}}};
    GeometryScene geometry;
    if(gpuRoute){
        geometry.setStrataStagingEnabled(true);geometry.setStrataGpuMetadataEnabled(true);
        geometry.setStrataGpuCullingEnabled(true);geometry.setStrataVulkanGpuIndirectEnabled(true);
        // Diagnostic fixture only; the engine's default gates remain off.
        geometry.setStrataVulkanGpuParityGates(true,true);
    }
    auto dynamic=makeQuad("ecs-probe");
    dynamic->materials[0].baseColor={.125f,.75f,.25f,1.f};
    auto shell=makeQuad("building-shell-probe");
    auto leaf=makeQuad("building-leaf-probe");
    auto buildingOwner=std::make_shared<building::BuildingRenderer3DScene>();
    RenderDeviceLifetime deviceLifetime(dev);
    size_t buildingCalls=0;
    bool buildingPoseAccepted=true;
    World ecs;SceneHierarchy hierarchy;
    const Entity parent=ecs.create(),child=ecs.create();
    LocalTransform p,c;p.position={Real::fromInt(990),{},{}};
    c.position={Real::fromInt(10),Real::fromInt(2),Real::fromInt(5)};
    CHECK(hierarchy.attach(ecs,parent,p)&&hierarchy.attach(ecs,child,c));
    CHECK(hierarchy.setParent(ecs,child,parent));hierarchy.update(ecs);
    ecs.add<EcsStaticModelRender>(child,EcsStaticModelRender{1,1});
    auto resolve=[&](uint32_t key)->const Model*{return key==1?dynamic.get():nullptr;};
    auto stable=[&](Entity e)->uint64_t{return e==child?5001:0;};
    bool ownerCurrent=true,embeddedComplete=true;size_t ownerCalls=0,tailCalls=0;
    int tailIdentity=0;
    auto ecsOwner=makeEcsStaticModelLumaOwner(&ecs,ecs,resolve,stable,[&]{return ownerCurrent;});
    const auto ecsSubmit=ecsOwner.submit;
    ecsOwner.submit=[&](Renderer3D& r,GeometryClipmapRenderOriginCm o){++ownerCalls;ecsSubmit(r,o);};
    LumaMixedSceneOwner tail;tail.identity=&tailIdentity;tail.route=LumaMixedSceneOwnerRoute::NonCaster;
    tail.submit=[&](Renderer3D&,GeometryClipmapRenderOriginCm){++tailCalls;};
    tail.current=[](){return true;};
    std::vector<LumaMixedSceneOwner> owners{ecsOwner,tail};

    const auto lattice=worldScene.geometryClipmapManifest().value().topology;
    auto pages=makeEarthworksClipmapHeightPages(earth,64);
    advanceEarthworksClipmapHeights(pages,earth,1);
    const auto stamp=pages.stamp();
    auto clip=std::make_shared<GeometryClipmapGpuRenderer>(lattice,4);
    auto atlas=std::make_shared<TerrainControlAtlasPool>(32,4);
    auto phase=std::make_shared<TerrainControlPhasePool>(4);
    terrain::TerrainMaterialPalette palette;
    palette[0]=terrain::TerrainMaterialSlot{"probe-material",100};
    TerrainControlMap control(100,palette,terrain::packTerrainControl({0,0,0,0,3,true}));
    TerrainControlRasterPackage package,graphPackage;
    auto reliefPool=std::make_shared<TerrainMacroReliefPool>(2);
    TerrainMacroAssetLease terrainMacroAssets;

    dev.beginFrame(kWidth,kHeight);
    CHECK(terrain.publishVisible(dev,spatial,residents,2,ids)==2);
    worldScene.setReplacedTerrainTiles(residents);
    for(int i=0;i<400&&worldScene.status().ready!=2;++i){
        worldScene.update(dev,observers,0);
        if(worldScene.status().ready!=2)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(worldScene.status().ready==2&&worldScene.status().error.empty());
    std::map<std::string,std::unique_ptr<Model>> prepared;
    prepared.emplace("probe",makeQuad("strata-probe"));
    // The fixture owns its synthetic source. Stage it before runtime publication,
    // just as an editor would, so this exercises the real cooked-only route.
    auto staging=std::make_shared<strata::SceneStaging>();
    staging->setAllowPreparedRootLods(true);
    staging->setTolerateSourceSeamDefects(true);
    strata::prepareStrataOnlySource(*prepared.at("probe"));
    CHECK(staging->stage("probe",*prepared.at("probe")));
    geometry.loadPrepared(dev,geometryManifest(),std::move(prepared),2000000,{},std::move(staging));
    geometry.setRuntimeOptions(false,false,false,false);
    CHECK(geometry.stats().instances==2&&geometry.stats().strataPortableSources==1);
    if(gpuRoute)CHECK(geometry.stats().strataGpuIndexedSources==1);
    // Keep an exact height generation for the later retained ECS
    // ModelDraw diagnostic, without changing its ordinary initial material.
    dynamic->images.resize(2);
    for(auto& image:dynamic->images){image.width=image.height=2;image.rgba.assign(16,255);}
    std::vector<uint8_t> modelNormalBytes;
    for(unsigned i=0;i<4;++i)modelNormalBytes.insert(modelNormalBytes.end(),{128,128,255,255});
    const auto modelNormal=std::make_shared<const std::vector<uint8_t>>(std::move(modelNormalBytes));
    dynamic->images[0].name="checked-macro-normal";dynamic->images[0].rgba.clear();
    dynamic->images[0].sharedRgba=modelNormal;
    dynamic->images[0].preserveAlphaCoverage=false;
    dynamic->images[1].retainMacroHeightVisibility=true;
    CHECK(uploadModel(dev,*dynamic,true));
    // Prepare the actual derived composite texture once, not during a
    // checked view. Preserve the source-pixel receipt from the upload.
    Material compositeProfile=dynamic->materials[0];
    compositeProfile.doubleSided=false;compositeProfile.normalTex=0;
    compositeProfile.macro.mode=macro::MaterialMode::Granular;
    compositeProfile.macro.maxDisplacementMetres=.05f;
    compositeProfile.macro.grain={71,.1f,.08f,.08f,.04f,1.f};
    Image derived;
    CHECK(macro::makeResidentNormalReliefImage(dynamic->images[0],compositeProfile,"checked-macro-normal",derived));
    derived.retainMacroHeightVisibility=true;
    CHECK(uploadStandaloneImage(dev,derived));
    compositeProfile.macroDerivedHeightTex=int(dynamic->images.size());
    dynamic->images.push_back(std::move(derived));
    dynamic->markMaterialChanged();
    CHECK(buildingOwner->initializePresentation(dev,renderer,deviceLifetime.lease(),
        [&](const building::BuildingRenderer3DScene::ModelVisitor& visit){return visit(*leaf);},
        [&](uint32_t,const building::BuildingDualLeafGameSession::SubmitLeaf&,std::string*){
            ++buildingCalls;return buildingPoseAccepted;
        },91,nullptr,shell.get(),{Real::fromInt(20),Real::fromInt(2),Real::fromInt(5)}));
    worldScene.setBuildingRenderOwner(buildingOwner);
    worldScene.setBuildingRenderOwner(91,buildingOwner); // same embedded owner drawn once
    auto& grass=terrain.grassRenderer();
    CHECK(grass.setLumaCasterGeometryRetention(true));
    GrassRenderQuality grassQuality;grassQuality.maxBladesPerPatch=4;
    grassQuality.bladeSegments=1;grassQuality.crossedBlades=false;
    grass.setQuality(grassQuality);
    GrassPatch grassPatch;grassPatch.key=42;grassPatch.seed=73;
    grassPatch.bounds={1800,200,2000,400};grassPatch.maximumBlades=4;
    CHECK(grass.update(dev,std::span<const GrassPatch>(&grassPatch,1),
        [](int64_t,int64_t){return int32_t(0);})==1);
    CHECK(!grass.setLumaCasterGeometryRetention(false));
    CHECK(clip->initialize(dev,gfx::PixelFormat::RGBA16F));
    TerrainRasterLayerFiles imported;
    imported.materialAsset="probe-material";imported.domainKey=7;
    imported.profile.mode=macro::MaterialMode::Granular;imported.profile.maxDisplacementMetres=.05f;
    imported.profile.appearance.strength=.6f;imported.profile.appearance.firstScaleMetres=1.f;
    imported.profile.appearance.maxOctaves=4;imported.profile.appearance.pattern=macro::AppearancePattern::SedimentLight;
    imported.profile.grain={71,.1f,.08f,.08f,.04f,1.f};
    imported.mipFiles={{{"base.tga","normal.tga","height.tga"}},{{"base-1.tga","normal-1.tga","height-1.tga"}}};
    std::map<std::string,std::string> packageData;
    for(size_t m=0;m<2;++m){
        const uint8_t side=uint8_t(2u>>m);
        packageData[imported.mipFiles[m][0]]=terrainRasterTga(side,{160,150,130,255});
        packageData[imported.mipFiles[m][1]]=terrainRasterTga(side,{128,128,255,200});
        packageData[imported.mipFiles[m][2]]=terrainRasterTga(side,{128,5,11,255});
    }
    const auto reader=[&](const std::string& path,std::string& bytes){
        const auto it=packageData.find(path);if(it==packageData.end())return false;
        bytes=it->second;return true;
    };
    auto broken=imported;broken.mipFiles.back()[2]="absent.tga";
    CHECK(!package.load(dev,reader,std::span(&broken,1))&&!package.material());
    CHECK(package.load(dev,reader,std::span(&imported,1),false));
    {
        const auto graph=texture_graph::compile(Json::parse(R"({"version":1,"size":8,
            "nodes":[{"id":"h","op":"gradient","inputs":[],"properties":{"axis":"x"}}],"outputs":{"height":"h"}})"));
        auto baked=bakeTerrainControlGraphHeight(graph);
        CHECK(baked.size()==4&&baked[0].red->front()!=baked[0].red->back());
        auto reduced=imported;reduced.bakedHeight.assign(baked.end()-2,baked.end());
        for(auto& paths:reduced.mipFiles)paths[2].clear();
        CHECK(graphPackage.load(dev,reader,std::span(&reduced,1),false));
        CHECK(graphPackage.sources()[0].heightMips[0].red==reduced.bakedHeight[0].red);
    }
    const auto& assets=package.material();
    CHECK(package.sources()[0].heightMips.back().red->front()==128);
    {
        const auto verified=package.streamedHeight(4,1);
        std::vector<uint8_t> good(4*4*4,128);
        CHECK(verified&&verified->accepts({0,0,0,0},good));
        good[0]=0;CHECK(!verified->accepts({0,0,0,0},good));
    }
    auto importPlan=buildTerrainMacroImport(assets,palette,package.sources(),-987654321,678123456,256,true,true);
    CHECK(!package.shutdown(dev)); // published source still retained by the CPU plan
    CHECK(importPlan&&importPlan->upload&&importPlan->rayBlend);
    terrainMacroAssets=publishTerrainMacroAssets(dev,importPlan,reliefPool,true);
    CHECK(terrainMacroAssets&&terrainMacroAssets->status==TerrainMacroAssetStatus::Ready&&
        terrainMacroAssets->material->macroRelief&&terrainMacroAssets->material->macroRelief->rayHeight&&
        terrainMacroAssets->rayBlend);
    LumaLight lamp;lamp.key=1;lamp.position={8,4,8};lamp.radius=20;lamp.intensity=2;
    LumaWeaveRegistry lights;lights.publish({lamp});
    LumaWeaveClusters clusters;clusters.rebuild(lights,LumaClusterConfig{});
    CHECK(post.publishSources(lights,clusters));
    // Real prior ordinary publication: the FIRST refused checked view must
    // not silently use this packet, even before any checked BVH has existed.
    CHECK(post.publishGeometry({},1));
    dev.endFrame();CHECK(dev.waitForResourceIdle());

#if defined(AIVERSE_TERRAIN_TEST_CAVERNS)
    std::unique_ptr<test::FlatCaveLumaFixture> cave;
    if(flatCave){
        cave=std::make_unique<test::FlatCaveLumaFixture>();
        cave->open(dev,terrain);
        owners.push_back(cave->owner(terrain));
    }
#endif
    for(const char* policy:{"",R"(,"terraweaveGeometryClipmap":{"mode":"disabled"})",
                             R"(,"terraweaveGeometryClipmap":{"mode":"preferClipmap","quarterCells":8})"}){
        auto manifest=Json::parse(std::string(R"({"async":true,"version":1,"cellSize":16,"assets":{},"chunks":[])")+policy+"}");
        world::WorldScene alternate(manifest,[](const std::string&,std::string&){return false;});
        CHECK(!alternate.geometryClipmapLastFrame());
        dev.beginFrame(kWidth,kHeight);post.beginView(95);
        renderer.beginScene(cameraFor(0),kWidth,kHeight);
        TerraWeaveClipmapDiagnosticScope scope;
        scope.diagnosticScene=scope.exclusiveTerrainPresentation=scope.sparseOccupancyComplete=true;
        scope.opaqueSunAndLumaReceiversOnly=true;scope.receiverPost=&post;scope.lumaOccluderRevision=2;
        NativeTerrainSceneFrame native{dev,terrain,occupancy,nullptr,{},[]{return true;},clip,{},stamp,1,scope,post,pages,95};
        const auto result=alternate.draw(renderer,kOriginCell,kSize,native);
        const auto snapshot=alternate.geometryClipmapLastFrame();
        CHECK(result.submitted&&!result.rosterBound&&snapshot&&!snapshot->clipmapSelected&&!post.checkedSurfaceViewRequired());
        renderer.discardSceneSubmission();dev.endFrame();CHECK(dev.waitForResourceIdle());
    }
    GeometryClipmapMaskedSettings settings;settings.route.mode=GeometryClipmapRouteMode::PreferClipmap;
    uint64_t revision=2;
    float expectedDynamicX=984.f;
    const char* cavePhase="";
    unsigned caveSample=0;
    const auto frameOnce=[&](bool allowWarmup,unsigned viewIndex,bool complete,bool stale,size_t budget,bool expectBound,
            bool expectTerrain,bool renderRefusal=false,std::optional<size_t> bakeBudget={},bool relief=false,
            uint8_t terrainMacro=0,bool refuseTerrainReceipt=false,bool displacedReceivers=false,
            bool modelDisplacedReceivers=false,bool lateModelStale=false){
        dev.beginFrame(kWidth,kHeight);post.pollGpu();
        const uint64_t token=100+revision,observer=1+viewIndex;
        downstream.setViewId(observer);post.beginView(token);
        renderer.beginScene(cameraFor(viewIndex),kWidth,kHeight);renderer.setVisibilityMask(1);
        auto view=clip->prepare(dev,pages,observer,planGeometryClipmap(lattice,2400,800));
        CHECK(view);
        auto controlView=atlas->prepare(dev,control,observer,2400,800);
        const auto selectedAssets=terrainMacro&&!refuseTerrainReceipt?terrainMacroAssets->material:
            std::shared_ptr<const TerrainControlPbrAssets>(assets);
        auto material=prepareTerrainControlPbr(dev,control,atlas,controlView,phase,selectedAssets,kOrigin,2.f,{},{},
            terrainMacro?terrainMacro:3);
        CHECK(material);
        const auto coverage=extractTerraWeaveClipmapCoverage(terrain,occupancy,view->window,stamp);
        CHECK(coverage);
        auto frameSettings=settings;
        if(bakeBudget)frameSettings.transition.morphCells=2.f;
        const auto mask=planGeometryClipmapMaskedCoverage(*clip->blockTemplates(),view->window,stamp,1,1600,
            *coverage,[&](int64_t x,int64_t z){return earth.sampleHeightCm(x,z);},frameSettings);
        CHECK(mask.selected()&&mask.suppressed.size()==1&&mask.suppressed[0].x==kReplaced.x&&
              mask.suppressed[0].z==kReplaced.z);
        TerraWeaveClipmapDiagnosticScope scope;
        scope.exclusiveTerrainPresentation=scope.sparseOccupancyComplete=true;
        scope.opaqueSunAndLumaReceiversOnly=true;scope.receiverPost=&post;scope.lumaOccluderRevision=revision;
        scope.bakedMorphMaxTexels=bakeBudget;
        if(bakeBudget){
            CHECK(mask.morphCells==2.f&&mask.transition.empty()&&!view->bakedMorph);
            CHECK(!extractGeometryClipmapMaskedOccluders(pages,*clip->blockTemplates(),
                view->window,mask,kOrigin)); // native interpolating route is not admitted
        }
        const auto beforeBakes=clip->stats().bakedMorphUploads;
        const auto beforeBakedDraws=clip->stats().bakedMorphDraws;
        const auto beforeMacroColour=clip->stats().macroReceiverColourDraws;
        const auto beforeMacroMaterial=clip->stats().macroMaterialReceiverDraws;
        const auto beforeMacroSurface=clip->stats().macroSurfaceReceiverDraws;
        embeddedComplete=complete;ownerCurrent=true;ownerCalls=tailCalls=buildingCalls=0;
        size_t authoredTerrain=0,dynamicDraws=0,shellDraws=0,grassDraws=0;
        auto previous=renderer.exchangeModelPacketTap([&](const ModelDraw& d){
            if(d.model&&d.model->path=="world:terrain")++authoredTerrain;
            if(d.model==shell.get())++shellDraws;
            if(d.model&&d.model->path=="terraweave/grass/patch-42")++grassDraws;
            if(d.model==dynamic.get()){
                ++dynamicDraws;
                CHECK(d.world.transformPoint({0,0,0}).x==expectedDynamicX);
                if(stale)ownerCurrent=false;
            }
        });
        const auto previousRevision=post.screen().geometryRevision();
        TerraWeaveMixedLumaEmbeddedOwners embedded;
        embedded.buildings=embedded.grass=true;
        embedded.alphaVisibility=relief||modelDisplacedReceivers;
        embedded.macroReliefVisibility=relief;
        embedded.macroVisibility=modelDisplacedReceivers;
        embedded.modelDisplacedReceivers=modelDisplacedReceivers;
        if(terrainMacro)embedded.terrainRelief=GeometryClipmapTerrainReliefOptions{
            refuseTerrainReceipt?nullptr:terrainMacroAssets->rayBlend,displacedReceivers};
        if(flatCave)CHECK(dev.timeGpuFrame(token));
        const auto submissionStart=std::chrono::steady_clock::now();
        // Only the persisted world mode can enable this native frame.
        frameSettings.route.mode=GeometryClipmapRouteMode::Disabled;
        auto result=worldScene.draw(renderer,kOriginCell,kSize,NativeTerrainSceneFrame{
            dev,terrain,occupancy,&geometry,owners,[&]{return embeddedComplete;},clip,view,stamp,1,scope,
            post,pages,token,budget,nullptr,nullptr,frameSettings,material,{},embedded});
        renderer.exchangeModelPacketTap(std::move(previous));
        const auto& observed=worldScene.geometryClipmapLastFrame();
        CHECK(observed&&observed->sceneToken==token&&observed->submitted==result.submitted&&
            observed->rosterBound==result.rosterBound&&observed->clipmapSelected==
            (result.terrain==TerraWeaveClipmapDiagnosticResult::ClipmapAndFallback));
        CHECK(result.submitted&&result.rosterBound==expectBound&&post.checkedSurfaceViewRequired());
        if(flatCave){
            renderer.render(gfx::PassDesc{},&post);renderer.resolvePrisma();dev.endPass();
            dev.endFrame();
            const auto submissionEnd=std::chrono::steady_clock::now();
            CHECK(post.stats().checkedReceiversRequested);
            CHECK(post.stats().composited==expectBound&&!post.stats().reusedPrevious);
            CHECK(dev.waitForResourceIdle());
            if(expectBound)waitPost(dev,post,false);
            else CHECK(!post.stats().submission.encoded&&!post.screen().busy());
            CHECK(dev.waitForResourceIdle());
            const auto timings=dev.takeGpuTimings();
            const auto gpuTime=std::find_if(timings.begin(),timings.end(),[token](const auto& t){return t.valid&&t.tag==token;});
            CHECK(gpuTime!=timings.end() && gpuTime->milliseconds>0);
            std::cout<<"flat-cave phase="<<cavePhase<<" sample="<<caveSample
                     <<" current="<<expectBound<<" triangles="<<result.casterStats.triangles
                     <<" external="<<result.casterStats.externalCpuTriangles
                     <<" gpu_ms="<<gpuTime->milliseconds
                     <<" cpu_submit_ms="<<std::chrono::duration<double,std::milli>(submissionEnd-submissionStart).count()
                     <<" submit_to_idle_wall_ms="<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-submissionStart).count()<<"\n";
            if(expectBound)CHECK(result.casterStats.externalCpuTriangles>4);
            ++revision;
            return true;
        }
        // Metal prepares the colour and two receiver PSOs asynchronously. A cold
        // PSO leaves a complete ordinary draw list for retry on a new view token.
        if(allowWarmup&&expectTerrain&&modelDisplacedReceivers&&result.rosterBound&&
           result.terrain==TerraWeaveClipmapDiagnosticResult::Fallback&&!result.modelDisplacedReceiversBound){
            renderer.discardSceneSubmission();dev.endFrame();CHECK(dev.waitForResourceIdle());
            ++revision;
            return false;
        }
        if(result.modelDisplacedReceiversBound!=(modelDisplacedReceivers&&expectTerrain))
            std::cerr<<"[mixed-luma-scene] receiver preflight revision="<<revision<<" view="<<viewIndex
                     <<" modelX="<<expectedDynamicX<<" terrainMode="<<unsigned(terrainMacro)
                     <<" expected="<<(modelDisplacedReceivers&&expectTerrain)
                     <<" actual="<<result.modelDisplacedReceiversBound
                     <<" terrain="<<int(result.terrain)<<" refusals="<<renderer.modelStats().macroReceiverRefusals
                     <<" shaderError="<<renderer.modelError()<<'\n';
        CHECK(result.terrainReliefVisibilityBound==(terrainMacro!=0&&expectTerrain));
        CHECK(result.modelDisplacedReceiversBound==(modelDisplacedReceivers&&expectTerrain));
        CHECK((result.terrain==TerraWeaveClipmapDiagnosticResult::ClipmapAndFallback)==expectTerrain);
        CHECK(clip->stats().bakedMorphUploads==beforeBakes+
            ((bakeBudget&&expectTerrain&&*bakeBudget!=0)?1u:0u));
        CHECK(ownerCalls==1&&tailCalls==1&&dynamicDraws==1&&authoredTerrain==1&&geometry.stats().submitted==2);
        CHECK(buildingCalls==1&&shellDraws==1&&grassDraws==1);
        const bool inspectPixels=expectTerrain&&!lateModelStale&&(displacedReceivers||modelDisplacedReceivers);
        test::TerrainReceiverPixels pixels(kWidth,kHeight);
        if(inspectPixels) {
            renderer.consumeResolvedSceneDepth([&](gfx::Device& d,gfx::TextureHandle depth,const mat4&,float3){
                pixels.capture(d,depth,post.receiverAttachments(token));
            });
        }
        if(expectTerrain){
            CHECK(result.casterStats.cpuDraws==3&&result.casterStats.skipped>=1); // authored, shell, ECS; legacy grass is noncasting
            if(gpuRoute)CHECK(result.casterStats.externalClusterBatches==2&&result.casterStats.externalCpuTriangles==0);
            else CHECK(result.casterStats.externalClusterBatches==0&&result.casterStats.externalCpuTriangles==4);
            CHECK(post.screen().geometryRevision()==revision&&post.screen().geometryCurrentForScene(token));
            CHECK(post.screen().reliefGeometryActive()==(relief||terrainMacro!=0)&&
                  post.screen().terrainReliefGeometryActive()==(terrainMacro!=0)&&
                  post.screen().gpuCasterGeometryActive()==gpuRoute);
            if(relief){
                const auto heightSlot=macro::heightReliefImageIndex(dynamic->materials[0]);
                CHECK(heightSlot>=0&&size_t(heightSlot)<dynamic->images.size());
                const auto& generation=dynamic->images[size_t(heightSlot)].uploadedMacroHeightVisibility;
                CHECK(generation&&result.macroReliefVisibilityBound&&result.casterStats.reliefTriangles==2&&
                    result.casterStats.reliefSources==1&&result.casterStats.reliefHeightBytes==generation->channels.size());
            }
            // A late owner revision change after actual ALR publication
            // must poison the checked model group, never composite it.
            if(lateModelStale)dynamic->markMaterialChanged();
            renderer.render(gfx::PassDesc{},&post);renderer.resolvePrisma();dev.endPass();
            CHECK(post.stats().checkedReceiversRequested);
            const auto& modelStats=renderer.modelStats();
            if(lateModelStale){
                CHECK(!post.stats().checkedReceiversComplete&&!post.stats().composited&&
                    !post.stats().gpuCasterCompositionEncoded&&!post.stats().submission.encoded&&
                    modelStats.macroReceiverRefusals>0);
            }else{
                CHECK(post.stats().checkedReceiversComplete);
                CHECK(modelStats.macroReceiverColourDraws==modelStats.macroMaterialReceiverDraws&&
                    modelStats.macroReceiverColourDraws==modelStats.macroSurfaceReceiverDraws&&
                    (modelStats.macroReceiverColourDraws>0)==modelDisplacedReceivers&&
                    modelStats.macroReceiverRefusals==0);
            }
            const auto colourDraws=clip->stats().macroReceiverColourDraws-beforeMacroColour;
            const auto materialDraws=clip->stats().macroMaterialReceiverDraws-beforeMacroMaterial;
            const auto surfaceDraws=clip->stats().macroSurfaceReceiverDraws-beforeMacroSurface;
            CHECK(colourDraws==materialDraws&&colourDraws==surfaceDraws&&
                  (colourDraws>0)==displacedReceivers);
            CHECK((clip->stats().bakedMorphDraws>beforeBakedDraws)==bool(bakeBudget));
            if(!lateModelStale){
                if(gpuRoute)CHECK(post.stats().gpuCasterCompositionEncoded&&post.stats().submission.gpuCasterStatusReadbackQueued);
                else CHECK(post.stats().composited);
            }
        }else{
            CHECK(post.screen().geometryRevision()==previousRevision);
            CHECK(!post.planCheckedSurfaceReceivers(revision).valid());
            if(renderRefusal){
                // Exercise actual renderer fallback, not just registration.
                renderer.render(gfx::PassDesc{},&post);renderer.resolvePrisma();dev.endPass();
                const auto& stats=post.stats();
                CHECK(stats.checkedReceiversRequested&&!stats.checkedReceiversComplete&&
                      !stats.composited&&!stats.gpuCasterCompositionEncoded&&
                      !stats.reusedPrevious&&!stats.submission.encoded);
                CHECK(!post.checkedSurfaceViewRequired()&&!post.screen().busy());
                CHECK(clip->stats().bakedMorphDraws==beforeBakedDraws);
            }else{
                // Remaining rejection cases inspect the once-only ordinary list.
                renderer.discardSceneSubmission();
            }
        }
        dev.endFrame();
        if(expectTerrain&&!lateModelStale)waitPost(dev,post,gpuRoute);
        else CHECK(dev.waitForResourceIdle());
        if(inspectPixels)pixels.verify(dev,terrainMacro,modelDisplacedReceivers);
        ++revision;
        return true;
    };
    const auto frame=[&](unsigned viewIndex,bool complete,bool stale,size_t budget,bool expectBound,
            bool expectTerrain,bool renderRefusal=false,std::optional<size_t> bakeBudget={},bool relief=false,
            uint8_t terrainMacro=0,bool refuseTerrainReceipt=false,bool displacedReceivers=false,
            bool modelDisplacedReceivers=false,bool lateModelStale=false){
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
        while(!frameOnce(dev.info().backend==gfx::Backend::Metal&&std::chrono::steady_clock::now()<deadline,
                         viewIndex,complete,stale,budget,expectBound,expectTerrain,renderRefusal,bakeBudget,
                         relief,terrainMacro,refuseTerrainReceipt,displacedReceivers,modelDisplacedReceivers,lateModelStale))
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    };
#if defined(AIVERSE_TERRAIN_TEST_CAVERNS)
    if(flatCave){
        constexpr unsigned samples=27; // three warm-up frames, 24 measured
        const auto runCohort=[&](const char* name,bool checked){
            cavePhase=name;
            for(caveSample=0;caveSample<samples;++caveSample)
                frame(0,true,false,8192,checked,checked,!checked);
        };
        runCohort("committed",true);
        CHECK(cave->checked==samples && cave->ordinary==0);
        const auto rasterOwner=caverns::makeCaveLumaSceneOwner(cave->frame,terrain);
        CHECK(rasterOwner);
        const auto empty=cave->raster(dev,renderer,*rasterOwner,false);
        const auto before=cave->raster(dev,renderer,*rasterOwner,true);
        size_t visiblePixels=0;
        for(size_t i=0;i<before.size();i+=4)
            if(before[i]!=empty[i]||before[i+1]!=empty[i+1]||before[i+2]!=empty[i+2])++visiblePixels;
        CHECK(visiblePixels>128);
        cave->saveCapture("empty",empty);cave->saveCapture("committed",before);
        std::cout<<"flat-cave actual raster pixels="<<visiblePixels<<"/16384\n";
        cave->edit();CHECK(!owners.back().current());
        runCohort("stale-fallback",false);
        CHECK(cave->checked==samples && cave->ordinary==samples);
        const auto fallback=cave->raster(dev,renderer,*rasterOwner,true);
        CHECK(fallback==before);cave->saveCapture("stale-fallback",fallback);
        cave->publish(dev);CHECK(!owners.back().current());
        owners.back()=cave->owner(terrain);
        runCohort("recommitted",true);
        CHECK(cave->checked==2*samples && cave->ordinary==samples);
        const auto updated=caverns::makeCaveLumaSceneOwner(cave->frame,terrain);
        CHECK(updated&&updated->current());
        const auto edited=cave->raster(dev,renderer,*updated,true);
        cave->saveCapture("recommitted",edited);
        cave->checkMissingRimGroup();
        owners.pop_back();cave->close(dev);
    }else
#endif
    {
    frame(0,false,false,8192,false,false,true); // old ordinary BVH must not composite
    frame(0,true,false,8192,true,true);
    frame(1,true,false,8192,true,true); // distinct camera + observer + publication token
    frame(0,false,false,8192,false,false); // missing embedded owner proof
    frame(0,true,true,8192,false,false); // owner changes during real submission
    frame(0,true,false,1,false,false); // shared roster budget refusal
    frame(0,true,false,64,true,false); // roster fits, exact terrain mask exceeds residual budget
    buildingPoseAccepted=false;
    frame(0,true,false,8192,false,false,true); // partial shell draw cannot certify a failed building owner
    buildingPoseAccepted=true;

    // Real selected-host bake: no prior receipt, refused upload budget,
    // successful mixed BVH and raster registration, then zero-budget reuse.
    // The failure must leave the complete ordinary terrain and no Luma
    // composite; successful frames exercise both portable and GPU STRATA.
    frame(0,true,false,8192,true,false,true,size_t(1));
    frame(0,true,false,8192,true,true,false,kGeometryClipmapMaxHeightTexels);
    frame(0,true,false,8192,true,true,false,size_t(0));

    // Actual off-camera ECS retained ModelDraw with explicit ALR2 policy.
    // The same mask/checked receiver transaction publishes sorted or fixed
    // GPU-refit ALR2 according to the real STRATA selection, no second draw.
    const auto originalMaterial=dynamic->materials[0];
    auto& macroMaterial=dynamic->materials[0];
    macroMaterial.doubleSided=false;macroMaterial.normalTex=0;
    macroMaterial.macro.mode=macro::MaterialMode::NormalHeight;
    macroMaterial.macro.heightTex=1;macroMaterial.macro.maxDisplacementMetres=.04f;
    dynamic->markMaterialChanged();
    frame(0,true,false,8192,false,false,true); // no relief opt-in, no silent opaque substitution
    frame(0,true,false,8192,true,true,false,{},true);
    // Combined Model ALR2 + terrain ALR3; both actual portable and GPU
    // STRATA variants run the same checked receiver publication/dispatch.
    frame(0,true,false,8192,true,true,false,{},true,2);
    frame(1,true,false,8192,true,true,false,{},true,3);
    frame(0,true,false,8192,false,false,true,{},true,3,true); // missing actual terrain receipt
    frame(0,true,false,8192,true,true,false,{},true); // ALR3 -> ALR2 recovery
    // A ray-only off-camera ModelDraw may have no selected raster item.
    // The strict receiver route must not invent one from its caster.
    frame(0,true,false,8192,true,false,true,{},true,0,false,false,true);
    // Move the existing hierarchy-derived ECS ModelDraw into the camera
    // (24m world X minus 16m render origin). Exercise actual selected
    // geometry, not only the off-camera caster inventory.
    p.position={Real::fromInt(14),{},{}};
    CHECK(hierarchy.setLocal(ecs,parent,p));hierarchy.update(ecs);expectedDynamicX=8.f;
    frame(0,true,false,8192,true,true,false,{},true,0,false,false,true);
    frame(1,true,false,8192,true,true,false,{},true,2,false,true,true);
    frame(0,true,false,8192,true,true,false,{},true,3,false,true,true,true); // late revision refusal
    // Native standalone and height-anchored MACRO3 use the same checked
    // renderer group with their distinct actual material modes.
    macroMaterial=compositeProfile;macroMaterial.macroDerivedHeightTex=-1;dynamic->markMaterialChanged();
    frame(0,true,false,8192,true,true,false,{},false,0,false,false,true);
    macroMaterial=compositeProfile;dynamic->markMaterialChanged();
    frame(0,true,false,8192,true,true,false,{},true,3,false,true,true);
    dynamic->materials[0]=originalMaterial;dynamic->markMaterialChanged();
    frame(0,true,false,8192,true,true,false,{},false,3); // ray-only, opaque model rows
    frame(0,true,false,8192,true,true,false,{},false,2,false,true); // displaced MACRO2 group
    frame(0,true,false,8192,true,true,false,{},false,3,false,true); // displaced MACRO3 group
    frame(0,true,false,8192,false,false,true,{},false,3,true,true); // missing exact source
    frame(0,true,false,8192,true,true); // ALR3 -> ordinary recovery

    // The same live GeometryScene selector is shared by every subsequent view.
    // Its 64 per-frame slots include raster and complete-caster selections.
    // Exhaustion may select exact portable geometry OR refuse the roster;
    // never publish a partial GPU-only set or reuse a different view's receipt.
    if(gpuRoute){
        dev.beginFrame(kWidth,kHeight);bool fullGpu=false,pressure=false;
        for(unsigned i=0;i<40;++i){
            renderer.beginScene(cameraFor(i),kWidth,kHeight);renderer.setVisibilityMask(1);
            LumaMixedCasterRoster roster(dev,kOrigin,1000+i,1000+i,1,false,8192);
            const bool collected=geometry.drawWithLumaMixedCasters(renderer,roster,kOrigin);
            CHECK(geometry.stats().submitted==2);
            if(collected){
                CHECK(roster.seal(true));
                const auto n=roster.stats().externalClusterBatches;
                CHECK(n<=2&&roster.stats().triangles>=4);
                if(n==2)fullGpu=true;
                else pressure=true;
            }else{
                CHECK(!roster.seal(true));pressure=true;
            }
            renderer.discardSceneSubmission();
        }
        CHECK(fullGpu&&pressure);
        dev.endFrame();CHECK(dev.waitForResourceIdle());
    }
    }
    renderer.discardSceneSubmission();
    CHECK(dev.waitForResourceIdle());
    CHECK(post.drainRetiredAfterGpuIdle()&&post.shutdown());
    CHECK(clip->shutdown(dev,true)&&atlas->shutdown(dev,true)&&phase->shutdown(dev,true));
    terrainMacroAssets.reset();CHECK(reliefPool->shutdown(dev,true));
    importPlan.reset();CHECK(package.shutdown(dev,true)&&graphPackage.shutdown(dev,true));
    geometry.detachRenderer(renderer);geometry.shutdown(dev);
    CHECK(buildingOwner->shutdown());deviceLifetime.retire();
    terrain.shutdown(dev,spatial);worldScene.shutdown(dev);
    releaseModel(dev,*dynamic);downstream.shutdown();renderer.shutdown();
    std::cout<<"[mixed-luma-scene] "<<(gpuRoute?"Vulkan GPU STRATA":"portable STRATA")
             <<" checked scene registration/receiver/status and refusal cases PASS\n";
}
} // namespace

#if defined(AIVERSE_TERRAIN_TEST_METAL)
int aiverseMain(int argc,char** argv){
#else
int main(int argc,char** argv){
#endif
    const bool requireDevice=argc==2&&std::string_view(argv[1])=="--require-device";
    bool flatCave=false;
#if defined(AIVERSE_TERRAIN_TEST_CAVERNS)
    flatCave=argc==2 && std::string_view(argv[1])=="--flat-cave";
#endif
    if(argc>2||(argc==2&&!requireDevice&&!flatCave))return 2;
    std::string error;
#if defined(AIVERSE_TERRAIN_TEST_METAL)
    auto device=gfx::createMetalDevice(nullptr);
    const bool runGpuStrata=false; // GPU-selected route in this fixture uses Vulkan indirect pages.
#else
    const bool runGpuStrata=true;
    auto device=gfx::createVulkanDevice(gfx::VulkanWindow{},&error);
#endif
    if(!device||!device->supportsCompute()||!device->supports(gfx::PixelFormat::RGBA16F)||
       (runGpuStrata&&(!device->supportsComputeGeometryRead()||!device->supportsMultiDrawIndirect()||
                       !device->supportsBufferPushConstantCompute(6)||!device->supportsStorageBufferCopy()))){
        std::cout<<"[mixed-luma-scene] "<<(requireDevice?"FAIL":"SKIP")<<" native device/capabilities: "<<error<<'\n';
        return requireDevice?1:77;
    }
    try{run(*device,false,flatCave);if(runGpuStrata)run(*device,true);return 0;}
    catch(const std::exception& e){std::cerr<<"[mixed-luma-scene] FAIL "<<e.what()<<'\n';return 1;}
}
