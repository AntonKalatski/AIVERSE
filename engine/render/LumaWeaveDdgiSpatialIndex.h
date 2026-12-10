#pragma once
#include "LumaWeaveDdgiSpatialMaterials.h"
#include "engine/spatial/FloatCellRange.h"
namespace aiverse::render::hybrid {
struct alignas(16) DdgiSpatialCell {int32_t x{},y{},z{};uint32_t first{},count{},reserved[3]{};};
static_assert(sizeof(DdgiSpatialCell)==32);
inline uint32_t ddgiCellHash(int32_t x,int32_t y,int32_t z){
 uint32_t h=uint32_t(x)*73856093u^uint32_t(y)*19349663u^uint32_t(z)*83492791u;
 return h^(h>>16);
}
struct DdgiSpatialIndex {
 float cellSize{};
 std::vector<DdgiSpatialCell> cells;
 std::vector<uint32_t> indices;
 // Insert each surfel into every cell intersecting its support AABB.
 bool build(const std::vector<DdgiSpatialSurface>& surfaces,float size,uint32_t slots,uint32_t maxCandidates,uint64_t budget){
  if(!std::isfinite(size)||size<=0||slots<2||(slots&(slots-1))||!maxCandidates||surfaces.size()>UINT32_MAX||uint64_t(slots)*32>budget)return false;
  std::vector<std::vector<uint32_t>> buckets(slots);
  std::vector<DdgiSpatialCell> table(slots);
  uint64_t refs=0,limit=(budget-uint64_t(slots)*32)/4;
  uint32_t occupied=0;
  for(size_t i=0;i<surfaces.size();++i){
   auto& s=surfaces[i];double r=s.positionRadius[3];
   if(!std::isfinite(r)||r<=0)return false;
   std::array<double,3> lower{},upper{};
   for(int a=0;a<3;++a){lower[a]=double(s.positionRadius[a])-r;upper[a]=double(s.positionRadius[a])+r;}
   std::array<int32_t,3> lo{},hi{};
   if(!spatial::boundedFloatCellRange(lower,upper,double(size),-1048576,1048576,64,
       std::min(limit-refs,uint64_t(UINT32_MAX)-refs),lo,hi))return false;
   for(int32_t z=lo[2];z<=hi[2];++z)for(int32_t y=lo[1];y<=hi[1];++y)for(int32_t x=lo[0];x<=hi[0];++x){
    uint32_t slot=ddgiCellHash(x,y,z)&(slots-1);bool found=false;
    for(uint32_t k=0;k<32;++k,slot=(slot+1)&(slots-1)){
     auto& c=table[slot];
     if(!c.count){if(occupied>=slots/2)return false;c.x=x;c.y=y;c.z=z;++occupied;}
     else if(c.x!=x||c.y!=y||c.z!=z)continue;
     if(c.count>=maxCandidates)return false;
     buckets[slot].push_back(uint32_t(i));++c.count;++refs;found=true;break;
    }
    if(!found)return false;
   }
  }
  std::vector<uint32_t> packed;packed.reserve(size_t(refs));
  for(uint32_t i=0;i<slots;++i){table[i].first=uint32_t(packed.size());packed.insert(packed.end(),buckets[i].begin(),buckets[i].end());}
  cells.swap(table);indices.swap(packed);cellSize=size;return true;
 }
};
}
