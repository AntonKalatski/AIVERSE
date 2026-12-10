#pragma once
#include "Bvh.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::spatial {

// Persistent (incremental) sweep and prune (SPATIUM stage 44), the classic
// endpoint-list variant: every axis keeps a sorted list of min/max endpoints
// across frames. A commit re-sorts each list with insertion sort; with
// temporal coherence that is close to O(n + swaps). Each swap of a min past
// a max changes the overlap state of exactly one pair on that axis: a min
// moving below a max starts an overlap (the pair is added if the two boxes
// overlap on every axis), a max moving below a min ends it (the pair is
// removed). The pair set is persistent and ordered, so pairs() is sorted
// (smaller id, larger id) and identical to SweepAndPrune / brute force for
// inclusive integer AABBs. began()/ended() are the per-commit differences,
// identical to PairEvents::update fed with the same pair lists (a pair that
// ends and begins again inside one commit produces no event).
//
// Endpoint order is total: (value, min before max, handle), so touching
// boxes (a.max == b.min) overlap. Inserted boxes start "beyond everything"
// (their endpoints are appended) and sort into place with ordinary swaps.
// Erase removes the endpoints and reports the box's pairs as ended.
template<std::size_t N,class Id=uint64_t>
class IncrementalSap {
public:
    using Bounds=typename lib::algorithms::SpatialGrid<N,Id>::Bounds;
    using Entry=lib::algorithms::BvhEntry<N,Id>;
    using Pair=std::pair<Id,Id>;
    struct Stats {
        std::size_t swaps=0;          // endpoint swaps (all axes)
        std::size_t overlapTests=0;   // full box tests on min-past-max swaps
        std::size_t pairAdds=0,pairRemoves=0;
        std::size_t inserted=0,erased=0,moved=0;
    };

    // Stage changes; nothing is visible until commit().
    void insert(const Id& id,const Bounds& b){
        validate(b);
        if(byId_.contains(id)&&!pendingErase_.contains(id))throw std::invalid_argument("duplicate sap id");
        if(!pendingInsert_.emplace(id,b).second)throw std::invalid_argument("duplicate sap id");
    }
    void move(const Id& id,const Bounds& b){
        validate(b);
        if(auto it=pendingInsert_.find(id);it!=pendingInsert_.end()){it->second=b;return;}
        if(!byId_.contains(id)||pendingErase_.contains(id))throw std::invalid_argument("unknown sap id");
        pendingMove_[id]=b;
    }
    bool erase(const Id& id){
        if(pendingInsert_.erase(id))return true;
        if(!byId_.contains(id)||pendingErase_.contains(id))return false;
        pendingErase_.insert(id);pendingMove_.erase(id);
        return true;
    }
    // Replace the whole entry set (unique ids): erases missing ids, inserts
    // new ones, moves the rest, then commits.
    void update(std::span<const Entry> entries){
        std::map<Id,Bounds> next;
        for(const auto& e:entries){validate(e.bounds);if(!next.emplace(e.id,e.bounds).second)throw std::invalid_argument("duplicate sap id");}
        pendingInsert_.clear();pendingMove_.clear();pendingErase_.clear();
        for(const auto& [id,h]:byId_)if(!next.contains(id))pendingErase_.insert(id);
        for(const auto& [id,b]:next){
            if(byId_.contains(id))pendingMove_[id]=b;
            else pendingInsert_.emplace(id,b);
        }
        commit();
    }

    void commit(){
        const Stats before=stats_;
        touched_.clear();
        // 1. Erase: drop pairs, mark endpoints dead, free handles.
        if(!pendingErase_.empty()){
            std::vector<uint8_t> dead(ids_.size(),0);
            for(const Id& id:pendingErase_)dead[byId_.at(id)]=1;
            for(auto it=pairs_.begin();it!=pairs_.end();){
                const bool gone=dead[byId_.at(it->first)]||dead[byId_.at(it->second)];
                if(gone){touch(*it,true);it=pairs_.erase(it);++stats_.pairRemoves;}else ++it;
            }
            for(const Id& id:pendingErase_){
                const uint32_t h=byId_.at(id);
                byId_.erase(id);alive_[h]=0;free_.push_back(h);
                ++stats_.erased;
            }
            for(auto& axis:axes_)
                axis.erase(std::remove_if(axis.begin(),axis.end(),[&](const Endpoint& e){return dead[e.handle()]!=0;}),axis.end());
            std::sort(free_.begin(),free_.end(),std::greater<uint32_t>());
        }
        // 2. Move: update stored bounds and endpoint values in place.
        for(const auto& [id,b]:pendingMove_){bounds_[byId_.at(id)]=b;++stats_.moved;}
        if(!pendingMove_.empty())
            for(std::size_t k=0;k<N;++k)for(auto& e:axes_[k])e.value=e.isMax()?bounds_[e.handle()].max[k]:bounds_[e.handle()].min[k];
        // 3. Insert: allocate handles (lowest free first), append endpoints.
        for(const auto& [id,b]:pendingInsert_){
            uint32_t h;
            if(!free_.empty()){h=free_.back();free_.pop_back();}
            else{
                if(ids_.size()>=std::size_t(std::numeric_limits<uint32_t>::max()>>1))throw std::invalid_argument("too many sap entries");
                h=uint32_t(ids_.size());ids_.emplace_back();bounds_.emplace_back();alive_.push_back(0);
            }
            ids_[h]=id;bounds_[h]=b;alive_[h]=1;byId_.emplace(id,h);
            for(std::size_t k=0;k<N;++k){
                axes_[k].push_back(Endpoint{b.min[k],h<<1});
                axes_[k].push_back(Endpoint{b.max[k],(h<<1)|1u});
            }
            ++stats_.inserted;
        }
        pendingInsert_.clear();pendingMove_.clear();pendingErase_.clear();
        // 4. Insertion sort every axis, updating the pair set on swaps.
        for(std::size_t k=0;k<N;++k)sortAxis(k);
        // 5. Publish.
        pairList_.assign(pairs_.begin(),pairs_.end());
        began_.clear();ended_.clear();
        for(const auto& [p,was]:touched_){
            const bool now=pairs_.contains(p);
            if(now&&!was)began_.push_back(p);
            else if(!now&&was)ended_.push_back(p);
        }
        last_.swaps=stats_.swaps-before.swaps;
        last_.overlapTests=stats_.overlapTests-before.overlapTests;
        last_.pairAdds=stats_.pairAdds-before.pairAdds;
        last_.pairRemoves=stats_.pairRemoves-before.pairRemoves;
        last_.inserted=stats_.inserted-before.inserted;
        last_.erased=stats_.erased-before.erased;
        last_.moved=stats_.moved-before.moved;
    }

    const std::vector<Pair>& pairs()const noexcept{return pairList_;}
    const std::vector<Pair>& began()const noexcept{return began_;}
    const std::vector<Pair>& ended()const noexcept{return ended_;}
    const Stats& stats()const noexcept{return stats_;}        // cumulative
    const Stats& lastCommit()const noexcept{return last_;}    // last commit only
    std::size_t size()const noexcept{return byId_.size();}
    bool contains(const Id& id)const{return byId_.contains(id);}
    const Bounds* boundsOf(const Id& id)const{auto it=byId_.find(id);return it==byId_.end()?nullptr:&bounds_[it->second];}

private:
    struct Endpoint {
        int64_t value=0;uint32_t code=0;   // code = handle<<1 | isMax
        uint32_t handle()const noexcept{return code>>1;}
        bool isMax()const noexcept{return code&1u;}
    };
    static bool less(const Endpoint& a,const Endpoint& b) noexcept {
        if(a.value!=b.value)return a.value<b.value;
        if(a.isMax()!=b.isMax())return !a.isMax();
        return a.handle()<b.handle();
    }
    static void validate(const Bounds& b){
        for(std::size_t k=0;k<N;++k)if(b.min[k]>b.max[k])throw std::invalid_argument("invalid sap bounds");
    }
    static bool overlap(const Bounds& a,const Bounds& b) noexcept {
        for(std::size_t k=0;k<N;++k)if(a.max[k]<b.min[k]||b.max[k]<a.min[k])return false;
        return true;
    }
    Pair makePair(uint32_t a,uint32_t b)const{
        Id x=ids_[a],y=ids_[b];
        if(y<x)std::swap(x,y);
        return {x,y};
    }
    void touch(const Pair& p,bool wasOverlapping){touched_.emplace(p,wasOverlapping);}
    void sortAxis(std::size_t k){
        auto& list=axes_[k];
        for(std::size_t i=1;i<list.size();++i){
            const Endpoint v=list[i];
            std::size_t j=i;
            while(j>0&&less(v,list[j-1])){
                const Endpoint& f=list[j-1];
                ++stats_.swaps;
                if(v.handle()!=f.handle()){
                    if(!v.isMax()&&f.isMax()){
                        // v's min moves below f's max: overlap may begin.
                        ++stats_.overlapTests;
                        if(overlap(bounds_[v.handle()],bounds_[f.handle()])){
                            const Pair p=makePair(v.handle(),f.handle());
                            if(!pairs_.contains(p)){touch(p,false);pairs_.insert(p);++stats_.pairAdds;}
                        }
                    }else if(v.isMax()&&!f.isMax()){
                        // v's max moves below f's min: overlap ends.
                        const Pair p=makePair(v.handle(),f.handle());
                        if(auto it=pairs_.find(p);it!=pairs_.end()){touch(p,true);pairs_.erase(it);++stats_.pairRemoves;}
                    }
                }
                list[j]=list[j-1];--j;
            }
            list[j]=v;
        }
    }

    std::array<std::vector<Endpoint>,N> axes_{};
    std::vector<Id> ids_;
    std::vector<Bounds> bounds_;
    std::vector<uint8_t> alive_;
    std::vector<uint32_t> free_;
    std::map<Id,uint32_t> byId_;
    std::set<Pair> pairs_;
    std::map<Pair,bool> touched_;   // first known state this commit
    std::map<Id,Bounds> pendingInsert_,pendingMove_;
    std::set<Id> pendingErase_;
    std::vector<Pair> pairList_,began_,ended_;
    Stats stats_{},last_{};
};

} // namespace aiverse::spatial
