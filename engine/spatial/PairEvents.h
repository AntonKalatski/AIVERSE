#pragma once
#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace aiverse::lib::algorithms {

// Persistent overlap-pair cache with begin/end events (SPATIUM stage 42),
// for triggers and sensors. Feed the current sorted unique pair list from
// any SPATIUM broad phase (SweepAndPrune::pairs, Bvh::selfPairs, ...).
// began()/ended() are sorted; O(previous + current) per update.
template<class Id>
class PairEvents {
public:
    using Pair=std::pair<Id,Id>;
private:
    std::vector<Pair> current_,began_,ended_,scratch_;
public:
    // pairs: (a,b) with a<b, any order, duplicates allowed.
    void update(std::vector<Pair> pairs){
        for(auto& p:pairs)if(p.second<p.first)std::swap(p.first,p.second);
        std::sort(pairs.begin(),pairs.end());
        pairs.erase(std::unique(pairs.begin(),pairs.end()),pairs.end());
        began_.clear();ended_.clear();
        std::set_difference(pairs.begin(),pairs.end(),current_.begin(),current_.end(),std::back_inserter(began_));
        std::set_difference(current_.begin(),current_.end(),pairs.begin(),pairs.end(),std::back_inserter(ended_));
        current_.swap(pairs);
    }
    // Drop every pair involving `id` (entity destroyed); they appear in ended().
    void remove(const Id& id){
        began_.clear();ended_.clear();scratch_.clear();
        for(const auto& p:current_)(p.first==id||p.second==id?ended_:scratch_).push_back(p);
        current_.swap(scratch_);
    }
    void clear(){ended_=current_;began_.clear();current_.clear();}
    const std::vector<Pair>& pairs()const noexcept{return current_;}
    const std::vector<Pair>& began()const noexcept{return began_;}
    const std::vector<Pair>& ended()const noexcept{return ended_;}
};

} // namespace aiverse::lib::algorithms
