#pragma once
// CPU asset owner and immutable committed presentation snapshot. The
// render thread never reads mutable ECS or circulation controllers.
#include "engine/buildings/BuildingLiftPresentation.h"
#include "engine/buildings/BuildingMaterialAssets.h"
#include <mutex>
#include <set>
#include <optional>
#include <string>
#include <utility>

namespace aiverse::building {
class BuildingLiftRenderState {
public:
    bool initialize(const BuildingCirculationHost& host,const BuildingStyle& style,
                    const BuildingImageByGuid& resolver,std::string* error=nullptr){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!assets_.platforms.empty()||!assets_.leaves.empty()||authoredFrame_)return false;
        try{
            auto staged=makeBuildingLiftVisualAssets(host,style);
            const int material=style.structure.plate>=0?style.structure.plate:style.shell;
            if(material<0||size_t(material)>=style.materials.size())return false;
            for(auto& [id,model]:staged.platforms){
                (void)id;
                if(!model||!bindBuildingStyleMaterials(*model,{style.materials[size_t(material)]},resolver,error))
                    return false;
            }
            for(auto& [id,leaf]:staged.leaves){
                (void)id;
                if(!leaf.model||!bindBuildingStyleMaterials(*leaf.model,{style.materials[size_t(material)]},resolver,error))
                    return false;
            }
            assets_=std::move(staged);
            return true;
        }catch(const std::exception& e){if(error)*error=e.what();return false;}
    }
    // The existing importer/asset owner supplies one immutable local-space
    // CPU model for each committed authored node, not generated substitutes.
    using AuthoredModels=std::map<std::string,std::unique_ptr<render::Model>>;
    bool initializeAuthored(AuthoredModels models,std::string* error=nullptr){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!assets_.platforms.empty()||!assets_.leaves.empty()||!authoredModels_.empty()||
           !authoredFrame_||models.size()!=authoredFrame_->nodes.size()){
            if(error)*error="Imported lift model inventory differs from committed nodes";return false;
        }
        for(const auto& n:authoredFrame_->nodes){
            const auto it=models.find(n.id);
            if(it==models.end()||!it->second){
                if(error)*error="Missing imported lift model: "+n.id;return false;
            }
        }
        authoredModels_=std::move(models);
        if(error)error->clear();return true;
    }
    bool publishAuthored(BuildingLiftAuthoredFrame frame){
        if(!frame.revision||frame.nodes.empty()||frame.nodes.size()>82)return false;
        std::set<std::string> ids;
        for(const auto& n:frame.nodes)
            if(n.id.empty()||!ids.insert(n.id).second||
               !std::isfinite(n.openFraction)||n.openFraction<0.f||n.openFraction>1.f)return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(!assets_.platforms.empty()||!assets_.leaves.empty()||
           (authoredFrame_&&frame.revision<authoredFrame_->revision))return false;
        if(!authoredModels_.empty()){
            if(ids.size()!=authoredModels_.size())return false;
            for(const auto& id:ids)if(!authoredModels_.contains(id))return false;
        }
        authoredFrame_=std::move(frame);return true;
    }
    // World restore may legitimately rewind revision after GPU retirement.
    void resetAuthoredTimeline(){
        std::lock_guard<std::mutex> lock(mutex_);
        if(authoredModels_.empty())authoredFrame_.reset();
    }
    bool publish(BuildingLiftPresentationFrame frame){
        if(!frame.valid)return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(authoredFrame_)return false;
        frame_=std::move(frame);return true;
    }
    template<class Callback> bool forEachCpuModel(Callback&& callback){
        std::lock_guard<std::mutex> lock(mutex_);
        for(auto& [id,model]:authoredModels_){(void)id;if(!model||!callback(*model))return false;}
        for(auto& [id,model]:assets_.platforms){(void)id;if(!model||!callback(*model))return false;}
        for(auto& [id,leaf]:assets_.leaves){(void)id;if(!leaf.model||!callback(*leaf.model))return false;}
        return true;
    }
    // Stable string identities are in a separate renderer identity class
    // from normal aperture sockets. Geometry remains at local origin.
    template<class Callback> bool submit(Callback&& callback)const{
        std::lock_guard<std::mutex> lock(mutex_);
        if(authoredFrame_){
            if(authoredModels_.size()!=authoredFrame_->nodes.size())return false;
            for(const auto& n:authoredFrame_->nodes){
                const auto it=authoredModels_.find(n.id);
                if(it==authoredModels_.end()||!it->second||
                   !callback(*it->second,"authored-lift/"+n.id,n.translationFixed,0))return false;
            }
            return true;
        }
        if(!frame_.valid)return false;
        for(const auto& pose:frame_.platforms){
            auto it=assets_.platforms.find(pose.feature);
            if(it==assets_.platforms.end()||!it->second||
               !callback(*it->second,"lift-platform/"+std::to_string(pose.feature),
                         pose.worldPosition,pose.yaw))return false;
        }
        for(const auto& pose:frame_.doorLeaves){
            auto it=assets_.leaves.find(pose.key.feature);
            if(it==assets_.leaves.end()||!it->second.model||
               !callback(*it->second.model,"lift-door/"+std::to_string(pose.key.feature)+"/"+
                         std::to_string(pose.key.floor)+(pose.left?"/left":"/right"),
                         pose.worldPosition,pose.yaw))return false;
        }
        return true;
    }
    // Host must retire every GPU lease first; keep frame if only graphics
    // is retired so it can be re-uploaded without reading mutable ECS.
    void clearAssets(){
        std::lock_guard<std::mutex> lock(mutex_);assets_={};authoredModels_.clear();
    }
    void clear(){
        std::lock_guard<std::mutex> lock(mutex_);assets_={};frame_={};authoredModels_.clear();authoredFrame_.reset();
    }
private:
    mutable std::mutex mutex_;
    BuildingLiftVisualAssets assets_;
    BuildingLiftPresentationFrame frame_;
    AuthoredModels authoredModels_;
    std::optional<BuildingLiftAuthoredFrame> authoredFrame_;
};
}
