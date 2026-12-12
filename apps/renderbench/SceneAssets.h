#pragma once
#include "engine/render/Subsurface.h"
#include "engine/render/Animation.h"
#include "engine/render/Renderer3D.h"
#include "engine/data/Json.h"
#include "engine/render/graph/ShaderGraph.h"
#include <functional>
#include <map>
#include "ShadowGeometry.h"
#include "FocusRibbons.h"
#include "ModelInstances.h"
#include "engine/render/SunShadowRigidPose.h"
#include "engine/render/VirtualShadowHostSettings.h"
#include <optional>
#include "engine/render/MeshOcclusionCache.h"
#include <chrono>
#include <fstream>
#include <filesystem>
#include <stdexcept>

namespace aiverse::bench {
using namespace render;
struct SceneAsset {
    std::unique_ptr<Model> model;
    Pose pose;
    std::vector<mat4> world;
    mat4 transform;
    FocusRibbons ribbons;
    DetailGrid detailGrid;
    std::vector<ModelInstance> instances;   // entry "instances": several draws of one model
    bool animated=false,lightingCaster=true;
    // Authored world-space envelope, verified against the actual rigid
    // node pose each frame; never used to clip ordinary model rendering.
    std::optional<SunVsmWorldBounds> sunVsmMotionBounds;
    std::string path, id;             // recipe "path" and optional "id"
    std::vector<mat4> nodeOverride;   // static asset: per-node world matrices replacing bindWorld (e.g. a flipped switch rocker)
};
struct SceneAssets {
    std::vector<SceneAsset> assets;
    float preparedSeconds=std::numeric_limits<float>::quiet_NaN();
    StaticShadowGeometry shadowGeometry;
    StaticShadowGeometry collisionGeometry;   // collectCollision (--walk): static "bake"/"collide" models
    bool collectCollision=false;
    std::vector<PointLight> lights;
    std::vector<int> shadowResolutions; // per light: baked cube shadow pixels per face, 0 = recipe default
    std::vector<size_t> lightOrder;
    Json audit=Json::array();
    static float3 vector3(const Json& j,float3 fallback={}) {
        return j.isArray()&&j.size()==3?float3{float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())}:fallback;
    }
    static bool secondaryUv(const Json& j) {
        if(j.isObject())for(const auto& [key,value]:j.members()){
            if(key=="texCoord"&&value.integer()!=0)return true;
            if(secondaryUv(value))return true;
        }
        if(j.isArray())for(const auto& value:j.items())if(secondaryUv(value))return true;
        return false;
    }
    // Baked (or cached) local mesh AO: {radius, samples, read|write}. Returns report fields.
    static Json meshOcclusion(Model& model,const Json& settings) {
        const auto begin=std::chrono::steady_clock::now();
        const double samples=settings["samples"].toDouble(64);
        if(samples!=std::floor(samples)||samples<16||samples>256)throw std::runtime_error("meshOcclusion samples must be 16..256");
        const float radius=float(settings["radius"].toDouble(.75));
        if(!std::isfinite(radius)||radius<=.01f||radius>100)throw std::runtime_error("invalid meshOcclusion radius");
        const auto key=meshOcclusionKey(model,radius,int(samples));size_t count=0;Json report=Json::object();
        if(settings.has("read")){
            std::string bytes;if(!platform::readContentFile(settings.getStr("read"),bytes))throw std::runtime_error("cannot read mesh occlusion cache");
            decodeMeshOcclusion(model,bytes,key);report.set("meshOcclusionCacheLoaded",Json::fromBool(true));
        }else count=bakeMeshOcclusion(model,radius,int(samples));
        if(settings.has("write")){
            const auto path=settings.getStr("write");if(std::filesystem::exists(path))throw std::runtime_error("mesh occlusion cache already exists");
            auto bytes=encodeMeshOcclusion(model,key);std::ofstream file(path,std::ios::binary);file.write(bytes.data(),std::streamsize(bytes.size()));
            if(!file)throw std::runtime_error("cannot write mesh occlusion cache");
        }
        report.set("meshOcclusionVertices",Json::number(int64_t(count)));
        report.set("meshOcclusionBakeMs",Json::number(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count()));
        std::fprintf(stderr,"Local mesh occlusion: %zu vertices\n",count);
        return report;
    }
    std::map<std::string,std::shared_ptr<const graph::Program>> materialGraphs;
    void applyGraphs(Model& model,const Json& bindings) {
        for(const auto& [name,file]:bindings.members()) {
            auto it=std::find_if(model.materials.begin(),model.materials.end(),[&](const Material& m){return m.name==name;});
            if(it==model.materials.end())throw std::runtime_error("unknown graph material: "+name);
            const auto path=file.str();
            auto& program=materialGraphs[path];
            if(!program){
                std::string bytes;
                if(!platform::readContentFile(path,bytes))throw std::runtime_error("cannot read material graph: "+path);
                program=std::make_shared<graph::Program>(graph::compile(Json::parse(bytes),"material"));
            }
            it->shaderGraph=program;
            for(size_t i=0;i<program->textures.size();++i) {
                const auto& texturePath=program->textures[i];
                auto image=std::find_if(model.images.begin(),model.images.end(),[&](const Image& value){return value.name==texturePath;});
                if(image==model.images.end()) {
                    std::string bytes;Image decoded;decoded.name=texturePath;
                    if(!platform::readContentFile(texturePath,bytes)||!decodeImage(bytes,decoded))
                        throw std::runtime_error("cannot read material graph texture: "+texturePath);
                    model.images.push_back(std::move(decoded));
                    it->graphTextures[i]=int(model.images.size()-1);
                } else it->graphTextures[i]=int(image-model.images.begin());
            }
            std::fprintf(stderr,"material graph: %s <- %s (%zu textures, %d samples)\n",name.c_str(),path.c_str(),program->textures.size(),program->samples);
        }
    }
    // Loads config "models" [first, first + count) and, once the last model is in, the recipe point lights:
    // a loading screen calls it one model per frame (Bench::initStep), everything else in one call.
    std::function<void(render::Model&,const std::string&)> beforeUpload;   // host hook after load, before upload
    void load(gfx::Device& d,const Json& config,Json& warnings,Json& notes,bool bakeShadows=false,size_t first=0,size_t count=size_t(-1)) {
        const size_t modelCount=config["models"].size(),stop=count>=modelCount-std::min(first,modelCount)?modelCount:first+count;
        for(size_t index=first;index<stop;++index) {
            const Json& entry=config["models"][index];
            const std::string path=entry.getStr("path");
            std::vector<std::string> problems;
            // FBX archives keep textures in a separate directory. A declared search root is
            // portable; never read the author's absolute DCC paths from inside an asset.
            auto read=[&](const std::string& file,std::string& bytes){
                if(platform::readContentFile(file,bytes))return true;
                const std::string root=entry.getStr("textureRoot");
                return !root.empty()&&platform::readContentFile(root+"/"+std::filesystem::path(file).filename().string(),bytes);
            };
            SceneAsset a;a.path=path;a.id=entry.getStr("id");a.model=loadModel(path,read,&problems);
            if(a.model&&beforeUpload)beforeUpload(*a.model,path);   // texture budget (ModelTextureBudget.h), before the first upload
            // Optional uniform ("scale": 0.6) or per-axis ("scale": [x, y, z]) scale after the translation.
            const float3 scale=entry["scale"].isArray()?vector3(entry["scale"],{1,1,1}):
                float3{float(entry["scale"].toDouble(1)),float(entry["scale"].toDouble(1)),float(entry["scale"].toDouble(1))};
            a.transform=mat4::translate(vector3(entry["translation"]))*mat4::scale(scale);
            a.instances=parseModelInstances(entry,scale);
            a.detailGrid.read(entry);
            if(entry.has("sunVsmMotionBounds")){
                const auto& b=entry["sunVsmMotionBounds"];
                auto point=[](const Json& v){
                    if(!v.isArray()||v.size()!=3||!v[0].isNumber()||!v[1].isNumber()||!v[2].isNumber())
                        throw std::runtime_error("sunVsmMotionBounds requires min/max xyz");
                    return float3{float(v[0].toDouble()),float(v[1].toDouble()),float(v[2].toDouble())};
                };
                if(!b.isObject()||b.size()!=2)throw std::runtime_error("invalid sunVsmMotionBounds");
                const SunVsmWorldBounds box{point(b["min"]),point(b["max"])};
                if(!box.valid())throw std::runtime_error("sunVsmMotionBounds outside finite world");
                a.sunVsmMotionBounds=box;
            }
            std::string source;Json gltf;
            if(std::filesystem::path(path).extension()==".gltf"&&read(path,source))gltf=Json::parse(source);
            for(const auto& problem:problems) {
                bool replaced=(!gltf.isNull()&&!secondaryUv(gltf["materials"])&&problem.ends_with("TEXCOORD_1 is ignored"))||problem.ends_with("cameras are ignored")||problem.ends_with("cameras and lights are ignored")||problem.ends_with("extension KHR_lights_punctual is ignored");
                (replaced?notes:warnings).push(Json::string(problem));
                std::fprintf(stderr,"asset %s: %s\n",replaced?"note":"warning",problem.c_str());
            }
            for(const auto& [name, override] : entry["materials"].members()) {
                auto it=std::find_if(a.model->materials.begin(),a.model->materials.end(),[&](const Material& m){return m.name==name;});
                if(it==a.model->materials.end())throw std::runtime_error("unknown material override: "+name);
                auto& m=*it;auto c=vector3(override["baseColor"],{m.baseColor.x,m.baseColor.y,m.baseColor.z});m.baseColor={c.x,c.y,c.z,m.baseColor.w};
                m.emissive=vector3(override["emissive"],m.emissive);
                m.emissiveStrength=float(override["emissiveStrength"].toDouble(m.emissiveStrength));
                m.vertexColors=override.getBool("vertexColors",m.vertexColors);
                m.metallic=float(override["metallic"].toDouble(m.metallic));m.roughness=float(override["roughness"].toDouble(m.roughness));
                auto image=[&](const char* key,bool roughness){
                    std::string file=override.getStr(key);if(file.empty())return -1;
                    std::string bytes;Image img;img.name=file;
                    if(!read(file,bytes)||!decodeImage(bytes,img))throw std::runtime_error("invalid material image: "+file);
                    if(roughness)for(size_t i=0;i<img.rgba.size();i+=4){img.rgba[i+1]=img.rgba[i];img.rgba[i]=255;img.rgba[i+2]=255;img.rgba[i+3]=255;}
                    int index=int(a.model->images.size());a.model->images.push_back(std::move(img));return index;
                };
                if(override.has("baseTexture"))m.baseTex=image("baseTexture",false);
                if(override.has("normalTexture"))m.normalTex=image("normalTexture",false);
                if(override.has("roughnessTexture")){m.mrTex=image("roughnessTexture",true);m.roughness=1;}
                // Universal subsurface block (docs/subsurface.md): a preset name or a block object.
                if(override.has("subsurface")&&!applySubsurfaceJson(m.subsurface,override["subsurface"],
                       [&](const std::string& w){throw std::runtime_error("material "+name+": subsurface: "+w);}))
                    throw std::runtime_error("material "+name+": invalid subsurface");
            }
            applyGraphs(*a.model,entry["materialGraphs"]);
            std::string animation=entry.getStr("animation");
            if(!animation.empty()) {
                std::vector<std::string> animProblems;
                auto anim=loadModel(animation,read,&animProblems);
                for(const auto& problem:animProblems)warnings.push(Json::string(problem));
                size_t channels=0;
                for(auto clip:anim->clips){
                    std::vector<AnimChannel> mapped;
                    for(auto channel:clip.channels) {
                        int node=a.model->findNode(anim->nodes.at(size_t(channel.node)).name);
                        if(node>=0){channel.node=node;mapped.push_back(std::move(channel));++channels;}
                    }
                    clip.channels=std::move(mapped);if(!clip.channels.empty())a.model->clips.push_back(std::move(clip));
                }
                if(!channels)throw std::runtime_error("animation has no matching channels: "+animation);
                a.animated=true;bindPose(*a.model,a.pose);
            }
            if(entry["lights"].boolean()) {
                for(size_t i=0;i<a.model->nodes.size();++i) {
                    int li=a.model->nodes[i].light;if(li<0)continue;
                    const auto& definition=a.model->lights.at(size_t(li));
                    if(definition.type!=ModelLight::Type::Point)throw std::runtime_error("benchmark only supports point lights");
                    PointLight l;auto p=a.transform*a.model->bindWorld.at(i)*float4{0,0,0,1};l.pos={p.x,p.y,p.z};
                    // The RTS light system uses display RGB and finite game-unit attenuation.
                    auto srgb=[](float x){return x<=0.0031308f?12.92f*x:1.055f*std::pow(x,1.0f/2.4f)-0.055f;};
                    auto color=vector3(entry["lightColor"],definition.color);
                    l.color={srgb(color.x),srgb(color.y),srgb(color.z)};l.intensity=definition.intensity*float(entry["lightIntensityScale"].toDouble(1));
                    l.radius=definition.range>0?definition.range:float(entry["lightRadius"].toDouble(0.75));l.key=uint32_t(lights.size()+1);
                    lights.push_back(l);shadowResolutions.push_back(0);
                }
            }
            Json item=Json::object();item.set("path",Json::string(path));item.set("animated",Json::fromBool(a.animated));
            uint64_t triangles=0;for(const auto& n:a.model->nodes)if(n.mesh>=0)for(const auto& p:a.model->meshes[size_t(n.mesh)].primitives)triangles+=p.indexCount/3;
            item.set("triangles",Json::number(int64_t(triangles)));item.set("clips",Json::number(int64_t(a.model->clips.size())));
            if(a.animated){
                const auto& clip=a.model->clips.back();Pose start,end;std::vector<mat4> wa,wb;
                bindPose(*a.model,start);bindPose(*a.model,end);sampleClip(clip,0,start);sampleClip(clip,std::min(0.5f,clip.duration),end);
                worldMatrices(*a.model,start,wa);worldMatrices(*a.model,end,wb);int moving=0;
                for(size_t n=0;n<wa.size();++n){bool changed=false;for(int k=0;k<16;++k)changed|=std::abs(wa[n].m[k]-wb[n].m[k])>1e-5f;if(changed)++moving;}
                item.set("animationDurationSeconds",Json::number(double(clip.duration)));item.set("animatedNodes",Json::number(int64_t(moving)));
                if(!moving)throw std::runtime_error("animation pose does not change: "+path);
            }
            auto xyz=[](float3 v){Json j=Json::array();for(float x:{v.x,v.y,v.z})j.push(Json::number(double(x)));return j;};
            item.set("boundsMin",xyz(a.model->boundsMin));item.set("boundsMax",xyz(a.model->boundsMax));
            std::fprintf(stderr,"loaded %s: %llu triangles, %zu clips, bounds %s .. %s\n",path.c_str(),(unsigned long long)triangles,a.model->clips.size(),item["boundsMin"].dump().c_str(),item["boundsMax"].dump().c_str());
            if(entry.has("meshOcclusion")){
                if(a.animated)throw std::runtime_error("meshOcclusion needs a static model: "+path);
                item.set("meshOcclusion",meshOcclusion(*a.model,entry["meshOcclusion"]));
            }
            // "bake": false — drawn only (e.g. a dark card closing a gap in the asset); not a light-cache input.
            if(bakeShadows&&!a.animated&&entry.getBool("bake",true)){
                std::vector<bool> casts;for(const auto& m:a.model->materials)casts.push_back(m.castShadow);   // drawn as authored
                if(streamedEntry(config,entry.getStr("id")))dropEmissiveCasters(*a.model);   // AIVERSE_STREAMING=off: same casters
                if(a.instances.empty())appendShadowGeometry(shadowGeometry,*a.model,a.transform);
                else for(const auto& i:a.instances)appendShadowGeometry(shadowGeometry,*a.model,i.world);
                for(size_t m=0;m<casts.size();++m)a.model->materials[m].castShadow=casts[m];
            }
            a.lightingCaster=entry.getBool("bake",true);
            if(collectCollision&&!a.animated&&entry.getBool("collide",a.lightingCaster)){   // StreamedStaticGeometry.h rule
                if(a.instances.empty())appendCollisionGeometry(collisionGeometry,*a.model,a.transform);
                else for(const auto& i:a.instances)appendCollisionGeometry(collisionGeometry,*a.model,i.world);
            }
            if(entry.getBool("focusRibbons",false)){
                if(a.animated || !a.instances.empty() || a.detailGrid.step)
                    throw std::runtime_error("Focus ribbons require a single static draw");
                float focus=.5f,width=.37f;
                for(const auto& fx:config["postfx"]["effects"].items())if(fx.getStr("type")=="tiltShift"){
                    focus=float(fx["focus"].toDouble(focus));width=float(fx["width"].toDouble(width));
                }
                a.ribbons.load(*a.model,a.transform,focus,width);
            }
            if(!uploadModel(d,*a.model,a.animated && (config.has("dynamicGI")||config.has("luma"))))throw std::runtime_error("addon upload failed: "+d.lastError());
            audit.push(item);assets.push_back(std::move(a));
        }
        if(stop<modelCount)return;   // the rest of the models (and the recipe lights) come with a later call
        // Recipe lights use linear RGB, like glTF punctual lights.
        for(const auto& entry:config["pointLights"].items()) {
            if(!entry["position"].isArray()||entry["position"].size()!=3||!entry["color"].isArray()||entry["color"].size()!=3)
                throw std::runtime_error("point light requires position and color xyz");
            PointLight light;light.pos=vector3(entry["position"]);auto color=vector3(entry["color"]);
            light.radius=float(entry["radius"].toDouble(0));light.intensity=float(entry["intensity"].toDouble(0));
            for(float value:{light.pos.x,light.pos.y,light.pos.z,color.x,color.y,color.z,light.radius,light.intensity})
                if(!std::isfinite(value))throw std::runtime_error("nonfinite recipe point light");
            if(light.radius<=0||light.intensity<0||light.intensity>1e6f||color.x<0||color.y<0||color.z<0||color.x>1||color.y>1||color.z>1)
                throw std::runtime_error("recipe point light out of range");
            auto srgb=[](float value){return value<=.0031308f?12.92f*value:1.055f*std::pow(value,1.0f/2.4f)-.055f;};
            light.color={srgb(color.x),srgb(color.y),srgb(color.z)};light.key=uint32_t(lights.size()+1);
            light.shadowMode=parseShadowVisibilityMode(entry.getStr("shadowMode","auto"));
            // Optional per-light baked shadow resolution: wide lights whose shadows fall on far walls need more.
            const double shadowResolution=entry["shadowResolution"].toDouble(0);
            if(shadowResolution!=0&&(!std::isfinite(shadowResolution)||shadowResolution<16||shadowResolution>256||std::floor(shadowResolution)!=shadowResolution))
                throw std::runtime_error("point light shadowResolution must be an integer in 16..256");
            // Optional area source radius (metres, 0..0.99): softer baked shadows far from their contact (PCSS).
            light.sourceRadius=float(entry["sourceRadius"].toDouble(0));
            if(!std::isfinite(light.sourceRadius)||light.sourceRadius<0||light.sourceRadius>=1)throw std::runtime_error("point light sourceRadius must be 0..0.99");
            lights.push_back(light);shadowResolutions.push_back(int(shadowResolution));
        }
        lightOrder.resize(lights.size());for(size_t i=0;i<lights.size();++i)lightOrder[i]=i;
    }
    void selectLights(float3 eye) {
        std::stable_sort(lightOrder.begin(),lightOrder.end(),[&](size_t a,size_t b){
            auto da=lights[a].pos-eye,db=lights[b].pos-eye;
            float aa=dot(da,da),bb=dot(db,db);return aa==bb?a<b:aa<bb;
        });
    }
    void prepareAnimation(float seconds) {
        if(seconds==preparedSeconds)return;
        for(auto& a:assets)if(a.animated) {
            bindPose(*a.model,a.pose);const auto& clip=a.model->clips.back();
            sampleClip(clip,clip.duration>0?std::fmod(seconds,clip.duration):0,a.pose);
            worldMatrices(*a.model,a.pose,a.world);
        }
        preparedSeconds=seconds;
    }
    int focusedRibbons=0;
    bool appendSunVsmResidentBounds(SunVsmEnvelopeBuilder& envelope,size_t expected)const{
        if(assets.size()!=expected||expected>65536)return envelope.reject();
        for(const auto& a:assets){
            const auto* m=a.model.get();
            if(!m||a.detailGrid.step||!a.ribbons.blades.empty()||!a.nodeOverride.empty()||
               m->geometry||m->bspVisibility||m->hasPortableImageAlias()||!m->vb.valid()||!m->ib.valid()||
               !m->skins.empty())return envelope.reject();
            if(a.animated){
                SunVsmWorldBounds actual;
                if(!a.sunVsmMotionBounds||!a.instances.empty()||
                   !sunVsmRigidPoseBounds(*m,a.transform,a.world,actual)||
                   !sunVsmPoseInsideEnvelope(actual,*a.sunVsmMotionBounds)||
                   !envelope.append(*a.sunVsmMotionBounds))return envelope.reject();
                continue;
            }
            if(!m->clips.empty())return envelope.reject();
            const SunVsmWorldBounds local{m->boundsMin,m->boundsMax};
            if(a.instances.empty()){
                if(!envelope.append(local,a.transform))return false;
            }else for(const auto& i:a.instances)
                if(!envelope.append(local,i.world))return false;
        }
        return true;
    }
    void draw(Renderer3D& r,float seconds,bool lightEnabled) {
        prepareAnimation(seconds);
        const bool vsm=r.wantsSunVsmCasterSources();
        if(vsm){
            SunVsmEnvelopeBuilder proof;
            if(!appendSunVsmResidentBounds(proof,assets.size()))r.rejectSunVsmCasterSource();
        }
        FocusRibbons::Picks picks{};
        for(const auto& a:assets)a.ribbons.rank(r.camera(),picks);
        focusedRibbons=0;
        for(auto& a:assets) {
            a.ribbons.apply(*a.model,picks);
            focusedRibbons+=a.ribbons.count;
            if(a.detailGrid.step){a.detailGrid.draw(r,*a.model);continue;}
            if(!a.animated&&!a.instances.empty()){drawModelInstances(r,*a.model,a.transform,a.instances,nullptr,vsm);continue;}
            ModelDraw md;md.model=a.model.get();md.world=a.transform;
            if(vsm&&!a.animated)md.sunVsmStaticCaster=true;
            if(a.animated){md.nodeWorld=&a.world;md.pose=&a.pose;}
            else if(a.nodeOverride.size()==a.model->nodes.size())md.nodeWorld=&a.nodeOverride;
            r.drawModel(md);
        }
        if(lightEnabled)for(size_t i=0;i<std::min(lightOrder.size(),LightSystem::kMaxLights);++i)r.lights.add(lights[lightOrder[i]]);
    }
    void release(gfx::Device& d){for(auto& a:assets)releaseModel(d,*a.model);assets.clear();}
};
}
