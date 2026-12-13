// Compact immutable upload-time skinning envelope. Positive normalized
// skin weights form a convex combination of the palette-transformed
// source points. Per-palette-slot boxes bound that combination without
// retaining CPU vertices or evaluating a second animation.
#pragma once
#include "Animation.h"
#include "SunShadowProjection.h"
#include <optional>

namespace aiverse::render {
struct SunVsmSkinPrimitive {
    uint32_t firstIndex=0,indexCount=0,firstVertex=0,vertexCount=0;
    std::vector<uint16_t> palette;
    std::vector<std::optional<SunVsmWorldBounds>> boxes;
    SunVsmWorldBounds base{};
    uint32_t morphTexel=0;
    std::vector<SunVsmWorldBounds> deltas;
};
struct SunVsmSkinCatalog {
    const Model* owner=nullptr;
    uint64_t revision=0;
    gfx::BufferHandle vertex{},index{};
    gfx::TextureHandle morph{};
    int morphWidth=0;
    std::vector<std::vector<std::optional<SunVsmSkinPrimitive>>> meshes;
    bool matches(const Model& m)const{
        return owner==&m&&revision==m.geometryRevision&&vertex==m.vb&&
            index==m.ib&&vertex.valid()&&index.valid()&&morph==m.morphTex&&
            morphWidth==m.morphTexWidth&&meshes.size()==m.meshes.size();
    }
};
inline std::shared_ptr<const SunVsmSkinCatalog> captureSunVsmSkinCatalog(const Model& m) {
    if((m.skins.empty()&&!m.morphTex.valid())||m.vertices.empty()||m.indices.empty()||
       !m.vb.valid()||!m.ib.valid()||m.geometryPoolPage||
       m.gpuBaseVertex||m.gpuFirstIndex||m.meshes.size()>65536)return {};
    try{
        auto result=std::make_shared<SunVsmSkinCatalog>();
        result->owner=&m;result->revision=m.geometryRevision;result->vertex=m.vb;result->index=m.ib;
        result->morph=m.morphTex;result->morphWidth=m.morphTexWidth;
        result->meshes.resize(m.meshes.size());
        size_t budget=65536,parts=65536;
        uint64_t work=16ull*1024*1024;
        for(size_t mi=0;mi<m.meshes.size();++mi){
            const auto& mesh=m.meshes[mi];
            if(mesh.primitives.size()>parts)return {};
            parts-=mesh.primitives.size();
            auto& out=result->meshes[mi];out.resize(mesh.primitives.size());
            for(size_t pi=0;pi<mesh.primitives.size();++pi){
                const auto& p=mesh.primitives[pi];
                if(p.jointPalette.empty()&&!p.morphTargets)continue;
                // Generated index-only aliases / other LODs are not
                // certified by this dedicated original mesh path.
                if(p.morphAliasMesh>=0||p.morphAliasPrimitive>=0)continue;
                if(p.morphTargets<0||p.morphTargets>kMaxMorphTargets||
                   p.jointPalette.size()>size_t(kMaxPaletteJoints)||
                   p.jointPalette.size()+size_t(p.morphTargets)>budget||
                   !p.indexCount||p.indexCount%3||!p.vertexCount||
                   uint64_t(p.firstVertex)+p.vertexCount>m.vertices.size()||
                   uint64_t(p.firstIndex)+p.indexCount>m.indices.size())return {};
                const uint64_t cost=uint64_t(p.indexCount)+uint64_t(p.vertexCount)*uint64_t(p.morphTargets);
                if(cost>work)return {};
                work-=cost;budget-=p.jointPalette.size()+size_t(p.morphTargets);
                SunVsmSkinPrimitive entry;
                entry.firstIndex=p.firstIndex;entry.indexCount=p.indexCount;
                entry.firstVertex=p.firstVertex;entry.vertexCount=p.vertexCount;
                entry.palette=p.jointPalette;entry.boxes.resize(entry.palette.size());
                entry.base={{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
                // Every actually indexed vertex must belong to this range.
                for(uint64_t j=p.firstIndex;j<uint64_t(p.firstIndex)+p.indexCount;++j){
                    const uint32_t vi=m.indices[size_t(j)];
                    if(vi<p.firstVertex||uint64_t(vi)>=uint64_t(p.firstVertex)+p.vertexCount)return {};
                    const auto& v=m.vertices[vi];
                    if(!SunVsmWorldBounds{v.pos,v.pos}.valid())return {};
                    entry.base.lo=min3(entry.base.lo,v.pos);entry.base.hi=max3(entry.base.hi,v.pos);
                    if(entry.palette.empty())continue;
                    unsigned sum=0;
                    for(size_t k=0;k<4;++k){
                        if(!v.weights[k])continue;
                        sum+=v.weights[k];
                        if(v.joints[k]>=entry.boxes.size())return {};
                        auto& b=entry.boxes[v.joints[k]];
                        if(!b)b=SunVsmWorldBounds{v.pos,v.pos};
                        else {b->lo=min3(b->lo,v.pos);b->hi=max3(b->hi,v.pos);}
                    }
                    // Shader normalizes nonzero UNORM weights. Zero-weight
                    // vertices collapse to zero and are deliberately refused.
                    if(!sum)return {};
                }
                if(p.morphTargets){
                    const uint64_t samples=uint64_t(p.vertexCount)*uint64_t(p.morphTargets);
                    if(!m.morphTex.valid()||m.morphTexWidth<=0||
                       samples*6!=p.morphDeltas.size()||
                       uint64_t(p.morphTexel)+samples*2>16777216u)return {};
                    entry.morphTexel=p.morphTexel;
                    entry.deltas.resize(size_t(p.morphTargets));
                    for(size_t channel=0;channel<entry.deltas.size();++channel){
                        SunVsmWorldBounds delta{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};
                        for(size_t vi=0;vi<p.vertexCount;++vi){
                            const size_t at=(channel*size_t(p.vertexCount)+vi)*6;
                            const float3 v{p.morphDeltas[at],p.morphDeltas[at+1],p.morphDeltas[at+2]};
                            if(!SunVsmWorldBounds{v,v}.valid())return {};
                            delta.lo=min3(delta.lo,v);delta.hi=max3(delta.hi,v);
                        }
                        entry.deltas[channel]=delta;
                    }
                }
                out[pi]=std::move(entry);
            }
        }
        return result;
    }catch(...){return {};}
}
inline const SunVsmSkinPrimitive* sunVsmDeformPrimitive(const Model& m,size_t mi,size_t pi){
    const auto& catalog=m.sunVsmSkinCatalog;
    if(!catalog||!catalog->matches(m)||mi>=m.meshes.size()||
       pi>=m.meshes[mi].primitives.size()||pi>=catalog->meshes[mi].size())return nullptr;
    const auto& entry=catalog->meshes[mi][pi];
    const auto& p=m.meshes[mi].primitives[pi];
    if(!entry||entry->palette!=p.jointPalette||
       entry->firstIndex!=p.firstIndex||entry->indexCount!=p.indexCount||
       entry->firstVertex!=p.firstVertex||entry->vertexCount!=p.vertexCount||
       entry->boxes.size()!=p.jointPalette.size()||p.morphTargets<0||
       entry->deltas.size()!=size_t(p.morphTargets)||
       (p.morphTargets&&entry->morphTexel!=p.morphTexel))return nullptr;
    return &*entry;
}
// Minkowski sum of signed current morph-delta intervals. Accumulate in
// double and widen for floating point shader products/additions; never
// clamp negative or >1 authored weights to a normalized interval.
inline bool sunVsmMorphBox(const SunVsmWorldBounds& base,
        std::span<const SunVsmWorldBounds> deltas,const float* weights,SunVsmWorldBounds& out){
    if(!base.valid()||deltas.size()>kMaxMorphTargets||(!deltas.empty()&&!weights))return false;
    if(deltas.empty()){out=base;return true;}
    double lo[3]={base.lo.x,base.lo.y,base.lo.z},hi[3]={base.hi.x,base.hi.y,base.hi.z};
    double magnitude[3]={std::max(std::abs(lo[0]),std::abs(hi[0])),
        std::max(std::abs(lo[1]),std::abs(hi[1])),std::max(std::abs(lo[2]),std::abs(hi[2]))};
    for(size_t k=0;k<deltas.size();++k){
        if(!deltas[k].valid()||!std::isfinite(weights[k]))return false;
        const double w=weights[k];
        const double l[]={deltas[k].lo.x,deltas[k].lo.y,deltas[k].lo.z};
        const double h[]={deltas[k].hi.x,deltas[k].hi.y,deltas[k].hi.z};
        for(int i=0;i<3;++i){
            const double a=l[i]*w,b=h[i]*w;
            lo[i]+=std::min(a,b);hi[i]+=std::max(a,b);
            magnitude[i]+=std::max(std::abs(a),std::abs(b));
        }
    }
    for(int i=0;i<3;++i){
        // Bounded intermediate magnitude also rejects catastrophic
        // cancellation outside the finite reference domain.
        if(!std::isfinite(magnitude[i])||magnitude[i]>kSunVsmFiniteWorldLimit)return false;
        const double slack=0.001+128*std::numeric_limits<float>::epsilon()*magnitude[i];
        lo[i]-=slack;hi[i]+=slack;
    }
    out={{float(lo[0]),float(lo[1]),float(lo[2])},{float(hi[0]),float(hi[1]),float(hi[2])}};
    return out.valid();
}
inline bool sunVsmMorphPrimitiveBounds(const Model& m,size_t mi,size_t pi,
        const float* weights,SunVsmWorldBounds& out){
    const auto* entry=sunVsmDeformPrimitive(m,mi,pi);
    return entry&&!entry->deltas.empty()&&sunVsmMorphBox(entry->base,entry->deltas,weights,out);
}
inline bool sunVsmSkinPrimitiveBounds(const Model& m,size_t mi,size_t pi,
        const Skin& skin,std::span<const mat4> pose,SunVsmWorldBounds& out,
        const float* weights=nullptr){
    const auto* entry=sunVsmDeformPrimitive(m,mi,pi);
    if(!entry||entry->palette.empty()||pose.size()!=m.nodes.size())return false;
    const auto& p=m.meshes[mi].primitives[pi];
    SunVsmEnvelopeBuilder proof;
    for(size_t j=0;j<entry->boxes.size();++j){
        const size_t joint=p.jointPalette[j];
        if(joint>=skin.joints.size()||joint>=skin.inverseBind.size()||
           skin.joints[joint]<0||size_t(skin.joints[joint])>=pose.size())return false;
        if(!entry->boxes[j])continue;
        const mat4 matrix=modelSkinJointMatrix(skin,joint,pose);
        SunVsmWorldBounds expanded;
        if(!sunVsmMorphBox(*entry->boxes[j],entry->deltas,weights,expanded)||
           !proof.append(expanded,matrix))return false;
    }
    return proof.finish(out);
}
} // namespace aiverse::render
