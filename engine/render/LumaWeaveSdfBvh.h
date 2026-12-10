#pragma once
#include "LumaWeaveSdfGeneration.h"
#include "engine/spatial/MedianSplitHierarchy.h"
#include <cstdint>
#include <span>
namespace aiverse::render::hybrid {
class SdfBvh {
 struct Node { SdfBounds bounds; size_t begin{},end{},left{},right{}; };
 std::vector<SdfTriangle> triangles_;
 std::vector<Node> nodes_;
 static double axis(SdfPosition p,int a){return a==0?p.x:a==1?p.y:p.z;}
 static double center(const SdfTriangle& t,int a){return axis(t.a,a)/3+axis(t.b,a)/3+axis(t.c,a)/3;}
 // SPATIUM median-split hierarchy: leaves of at most 8 triangles, split on the
 // longest bounds axis at the centroid median (nth_element), preorder nodes.
 struct BuildOps {
  SdfBvh& bvh;
  uint32_t open(uint32_t begin,uint32_t count,uint32_t){
   const size_t end=size_t(begin)+count;
   const auto& t=bvh.triangles_;
   SdfBounds b{t[begin].a,t[begin].a};
   for(size_t i=begin;i<end;++i)for(auto p:{t[i].a,t[i].b,t[i].c}){
    b.min={std::min(b.min.x,p.x),std::min(b.min.y,p.y),std::min(b.min.z,p.z)};
    b.max={std::max(b.max.x,p.x),std::max(b.max.y,p.y),std::max(b.max.z,p.z)};
   }
   size_t id=bvh.nodes_.size();bvh.nodes_.push_back({b,begin,end,0,0});return uint32_t(id);
  }
  bool leaf(uint32_t,uint32_t,uint32_t count)const{return count<=8;}
  auto less(uint32_t id,uint32_t,uint32_t)const{
   const auto& b=bvh.nodes_[id].bounds;
   auto e=sdfSub(b.max,b.min);int a=e.x>=e.y&&e.x>=e.z?0:e.y>=e.z?1:2;
   return [a](const SdfTriangle& x,const SdfTriangle& y){return center(x,a)<center(y,a);};
  }
  void inner(uint32_t id,uint32_t left,uint32_t right){bvh.nodes_[id].left=left;bvh.nodes_[id].right=right;}
 };
 static double bound(SdfPosition p,const SdfBounds& b){
  return std::hypot(std::max({b.min.x-p.x,0.0,p.x-b.max.x}),
   std::max({b.min.y-p.y,0.0,p.y-b.max.y}),std::max({b.min.z-p.z,0.0,p.z-b.max.z}));
 }
 bool visit(size_t id,SdfPosition p,double& best)const{
  const auto& n=nodes_[id];
  if(bound(p,n.bounds)>best)return true;
  if(!n.left){
   for(size_t i=n.begin;i<n.end;++i){double d=sdfTriangleDistance(p,triangles_[i]);if(!std::isfinite(d))return false;best=std::min(best,d);}
   return true;
  }
  size_t a=n.left,b=n.right;
  if(bound(p,nodes_[a].bounds)>bound(p,nodes_[b].bounds))std::swap(a,b);
  return visit(a,p,best)&&visit(b,p,best);
 }
public:
 bool build(const std::vector<SdfTriangle>& triangles,size_t maxTriangles){
  if(triangles.size()>maxTriangles||triangles.size()>UINT32_MAX)return false;
  for(const auto& t:triangles)for(auto p:{t.a,t.b,t.c})
   if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))return false;
  SdfBvh next;next.triangles_=triangles;
  if(!triangles.empty()){
   BuildOps ops{next};
   spatial::buildMedianSplitHierarchy(std::span<SdfTriangle>(next.triangles_),spatial::MedianPartition::NthElement,ops);
  }
  *this=std::move(next);return true;
 }
 std::optional<double> nearest(SdfPosition p,double truncation)const{
  if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||!std::isfinite(truncation)||truncation<=0)return std::nullopt;
  double d=truncation;if(!nodes_.empty()&&!visit(0,p,d))return std::nullopt;return d;
 }
};
inline bool generateSdfBrick(const SdfGrid& grid,const SdfJob& job,
 const SdfBvh& bvh,double truncation,SdfBrick& output){
 if(grid.world!=job.key.world||!job.geometryRevision||job.key.level>=16||
 !std::isfinite(truncation)||truncation<=0||truncation>std::numeric_limits<float>::max()||
 !std::isfinite(grid.baseVoxel)||grid.baseVoxel<=0)return false;
 double v=std::ldexp(grid.baseVoxel,int(job.key.level));
 if(!std::isfinite(v))return false;
 SdfBrick next;next.revision=job.geometryRevision;
 for(int z=0;z<8;++z)for(int y=0;y<8;++y)for(int x=0;x<8;++x){
  SdfPosition p{grid.origin.x+(double(job.key.x)*8+x+.5)*v,
   grid.origin.y+(double(job.key.y)*8+y+.5)*v,
   grid.origin.z+(double(job.key.z)*8+z+.5)*v};
  auto d=bvh.nearest(p,truncation);if(!d)return false;
  next.distance[x+8*(y+8*z)]=float(*d);
 }
 output=next;return true;
}
}
