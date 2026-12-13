// Generic immutable rigid surface-provider receipt for native VSM.
// No new rendering path: owners submit their ordinary ModelDraw records.
#pragma once
#include "SunShadowRigidPose.h"
#include <array>
#include <optional>

namespace aiverse::render {
struct SunVsmSurfaceModelIdentity {
    const Model* model=nullptr; // identity only; never dereference old records
    uint64_t geometry=0,material=0;
    uint32_t vertex=0,index=0;
    std::array<float,16> world{};
    std::array<float,6> bounds{};
    bool operator==(const SunVsmSurfaceModelIdentity&)const=default;
};

// Generated surface chunks copy the entire material kit. Validate only
// materials referenced by actual primitives, not unrelated unused slots.
inline bool sunVsmSurfaceModel(const Model* model,const mat4& world,
        SunVsmSurfaceModelIdentity& out,bool noncastingBlend=false){
    if(!model||!model->vb.valid()||!model->ib.valid()||!model->clips.empty()||
       model->batching.autoLod||!model->materialTechniques.bySource.empty()||
       model->order.size()!=model->nodes.size())return false;
    for(const auto& node:model->nodes){
        if(node.runtimeMutable||node.skin>=0)return false;
        if(node.mesh<0)continue;
        if(size_t(node.mesh)>=model->meshes.size())return false;
        const auto& mesh=model->meshes[size_t(node.mesh)];
        if(mesh.deformable||!mesh.lods.empty())return false;
        for(const auto& p:mesh.primitives){
            if(!p.indexCount||p.indexCount%3||p.material<0||
               size_t(p.material)>=model->materials.size()||!p.variantMaterial.empty())return false;
            const auto& mat=model->materials[size_t(p.material)];
            if(noncastingBlend){
                if(mat.alpha!=AlphaMode::Blend||!mat.transparent||mat.castShadow)return false;
            }else if(mat.alpha!=AlphaMode::Opaque||mat.transparent)return false;
            if(mat.shaderGraph||
               mat.shading!=ShadingModel::Pbr||
               (mat.macroParticleMix.material>=0&&mat.macroParticleMix.fraction>0))return false;
        }
    }
    SunVsmWorldBounds b;
    if(!sunVsmRigidPoseBounds(*model,world,model->bindWorld,b))return false;
    out={};out.model=model;out.geometry=model->geometryRevision;out.material=model->materialRevision;
    out.vertex=model->vb.id;out.index=model->ib.id;
    std::copy(world.m,world.m+16,out.world.begin());
    out.bounds={b.lo.x,b.lo.y,b.lo.z,b.hi.x,b.hi.y,b.hi.z};
    return true;
}
struct SunVsmSurfaceReceipt {
    const void* renderer=nullptr;
    const gfx::Device* device=nullptr;
    uint64_t revision=0,fence=0;
    std::vector<SunVsmSurfaceModelIdentity> models,noncasting;
    // Colour-only auxiliary handle identities; not depth caster records.
    std::array<uint32_t,10> overlays{};
    bool add(const Model* model,const mat4& world){
        if(models.size()>=65536)return false;
        SunVsmSurfaceModelIdentity row;
        if(!sunVsmSurfaceModel(model,world,row))return false;
        models.push_back(row);return true;
    }
    bool addNoncastingBlend(const Model* model,const mat4& world){
        if(noncasting.size()>=65536)return false;
        SunVsmSurfaceModelIdentity row;
        if(!sunVsmSurfaceModel(model,world,row,true))return false;
        noncasting.push_back(row);return true;
    }
    bool append(SunVsmEnvelopeBuilder& envelope)const{
        for(const auto* domain:{&models,&noncasting})for(const auto& m:*domain)if(!envelope.append({
            {m.bounds[0],m.bounds[1],m.bounds[2]},
            {m.bounds[3],m.bounds[4],m.bounds[5]}}))return false;
        return true;
    }
    bool matches(const SunVsmSurfaceReceipt& b)const{
        return renderer==b.renderer&&device==b.device&&revision==b.revision&&
            fence&&fence==b.fence&&models==b.models&&noncasting==b.noncasting&&overlays==b.overlays;
    }
};
} // namespace aiverse::render
