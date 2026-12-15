#pragma once
#include "engine/render/TerrainControlMacroAssetImport.h"
#include "engine/render/Model.h"
#include "engine/mechanics/world/WorldAssets.h"
#include <cassert>
#include <set>

namespace aiverse::render {
// An explicit file per mip keeps the artist's filtering for colour, normals and
// height. All three packed domains follow the terrain-pbr array convention.
struct TerrainRasterLayerFiles {
    std::string materialAsset;
    uint64_t domainKey=0;
    macro::MaterialProfile profile{};
    float displacementMetres=0;
    std::vector<TerrainDisplacementHeightMip> bakedHeight; // optional immutable Texture Graph result
    std::vector<std::array<std::string,3>> mipFiles; // base/AO, normal/roughness, height
};
class TerrainControlRasterPackage {
    struct Generation {
        gfx::Device* device=nullptr;
        uint64_t fence=0;
    };
    struct Level {
        int width=0,height=0;
        std::array<std::shared_ptr<const std::vector<uint8_t>>,3> channels;
    };
public:
    TerrainControlRasterPackage()=default;
    TerrainControlRasterPackage(const TerrainControlRasterPackage&)=delete;
    TerrainControlRasterPackage& operator=(const TerrainControlRasterPackage&)=delete;
    ~TerrainControlRasterPackage(){assert(!generation_&&"release terrain package on the render thread");}
    const std::shared_ptr<const TerrainControlPbrAssets>& material() const {return material_;}
    std::span<const TerrainMacroImportSource> sources() const {return sources_;}

    std::shared_ptr<const TerrainControlStreamedHeight> streamedHeight(int pageSize,int gutter) const {
        if(!material_)return {};
        std::vector<TerrainControlStreamedHeight::Layer> layers;
        for(const auto& src:sources_)layers.push_back({src.material.layers.height,src.heightMips});
        return TerrainControlStreamedHeight::create(material_->retain,material_->arrays.height,pageSize,gutter,std::move(layers));
    }

    // Load once per immutable package on the owner thread. Existing publications
    // are never updated in place. The same bytes back the upload and CPU receipts.
    bool load(gfx::Device& device,const FileReader& read,std::span<const TerrainRasterLayerFiles> files,
              bool srgbBase=true) {
        if(generation_||!read||files.empty()||files.size()>32||!device.gpuSubmissionFence()||
           !device.canUpdateSharedBuffers()||!device.gpuHealthy())return false;
        std::vector<std::vector<Level>> layers(files.size());
        std::set<std::string> ids;
        size_t bytes=0;
        for(size_t i=0;i<files.size();++i){
            const auto& src=files[i];
            if(src.materialAsset.empty()||!src.domainKey||!ids.insert(src.materialAsset).second||
               src.mipFiles.empty()||src.mipFiles.size()>14||
               (!src.bakedHeight.empty()&&src.bakedHeight.size()!=src.mipFiles.size()))return false;
            for(size_t m=0;m<src.mipFiles.size();++m){
                Level level;
                for(size_t c=0;c<3;++c){
                    const auto& path=src.mipFiles[m][c];
                    if(c==2&&!src.bakedHeight.empty()){
                        const auto& baked=src.bakedHeight[m];
                        if(!path.empty()||!baked.red||baked.width!=uint32_t(level.width)||
                           baked.height!=uint32_t(level.height)||baked.red->size()!=size_t(level.width)*level.height)return false;
                        level.channels[c]=baked.red;bytes+=baked.red->size();
                        if(bytes>(64u<<20))return false;
                        continue;
                    }
                    Image image;
                    if(!world::safeAssetPath(path)||!readModelImage(path,read,image)||image.width<1||image.height<1||
                       image.width>8192||image.height>8192||image.importedLinearRadiance)return false;
                    const size_t count=size_t(image.width)*image.height;
                    if(count>((64u<<20)-bytes)/(c==2?1u:4u))return false;
                    auto rgba=image.sharedRgba?image.sharedRgba:
                        std::make_shared<const std::vector<uint8_t>>(std::move(image.rgba));
                    if(rgba->size()!=4*count)return false;
                    if(c==0){level.width=image.width;level.height=image.height;}
                    if(image.width!=level.width||image.height!=level.height)return false;
                    if(c==2){
                        auto red=std::make_shared<std::vector<uint8_t>>(count);
                        for(size_t p=0;p<count;++p)(*red)[p]=(*rgba)[4*p];
                        level.channels[c]=std::move(red);
                    }else level.channels[c]=std::move(rgba);
                    bytes+=level.channels[c]->size();
                    if(bytes>(64u<<20))return false;
                }
                if(m){
                    const auto& prev=layers[i].back();
                    if((prev.width==1&&prev.height==1)||level.width!=std::max(1,prev.width/2)||
                       level.height!=std::max(1,prev.height/2))return false;
                }
                if(i&&(m>=layers[0].size()||level.width!=layers[0][m].width||level.height!=layers[0][m].height))return false;
                layers[i].push_back(std::move(level));
            }
            if(layers[i].back().width!=1||layers[i].back().height!=1||
               layers[i].size()!=layers[0].size())return false;
        }
        auto assets=std::make_shared<TerrainControlPbrAssets>();
        auto generation=std::make_shared<Generation>();
        generation->device=&device;generation->fence=device.gpuSubmissionFence();
        assets->retain=generation;
        assets->markUsed=[token=std::weak_ptr<Generation>(generation)](gfx::Device& d,uint64_t f){
            auto state=token.lock();
            if(!state||state->device!=&d||!d.gpuHealthy()||!f||f!=d.gpuSubmissionFence())return false;
            state->fence=std::max(state->fence,f);return true;
        };
        assets->repeatSamplingCertified=assets->macroHeightBlendLinearCertified=true;
        std::vector<TerrainMacroImportSource> receipts;
        for(uint32_t i=0;i<files.size();++i){
            const auto& first=layers[i].front();
            assets->resolved.push_back({files[i].materialAsset,{i,i,i}});
            auto& src=receipts.emplace_back();
            src.materialPublication=assets;src.material=assets->resolved.back();src.domainKey=files[i].domainKey;
            src.profile=files[i].profile;src.displacementMetres=files[i].displacementMetres;
            src.normalWidth=uint32_t(first.width);src.normalHeight=uint32_t(first.height);src.normalRgba=first.channels[1];
            src.normalSourceCertified=src.heightSourceCertified=src.explicitHeightMatchesTerrain=true;
            for(const auto& level:layers[i])
                src.heightMips.push_back({uint32_t(level.width),uint32_t(level.height),level.channels[2]});
        }
        auto budget=device.acquireGpuAllocationBudget();
        if(!budget||!budget->reserve(bytes))return false;
        bytes_=bytes;budget_=std::move(budget);generation_=std::move(generation);
        gfx::TextureDesc desc{};
        desc.width=layers[0][0].width;desc.height=layers[0][0].height;
        desc.mipLevels=int(layers[0].size());desc.arrayLayers=int(layers.size());
        desc.dimension=gfx::TextureDimension::Texture2DArray;desc.repeat=true;
        const std::array formats{srgbBase?gfx::PixelFormat::RGBA8_sRGB:gfx::PixelFormat::RGBA8,
                                 gfx::PixelFormat::RGBA8,gfx::PixelFormat::R8};
        for(size_t c=0;c<3;++c){
            desc.format=formats[c];handles_[c]=device.createTexture(desc);
            if(!handles_[c].valid())return false;
            for(size_t i=0;i<layers.size();++i)for(size_t m=0;m<layers[i].size();++m){
                const auto& level=layers[i][m];gfx::TextureUploadDesc upload{};
                upload.arrayLayer=int(i);upload.mipLevel=int(m);upload.width=level.width;upload.height=level.height;
                upload.rowPitchBytes=level.width*(c==2?1:4);upload.slicePitchBytes=upload.rowPitchBytes*level.height;
                upload.data=level.channels[c]->data();
                if(!device.updateTextureRegion(handles_[c],upload))return false;
            }
        }
        assets->arrays={handles_[0],handles_[1],handles_[2]};
        material_=std::move(assets);sources_=std::move(receipts);return true;
    }

    // Call after dropping published views/plans, also after a partial upload.
    bool shutdown(gfx::Device& d,bool allowIdle=false){
        if(!generation_)return true;
        if(generation_->device!=&d||(material_&&(material_.use_count()!=long(1+sources_.size())||
           generation_.use_count()!=2)))return false;
        if(generation_->fence>d.gpuCompletedFence()&&(!allowIdle||!d.waitForResourceIdle()))return false;
        for(auto& h:handles_){if(h.valid())d.destroyTexture(h);h={};}
        budget_->retire(bytes_,0);bytes_=0;budget_.reset();
        sources_.clear();material_.reset();generation_.reset();return true;
    }
private:
    std::shared_ptr<Generation> generation_;
    std::shared_ptr<gfx::GpuAllocationBudget> budget_;
    std::shared_ptr<const TerrainControlPbrAssets> material_;
    std::vector<TerrainMacroImportSource> sources_;
    std::array<gfx::TextureHandle,3> handles_{};
    size_t bytes_=0;
};
}
