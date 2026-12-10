#pragma once
// Strict synthetic reference GLB adapter. Reuse the engine glTF loader;
// never retain the reference node translation in the movable CPU model.
#include "engine/buildings/BuildingLiftAuthoredCollision.h"
#include "engine/buildings/BuildingLiftRenderState.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>

namespace aiverse::building {
inline bool loadAuthoredLiftModels(const std::string& glb,const Json& resource,
                                  uint32_t feature,BuildingLiftRenderState::AuthoredModels& out,
                                  std::string* error=nullptr){
    auto fail=[&](const std::string& why){if(error)*error=why;return false;};
    if(glb.size()<28||glb.size()>32u*1024u*1024u||
       !BuildingLiftAuthoredCollision::planIds(resource,feature,1,4096))
        return fail("Invalid reference GLB or collision layout budget");
    auto u32=[&](size_t o){
        return uint32_t(uint8_t(glb[o]))|(uint32_t(uint8_t(glb[o+1]))<<8)|
               (uint32_t(uint8_t(glb[o+2]))<<16)|(uint32_t(uint8_t(glb[o+3]))<<24);
    };
    if(u32(0)!=0x46546c67u||u32(4)!=2||u32(8)!=glb.size())
        return fail("Expected complete GLB v2");
    const size_t jsonSize=u32(12);
    if(jsonSize>glb.size()-28||jsonSize%4||u32(16)!=0x4e4f534au||
       u32(24+jsonSize)!=0x004e4942u||u32(20+jsonSize)!=glb.size()-28-jsonSize)
        return fail("Expected one JSON and one BIN chunk");
    try{
        const auto json=Json::parse(glb.substr(20,jsonSize));
        const auto& motion=resource["motion"];
        const auto& nodes=json["nodes"];
        const auto& declared=motion["nodes"];
        if(!json["extras"]["synthetic"].boolean()||!nodes.isArray()||
           nodes.size()!=declared.size()||json["meshes"].size()!=nodes.size()||
           json["scenes"].size()!=1||json["scenes"][size_t(0)]["nodes"].size()!=nodes.size()||
           json["scene"].integer()!=0||json["buffers"].size()!=1||
           json["buffers"][size_t(0)].has("uri")||json["images"].size()||
           json["textures"].size()||json["animations"].size()||json["skins"].size()||
           json["extensionsUsed"].size()||json["extensionsRequired"].size())
            return fail("Unsupported synthetic reference model structure");
        // Bound allocations BEFORE invoking the general-purpose GLB loader.
        // This reference format deliberately has only packed float vertex
        // accessors, one unindexed triangle primitive per node, no textures.
        const auto& accessors=json["accessors"];
        const auto& views=json["bufferViews"];
        if(!accessors.isArray()||!views.isArray()||accessors.size()>246||
           views.size()!=accessors.size()||json["materials"].size()>82||
           json["buffers"][size_t(0)]["byteLength"].integer(-1)!=int64_t(glb.size()-28-jsonSize))
            return fail("Reference GLB table or binary budget invalid");
        std::set<int64_t> usedViews;
        size_t vertexComponents=0;
        for(const auto& acc:accessors.items()){
            const auto view=acc["bufferView"].integer(-1),count=acc["count"].integer(-1);
            const auto type=acc["type"].str();
            const uint64_t width=type=="VEC3"?3:type=="VEC2"?2:0;
            if(view<0||size_t(view)>=views.size()||!usedViews.insert(view).second||
               count<=0||count>500000||!width||acc["componentType"].integer()!=5126||
               acc.has("sparse")||acc.has("normalized")||acc["byteOffset"].integer()!=0)
                return fail("Unsupported packed reference accessor");
            const auto& v=views[size_t(view)];
            const auto offset=v["byteOffset"].integer(-1),len=v["byteLength"].integer(-1);
            if(v["buffer"].integer(-1)!=0||offset<0||offset%4||
               len!=count*int64_t(width)*4||v.has("byteStride")||
               uint64_t(offset)+uint64_t(len)>glb.size()-28-jsonSize)
                return fail("Reference accessor exceeds binary chunk");
            vertexComponents+=size_t(count)*size_t(width);
            if(vertexComponents>4000000)return fail("Reference vertex budget exceeded");
        }
        size_t vertices=0;
        std::set<int64_t> usedAccessors;
        for(const auto& mesh:json["meshes"].items()){
            const auto& primitives=mesh["primitives"];
            if(!primitives.isArray()||primitives.size()!=1||mesh.has("weights")||mesh.has("extensions"))
                return fail("Expected one rigid primitive per authored node");
            const auto& p=primitives[size_t(0)];
            const auto& attrs=p["attributes"];
            if(!attrs.isObject()||attrs.size()!=3||p.has("indices")||p.has("targets")||
               p.has("extensions")||p["mode"].integer(-1)!=4)
                return fail("Unsupported reference primitive layout");
            int64_t count=0;
            for(const auto* semantic:{"POSITION","NORMAL","TEXCOORD_0"}){
                const auto idx=attrs[semantic].integer(-1);
                if(idx<0||size_t(idx)>=accessors.size()||!usedAccessors.insert(idx).second)
                    return fail("Missing or repeated reference vertex accessor");
                const auto& acc=accessors[size_t(idx)];
                const bool tex=std::string(semantic)=="TEXCOORD_0";
                if(acc["type"].str()!=(tex?"VEC2":"VEC3"))return fail("Wrong vertex accessor shape");
                const auto n=acc["count"].integer();
                if(count&&n!=count)return fail("Reference attribute counts differ");
                count=n;
            }
            if(count%3)return fail("Incomplete reference triangle");
            vertices+=size_t(count);
            if(vertices>500000)return fail("Reference triangle budget exceeded");
        }
        if(usedAccessors.size()!=accessors.size())return fail("Unexpected reference accessors");
        const auto& anchor=json["extras"]["sourceAnchorM"];
        if(anchor.size()!=3)return fail("Missing reference anchor");
        for(size_t i=0;i<3;++i)
            if(!anchor[i].isNumber()||anchor[i].toDouble()!=motion["sourceAnchorM"][i].toDouble())
                return fail("Reference anchor differs from collision resource");
        std::map<std::string,const Json*> expected;
        for(const auto& n:declared.items())expected.emplace(n["id"].str(),&n);
        std::set<std::string> seen;
        std::set<int64_t> meshes,roots;
        for(const auto& root:json["scenes"][size_t(0)]["nodes"].items()){
            const auto idx=root.integer(-1);
            if(!root.isNumber()||idx<0||size_t(idx)>=nodes.size()||!roots.insert(idx).second)
                return fail("Invalid reference root inventory");
        }
        for(const auto& n:nodes.items()){
            const auto id=n["name"].str();
            const auto it=expected.find(id);
            const auto mesh=n["mesh"].integer(-1);
            if(it==expected.end()||!seen.insert(id).second||
               mesh<0||size_t(mesh)>=nodes.size()||!meshes.insert(mesh).second||
               n.has("matrix")||n.has("rotation")||n.has("scale")||n.has("children")||
               n.has("skin")||n.has("weights")||n.has("extensions")||
               n["translation"].size()!=3)
                return fail("Unexpected reference node: "+id);
            for(size_t i=0;i<3;++i)
                if(!n["translation"][i].isNumber()||
                   std::abs(n["translation"][i].toDouble()-(*it->second)["closedMm"][i].integer()/1000.)>1e-6)
                    return fail("Reference translation mismatch: "+id);
        }
        std::vector<std::string> warnings;
        auto model=render::loadGltf("authored-lift.glb",glb,
            [](const std::string&,std::string&){return false;},&warnings);
        if(!model||!warnings.empty()||model->nodes.size()!=nodes.size()||
           model->vertices.size()>500000||model->indices.size()>1500000||
           !model->images.empty()||!model->skins.empty()||!model->clips.empty())
            return fail("Reference GLB decode rejected or exceeds geometry budget");
        std::map<std::string,std::array<double,6>> bounds;
        for(const auto& row:resource["boxes"].items()){
            std::array<double,6> b{1e30,1e30,1e30,-1e30,-1e30,-1e30};
            for(const auto& box:row["boundsMm"].items())for(size_t i=0;i<3;++i){
                b[i]=std::min(b[i],box[i].integer()/1000.);
                b[i+3]=std::max(b[i+3],box[i+3].integer()/1000.);
            }
            bounds.emplace(row["id"].str(),b);
        }
        BuildingLiftRenderState::AuthoredModels staged;
        for(const auto& node:model->nodes){
            if(node.parent>=0||!node.children.empty()||node.mesh<0||
               size_t(node.mesh)>=model->meshes.size()||node.skin>=0||node.light>=0||
               !expected.contains(node.name))return fail("Decoded node inventory differs");
            const auto& mesh=model->meshes[size_t(node.mesh)];
            if(mesh.primitives.empty()||mesh.deformable||!mesh.lods.empty()||
               !mesh.materialBatches.empty()||mesh.shadowBatch.indexCount)
                return fail("Unsupported reference mesh");
            const auto& b=bounds.at(node.name);
            const std::array<double,6> actual{mesh.boundsMin.x,mesh.boundsMin.y,mesh.boundsMin.z,
                                              mesh.boundsMax.x,mesh.boundsMax.y,mesh.boundsMax.z};
            for(size_t i=0;i<6;++i)
                if(!std::isfinite(actual[i])||std::abs(actual[i]-b[i])>0.001)
                    return fail("Reference mesh/collision bounds mismatch: "+node.name);
            auto part=std::make_unique<render::Model>();
            part->path="authored-lift/"+node.name;
            part->materials=model->materials;
            render::MeshDef local;
            local.name=node.name;
            for(const auto& p:mesh.primitives){
                if(!p.indexCount||p.indexCount%3||!p.vertexCount||p.morphTargets||
                   !p.jointPalette.empty()||!p.variantMaterial.empty()||p.material<0||
                   size_t(p.material)>=part->materials.size()||
                   uint64_t(p.firstVertex)+p.vertexCount>model->vertices.size()||
                   uint64_t(p.firstIndex)+p.indexCount>model->indices.size())
                    return fail("Invalid rigid mesh primitive");
                auto copy=p;
                copy.firstVertex=uint32_t(part->vertices.size());
                copy.firstIndex=uint32_t(part->indices.size());
                part->vertices.insert(part->vertices.end(),model->vertices.begin()+p.firstVertex,
                    model->vertices.begin()+p.firstVertex+p.vertexCount);
                for(uint32_t i=0;i<p.indexCount;++i){
                    const auto idx=model->indices[p.firstIndex+i];
                    if(idx<p.firstVertex||idx-p.firstVertex>=p.vertexCount)
                        return fail("Reference primitive index escapes local vertex span");
                    part->indices.push_back(copy.firstVertex+idx-p.firstVertex);
                }
                local.primitives.push_back(std::move(copy));
            }
            part->meshes.push_back(std::move(local));
            render::Node localNode;localNode.name=node.name;localNode.mesh=0;localNode.runtimeMutable=true;
            part->nodes.push_back(std::move(localNode)); // identity bind transform
            part->batching.autoLod=false;
            part->batching.mergeRigid=false;
            part->batching.geometryPoolPolicy=render::Model::Batching::GeometryPoolPolicy::Dedicated;
            part->finalize();
            if(!staged.emplace(node.name,std::move(part)).second)
                return fail("Duplicate decoded node");
        }
        if(staged.size()!=expected.size())return fail("Missing decoded reference nodes");
        out=std::move(staged);
        if(error)error->clear();return true;
    }catch(const std::exception& e){return fail(e.what());}
}
} // namespace aiverse::building
