// Generic finite-world actor draw admission. The host supplies the exact
// complete entity list; the renderer consumes the actual ModelDraw once.
#pragma once
#include "Renderer3D.h"
#include "SunShadowRigidPose.h"
#include "SunShadowSkinSource.h"
#include "SunShadowBakedSource.h"
#include "SunShadowVertexStreamSource.h"
#include "ModelVertexStreamOverride.h"
#include <vector>

namespace aiverse::render {
// Full-audience reference path only. A complete visible list does not
// establish absence of concealed actors. Restricted audiences must use a
// separate owner-issued membership and cache namespace in a later route.
inline constexpr bool sunVsmFullAudience(uint8_t viewer,bool filteredVision,uint32_t layers)noexcept{
    return viewer==0&&!filteredVision&&layers==UINT32_MAX;
}
inline bool sunVsmFiniteOutline(float4 outline)noexcept{
    return std::isfinite(outline.x)&&std::isfinite(outline.y)&&std::isfinite(outline.z)&&
        std::isfinite(outline.w)&&outline.w>=0.f;
}
struct SunVsmActorRoster {
    SunVsmWorldBounds domain{};
    std::vector<uint64_t> expected;
    std::vector<uint8_t> seen;
    std::vector<std::pair<uint64_t,uint32_t>> attachments;
    bool refused=false;
    bool begin(std::vector<uint64_t> ids,SunVsmWorldBounds bounds){
        refused=true;expected.clear();seen.clear();attachments.clear();
        if(!bounds.valid()||ids.size()>4096)return false;
        std::sort(ids.begin(),ids.end());
        if((!ids.empty()&&!ids.front())||std::adjacent_find(ids.begin(),ids.end())!=ids.end())return false;
        expected=std::move(ids);seen.assign(expected.size(),0);domain=bounds;refused=false;
        return true;
    }
    bool consume(uint64_t id,const SunVsmWorldBounds& actual){
        const auto i=std::lower_bound(expected.begin(),expected.end(),id);
        if(refused||i==expected.end()||*i!=id||
           !sunVsmPoseInsideEnvelope(actual,domain)){refused=true;return false;}
        auto& bit=seen[size_t(i-expected.begin())];
        if(bit){refused=true;return false;}
        bit=1;return true;
    }
    bool consumeAttachment(uint64_t parent,uint32_t slot,const SunVsmWorldBounds& actual){
        const auto i=std::lower_bound(expected.begin(),expected.end(),parent);
        if(refused||i==expected.end()||*i!=parent||!seen[size_t(i-expected.begin())]||
           !sunVsmPoseInsideEnvelope(actual,domain)||attachments.size()>=16384){
            refused=true;return false;
        }
        const auto key=std::pair{parent,slot};
        const auto a=std::lower_bound(attachments.begin(),attachments.end(),key);
        if(a!=attachments.end()&&*a==key){refused=true;return false;}
        attachments.insert(a,key);return true;
    }
    bool complete()const{
        return !refused&&std::all_of(seen.begin(),seen.end(),[](uint8_t b){return b==1;});
    }
};

// Exact rigid node pose (including a rigid articulated vehicle). No
// displacement, skin, morph, shader graph, alternate geometry or masks.
// Material overrides are checked for the actual referenced primitive.
inline bool sunVsmActorMaterialGeometry(const ModelDraw& d,bool skin,bool predeformed=false){
    const auto* m=d.model;
    if(!m||!m->vb.valid()||!m->ib.valid()||!d.persistentId||
       !d.sunVsmSourceGeneration||d.tint.w!=1.f||d.dissolve!=0.f||!sunVsmFiniteOutline(d.outline)||
       (d.flags&~uint32_t(kDrawStatic))||(!skin&&d.baked)||d.nodeMaterial||d.nodeMask||
       d.materialMask||d.primitiveMaterialFilter>=0||d.variant>=0||
       d.geometry.clusters||d.geometry.shadowClusters||d.geometry.occlusion||
       d.geometry.occluder||(!predeformed&&(d.vertexOverride.valid()||d.vertexOverrideCount))||
       d.useVertexParameters||d.maxVertexOffsetMetres!=0.f||d.hostSelectedRigidLod||
       d.lodLevel>0||d.gpuIndexed.valid()||!d.gpuIndexedPrimitives.empty()||
       !d.gpuShadowPrimitives.empty()||m->batching.autoLod||
       !m->materialTechniques.bySource.empty()||m->order.size()!=m->nodes.size())return false;
    const auto& mats=d.materials&&d.materials->size()>=m->materials.size()?*d.materials:m->materials;
    std::vector<uint8_t> visited(m->nodes.size(),0);
    for(int i:m->order){
        if(i<0||size_t(i)>=m->nodes.size()||visited[size_t(i)]++)return false;
        const auto& node=m->nodes[size_t(i)];
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=m->meshes.size())return false;
        const auto& mesh=m->meshes[size_t(node.mesh)];
        if(!mesh.lods.empty()||(!skin&&mesh.deformable))return false;
        for(const auto& p:mesh.primitives){
            if(!p.indexCount||p.indexCount%3||!p.vertexCount||p.material<0||
               size_t(p.material)>=mats.size()||!p.variantMaterial.empty())return false;
            const auto& material=mats[size_t(p.material)];
            if(material.alpha!=AlphaMode::Opaque||material.transparent||
               material.shaderGraph||material.shading!=ShadingModel::Pbr||
               (material.macroParticleMix.material>=0&&material.macroParticleMix.fraction>0))
                return false;
        }
    }
    return true;
}
inline bool sunVsmRigidActorDrawBounds(const ModelDraw& d,SunVsmWorldBounds& out){
    if(!sunVsmActorMaterialGeometry(d,false))return false;
    const auto& m=*d.model;
    const auto& pose=d.nodeWorld?*d.nodeWorld:m.bindWorld;
    return sunVsmRigidPoseBounds(m,d.world,pose,out);
}
// Current exact shader palette, not animation clip bounds. Rigid companions
// in the same model use their normal node transforms. One conservative
// union of skinned model-space bounds is shared by the existing shader ABI.
inline bool sunVsmCertifySkinActorDraw(ModelDraw& d,SunVsmWorldBounds& out){
    if(!sunVsmActorMaterialGeometry(d,true)||
       (d.flags&kDrawStatic)||d.sunVsmStaticCaster||d.staticCache)return false;
    const auto& m=*d.model;
    if(!m.sunVsmSkinCatalog||!m.sunVsmSkinCatalog->matches(m)||m.geometry||
       m.bspVisibility||m.hasPortableImageAlias()||m.geometryPoolPage||
       (d.nodeWorld&&d.nodeWorld->size()!=m.nodes.size())||
       (d.pose&&d.pose->size()!=m.nodes.size()))return false;
    const auto& pose=d.nodeWorld?*d.nodeWorld:m.bindWorld;
    if(pose.size()!=m.nodes.size())return false;
    SunVsmEnvelopeBuilder animated,world;
    std::vector<mat4> animationTransforms;
    SunVsmWorldBounds bakedBounds;
    bool usedBaked=false;
    if(d.baked&&!sunVsmBakedSampleBounds(m,*d.baked,bakedBounds))return false;
    for(size_t n=0;n<m.nodes.size();++n){
        const auto& node=m.nodes[n];
        if(node.mesh<0)continue;
        const size_t mi=size_t(node.mesh);
        if(mi>=m.meshes.size())return false;
        const auto& mesh=m.meshes[mi];
        for(size_t pi=0;pi<mesh.primitives.size();++pi){
            const auto& p=mesh.primitives[pi];
            const float* weights=d.pose?(*d.pose)[n].w:node.weights;
            if(node.skin>=0){
                if(size_t(node.skin)>=m.skins.size()||p.jointPalette.empty())return false;
                SunVsmWorldBounds bounds;
                if(d.baked&&node.skin==m.baked.skin){
                    if(!sunVsmBakedMorphBounds(m,*d.baked,mi,pi,weights,bounds))return false;
                    usedBaked=true;
                }else if(!d.nodeWorld||
                    !sunVsmSkinPrimitiveBounds(m,mi,pi,m.skins[size_t(node.skin)],pose,bounds,weights))return false;
                if(!animated.append(bounds))return false;
                animationTransforms.push_back(d.world);
            }else if(!p.jointPalette.empty())return false;
            else if(p.morphTargets){
                SunVsmWorldBounds bounds;
                if(!sunVsmMorphPrimitiveBounds(m,mi,pi,weights,bounds)||
                   !animated.append(bounds))return false;
                animationTransforms.push_back(d.world*pose[n]);
            }else if(!world.append({p.boundsMin,p.boundsMax},d.world*pose[n]))return false;
        }
    }
    SunVsmWorldBounds local;
    // Existing ModelDraw animation ABI has one shared local box. Its
    // union may contain both model-space skin and node-local morph boxes.
    // Prove the exact conservative box under EVERY actual transform.
    if(!animated.finish(local)||animationTransforms.empty()||(d.baked&&!usedBaked))return false;
    for(const auto& transform:animationTransforms)
        if(!world.append(local,transform))return false;
    if(!world.finish(out))return false;
    d.sunVsmAnimationRevision=usedBaked?m.sunVsmBakedCatalog->generation:m.geometryRevision;
    d.sunVsmAnimationBoundsMin=local.lo;d.sunVsmAnimationBoundsMax=local.hi;
    return true;
}
// A compute-stream owner has already certified the actual immutable
// deformed positions and (if skinned) their final palette envelope.
// Verify the precise ordinary raster draw and world envelope without
// applying legacy morph weights a second time.
inline bool sunVsmPredeformedActorDrawBounds(const ModelDraw& d,const gfx::Device& dev,
        SunVsmWorldBounds& out){
    if(!sunVsmActorMaterialGeometry(d,true,true)||d.baked||
       (d.flags&kDrawStatic)||d.sunVsmStaticCaster||d.staticCache||
       !d.sunVsmVertexStreamRevision||!sunVsmVertexStreamFrameCurrent(dev,d,true)||
       !std::isfinite(d.sunVsmVertexStreamLocalOffset)||d.sunVsmVertexStreamLocalOffset<0||
       d.sunVsmVertexStreamLocalOffset>kSunVsmFiniteWorldLimit)return false;
    const auto& m=*d.model;
    if(m.bspVisibility||m.hasPortableImageAlias()||
       !modelVertexOverrideGpuReady(dev,m,d.vertexOverride,d.vertexOverrideCount)||
       (d.nodeWorld&&d.nodeWorld->size()!=m.nodes.size())||
       (d.pose&&d.pose->size()!=m.nodes.size()))return false;
    gfx::BufferInfo vb{},ib{};
    if(!dev.bufferInfo(d.vertexOverride,vb)||!dev.bufferInfo(m.ib,ib)||
       uint64_t(d.vertexOverrideCount)*sizeof(ModelVertex)>vb.logicalBytes)return false;
    const auto& pose=d.nodeWorld?*d.nodeWorld:m.bindWorld;
    if(pose.size()!=m.nodes.size())return false;
    const float e=d.sunVsmVertexStreamLocalOffset;
    const float3 margin{e,e,e};
    const SunVsmWorldBounds skinBounds{d.sunVsmAnimationBoundsMin,d.sunVsmAnimationBoundsMax};
    SunVsmEnvelopeBuilder proof;
    bool skin=false;
    for(size_t n=0;n<m.nodes.size();++n){
        const auto& node=m.nodes[n];
        if(node.mesh<0)continue;
        for(const auto& p:m.meshes[size_t(node.mesh)].primitives){
            if(uint64_t(p.firstVertex)+p.vertexCount>d.vertexOverrideCount||
               (uint64_t(p.firstIndex)+p.indexCount)*sizeof(uint32_t)>ib.logicalBytes)return false;
            if(node.skin>=0){
                if(!d.nodeWorld||size_t(node.skin)>=m.skins.size()||p.jointPalette.empty()||
                   p.jointPalette.size()>kMaxPaletteJoints||
                   !d.sunVsmAnimationRevision||!skinBounds.valid())return false;
                const auto& rig=m.skins[size_t(node.skin)];
                for(const auto joint:p.jointPalette){
                    if(joint>=rig.joints.size()||joint>=rig.inverseBind.size()||
                       rig.joints[joint]<0||size_t(rig.joints[joint])>=pose.size())return false;
                    const auto matrix=modelSkinJointMatrix(rig,joint,pose);
                    for(float v:matrix.m)if(!std::isfinite(v))return false;
                    if(matrix.m[3]!=0||matrix.m[7]!=0||matrix.m[11]!=0||matrix.m[15]!=1)return false;
                }
                skin=true;
                if(!proof.append(skinBounds,d.world))return false;
            }else{
                if(!p.jointPalette.empty()||
                   !proof.append({p.boundsMin-margin,p.boundsMax+margin},d.world*pose[n]))return false;
            }
        }
    }
    return skin==bool(d.sunVsmAnimationRevision)&&proof.finish(out);
}
inline bool sunVsmCertifyActorDraw(ModelDraw& d,SunVsmWorldBounds& out,
        const gfx::Device* device=nullptr){
    if(d.vertexOverride.valid()||d.vertexOverrideCount)
        return device&&sunVsmPredeformedActorDrawBounds(d,*device,out);
    return sunVsmRigidActorDrawBounds(d,out)||sunVsmCertifySkinActorDraw(d,out);
}
// Transient owner draws use exact roster multiset identity, not a persistent
// scene ID. The temporary ID exists only inside the proof and is never drawn.
inline bool sunVsmCertifyTransientActorDraw(ModelDraw& d,uint64_t generation,SunVsmWorldBounds& out){
    if(!generation||d.persistentId||d.sunVsmSourceGeneration||d.sunVsmAnimationRevision||
       d.sunVsmStaticCaster||d.staticCache||(d.flags&kDrawStatic)||
       d.vertexOverride.valid()||d.vertexOverrideCount)return false;
    ModelDraw proof=d;proof.persistentId=1;proof.sunVsmSourceGeneration=generation;
    SunVsmWorldBounds actual;
    if(!sunVsmCertifyActorDraw(proof,actual))return false;
    d.sunVsmSourceGeneration=generation;
    d.sunVsmAnimationRevision=proof.sunVsmAnimationRevision;
    d.sunVsmAnimationBoundsMin=proof.sunVsmAnimationBoundsMin;
    d.sunVsmAnimationBoundsMax=proof.sunVsmAnimationBoundsMax;
    out=actual;return true;
}
} // namespace aiverse::render
