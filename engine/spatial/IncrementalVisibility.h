#pragma once
#include "Bvh.h"
#include <algorithm>
#include <functional>
#include <iterator>
#include <vector>

namespace aiverse::lib::algorithms {

// Moving-camera visibility over a Bvh (SPATIUM stage 40g). Keeps the sorted
// visible ID set of the last region. While the caller-supplied tree revision
// is unchanged, the next frame only walks subtrees whose classification
// differs between the old and the new region (Bvh::visitVisibilityDelta).
// A new revision (rebuild/refit/insert) or a cold start runs a full
// visitVisible and diffs against the stored set. entered()/exited() are
// sorted by ID; visible() equals a fresh full evaluation in both routes.
template<std::size_t N,class Id=uint64_t,std::size_t Width=2>
class IncrementalVisibility {
public:
    using Tree=Bvh<N,Id,Width>;
    using Bounds=typename Tree::Bounds;
    using Classifier=std::function<RegionClass(const Bounds&)>;
    struct Stats {bool incremental=false;size_t entered=0,exited=0;};
private:
    Classifier last_;
    uint64_t revision_=0;
    bool warm_=false;
    std::vector<Id> visible_,entered_,exited_,scratch_;
public:
    void invalidate() noexcept {warm_=false;}
    const std::vector<Id>& visible()const noexcept{return visible_;}
    const std::vector<Id>& entered()const noexcept{return entered_;}
    const std::vector<Id>& exited()const noexcept{return exited_;}
    Stats update(const Tree& tree,uint64_t treeRevision,Classifier region){
        Stats st;
        entered_.clear();exited_.clear();
        if(warm_&&treeRevision==revision_){
            st.incremental=true;
            tree.visitVisibilityDelta(last_,region,[&](const Id& id,bool in){(in?entered_:exited_).push_back(id);});
            std::sort(entered_.begin(),entered_.end());
            std::sort(exited_.begin(),exited_.end());
            scratch_.clear();
            std::set_difference(visible_.begin(),visible_.end(),exited_.begin(),exited_.end(),std::back_inserter(scratch_));
            visible_.clear();
            std::merge(scratch_.begin(),scratch_.end(),entered_.begin(),entered_.end(),std::back_inserter(visible_));
        }else{
            scratch_.clear();
            tree.visitVisible(region,[&](const Id& id){scratch_.push_back(id);});
            std::sort(scratch_.begin(),scratch_.end());
            std::set_difference(scratch_.begin(),scratch_.end(),visible_.begin(),visible_.end(),std::back_inserter(entered_));
            std::set_difference(visible_.begin(),visible_.end(),scratch_.begin(),scratch_.end(),std::back_inserter(exited_));
            visible_.swap(scratch_);
        }
        last_=std::move(region);revision_=treeRevision;warm_=true;
        st.entered=entered_.size();st.exited=exited_.size();
        return st;
    }
};

} // namespace aiverse::lib::algorithms
