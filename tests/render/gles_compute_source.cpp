#include "engine/gfx/GlesComputeSource.h"
#include "engine/gfx/GlesShaderPrelude.h"
#include <iostream>

using namespace aiverse::gfx;
constexpr char sparseShader[]=R"S(#version 450
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Src{uint src[];};
#ifdef UNUSED_SLOT
layout(std430,binding=1) buffer Unused{uint unused[];};
#endif
layout(std430,binding=2) writeonly buffer Dst{uint dst[];};
layout(std140,binding=8) uniform Params{uvec4 values;};
void main(){uint i=gl_GlobalInvocationID.x;if(i<values.x)dst[i]=src[i]+values.y;}
)S";
constexpr char mixedShader[]=R"S(#version 450
layout(local_size_x=64) in;
layout(set = 0, binding = 12, std430) writeonly buffer Dst{uint dst[];};
layout(binding=4) uniform sampler2D firstTex;
layout(binding=5) uniform highp sampler2D secondTex;
layout(std140,binding=16) uniform Params{uvec4 values;};
void main(){uint i=gl_GlobalInvocationID.x;if(i<values.x)
 dst[i]=uint(round((texelFetch(firstTex,ivec2(0),0).r+texelFetch(secondTex,ivec2(0),0).r)*255.0))+values.y;}
)S";
constexpr char hdrShader[]=R"S(#version 450
layout(local_size_x=64) in;
layout(binding=0,rgba16f) writeonly uniform image2D dst;
layout(binding=4) uniform sampler2D sourceTex;
layout(std430,binding=12) readonly buffer Src{vec4 src[];};
layout(std140,binding=16) uniform Params{uvec4 values;};
void main(){uint i=gl_GlobalInvocationID.x;if(i<values.x)
 imageStore(dst,ivec2(i,0),texelFetch(sourceTex,ivec2(i,0),0)+src[i]);}
)S";
int main(int argc,char** argv){
 if(argc==2){
  const std::string_view mode=argv[1];
  if(mode=="sparse"){std::cout<<makeGlesComputeSource(sparseShader,false,5,0);return 0;}
  if(mode=="mixed"){std::cout<<makeGlesComputeSource(mixedShader,true,1,3);return 0;}
  if(mode=="hdr"){std::cout<<makeGlesComputeSource(hdrShader,true,1,1,true);return 0;}
  return 2;
 }
 unsigned checks=0,fails=0;
 const auto check=[&](bool ok,const char* msg){++checks;if(!ok){++fails;std::cerr<<"FAIL "<<msg<<'\n';}};
 for(uint32_t mask=0;mask<=255;++mask){
  uint32_t expected=0;
  for(uint32_t slot=0;slot<10;++slot){
   const bool active=slot<8&&(mask&(1u<<slot));
   check(glesComputeBinding(mask,slot)==(active?expected:UINT32_MAX),"compact logical slot map");
   if(active)++expected;
  }
 }
 const auto sparse=makeGlesComputeSource(sparseShader,false,5,0);
 check(sparse.starts_with("#version 310 es\n"),"ES source version");
 check(sparse.find("layout(std430,binding=1) writeonly buffer Dst")!=sparse.npos,"sparse storage remapped");
 check(sparse.find("layout(std430,binding=9) buffer Unused")!=sparse.npos,"inactive slot remains distinct");
 check(sparse.find("layout(std140,binding=8)")!=sparse.npos,"uniform binding");
 const auto mixed=makeGlesComputeSource(mixedShader,true,1,3);
 check(mixed.find("layout(std430,binding=0) writeonly buffer Dst")!=mixed.npos,"mixed storage mapping");
 check(mixed.find("layout(binding=0) uniform sampler2D firstTex")!=mixed.npos,"mixed first sampler");
 check(mixed.find("layout(binding=1) uniform highp sampler2D secondTex")!=mixed.npos,"mixed second sampler");
 check(mixed.find("layout(std140,binding=8)")!=mixed.npos&&mixed.find("set =")==mixed.npos,"mixed uniform mapping");
 check(makeGlesComputeSource(sparseShader,false,0,0).empty(),"empty storage mask");
 check(makeGlesComputeSource(sparseShader,false,256,0).empty(),"oversized mask");
 check(makeGlesComputeSource(sparseShader,false,5,1).empty(),"sampled resources forbidden in storage-only layout");
 check(makeGlesComputeSource(mixedShader,true,1,1).empty(),"undeclared sampler");
 check(makeGlesComputeSource("#version 460\n",false,1,0).empty(),"unsupported source version");
 check(makeGlesComputeSource("layout(push_constant) uniform P{vec4 x;};",false,1,0).empty(),"push constant rejected");
 check(makeGlesComputeSource("layout(set=1,binding=12,std430) buffer A{uint x[];};",true,1,0).empty(),"nonzero descriptor set rejected");
 check(makeGlesComputeSource("layout(binding=4,rgba16f) uniform image2D outImage;",true,1,1).empty(),"image store rejected");
 check(makeGlesComputeSource("layout(binding=4) uniform samplerCube cube;",true,1,1).empty(),"non-2D sampler rejected");
 check(makeGlesComputeSource("layout(std430,binding=0) buffer A{uint x[];};",false,1,0).empty(),"missing UBO rejected");
 check(makeGlesComputeSource("layout(std140,binding=8) uniform P{vec4 x;};layout(std140,binding=8) uniform Q{vec4 y;};",false,1,0).empty(),"duplicate UBO rejected");
 const auto hdr=makeGlesComputeSource(hdrShader,true,1,1,true);
 check(hdr.starts_with("#version 310 es\n")&&hdr.find("precision highp image2D;")!=hdr.npos,"HDR image precision");
 check(hdr.find("layout(rgba16f,binding=0) writeonly uniform image2D dst")!=hdr.npos,"explicit HDR image binding");
 check(hdr.find("layout(binding=0) uniform sampler2D sourceTex")!=hdr.npos&&hdr.find("layout(std430,binding=0)")!=hdr.npos,"separate resource namespaces");
 check(makeGlesComputeSource(hdrShader,true,1,1).empty(),"HDR output needs opt-in");
 check(makeGlesComputeSource(mixedShader,true,1,3,true).empty(),"opt-in requires output declaration");
 check(makeGlesComputeSource(hdrShader,false,1,0,true).empty(),"image output needs mixed layout");
 auto replaceImage=[&](std::string replacement){
  std::string source=hdrShader;
  const std::string marker="layout(binding=0,rgba16f) writeonly uniform image2D dst;";
  source.replace(source.find(marker),marker.size(),replacement);
  return makeGlesComputeSource(source,true,1,1,true);
 };
 check(replaceImage("layout(binding=0,rgba8) writeonly uniform image2D dst;").empty(),"other image formats rejected");
 check(replaceImage("layout(binding=0,rgba16f) uniform image2D dst;").empty(),"read-write image rejected");
 check(replaceImage("layout(binding=1,rgba16f) writeonly uniform image2D dst;").empty(),"nonzero image binding rejected");
 check(replaceImage("layout(binding=0,rgba16f) writeonly uniform image2D dst;layout(binding=0,rgba16f) writeonly uniform image2D dst2;").empty(),"duplicate image rejected");
 // Graphics prelude: samplers default to highp (lowp depth fetches terraced PRISMA AO).
 {
  const std::string es=kGlesShaderPrelude;
  check(es.rfind("#version 300 es\n",0)==0,"graphics prelude starts with the ES version");
  check(es.find("precision highp float;")!=es.npos,"graphics prelude highp float");
  check(es.find("precision highp sampler2D;")!=es.npos,"graphics prelude highp sampler2D");
  check(es.find("precision highp samplerCube;")!=es.npos,"graphics prelude highp samplerCube");
  check(std::string(kGlCoreShaderPrelude)=="#version 330 core\n","core prelude unchanged");
 }
 std::cout<<"GLES portable source "<<(checks-fails)<<"/"<<checks<<" passed\n";
 return fails?1:0;
}
