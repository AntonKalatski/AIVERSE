#pragma once
#include "Spatial.h"
#include <algorithm>
#include <limits>
#include <unordered_map>
#include <vector>

namespace aiverse::lib::algorithms {

// Incremental AABB tree for many moving objects (Box2D-style): leaves store
// "fat" bounds (tight bounds grown by a margin) so small moves do not touch
// the tree; inserts pick the sibling with the lowest integer perimeter cost
// and height-balance by rotations. Integer-only and order-deterministic: the
// structure depends only on the sequence of operations, never on hashing or
// timing. Queries return sorted unique IDs.
template<std::size_t N,class Id=uint64_t>
class DynamicAabbTree {
public:
    using Bounds=typename SpatialGrid<N,Id>::Bounds;
    using Point=typename SpatialGrid<N,Id>::Point;
    explicit DynamicAabbTree(int64_t margin=0):margin_(margin){
        if(margin<0)throw std::invalid_argument("negative dynamic tree margin");
    }
    void insert(Id id,const Bounds& tight){
        validate(tight);
        if(leaves_.contains(id))throw std::invalid_argument("duplicate dynamic tree id");
        const int32_t leaf=allocate();
        nodes_[size_t(leaf)].bounds=fatten(tight);nodes_[size_t(leaf)].id=id;nodes_[size_t(leaf)].height=0;
        leaves_.emplace(id,leaf);
        insertLeaf(leaf);
    }
    bool remove(Id id){
        const auto it=leaves_.find(id);
        if(it==leaves_.end())return false;
        removeLeaf(it->second);release(it->second);leaves_.erase(it);
        return true;
    }
    // Returns true when the leaf was reinserted (tight bounds left the fat
    // bounds); otherwise only the stored tight bounds are unchanged.
    bool move(Id id,const Bounds& tight){
        validate(tight);
        const auto it=leaves_.find(id);
        if(it==leaves_.end())throw std::invalid_argument("unknown dynamic tree id");
        auto& node=nodes_[size_t(it->second)];
        if(contains(node.bounds,tight))return false;
        removeLeaf(it->second);
        nodes_[size_t(it->second)].bounds=fatten(tight);
        insertLeaf(it->second);
        return true;
    }
    bool contains(Id id)const{return leaves_.contains(id);}
    const Bounds& fatBounds(Id id)const{return nodes_[size_t(leaves_.at(id))].bounds;}
    std::size_t size()const noexcept{return leaves_.size();}
    int32_t height()const noexcept{return root_<0?0:nodes_[size_t(root_)].height;}

    // Candidates whose fat bounds overlap b (broad phase): visitor order is
    // tree-dependent. query() sorts.
    template<class Visitor>
    void visitOverlapping(const Bounds& b,Visitor&& visitor)const{
        validate(b);
        if(root_<0)return;
        std::vector<int32_t> stack{root_};
        while(!stack.empty()){
            const auto& n=nodes_[size_t(stack.back())];stack.pop_back();
            if(!overlap(n.bounds,b))continue;
            if(n.left<0)visitor(n.id);
            else{stack.push_back(n.left);stack.push_back(n.right);}
        }
    }
    void query(const Bounds& b,std::vector<Id>& out)const{
        out.clear();
        visitOverlapping(b,[&](Id id){out.push_back(id);});
        std::sort(out.begin(),out.end());
    }
    // Structural self-check for tests: parent links, heights, enclosure.
    // Rotations keep the tree shallow but do not promise strict AVL balance.
    bool validateStructure()const{
        if(root_<0)return leaves_.empty();
        if(nodes_[size_t(root_)].parent!=-1)return false;
        std::size_t leafCount=0;
        std::vector<int32_t> stack{root_};
        while(!stack.empty()){
            const auto i=stack.back();stack.pop_back();
            const auto& n=nodes_[size_t(i)];
            if(n.left<0){
                if(n.height!=0||n.right>=0)return false;
                const auto it=leaves_.find(n.id);
                if(it==leaves_.end()||it->second!=i)return false;
                ++leafCount;continue;
            }
            const auto& l=nodes_[size_t(n.left)];const auto& r=nodes_[size_t(n.right)];
            if(l.parent!=i||r.parent!=i)return false;
            if(n.height!=1+std::max(l.height,r.height))return false;
            if(!contains(n.bounds,l.bounds)||!contains(n.bounds,r.bounds))return false;
            stack.push_back(n.left);stack.push_back(n.right);
        }
        return leafCount==leaves_.size();
    }
private:
    struct Node {Bounds bounds{};Id id{};int32_t parent=-1,left=-1,right=-1,height=0;};
    static void validate(const Bounds& b){for(std::size_t i=0;i<N;++i)if(b.min[i]>b.max[i])throw std::invalid_argument("invalid dynamic tree bounds");}
    static bool overlap(const Bounds& a,const Bounds& b){
        for(std::size_t i=0;i<N;++i)if(a.max[i]<b.min[i]||b.max[i]<a.min[i])return false;
        return true;
    }
    static bool contains(const Bounds& outer,const Bounds& inner){
        for(std::size_t i=0;i<N;++i)if(inner.min[i]<outer.min[i]||inner.max[i]>outer.max[i])return false;
        return true;
    }
    static Bounds merge(Bounds a,const Bounds& b){
        for(std::size_t i=0;i<N;++i){a.min[i]=std::min(a.min[i],b.min[i]);a.max[i]=std::max(a.max[i],b.max[i]);}
        return a;
    }
    static uint64_t add(uint64_t a,uint64_t b){return a>std::numeric_limits<uint64_t>::max()-b?std::numeric_limits<uint64_t>::max():a+b;}
    // Perimeter-like integer cost (sum of extents), saturating.
    static uint64_t cost(const Bounds& b){
        uint64_t c=0;
        for(std::size_t i=0;i<N;++i)c=add(c,uint64_t(b.max[i])-uint64_t(b.min[i]));
        return c;
    }
    Bounds fatten(Bounds b)const{
        constexpr auto lo=std::numeric_limits<int64_t>::min(),hi=std::numeric_limits<int64_t>::max();
        for(std::size_t i=0;i<N;++i){
            b.min[i]=b.min[i]<lo+margin_?lo:b.min[i]-margin_;
            b.max[i]=b.max[i]>hi-margin_?hi:b.max[i]+margin_;
        }
        return b;
    }
    int32_t allocate(){
        if(!free_.empty()){const auto i=free_.back();free_.pop_back();nodes_[size_t(i)]=Node{};return i;}
        if(nodes_.size()>=std::size_t(std::numeric_limits<int32_t>::max()))throw std::length_error("dynamic tree full");
        nodes_.emplace_back();return int32_t(nodes_.size()-1);
    }
    void release(int32_t i){nodes_[size_t(i)]=Node{};free_.push_back(i);}
    Node& at(int32_t i){return nodes_[size_t(i)];}
    void insertLeaf(int32_t leaf){
        if(root_<0){root_=leaf;at(leaf).parent=-1;return;}
        const Bounds leafBounds=at(leaf).bounds;
        int32_t index=root_;
        while(at(index).left>=0){
            const auto& n=at(index);
            const uint64_t area=cost(n.bounds);
            const uint64_t combined=cost(merge(n.bounds,leafBounds));
            const uint64_t here=add(combined,combined);
            const uint64_t inherit=add(combined-area,combined-area);
            auto descend=[&](int32_t child){
                const auto& c=at(child);
                const uint64_t merged=cost(merge(leafBounds,c.bounds));
                return add(c.left<0?merged:merged-cost(c.bounds),inherit);
            };
            const uint64_t left=descend(n.left),right=descend(n.right);
            if(here<left&&here<right)break;
            index=left<right?n.left:n.right;
        }
        const int32_t sibling=index;
        const int32_t oldParent=at(sibling).parent;
        const int32_t parent=allocate();
        at(parent).parent=oldParent;
        at(parent).bounds=merge(leafBounds,at(sibling).bounds);
        at(parent).height=at(sibling).height+1;
        if(oldParent>=0){
            if(at(oldParent).left==sibling)at(oldParent).left=parent;else at(oldParent).right=parent;
        }else root_=parent;
        at(parent).left=sibling;at(parent).right=leaf;
        at(sibling).parent=parent;at(leaf).parent=parent;
        refitUpward(at(leaf).parent);
    }
    void removeLeaf(int32_t leaf){
        if(leaf==root_){root_=-1;return;}
        const int32_t parent=at(leaf).parent,grand=at(parent).parent;
        const int32_t sibling=at(parent).left==leaf?at(parent).right:at(parent).left;
        if(grand>=0){
            if(at(grand).left==parent)at(grand).left=sibling;else at(grand).right=sibling;
            at(sibling).parent=grand;
            release(parent);
            refitUpward(grand);
        }else{
            root_=sibling;at(sibling).parent=-1;release(parent);
        }
        at(leaf).parent=-1;
    }
    void refitUpward(int32_t index){
        while(index>=0){
            index=balance(index);
            auto& n=at(index);
            n.height=1+std::max(at(n.left).height,at(n.right).height);
            n.bounds=merge(at(n.left).bounds,at(n.right).bounds);
            index=n.parent;
        }
    }
    // AVL-style single rotation; returns the new subtree root.
    int32_t balance(int32_t iA){
        if(at(iA).left<0||at(iA).height<2)return iA;
        const int32_t iB=at(iA).left,iC=at(iA).right;
        const int32_t delta=at(iC).height-at(iB).height;
        auto replaceInParent=[&](int32_t oldChild,int32_t newChild){
            const int32_t p=at(newChild).parent;
            if(p>=0){if(at(p).left==oldChild)at(p).left=newChild;else at(p).right=newChild;}
            else root_=newChild;
        };
        if(delta>1){
            const int32_t iF=at(iC).left,iG=at(iC).right;
            at(iC).left=iA;at(iC).parent=at(iA).parent;at(iA).parent=iC;
            replaceInParent(iA,iC);
            if(at(iF).height>at(iG).height){
                at(iC).right=iF;at(iA).right=iG;at(iG).parent=iA;
                at(iA).bounds=merge(at(iB).bounds,at(iG).bounds);at(iC).bounds=merge(at(iA).bounds,at(iF).bounds);
                at(iA).height=1+std::max(at(iB).height,at(iG).height);at(iC).height=1+std::max(at(iA).height,at(iF).height);
            }else{
                at(iC).right=iG;at(iA).right=iF;at(iF).parent=iA;
                at(iA).bounds=merge(at(iB).bounds,at(iF).bounds);at(iC).bounds=merge(at(iA).bounds,at(iG).bounds);
                at(iA).height=1+std::max(at(iB).height,at(iF).height);at(iC).height=1+std::max(at(iA).height,at(iG).height);
            }
            return iC;
        }
        if(delta<-1){
            const int32_t iD=at(iB).left,iE=at(iB).right;
            at(iB).left=iA;at(iB).parent=at(iA).parent;at(iA).parent=iB;
            replaceInParent(iA,iB);
            if(at(iD).height>at(iE).height){
                at(iB).right=iD;at(iA).left=iE;at(iE).parent=iA;
                at(iA).bounds=merge(at(iC).bounds,at(iE).bounds);at(iB).bounds=merge(at(iA).bounds,at(iD).bounds);
                at(iA).height=1+std::max(at(iC).height,at(iE).height);at(iB).height=1+std::max(at(iA).height,at(iD).height);
            }else{
                at(iB).right=iE;at(iA).left=iD;at(iD).parent=iA;
                at(iA).bounds=merge(at(iC).bounds,at(iD).bounds);at(iB).bounds=merge(at(iA).bounds,at(iE).bounds);
                at(iA).height=1+std::max(at(iC).height,at(iD).height);at(iB).height=1+std::max(at(iA).height,at(iE).height);
            }
            return iB;
        }
        return iA;
    }
    int64_t margin_=0;
    std::vector<Node> nodes_;
    std::vector<int32_t> free_;
    std::unordered_map<Id,int32_t> leaves_;
    int32_t root_=-1;
};

} // namespace aiverse::lib::algorithms
