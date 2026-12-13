// Explicit Metal GPU caster candidate from actual indexed 60-byte vertex
// overrides. No new mesh, GPU buffer owner, readback or independent LOD.
// Caller owns candidate buffers and pipelines and keeps source resources
// frozen through the same submission. This is NOT a checked Luma publication:
// an encoded receipt alone cannot certify GPU status or native parity.
// A GPU consumer must require the complete bit and no error/unknown bits.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "GiGpuCasterRefitTopology.h"
#include "GiGpuCasterStatus.h"
#include "GiGpuCasterStatusTail.h"
#include "LumaGpuAlphaPacket.h"
#include "LumaGpuReliefPacket.h"
#include "LumaGpuTerrainReliefNativePacket.h"
#include "GiGpuCasterVulkanShaders.h"
#include "GiGpuClusterCasterBatch.h"
#include "GiGpuDeformedCasterBatch.h"
#include "GiGpuCasterTriangleBudget.h"
#include "ModelCpuPosePrimitive.h"
#include "ModelVertexStreamOverride.h"
#include "MacroAnalytic.h"
#include "Renderer3D.h"

namespace aiverse::render {
struct GiGpuVertexCasterRange {
    const Model* model=nullptr; // borrowed until synchronous encoding
    gfx::BufferHandle vertices{},indices{};
    uint64_t frameSerial=0,fence=0,sceneToken=0,geometryRevision=0,materialRevision=0;
    uint32_t node=0,primitive=0,firstIndex=0,indexCount=0;
    uint32_t firstVertex=0,vertexCount=0,streamVertexCount=0;
    mat4 world{};
    const gfx::Device* sourceDevice=nullptr; // exact Vulkan capture device
};
inline bool giGpuCasterBufferFits(const gfx::Device& dev,gfx::BufferHandle h,uint64_t bytes){
    gfx::BufferInfo info{};
    return h.valid()&&bytes&&dev.bufferInfo(h,info)&&bytes<=info.logicalBytes;
}
inline bool giGpuCasterRangeCurrent(const gfx::Device& dev,const GiGpuVertexCasterRange& r,uint64_t sceneToken){
    const auto* m=r.model;
    if(!m||!sceneToken||r.sceneToken!=sceneToken||!r.frameSerial||
       r.frameSerial!=dev.frameSerial()||!r.fence||r.fence!=dev.gpuSubmissionFence()||
       m->geometryRevision!=r.geometryRevision||m->materialRevision!=r.materialRevision||
       m->ib!=r.indices||r.vertices==r.indices||
       !m->skins.empty()||r.node>=m->nodes.size()||m->nodes[r.node].skin>=0||
       !modelVertexOverrideGpuReady(dev,*m,r.vertices,r.streamVertexCount)||
       (dev.info().backend==gfx::Backend::Vulkan&&r.sourceDevice!=&dev)||
       r.streamVertexCount>UINT32_MAX/15u||!modelCpuFiniteAffine(r.world))return false;
    const auto mesh=m->nodes[r.node].mesh;
    if(mesh<0||size_t(mesh)>=m->meshes.size()||r.primitive>=m->meshes[size_t(mesh)].primitives.size())
        return false;
    const auto& p=m->meshes[size_t(mesh)].primitives[r.primitive];
    return p.jointPalette.empty()&&r.firstIndex==p.firstIndex&&r.indexCount==p.indexCount&&
           r.firstVertex==p.firstVertex&&r.vertexCount==p.vertexCount&&r.indexCount&&
           !(r.indexCount%3)&&r.vertexCount&&uint64_t(r.firstVertex)+r.vertexCount<=r.streamVertexCount&&
           uint64_t(r.firstIndex)+r.indexCount<=UINT32_MAX&&
           giGpuCasterBufferFits(dev,r.vertices,uint64_t(r.streamVertexCount)*sizeof(ModelVertex))&&
           giGpuCasterBufferFits(dev,r.indices,(uint64_t(r.firstIndex)+r.indexCount)*sizeof(uint32_t));
}
// Call from the exact GPU override ModelDraw owner at the immutable draw
// barrier. Only non-skinned dedicated streams: raster does not apply its
// legacy morph shader to vertexOverride, but still skins skinned draws.
// Reject those until a producer supplies the final skinned stream.
inline bool appendGiGpuVertexOverrideCasters(const gfx::Device& dev,const ModelDraw& d,
        uint32_t visibilityMask,uint64_t sceneToken,
        std::vector<GiGpuVertexCasterRange>& out,size_t limit){
    if(!sceneToken||!dev.frameSerial()||!dev.gpuSubmissionFence()||
       !modelVertexOverrideBackendSupported(dev)||!dev.gpuHealthy()||
       !dev.supportsCompute()||!limit||limit>GiGpuBvh::kMaxPagedTriangles)return false;
    const auto* m=d.model;
    if(!m||!(d.layers&visibilityMask)||(d.flags&kDrawNoCastShadow)||
       (d.flags&kDrawTransparent))return true;
    constexpr uint32_t admittedFlags=kDrawUnlit|kDrawNoReceiveShadow|kDrawKeepShadow;
    if((d.flags&~admittedFlags)||!std::isfinite(d.tint.w)||d.tint.w<.99f||
       d.dissolve!=0.f||d.staticCache||d.useVertexParameters||d.baked||
       d.variant>=0||d.nodeMaterial||d.nodeMask||m->bspVisibility||
       !m->materialTechniques.bySource.empty()||!m->skins.empty()||
       d.gpuIndexed.valid()||!d.gpuIndexedPrimitives.empty()||!d.gpuShadowPrimitives.empty()||
       (d.nodeWorld&&d.nodeWorld->size()!=m->nodes.size())||
       (d.materials&&d.materials->size()<m->materials.size())||
       m->bindWorld.size()!=m->nodes.size()||m->nodes.size()>65536||
       !modelVertexOverrideGpuReady(dev,*m,d.vertexOverride,d.vertexOverrideCount))
        return false;
    size_t used=0;
    for(const auto& r:out){
        if(!giGpuCasterRangeCurrent(dev,r,sceneToken)||r.indexCount/3>limit-used)return false;
        used+=r.indexCount/3;
    }
    const auto& transforms=d.nodeWorld?*d.nodeWorld:m->bindWorld;
    const auto& materials=d.materials?*d.materials:m->materials;
    std::vector<GiGpuVertexCasterRange> staged;
    try{
        for(size_t n=0;n<m->nodes.size();++n){
            const auto& node=m->nodes[n];
            if(node.skin>=0)return false;
            if(node.mesh<0)continue;
            if(size_t(node.mesh)>=m->meshes.size())return false;
            const auto& mesh=m->meshes[size_t(node.mesh)];
            const auto world=d.world*transforms[n];
            if(!modelCpuFiniteAffine(world))return false;
            for(size_t i=0;i<mesh.primitives.size();++i){
                const auto& p=mesh.primitives[i];
                if(d.primitiveMaterialFilter>=0&&p.material!=d.primitiveMaterialFilter)continue;
                if(d.materialMask&&(p.material<0||size_t(p.material)>=d.materialMask->size()||
                   !(*d.materialMask)[size_t(p.material)]))continue;
                if(p.material<0||size_t(p.material)>=materials.size())return false;
                const auto& mat=materials[size_t(p.material)];
                if(!mat.castShadow||!p.indexCount)continue;
                if(mat.alpha!=AlphaMode::Opaque||mat.transparent||mat.shaderGraph||
                   macro::analyticSurfaceEnabled(mat.macro)||macro::heightReliefProfileEnabled(mat.macro)||
                   p.indexCount/3>limit-used||i>UINT32_MAX)return false;
                GiGpuVertexCasterRange r;
                r.model=m;r.vertices=d.vertexOverride;r.indices=m->ib;r.sourceDevice=&dev;
                r.frameSerial=dev.frameSerial();r.fence=dev.gpuSubmissionFence();r.sceneToken=sceneToken;
                r.geometryRevision=m->geometryRevision;r.materialRevision=m->materialRevision;
                r.node=uint32_t(n);r.primitive=uint32_t(i);
                r.firstIndex=p.firstIndex;r.indexCount=p.indexCount;
                r.firstVertex=p.firstVertex;r.vertexCount=p.vertexCount;r.streamVertexCount=d.vertexOverrideCount;
                r.world=world;
                if(!giGpuCasterRangeCurrent(dev,r,sceneToken))return false;
                used+=r.indexCount/3;staged.push_back(r);
            }
        }
        out.insert(out.end(),staged.begin(),staged.end());return true;
    }catch(const std::exception&){return false;}
}

struct alignas(16) GiGpuCasterExpandUniforms {
    mat4 world{};
    std::array<uint32_t,4> range{}; // first index, triangles, destination, stream vertices
    std::array<uint32_t,4> span{};  // primitive first vertex, vertex count
};
static_assert(sizeof(GiGpuCasterExpandUniforms)==96);
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kGiGpuCasterExpandMsl = "";
#else
inline constexpr const char* kGiGpuCasterExpandMsl=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Tri { float4 a,b,c,albedo; };
struct Params { float4x4 world; uint4 range,span; };
kernel void cs_main(device Tri* tris [[buffer(0)]],device const uint* vertices [[buffer(1)]],
                    device const uint* indices [[buffer(2)]],device atomic_uint* status [[buffer(3)]],
                    constant Params& p [[buffer(8)]],uint id [[thread_position_in_grid]]){
    if(id>=p.range.y)return;
    float4 v[3];
    bool good=true;
    for(uint k=0;k<3;++k){
        uint index=indices[p.range.x+id*3u+k];
        if(index>=p.range.w||index<p.span.x||index-p.span.x>=p.span.y){good=false;break;}
        uint at=index*15u;
        float4 w=p.world*float4(as_type<float>(vertices[at]),as_type<float>(vertices[at+1]),as_type<float>(vertices[at+2]),1.f);
        if(!all(isfinite(w))||any(abs(w.xyz)>float3(50000000.f))){good=false;break;}
        v[k]=float4(w.xyz,0.f);
    }
    Tri result;
    result.albedo=float4(0.f);
    if(good){result.a=v[0];result.b=v[1];result.c=v[2];}
    else{
        atomic_fetch_or_explicit(status,1u,memory_order_relaxed);
        result.a=result.b=result.c=float4(0.f);
    }
    tris[p.range.z+id]=result;
}
)MSL";
#endif
#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
inline constexpr const char* kGiGpuCasterRefitMsl = "";
#else
inline constexpr const char* kGiGpuCasterRefitMsl=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Tri { float4 a,b,c,albedo; };
struct Node { float4 lo,hi; uint4 meta; };
kernel void cs_main(device const Tri* tris [[buffer(0)]],device Node* nodes [[buffer(1)]],
                    device atomic_uint* status [[buffer(2)]],
                    constant uint4& range [[buffer(8)]],uint id [[thread_position_in_grid]]){
    if(id>=range.y)return;
    uint index=range.x+id;
    Node node=nodes[index];
    float3 lo=float3(1e30f),hi=float3(-1e30f);
    if(node.meta.w){
        for(uint k=0;k<node.meta.w;++k){
            Tri t=tris[node.meta.z+k];
            // Exact coincident triangles, including reserved cluster tails,
            // cannot intersect any ray. Empty leaves use an inverted box.
            if(all(t.a.xyz==t.b.xyz)&&all(t.a.xyz==t.c.xyz))continue;
            lo=min(lo,min(t.a.xyz,min(t.b.xyz,t.c.xyz)));
            hi=max(hi,max(t.a.xyz,max(t.b.xyz,t.c.xyz)));
        }
    }else{
        lo=min(nodes[node.meta.x].lo.xyz,nodes[node.meta.y].lo.xyz);
        hi=max(nodes[node.meta.x].hi.xyz,nodes[node.meta.y].hi.xyz);
    }
    node.lo=float4(lo,0.f);node.hi=float4(hi,0.f);nodes[index]=node;
    // The root is dispatched last, after all expansion/refit encoders.
    if(index==0u)atomic_fetch_or_explicit(status,0x80000000u,memory_order_relaxed);
}
)MSL";
#endif
struct GiGpuCasterCandidateBuffers {gfx::BufferHandle triangles{},nodes{},status{};};
struct GiGpuCasterCandidateReceipt {
    uint64_t frameSerial=0,fence=0,sceneToken=0,geometryRevision=0;
    uint32_t triangles=0,nodes=0;
    GiGpuCasterCandidateBuffers buffers{};
    bool encoded=false; // NOT accepted for shading or proven complete
};
// The same conservative capacity is used by mask admission, the producer,
// and the final encoder. Cluster reservations are charged in full, even
// when GPU selection emits fewer triangles. Duplicate receipts are refused.
inline bool giGpuCasterTriangleCount(size_t prefixCount,
        std::span<const GiGpuVertexCasterRange> ranges,
        std::span<const GiGpuClusterCasterBatch> clusters,size_t limit,size_t& out,
        std::span<const GiGpuDeformedCasterBatch> deformed={}){
    if(!limit||limit>GiGpuBvh::kMaxPagedTriangles||ranges.size()>limit||
       clusters.size()>kGiGpuClusterCasterMaxBatches||clusters.size()>limit||
       deformed.size()>kGiGpuDeformedCasterMaxBatches||deformed.size()>limit)return false;
    GiGpuCasterTriangleBudget budget(limit);
    if(prefixCount&&!budget.add(prefixCount))return false;
    for(const auto& r:ranges)if(!budget.addIndices(r.indexCount))return false;
    for(size_t i=0;i<clusters.size();++i){
        const auto& c=clusters[i];
        if(!c.valid()||!budget.add(c.reservedTriangles()))return false;
        for(size_t j=0;j<i;++j)if(c.aliasesSelection(clusters[j]))return false;
    }
    size_t posedVertices=0;
    for(size_t i=0;i<deformed.size();++i){
        const auto& d=deformed[i];
        if(!d.valid()||!budget.add(d.triangleCount())||
           d.vertexCount()>kGiGpuDeformedCasterMaxVertices-posedVertices||
           d.ownerIdentity()!=deformed.front().ownerIdentity())return false;
        posedVertices+=d.vertexCount();
        for(size_t j=0;j<i;++j)if(d.sameCapture(deformed[j]))return false;
    }
    out=budget.used();return true;
}

// Source-only preflight runs BEFORE the producer reserves an inactive slot.
// The encoder repeats it and additionally rejects all actual destinations.
// A refused source is not an in-flight allocation or failed GPU transfer.
inline bool giGpuMixedCasterSourcesCurrent(const gfx::Device& dev,
        std::span<const GiGpuBvhTri> prefix,std::span<const GiGpuVertexCasterRange> ranges,
        std::span<const GiGpuClusterCasterBatch> clusters,
        std::span<const GiGpuDeformedCasterBatch> deformed,uint64_t scene,uint64_t revision){
    for(const auto& t:prefix)if(!giGpuCasterTriangleFinite(t))return false;
    for(const auto& d:deformed)if(!d.current(dev,scene,revision))return false;
    const auto ownerUses=[&](gfx::BufferHandle h){
        return !deformed.empty()&&deformed.front().ownerUses(h);
    };
    for(const auto& r:ranges){
        if(!giGpuCasterRangeCurrent(dev,r,scene))return false;
        for(auto source:{r.vertices,r.indices,r.model->vb}){
            if(ownerUses(source))return false;
            for(const auto& c:clusters)if(source==c.scratch())return false;
        }
    }
    for(const auto& c:clusters){
        if(!c.current(dev,scene,revision))return false;
        for(auto h:c.sourceBuffers())if(ownerUses(h))return false;
    }
    for(const auto& d:deformed)
        for(auto h:d.sourceBuffers())
            for(const auto& c:clusters)if(h==c.scratch())return false;
    return true;
}

struct GiGpuCasterMetalPipelines {
    gfx::ComputeHandle overrideExpand{},refit{},clusterScan{},clusterExpand{};
};
// Caller supplies a private, fenced inactive candidate. All sources are
// preflighted before the FIRST write. Exactly one initialization and one
// bottom-up refit for CPU prefix, override ranges, cluster reservations and poses.
inline bool encodeGiGpuMixedCasterCandidate(gfx::Device& dev,
        GiGpuCasterMetalPipelines pipelines,std::span<const GiGpuBvhTri> prefix,
        std::span<const GiGpuVertexCasterRange> ranges,
        std::span<const GiGpuClusterCasterBatch> clusters,uint64_t sceneToken,uint64_t revision,
        GiGpuCasterCandidateBuffers buffers,GiGpuCasterCandidateReceipt& receipt,
        size_t limit=GiGpuBvh::kMaxPagedTriangles,
        std::span<const GiGpuDeformedCasterBatch> deformed={},const LumaGpuAlphaFixedTail* alpha=nullptr,
        const LumaGpuReliefFixedTail* relief=nullptr,
        const LumaGpuTerrainReliefNativePacket* terrain=nullptr){
    receipt={};
    if(unsigned(bool(alpha))+unsigned(bool(relief))+unsigned(bool(terrain))>1u)return false;
    const auto fence=dev.gpuSubmissionFence(),frame=dev.frameSerial();
    const bool vulkan=dev.info().backend==gfx::Backend::Vulkan;
    // Both backends consume the same admitted dedicated override streams.
    // Vulkan reads the exact typed source/index handles through readonly bindings.
    if(!giGpuClusterCasterBackendSupported(dev)||
       (!ranges.empty()&&!modelVertexOverrideBackendSupported(dev))||
       (!deformed.empty()&&!giGpuDeformedCasterBackendSupported(dev))||
       !dev.gpuHealthy()||!dev.supportsCompute()||
       !dev.canUpdateSharedBuffers()||!fence||!frame||!sceneToken||!revision||
       (ranges.empty()&&clusters.empty()&&deformed.empty())||!pipelines.refit.valid()||
       ((!ranges.empty()||!deformed.empty())&&!pipelines.overrideExpand.valid())||
       (!clusters.empty()&&(!pipelines.clusterScan.valid()||!pipelines.clusterExpand.valid()))||
       buffers.triangles==buffers.nodes||buffers.triangles==buffers.status||
       buffers.nodes==buffers.status)return false;
    const std::array<gfx::ComputeHandle,4> handles{pipelines.overrideExpand,pipelines.refit,
                                                   pipelines.clusterScan,pipelines.clusterExpand};
    for(size_t i=0;i<handles.size();++i)if(handles[i].valid())
        for(size_t j=0;j<i;++j)if(handles[i]==handles[j])return false;
    size_t total=0;
    if(!giGpuCasterTriangleCount(prefix.size(),ranges,clusters,limit,total,deformed))return false;
    if(!giGpuMixedCasterSourcesCurrent(dev,prefix,ranges,clusters,deformed,sceneToken,revision))return false;
    const auto destinationAlias=[&](gfx::BufferHandle h){
        return h==buffers.triangles||h==buffers.nodes||h==buffers.status;
    };
    if(!deformed.empty())
        for(auto h:{buffers.triangles,buffers.nodes,buffers.status})
            if(deformed.front().ownerUses(h))return false;
    for(const auto& r:ranges)
        for(auto h:{r.vertices,r.indices,r.model->vb})if(destinationAlias(h))return false;
    for(const auto& c:clusters)
        if(c.uses(buffers.triangles)||c.uses(buffers.nodes)||c.uses(buffers.status))return false;
    for(const auto& d:deformed)
        for(auto h:d.sourceBuffers())if(destinationAlias(h))return false;
    GiGpuCasterRefitTopology topology;
    if(!makeGiGpuCasterRefitTopology(total,topology))return false;
    GiGpuCasterStatusTail tail{topology.nodes.size(),0};
    if(vulkan&&!giGpuCasterStatusTail(topology.nodes.size(),sizeof(GiGpuBvhNode),
                                    offsetof(GiGpuBvhNode,meta),tail))return false;
    const std::span<const GiGpuBvhNode> sidecar=terrain?terrain->nodes():relief?relief->nodes():
        alpha?alpha->nodes():std::span<const GiGpuBvhNode>{};
    const size_t extra=sidecar.size();
    if(alpha&&(!alpha->matchesPrefix(prefix)||alpha->triangleCount()!=total||!extra||
       sidecar[0].meta[0]!=LumaGpuAlphaPacket::kMagic))return false;
    if(relief&&(!relief->current(dev,sceneToken,revision)||!relief->matchesPrefix(prefix)||
       relief->triangleCount()!=total||!extra||sidecar[0].meta[0]!=LumaGpuReliefPacket::kMagic))return false;
    if(terrain&&(!terrain->fixed()||terrain->logicalNodes()!=0||
       !terrain->current(dev,sceneToken,revision)||!terrain->matchesPrefix(prefix)||
       terrain->triangleCount()!=total||!extra||sidecar[0].meta[0]!=LumaTerrainReliefWire::kMagic))return false;
    if(extra&&(sidecar[0].meta[1]!=total||
       tail.physicalNodes>LumaGpuAlphaPacket::kMaxPhysicalNodes||
       extra>LumaGpuAlphaPacket::kMaxPhysicalNodes-tail.physicalNodes))return false;
    if(!giGpuCasterBufferFits(dev,buffers.triangles,total*sizeof(GiGpuBvhTri))||
       !giGpuCasterBufferFits(dev,buffers.nodes,(tail.physicalNodes+extra)*sizeof(GiGpuBvhNode))||
       !giGpuCasterBufferFits(dev,buffers.status,sizeof(uint32_t)))return false;
    if(terrain&&!terrain->current(dev,sceneToken,revision))return false;
    const uint32_t zero=0;
    if(!dev.updateStorageBufferChecked(buffers.status,&zero,sizeof(zero))||
       (!prefix.empty()&&!dev.updateStorageBufferChecked(buffers.triangles,prefix.data(),prefix.size_bytes()))||
       !dev.updateStorageBufferChecked(buffers.nodes,topology.nodes.data(),
                                       topology.nodes.size()*sizeof(GiGpuBvhNode))||
       (!sidecar.empty()&&!dev.updateStorageBufferChecked(buffers.nodes,sidecar.data(),
              sidecar.size_bytes(),tail.physicalNodes*sizeof(GiGpuBvhNode))))return false;
    uint32_t offset=uint32_t(prefix.size());
    for(const auto& r:ranges){
        GiGpuCasterExpandUniforms u;u.world=r.world;
        u.range={r.firstIndex,r.indexCount/3,offset,r.streamVertexCount};
        u.span={r.firstVertex,r.vertexCount,0,0};
        if(!dev.beginCompute(pipelines.overrideExpand))return false;
        dev.setComputeBuffer(0,buffers.triangles);
        if(vulkan){
            if(!dev.bindComputeGeometryRead(1,r.vertices)||!dev.bindComputeGeometryRead(2,r.indices)){
                dev.endCompute();return false;
            }
        }else{
            dev.setComputeBuffer(1,r.vertices);dev.setComputeBuffer(2,r.indices);
        }
        dev.setComputeBuffer(3,buffers.status);
        dev.setComputeUniforms(&u,sizeof(u));
        const bool ok=dev.dispatchChecked(u.range[1]);dev.endCompute();
        if(!ok||!dev.gpuHealthy())return false;
        offset+=u.range[1];
    }
    for(const auto& c:clusters){
        if(!c.encodeGpu(dev,pipelines.clusterScan,pipelines.clusterExpand,sceneToken,revision,
                          buffers.triangles,buffers.status,offset,uint32_t(total)))return false;
        offset+=c.reservedTriangles();
    }
    for(const auto& d:deformed){
        if(!d.encodeGpu(dev,pipelines.overrideExpand,sceneToken,revision,
                          buffers.triangles,buffers.status,offset,uint32_t(total)))return false;
        offset+=d.triangleCount();
    }
    if(offset!=total)return false;
    // The shared completion bit is written by the LAST root refit only.
    // All expansion encoders have ended, including every reserved tail.
    for(auto level=topology.levels.rbegin();level!=topology.levels.rend();++level){
        std::array<uint32_t,4> u{level->first,level->count,0,0};
        if(!dev.beginCompute(pipelines.refit))return false;
        dev.setComputeBuffer(0,buffers.triangles);dev.setComputeBuffer(1,buffers.nodes);
        dev.setComputeBuffer(2,buffers.status);
        dev.setComputeUniforms(u.data(),sizeof(u));
        const bool ok=dev.dispatchChecked(level->count);dev.endCompute();
        if(!ok||!dev.gpuHealthy())return false;
    }
    // Vulkan has four screen storage bindings. Mirror the finished status
    // into the reserved tail uint after all refit dispatches, in queue order.
    // The logical node count and traversal never include this service record.
    if(vulkan&&!dev.copyStorageBufferChecked(buffers.status,buffers.nodes,sizeof(uint32_t),0,tail.statusOffset))return false;
    if(terrain&&!terrain->current(dev,sceneToken,revision))return false;
    receipt={frame,fence,sceneToken,revision,uint32_t(total),uint32_t(topology.nodes.size()),buffers,true};
    return true;
}
// Backwards-compatible Metal-only mixed entry.
inline bool encodeGiGpuMixedCasterCandidateMetal(gfx::Device& dev,
        GiGpuCasterMetalPipelines pipelines,std::span<const GiGpuBvhTri> prefix,
        std::span<const GiGpuVertexCasterRange> ranges,std::span<const GiGpuClusterCasterBatch> clusters,
        uint64_t sceneToken,uint64_t revision,GiGpuCasterCandidateBuffers buffers,
        GiGpuCasterCandidateReceipt& receipt,size_t limit=GiGpuBvh::kMaxPagedTriangles,
        std::span<const GiGpuDeformedCasterBatch> deformed={}){
    if(dev.info().backend!=gfx::Backend::Metal){receipt={};return false;}
    return encodeGiGpuMixedCasterCandidate(dev,pipelines,prefix,ranges,clusters,sceneToken,
                                            revision,buffers,receipt,limit,deformed);
}
// Backwards-compatible override-only entry; the same combined implementation.
inline bool encodeGiGpuCasterCandidateMetal(gfx::Device& dev,
        gfx::ComputeHandle expand,gfx::ComputeHandle refit,
        std::span<const GiGpuBvhTri> prefix,std::span<const GiGpuVertexCasterRange> ranges,
        uint64_t sceneToken,uint64_t revision,GiGpuCasterCandidateBuffers buffers,
        GiGpuCasterCandidateReceipt& receipt){
    return encodeGiGpuMixedCasterCandidateMetal(dev,{expand,refit,{},{}},prefix,ranges,{},
                                                sceneToken,revision,buffers,receipt);
}
} // namespace aiverse::render
