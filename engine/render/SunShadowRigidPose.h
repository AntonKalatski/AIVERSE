// Exact current rigid pose bounds for the native sun VSM reference.
// No animation evaluation, GPU ownership, or assumption of completeness.
// The caller supplies the same node matrices it will actually draw.
#pragma once
#include "Model.h"
#include "SunShadowProjection.h"
#include <span>

namespace aiverse::render {
inline bool sunVsmRigidPoseBounds(const Model& model,const mat4& world,
        std::span<const mat4> pose,SunVsmWorldBounds& out){
    if(model.nodes.empty()||model.nodes.size()>65536||
       pose.size()!=model.nodes.size()||!model.skins.empty()||
       model.geometry||model.bspVisibility||model.hasPortableImageAlias()||
       !model.geometryRevision||!model.materialRevision)return false;
    SunVsmEnvelopeBuilder proof;
    for(size_t n=0;n<model.nodes.size();++n){
        const auto& node=model.nodes[n];
        if(node.skin>=0)return false;
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=model.meshes.size())return false;
        const auto& mesh=model.meshes[size_t(node.mesh)];
        if(mesh.deformable)return false;
        const mat4 placed=world*pose[n];
        for(const auto& part:mesh.primitives){
            if(part.morphTargets||!part.jointPalette.empty())return false;
            if(part.indexCount&&!proof.append({part.boundsMin,part.boundsMax},placed))return false;
        }
    }
    return proof.finish(out);
}
// Immutable ordinary opaque model preview. This is a geometry/material
// proof only; the native host must independently certify every other owner,
// resource lifetime and world epoch. Renderer still checks actual GPU draws.
inline bool sunVsmOpaqueRigidPreviewBounds(const Model& m,const mat4& world,SunVsmWorldBounds& out){
    if(!m.vb.valid()||!m.ib.valid()||!m.clips.empty()||m.batching.autoLod||
       m.nodes.size()!=m.bindWorld.size()||m.materials.empty())return false;
    for(const auto& mat:m.materials)
        if(mat.alpha!=AlphaMode::Opaque||mat.transparent||mat.shaderGraph||
           mat.shading!=ShadingModel::Pbr||
           (mat.macroParticleMix.material>=0&&mat.macroParticleMix.fraction>0))return false;
    for(const auto& n:m.nodes)if(n.runtimeMutable)return false;
    for(const auto& mesh:m.meshes){
        if(!mesh.lods.empty()||mesh.deformable)return false;
        for(const auto& p:mesh.primitives)
            if(!p.indexCount||p.material<0||size_t(p.material)>=m.materials.size())return false;
    }
    return sunVsmRigidPoseBounds(m,world,m.bindWorld,out);
}
inline bool sunVsmOpaqueRigidPreviewBounds(const Model& m,SunVsmWorldBounds& out){
    return sunVsmOpaqueRigidPreviewBounds(m,mat4{},out);
}
inline bool sunVsmPoseInsideEnvelope(const SunVsmWorldBounds& pose,const SunVsmWorldBounds& envelope){
    return pose.valid()&&envelope.valid()&&
        pose.lo.x>=envelope.lo.x&&pose.lo.y>=envelope.lo.y&&pose.lo.z>=envelope.lo.z&&
        pose.hi.x<=envelope.hi.x&&pose.hi.y<=envelope.hi.y&&pose.hi.z<=envelope.hi.z;
}
} // namespace aiverse::render
