// Game-independent explicit rigid detail selection. The same selector is
// used by Renderer3D and retained visibility/caster collectors. No mesh
// alias, re-upload, independent shadow LOD or second GPU selector.
#pragma once
#include "Renderer3D.h"
#include "ModelLodTransition.h"
#include "ModelCanonicalVertexMotion.h"

namespace aiverse::render {
inline bool hostRigidLodMeshSafe(const MeshDef& mesh)noexcept{
    if(mesh.deformable)return false;
    for(const auto& p:mesh.primitives)
        if(p.morphTargets||!p.jointPalette.empty())return false;
    return true;
}
inline int hostRigidLodMesh(const Model& model,const Node& node,int level)noexcept{
    if(level<0||node.mesh<0||node.skin>=0||size_t(node.mesh)>=model.meshes.size())return -1;
    const auto& base=model.meshes[size_t(node.mesh)];
    const int selected=forcedModelLod(node.mesh,base.lods,level).mesh;
    if(selected<0||size_t(selected)>=model.meshes.size()||
       !hostRigidLodMeshSafe(base)||!hostRigidLodMeshSafe(model.meshes[size_t(selected)]))return -1;
    return selected;
}
// Narrow opt-in all-pass policy. Invalid requests stay on the ordinary
// raster route, but checked collectors MUST refuse them.
inline bool hostRigidLodDrawAdmitted(const ModelDraw& d)noexcept{
    const auto* m=d.model;
    if(!d.hostSelectedRigidLod||!m||d.lodLevel<0||!m->skins.empty()||
       d.staticCache||d.variant>=0||d.nodeMaterial||d.pose||d.baked||
       d.vertexOverride.valid()||d.vertexOverrideCount||
       d.rayTracingModel||d.gpuIndexed.valid()||!d.gpuIndexedPrimitives.empty()||
       !d.gpuShadowPrimitives.empty()||m->geometry||m->bspVisibility||
       !m->materialTechniques.bySource.empty()||
       (d.nodeWorld&&d.nodeWorld->size()!=m->nodes.size())||
       (d.materials&&d.materials->size()<m->materials.size()))return false;
    const auto& materials=d.materials?*d.materials:m->materials;
    // Known rigid wind graphs preserve authored topology.
    // Unknown motion still cannot override the normal raster LOD route.
    bool canopy=false;
    for(const auto& mat:materials)if(mat.shaderGraph){
        if(!canonicalTextureFreeMotion(mat)&&canonicalVertexMotionKind(mat)!=CanonicalVertexMotionKind::PackedWindRig)return false;
        canopy=true;
    }
    if(d.useVertexParameters&&(!canopy||!canonicalCanopyParamsValid(d.vertexParameters)))return false;
    for(const auto& node:m->nodes)
        if(node.mesh>=0&&hostRigidLodMesh(*m,node,d.lodLevel)<0)return false;
    return true;
}
} // namespace aiverse::render
