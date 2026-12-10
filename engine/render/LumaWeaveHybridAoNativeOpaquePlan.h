#pragma once
#include "LumaWeaveHybridAoGpuBuild.h"
#include "LumaWeaveHybridAoNativeOpaqueValidity.h"
#include <map>
#include <set>

namespace aiverse::render::hybrid {
// Native AO must use the same presentation-domain sources as software,
// not the reflection scene (which may select, defer or add instances).
// The first native domain is exact rigid, opaque, whole presentation.
// Plan data is borrowed for this submission only. It is not a GPU proof.
struct HybridAoNativeOpaqueChunk {
 uint64_t id{},revision{};
 uint32_t firstTriangle{},triangleCount{};
 HybridAoGpuIndexedSource source{};
};
struct HybridAoNativeOpaqueInstance {
 uint32_t chunk{};
 gfx::AccelInstance instance{}; // BLAS handle supplied by the future owner
};
struct HybridAoNativeOpaquePlan {
 uint64_t sourceId{},sceneToken{},submissionFence{},stagingBytes{},stagingWork{},staticSceneRevision{},geometryRevision{};
 uint32_t triangles{};
 std::vector<HybridAoNativeOpaqueChunk> chunks;
 std::vector<HybridAoNativeOpaqueInstance> instances;
};
inline std::optional<HybridAoNativeOpaquePlan> makeHybridAoNativeOpaquePlan(
 gfx::Device& d,const HybridAoGpuGeometrySnapshot& v,uint64_t token,
 uint64_t stagingBudget,uint64_t workBudget){
 const auto fence=d.gpuSubmissionFence();
 auto cert=v.certificate;cert.uploadVersion=1;
 const auto backend=d.info().backend;
 if(!v.nativeOpaqueCandidate||!v.sourceId||!token||!fence||fence<=d.gpuCompletedFence()||
    v.submissionFence!=fence||v.certificate.uploadVersion||cert.sceneToken!=token||!cert.valid()||
    !d.gpuHealthy()||!d.supportsCompute()||!d.info().rayTracing||!d.info().rayTracingHardware||
    (backend!=gfx::Backend::Metal&&backend!=gfx::Backend::Vulkan)||
    cert.alphaCutoutCertified||cert.transmissionCertified||v.alphaAtlas||
    !v.receiverRegion.valid()||v.receiverRegion.enabled||!v.sources.empty()||
    v.reactiveHistory.enabled()||v.chunks.empty()||v.instances.empty()||
    v.chunks.size()>1024||v.instances.size()>1024||
    v.instances.size()>v.arenaInstances||!v.arenaTriangles||v.arenaTriangles>4000000)return std::nullopt;
 for(float x:v.origin)if(x!=0.f)return std::nullopt;
 HybridAoNativeOpaquePlan p{};
 p.sourceId=v.sourceId;p.sceneToken=token;p.submissionFence=fence;
 p.staticSceneRevision=v.staticSceneRevision==cert.geometryRevision?v.staticSceneRevision:0;
 p.geometryRevision=cert.geometryRevision;
 p.chunks.reserve(v.chunks.size());p.instances.reserve(v.instances.size());
 std::map<uint64_t,uint32_t> chunks;
 constexpr std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 for(const auto& c:v.chunks){
  if(!c.id||c.geometryRevision!=1||c.topologyRevision!=1||
     !c.triangleCount||c.triangleCount>v.arenaTriangles-p.triangles||
     c.sources.size()!=1||!chunks.emplace(c.id,uint32_t(p.chunks.size())).second)return std::nullopt;
  const auto& src=c.sources.front();
  if(!src.valid(d,fence)||src.alpha.enabled||src.firstValidVertex||
     src.indexCount/3!=c.triangleCount||!std::equal(identity.begin(),identity.end(),src.world))return std::nullopt;
  p.chunks.push_back({c.id,c.geometryRevision,p.triangles,c.triangleCount,src});
  p.triangles+=c.triangleCount;
 }
 std::set<uint64_t> seenInstances;
 std::vector<bool> referenced(p.chunks.size(),false);
 for(const auto& i:v.instances){
  auto c=chunks.find(i.geometryId);
  // Automatic capture uses dense instance IDs 1..N. Keep that contract
  // so hardware hit metadata can be range checked without a material table.
  if(i.id!=p.instances.size()+1||i.id>gfx::kAccelMaxUserId||!seenInstances.insert(i.id).second||c==chunks.end())return std::nullopt;
  const auto row=hybridAoPrepareInstance(i.world,v.origin);
  if(!row)return std::nullopt;
  HybridAoNativeOpaqueInstance out{};out.chunk=c->second;
  out.instance.userId=uint32_t(i.id);
  out.instance.mask=gfx::kAccelMaskOpaque;
  out.instance.flags=gfx::kAccelInstanceCullDisable|gfx::kAccelInstanceForceOpaque;
  std::memcpy(out.instance.transform,row->forward,sizeof out.instance.transform);
  p.instances.push_back(out);referenced[out.chunk]=true;
 }
 if(std::find(referenced.begin(),referenced.end(),false)!=referenced.end())return std::nullopt;
 // Local triangle soup: 3 float4 positions, 3 uint32 indices and one
 // validity word per triangle. AS storage/scratch are NOT included here.
 const auto validity=hybridAoNativeValidityLayout(p.triangles);
 if(!validity.valid())return std::nullopt;
 p.stagingBytes=uint64_t(p.triangles)*64+validity.bytes();
 p.stagingWork=uint64_t(p.triangles)*2+p.instances.size()+validity.work;
 if(p.stagingBytes>stagingBudget||p.stagingWork>workBudget)return std::nullopt;
 return p;
}
// Hardware builders must not consume unvalidated source index values.
// Use the existing exact opaque GPU gather (invalid triangles are zeroed),
// then generate indices local to each staged chunk and a validity word for
// EVERY triangle. Invalid staged triangles are degenerate finite points.
// A future native evidence kernel MUST reject the whole domain if any
// validity word is zero; an acceleration structure alone cannot prove this.
struct alignas(16) HybridAoNativeOpaquePackParams {
 uint32_t counts[4]{}; // first triangle, chunk count, total triangles, reserved
};
static_assert(sizeof(HybridAoNativeOpaquePackParams)==16);
#if defined(__EMSCRIPTEN__)
inline constexpr char hybridAoNativeOpaquePackBody[] = "";
#else
inline constexpr char hybridAoNativeOpaquePackBody[]=R"S(
 if(i>=counts.y||counts.x>=counts.z||i>=counts.z-counts.x)return;
 uint j=counts.x+i;
 Triangle t=triangles[j];
 // Reject degenerate geometry as well as malformed gather input.
 float area=length(cross(t.b.xyz-t.a.xyz,t.c.xyz-t.a.xyz));
 validity[j]=(t.a.w==1.0&&t.b.w==1.0&&t.c.w==1.0&&area>0.0&&area<3.402823e38)?1u:0u;
 indices[j*3u]=i*3u;indices[j*3u+1u]=i*3u+1u;indices[j*3u+2u]=i*3u+2u;
)S";
#endif
inline std::string hybridAoNativeOpaquePackGLSL(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};
layout(std430,binding=0) readonly buffer T{Triangle triangles[];};
layout(std430,binding=1) writeonly buffer I{uint indices[];};
layout(std430,binding=2) writeonly buffer V{uint validity[];};
layout(std140,binding=8) uniform Params{uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoNativeOpaquePackBody+"}";
#endif
}
inline std::string hybridAoNativeOpaquePackMetal(){
#if defined(__EMSCRIPTEN__)
 return {};
#else
 return std::string(R"S(#include <metal_stdlib>
using namespace metal;
struct Triangle{float4 a,b,c;};
struct Params{uint4 counts;};
kernel void cs_main(const device Triangle* triangles [[buffer(0)]],device uint* indices [[buffer(1)]],
 device uint* validity [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 counts=u.counts;
)S")+hybridAoNativeOpaquePackBody+"}";
#endif
}
inline gfx::ComputeHandle createHybridAoNativeOpaquePack(gfx::Device& d){
#if defined(__EMSCRIPTEN__)
 (void)d;return {};
#else
 if(!d.info().rayTracingHardware||!hybridAoComputeBackend(d,3))return {};
 auto g=hybridAoNativeOpaquePackGLSL(),m=hybridAoNativeOpaquePackMetal();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();
 desc.label="Hybrid AO native safe index staging";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;
 return createHybridAoPortableCompute(d,desc,7u);
#endif
}
struct HybridAoNativeOpaqueStage {
 HybridLightingBuffer positions{},indices{},validity{};
};
inline bool encodeHybridAoNativeOpaqueStage(gfx::Device& d,gfx::ComputeHandle gather,
 gfx::ComputeHandle pack,const HybridAoNativeOpaquePlan& p,const HybridAoNativeOpaqueStage& stage){
 const uint64_t fence=d.gpuSubmissionFence();
 if(!gather.valid()||!pack.valid()||!d.gpuHealthy()||!d.info().rayTracingHardware||
    !p.sourceId||!p.sceneToken||!fence||p.submissionFence!=fence||fence<=d.gpuCompletedFence()||
    !p.triangles||p.triangles>4000000||p.chunks.empty()||p.chunks.size()>1024)return false;
 const HybridLightingBuffer dst[]={stage.positions,stage.indices,stage.validity};
 const uint64_t stride[]={48,12,4};
 for(unsigned k=0;k<3;++k){
  gfx::BufferInfo info{};
  if(!dst[k].handle.valid()||p.triangles>dst[k].bytes/stride[k]||
     !d.bufferInfo(dst[k].handle,info)||p.triangles>info.logicalBytes/stride[k])return false;
  for(unsigned j=0;j<k;++j)if(dst[j].handle.id==dst[k].handle.id)return false;
 }
 uint32_t offset=0;
 constexpr std::array<float,16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 // Validate every descriptor before encoding any commands.
 for(const auto& c:p.chunks){
  if(!c.id||c.revision!=1||c.firstTriangle!=offset||!c.triangleCount||
     c.triangleCount>p.triangles-offset||c.source.alpha.enabled||c.source.firstValidVertex||
     !c.source.valid(d,fence)||c.source.indexCount/3!=c.triangleCount||
     !std::equal(identity.begin(),identity.end(),c.source.world))return false;
  for(const auto& b:dst)if(b.handle.id==c.source.vertices.handle.id||b.handle.id==c.source.indices.handle.id)return false;
  offset+=c.triangleCount;
 }
 if(offset!=p.triangles)return false;
 const float origin[3]{};
 for(const auto& c:p.chunks){
  if(!encodeHybridAoGpuGather(d,gather,c.source,origin,stage.positions,c.firstTriangle,p.triangles)||
     !d.gpuHealthy()||d.gpuSubmissionFence()!=fence)return false;
  HybridAoNativeOpaquePackParams u{{c.firstTriangle,c.triangleCount,p.triangles,0}};
  if(!d.beginCompute(pack))return false;
  bool encoded=false;
  {
   struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
   d.setComputeBuffer(0,stage.positions.handle);d.setComputeBuffer(1,stage.indices.handle);
   d.setComputeBuffer(2,stage.validity.handle);d.setComputeUniforms(&u,sizeof u);
   encoded=d.dispatchChecked(c.triangleCount);
  }
  if(!encoded||!d.gpuHealthy()||d.gpuSubmissionFence()!=fence)return false;
 }
 return true;
}
}
