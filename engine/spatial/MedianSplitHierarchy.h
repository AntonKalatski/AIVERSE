#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace aiverse::spatial {

// Shared top-down median-split hierarchy builder (object-median BVH).
// The owner keeps its node/item layout (GPU ABIs included); SPATIUM owns the
// recursion, the median partition and the node numbering: nodes are created
// in preorder (a node before its children, left subtree first) and split at
// first + count/2. How the middle is found is part of the result, so the
// owner names it: StableSort (stable_sort), Sort (sort; the comparator must
// be a total order) or NthElement (nth_element; positions inside each half
// follow the standard library's algorithm, exactly as before).
//
// Ops:
//   uint32_t open(uint32_t first,uint32_t count,uint32_t depth)  create the node (bounds), return its index
//   bool leaf(uint32_t node,uint32_t first,uint32_t count)      true: make it a leaf (owner fills it)
//   Less less(uint32_t node,uint32_t first,uint32_t count)      comparator for this inner node's split
//   void inner(uint32_t node,uint32_t left,uint32_t right)       children are built
enum class MedianPartition {StableSort,Sort,NthElement};

template<class Item,class Ops>
uint32_t buildMedianSplitHierarchy(std::span<Item> items,MedianPartition partition,Ops& ops){
    const auto build=[&](auto&& self,uint32_t first,uint32_t count,uint32_t depth)->uint32_t{
        const uint32_t node=ops.open(first,count,depth);
        if(ops.leaf(node,first,count))return node;
        const auto less=ops.less(node,first,count);
        const auto begin=items.begin()+first,end=begin+count;
        const uint32_t half=count/2;
        switch(partition){
            case MedianPartition::StableSort:std::stable_sort(begin,end,less);break;
            case MedianPartition::Sort:std::sort(begin,end,less);break;
            case MedianPartition::NthElement:std::nth_element(begin,begin+half,end,less);break;
        }
        const uint32_t left=self(self,first,half,depth+1);
        const uint32_t right=self(self,first+half,count-half,depth+1);
        ops.inner(node,left,right);
        return node;
    };
    return build(build,0,uint32_t(items.size()),0);
}

// Same builder with the four steps given as callables (lambdas capturing the
// owner's arrays), for owners that build inside one function.
template<class Item,class Open,class Leaf,class Less,class Inner>
uint32_t buildMedianSplitHierarchy(std::span<Item> items,MedianPartition partition,
                                   Open&& open,Leaf&& leaf,Less&& less,Inner&& inner){
    struct Callbacks{
        Open& openFn;Leaf& leafFn;Less& lessFn;Inner& innerFn;
        uint32_t open(uint32_t first,uint32_t count,uint32_t depth){return openFn(first,count,depth);}
        bool leaf(uint32_t node,uint32_t first,uint32_t count){return leafFn(node,first,count);}
        auto less(uint32_t node,uint32_t first,uint32_t count){return lessFn(node,first,count);}
        void inner(uint32_t node,uint32_t left,uint32_t right){innerFn(node,left,right);}
    } ops{open,leaf,less,inner};
    return buildMedianSplitHierarchy(items,partition,ops);
}

} // namespace aiverse::spatial
