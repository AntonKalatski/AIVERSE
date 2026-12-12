#pragma once
#include "LumaWeaveHybridSdfGeometryChanges.h"
#include "engine/core/HashPrimitives.h"
#include <unordered_map>
namespace aiverse::render::hybrid {
struct SdfBrickKeyHash {
 size_t operator()(const SdfBrickKey& k)const{
  uint64_t h=kFnv64Offset;
  for(uint64_t v:{k.world,k.region,uint64_t(k.x),uint64_t(k.y),uint64_t(k.z),uint64_t(k.level)})h=fnvMix64(h,v);
  return size_t(h);
 }
};
class SdfBrickRevisions {
 std::unordered_map<SdfBrickKey,uint64_t,SdfBrickKeyHash> revisions_;
 size_t capacity_{};
 uint64_t epoch_{1};
public:
 explicit SdfBrickRevisions(size_t capacity):capacity_(capacity){}
 // Call once for each complete, ordered dirty batch before acknowledgement.
 // Missing epochs require reset, since their dirty bounds may have been lost.
 bool apply(const SdfGeometryChanges& changes,const SdfGrid& grid,double radius,bool completeBatch){
  auto next=changes.revision();
  if(!next||next<epoch_)return false;
  if(next==epoch_)return true;
  if(!completeBatch||!grid.valid()||!std::isfinite(radius)||radius<=0)revisions_.clear();
  else for(auto& entry:revisions_)if(changes.affects(grid,entry.first,radius))entry.second=next;
  epoch_=next;return true;
 }
 // Unknown or evicted keys use the latest epoch, never an older revision.
 uint64_t revision(const SdfBrickKey& key)const{
  auto i=revisions_.find(key);return i==revisions_.end()?epoch_:i->second;
 }
 bool track(const SdfBrickKey& key){
  if(revisions_.find(key)!=revisions_.end())return true;
  if(revisions_.size()>=capacity_)return false;
  revisions_.emplace(key,epoch_);return true;
 }
 void forget(const SdfBrickKey& key){revisions_.erase(key);}
 // Grid metric, radius or region frame changes require a NEW global epoch.
 bool reset(uint64_t next){if(next<=epoch_)return false;revisions_.clear();epoch_=next;return true;}
 uint64_t epoch()const{return epoch_;}
 size_t tracked()const{return revisions_.size();}
};
}
