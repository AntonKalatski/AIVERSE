// Immutable CPU bounds for the exact published baked joint texture.
// Skin and row blending are convex combinations of transformed vertices.
// Retain one model-space AABB per atlas row, never the atlas or CPU mesh.
#pragma once
#include "Renderer3D.h"
#include "SunShadowSkinSource.h"
#include <atomic>

namespace aiverse::render {
struct SunVsmBakedCatalog {
    const Model* owner=nullptr;
    uint64_t geometryRevision=0,generation=0;
    gfx::TextureHandle texture{};
    int skin=-1,joints=0,rows=0;
    float fps=0;
    std::vector<std::pair<int,int>> clips;
    std::vector<SunVsmWorldBounds> bounds;
    // Maximum absolute linear row sum and absolute base dot magnitude.
    std::vector<double> linearNorm,baseMagnitude;
    bool matches(const Model& m)const{
        const auto& b=m.baked;
        if(owner!=&m||!generation||geometryRevision!=m.geometryRevision||
           !m.sunVsmSkinCatalog||!m.sunVsmSkinCatalog->matches(m)||
           !texture.valid()||texture!=b.tex||skin!=b.skin||joints!=b.joints||
           rows!=b.rows||fps!=b.fps||clips.size()!=b.clips.size()||
           bounds.size()!=size_t(rows)||linearNorm.size()!=bounds.size()||
           baseMagnitude.size()!=bounds.size())return false;
        for(size_t i=0;i<clips.size();++i)
            if(clips[i]!=std::pair{b.clips[i].firstRow,b.clips[i].frames})return false;
        return true;
    }
};
inline uint64_t nextSunVsmBakedGeneration()noexcept{
    static std::atomic<uint64_t> next{1};
    auto n=next.load(std::memory_order_relaxed);
    while(n!=std::numeric_limits<uint64_t>::max())
        if(next.compare_exchange_weak(n,n+1,std::memory_order_relaxed))return n;
    return 0;
}
// Exactly the legacy bakedRow formula, with checked input before float
// conversion. Shared by actor admission and production VSM packet packing.
inline bool sunVsmBakedRows(const Model& model,const BakedSample& b,float4& out){
    const auto& atlas=model.baked;
    if(!atlas.tex.valid()||atlas.skin<0||size_t(atlas.skin)>=model.skins.size()||
       atlas.joints<=0||atlas.joints>682||atlas.rows<=0||atlas.rows>16777216||
       !std::isfinite(atlas.fps)||atlas.fps<=0||!std::isfinite(b.mix))return false;
    auto row=[&](int clip,float time,bool loop,int& result){
        if(!std::isfinite(time)||time<0||double(time)*atlas.fps>2147483000.)return false;
        if(clip==-1){result=0;return true;}
        if(clip<0||size_t(clip)>=atlas.clips.size())return false;
        const auto& c=atlas.clips[size_t(clip)];
        if(c.firstRow<0||c.frames<=0||uint64_t(c.firstRow)+uint64_t(c.frames)>uint64_t(atlas.rows))return false;
        int f=int(time*atlas.fps+0.5f);
        f=loop&&c.frames>1?f%(c.frames-1):std::min(f,c.frames-1);
        result=c.firstRow+std::max(0,f);
        return result>=0&&result<atlas.rows;
    };
    int a=0,z=0;
    if(!row(b.clipA,b.timeA,b.loopA,a)||!row(b.clipB,b.timeB,b.loopB,z))return false;
    out={float(a),float(z),std::clamp(b.mix,0.f,1.f),0};return true;
}
inline std::shared_ptr<const SunVsmBakedCatalog> captureSunVsmBakedCatalog(const Model& m){
    const auto& b=m.baked;
    if(!b.tex.valid()||b.skin<0||size_t(b.skin)>=m.skins.size()||
       b.joints<=0||b.joints>682||b.rows<=0||b.rows>8192||
       !std::isfinite(b.fps)||b.fps<=0||
       m.skins[size_t(b.skin)].joints.size()!=size_t(b.joints)||
       uint64_t(b.rows)*uint64_t(b.joints)*12!=b.pending.size()||
       !m.sunVsmSkinCatalog||!m.sunVsmSkinCatalog->matches(m))return {};
    try{
        // Combine all boxes influenced by each actual atlas joint.
        std::vector<std::optional<SunVsmWorldBounds>> jointBoxes(size_t(b.joints));
        for(const auto& node:m.nodes){
            if(node.mesh<0||node.skin!=b.skin)continue;
            const size_t mi=size_t(node.mesh);
            if(mi>=m.meshes.size())return {};
            const auto& mesh=m.meshes[mi];
            for(size_t pi=0;pi<mesh.primitives.size();++pi){
                const auto* entry=sunVsmDeformPrimitive(m,mi,pi);
                if(!entry||entry->palette.empty())return {};
                for(size_t j=0;j<entry->boxes.size();++j){
                    const size_t joint=entry->palette[j];
                    if(joint>=jointBoxes.size())return {};
                    if(!entry->boxes[j])continue;
                    const auto& box=*entry->boxes[j];
                    auto& dst=jointBoxes[joint];
                    if(!dst)dst=box;
                    else {dst->lo=min3(dst->lo,box.lo);dst->hi=max3(dst->hi,box.hi);}
                }
            }
        }
        if(std::none_of(jointBoxes.begin(),jointBoxes.end(),[](const auto& x){return bool(x);}))return {};
        const auto used=std::count_if(jointBoxes.begin(),jointBoxes.end(),[](const auto& x){return bool(x);});
        if(uint64_t(used)*uint64_t(b.rows)>4ull*1024*1024)return {};
        auto result=std::make_shared<SunVsmBakedCatalog>();
        result->owner=&m;result->geometryRevision=m.geometryRevision;result->texture=b.tex;
        result->skin=b.skin;result->joints=b.joints;result->rows=b.rows;result->fps=b.fps;
        for(const auto& clip:b.clips){
            if(clip.firstRow<0||clip.frames<=0||uint64_t(clip.firstRow)+uint64_t(clip.frames)>uint64_t(b.rows))return {};
            result->clips.emplace_back(clip.firstRow,clip.frames);
        }
        result->bounds.reserve(size_t(b.rows));
        for(int row=0;row<b.rows;++row){
            SunVsmEnvelopeBuilder proof;
            double norm=0.,rowMagnitude=0.;
            for(size_t j=0;j<jointBoxes.size();++j){
                if(!jointBoxes[j])continue;
                const auto& box=*jointBoxes[j];
                const float* src=b.pending.data()+(size_t(row)*size_t(b.joints)+j)*12;
                mat4 matrix;
                const double absPos[]={std::max(std::abs(double(box.lo.x)),std::abs(double(box.hi.x))),
                    std::max(std::abs(double(box.lo.y)),std::abs(double(box.hi.y))),
                    std::max(std::abs(double(box.lo.z)),std::abs(double(box.hi.z))),1.};
                double magnitude=0.;
                for(int r=0;r<3;++r){
                    double sum=0.,linear=0.;
                    for(int col=0;col<4;++col){
                        const float value=src[r*4+col];
                        if(!std::isfinite(value))return {};
                        matrix.at(r,col)=value;sum+=std::abs(double(value))*absPos[col];
                        if(col<3)linear+=std::abs(double(value));
                    }
                    magnitude=std::max(magnitude,sum);
                    norm=std::max(norm,linear);
                }
                // Refuse unbounded cancellation; reserve roundoff margin
                // for GPU matrix interpolation, weighted palette sum and dot.
                if(magnitude>kSunVsmFiniteWorldLimit)return {};
                rowMagnitude=std::max(rowMagnitude,magnitude);
                SunVsmEnvelopeBuilder slot;
                SunVsmWorldBounds transformed;
                if(!slot.append(box,matrix)||!slot.finish(transformed))return {};
                const float e=float(0.002+64*std::numeric_limits<float>::epsilon()*magnitude);
                const float3 margin{e,e,e};
                if(!proof.append({transformed.lo-margin,transformed.hi+margin}))return {};
            }
            SunVsmWorldBounds bound;
            if(!proof.finish(bound))return {};
            result->bounds.push_back(bound);
            result->linearNorm.push_back(norm);result->baseMagnitude.push_back(rowMagnitude);
        }
        result->generation=nextSunVsmBakedGeneration();
        if(!result->generation)return {};
        return result;
    }catch(...){return {};}
}
inline bool sunVsmBakedSampleBounds(const Model& m,const BakedSample& sample,SunVsmWorldBounds& out){
    const auto& catalog=m.sunVsmBakedCatalog;
    float4 rows;
    if(!catalog||!catalog->matches(m)||!sunVsmBakedRows(m,sample,rows))return false;
    const auto& a=catalog->bounds[size_t(rows.x)];
    const auto& b=catalog->bounds[size_t(rows.y)];
    if(!a.valid()||!b.valid())return false;
    // Endpoint hull bounds any clamped GPU interpolation, including
    // normalized skin weights. It deliberately does not interpolate AABBs.
    out={min3(a.lo,b.lo),max3(a.hi,b.hi)};
    return out.valid();
}
// Morph happens before baked skinning. The infinity norm bounds the
// displacement under either sampled matrix and every convex skin blend.
inline bool sunVsmBakedMorphBounds(const Model& m,const BakedSample& sample,
        size_t mi,size_t pi,const float* weights,SunVsmWorldBounds& out){
    SunVsmWorldBounds base;
    const auto* entry=sunVsmDeformPrimitive(m,mi,pi);
    if(!entry||entry->palette.empty()||!sunVsmBakedSampleBounds(m,sample,base))return false;
    if(entry->deltas.empty()){out=base;return true;}
    SunVsmWorldBounds delta;
    if(!sunVsmMorphBox({{0,0,0},{0,0,0}},entry->deltas,weights,delta))return false;
    // Also account for intermediate cancellation and adding deltas to base.
    SunVsmWorldBounds expanded;
    if(!sunVsmMorphBox(entry->base,entry->deltas,weights,expanded))return false;
    double displacement=0.,input=0.;
    for(float v:{delta.lo.x,delta.lo.y,delta.lo.z,delta.hi.x,delta.hi.y,delta.hi.z})
        displacement=std::max(displacement,std::abs(double(v)));
    for(float v:{entry->base.lo.x,entry->base.lo.y,entry->base.lo.z,entry->base.hi.x,entry->base.hi.y,entry->base.hi.z})
        input=std::max(input,std::abs(double(v)));
    // Sum absolute products to bound all intermediate morph arithmetic.
    double intermediate=input;
    for(size_t k=0;k<entry->deltas.size();++k){
        const auto& d=entry->deltas[k];double a=0.;
        for(float v:{d.lo.x,d.lo.y,d.lo.z,d.hi.x,d.hi.y,d.hi.z})a=std::max(a,std::abs(double(v)));
        intermediate+=a*std::abs(double(weights[k]));
    }
    float4 rows;if(!sunVsmBakedRows(m,sample,rows))return false;
    const auto& cat=*m.sunVsmBakedCatalog;
    const double norm=std::max(cat.linearNorm[size_t(rows.x)],cat.linearNorm[size_t(rows.y)]);
    const double mag=std::max(cat.baseMagnitude[size_t(rows.x)],cat.baseMagnitude[size_t(rows.y)]);
    const double cost=mag+norm*intermediate;
    if(!std::isfinite(cost)||cost>kSunVsmFiniteWorldLimit||intermediate>kSunVsmFiniteWorldLimit)return false;
    const double eps=std::numeric_limits<float>::epsilon();
    const double radius=norm*(displacement+128*eps*intermediate)+0.002+128*eps*cost;
    if(!std::isfinite(radius)||radius>kSunVsmFiniteWorldLimit)return false;
    const float e=std::nextafter(float(radius),std::numeric_limits<float>::infinity());
    const float3 margin{e,e,e};
    out={base.lo-margin,base.hi+margin};return out.valid();
}
} // namespace aiverse::render
