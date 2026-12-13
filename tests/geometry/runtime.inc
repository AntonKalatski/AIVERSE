#include "engine/render/Geometry.h"
#include "engine/render/GeometryScene.h"

namespace geometrytest {
render::Model grid(int n=32) {
    using namespace render;Model m;m.nodes.emplace_back();m.nodes[0].mesh=0;m.meshes.emplace_back();
    for(int y=0;y<=n;++y)for(int x=0;x<=n;++x){ModelVertex v;v.pos={float(x)/n*10-5,float(y)/n*10-5,0};v.nrm={0,0,1};m.vertices.push_back(v);}
    for(int y=0;y<n;++y)for(int x=0;x<n;++x){uint32_t a=uint32_t(y*(n+1)+x),b=a+1,c=a+uint32_t(n+1),d=c+1;m.indices.insert(m.indices.end(),{a,b,c,b,d,c});}
    Primitive p;p.indexCount=uint32_t(m.indices.size());p.vertexCount=uint32_t(m.vertices.size());m.meshes[0].primitives.push_back(p);m.finalize();return m;
}
std::string boxObj(){return "v -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\nf 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 4 8 7 3\nf 2 3 7 6\nf 1 5 8 4\n";}
}
TEST(geometry_cluster_coverage_lod_boundaries) {
    using namespace render;auto m=geometrytest::grid();auto original=m.indices;prepareGeometry(m,64);
    CHECK(m.geometry && !m.geometry->primitives[0].empty());
    std::vector<std::array<uint32_t,3>> source,fine;
    for(size_t i=0;i<original.size();i+=3)source.push_back({original[i],original[i+1],original[i+2]});
    size_t coarse=0;
    for(auto& c:m.geometry->primitives[0]){
        CHECK(c.indexCount<=64*3 && c.coarseCount<=c.indexCount && c.error>=0);
        std::map<std::pair<uint32_t,uint32_t>,int> edges;
        for(uint32_t k=0;k<c.indexCount;k+=3){std::array<uint32_t,3> t;for(int j=0;j<3;++j)t[j]=m.indices[c.firstIndex+k+uint32_t(j)];fine.push_back(t);for(int j=0;j<3;++j)++edges[std::minmax(t[j],t[(j+1)%3])];}
        std::set<uint32_t> reduced;for(uint32_t k=0;k<c.coarseCount;++k)reduced.insert(m.indices[c.coarseFirst+k]);
        for(auto [e,count]:edges)if(count!=2){CHECK(reduced.count(e.first));CHECK(reduced.count(e.second));}
        coarse+=c.coarseCount;
    }
    std::sort(source.begin(),source.end());std::sort(fine.begin(),fine.end());CHECK(source==fine);CHECK(coarse<original.size());
    const auto n=m.indices.size();prepareGeometry(m);CHECK(m.indices.size()==n);
    auto animated=geometrytest::grid();animated.clips.emplace_back();prepareGeometry(animated);CHECK(animated.geometry->primitives[0].empty());CHECK(animated.geometry->occluders[0].empty());
    auto morph=geometrytest::grid();morph.meshes[0].primitives[0].morphTargets=1;prepareGeometry(morph);CHECK(morph.geometry->primitives[0].empty());
    auto clip=mat4::ortho(-10,10,-10,10,.1f,100,false)*mat4::translate({0,0,-20});
    CHECK(geometryErrorPixels(clip,m.boundsMin,m.boundsMax,1,1000,1000)>=50);
    CHECK(geometryErrorPixels(clip,m.boundsMin,m.boundsMax,1,2000,2000)>=100);
}
TEST(geometry_occlusion_holes_near_plane_backfaces_reset) {
    using namespace render;GeometryOcclusion occ;
    for(bool zero:{false,true}){
        occ.clear(zero);const mat4 clip;
        CHECK(!occ.hidden(clip,{-.1f,-.1f,.7f},{.1f,.1f,.8f}));
        // One large real triangle covers the complete target, not only its centre sample.
        const std::array<float3,3> tri={float3{-1,-1,.2f},float3{1,-1,.2f},float3{0,1,.2f}};
        occ.triangle(clip,tri,false);CHECK(occ.hidden(clip,{-.1f,-.1f,.7f},{.1f,.1f,.8f}));
        CHECK(!occ.hidden(clip,{-.1f,-.1f,.1f},{.1f,.1f,.3f}));
        CHECK(!occ.hidden(clip,{-.8f,.7f,.7f},{-.6f,.8f,.8f}));
        CHECK(!occ.hidden(clip,{-2,-.1f,.7f},{.1f,.1f,.8f}));
        CHECK(!occ.hidden(clip,{-.1f,-.1f,-2},{.1f,.1f,.8f}));
        occ.clear(zero);occ.triangle(clip,{tri[2],tri[1],tri[0]},false);CHECK(!occ.hidden(clip,{-.1f,-.1f,.7f},{.1f,.1f,.8f}));
        occ.triangle(clip,{float3{-1,-1,-2},tri[1],tri[2]});CHECK(!occ.hidden(clip,{-.1f,-.1f,.7f},{.1f,.1f,.8f}));
    }
}
TEST(geometry_renderer_clusters_and_occlusion) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);
    auto wall=geometrytest::grid();prepareGeometry(wall);CHECK(uploadModel(dev,wall));
    auto target=geometrytest::grid(2);CHECK(uploadModel(dev,target));
    Camera cam;cam.target={0,0,0};cam.pitch=0;cam.distance=20;
    auto frame=[&](bool occ,bool occluder,float dissolve){r.beginScene(cam,800,600);ModelDraw a;a.model=&wall;a.geometry.clusters=true;a.geometry.occluder=occluder;a.dissolve=dissolve;r.drawModel(a);
        ModelDraw b;b.model=&target;b.world=mat4::translate({-2,0,-3})*mat4::scale({.02f,.02f,.02f});b.geometry.occlusion=occ;r.drawModel(b);r.render(gfx::PassDesc{});return r.geometryStats();};
    const auto clustered=frame(false,true,0);CHECK(clustered.occluded==0);CHECK(clustered.clustersTested>0);
    // Dense small source triangles intentionally provide little full-cell coverage. A low-poly wall works better.
    auto simple=geometrytest::grid(1);prepareGeometry(simple);releaseModel(dev,wall);wall=std::move(simple);uploadModel(dev,wall);
    CHECK(frame(true,true,0).occluded>0);
    CHECK(frame(true,false,0).occluded==0);
    CHECK(frame(true,true,.5f).occluded==0);
    wall.materials[0].alpha=AlphaMode::Mask;CHECK(frame(true,true,0).occluded==0);
    releaseModel(dev,wall);releaseModel(dev,target);r.shutdown();
}
TEST(geometry_hlod_scene_switch_and_validation) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);
    auto json=Json::parse(R"({"version":1,"hlod":{"enabled":true,"maxPixels":256,"errorPixels":2},"instances":[{"id":"a","model":"box.obj","position":[-3,0,0]},{"id":"b","model":"box2.obj","position":[3,0,0]}]})");
    GeometryScene scene;scene.load(dev,json,[](const std::string& f,std::string& s){if(f!="box.obj"&&f!="box2.obj")return false;s=geometrytest::boxObj();return true;});CHECK(scene.stats().proxies==1);
    Camera cam;cam.pitch=0;cam.distance=10;r.beginScene(cam,800,600);scene.draw(r);r.render(gfx::PassDesc{});CHECK(scene.stats().submitted==2);
    cam.distance=200;r.beginScene(cam,800,600);scene.draw(r);r.render(gfx::PassDesc{});CHECK(scene.stats().submitted==1);
    cam.distance=10;r.beginScene(cam,800,600);scene.draw(r);r.render(gfx::PassDesc{});CHECK(scene.stats().submitted==2);
    for(auto bad:{R"({"version":1,"instances":[{"id":"x","model":"../secret.obj"}]})",R"({"version":1,"instances":[{"id":"x","model":"box.obj","scale":[-1,1,1]}]})",R"({"version":1,"instances":[],"hlod":{"enabled":"yes"}})"}){bool caught=false;try{GeometryScene::validate(Json::parse(bad));}catch(...){caught=true;}CHECK(caught);}
    // Visibility layers: nonzero 32-bit mask, not with HLOD (proxies merge instances).
    GeometryScene::validate(Json::parse(R"({"version":1,"instances":[{"id":"x","model":"box.obj","layers":6}]})"));
    for(auto bad:{R"({"version":1,"instances":[{"id":"x","model":"box.obj","layers":0}]})",R"({"version":1,"instances":[{"id":"x","model":"box.obj","layers":1.5}]})",
                  R"({"version":1,"instances":[{"id":"x","model":"box.obj","layers":4294967296}]})",R"({"version":1,"hlod":{"enabled":true},"instances":[{"id":"x","model":"box.obj","layers":2}]})"}){
        bool caught=false;try{GeometryScene::validate(Json::parse(bad));}catch(...){caught=true;}CHECK(caught);}
    for(auto bad:{R"({"clusters":"yes"})",R"({"errorPixels":0})",R"({"typo":true})"}){bool caught=false;try{parseGeometryPolicy(Json::parse(bad));}catch(...){caught=true;}CHECK(caught);}
    json.member("instances").at(1).set("model",Json::string("box.obj"));
    scene.load(dev,json,[](const std::string&,std::string& out){out=geometrytest::boxObj();return true;});
    CHECK(scene.stats().proxies==0); // identical low-poly sources already use one instanced draw
    scene.shutdown(dev);r.shutdown();
}
#ifdef AIVERSE_TESTS_EDITOR_CORE
TEST(geometry_mcp_analyze_apply_scene_roundtrip) {
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/"aiverse-geometry-mcp-test";
    fs::create_directories(root);
    fs::copy(kSkirmish,root/"game",fs::copy_options::recursive|fs::copy_options::overwrite_existing);
    {std::ofstream f(root/"game"/"box.obj");f<<geometrytest::boxObj();}
    editor::Workspace ws;std::string err;CHECK(ws.openGame((root/"game").string(),&err));
    CHECK(ws.call("geometry_catalog",Json::object()).has("policies"));
    const auto a=ws.call("geometry_analyze",Json::parse(R"({"model":"box.obj","context":"interior","platform":"mobile"})"));
    CHECK(!a.has("error")&&a.getInt("triangles")==12&&a["suggestedPolicy"].getBool("occluder"));
    CHECK(ws.call("geometry_analyze",Json::parse(R"({"model":"../outside.obj"})")).has("error"));
    const auto applied=ws.call("geometry_policy_set",Json::parse(R"({"type":"peasant","policy":{"clusters":true,"occlusion":true}})"));
    CHECK(!applied.has("error"));CHECK(ws.project.rulesJson["types"]["peasant"]["view"]["geometry"].getBool("clusters"));
    CHECK(ws.call("geometry_policy_set",Json::parse(R"({"type":"peasant","policy":{"clusters":"bad"}})")).has("error"));
    const auto saved=ws.call("geometry_scene_set",Json::parse(R"({"scene":{"version":1,"hlod":{"enabled":true},"instances":[{"id":"a","model":"box.obj"}]}})"));
    CHECK(!saved.has("error"));CHECK(ws.project.manifest.getStr("geometryScene")=="geometry.json");
    const auto got=ws.call("geometry_scene_get",Json::object());CHECK(got["scene"]["instances"].size()==1);
    const auto invalid=ws.call("geometry_scene_set",Json::parse(R"({"scene":{"version":1,"instances":[{"id":"a","model":"missing.obj"}]}})"));
    CHECK(invalid.has("error"));CHECK(ws.call("geometry_scene_get",Json::object())["scene"]==got["scene"]);
    fs::rename(root/"game"/"geometry.json",root/"game"/"scenery.json");
    ws.project.manifest.set("geometryScene",Json::string("scenery.json"));
    for(const std::string mode:{"lod","strata","auto"}){
        Json params=Json::object();
        params.set("id",Json::string("a"));
        params.set("mode",Json::string(mode));
        CHECK(!ws.call("geometry_strata_set",params).has("error"));
        const Json listed=ws.call("geometry_instances_list",Json::object());
        CHECK(listed.getStr("file")=="scenery.json");
        CHECK(listed["instances"][0].getStr("mode")==mode);
        CHECK(listed["instances"][0].getStr("model")=="box.obj");
    }
    fs::remove_all(root);
}
#endif

TEST(geometry_surface_proxy_near_far_and_hlod) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D renderer;CHECK(renderer.init(dev));renderer.setShadowQuality(ShadowQuality::Off);
    auto data=Json::parse(R"({"version":1,"hlod":{"enabled":true},"instances":[{"id":"a","model":"source.obj","proxy":{"model":"proxy.obj","maxPixels":96}},{"id":"b","model":"source.obj","position":[4,0,0]}]})");
    GeometryScene scene;scene.load(dev,data,[](const std::string&,std::string& out){out=geometrytest::boxObj();return true;});
    CHECK(scene.stats().proxies==1); // parent HLOD must not bypass the explicit proxy threshold
    Camera cam;cam.pitch=0;cam.distance=8;
    auto frame=[&](){renderer.beginScene(cam,800,600);scene.draw(renderer);renderer.render(gfx::PassDesc{});return scene.stats().surfaceProxiesSubmitted;};
    CHECK(frame()==0);cam.distance=200;CHECK(frame()==1);cam.distance=8;CHECK(frame()==0);
    scene.shutdown(dev);renderer.shutdown();
}

TEST(geometry_static_cache_matches_and_rejects_stale_transform) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);
    auto model=geometrytest::grid(2);uploadModel(dev,model);StaticModelCache cache;cache.prepare(model,mat4{});
    Camera cam;cam.pitch=0;cam.distance=20;
    auto frame=[&](const StaticModelCache* c,mat4 world){dev.draws.clear();r.beginScene(cam,800,600);ModelDraw d;d.model=&model;d.world=world;d.staticCache=c;r.drawModel(d);r.render(gfx::PassDesc{});return dev.draws;};
    auto plain=frame(nullptr,mat4{}),cached=frame(&cache,mat4{});CHECK(plain.size()==cached.size());CHECK(!cached.empty());
    if(!cached.empty())CHECK(plain[0].inst==cached[0].inst);
    CHECK(r.profile().cachedModels==1);
    auto moved=mat4::translate({1,0,0});plain=frame(nullptr,moved);cached=frame(&cache,moved);CHECK(r.profile().cachedModels==0);CHECK(plain.size()==cached.size());if(!cached.empty())CHECK(plain[0].inst==cached[0].inst);
    releaseModel(dev,model);r.shutdown();
}
TEST(geometry_instancing_caps_and_preserves_every_instance) {
    using namespace render;
    for(size_t bytes:{size_t(4096),size_t(32768)}){
        entityfxtest::RecordingDevice dev;dev.uniformLimit=bytes;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);CHECK(r.instanceLimit()==bytes/144);
        auto m=geometrytest::grid(2);uploadModel(dev,m);Camera cam;cam.pitch=0;cam.distance=20;r.beginScene(cam,800,600);
        for(int i=0;i<513;++i){ModelDraw d;d.model=&m;d.flash=float(i)/1024;r.drawModel(d);}r.render(gfx::PassDesc{});
        size_t total=0;for(const auto& draw:dev.draws){CHECK(draw.instances<=bytes/144);CHECK(draw.inst.size()*sizeof(float)<=bytes);for(size_t i=0;i<draw.instances;++i)CHECK(draw.inst[i*36+23]==float(total+i)/1024);total+=draw.instances;}
        CHECK(total==513);CHECK(dev.draws.size()==(513+bytes/144-1)/(bytes/144));r.setInstanceLimit(32);CHECK(r.instanceLimit()==std::min<size_t>(32,bytes/144));releaseModel(dev,m);r.shutdown();
    }
}
TEST(geometry_shadow_policy_and_mesh_lod) {
    using namespace render;auto policy=parseGeometryPolicy(Json::parse(R"({"shadowClusters":true,"shadowErrorPixels":2})"));CHECK(policy.shadowClusters&&policy.shadowErrorPixels==2);
    bool bad=false;try{parseGeometryPolicy(Json::parse(R"({"shadowErrorPixels":-1})"));}catch(...){bad=true;}CHECK(bad);
    entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);
    auto m=geometrytest::grid(4);auto coarse=m.meshes[0];coarse.primitives[0].indexCount=6;m.meshes.push_back(coarse);m.meshes[0].lods.push_back({1,10000});m.finalize();uploadModel(dev,m);
    Camera cam;cam.pitch=0;cam.distance=100;
    r.setLodDebugTarget(77);
    r.setLodDiagnosticsEnabled(true);
    auto frame=[&](bool lod){
        r.setModelLodEnabled(lod);
        r.beginScene(cam,800,600);
        ModelDraw d;d.model=&m;d.persistentId=77;
        r.drawModel(d);
        r.render(gfx::PassDesc{});
        CHECK(r.modelStats().cameraLodChains > 0);
        CHECK(r.lodDebugSample().matched && r.lodDebugSample().withChain > 0);
        return r.profile().triangles[1];
    };
    CHECK(frame(false)==32);
    CHECK(r.lodDebugSample().levels[0] > 0);
    CHECK(frame(true)==2);
    CHECK(r.profile().lodNodes==1);
    CHECK(r.lodDebugSample().levels[1] > 0);
    r.setLodDebugTarget(88);
    r.beginScene(cam,800,600);
    ModelDraw other;other.model=&m;other.persistentId=77;
    r.drawModel(other);r.render(gfx::PassDesc{});
    CHECK(!r.lodDebugSample().matched);
    r.setLodDiagnosticsEnabled(false);
    releaseModel(dev,m);r.shutdown();
}
TEST(geometry_prepared_scene_owns_geometry_and_shared_materials) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Off);
    std::map<std::string,std::unique_ptr<Model>> models;
    for(auto key:{"a.obj","b.obj"}){auto m=std::make_unique<Model>(geometrytest::grid(4));Image image;image.tex={9000};image.borrowedTexture=true;m->images.push_back(image);m->materials[0].baseTex=0;models[key]=std::move(m);}
    auto json=Json::parse(R"({"version":1,"hlod":{"enabled":true,"maxPixels":256},"instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj","position":[12,0,0]}]})");
    GeometryScene scene;scene.loadPrepared(dev,json,std::move(models));CHECK(scene.stats().proxies==1);Camera cam;cam.distance=500;cam.pitch=0;r.beginScene(cam,800,600);scene.draw(r);r.render(gfx::PassDesc{});CHECK(scene.stats().submitted==1);CHECK(r.profile().draws[1]==1);scene.shutdown(dev);r.shutdown();
}

TEST(geometry_shadow_clusters_use_light_resolution) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Medium);
    auto m=geometrytest::grid(32);prepareGeometry(m);uploadModel(dev,m);Camera cam;cam.pitch=.8f;cam.distance=200;
    auto frame=[&](bool coarse,bool mask){m.materials[0].alpha=mask?AlphaMode::Mask:AlphaMode::Opaque;r.beginScene(cam,800,600);ModelDraw d;d.model=&m;d.world=mat4::rotateX(-1.5707963f);d.geometry.shadowClusters=coarse;d.geometry.shadowErrorPixels=16;r.drawModel(d);r.render(gfx::PassDesc{});return r.profile();};
    const auto fine=frame(false,false),coarse=frame(true,false),masked=frame(true,true);
    CHECK(fine.triangles[0]>0);CHECK(coarse.triangles[0]<fine.triangles[0]);CHECK(coarse.triangles[1]==fine.triangles[1]);CHECK(masked.triangles[0]==fine.triangles[0]);
    releaseModel(dev,m);r.shutdown();
}
TEST(geometry_offscreen_rigid_caster_is_retained) {
    using namespace render;entityfxtest::RecordingDevice dev;Renderer3D r;CHECK(r.init(dev));r.setShadowQuality(ShadowQuality::Medium);
    auto m=geometrytest::grid(2);uploadModel(dev,m);Camera cam;cam.pitch=.8f;cam.distance=20;r.beginScene(cam,800,600);
    bool found=false;mat4 chosen;
    for(int z=-100;z<=100&&!found;z+=4)for(int x=-100;x<=100&&!found;x+=4){auto xf=mat4::translate({float(x),0,float(z)})*mat4::rotateX(-1.5707963f)*mat4::scale({.1f,.1f,.1f});
        const auto lo=m.boundsMin-float3{3,3,3},hi=m.boundsMax+float3{3,3,3};
        if(!geometryBoxVisible(r.viewProj()*xf,lo,hi)&&geometryBoxVisible(r.lightViewProj()*xf,m.boundsMin,m.boundsMax)){found=true;chosen=xf;}}
    CHECK(found);if(found){ModelDraw d;d.model=&m;d.world=chosen;d.geometry.occlusion=true;r.drawModel(d);r.render(gfx::PassDesc{});CHECK(r.profile().triangles[0]>0);CHECK(r.profile().triangles[1]==0);}
    releaseModel(dev,m);r.shutdown();
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "libraries/include/aiverselib/modeling/Modeling.h"
TEST(geometry_mesh_lod_glb_roundtrip_rejects_cycles) {
    using namespace render;auto m=geometrytest::grid(4);m.meshes.push_back(m.meshes[0]);m.meshes[1].primitives[0].indexCount=6;m.meshes[0].lods.push_back({1,64});m.finalize();
    auto bytes=modeling::exportGlb(m);auto loaded=loadModel("lod.glb",[&](const std::string&,std::string& out){out=bytes;return true;});
    CHECK(loaded->meshes[0].lods.size()==1);CHECK(loaded->meshes[0].lods[0].mesh==1);CHECK(loaded->meshes[0].lods[0].maxPixels==64);
    m.meshes[1].lods.push_back({0,32});bytes=modeling::exportGlb(m);bool rejected=false;try{loadModel("cycle.glb",[&](const std::string&,std::string& out){out=bytes;return true;});}catch(...){rejected=true;}CHECK(rejected);
}
#endif

TEST(geometry_error_projection_respects_backend_near_plane) {
    using namespace render;mat4 clip;
    CHECK(geometryErrorPixels(clip,{-.1f,-.1f,-.5f},{.1f,.1f,-.4f},.01f,800,600,false)<100);
    CHECK(geometryErrorPixels(clip,{-.1f,-.1f,-.5f},{.1f,.1f,-.4f},.01f,800,600,true)>1e20f);
    CHECK(geometryErrorPixels(clip,{-.1f,-.1f,-1.5f},{.1f,.1f,-1.4f},.01f,800,600,false)>1e20f);
}

TEST(geometry_prepared_scene_rejects_null_source_and_recovers) {
    using namespace render;entityfxtest::RecordingDevice dev;GeometryScene scene;
    const auto json=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"a.obj"}]})");
    std::map<std::string,std::unique_ptr<Model>> models;models["a.obj"]=nullptr;
    bool rejected=false;try{scene.loadPrepared(dev,json,std::move(models));}catch(...){rejected=true;}
    CHECK(rejected);CHECK(scene.stats().instances==0);
    models["a.obj"]=std::make_unique<Model>(geometrytest::grid(2));scene.loadPrepared(dev,json,std::move(models));
    CHECK(scene.stats().instances==1);scene.shutdown(dev);
}


TEST(geometry_transactional_reload_preserves_live_scene_on_source_failure) {
    using namespace render;
    entityfxtest::RecordingDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"old.obj"}]})");
    const auto candidate=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"new.obj"},{"id":"b","model":"missing.obj"}]})");
    const auto good=[](const std::string&,std::string& out) {
        out=geometrytest::boxObj();return true;
    };
    scene.loadTransactional(dev,original,good);
    CHECK(scene.stats().instances==1);
    const auto before=scene.stats();
    bool requestedNew=false,rejected=false;
    try {
        scene.loadTransactional(dev,candidate,[&](const std::string& file,std::string& out) {
            if(file=="new.obj"){requestedNew=true;out=geometrytest::boxObj();return true;}
            return false; // Fault injection AFTER the first source was decoded.
        });
    } catch(const std::exception&) {rejected=true;}
    CHECK(requestedNew&&rejected);
    CHECK(scene.stats().instances==before.instances);
    CHECK(scene.stats().groups==before.groups);
    CHECK(scene.stats().proxies==before.proxies);
    CHECK(scene.pendingGpuRetirements()==0); // No old source retired.
    // A previously built model/cache must remain draw-capable.
    Renderer3D renderer;CHECK(renderer.init(dev));renderer.setShadowQuality(ShadowQuality::Off);
    Camera cam;cam.distance=20;cam.pitch=0;
    renderer.beginScene(cam,800,600);
    scene.draw(renderer);
    renderer.render(gfx::PassDesc{});
    CHECK(scene.stats().submitted==1);
    renderer.shutdown();
    scene.loadTransactional(dev,candidate,good);
    CHECK(scene.stats().instances==2);
    scene.shutdown(dev);
}

TEST(geometry_transactional_reload_keeps_strata_policy_and_resources) {
    // Regression: the staging owner was default-constructed, so a
    // transactional reload silently disabled every STRATA path.
    using namespace render;
    entityfxtest::RecordingDevice dev;
    const auto json=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"box.obj"}]})");
    const auto good=[](const std::string&,std::string& out){
        out=geometrytest::boxObj();return true;
    };
    // Reference: the direct (non-transactional) load path.
    GeometryScene reference;
    reference.setStrataStagingEnabled(true);
    reference.load(dev,json,good);
    const auto ref=reference.stats();
    const bool refAsset=reference.strataAsset("box.obj")!=nullptr;
    if(reference.strataStagingSupported())
        CHECK(ref.strataSources+ref.strataSkippedSources+ref.strataFailures>0);
    reference.shutdown(dev);

    GeometryScene scene;
    scene.setStrataStagingEnabled(true);
    scene.setStrataStreamingIndexBudgetBytes(4096);
    for(int pass=0;pass<2;++pass){
        scene.loadTransactional(dev,json,good);
        CHECK(scene.strataStagingEnabled());
        CHECK(scene.strataStreamingIndexBudgetBytes()==4096);
        CHECK(scene.stats().strataSources==ref.strataSources);
        CHECK(scene.stats().strataSkippedSources==ref.strataSkippedSources);
        CHECK(scene.stats().strataFailures==ref.strataFailures);
        CHECK((scene.strataAsset("box.obj")!=nullptr)==refAsset);
    }
    scene.shutdown(dev);
}

TEST(geometry_transactional_reload_preserves_hlod_after_proxy_source_failure) {
    using namespace render;
    entityfxtest::RecordingDevice dev;
    GeometryScene scene;
    const auto oldScene=Json::parse(R"({"version":1,"hlod":{"enabled":true},
        "instances":[{"id":"a","model":"old-a.obj"},{"id":"b","model":"old-b.obj","position":[4,0,0]}]})");
    const auto newScene=Json::parse(R"({"version":1,
        "instances":[{"id":"a","model":"new.obj",
        "proxy":{"model":"missing-proxy.obj","maxPixels":96}}]})");
    const auto good=[](const std::string&,std::string& out){
        out=geometrytest::boxObj();return true;
    };
    scene.loadTransactional(dev,oldScene,good);
    const auto before=scene.stats();
    CHECK(before.instances==2);
    CHECK(before.groups>0);
    bool failed=false;
    try {
        scene.loadTransactional(dev,newScene,[&](const std::string& file,std::string& out) {
            if(file=="missing-proxy.obj")return false;
            out=geometrytest::boxObj();return true;
        });
    }catch(const std::exception&){failed=true;}
    CHECK(failed);
    CHECK(scene.stats().instances==before.instances);
    CHECK(scene.stats().groups==before.groups);
    CHECK(scene.stats().proxies==before.proxies);
    scene.loadTransactional(dev,newScene,good);
    CHECK(scene.stats().instances==1);
    scene.shutdown(dev);
}


namespace geometrytest {
struct GpuUploadFailDevice : entityfxtest::RecordingDevice {
    size_t attempts=0, failAt=0, refused=0;
    bool allowIdle=true;
    gfx::BufferHandle createBuffer(const gfx::BufferDesc& desc) override {
        ++attempts;
        if(failAt && attempts==failAt)return {};
        return entityfxtest::RecordingDevice::createBuffer(desc);
    }
    bool waitForResourceIdle() override {
        ++refused;
        return allowIdle;
    }
};
}

TEST(geometry_transactional_gpu_source_upload_failure_preserves_live) {
    using namespace render;
    geometrytest::GpuUploadFailDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"old","model":"old.obj"}]})");
    const auto replacement=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj"}]})");
    const auto reader=[](const std::string&,std::string& bytes) {
        bytes=geometrytest::boxObj();return true;
    };
    scene.loadTransactional(dev,original,reader);
    CHECK(scene.stats().instances==1);
    const auto before=scene.stats();
    // Let the first source upload allocate its vertex/index buffers.
    // Fail the next model's vertex buffer to exercise partial staging.
    dev.failAt=dev.attempts+3;
    bool rejected=false;
    try {scene.loadTransactional(dev,replacement,reader);}
    catch(const std::exception&) {rejected=true;}
    CHECK(rejected);
    CHECK(dev.attempts>=dev.failAt);
    CHECK(scene.stats().instances==before.instances);
    CHECK(scene.stats().groups==before.groups);
    CHECK(scene.stats().proxies==before.proxies);
    CHECK(scene.pendingGpuRetirements()==0);
    dev.failAt=0;
    scene.loadTransactional(dev,replacement,reader);
    CHECK(scene.stats().instances==2);
    scene.shutdown(dev);
}

TEST(geometry_transactional_gpu_hlod_proxy_upload_failure_preserves_live) {
    using namespace render;
    geometrytest::GpuUploadFailDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"old","model":"old.obj"}]})");
    const auto candidate=Json::parse(R"({"version":1,"hlod":{"enabled":true},
        "instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj","position":[4,0,0]}]})");
    const auto reader=[](const std::string&,std::string& bytes) {
        bytes=geometrytest::boxObj();return true;
    };
    scene.loadTransactional(dev,original,reader);
    const auto before=scene.stats();
    // HLOD proxy upload precedes source uploads when the proxy is created.
    dev.failAt=dev.attempts+1;
    bool rejected=false;
    try {scene.loadTransactional(dev,candidate,reader);}
    catch(const std::exception&) {rejected=true;}
    CHECK(rejected);
    CHECK(dev.attempts>=dev.failAt);
    CHECK(scene.stats().instances==before.instances);
    CHECK(scene.stats().groups==before.groups);
    CHECK(scene.stats().proxies==before.proxies);
    dev.failAt=0;
    scene.loadTransactional(dev,candidate,reader);
    CHECK(scene.stats().instances==2);
    scene.shutdown(dev);
}


TEST(geometry_failed_gpu_idle_preserves_staging_retirement_for_retry) {
    using namespace render;
    geometrytest::GpuUploadFailDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"old","model":"old.obj"}]})");
    const auto candidate=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj"}]})");
    const auto reader=[](const std::string&,std::string& bytes) {
        bytes=geometrytest::boxObj();return true;
    };
    scene.loadTransactional(dev,original,reader);
    const auto before=scene.stats();
    dev.failAt=dev.attempts+3; // fail second source after partial upload
    dev.allowIdle=false;
    bool rejected=false;
    try {scene.loadTransactional(dev,candidate,reader);}
    catch(const std::exception&) {rejected=true;}
    CHECK(rejected);
    CHECK(scene.stats().instances==before.instances);
    CHECK(scene.pendingFailedStages()==1);
    CHECK(scene.pendingGpuRetirements()>0);
    CHECK(dev.refused>0);
    // Successful reload must not delete the earlier failed-stage owner.
    dev.failAt=0;
    dev.allowIdle=true;
    scene.loadTransactional(dev,candidate,reader);
    CHECK(scene.stats().instances==2);
    CHECK(scene.pendingFailedStages()==1);
    scene.shutdown(dev); // retry retirement after the device resumes
    CHECK(scene.pendingFailedStages()==0);
    CHECK(scene.pendingGpuRetirements()==0);
}


namespace geometrytest {
// CPU-only fake GPU completion tokens. An individual completed token is the
// *only* condition that allows collectRetired to destroy that stage's models.
struct GpuTokenDevice : GpuUploadFailDevice {
    uint64_t nextToken=1;
    std::set<uint64_t> completedTokens;
    std::set<uint64_t> closedTokens;
    uint64_t beginResourceRetirement() override {return nextToken++;}
    bool resourceRetirementComplete(uint64_t token) override {
        return completedTokens.count(token)!=0;
    }
    void endResourceRetirement(uint64_t token) override {
        closedTokens.insert(token);
    }
};
}

TEST(geometry_failed_stages_collect_only_their_completed_gpu_tokens) {
    using namespace render;
    geometrytest::GpuTokenDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"old","model":"old.obj"}]})");
    const auto candidate=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj"}]})");
    const auto reader=[](const std::string&,std::string& out) {
        out=geometrytest::boxObj();
        return true;
    };
    scene.loadTransactional(dev,original,reader);
    const auto oldStats=scene.stats();
    dev.allowIdle=false;
    for(int i=0;i<2;++i) {
        // First source is uploaded; the following allocation fails.
        dev.failAt=dev.attempts+3;
        bool rejected=false;
        try {scene.loadTransactional(dev,candidate,reader);}
        catch(const std::exception&) {rejected=true;}
        CHECK(rejected);
    }
    CHECK(scene.pendingFailedStages()==2);
    CHECK(scene.stats().instances==oldStats.instances);
    const auto pending=scene.pendingGpuRetirements();
    CHECK(pending>=2);
    CHECK(!scene.collectRetired(dev)); // two fresh, still-pending tokens
    CHECK(dev.nextToken==3);
    CHECK(scene.pendingFailedStages()==2);
    CHECK(scene.pendingGpuRetirements()==pending);
    CHECK(dev.closedTokens.empty());
    dev.completedTokens.insert(1);
    CHECK(!scene.collectRetired(dev)); // second token remains pending
    CHECK(scene.pendingFailedStages()==1);
    CHECK(scene.pendingGpuRetirements()>0);
    CHECK(dev.closedTokens.count(1)==1);
    CHECK(dev.closedTokens.count(2)==0);
    dev.completedTokens.insert(2);
    CHECK(scene.collectRetired(dev));
    CHECK(scene.pendingFailedStages()==0);
    CHECK(scene.pendingGpuRetirements()==0);
    CHECK(dev.closedTokens.count(2)==1);
    CHECK(scene.stats().instances==oldStats.instances);
    dev.allowIdle=true;
    scene.shutdown(dev);
}

TEST(geometry_failed_stage_backpressure_and_explicit_idle_recovery) {
    using namespace render;
    geometrytest::GpuUploadFailDevice dev;
    GeometryScene scene;
    const auto original=Json::parse(R"({"version":1,"instances":[{"id":"old","model":"old.obj"}]})");
    const auto candidate=Json::parse(R"({"version":1,"instances":[{"id":"a","model":"a.obj"},{"id":"b","model":"b.obj"}]})");
    size_t reads=0;
    const auto reader=[&](const std::string&,std::string& out) {
        ++reads;
        out=geometrytest::boxObj();
        return true;
    };
    scene.loadTransactional(dev,original,reader);
    dev.allowIdle=false;
    for(size_t n=0;n<GeometryScene::kMaxFailedStages;++n) {
        dev.failAt=dev.attempts+3;
        bool rejected=false;
        try {scene.loadTransactional(dev,candidate,reader);}
        catch(const std::exception&) {rejected=true;}
        CHECK(rejected);
        CHECK(scene.pendingFailedStages()==n+1);
    }
    CHECK(scene.stats().instances==1);
    const size_t attemptedBuffers=dev.attempts;
    const size_t attemptedReads=reads;
    bool throttled=false;
    try {scene.loadTransactional(dev,candidate,reader);}
    catch(const std::runtime_error&) {throttled=true;}
    CHECK(throttled);
    CHECK(scene.rejectedFailedStageLoads()==1);
    CHECK(scene.pendingFailedStages()==GeometryScene::kMaxFailedStages);
    CHECK(dev.attempts==attemptedBuffers);
    CHECK(reads==attemptedReads); // backpressure before source loading
    CHECK(!scene.recoverFailedStagesAfterGpuIdle(dev));
    CHECK(scene.pendingFailedStages()==GeometryScene::kMaxFailedStages);
    dev.failAt=0;
    dev.allowIdle=true;
    CHECK(scene.recoverFailedStagesAfterGpuIdle(dev));
    CHECK(scene.pendingFailedStages()==0);
    CHECK(scene.pendingGpuRetirements()==0);
    scene.loadTransactional(dev,candidate,reader);
    CHECK(scene.stats().instances==2);
    scene.shutdown(dev);
}
