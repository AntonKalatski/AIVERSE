// Checked finite camera-facing alpha-masked impostor publication.
// Borrows the existing uploaded geometry and exact alpha receipt, not a
// separate light-facing proxy or a replacement for the Flora owner.
#pragma once
#include "SunShadowWindPose.h"
#include "ModelCheckedAlphaDrawSidecars.h"
namespace aiverse::render {
inline bool sunVsmCanopyBounds(SunVsmWorldBounds local,float4 anim,SunVsmWorldBounds& out)noexcept{
    if(!local.valid()||!canonicalCanopyParamsValid(anim))return false;
    // The existing graph uses UNORM alpha squared and a wave bounded by
    // 1.25. Vertical offset is zero. Include outward arithmetic slack.
    const float3 margin{1.251f*std::abs(anim.x)+.001f,.001f,
                        1.251f*std::abs(anim.y)+.001f};
    const SunVsmWorldBounds b{local.lo-margin,local.hi+margin};
    if(!b.valid())return false;
    out=b;return true;
}
struct SunVsmImpostorSource {
    detail::CheckedAlphaImageReceipt alpha;
    const gfx::Device* device=nullptr;
    gfx::BufferHandle vb{},ib{};
    uint64_t generation=0;
    SunVsmWorldBounds local{};
    bool current(const gfx::Device& dev,const Model& m)const noexcept{
        return generation&&device==&dev&&dev.gpuHealthy()&&alpha.model==&m&&
            vb==m.vb&&ib==m.ib&&!m.geometryPoolPage&&!m.gpuBaseVertex&&!m.gpuFirstIndex&&
            !m.geometry&&!m.bspVisibility&&!m.hasPortableImageAlias()&&alpha.current(dev);
    }
    bool material(const Model& m,const Material& mat,bool foliage)const noexcept{
        return mat.castShadow&&mat.alpha==AlphaMode::Mask&&mat.shading==ShadingModel::Pbr&&
            !mat.transparent&&!mat.vertexColors&&!mat.coverageFringe&&mat.baseTex==alpha.slot&&
            mat.doubleSided&&(!mat.shaderGraph||(foliage&&mat.shaderGraph==terraweave::canopyWindGraph()))&&
            mat.team!=TeamMode::BaseAlpha&&mat.team!=TeamMode::VertexAlpha&&
            std::isfinite(mat.alphaCutoff)&&mat.alphaCutoff>=0&&mat.alphaCutoff<=1&&
            std::isfinite(mat.baseColor.w)&&mat.baseColor.w>=0&&mat.baseColor.w<=1&&
            std::isfinite(mat.uvOffset.x)&&std::isfinite(mat.uvOffset.y)&&
            std::isfinite(mat.uvScale.x)&&std::isfinite(mat.uvScale.y)&&mat.uvRotation==0&&
            mat.uvOffset.x>=0&&mat.uvOffset.y>=0&&mat.uvScale.x>0&&mat.uvScale.y>0&&
            double(mat.uvOffset.x)+mat.uvScale.x<=1.000001&&
            double(mat.uvOffset.y)+mat.uvScale.y<=1.000001&&
            resolvedMaterialTexture(m,mat,&Material::baseTex)==alpha.generation->texture;
    }
};
inline std::optional<SunVsmImpostorSource> prepareSunVsmImpostorSource(const gfx::Device& dev,const Model& m){
    if(!m.vb.valid()||!m.ib.valid()||!m.geometryRevision||!m.materialRevision||
       m.geometryPoolPage||m.gpuBaseVertex||m.gpuFirstIndex||m.geometry||m.bspVisibility||
       m.hasPortableImageAlias()||m.nodes.size()!=1||m.bindWorld.size()!=1||
       m.nodes[0].mesh!=0||m.nodes[0].skin>=0||!m.skins.empty()||
       m.meshes.size()!=1||m.materials.size()!=2||m.images.size()!=1||
       m.vertices.empty()||m.indices.empty()||m.vertices.size()>1024||m.indices.size()>2048)return {};
    const mat4 identity{};
    for(int i=0;i<16;++i)if(m.bindWorld[0].m[i]!=identity.m[i])return {};
    const auto& mesh=m.meshes[0];
    if(mesh.deformable||!mesh.lods.empty()||mesh.primitives.size()!=2)return {};
    SunVsmImpostorSource out;
    out.device=&dev;out.vb=m.vb;out.ib=m.ib;
    out.alpha={&m,m.geometryRevision,m.materialRevision,0,m.images[0].uploadedAlphaVisibility};
    if(!out.alpha.current(dev))return {};
    gfx::BufferInfo vb{},ib{};
    if(!dev.bufferInfo(m.vb,vb)||!dev.bufferInfo(m.ib,ib)||
       uint64_t(m.vertices.size())*sizeof(ModelVertex)>vb.logicalBytes||
       uint64_t(m.indices.size())*sizeof(uint32_t)>ib.logicalBytes)return {};
    SunVsmWorldBounds local{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
    for(size_t layer=0;layer<2;++layer){
        const auto& p=mesh.primitives[layer];
        // Base materials have unscaled UV; azimuth overrides are checked
        // live against the same immutable texture before every submission.
        if(p.material!=int(layer)||!p.vertexCount||!p.indexCount||p.indexCount%3||
           p.morphTargets||!p.jointPalette.empty()||
           uint64_t(p.firstVertex)+p.vertexCount>m.vertices.size()||
           uint64_t(p.firstIndex)+p.indexCount>m.indices.size()||
           !out.material(m,m.materials[layer],layer==1))return {};
        for(uint32_t i=0;i<p.indexCount;++i){
            const auto idx=m.indices[size_t(p.firstIndex)+i];
            if(idx<p.firstVertex||uint64_t(idx)>=uint64_t(p.firstVertex)+p.vertexCount)return {};
            const auto& v=m.vertices[idx];
            if(!canonicalCanopyFinite(v.pos,kSunVsmFiniteWorldLimit)||
               !std::isfinite(v.uv.x)||!std::isfinite(v.uv.y)||
               v.uv.x<0||v.uv.x>1||v.uv.y<0||v.uv.y>1||
               (layer==0&&v.color!=0xffffffffu))return {};
            local.lo=min3(local.lo,v.pos);local.hi=max3(local.hi,v.pos);
        }
    }
    if(!local.valid())return {};
    out.local=local;out.generation=nextSunVsmWindPublication();
    if(!out.current(dev,m))return {};
    return out;
}
} // namespace aiverse::render
