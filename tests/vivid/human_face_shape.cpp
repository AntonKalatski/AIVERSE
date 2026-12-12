#include "engine/character/vivid/HumanFaceShape.h"
#include <aiverselib/modeling/Modeling.h>
#include <iostream>
using namespace aiverse;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){try{
 auto doc=modeling::emptyDocument();doc.set("nodes",Json::parse(R"([{"id":"head","geometry":{"kind":"box"}}])"));
 auto base=modeling::build(doc),edited=modeling::build(doc);vivid::HumanFaceShape shape;shape.meshes={base.model->meshes[0].name};
 check(vivid::HumanFaceShape::fromJson(shape.toJson()).toJson()==shape.toJson(),"face recipe roundtrip");
 vivid::applyHumanFaceShape(*edited.model,shape);check(edited.model->vertices[0].pos.x==base.model->vertices[0].pos.x,"neutral shape changed source");
 shape.values["width"]=.2f;vivid::applyHumanFaceShape(*edited.model,shape);check(edited.model->vertices.size()==base.model->vertices.size()&&edited.model->indices==base.model->indices,"face edit changed topology");check(edited.model->boundsMax.x>base.model->boundsMax.x,"width control has no effect");
 for(const auto& key:{"noseBridge","noseTip","browForward","chinWidth"}) {
  auto sample=modeling::build(doc);
  auto& m=*sample.model;
  const auto lo=m.boundsMin,extent=m.boundsMax-lo;
  const std::string control=key;
  const float x=control=="browForward"?.68f:control=="chinWidth"?.60f:.5f;
  const float y=control=="noseBridge"?.62f:control=="noseTip"?.49f:control=="browForward"?.735f:.25f;
  const auto id=m.indices.front();
  auto& vertex=m.vertices[id];
  const render::float3 start{lo.x+x*extent.x,lo.y+y*extent.y,m.boundsMax.z};
  vertex.pos=start;
  auto edit=shape;edit.values={{key,.025f}};
  vivid::applyHumanFaceShape(m,edit);
  const auto d=m.vertices[id].pos-start;
  check((control=="chinWidth"?d.x:control=="noseTip"?d.y:d.z)>.0001f,"missing localized face displacement");
  check(m.indices==base.model->indices,"profile changed indices");
 }
 {
  auto result=modeling::build(doc);
  auto& m=*result.model;
  auto& mesh=m.meshes[0];
  mesh.morphTargetNames={"VIVID_ID_one","VIVID_ID_two"};
  for(auto& p:mesh.primitives){
   p.morphTargets=2;p.morphDeltas.assign(size_t(p.vertexCount)*12,0);
   for(size_t i=0;i<p.vertexCount;++i){
    p.morphDeltas[i*6]=.2f;
    p.morphDeltas[(p.vertexCount+i)*6+1]=.4f;
   }
  }
  auto alias=mesh.primitives.front();
  alias.morphAliasMesh=0;alias.morphAliasPrimitive=0;alias.morphDeltas.clear();
  mesh.primitives.push_back(alias);
  auto identity=shape;identity.values.clear();
  identity.identities={{"two",.75f},{"one",.25f}};
  const auto saved=vivid::HumanFaceShape::fromJson(identity.toJson());
  check(saved.identities==identity.identities,"lost identity weights");
  {
   auto eyes=m;
   eyes.meshes[0].name="VividHead";
   eyes.materials.at(0).name="Eyes";
   for(auto& p:eyes.meshes[0].primitives)p.material=0;
   auto selected=saved;selected.meshes={"VividHead"};
   auto& v=eyes.vertices;
   v[0].pos.x=-.03f;v[0].uv={.706f,.297f};
   v[1].pos.x=-.03f;v[1].uv={.93f,.93f};
   v[2].pos.x=.03f;v[2].uv={.294f,.703f};
   vivid::applyHumanFaceShape(eyes,selected);
   check(std::abs(v[0].uv.x-v[2].uv.x)<1e-5f && std::abs(v[0].uv.y-v[2].uv.y)<1e-5f &&
         v[1].uv.x==.93f && v[1].uv.y==.93f,"paired iris or cornea UV");
  }
  {
   auto eye=m;
   auto& part=eye.meshes[0].primitives[0];
   eye.meshes[0].name="VividHead";eye.materials[0].name="Eyes";part.material=0;
   part.firstIndex=0;part.indexCount=3;eye.indices={0,1,2};
   auto& v=eye.vertices;
   for(int i=0;i<3;++i){
    v[i].pos={.02f+.02f*(i==1),.02f*(i==2),.02f};
    v[i].uv={.935f,.932f};v[i].nrm={.6f,0,.8f};v[i].tangent={1,0,0,1};
   }
   v[3].pos={.025f,.005f,.017f};v[3].uv={.32f,.703f};
   v[3].nrm={-.6f,0,.8f};v[3].tangent={.8f,0,.6f,-1};
   v[4]=v[3];v[4].pos.z=.023f;
   v[5]=v[3];v[5].uv={.5f,.703f};
   auto selected=saved;selected.meshes={"VividHead"};
   vivid::applyHumanFaceShape(eye,selected);
   const auto& p=eye.vertices[3];
   check(std::abs(p.nrm.x-.6f)<1e-5f && p.tangent.w==-1 &&
         std::abs(p.tangent.x*p.nrm.x+p.tangent.z*p.nrm.z)<1e-5f,"Corneal projection or tangent frame");
   check(eye.vertices[4].nrm.x<0 && eye.vertices[5].nrm.x<0 &&
         std::abs(p.pos.z-.017f)<1e-6f,"Cornea moved geometry or changed unrelated surface");
  }
  const auto before=m.vertices.front().pos;
  vivid::applyHumanFaceShape(m,saved);
  auto delta=m.vertices.front().pos-before;
  check(std::abs(delta.x-.05f)<1e-5f&&std::abs(delta.y-.3f)<1e-5f,"wrong identity blend");
  auto sculpted=m;
  auto sculpt=saved;sculpt.values={{"noseTip",.01f},{"lidOpening",.003f}};
  vivid::applyHumanFaceShape(sculpted,sculpt);
  check(sculpted.meshes[0].primitives.back().morphDeltas.empty(),"alias got duplicate deltas");
  for(const auto& bad:{"missing","two"}){
   identity.identities={{"one",.75f},{bad,std::string(bad)=="missing"?.25f:.5f}};
   bool failed=false;
   try{vivid::applyHumanFaceShape(m,identity);}catch(const std::exception&){failed=true;}
   check(failed&&m.vertices.front().pos.x==before.x+delta.x,"bad identity changed source");
  }
 }
 {
  auto actor=modeling::build(doc);
  auto& m=*actor.model;
  m.meshes.front().name="VividHead";
  vivid::HumanFaceShape brush;brush.meshes={"VividHead"};
  brush.landmarks={{{.5f,0,.5f},{.6f,0,.5f},1,1}};
  const auto original=m.vertices;
  const float floor=m.boundsMin.y;
  check(brush.isPortraitLibrary()&&!shape.isPortraitLibrary(),"portrait detection");
  vivid::applyHumanFaceShape(m,brush);
  size_t rim=0;
  for(size_t i=0;i<original.size();++i)if(original[i].pos.y==floor){
   ++rim;
   check(std::abs(m.vertices[i].pos.x-original[i].pos.x)<1e-6f,"sculpt opened neck seam");
  }
  check(rim>0,"missing test neck");
 }
 auto photo=modeling::build(doc);shape.values.clear();shape.landmarks={{{1,1,1},{.8f,1,1},.5f,1}};vivid::applyHumanFaceShape(*photo.model,shape);bool moved=false;for(size_t i=0;i<photo.model->vertices.size();++i){auto a=base.model->vertices[i].pos,b=photo.model->vertices[i].pos;check(std::abs(a.z-b.z)<1e-5f,"front-photo landmark invented depth");moved|=std::abs(a.x-b.x)>1e-3f;}check(moved,"photo landmark has no effect");
 shape.landmarks.clear();auto fit=vivid::faceShapeFromScan(*base.model,*edited.model,shape,.4f,1);check(fit.landmarks.size()>=4,"scan correspondences missing");check(vivid::HumanFaceShape::fromJson(fit.toJson()).landmarks.size()==fit.landmarks.size(),"scan output invalid");
 auto bad=shape.toJson();bad.member("values").set("width",Json::number(100.));bool rejected=false;try{vivid::HumanFaceShape::fromJson(bad);}catch(...){rejected=true;}check(rejected,"out of range face edit accepted");
 {// viewport sculpt: ray hit in normalized head space + push landmark
  vivid::HumanFaceShape sel;sel.meshes={base.model->meshes[0].name};const auto lo=base.model->boundsMin,hi=base.model->boundsMax;
  const render::float3 c{(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f,(lo.z+hi.z)*.5f};vivid::HumanFaceHit hit;
  check(vivid::raycastHumanFace(*base.model,sel,{c.x,c.y,hi.z+5},{0,0,-1},hit),"sculpt ray missed the front face");
  check(std::abs(hit.point.z-1)<1e-3f&&std::abs(hit.point.x-.5f)<1e-3f&&hit.normal.z>.99f,"sculpt hit/normal not normalized to the face box");
  check(!vivid::raycastHumanFace(*base.model,sel,{hi.x+5,hi.y+5,hi.z+5},{0,0,-1},hit),"sculpt ray outside the head hit something");
  check(vivid::raycastHumanFace(*base.model,sel,{c.x,c.y,hi.z+5},{0,0,-1},hit),"sculpt ray");
  auto pushed=modeling::build(doc);sel.landmarks={vivid::humanSculptLandmark(hit,1.f,.1f)};vivid::applyHumanFaceShape(*pushed.model,sel);
  float out=0;for(size_t i=0;i<base.model->vertices.size();++i)out=std::max(out,pushed.model->vertices[i].pos.z-base.model->vertices[i].pos.z);check(out>1e-4f,"push stroke did not move the surface out");
  bool bad=false;try{(void)vivid::humanSculptLandmark(hit,2.f,.1f);}catch(...){bad=true;}check(bad,"oversized brush accepted");}
 std::cout<<"face shape, topology, scan fit and photo depth checks PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
