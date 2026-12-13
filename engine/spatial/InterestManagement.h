#pragma once
#include "ExactIntegerMetric.h"
#include "SortedCellGrid.h"
#include <algorithm>
#include <iterator>
#include <tuple>
#include <vector>

namespace aiverse::lib::algorithms {

// Area-of-interest (network relevance) for N-D integer positions (SPATIUM
// stage 42). Each update rebuilds a SortedCellGrid snapshot of entities,
// queries every observer's radius exactly (128-bit squared distances) and
// diffs against the previous frame. Hysteresis: an entity enters at
// enterRadius and leaves only beyond leaveRadius (>= enterRadius), so
// relevance does not flicker at the boundary. Deterministic: per-observer
// sets and events are sorted by id.
template<std::size_t N,class Id=uint64_t>
class InterestManager {
public:
    using Point=typename SpatialGrid<N,Id>::Point;
    struct Observer {Id id{};Point position{};int64_t enterRadius=0,leaveRadius=0;};
    struct Entity {Id id{};Point position{};};
    struct Event {Id observer{},entity{};bool entered=false;
        friend bool operator<(const Event& a,const Event& b){return std::tie(a.observer,a.entity,a.entered)<std::tie(b.observer,b.entity,b.entered);}};
private:
    int64_t cellSize_;
    std::vector<std::pair<Id,std::vector<Id>>> relevant_; // sorted by observer
    std::vector<Event> events_;
    SortedCellGrid<N,Id> grid_;
    typename SortedCellGrid<N,Id>::Scratch scratch_;
    static spatial::ExactSquaredDistance dist2(const Point& a,const Point& b){
        spatial::ExactSquaredDistance d;
        for(std::size_t i=0;i<N;++i)d.addSquare(spatial::exactAbsDiff(a[i],b[i]));
        return d;
    }
    static constexpr int64_t kLimit=int64_t(1)<<61;
public:
    explicit InterestManager(int64_t cellSize):cellSize_(cellSize){if(cellSize<=0)throw std::invalid_argument("interest cell size");}
    // Entities and observers with unique ids; coordinates within +-2^61.
    void update(std::span<const Observer> observers,std::span<const Entity> entities){
        std::vector<BvhEntry<N,Id>> rows;rows.reserve(entities.size());
        std::vector<std::pair<Id,Point>> byId;byId.reserve(entities.size());
        for(const auto& e:entities){
            for(auto c:e.position)if(c>kLimit||c< -kLimit)throw std::invalid_argument("interest position out of range");
            rows.push_back({e.id,{e.position,e.position}});byId.emplace_back(e.id,e.position);
        }
        std::sort(byId.begin(),byId.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        grid_.build(rows,cellSize_);
        std::vector<std::pair<Id,std::vector<Id>>> next;next.reserve(observers.size());
        std::vector<Id> found;
        for(const auto& o:observers){
            if(o.enterRadius<0||o.leaveRadius<o.enterRadius||o.leaveRadius>kLimit)throw std::invalid_argument("interest radius");
            typename SpatialGrid<N,Id>::Bounds box;
            for(std::size_t i=0;i<N;++i){box.min[i]=o.position[i]-o.leaveRadius;box.max[i]=o.position[i]+o.leaveRadius;}
            grid_.query(box,found,scratch_);
            auto prev=std::lower_bound(relevant_.begin(),relevant_.end(),o.id,[](const auto& r,const Id& x){return r.first<x;});
            const std::vector<Id>* was=prev!=relevant_.end()&&prev->first==o.id?&prev->second:nullptr;
            const auto enter=spatial::ExactSquaredDistance::square(uint64_t(o.enterRadius));
            const auto leave=spatial::ExactSquaredDistance::square(uint64_t(o.leaveRadius));
            std::vector<Id> keep;
            for(const Id& id:found){
                if(id==o.id)continue;
                const auto& pos=std::lower_bound(byId.begin(),byId.end(),id,[](const auto& r,const Id& x){return r.first<x;})->second;
                const auto d=dist2(o.position,pos);
                const bool before=was&&std::binary_search(was->begin(),was->end(),id);
                if(d<=enter||(before&&d<=leave))keep.push_back(id);
            }
            std::sort(keep.begin(),keep.end());
            next.emplace_back(o.id,std::move(keep));
        }
        std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        for(std::size_t i=1;i<next.size();++i)if(next[i-1].first==next[i].first)throw std::invalid_argument("duplicate observer");
        events_.clear();
        auto oldIt=relevant_.begin();
        for(const auto& [id,now]:next){
            while(oldIt!=relevant_.end()&&oldIt->first<id){for(const Id& e:oldIt->second)events_.push_back({oldIt->first,e,false});++oldIt;}
            const std::vector<Id> empty;
            const std::vector<Id>& before=oldIt!=relevant_.end()&&oldIt->first==id?(oldIt++)->second:empty;
            std::vector<Id> diff;
            std::set_difference(now.begin(),now.end(),before.begin(),before.end(),std::back_inserter(diff));
            for(const Id& e:diff)events_.push_back({id,e,true});
            diff.clear();
            std::set_difference(before.begin(),before.end(),now.begin(),now.end(),std::back_inserter(diff));
            for(const Id& e:diff)events_.push_back({id,e,false});
        }
        for(;oldIt!=relevant_.end();++oldIt)for(const Id& e:oldIt->second)events_.push_back({oldIt->first,e,false});
        std::sort(events_.begin(),events_.end());
        relevant_=std::move(next);
    }
    // Sorted relevant entity ids of an observer (empty if unknown).
    const std::vector<Id>& relevant(const Id& observer)const{
        static const std::vector<Id> none;
        auto it=std::lower_bound(relevant_.begin(),relevant_.end(),observer,[](const auto& r,const Id& x){return r.first<x;});
        return it!=relevant_.end()&&it->first==observer?it->second:none;
    }
    const std::vector<Event>& events()const noexcept{return events_;}
};

} // namespace aiverse::lib::algorithms
