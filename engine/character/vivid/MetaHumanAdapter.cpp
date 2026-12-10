#include "MetaHumanAdapter.h"
#include "engine/render/Animation.h"
#include "Face.h"
#include "HumanAppearance.h"
#include "engine/spatial/CenterCellClusters.h"
#include "engine/spatial/TriangleBvh.h"
#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <map>
#include <tuple>
#include <vector>
#include <iterator>
#include <cmath>
#include <cstdint>

namespace aiverse::vivid {
namespace {
std::string lower(std::string s){for(auto& c:s)c=char(std::tolower((unsigned char)c));return s;}
// glTF importers append "_<index>" / ".001" to duplicate node names.
std::string bone(std::string n){const auto slash=n.rfind('/');if(slash!=std::string::npos)n=n.substr(slash+1);
    static const std::regex suffix(R"((\.\d+|_\d+)$)");std::string prev;
    while(prev!=n){prev=n;if(n.size()>2&&std::regex_search(n,suffix)&&!std::regex_match(n,std::regex(R"((spine|neck)_0\d)")))n=std::regex_replace(n,suffix,"");}
    return n;}
bool has(const std::string& s,const char* part){return s.find(part)!=std::string::npos;}
}

MetaHumanReport adaptMetaHuman(const render::Model& m) {
    MetaHumanReport r;
    std::set<std::string> bones;
    for(const auto& n:m.nodes){const auto b=bone(n.name);bones.insert(b);
        if(b.rfind("FACIAL_",0)==0)++r.facialJoints;
        const auto l=lower(b);if(has(l,"corrective")||has(l,"_bulge")||has(l,"_half_")||has(l,"latissimus"))++r.correctiveJoints;}
    r.skins=int(m.skins.size());
    const bool ue5=bones.contains("spine_05")&&bones.contains("neck_02")&&bones.contains("head")&&bones.contains("pelvis");
    if(ue5){r.score+=2;r.headBone="head";}
    if(r.facialJoints>50)++r.score;
    // Meshes: FaceMesh (head), groom cards, body / clothing.
    std::set<std::string> face;
    int maxLod=0;static const std::regex lod(R"(_LOD(\d+)$)",std::regex::icase);
    for(const auto& mesh:m.meshes){
        std::smatch mm;if(std::regex_search(mesh.name,mm,lod))maxLod=std::max(maxLod,std::stoi(mm[1]));
        const auto l=lower(mesh.name);
        if(has(l,"facemesh")){face.insert(mesh.name);++r.score;}
        else if(has(l,"eyebrows")||has(l,"eyelashes")||has(l,"lashes"))face.insert(mesh.name);
    }
    r.lodLevels=maxLod+1;
    r.faceMeshes.assign(face.begin(),face.end());
    for(const auto& mat:m.materials){
        const auto l=lower(mat.name);std::string role;
        if(has(l,"head_shader")||has(l,"bodysynthesized")||has(l,"_body_")||has(l,"skin"))role="skin";
        else if(has(l,"eyeleft")||has(l,"eyeright"))role="eyes";
        else if(std::regex_search(l,std::regex(R"((^|_)eye[lr]_baked)"))) {
            // Baked eye map (iris + sclera painted, iris centred in texture space): VIVID's eye BRDF
            // (corneal refraction, wet coat) over the painted texture.
            role="eyes";
            r.lookValues.emplace_back("eyes.bakedIris",1.f);
            r.lookValues.emplace_back("eyes.roughness",.1f);   // smooth wet cornea: sharp light glints
            float radius=.16f;
            if(mat.baseTex>=0&&std::size_t(mat.baseTex)<m.images.size()) {
                // Iris radius from the map: rings of mean luminance around the centre; the edge is where
                // it first climbs half-way from the iris to the sclera.
                const auto& im=m.images[std::size_t(mat.baseTex)];
                const std::vector<std::uint8_t>* px=!im.rgba.empty()?&im.rgba:im.sharedRgba.get();
                if(px&&im.width>16&&im.height>16&&px->size()>=std::size_t(im.width)*std::size_t(im.height)*4) {
                    constexpr int bins=64;double sum[bins]={},cnt[bins]={};
                    for(int y=0;y<im.height;y+=2)for(int x=0;x<im.width;x+=2) {
                        const double u=(x+.5)/im.width-.5,v=(y+.5)/im.height-.5,d=std::sqrt(u*u+v*v);
                        const int b=int(d/.5*bins);if(b<0||b>=bins)continue;
                        const auto* q=&(*px)[(std::size_t(y)*std::size_t(im.width)+std::size_t(x))*4];
                        sum[b]+=.2126*q[0]+.7152*q[1]+.0722*q[2];cnt[b]+=1;
                    }
                    auto ring=[&](double a,double b){double s2=0,c2=0;for(int k=int(a*2*bins);k<int(b*2*bins)&&k<bins;++k){s2+=sum[k];c2+=cnt[k];}return c2>0?s2/c2:0;};
                    const double iris=ring(.06,.11),sclera=ring(.24,.30);
                    if(sclera>iris+8)for(int k=int(.11*2*bins);k<int(.24*2*bins);++k)
                        if(cnt[k]>0&&sum[k]/cnt[k]>(iris+sclera)*.5){radius=float((k+.5)/bins*.5);break;}
                }
            }
            // The graph and the refraction mask work in the transformed UV, the map's own space.
            r.lookValues.emplace_back("eyes.irisUvScale",1.f);
            r.lookValues.emplace_back("eyes.irisSize",std::clamp(radius,.08f,.19f));
            r.lookValues.emplace_back("eyes.pupilSize",std::clamp(radius*.3f,.008f,.075f));
            r.lookValues.emplace_back(std::regex_search(l,std::regex(R"((^|_)eyer_)"))?"eyes.rightU":"eyes.leftU",.5f);
            r.lookValues.emplace_back("eyes.centerV",.5f);
        }
        else if(has(l,"eyelashes"))role="lashes";
        else if(has(l,"eyeshell")||has(l,"eyeedge")||has(l,"saliva")||has(l,"cartilage")){r.hiddenMaterials.push_back(mat.name);continue;}
        else if(has(l,"teeth"))role="teeth";
        else if(has(l,"tongue")||has(l,"gums")||has(l,"gingiva"))role="oral";
        else if((has(l,"hair")||strandRole(l)!="hair"||has(l,"fuzz"))&&!has(l,"coverage")) {
            role=strandRole(mat.name);
            // Baked card colour without any coverage (MetaHuman Creator 5 exports: opaque RGB atlas):
            // VIVID cuts procedural strands into the cards instead of drawing solid sheets.
            if(mat.baseTex>=0&&std::size_t(mat.baseTex)<m.images.size()) {
                const auto& im=m.images[std::size_t(mat.baseTex)];
                const std::vector<std::uint8_t>* px=!im.rgba.empty()?&im.rgba:im.sharedRgba.get();
                if(px&&!px->empty()) {
                    std::size_t transparent=0,n=0;
                    for(std::size_t i=3;i<px->size();i+=4*61){++n;if((*px)[i]<200)++transparent;}
                    if(n>0&&transparent*100<n&&std::none_of(r.lookValues.begin(),r.lookValues.end(),[](const auto& v){return v.first=="hair.strandCoverage";}))
                        r.lookValues.emplace_back("hair.strandCoverage",1.f);
                }
            }
        }
        else if(has(l,"coverage"))continue; // companion coverage cores stay source
        else if(has(l,"cinematic")||has(l,"shirt")||has(l,"pants")||has(l,"slacks")||has(l,"shoe")||has(l,"top_")||has(l,"btm_")||has(l,"shs_")||
                has(l,"jacket")||has(l,"hoodie")||has(l,"coat")||has(l,"trouser")||has(l,"short")||has(l,"skirt")||has(l,"dress")||
                has(l,"sock")||has(l,"boot")||has(l,"glove")||has(l,"outfit")||has(l,"techwear")||has(l,"tecwear")||l.rfind("mid_",0)==0)
            role="cloth";   // MetaHuman Creator outfits (MID_*) and the classic cinematic garments
        if(!role.empty())r.materialRoles.emplace_back(mat.name,role);
        if(has(l,"head_shader"))++r.score;
    }
    // ARKit coverage over the face meshes' morph names.
    std::set<std::string> morphs;
    for(const auto& mesh:m.meshes)if(face.contains(mesh.name))for(const auto& t:mesh.morphTargetNames)morphs.insert(t);
    for(std::size_t i=0;i<kChannelCount;++i){const std::string c(channelName(Channel(i)));(morphs.contains(c)?r.channelsFound:r.channelsMissing).push_back(c);}
    r.detected=r.score>=3;
    if(!r.detected)r.notes.push_back("Не похоже на экспорт MetaHuman: нет скелета UE5 (spine_05, neck_02, head) и/или FaceMesh / head_shader.");
    if(r.detected) {
        if(r.correctiveJoints>0)r.notes.push_back("Корректирующие кости ("+std::to_string(r.correctiveJoints)+"): суставы *_half и твисты предплечья ведёт VIVID; остальные (bulge, in/out, fwd/bck) стоят в bind pose — RigLogic не исполняется.");
        if(r.facialJoints>0)r.notes.push_back("Лицевые кости FACIAL_* ("+std::to_string(r.facialJoints)+"): челюсть и глаза ведутся по ARKit-каналам, если морфы их ещё не двигают; остальные — через морфы.");
        if(!r.channelsMissing.empty())r.notes.push_back("Нет ARKit-каналов: "+[&]{std::string s;for(const auto& c:r.channelsMissing)s+=(s.empty()?"":", ")+c;return s;}()+" — они не двигаются.");
        if(r.channelsFound.empty())r.notes.push_back("В FaceMesh нет ARKit-морфов: экспортируйте с ARKit blend shapes (или используйте tools/vivid-dna-import).");
        r.notes.push_back("Грум (strand) не импортируется: используются карточки из экспорта; .dna читается только офлайн-инструментом tools/vivid-dna-import; GLB с Draco распаковывается офлайн: tools/vivid-dna-import/decompress_draco.cjs.");
    }
    return r;
}

Json MetaHumanReport::toJson() const {
    auto j=Json::object();auto arr=[](const std::vector<std::string>& v){auto a=Json::array();for(const auto& s:v)a.push(Json::string(s));return a;};
    j.set("detected",Json::fromBool(detected));j.set("score",Json::number(int64_t(score)));j.set("headBone",Json::string(headBone));
    j.set("faceMeshes",arr(faceMeshes));j.set("hiddenMaterials",arr(hiddenMaterials));
    auto roles=Json::object();for(const auto& [k,v]:materialRoles)roles.set(k,Json::string(v));j.set("materialRoles",roles);
    j.set("channelsFound",Json::number(int64_t(channelsFound.size())));j.set("channelsMissing",arr(channelsMissing));
    j.set("facialJoints",Json::number(int64_t(facialJoints)));j.set("correctiveJoints",Json::number(int64_t(correctiveJoints)));
    j.set("skins",Json::number(int64_t(skins)));j.set("lodLevels",Json::number(int64_t(lodLevels)));j.set("notes",arr(notes));
    return j;
}
int applyMetaHumanMaterialSpec(render::Model& m,const Json& spec,HumanAppearance& look,bool baked) {
    if(!spec.isObject()||!spec["materials"].isArray())return 0;
    int matched=0;
    for(auto& mat:m.materials) {
        std::string original=mat.name;
        if(original.size()>15&&original.ends_with("__coverage_core"))original.resize(original.size()-15);
        const Json* entry=nullptr;
        for(const auto& e:spec["materials"].items())if(e["material_name"].isString()&&e.getStr("material_name")==original){entry=&e;break;}
        if(!entry)continue;
        ++matched;
        const std::string kind=(*entry)["kind"].isString()?entry->getStr("kind"):"";
        const auto& params=(*entry)["params"];
        std::string role;
        if(kind=="skin")role="skin";
        else if(kind=="hair")role=strandRole(mat.name);
        else if(kind=="cloth")role="cloth";
        else if((*entry)["face_slot"].isString()&&entry->getStr("face_slot")=="eyelashes")role="lashes";
        else if(params.isObject()&&params.has("eye_pole_uv"))role="eyes";
        if(!role.empty())look.materials[mat.name]=role;
        if(role=="eyes") {
            look.values["eyes.roughness"]=.12f;   // smooth wet cornea: sharp light glints
            // Baked package (bake_materials.cjs): the painted iris/sclera lives in mesh UV (texture
            // transform removed, aiverseEye optics on the material): draw it, do not repaint it.
            if(baked&&mat.shading==render::ShadingModel::Eye){look.values["eyes.bakedIris"]=1;look.values["eyes.irisUvScale"]=1;}
            // Eye optics follow the export's iris pole and colour (VIVID eye graph centre / tint).
            const auto& pole=params["eye_pole_uv"];
            if(pole.isArray()&&pole.size()>=2&&pole[0].isNumber()&&pole[1].isNumber()) {
                const bool right=mat.name.find("Right")!=std::string::npos||mat.name.find("right")!=std::string::npos;
                // The eye graph works in the material's transformed UV (KHR_texture_transform: the
                // iris texture spans 0..1 there); the spec's pole is in mesh UV.
                const float u=float(pole[0].toDouble())*mat.uvScale.x+mat.uvOffset.x;
                const float v=float(pole[1].toDouble())*mat.uvScale.y+mat.uvOffset.y;
                look.values[right?"eyes.rightU":"eyes.leftU"]=std::clamp(u,0.0f,1.0f);
                look.values["eyes.centerV"]=std::clamp(v,0.0f,1.0f);
            }
            const auto radius=[&](const char* key,float lo,float hi,const char* field) {
                const auto& r=params[key];
                if(r.isNumber()&&std::isfinite(r.toDouble()))look.values[field]=std::clamp(float(r.toDouble()),lo,hi);
            };
            radius("iris_radius_out",0.08f,0.19f,"eyes.irisSize");
            // The spec's radii are in source-mesh UV; the graph runs in the transformed UV.
            if(mat.uvScale.x>0.25f&&mat.uvScale.x<20.0f)look.values["eyes.irisUvScale"]=std::clamp(1.0f/mat.uvScale.x,0.05f,4.0f);
            radius("pupil_radius_out",0.008f,0.075f,"eyes.pupilSize");
            const auto& iris=params["iris_color"];
            if(iris.isArray()&&iris.size()>=3&&iris[0].isNumber()&&iris[1].isNumber()&&iris[2].isNumber()) {
                look.values["eyes.irisR"]=std::clamp(float(iris[0].toDouble()),0.0f,1.0f);
                look.values["eyes.irisG"]=std::clamp(float(iris[1].toDouble()),0.0f,1.0f);
                look.values["eyes.irisB"]=std::clamp(float(iris[2].toDouble()),0.0f,1.0f);
            }
        }
        if(kind=="cloth"&&params.isObject()&&!baked) {
            const auto& c=params["diffuse_color_1"];
            bool ok=c.isArray()&&c.size()==4;
            for(std::size_t i=0;ok&&i<4;++i)ok=c[i].isNumber()&&std::isfinite(c[i].toDouble());
            const auto& c2=params["diffuse_color_2"];
            bool two=c2.isArray()&&c2.size()>=3;
            for(std::size_t i=0;two&&i<3;++i)two=c2[i].isNumber()&&std::isfinite(c2[i].toDouble());
            const std::string channelName=params["mask_channel"].isString()?params.getStr("mask_channel"):"r";
            const int channel=channelName=="r"?0:channelName=="g"?1:channelName=="b"?2:channelName=="a"?3:-1;
            if(ok&&two&&channel>=0&&mat.baseTex>=0&&std::size_t(mat.baseTex)<m.images.size()) {
                // The colour slot holds the UE packed region mask: bake the authored colours into a new
                // sRGB image (the shared material path of tools/vivid-dna-import/bake_materials.cjs).
                const auto& mask=m.images[std::size_t(mat.baseTex)];
                const std::vector<std::uint8_t>* pixels=!mask.rgba.empty()?&mask.rgba:mask.sharedRgba.get();
                if(pixels&&mask.width>0&&mask.height>0&&pixels->size()>=std::size_t(mask.width)*std::size_t(mask.height)*4) {
                    render::Image out;
                    out.name=mask.name+"#vivid-cloth";out.width=mask.width;out.height=mask.height;
                    out.repeat=mask.repeat;out.rgba.resize(pixels->size());
                    const float a[3]={float(c[0].toDouble()),float(c[1].toDouble()),float(c[2].toDouble())};
                    const float b[3]={float(c2[0].toDouble()),float(c2[1].toDouble()),float(c2[2].toDouble())};
                    std::uint8_t table[3][256];
                    for(int k=0;k<3;++k)for(int v=0;v<256;++v) {
                        const float lin=std::clamp(a[k]+(b[k]-a[k])*float(v)/255.0f,0.0f,1.0f);
                        const float srgb=lin<=0.0031308f?lin*12.92f:1.055f*std::pow(lin,1.0f/2.4f)-0.055f;
                        table[k][v]=std::uint8_t(std::lround(std::clamp(srgb,0.0f,1.0f)*255.0f));
                    }
                    // mix(colour 1, colour 2, mask[mask_channel]) on the raw mask byte, exactly as the
                    // validated offline baker (tools/vivid-dna-import/bake_materials.cjs) does.
                    for(std::size_t i=0;i+3<pixels->size();i+=4) {
                        const std::uint8_t f=(*pixels)[i+std::size_t(channel)];
                        out.rgba[i]=table[0][f];out.rgba[i+1]=table[1][f];out.rgba[i+2]=table[2][f];out.rgba[i+3]=255;
                    }
                    m.images.push_back(std::move(out));
                    mat.baseTex=int(m.images.size())-1;mat.mrTex=-1;mat.baseColor={1,1,1,1};
                    mat.roughness=std::clamp(float(params["roughness"].toDouble(0.8)),0.02f,1.0f);
                    mat.metallic=std::clamp(float(params["metallic"].toDouble(0)),0.0f,1.0f);
                    continue;
                }
            }
            if(ok&&params["roughness"].isNumber()&&std::isfinite(params["roughness"].toDouble())) {
                // No mask pixels (materials-only model): authored colour 1 as a uniform fallback.
                mat.baseTex=-1;mat.mrTex=-1;
                mat.baseColor={float(c[0].toDouble()),float(c[1].toDouble()),float(c[2].toDouble()),1};
                mat.roughness=std::clamp(float(params["roughness"].toDouble()),0.02f,1.0f);
                mat.metallic=std::clamp(float(params["metallic"].toDouble(0)),0.0f,1.0f);
            }
        }
    }
    return matched;
}
namespace {
bool cardName(const std::string& name) {
    const auto l=lower(name);
    for(const char* k:{"cardsmesh","cardmesh","hair_","eyebrows","beard","mustache","goatee","eyelashes","peachfuzz","fuzz_"})
        if(has(l,k))return true;
    return false;
}
}
int bindMetaHumanGrooms(render::Model& m) {
    // Head joint of the face skin: the skin used by a FaceMesh node, else any "head" joint.
    int head=-1;
    for(const auto& n:m.nodes) {
        if(n.mesh<0||n.skin<0||std::size_t(n.skin)>=m.skins.size()||std::size_t(n.mesh)>=m.meshes.size())continue;
        if(!has(lower(m.meshes[std::size_t(n.mesh)].name),"facemesh"))continue;
        for(int j:m.skins[std::size_t(n.skin)].joints)
            if(j>=0&&std::size_t(j)<m.nodes.size()&&bone(m.nodes[std::size_t(j)].name)=="head"){head=j;break;}
        if(head>=0)break;
    }
    if(head<0)for(std::size_t i=0;i<m.nodes.size();++i)if(bone(m.nodes[i].name)=="head"){head=int(i);break;}
    if(head<0||m.bindWorld.size()!=m.nodes.size())return 0;
    const auto underHead=[&](int n){
        for(std::size_t guard=0;n>=0&&guard<m.nodes.size();++guard){if(bone(m.nodes[std::size_t(n)].name)=="head")return true;n=m.nodes[std::size_t(n)].parent;}
        return false;};
    const render::mat4 inverseHead=m.bindWorld[std::size_t(head)].inverse();
    int attached=0;
    for(std::size_t i=0;i<m.nodes.size();++i) {
        auto& n=m.nodes[i];
        if(n.mesh<0||n.skin>=0||int(i)==head||underHead(int(i)))continue;
        const bool card=cardName(n.name)||(std::size_t(n.mesh)<m.meshes.size()&&cardName(m.meshes[std::size_t(n.mesh)].name));
        if(!card)continue;
        const render::mat4 local=inverseHead*m.bindWorld[i];
        render::float3 sc{render::length(render::float3{local.at(0,0),local.at(1,0),local.at(2,0)}),
                          render::length(render::float3{local.at(0,1),local.at(1,1),local.at(2,1)}),
                          render::length(render::float3{local.at(0,2),local.at(1,2),local.at(2,2)})};
        if(!(sc.x>1e-6f&&sc.y>1e-6f&&sc.z>1e-6f))continue;
        render::mat4 rot=local;
        for(int r=0;r<3;++r){rot.at(r,0)/=sc.x;rot.at(r,1)/=sc.y;rot.at(r,2)/=sc.z;}
        rot.at(0,3)=rot.at(1,3)=rot.at(2,3)=0;
        n.parent=head;n.t={local.at(0,3),local.at(1,3),local.at(2,3)};n.r=render::rotationOf(rot);n.s=sc;
        ++attached;
    }
    if(attached)m.finalize();
    return attached;
}
int cullMetaHumanBodyUnderClothing(render::Model& m,float radius,float visibleFraction) {
    if(!(radius>0)||m.bindWorld.size()!=m.nodes.size())return 0;
    const auto skinMaterial=[&](int material,bool face){
        if(material<0||std::size_t(material)>=m.materials.size())return false;
        const auto l=lower(m.materials[std::size_t(material)].name);
        return face?(has(l,"head_shader")||has(l,"face_skin")):(has(l,"bodysynthesized")||has(l,"body_baked"));
    };
    struct Part{int node;bool face;};
    std::vector<Part> bodies;std::vector<int> garments;
    for(std::size_t i=0;i<m.nodes.size();++i) {
        const auto& n=m.nodes[i];
        if(n.mesh<0||n.skin<0||std::size_t(n.mesh)>=m.meshes.size()||std::size_t(n.skin)>=m.skins.size())continue;
        const auto& mesh=m.meshes[std::size_t(n.mesh)];
        if(mesh.primitives.empty()||cardName(n.name)||cardName(mesh.name))continue;
        // The face mesh reaches down the neck under collars and hoods: its skin is body too.
        if(has(lower(mesh.name),"facemesh")){bodies.push_back({int(i),true});continue;}
        bool body=true;
        for(const auto& p:mesh.primitives)body=body&&skinMaterial(p.material,false);
        if(body)bodies.push_back({int(i),false});else garments.push_back(int(i));
    }
    if(bodies.empty()||garments.empty())return 0;
    // Bind-pose positions as the skinning produces them (model space): the node transform of a
    // skinned mesh is not part of it.
    std::vector<render::mat4> palette;
    const auto skinned=[&](int node,const render::Primitive& p,std::uint32_t k,render::float3* normal) {
        const auto& v=m.vertices[std::size_t(p.firstVertex+k)];
        render::float3 pos{0,0,0},nrm{0,0,0};float total=0;
        for(int e=0;e<4;++e) {
            if(!v.weights[e]||v.joints[e]>=palette.size())continue;
            const float w=float(v.weights[e]);total+=w;
            pos=pos+palette[v.joints[e]].transformPoint(v.pos)*w;
            nrm=nrm+palette[v.joints[e]].transformDir(v.nrm)*w;
        }
        if(total<=0){pos=m.bindWorld[std::size_t(node)].transformPoint(v.pos);nrm=m.bindWorld[std::size_t(node)].transformDir(v.nrm);total=1;}
        if(normal)*normal=nrm*(1.0f/total);
        return pos*(1.0f/total);
    };
    struct Point{render::float3 p,n;};
    std::vector<Point> points;
    // SPATIUM point bucket grid, cell = query radius (3x3x3 neighbourhood).
    spatial::CenterCellClusters<3,float> grid(radius);
    for(int g:garments) {
        const auto& node=m.nodes[std::size_t(g)];
        for(const auto& p:m.meshes[std::size_t(node.mesh)].primitives) {
            render::paletteMatrices(m,m.skins[std::size_t(node.skin)],p,m.bindWorld,palette);
            for(std::uint32_t k=0;k<p.vertexCount;++k) {
                render::float3 n;const auto pos=skinned(g,p,k,&n);
                const float ln=render::length(n);
                if(!(ln>1e-6f))continue;
                if(!grid.insert({pos.x,pos.y,pos.z},{pos.x,pos.y,pos.z},points.size()))continue;
                points.push_back({pos,n*(1.0f/ln)});
            }
        }
    }
    // Garment triangles (skinned bind pose) for the visibility test.
    // SPATIUM float triangle BVH (any-hit).
    std::vector<spatial::TriangleBvhTri> garmentTris,skinTris;
    for(int g:garments) {
        const auto& node=m.nodes[std::size_t(g)];
        for(const auto& p:m.meshes[std::size_t(node.mesh)].primitives) {
            render::paletteMatrices(m,m.skins[std::size_t(node.skin)],p,m.bindWorld,palette);
            std::vector<render::float3> local(p.vertexCount);
            for(std::uint32_t k=0;k<p.vertexCount;++k)local[k]=skinned(g,p,k,nullptr);
            for(std::uint32_t t=0;t+2<p.indexCount;t+=3) {
                const std::uint32_t a=m.indices[p.firstIndex+t]-p.firstVertex,b=m.indices[p.firstIndex+t+1]-p.firstVertex,c=m.indices[p.firstIndex+t+2]-p.firstVertex;
                if(a>=p.vertexCount||b>=p.vertexCount||c>=p.vertexCount)continue;
                garmentTris.push_back({local[a],local[b]-local[a],local[c]-local[a],std::uint32_t(garmentTris.size())});
            }
        }
    }
    spatial::TriangleBvh bvh;
    bvh.build(std::move(garmentTris));
    // The skin itself occludes too (a hood opening is not a view onto the shoulders: the head and neck
    // are in the way). Hits nearer than 1 cm are ignored (the skin's own curvature).
    for(const auto& part:bodies) {
        const auto& node=m.nodes[std::size_t(part.node)];
        for(const auto& p:m.meshes[std::size_t(node.mesh)].primitives) {
            if(!skinMaterial(p.material,part.face))continue;
            render::paletteMatrices(m,m.skins[std::size_t(node.skin)],p,m.bindWorld,palette);
            std::vector<render::float3> local(p.vertexCount);
            for(std::uint32_t k=0;k<p.vertexCount;++k)local[k]=skinned(part.node,p,k,nullptr);
            for(std::uint32_t t=0;t+2<p.indexCount;t+=3) {
                const std::uint32_t a=m.indices[p.firstIndex+t]-p.firstVertex,b=m.indices[p.firstIndex+t+1]-p.firstVertex,c=m.indices[p.firstIndex+t+2]-p.firstVertex;
                if(a>=p.vertexCount||b>=p.vertexCount||c>=p.vertexCount)continue;
                skinTris.push_back({local[a],local[b]-local[a],local[c]-local[a],std::uint32_t(skinTris.size())});
            }
        }
    }
    spatial::TriangleBvh skinBvh;
    skinBvh.build(std::move(skinTris));
    // Enclosed: of a dense ray set over the skin's outward hemisphere, cosine-weighted (projected area,
    // as a viewer sees it), less than `visibleFraction` escapes the garments within 40 cm. An open
    // collar, a hood opening, sleeve or hem openings let much of it escape: that skin stays (it can be
    // seen). Skin under a garment leaks only grazing rays along the 1-2 cm gap towards a distant
    // opening (no viewer sees it there), or rays that the body's own skin blocks (shoulders under a
    // hood): it is hidden, so it cannot poke through in motion.
    std::vector<render::float3> dirs;
    {
        const int rings=10,perRing=20;
        for(int r=0;r<rings;++r)for(int k=0;k<perRing;++k) {
            const float z=-1.f+(2.f*r+1.f)/float(rings),ph=6.2831853f*(float(k)+.5f*float(r&1))/float(perRing),rr=std::sqrt(std::max(0.f,1.f-z*z));
            dirs.push_back({rr*std::cos(ph),z,rr*std::sin(ph)});
        }
    }
    const auto enclosed=[&](render::float3 p,render::float3 n) {
        const float ln=render::length(n);if(!(ln>1e-6f))return false;n=n*(1.f/ln);
        const auto o=p+n*0.001f;
        float total=0;for(const auto& d:dirs){const float c=render::dot(d,n);if(c>0)total+=c;}
        const float allowed=visibleFraction*total;float escaped=0;
        for(const auto& d:dirs) {
            const float c=render::dot(d,n);
            if(c<=0)continue;   // into the body
            if(!bvh.occluded(o,d,0.40f,1e-4f)&&!skinBvh.occluded(o,d,0.40f,0.01f)){escaped+=c;if(escaped>allowed)return false;}
        }
        return true;
    };
    const auto covered=[&](render::float3 p) {
        return grid.visitNeighborhood({p.x,p.y,p.z},[&](std::size_t i) {
            const auto d=p-points[i].p;
            if(render::dot(d,d)>radius*radius)return false;
            const float along=render::dot(d,points[i].n);
            if(along<0.002f)return true;                       // behind the garment surface
            // Already poking out at bind (up to 1.5 cm in front) but right under this garment
            // vertex (not beside a hem): it pokes through in motion too.
            const auto side=d-points[i].n*along;
            return along<0.015f&&render::dot(side,side)<0.012f*0.012f;
        });
    };
    int hidden=0;
    for(const auto& part:bodies) {
        const auto& node=m.nodes[std::size_t(part.node)];
        for(auto& p:m.meshes[std::size_t(node.mesh)].primitives) {
            if(!skinMaterial(p.material,part.face))continue;
            render::paletteMatrices(m,m.skins[std::size_t(node.skin)],p,m.bindWorld,palette);
            std::vector<std::uint32_t> keep;keep.reserve(p.indexCount);
            std::map<std::uint32_t,bool> memo,coverMemo;
            std::map<std::uint32_t,render::float3> posOf;
            const auto isCovered=[&](std::uint32_t index){
                const auto it=coverMemo.find(index);if(it!=coverMemo.end())return it->second;
                const auto pos=skinned(part.node,p,index-p.firstVertex,nullptr);posOf[index]=pos;
                const bool c=covered(pos);coverMemo[index]=c;return c;};
            const auto test=[&](std::uint32_t index){
                const auto it=memo.find(index);if(it!=memo.end())return it->second;
                if(!isCovered(index)){memo[index]=false;return false;}
                render::float3 nrm;const auto pos=skinned(part.node,p,index-p.firstVertex,&nrm);
                // Margin: the skin 2.5 cm up and down *along the surface* must be enclosed too, so the
                // cull stops short of collar, neckline, sleeve and hem openings (garments shift there in
                // motion), and the face mesh is never cut above a garment's top edge. (Along the surface:
                // straight up from a shoulder would leave the garment and count as an opening.)
                bool c=enclosed(pos,nrm);
                if(c) {
                    const float ln=render::length(nrm);const auto n=ln>1e-6f?nrm*(1.f/ln):render::float3{0,1,0};
                    auto tangent=render::float3{0,1,0}-n*n.y;const float tl=render::length(tangent);
                    if(tl>0.2f){tangent=tangent*(0.025f/tl);c=enclosed(pos+tangent,nrm)&&enclosed(pos-tangent,nrm);}
                }
                memo[index]=c;return c;};
            const std::uint32_t triCount=p.indexCount/3;
            std::vector<char> state(triCount,0);   // 0 kept, 1 hidden, 2 kept-but-covered (island candidate)
            for(std::uint32_t t=0;t<triCount;++t) {
                const std::uint32_t* q=&m.indices[p.firstIndex+t*3];
                if(test(q[0])&&test(q[1])&&test(q[2]))state[t]=1;
                else if(isCovered(q[0])&&isCovered(q[1])&&isCovered(q[2]))state[t]=2;
            }
            // Islands: small patches of covered skin left by the ray test (noise in the visible fraction)
            // that no path of kept triangles connects to uncovered skin: hidden as well. Connectivity over welded positions (split seams share a position).
            {
                std::map<std::tuple<std::int64_t,std::int64_t,std::int64_t>,std::vector<std::uint32_t>> at;
                const auto keyOf=[&](std::uint32_t index){const auto q=m.vertices[index].pos;
                    return std::tuple<std::int64_t,std::int64_t,std::int64_t>{std::llround(q.x*1e5),std::llround(q.y*1e5),std::llround(q.z*1e5)};};
                for(std::uint32_t t=0;t<triCount;++t)if(state[t]!=1)for(int e=0;e<3;++e)at[keyOf(m.indices[p.firstIndex+t*3+std::uint32_t(e)])].push_back(t);
                std::vector<char> reached(triCount,0);std::vector<std::uint32_t> queue;
                for(std::uint32_t t=0;t<triCount;++t)if(state[t]==0){reached[t]=1;queue.push_back(t);}
                while(!queue.empty()){
                    const auto t=queue.back();queue.pop_back();
                    for(int e=0;e<3;++e)for(auto n:at[keyOf(m.indices[p.firstIndex+t*3+std::uint32_t(e)])])
                        if(!reached[n]&&state[n]==2){reached[n]=1;queue.push_back(n);}
                }
                // Only small islands (speckle): a larger unreached covered region can still be a view
                // through a cuff or neckline whose skin connects elsewhere (separate primitives).
                for(std::uint32_t t0=0;t0<triCount;++t0) {
                    if(state[t0]!=2||reached[t0])continue;
                    std::vector<std::uint32_t> island{t0};reached[t0]=1;
                    for(std::size_t i=0;i<island.size();++i)
                        for(int e=0;e<3;++e)for(auto n:at[keyOf(m.indices[p.firstIndex+island[i]*3+std::uint32_t(e)])])
                            if(!reached[n]&&state[n]==2){reached[n]=1;island.push_back(n);}
                    if(island.size()<=48)for(auto t:island)state[t]=1;
                }
            }
            for(std::uint32_t t=0;t<triCount;++t) {
                const std::uint32_t* q=&m.indices[p.firstIndex+t*3];
                if(state[t]==1){++hidden;continue;}
                keep.insert(keep.end(),{q[0],q[1],q[2]});
            }
            if(keep.size()==p.indexCount)continue;
            if(keep.empty()){const auto i0=m.indices[p.firstIndex];keep={i0,i0,i0};}   // never an empty draw
            // Compact in place: the primitive keeps its index range start, with fewer triangles.
            std::copy(keep.begin(),keep.end(),m.indices.begin()+std::ptrdiff_t(p.firstIndex));
            for(std::size_t i=keep.size();i<p.indexCount;++i)m.indices[p.firstIndex+i]=keep.back();
            p.indexCount=std::uint32_t(keep.size());
        }
    }
    if(hidden)m.finalize();
    return hidden;
}
int repairMetaHumanSkinWeights(render::Model& m,int iterations) {
    // Per mesh (all primitives of one skinned mesh together: the 80-joint palette split cuts a garment
    // into several primitives, and a repair that stopped at their borders would open the seams it
    // must close). Weights live in skin-joint space, sparse; positions are welded across primitives.
    using Sparse=std::vector<std::pair<std::uint16_t,float>>;
    int repaired=0;
    std::set<int> doneMesh;
    for(const auto& node:m.nodes) {
        if(node.mesh<0||node.skin<0||std::size_t(node.mesh)>=m.meshes.size()||!doneMesh.insert(node.mesh).second)continue;
        auto& prims=m.meshes[std::size_t(node.mesh)].primitives;
        struct Ref{std::size_t prim;std::uint32_t vertex;};
        std::vector<Ref> refs;std::vector<std::size_t> primBase(prims.size(),0);
        std::set<std::pair<std::uint32_t,std::uint32_t>> seen;std::vector<bool> use(prims.size(),false);
        for(std::size_t pi=0;pi<prims.size();++pi){
            const auto& p=prims[pi];
            if(p.jointPalette.empty()||!seen.insert({p.firstVertex,p.firstIndex}).second)continue;
            use[pi]=true;primBase[pi]=refs.size();
            for(std::uint32_t k=0;k<p.vertexCount;++k)refs.push_back({pi,k});
        }
        const std::size_t V=refs.size();
        if(V<16)continue;
        std::vector<Sparse> w(V);
        for(std::size_t g=0;g<V;++g){
            const auto& p=prims[refs[g].prim];const auto& v=m.vertices[p.firstVertex+refs[g].vertex];float t=0;
            for(int e=0;e<4;++e)if(v.weights[e]&&v.joints[e]<p.jointPalette.size()){
                const std::uint16_t j=p.jointPalette[v.joints[e]];bool merged=false;
                for(auto& x:w[g])if(x.first==j){x.second+=v.weights[e];merged=true;}
                if(!merged)w[g].push_back({j,float(v.weights[e])});t+=v.weights[e];}
            if(t>0)for(auto& x:w[g])x.second/=t;
        }
        // Weld by bind position (split normals/UVs and palette borders share a position).
        std::map<std::tuple<std::int64_t,std::int64_t,std::int64_t>,std::uint32_t> weld;std::vector<std::uint32_t> id(V);
        for(std::size_t g=0;g<V;++g){const auto q=m.vertices[prims[refs[g].prim].firstVertex+refs[g].vertex].pos;
            id[g]=weld.emplace(std::tuple<std::int64_t,std::int64_t,std::int64_t>{std::llround(q.x*1e5),std::llround(q.y*1e5),std::llround(q.z*1e5)},std::uint32_t(g)).first->second;}
        // Joints every primitive sharing a welded position can address (written weights must fit each palette).
        std::vector<std::vector<std::uint16_t>> allowed(V);
        std::vector<bool> init(V,false);
        for(std::size_t g=0;g<V;++g){
            const auto& pal=prims[refs[g].prim].jointPalette;std::vector<std::uint16_t> js(pal.begin(),pal.end());std::sort(js.begin(),js.end());
            auto& a=allowed[id[g]];
            if(!init[id[g]]){a=js;init[id[g]]=true;}
            else{std::vector<std::uint16_t> r;std::set_intersection(a.begin(),a.end(),js.begin(),js.end(),std::back_inserter(r));a.swap(r);}
        }
        const auto distance=[](const Sparse& x,const Sparse& y){float d=0;
            for(const auto& a:x){float o=0;for(const auto& b:y)if(b.first==a.first)o=b.second;d+=std::fabs(a.second-o);}
            for(const auto& b:y){bool f=false;for(const auto& a:x)if(a.first==b.first)f=true;if(!f)d+=b.second;}
            return d*.5f;};
        std::vector<std::vector<std::uint32_t>> ring(V);
        std::size_t edges=0,jumps=0;
        for(std::size_t pi=0;pi<prims.size();++pi){
            if(!use[pi])continue;const auto& p=prims[pi];
            for(std::uint32_t t=0;t+2<p.indexCount;t+=3){
                std::uint32_t a[3];bool ok=true;
                for(int e=0;e<3;++e){const std::uint32_t i=m.indices[p.firstIndex+t+std::uint32_t(e)];if(i<p.firstVertex||i>=p.firstVertex+p.vertexCount){ok=false;break;}a[e]=id[primBase[pi]+(i-p.firstVertex)];}
                if(!ok)continue;
                for(int e=0;e<3;++e){const auto x=a[e],y=a[(e+1)%3];if(x==y)continue;ring[x].push_back(y);ring[y].push_back(x);++edges;if(distance(w[x],w[y])>.5f)++jumps;}
            }
        }
        if(edges==0||jumps*100<edges*8)continue;   // clean weights: untouched
        for(auto& r:ring){std::sort(r.begin(),r.end());r.erase(std::unique(r.begin(),r.end()),r.end());}
        const auto accumulate=[](Sparse& acc,const Sparse& x,float f){
            for(const auto& a:x){bool merged=false;for(auto& b:acc)if(b.first==a.first){b.second+=a.second*f;merged=true;break;}if(!merged)acc.push_back({a.first,a.second*f});}};
        for(int it=0;it<iterations;++it){
            std::vector<Sparse> next(V);
            for(std::size_t g=0;g<V;++g){
                if(id[g]!=g)continue;
                if(ring[g].empty()){next[g]=w[g];continue;}
                const float self=.4f,o=(1.f-self)/float(ring[g].size());
                accumulate(next[g],w[g],self);for(auto r:ring[g])accumulate(next[g],w[r],o);
                // keep the 8 strongest between iterations (bounded work)
                std::sort(next[g].begin(),next[g].end(),[](const auto& a,const auto& b){return a.second>b.second;});
                if(next[g].size()>8)next[g].resize(8);
            }
            w.swap(next);
        }
        for(std::size_t g=0;g<V;++g){
            const std::uint32_t src=id[g];const auto& al=allowed[src];
            auto& p=prims[refs[g].prim];auto& v=m.vertices[p.firstVertex+refs[g].vertex];
            Sparse top;
            for(const auto& x:w[src])if(x.second>1e-4f&&std::binary_search(al.begin(),al.end(),x.first))top.push_back(x);
            std::sort(top.begin(),top.end(),[](const auto& a,const auto& b){return a.second>b.second||(a.second==b.second&&a.first<b.first);});
            if(top.size()>4)top.resize(4);
            float t=0;for(auto& x:top)t+=x.second;
            if(top.empty()||!(t>0))continue;   // nothing addressable: keep the exported weights
            int sum=0;
            for(int e=0;e<4;++e){
                if(std::size_t(e)<top.size()){
                    const auto slot=std::find(p.jointPalette.begin(),p.jointPalette.end(),top[std::size_t(e)].first)-p.jointPalette.begin();
                    v.joints[e]=std::uint8_t(slot);v.weights[e]=std::uint8_t(std::lround(top[std::size_t(e)].second/t*255.f));
                } else {v.joints[e]=0;v.weights[e]=0;}
                sum+=v.weights[e];
            }
            v.weights[0]=std::uint8_t(std::clamp(int(v.weights[0])+255-sum,0,255));
        }
        for(std::size_t pi=0;pi<prims.size();++pi)if(use[pi])++repaired;
    }
    return repaired;
}
int maskMetaHumanCards(render::Model& m,float cutoff) {
    int changed=0;
    for(auto& mat:m.materials)
        if(mat.alpha==render::AlphaMode::Blend&&cardName(mat.name)) {
            mat.alpha=render::AlphaMode::Mask;mat.alphaCutoff=cutoff;mat.transparent=false;++changed;
        }
    return changed;
}
int hideMetaHumanMaterials(render::Model& m,const MetaHumanReport& r) {
    int hidden=0;
    for(auto& mat:m.materials)
        if(std::find(r.hiddenMaterials.begin(),r.hiddenMaterials.end(),mat.name)!=r.hiddenMaterials.end()) {
            mat.alpha=render::AlphaMode::Blend;mat.transparent=true;mat.baseColor.w=0;
            mat.castShadow=false;mat.emissive={0,0,0};++hidden;
        }
    return hidden;
}

Json MetaHumanReport::look() const {
    HumanAppearance a;for(const auto& [k,v]:materialRoles)a.materials[k]=v;
    Json j=a.toJson();
    for(const auto& [k,v]:lookValues)j.member("values").set(k,Json::number(double(v),6));
    return j;
}
int orientMetaHumanCardTangents(render::Model& m) {
    // Card primitives: meshes of card nodes (by node or mesh name).
    std::set<std::pair<std::uint32_t,std::uint32_t>> done;
    int cards=0;
    render::float3 headCentre{};
    {   // Head centre: the bound centre of the face meshes (bind pose), else the model's top.
        render::float3 lo{1e30f,1e30f,1e30f},hi{-1e30f,-1e30f,-1e30f};bool any=false;
        for(std::size_t i=0;i<m.nodes.size();++i){const auto& n=m.nodes[i];if(n.mesh<0||std::size_t(n.mesh)>=m.meshes.size())continue;
            const auto& mesh=m.meshes[std::size_t(n.mesh)];if(!has(lower(mesh.name),"facemesh"))continue;
            for(const auto& p:mesh.primitives)for(std::uint32_t v=p.firstVertex;v<p.firstVertex+p.vertexCount&&v<m.vertices.size();++v){
                const auto q=m.vertices[v].pos;lo={std::min(lo.x,q.x),std::min(lo.y,q.y),std::min(lo.z,q.z)};hi={std::max(hi.x,q.x),std::max(hi.y,q.y),std::max(hi.z,q.z)};any=true;}}
        if(any)headCentre=(lo+hi)*.5f;else headCentre={0,m.boundsMax.y*.93f,0};
    }
    for(std::size_t i=0;i<m.nodes.size();++i) {
        const auto& n=m.nodes[i];
        if(n.mesh<0||std::size_t(n.mesh)>=m.meshes.size())continue;
        const auto& mesh=m.meshes[std::size_t(n.mesh)];
        if(!cardName(n.name)&&!cardName(mesh.name))continue;
        // Card vertices are in the node's mesh space; the head centre is in model (bind world) space.
        const render::mat4 toMesh=i<m.bindWorld.size()?m.bindWorld[i].inverse():render::mat4{};
        const render::float3 centre=toMesh.transformPoint(headCentre);
        for(const auto& p:mesh.primitives) {
            if(!done.insert({p.firstIndex,p.indexCount}).second)continue;
            if(p.firstIndex+p.indexCount>m.indices.size()||p.vertexCount==0)continue;
            // Connected components over shared vertices (union-find on local vertex ids).
            std::vector<std::uint32_t> parent(p.vertexCount);
            for(std::uint32_t k=0;k<p.vertexCount;++k)parent[k]=k;
            auto find=[&](std::uint32_t x){while(parent[x]!=x){parent[x]=parent[parent[x]];x=parent[x];}return x;};
            for(std::uint32_t t=0;t+2<p.indexCount;t+=3) {
                std::uint32_t a=m.indices[p.firstIndex+t]-p.firstVertex,b=m.indices[p.firstIndex+t+1]-p.firstVertex,c=m.indices[p.firstIndex+t+2]-p.firstVertex;
                if(a>=p.vertexCount||b>=p.vertexCount||c>=p.vertexCount)continue;
                parent[find(a)]=find(b);parent[find(b)]=find(c);
            }
            std::map<std::uint32_t,std::vector<std::uint32_t>> groups;
            for(std::uint32_t k=0;k<p.vertexCount;++k)groups[find(k)].push_back(k);
            for(const auto& [root,members]:groups) {
                if(members.size()<3)continue;
                render::float3 mean{};
                for(auto k:members)mean=mean+m.vertices[p.firstVertex+k].pos;
                mean=mean*(1.f/float(members.size()));
                // Principal axis by power iteration on the 3x3 covariance.
                double cov[3][3]={};
                for(auto k:members){const auto d=m.vertices[p.firstVertex+k].pos-mean;const double v[3]={d.x,d.y,d.z};
                    for(int r=0;r<3;++r)for(int c=0;c<3;++c)cov[r][c]+=v[r]*v[c];}
                double axis[3]={1,1,1};
                for(int it=0;it<24;++it){double nx[3]={};for(int r=0;r<3;++r)for(int c=0;c<3;++c)nx[r]+=cov[r][c]*axis[c];
                    const double l=std::sqrt(nx[0]*nx[0]+nx[1]*nx[1]+nx[2]*nx[2]);if(l<1e-30)break;for(int r=0;r<3;++r)axis[r]=nx[r]/l;}
                render::float3 dir{float(axis[0]),float(axis[1]),float(axis[2])};
                if(render::length(dir)<.5f)continue;
                // Root -> tip: away from the head centre (roots sit on the scalp).
                if(render::dot(dir,mean-centre)<0)dir=dir*-1.f;
                for(auto k:members) {
                    auto& v=m.vertices[p.firstVertex+k];
                    render::float3 t=dir-v.nrm*render::dot(v.nrm,dir);
                    if(render::length(t)<1e-4f)t=dir;
                    t=render::normalize(t);
                    v.tangent={t.x,t.y,t.z,1};
                }
                ++cards;
            }
        }
    }
    return cards;
}
Json MetaHumanReport::face() const {
    auto j=Json::object();j.set("version",Json::number(int64_t(1)));
    auto meshes=Json::array();for(const auto& s:faceMeshes)meshes.push(Json::string(s));
    j.set("meshes",meshes);j.set("values",Json::object());j.set("landmarks",Json::array());return j;
}

namespace {
render::quat conj(render::quat q){return {-q.x,-q.y,-q.z,q.w};}
// Twist of q about unit axis a (swing-twist decomposition).
render::quat twistOf(render::quat q,render::float3 a){const float d=q.x*a.x+q.y*a.y+q.z*a.z;return render::qnormalize(render::quat{a.x*d,a.y*d,a.z*d,q.w});}
render::quat power(render::quat q,float t){return render::slerp(render::quat{},q,t);}
}

MetaHumanRig buildMetaHumanRig(const render::Model& m) {
    MetaHumanRig r;
    std::map<std::string,int> byName;
    for(size_t i=0;i<m.nodes.size();++i)byName.emplace(bone(m.nodes[i].name),int(i));
    if(!byName.contains("spine_05")||!byName.contains("head"))return r; // not a MetaHuman skeleton
    static const std::regex half(R"(^(.+)_half_([lr])$)"),twist(R"(^lowerarm_twist_0(\d)_([lr])$)");
    // "<base>_correctiveRoot_<side>" (upperarm, lowerarm, thigh, calf): RigLogic turns these by part of the
    // base joint's swing; left rigid under the base, garments weighted to their children (shoulder
    // fronts, hips) tear when a limb swings far from the bind pose. Presentation stand-in: half.
    static const std::regex corrective(R"(^(upperarm|lowerarm|thigh|calf)_correctiveRoot_([lr])$)");
    // Every duplicated skeleton (body, face, clothing skins) gets its own
    // drivers: the base joint is looked up next to the corrective joint.
    auto near=[&](int node,const std::string& want)->int{
        const int p=m.nodes[size_t(node)].parent;if(p<0)return -1;
        if(bone(m.nodes[size_t(p)].name)==want)return p;
        for(int c:m.nodes[size_t(p)].children)if(c!=node&&bone(m.nodes[size_t(c)].name)==want)return c;
        return -1;};
    for(size_t i=0;i<m.nodes.size();++i) {
        const auto name=bone(m.nodes[i].name);std::smatch mm;MetaHumanRig::Driver d;d.node=int(i);
        if(std::regex_match(name,mm,half)) {
            d.base=near(d.node,mm[1].str()+"_"+mm[2].str());if(d.base<0)continue;
            d.factor=m.nodes[i].parent==d.base?-.5f:.5f;
        } else if(std::regex_match(name,mm,corrective)) {
            d.base=near(d.node,mm[1].str()+"_"+mm[2].str());if(d.base<0)continue;
            d.factor=m.nodes[i].parent==d.base?-.5f:.5f;
        } else if(std::regex_match(name,mm,twist)) {
            d.base=near(d.node,"hand_"+mm[2].str());if(d.base<0)continue;
            d.twist=true;d.factor=std::clamp(float(std::stoi(mm[1].str()))/3.f,0.f,1.f);
        } else continue;
        d.bindNode=m.nodes[i].r;d.bindBase=m.nodes[size_t(d.base)].r;r.drivers.push_back(d);
    }
    // ARKit morph slots on face meshes, and whether they already move the
    // teeth / eyeballs (then the joints must not move them a second time).
    auto movesMaterial=[&](const char* morph,const char* materialPart){
        for(const auto& n:m.nodes){if(n.mesh<0)continue;const auto& mesh=m.meshes[size_t(n.mesh)];
            const auto it=std::find(mesh.morphTargetNames.begin(),mesh.morphTargetNames.end(),morph);if(it==mesh.morphTargetNames.end())continue;
            const size_t t=size_t(it-mesh.morphTargetNames.begin());
            for(const auto& p:mesh.primitives){if(p.material<0||size_t(p.material)>=m.materials.size())continue;
                if(lower(m.materials[size_t(p.material)].name).find(materialPart)==std::string::npos)continue;
                if(p.morphDeltas.size()<(t+1)*p.vertexCount*6u)return true; // deltas released: assume baked (do not double-drive)
                for(size_t v=0;v<p.vertexCount;++v){const float* d=&p.morphDeltas[(t*p.vertexCount+v)*6];if(std::fabs(d[0])+std::fabs(d[1])+std::fabs(d[2])>1e-4f)return true;}}}
        return false;};
    auto slots=[&](const char* morph){std::vector<std::pair<int,int>> out;
        for(size_t i=0;i<m.nodes.size();++i){const auto& n=m.nodes[i];if(n.mesh<0)continue;const auto& names=m.meshes[size_t(n.mesh)].morphTargetNames;
            const auto it=std::find(names.begin(),names.end(),morph);if(it!=names.end()&&it-names.begin()<render::kMaxMorphTargets)out.emplace_back(int(i),int(it-names.begin()));}
        return out;};
    if(auto j=byName.find("FACIAL_C_Jaw");j!=byName.end()&&!movesMaterial("jawOpen","teeth")){r.jaw=j->second;r.jawOpen=slots("jawOpen");}
    const bool eyesBaked=movesMaterial("eyeLookOutLeft","eyeleft")||movesMaterial("eyeLookUpLeft","eyeleft");
    if(!eyesBaked) {
        if(auto e=byName.find("FACIAL_L_Eye");e!=byName.end())r.eyeL=e->second;
        if(auto e=byName.find("FACIAL_R_Eye");e!=byName.end())r.eyeR=e->second;
        r.lookUpL=slots("eyeLookUpLeft");r.lookDownL=slots("eyeLookDownLeft");r.lookInL=slots("eyeLookInLeft");r.lookOutL=slots("eyeLookOutLeft");
        r.lookUpR=slots("eyeLookUpRight");r.lookDownR=slots("eyeLookDownRight");r.lookInR=slots("eyeLookInRight");r.lookOutR=slots("eyeLookOutRight");
    }
    return r;
}

void applyMetaHumanRig(const MetaHumanRig& r,const render::Model& m,render::Pose& pose) {
    if(r.empty()||pose.size()!=m.nodes.size())return;
    for(const auto& d:r.drivers) {
        const auto delta=conj(d.bindBase)*pose[size_t(d.base)].r;
        const auto part=d.twist?power(twistOf(delta,{1,0,0}),d.factor):power(d.factor<0?conj(delta):delta,std::fabs(d.factor));
        pose[size_t(d.node)].r=render::qnormalize(d.bindNode*part);
    }
    if(r.jaw<0&&r.eyeL<0&&r.eyeR<0)return;
    auto weight=[&](const std::vector<std::pair<int,int>>& s){float w=0;for(const auto& [n,k]:s)w=std::max(w,pose[size_t(n)].w[k]);return w;};
    std::vector<render::mat4> world;render::worldMatrices(m,pose,world);
    // Rotate a joint by a WORLD-space rotation around its own pivot.
    auto turn=[&](int node,render::quat worldTurn){
        const int parent=m.nodes[size_t(node)].parent;
        const auto parentRot=parent>=0?render::rotationOf(world[size_t(parent)]):render::quat{};
        const auto own=render::rotationOf(world[size_t(node)]);
        pose[size_t(node)].r=render::qnormalize(conj(parentRot)*worldTurn*own);};
    if(r.jaw>=0)turn(r.jaw,render::quat::axisAngle({1,0,0},.32f*weight(r.jawOpen)));
    auto eye=[&](int node,float yaw,float pitch){if(node<0)return;
        turn(node,render::quat::axisAngle({0,1,0},yaw)*render::quat::axisAngle({1,0,0},pitch));};
    eye(r.eyeL,.4f*(weight(r.lookOutL)-weight(r.lookInL)),-.35f*(weight(r.lookUpL)-weight(r.lookDownL)));
    eye(r.eyeR,.4f*(weight(r.lookInR)-weight(r.lookOutR)),-.35f*(weight(r.lookUpR)-weight(r.lookDownR)));
}

Json MetaHumanRig::toJson() const {
    auto j=Json::object();size_t halves=0,twists=0;for(const auto& d:drivers)(d.twist?twists:halves)++;
    j.set("halfJoints",Json::number(int64_t(halves)));j.set("twistJoints",Json::number(int64_t(twists)));
    j.set("jawJoint",Json::fromBool(jaw>=0));j.set("eyeJoints",Json::fromBool(eyeL>=0||eyeR>=0));
    return j;
}
}
