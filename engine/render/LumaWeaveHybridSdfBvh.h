#pragma once
#include "LumaWeaveHybridSdfTriangle.h"
#include "LumaWeaveHybridSdfGpuGenerate.h"
#include <vector>
#include <span>
#include "engine/spatial/MedianSplitHierarchy.h"
#include <numeric>
#include <cstdint>
#include <optional>
namespace aiverse::render::hybrid {
struct SdfBounds {
 SdfVec3 lo{INFINITY,INFINITY,INFINITY},hi{-INFINITY,-INFINITY,-INFINITY};
 void add(SdfVec3 p){lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};}
 double distance2(SdfVec3 p)const{
  auto d=[](double x,double a,double b){return std::max({a-x,x-b,0.0});};
  double x=d(p.x,lo.x,hi.x),y=d(p.y,lo.y,hi.y),z=d(p.z,lo.z,hi.z);return x*x+y*y+z*z;
 }
};
struct alignas(16) SdfGpuNode {float lo[4],hi[4];uint32_t links[4];};
static_assert(sizeof(SdfGpuNode)==48);
struct SdfGpuBvhPacket {std::vector<SdfGpuNode> nodes;std::vector<SdfGpuTriangle> triangles;double coordinateError{};SdfVec3 origin{};bool originKnown{};};
class SdfBvh {
 struct Node {SdfBounds bounds;uint32_t first{},count{},left{},right{};};
 std::vector<Node> nodes_;
 std::vector<SdfTriangle> triangles_;
 std::vector<uint32_t> order_;
public:
 bool build(const std::vector<SdfTriangle>& triangles,uint64_t budget){
  uint64_t n=triangles.size();
  if(!n||n>UINT32_MAX/2||n>budget/(sizeof(SdfTriangle)+sizeof(uint32_t)+2*sizeof(Node)))return false;
  auto valid=[](SdfVec3 p){return p.finite()&&std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})<=1e9;};
  for(const auto& t:triangles)if(!valid(t.a)||!valid(t.b)||!valid(t.c))return false;
  SdfBvh next;next.triangles_=triangles;next.order_.resize(n);next.nodes_.reserve(2*n);
  std::iota(next.order_.begin(),next.order_.end(),0u);
  // SPATIUM median-split hierarchy: <=8 triangles per leaf, longest-axis
  // centroid split (nth_element, ties by triangle index).
  spatial::buildMedianSplitHierarchy(std::span<uint32_t>(next.order_),spatial::MedianPartition::NthElement,
   [&](uint32_t first,uint32_t count,uint32_t){
    Node nd{};nd.first=first;nd.count=count;
    for(uint32_t i=first;i<first+count;++i){const auto& t=next.triangles_[next.order_[i]];nd.bounds.add(t.a);nd.bounds.add(t.b);nd.bounds.add(t.c);}
    uint32_t id=uint32_t(next.nodes_.size());next.nodes_.push_back(nd);return id;
   },
   [](uint32_t,uint32_t,uint32_t count){return count<=8;},
   [&](uint32_t id,uint32_t,uint32_t){
    const auto& b=next.nodes_[id].bounds;auto e=b.hi-b.lo;unsigned axis=e.x>=e.y&&e.x>=e.z?0:e.y>=e.z?1:2;
    return [&tris=next.triangles_,axis](uint32_t a,uint32_t b){
     auto center=[&](uint32_t i){const auto& t=tris[i];auto c=t.a*(1.0/3)+t.b*(1.0/3)+t.c*(1.0/3);return axis==0?c.x:axis==1?c.y:c.z;};
     double x=center(a),y=center(b);return x==y?a<b:x<y;
    };
   },
   [&](uint32_t id,uint32_t left,uint32_t right){next.nodes_[id].left=left;next.nodes_[id].right=right;next.nodes_[id].count=0;});
  nodes_.swap(next.nodes_);triangles_.swap(next.triangles_);order_.swap(next.order_);return true;
 }
 // Refit preserves original triangle indices and tree topology.
 double qualityCost()const{
  if(nodes_.empty())return 0;
  auto area=[](const SdfBounds& b){auto e=b.hi-b.lo;return 2*(e.x*e.y+e.y*e.z+e.z*e.x);};
  double root=area(nodes_[0].bounds);
  if(!(root>0))return double(triangles_.size());
  double cost=0;
  for(const auto& n:nodes_)cost+=area(n.bounds)/root*(n.count?double(n.count):1.0);
  return cost;
 }
 bool refit(const std::vector<SdfTriangle>& triangles){
  if(nodes_.empty()||triangles.size()!=triangles_.size())return false;
  auto valid=[](SdfVec3 p){return p.finite()&&std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})<=1e9;};
  for(const auto& t:triangles)if(!valid(t.a)||!valid(t.b)||!valid(t.c))return false;
  std::copy(triangles.begin(),triangles.end(),triangles_.begin());
  for(size_t i=nodes_.size();i>0;--i){
   auto& n=nodes_[i-1];SdfBounds b;
   if(n.count){for(uint32_t j=n.first;j<n.first+n.count;++j){
    const auto& t=triangles_[order_[j]];b.add(t.a);b.add(t.b);b.add(t.c);
   }}else{
    const auto& a=nodes_[n.left].bounds;const auto& c=nodes_[n.right].bounds;
    b.add(a.lo);b.add(a.hi);b.add(c.lo);b.add(c.hi);
   }
   n.bounds=b;
  }
  return true;
 }
 std::optional<SdfGpuBvhPacket> exportGpu(SdfVec3 origin,uint64_t budget)const{
  if(nodes_.empty()||!origin.finite())return std::nullopt;
  uint64_t nb=uint64_t(nodes_.size())*sizeof(SdfGpuNode),tb=uint64_t(triangles_.size())*sizeof(SdfGpuTriangle);
  if(nb>budget||tb>budget-nb)return std::nullopt;
  SdfGpuBvhPacket p;p.origin=origin;p.originKnown=true;p.nodes.reserve(nodes_.size());p.triangles.reserve(triangles_.size());
  auto convert=[&](SdfVec3 v,float* dst){v=v-origin;double a[3]={v.x,v.y,v.z};double e=0;
   for(int i=0;i<3;++i){if(!std::isfinite(a[i])||std::abs(a[i])>1e6)return false;dst[i]=float(a[i]);double d=double(dst[i])-a[i];e+=d*d;}
   dst[3]=0;p.coordinateError=std::max(p.coordinateError,std::sqrt(e));return true;};
  for(const auto& n:nodes_){SdfGpuNode g{};if(!convert(n.bounds.lo,g.lo)||!convert(n.bounds.hi,g.hi))return std::nullopt;
   for(int i=0;i<3;++i){g.lo[i]=std::nextafter(g.lo[i],-INFINITY);g.hi[i]=std::nextafter(g.hi[i],INFINITY);}
   g.links[0]=n.first;g.links[1]=n.count;g.links[2]=n.left;g.links[3]=n.right;p.nodes.push_back(g);}
  for(auto i:order_){const auto& t=triangles_[i];SdfGpuTriangle g{};if(!convert(t.a,g.a)||!convert(t.b,g.b)||!convert(t.c,g.c))return std::nullopt;p.triangles.push_back(g);}
  return p;
 }
 // Exhausted query is unknown, not a conservative distance.
 std::optional<double> nearest(SdfVec3 p,uint32_t visitLimit)const{
  if(nodes_.empty()||!p.finite()||std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>1e9)return std::nullopt;
  uint32_t stack[64]={0},size=1,visits=0;double best=INFINITY;
  while(size){
   if(visits++>=visitLimit)return std::nullopt;
   const auto& n=nodes_[stack[--size]];
   if(n.bounds.distance2(p)>best)continue;
   if(n.count){for(uint32_t i=n.first;i<n.first+n.count;++i){double d=sdfTriangleDistance2(p,triangles_[order_[i]]);if(!std::isfinite(d))return std::nullopt;best=std::min(best,d);}}
   else{
    if(size+2>64)return std::nullopt;
    bool leftNear=nodes_[n.left].bounds.distance2(p)<=nodes_[n.right].bounds.distance2(p);
    stack[size++]=leftNear?n.right:n.left;stack[size++]=leftNear?n.left:n.right;
   }
  }
  return std::isfinite(best)?std::optional<double>(std::sqrt(best)):std::nullopt;
 }
};
}
