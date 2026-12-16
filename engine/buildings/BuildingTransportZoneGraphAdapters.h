#pragma once
// Building-dependent graph snapshots over EXISTING AIVERSE graph APIs.
// They never mutate an ECS road network or a persisted ZoneState.
// Owner supplies physically committed access policy for each edge.
#include "engine/buildings/BuildingGraphChanges.h"
#include "engine/nav/MapGrid.h"
#include "engine/data/Json.h"
#include <engine/strategy/ZoneGraph.h>
#include <engine/mechanics/Railways.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::building {

// Read-only filtered copy of the game's real road graph. A closed building
// gate can disable selected links without destroying source road entities.
// The original RoadGraph::path(World&,...) remains the path solver.
class BuildingRoadGraphView {
public:
    using CanTraverse=std::function<bool(uint16_t,uint16_t)>;
    bool initialize(const game::RoadGraph& source,CanTraverse policy,
                    std::string* error=nullptr){
        if(!policy||source.nodes.size()>UINT16_MAX||
           source.adj.size()!=source.nodes.size()){
            if(error)*error="Road graph topology or policy invalid";
            return false;
        }
        for(const auto& edges:source.adj)
            for(uint16_t target:edges)
                if(size_t(target)>=source.nodes.size()){
                    if(error)*error="Road adjacency references missing node";
                    return false;
                }
        source_=&source;
        policy_=std::move(policy);
        return rebuild(1,error);
    }
    // Only the owning game may update source RoadGraph topology. Rebuild
    // uses current source and committed collision/access state atomically.
    bool rebuild(uint64_t revision,std::string* error=nullptr){
        if(!source_||!policy_||revision==0)return false;
        game::RoadGraph next;
        next.nodes=source_->nodes;
        next.adj.resize(source_->adj.size());
        filteredSamples_.clear();
        for(size_t i=0;i<source_->adj.size();++i)
            for(uint16_t j:source_->adj[i]){
                if(policy_(static_cast<uint16_t>(i),j))next.adj[i].push_back(j);
                else if(filteredSamples_.size()<128)filteredSamples_.emplace_back(uint16_t(i),j);
            }
        sourceLinks_=0;activeLinks_=0;
        for(const auto& row:source_->adj)sourceLinks_+=row.size();
        for(const auto& row:next.adj)activeLinks_+=row.size();
        filtered_=std::move(next);
        revision_=revision;
        if(error)error->clear();
        return true;
    }
    BuildingGraphChangeRouter::Consumer consumer(){
        return [this](const BuildingGraphChange& change){
            return change.sceneId!=0&&change.revision>0&&
                   rebuild(change.revision);
        };
    }
    Json telemetry()const{
        Json j=Json::object();j.set("revision",Json::string(std::to_string(revision_)));
        j.set("nodes",Json::number(int64_t(filtered_.nodes.size())));
        j.set("sourceDirectedLinks",Json::number(int64_t(sourceLinks_)));
        j.set("activeDirectedLinks",Json::number(int64_t(activeLinks_)));
        j.set("filteredDirectedLinks",Json::number(int64_t(sourceLinks_-activeLinks_)));
        Json sample=Json::array();for(const auto& [a,b]:filteredSamples_){Json pair=Json::array();pair.push(Json::number(int64_t(a)));pair.push(Json::number(int64_t(b)));sample.push(std::move(pair));}
        j.set("filteredLinkSample",std::move(sample));return j;
    }
    const game::RoadGraph& graph()const noexcept{return filtered_;}
    uint64_t revision()const noexcept{return revision_;}
private:
    const game::RoadGraph* source_=nullptr; // existing owner retains lifetime
    CanTraverse policy_;
    game::RoadGraph filtered_;
    size_t sourceLinks_=0,activeLinks_=0;
    std::vector<std::pair<uint16_t,uint16_t>> filteredSamples_;
    uint64_t revision_=0;
};

// ZoneGraph is directed and ability-gated. This view only removes door
// edges no longer physically accessible; never grants a new edge or
// modifies permanent ability grants, checkpoints or player ZoneState.
class BuildingZoneGraphView {
public:
    using CanTraverse=std::function<bool(const lib::strategy::ZoneDoor&)>;
    bool initialize(const lib::strategy::ZoneGraph& source,
                    CanTraverse policy,std::string* error=nullptr){
        if(!lib::strategy::valid(source)||!policy){
            if(error)*error="Invalid ZoneGraph or access policy";
            return false;
        }
        source_=&source;policy_=std::move(policy);
        return rebuild(1,error);
    }
    bool rebuild(uint64_t revision,std::string* error=nullptr){
        if(!source_||!policy_||revision==0||
           !lib::strategy::valid(*source_))return false;
        lib::strategy::ZoneGraph next;
        next.zones=source_->zones;
        std::vector<lib::strategy::ZoneDoor> omitted;
        for(const auto& door:source_->doors)
            if(policy_(door))next.doors.push_back(door);
            else if(omitted.size()<128)omitted.push_back(door);
        if(!lib::strategy::valid(next)){
            if(error)*error="Filtered ZoneGraph failed structural validation";
            return false;
        }
        sourceDoors_=source_->doors.size();filteredSamples_=std::move(omitted);
        filtered_=std::move(next);
        revision_=revision;
        if(error)error->clear();
        return true;
    }
    BuildingGraphChangeRouter::Consumer consumer(){
        return [this](const BuildingGraphChange& change){
            return change.sceneId!=0&&change.revision>0&&
                   rebuild(change.revision);
        };
    }
    Json telemetry()const{
        Json j=Json::object();j.set("revision",Json::string(std::to_string(revision_)));
        j.set("zones",Json::number(int64_t(filtered_.zones.size())));
        j.set("sourceDoors",Json::number(int64_t(sourceDoors_)));
        j.set("activeDoors",Json::number(int64_t(filtered_.doors.size())));
        j.set("filteredDoors",Json::number(int64_t(sourceDoors_-filtered_.doors.size())));
        Json sample=Json::array();for(const auto& door:filteredSamples_){Json row=Json::object();row.set("from",Json::number(int64_t(door.from)));row.set("to",Json::number(int64_t(door.to)));row.set("required",Json::number(int64_t(door.required)));sample.push(std::move(row));}
        j.set("filteredDoorSample",std::move(sample));return j;
    }
    const lib::strategy::ZoneGraph& graph()const noexcept{return filtered_;}
    uint64_t revision()const noexcept{return revision_;}
private:
    const lib::strategy::ZoneGraph* source_=nullptr;
    CanTraverse policy_;
    lib::strategy::ZoneGraph filtered_;
    size_t sourceDoors_=0;
    std::vector<lib::strategy::ZoneDoor> filteredSamples_;
    uint64_t revision_=0;
};

// A single domain may have multiple existing owners (road + railway,
// multiple independent transport networks). All must accept a committed
// event before the domain can acknowledge it. Consumers must themselves
// be idempotent, because a rejected later consumer may trigger retry.
inline BuildingGraphChangeRouter::Consumer buildingAllGraphOwners(
    std::vector<BuildingGraphChangeRouter::Consumer> owners){
    return [owners=std::move(owners)](const BuildingGraphChange& change){
        if(owners.empty())return false;
        bool accepted=true;
        for(const auto& owner:owners){
            if(!owner||!owner(change))accepted=false;
        }
        return accepted;
    };
}

// Read-only view of the existing rail owner state. Reservations are not
// building-caused block closures; no geometry or invalidation attribution.
inline Json buildingRailTelemetry(const lib::mechanics::RailNetwork& network,
                                  const lib::mechanics::RailState& state){
    Json out=Json::object(),reservations=Json::array(),waiting=Json::array();
    size_t waitingCount=0;
    for(const auto& [id,train]:state.trains)if(train.waiting){
        ++waitingCount;if(waiting.size()<128)waiting.push(Json::string(std::to_string(id)));
    }
    for(const auto& [block,train]:state.blockOwner){
        if(reservations.size()>=128)break;
        Json row=Json::object();row.set("block",Json::string(std::to_string(block)));
        row.set("train",Json::string(std::to_string(train)));reservations.push(std::move(row));
    }
    out.set("scope",Json::string("rail owner network state"));
    out.set("tick",Json::number(int64_t(state.lastTick)));
    out.set("initialized",Json::fromBool(state.initialized));
    out.set("segments",Json::number(int64_t(network.segments.size())));
    out.set("trains",Json::number(int64_t(state.trains.size())));
    out.set("reservedBlocks",Json::number(int64_t(state.blockOwner.size())));
    out.set("waitingTrains",Json::number(int64_t(waitingCount)));
    out.set("reservationSample",std::move(reservations));
    out.set("waitingTrainSample",std::move(waiting));return out;
}

// The REAL rail owner must validate current route /
// block reservations and accept invalidation before returning true.
// This callback never edits train reservations or bypasses stepRail().
inline BuildingGraphChangeRouter::Consumer buildingRailOwnerInvalidator(
    std::function<bool(const BuildingGraphChange&)> committedRailUpdate){
    return [committedRailUpdate=std::move(committedRailUpdate)](
        const BuildingGraphChange& change){
        return bool(committedRailUpdate)&&committedRailUpdate(change);
    };
}

} // namespace aiverse::building
