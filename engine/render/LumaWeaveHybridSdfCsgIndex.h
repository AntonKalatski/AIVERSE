#pragma once
#include "LumaWeaveHybridSdfCsgCull.h"
#include "engine/spatial/MedianSplitHierarchy.h"
#include <cstdint>
#include <span>
namespace aiverse::render::hybrid {
class SdfCsgIndex {
 struct Node {SdfVec3 lo,hi;size_t begin,end,left{},right{};};
 struct Entry {SdfVec3 lo,hi;size_t index;};
 SdfVolumeSnapshot source_;
 std::vector<Entry> entries_;
 std::vector<Node> nodes_;
 std::vector<size_t> always_;
 bool ready_{};
 // SPATIUM median-split hierarchy: <=8 entries per leaf, longest-axis split
 // on the entry bounds minimum (nth_element).
 void buildHierarchy(){
  spatial::buildMedianSplitHierarchy(std::span<Entry>(entries_),spatial::MedianPartition::NthElement,
   [&](uint32_t first,uint32_t count,uint32_t){
    const size_t begin=first,end=size_t(first)+count;
    Node n{entries_[begin].lo,entries_[begin].hi,begin,end};
    for(size_t i=begin+1;i<end;++i){
     auto e=entries_[i];
     n.lo={std::min(n.lo.x,e.lo.x),std::min(n.lo.y,e.lo.y),std::min(n.lo.z,e.lo.z)};
     n.hi={std::max(n.hi.x,e.hi.x),std::max(n.hi.y,e.hi.y),std::max(n.hi.z,e.hi.z)};
    }
    size_t id=nodes_.size();nodes_.push_back(n);return uint32_t(id);
   },
   [](uint32_t,uint32_t,uint32_t count){return count<=8;},
   [&](uint32_t id,uint32_t,uint32_t){
    const auto& n=nodes_[id];auto d=n.hi-n.lo;unsigned axis=d.x>=d.y&&d.x>=d.z?0:d.y>=d.z?1:2;
    return [axis](const Entry& a,const Entry& b){
     auto key=[axis](const Entry& e){return axis==0?e.lo.x:axis==1?e.lo.y:e.lo.z;};
     return key(a)<key(b);
    };
   },
   [&](uint32_t id,uint32_t l,uint32_t r){nodes_[id].left=l;nodes_[id].right=r;});
 }
public:
 // Normalized surface-area proxy; lower is better for comparable topology.
 double qualityCost()const{
  if(nodes_.empty())return 0;
  auto area=[](const Node& n){auto d=n.hi-n.lo;return 2*(d.x*d.y+d.y*d.z+d.z*d.x);};
  double root=area(nodes_[0]),sum=0;
  if(!std::isfinite(root)||root<=0)return 0;
  for(const auto& n:nodes_)sum+=area(n)/root*(n.end-n.begin<=8?double(n.end-n.begin):1.0);
  return sum;
 }
 bool build(const SdfVolumeSnapshot& s,size_t budget){
  if(!s.complete||s.ordered.size()>budget||s.ordered.size()>SIZE_MAX/2||s.ordered.size()>UINT32_MAX)return false;
  SdfCsgIndex next;next.source_=s;
  for(size_t i=0;i<s.ordered.size();++i){
   const auto& e=s.ordered[i];
   if(!e.entity||!e.generation||!e.revision||!evaluateSdfVolume(e,e.a))return false;
   if(e.operation!=SdfCsgOp::Union&&e.operation!=SdfCsgOp::Subtraction&&e.operation!=SdfCsgOp::Intersection)return false;
   auto b=sdfExcavationBounds(s.world,s.region,e);
   if(b)next.entries_.push_back({b->lo,b->hi,i});else next.always_.push_back(i);
  }
  if(!next.entries_.empty())next.buildHierarchy();
  next.ready_=true;*this=std::move(next);return true;
 }
 // Refit only when ordered identities and bounded/unbounded membership match.
 bool refit(const SdfVolumeSnapshot& s,size_t budget){
  if(!ready_||!s.complete||s.world!=source_.world||s.region!=source_.region||
   s.tick<=source_.tick||s.ordered.size()!=source_.ordered.size()||s.ordered.size()>budget)return false;
  auto next=*this;
  for(size_t i=0;i<s.ordered.size();++i){
   const auto& a=source_.ordered[i];const auto& b=s.ordered[i];
   if(a.entity!=b.entity||a.generation!=b.generation||b.revision<a.revision||
    !evaluateSdfVolume(b,b.a))return false;
   if(b.operation!=SdfCsgOp::Union&&b.operation!=SdfCsgOp::Subtraction&&b.operation!=SdfCsgOp::Intersection)return false;
  }
  for(auto& e:next.entries_){
   auto b=sdfExcavationBounds(s.world,s.region,s.ordered[e.index]);
   if(!b)return false;e.lo=b->lo;e.hi=b->hi;
  }
  for(auto i:next.always_)if(sdfExcavationBounds(s.world,s.region,s.ordered[i]))return false;
  auto merge=[](Node& n,SdfVec3 lo,SdfVec3 hi){
   n.lo={std::min(n.lo.x,lo.x),std::min(n.lo.y,lo.y),std::min(n.lo.z,lo.z)};
   n.hi={std::max(n.hi.x,hi.x),std::max(n.hi.y,hi.y),std::max(n.hi.z,hi.z)};
  };
  for(size_t i=next.nodes_.size();i>0;--i){
   auto& n=next.nodes_[i-1];
   if(n.end-n.begin<=8){
    n.lo=next.entries_[n.begin].lo;n.hi=next.entries_[n.begin].hi;
    for(size_t j=n.begin+1;j<n.end;++j)merge(n,next.entries_[j].lo,next.entries_[j].hi);
   }else{
    const auto& l=next.nodes_[n.left];const auto& r=next.nodes_[n.right];
    n.lo=l.lo;n.hi=l.hi;merge(n,r.lo,r.hi);
   }
  }
  next.source_=s;*this=std::move(next);return true;
 }
 std::optional<SdfVolumeSnapshot> query(SdfVec3 lo,SdfVec3 hi,double radius,double margin,size_t visits,size_t output)const{
  if(!ready_||!lo.finite()||!hi.finite()||lo.x>hi.x||lo.y>hi.y||lo.z>hi.z||
   !std::isfinite(radius)||radius<=0||!std::isfinite(margin)||margin<0||!std::isfinite(radius+margin)||always_.size()>output)return std::nullopt;
  double reach=radius+margin;
  auto outside=[&](SdfVec3 a,SdfVec3 b){return lo.x-b.x>reach||a.x-hi.x>reach||lo.y-b.y>reach||a.y-hi.y>reach||lo.z-b.z>reach||a.z-hi.z>reach;};
  std::vector<size_t> selected=always_,stack;
  if(!nodes_.empty())stack.push_back(0);
  while(!stack.empty()){
   if(!visits)return std::nullopt;--visits;
   auto n=nodes_[stack.back()];stack.pop_back();
   if(outside(n.lo,n.hi))continue;
   if(n.end-n.begin>8){stack.push_back(n.right);stack.push_back(n.left);continue;}
   for(size_t i=n.begin;i<n.end;++i){
    if(!visits)return std::nullopt;--visits;
    const auto& e=entries_[i];if(outside(e.lo,e.hi))continue;
    if(selected.size()>=output)return std::nullopt;selected.push_back(e.index);
   }
  }
  std::sort(selected.begin(),selected.end());
  SdfVolumeSnapshot result{source_.world,source_.region,source_.tick,true,{}};
  result.ordered.reserve(selected.size());
  for(auto i:selected)result.ordered.push_back(source_.ordered[i]);
  return result;
 }
};
}
