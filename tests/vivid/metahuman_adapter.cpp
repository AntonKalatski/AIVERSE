// MetaHuman adapter: synthetic fixture always; real exports when
// AIVERSE_METAHUMAN_SAMPLES lists glTF/GLB paths (';'-separated) — the
// verification run on the build volume uses the local Ada / Bruce exports (not vendored).
#include "engine/character/vivid/MetaHumanAdapter.h"
#include "engine/character/vivid/HumanWalkPreview.h"
#include "engine/data/Json.h"
#include "engine/character/vivid/Face.h"
#include "engine/character/vivid/HumanAppearance.h"
#include "engine/character/vivid/HumanFaceShape.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
using namespace aiverse;
static int failures=0;
static void check(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);++failures;}}
int main(){
    render::Model m;
    for(const char* n:{"root_1","pelvis_2","spine_01_3","spine_05_4","neck_01_5","neck_02_6","head_7","upperarm_correctiveRoot_l_8"}){render::Node node{};node.name=n;m.nodes.push_back(node);}
    for(int i=0;i<60;++i){render::Node n;n.name="FACIAL_L_Joint"+std::to_string(i)+"_"+std::to_string(100+i);m.nodes.push_back(n);}
    render::MeshDef face;face.name="Ada_FaceMesh_LOD0";
    for(std::size_t i=0;i<vivid::kChannelCount-1;++i)face.morphTargetNames.push_back(std::string(vivid::channelName(vivid::Channel(i))));
    render::MeshDef brows;brows.name="Eyebrows_M_Thin_CardsMesh_Group0_LOD0";render::MeshDef body;body.name="f_med_nrw_body_LOD3";
    m.meshes={face,brows,body};
    for(const char* n:{"ada_facemesh_head_shader_shader","ada_facemesh_eyeLeft_shader_shader","ada_facemesh_eyeshell_shader_shader","ada_facemesh_eyelashes_shader_shader",
        "f_med_nrw_body_MI_BodySynthesized","hair_s_coil_cardsmesh_group0_lod0_Cards_M","f_med_nrw_top_shirt_nrm_cinematic_lambert1","ada_facemesh_teeth_shader_shader"}){render::Material x;x.name=n;m.materials.push_back(x);}
    const auto r=vivid::adaptMetaHuman(m);
    check(r.detected&&r.headBone=="head","synthetic MetaHuman not detected");
    check(r.faceMeshes.size()==2,"face + brows expected in the face selection");
    check(r.channelsFound.size()==vivid::kChannelCount-1&&r.channelsMissing.size()==1,"ARKit coverage miscounted");
    check(r.lodLevels==4,"LOD levels from _LOD3");
    check(r.facialJoints==60&&r.correctiveJoints>=1,"skeleton facts");
    check(r.hiddenMaterials.size()==1,"eye shell must be hidden");
    const auto look=vivid::HumanAppearance::fromJson(r.look());
    check(look.materials.at("ada_facemesh_head_shader_shader")=="skin"&&look.materials.at("ada_facemesh_eyeLeft_shader_shader")=="eyes"&&
          look.materials.at("ada_facemesh_eyelashes_shader_shader")=="lashes"&&look.materials.at("hair_s_coil_cardsmesh_group0_lod0_Cards_M")=="hair"&&
          look.materials.at("f_med_nrw_top_shirt_nrm_cinematic_lambert1")=="cloth"&&look.materials.at("ada_facemesh_teeth_shader_shader")=="teeth","material roles");
    check(vivid::HumanFaceShape::fromJson(r.face()).meshes.size()==2,"face selection JSON");
    {   // Runtime drivers: a "_half" joint beside its base follows half the bend.
        render::Model s;
        for(const char* n:{"root","pelvis","spine_05","head","elbow_parent","lowerarm_l","lowerarm_half_l"}){render::Node x;x.name=n;s.nodes.push_back(x);}
        s.nodes[4].children={5,6};s.nodes[5].parent=4;s.nodes[6].parent=4;
        const auto rig=vivid::buildMetaHumanRig(s);
        check(rig.drivers.size()==1&&rig.drivers[0].base==5&&rig.drivers[0].factor>0,"half driver not built");
        render::Pose pose;render::bindPose(s,pose);
        pose[5].r=render::quat::axisAngle({0,0,1},1.0f);
        vivid::applyMetaHumanRig(rig,s,pose);
        const float angle=2.f*std::acos(std::clamp(std::fabs(pose[6].r.w),0.f,1.f));
        check(std::fabs(angle-.5f)<1e-3f,"half joint must take half the base rotation");
    }
    {   // Companion material spec: roles and the uniform-cloth fallback; hidden eye shell.
        render::Model c=m;c.materials[6].baseTex=3;
        vivid::HumanAppearance look;
        const auto spec=Json::parse(R"({"materials":[
            {"material_name":"f_med_nrw_top_shirt_nrm_cinematic_lambert1","kind":"cloth","params":{"diffuse_color_1":[0.2,0.3,0.4,1],"roughness":0.7}},
            {"material_name":"ada_facemesh_eyelashes_shader_shader","kind":"face","face_slot":"eyelashes","params":{}},
            {"material_name":"ada_facemesh_eyeLeft_shader_shader","kind":"face","params":{"eye_pole_uv":[0.5,0.5]}},
            {"material_name":"nope","kind":"skin"}]})");
        check(vivid::applyMetaHumanMaterialSpec(c,spec,look)==3,"spec materials not matched");
        check(look.materials.at("f_med_nrw_top_shirt_nrm_cinematic_lambert1")=="cloth"&&
              look.materials.at("ada_facemesh_eyelashes_shader_shader")=="lashes"&&
              look.materials.at("ada_facemesh_eyeLeft_shader_shader")=="eyes","spec roles");
        check(c.materials[6].baseTex==-1&&std::fabs(c.materials[6].baseColor.y-0.3f)<1e-6f&&std::fabs(c.materials[6].roughness-0.7f)<1e-6f,
              "cloth region mask not replaced by the authored colour");
        check(vivid::hideMetaHumanMaterials(c,r)==1&&c.materials[2].baseColor.w==0&&!c.materials[2].castShadow,"eye shell not hidden");
        check(vivid::applyMetaHumanMaterialSpec(c,Json::parse("[]"),look)==0,"malformed spec accepted");
        // Baked package (package_metahuman.cjs, Studio's baker): the cloth colour image and the painted
        // iris are already in the model; only roles and the painted-iris optics are taken.
        render::Model b=m;b.materials[6].baseTex=3;b.materials[6].roughness=.5f;
        const int eye=b.findMaterial("ada_facemesh_eyeLeft_shader_shader");
        check(eye>=0,"eye material");
        b.materials[std::size_t(eye)].shading=render::ShadingModel::Eye;   // aiverseEye extras from the baker
        vivid::HumanAppearance baked;
        check(vivid::applyMetaHumanMaterialSpec(b,spec,baked,true)==3,"baked spec materials not matched");
        check(b.materials[6].baseTex==3&&std::fabs(b.materials[6].roughness-.5f)<1e-6f,"baked cloth colour must stay the package's image");
        check(baked.materials.at("f_med_nrw_top_shirt_nrm_cinematic_lambert1")=="cloth"&&baked.values.at("eyes.bakedIris")==1.f&&
              baked.values.at("eyes.irisUvScale")==1.f,"baked roles / painted iris");
    }
    {   // Unskinned groom cards attach to the head joint keeping their bind; blended cards become masked.
        render::Model g;
        auto add=[&](const char* name,int parent,render::float3 t){render::Node n;n.name=name;n.parent=parent;n.t=t;g.nodes.push_back(n);};
        add("root",-1,{0,0,0});add("head",0,{0,1.6f,0});add("Hair_S_Casual_CardsMesh_Group0_LOD0",-1,{0.1f,1.7f,0});
        add("Body",-1,{0,0,0});
        render::MeshDef hm;hm.name="Hair_S_Casual_CardsMesh_Group0_LOD0";g.meshes.push_back(hm);g.nodes[2].mesh=0;
        render::MeshDef bm;bm.name="Body";g.meshes.push_back(bm);g.nodes[3].mesh=1;
        render::Material hair;hair.name="Hair_S_Casual_CardsMesh_Group0_LOD0_CardMat";hair.alpha=render::AlphaMode::Blend;g.materials.push_back(hair);
        g.finalize();
        check(vivid::bindMetaHumanGrooms(g)==1&&g.nodes[2].parent==1&&g.nodes[3].parent==-1,"hair card not attached to the head");
        check(std::fabs(g.bindWorld[2].at(0,3)-0.1f)<1e-5f&&std::fabs(g.bindWorld[2].at(1,3)-1.7f)<1e-5f,"card bind moved");
        check(vivid::bindMetaHumanGrooms(g)==0,"attached twice");
        check(vivid::maskMetaHumanCards(g)==1&&g.materials[0].alpha==render::AlphaMode::Mask,"card not alpha-tested");
    }
    {   // Body skin enclosed by a garment is culled; skin seen through the collar opening (with a margin
        // below the collar line), exposed skin and the garment stay.
        render::Model c;
        render::Node root;root.name="root";c.nodes.push_back(root);
        c.skins.resize(1);c.skins[0].joints={0};c.skins[0].inverseBind={render::mat4{}};
        auto tube=[&](const char* name,const char* material,float radius,float y0,float y1,int around,int rings) {
            render::MeshDef mesh;mesh.name=name;render::Primitive p;
            p.firstVertex=uint32_t(c.vertices.size());p.firstIndex=uint32_t(c.indices.size());
            for(int r=0;r<=rings;++r)for(int k=0;k<around;++k){const float a=6.2831853f*float(k)/float(around);
                render::ModelVertex v;v.pos={radius*std::cos(a),y0+(y1-y0)*float(r)/float(rings),radius*std::sin(a)};v.nrm={std::cos(a),0,std::sin(a)};
                v.joints[0]=0;v.weights[0]=255;c.vertices.push_back(v);}
            for(int r=0;r<rings;++r)for(int k=0;k<around;++k){const uint32_t i0=uint32_t(r*around+k),i1=uint32_t(r*around+(k+1)%around),i2=i0+uint32_t(around),i3=i1+uint32_t(around);
                for(uint32_t i:{i0,i2,i1,i1,i2,i3})c.indices.push_back(p.firstVertex+i);}
            p.vertexCount=uint32_t((rings+1)*around);p.indexCount=uint32_t(rings*around*6);p.material=int(c.materials.size());p.jointPalette={0};
            render::Material mat;mat.name=material;c.materials.push_back(mat);
            mesh.primitives.push_back(p);c.meshes.push_back(mesh);
            render::Node n;n.name=name;n.parent=0;n.mesh=int(c.meshes.size())-1;n.skin=0;c.nodes.push_back(n);
        };
        tube("f_body","f_med_nrw_body_MI_BodySynthesized",0.10f,0.0f,0.60f,32,24);    // torso + neck, 2.5 cm rings
        tube("shirt","f_med_nrw_top_shirt_nrm_cinematic_lambert1",0.11f,-0.40f,0.45f,48,34); // open at the top (collar)
        render::MeshDef handMesh;   // exposed skin far from any garment
        {
            render::Primitive p;p.firstVertex=uint32_t(c.vertices.size());p.firstIndex=uint32_t(c.indices.size());
            for(int k=0;k<4;++k){render::ModelVertex v;v.pos={0.5f+float(k&1)*0.02f,float(k>>1)*0.02f,0};v.nrm={0,0,1};v.joints[0]=0;v.weights[0]=255;c.vertices.push_back(v);}
            for(uint32_t i:{0u,1u,2u,1u,3u,2u})c.indices.push_back(p.firstVertex+i);
            p.vertexCount=4;p.indexCount=6;p.material=0;p.jointPalette={0};handMesh.name="f_body_hand";handMesh.primitives.push_back(p);c.meshes.push_back(handMesh);
            render::Node n;n.name="f_body_hand";n.parent=0;n.mesh=int(c.meshes.size())-1;n.skin=0;c.nodes.push_back(n);
        }
        c.finalize();
        const uint32_t bodyTris=c.meshes[0].primitives[0].indexCount/3;
        const int hidden=vivid::cullMetaHumanBodyUnderClothing(c);
        const auto& bp=c.meshes[0].primitives[0];
        float keptLow=1,keptHigh=0;int neckKept=0,deepKept=0;
        for(uint32_t t=0;t<bp.indexCount;t+=3){
            float lo=1e9f,hi=-1e9f;for(int e=0;e<3;++e){const float y=c.vertices[c.indices[bp.firstIndex+t+uint32_t(e)]].pos.y;lo=std::min(lo,y);hi=std::max(hi,y);}
            keptLow=std::min(keptLow,lo);keptHigh=std::max(keptHigh,hi);
            if(lo>=0.45f)++neckKept;            // above the collar line
            if(hi<=0.35f&&lo>=0.05f)++deepKept; // deep inside the shirt
        }
        std::printf("cull tube: %d of %u hidden, kept y %.3f..%.3f, neck kept %d, deep kept %d\n",hidden,bodyTris,double(keptLow),double(keptHigh),neckKept,deepKept);
        check(hidden>int(bodyTris)/3,"enclosed body skin not culled");
        check(neckKept==6*32*2,"neck skin above the collar culled");
        check(deepKept==0,"enclosed skin deep inside the garment kept");
        // Margin: the ring just below the collar line (0.425..0.45) stays.
        int marginKept=0;
        for(uint32_t t=0;t<bp.indexCount;t+=3){float lo=1e9f;for(int e=0;e<3;++e)lo=std::min(lo,c.vertices[c.indices[bp.firstIndex+t+uint32_t(e)]].pos.y);if(std::fabs(lo-0.425f)<1e-3f)++marginKept;}
        check(marginKept==2*32,"no margin below the collar line");
        check(c.meshes[2].primitives[0].indexCount==6&&c.meshes[1].primitives[0].indexCount==34u*48u*6u,"culling touched exposed skin or the garment");
    }
    {   // Noisy exported skin weights, split over two primitives (palette split): the repair smooths them
        // and gives both sides of the primitive seam identical weights (no crack in motion).
        render::Model c;
        for(int j=0;j<4;++j){render::Node n;n.name="j"+std::to_string(j);n.parent=j?0:-1;n.t={0,float(j)*0.1f,0};c.nodes.push_back(n);}
        c.skins.resize(1);c.skins[0].joints={0,1,2,3};c.skins[0].inverseBind.assign(4,render::mat4{});
        render::MeshDef mesh;mesh.name="MID_jacket";
        const int W=12,H=12;
        for(int half=0;half<2;++half){
            render::Primitive p;p.firstVertex=uint32_t(c.vertices.size());p.firstIndex=uint32_t(c.indices.size());
            p.jointPalette=half?std::vector<uint16_t>{3,1,2}:std::vector<uint16_t>{1,2,0};   // different slot orders
            const int x0=half*(W/2);
            for(int y=0;y<=H;++y)for(int x=x0;x<=x0+W/2;++x){render::ModelVertex v;v.pos={float(x)*0.01f,float(y)*0.01f,0};v.nrm={0,0,1};
                const uint16_t joint=uint16_t(((x*7+y*13)%2)?1:2);   // checkerboard noise between joints 1 and 2
                v.joints[0]=uint8_t(std::find(p.jointPalette.begin(),p.jointPalette.end(),joint)-p.jointPalette.begin());v.weights[0]=255;c.vertices.push_back(v);}
            const int cols=W/2+1;
            for(int y=0;y<H;++y)for(int x=0;x<W/2;++x){const uint32_t i0=uint32_t(y*cols+x),i1=i0+1,i2=i0+uint32_t(cols),i3=i2+1;for(uint32_t i:{i0,i2,i1,i1,i2,i3})c.indices.push_back(p.firstVertex+i);}
            p.vertexCount=uint32_t((H+1)*cols);p.indexCount=uint32_t(H*(W/2)*6);mesh.primitives.push_back(p);
        }
        c.meshes.push_back(mesh);render::Node n;n.name="jacket";n.mesh=0;n.skin=0;c.nodes.push_back(n);
        render::Material mat;mat.name="MID_jacket";c.materials.push_back(mat);
        c.finalize();
        check(vivid::repairMetaHumanSkinWeights(c)==2,"noisy garment not repaired (both primitives)");
        const auto weightsAt=[&](const render::Primitive& p,uint32_t k){std::array<float,4> w{};const auto& v=c.vertices[p.firstVertex+k];
            for(int e=0;e<4;++e)if(v.weights[e])w[p.jointPalette[v.joints[e]]]+=float(v.weights[e])/255.f;return w;};
        const auto& a=c.meshes[0].primitives[0];const auto& b2=c.meshes[0].primitives[1];
        float seam=0,jump=0;const uint32_t cols=W/2+1;
        for(uint32_t y=0;y<=uint32_t(H);++y){const auto wa=weightsAt(a,y*cols+uint32_t(W/2)),wb=weightsAt(b2,y*cols);
            for(int j=0;j<4;++j)seam=std::max(seam,std::fabs(wa[size_t(j)]-wb[size_t(j)]));}
        for(uint32_t y=0;y<=uint32_t(H);++y)for(uint32_t x=0;x+1<cols;++x){const auto w0=weightsAt(a,y*cols+x),w1=weightsAt(a,y*cols+x+1);
            for(int j=0;j<4;++j)jump=std::max(jump,std::fabs(w0[size_t(j)]-w1[size_t(j)]));}
        check(seam<0.01f,"primitive seam weights differ after repair");
        check(jump<0.5f,"neighbouring weights still jump after repair");
        check(weightsAt(a,0)[3]==0.f&&weightsAt(a,0)[0]==0.f,"repair introduced a joint the vertices never used");
    }
    {   // Several skin rigs (body + outfit with a different bind): the outfit rig follows the body rig in
        // world space after any per-rig layer, so garments cannot separate from the body.
        render::Model c;
        auto add=[&](const char* name,int parent,render::float3 t){render::Node n;n.name=name;n.parent=parent;n.t=t;c.nodes.push_back(n);return int(c.nodes.size())-1;};
        const int r0=add("root",-1,{0,0,0}),p0=add("pelvis",r0,{0,1,0}),s0=add("spine_01",p0,{0,0.1f,0});
        add("thigh_l",p0,{0.1f,0,0});add("calf_l",3,{0,-0.45f,0});add("foot_l",4,{0,-0.45f,0});
        add("thigh_r",p0,{-0.1f,0,0});add("calf_r",6,{0,-0.45f,0});add("foot_r",7,{0,-0.45f,0});
        const int r1=add("root_outfit",-1,{0,0,0}),p1=add("pelvis_outfit",r1,{0,1.02f,0.01f}),s1=add("spine_01_outfit",p1,{0,0.09f,0}),cloth=add("cloth_flap",s1,{0,0.05f,0.1f});
        c.nodes[size_t(r1)].name="root";c.nodes[size_t(p1)].name="pelvis";c.nodes[size_t(s1)].name="spine_01";
        c.finalize();
        const auto follow=vivid::HumanRigFollow::build(c);
        check(follow.reference==r0&&follow.followers==1&&follow.joints==3,"rig follow: reference / followers");
        render::Pose pose;render::bindPose(c,pose);
        pose[size_t(s0)].r=render::quat::axisAngle({1,0,0},0.4f);           // a per-rig layer moved only the body
        pose[size_t(p0)].t={0.02f,0.97f,0.03f};
        std::vector<render::mat4> world;follow.apply(c,pose,world);
        const auto expect=world[size_t(s0)]*c.bindWorld[size_t(s0)].inverse()*c.bindWorld[size_t(s1)];
        float err=0;for(int k=0;k<16;++k)err=std::max(err,std::fabs(expect.m[k]-world[size_t(s1)].m[k]));
        check(err<1e-4f,"outfit spine does not follow the body spine");
        const auto flap=world[size_t(s1)]*c.bindWorld[size_t(s1)].inverse()*c.bindWorld[size_t(cloth)];
        err=0;for(int k=0;k<16;++k)err=std::max(err,std::fabs(flap.m[k]-world[size_t(cloth)].m[k]));
        check(err<1e-4f,"joint without counterpart does not ride on its followed parent");
    }
    {   // Baked eye maps (MetaHuman Creator 5 exports): eye role, painted iris, radius measured from the map;
        // MID_* outfit pieces are cloth; groom cards get their long axis as the strand tangent.
        render::Model e=m;
        render::Image eye;eye.name="eye";eye.width=eye.height=64;eye.rgba.assign(64*64*4,0);
        for(int y=0;y<64;++y)for(int x=0;x<64;++x){const float d=std::hypot((x+.5f)/64-.5f,(y+.5f)/64-.5f);
            const uint8_t l=d<.04f?5:d<.15f?60:230;auto* q=&eye.rgba[size_t(y*64+x)*4];q[0]=q[1]=q[2]=l;q[3]=255;}
        e.images.push_back(eye);
        render::Material el;el.name="MI_EyeL_Baked_SKM_X_FaceMesh";el.baseTex=int(e.images.size())-1;e.materials.push_back(el);
        render::Material jacket;jacket.name="MID_M_techwear_bodyShapeG_MH_Jacket_66";e.materials.push_back(jacket);
        const auto er=vivid::adaptMetaHuman(e);
        const auto elook=vivid::HumanAppearance::fromJson(er.look());
        check(elook.materials.at("MI_EyeL_Baked_SKM_X_FaceMesh")=="eyes"&&elook.materials.at("MID_M_techwear_bodyShapeG_MH_Jacket_66")=="cloth","baked eye / outfit roles");
        check(elook.get("eyes.bakedIris")==1.f&&std::fabs(elook.get("eyes.irisSize")-.15f)<.02f,"painted iris and its radius from the map");
        render::Model card;render::Node rn;rn.name="root";card.nodes.push_back(rn);
        render::MeshDef cm;cm.name="Hair_S_Short_CardsMesh_Group0_LOD0";render::Primitive cp;cp.firstVertex=0;cp.firstIndex=0;
        for(int k=0;k<8;++k){render::ModelVertex v;v.pos={float(k&1)*0.004f,1.7f+float(k>>1)*0.02f,0.05f};v.nrm={0,0,1};card.vertices.push_back(v);}
        for(uint32_t q=0;q<3;++q)for(uint32_t i:{0u,1u,2u,1u,3u,2u})card.indices.push_back(q*2+i);
        cp.vertexCount=8;cp.indexCount=18;cm.primitives.push_back(cp);card.meshes.push_back(cm);
        render::Node cn;cn.name="Hair_S_Short_CardsMesh_Group0_LOD0";cn.mesh=0;card.nodes.push_back(cn);
        card.finalize();
        check(vivid::orientMetaHumanCardTangents(card)==1&&std::fabs(card.vertices[0].tangent.y)>.99f,"card tangent along the strand");
    }
    render::Model plain;render::Node hips{};hips.name="Hips";plain.nodes.push_back(hips);render::MeshDef x;x.name="Body";plain.meshes.push_back(x);
    check(!vivid::adaptMetaHuman(plain).detected,"non-MetaHuman detected");
    if(const char* list=std::getenv("AIVERSE_METAHUMAN_SAMPLES")) {
        std::stringstream ss(list);std::string path;
        while(std::getline(ss,path,';')) {
            if(path.empty())continue;
            const auto dir=path.substr(0,path.find_last_of('/')+1);
            auto model=render::loadModel(path.substr(dir.size()),[&](const std::string& key,std::string& out){std::ifstream in(dir+key,std::ios::binary);if(!in)return false;out.assign(std::istreambuf_iterator<char>(in),{});return true;});
            check(bool(model),"real sample failed to load");if(!model)continue;
            const auto rr=vivid::adaptMetaHuman(*model);
            std::printf("%s: %s\n",path.c_str(),rr.toJson().dump().c_str());
            check(rr.detected&&!rr.faceMeshes.empty()&&rr.channelsFound.size()>=40,"real MetaHuman export not adapted");
            (void)vivid::HumanAppearance::fromJson(rr.look());(void)vivid::HumanFaceShape::fromJson(rr.face());
        }
    }
    if(failures)return 1;
    std::puts("metahuman_adapter ok");
}
