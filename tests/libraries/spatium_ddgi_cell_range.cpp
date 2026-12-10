#include "engine/render/LumaWeaveDdgiSpatialIndex.h"
#include <cstdlib>
#include <cstring>
#include <limits>
using namespace aiverse::render::hybrid;
using aiverse::spatial::boundedFloatCellRange;
static void check(bool v){if(!v)std::abort();}
// Frozen pre-migration builder: same hash ABI, probe order, limits and
// transactional publication. Independent of shared cell range conversion.
static bool legacyBuild(DdgiSpatialIndex& out,const std::vector<DdgiSpatialSurface>& surfaces,
    float size,uint32_t slots,uint32_t maxCandidates,uint64_t budget){
 if(!std::isfinite(size)||size<=0||slots<2||(slots&(slots-1))||!maxCandidates||surfaces.size()>UINT32_MAX||uint64_t(slots)*32>budget)return false;
 std::vector<std::vector<uint32_t>> buckets(slots);
 std::vector<DdgiSpatialCell> table(slots);
 uint64_t refs=0,limit=(budget-uint64_t(slots)*32)/4;
 uint32_t occupied=0;
 for(size_t i=0;i<surfaces.size();++i){
  auto& s=surfaces[i];double r=s.positionRadius[3];
  if(!std::isfinite(r)||r<=0)return false;
  int32_t lo[3],hi[3];uint64_t span=1;
  for(int a=0;a<3;++a){
   double l=std::floor((double(s.positionRadius[a])-r)/size),h=std::floor((double(s.positionRadius[a])+r)/size);
   if(!std::isfinite(l)||!std::isfinite(h)||l< -1048576||h>1048576||h-l>63)return false;
   lo[a]=int32_t(l);hi[a]=int32_t(h);span*=uint64_t(h-l+1);
  }
  if(span>limit-refs||span>UINT32_MAX-refs)return false;
  for(int32_t z=lo[2];z<=hi[2];++z)for(int32_t y=lo[1];y<=hi[1];++y)for(int32_t x=lo[0];x<=hi[0];++x){
   uint32_t hash=uint32_t(x)*73856093u^uint32_t(y)*19349663u^uint32_t(z)*83492791u;
   uint32_t slot=(hash^(hash>>16))&(slots-1);bool found=false;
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
 out.cells.swap(table);out.indices.swap(packed);out.cellSize=size;return true;
}
static bool same(const DdgiSpatialIndex& a,const DdgiSpatialIndex& b){
 return a.cellSize==b.cellSize&&a.indices==b.indices&&a.cells.size()==b.cells.size()&&
    (a.cells.empty()||!std::memcmp(a.cells.data(),b.cells.data(),a.cells.size()*sizeof(DdgiSpatialCell)));
}
int main(){
 std::array<double,3> lower{-1.,0.,1.},upper{0.,1.,2.};
 std::array<int32_t,3> lo{},hi{};
 check(boundedFloatCellRange(lower,upper,1.,-10,10,2,8,lo,hi)==8);
 check((lo==std::array<int32_t,3>{-1,0,1}&&hi==std::array<int32_t,3>{0,1,2}));
 auto savedLo=lo,savedHi=hi;
 check(!boundedFloatCellRange(lower,upper,1.,-10,10,2,7,lo,hi)&&lo==savedLo&&hi==savedHi);
 check(!boundedFloatCellRange(lower,upper,1.,-10,10,1,8,lo,hi)&&lo==savedLo&&hi==savedHi);
 auto bad=lower;bad[0]=std::numeric_limits<double>::quiet_NaN();
 check(!boundedFloatCellRange(bad,upper,1.,-10,10,2,8,lo,hi)&&lo==savedLo&&hi==savedHi);
 std::array<double,3> hugeLo{double(INT32_MIN),double(INT32_MIN),0},hugeHi{double(INT32_MAX),double(INT32_MAX),0};
 check(!boundedFloatCellRange(hugeLo,hugeHi,1.,INT32_MIN,INT32_MAX,UINT64_MAX,UINT64_MAX,lo,hi));
 DdgiSpatialIndex current,legacy;
 uint32_t accepted=0,refused=0,seed=0x5eefd123u;
 auto random=[&](){seed=seed*1664525u+1013904223u;return seed;};
 auto compare=[&](const std::vector<DdgiSpatialSurface>& s,float size,uint32_t slots,uint32_t maxCandidates,uint64_t budget){
    const auto before=current;
    bool a=current.build(s,size,slots,maxCandidates,budget),b=legacyBuild(legacy,s,size,slots,maxCandidates,budget);
    check(a==b&&same(current,legacy));
    if(a)++accepted;else{++refused;check(same(before,current));}
 };
 for(uint32_t iteration=0;iteration<2000;++iteration){
    std::vector<DdgiSpatialSurface> surfaces(random()%25u);
    for(auto& s:surfaces){
        for(int a=0;a<3;++a)s.positionRadius[a]=float(int32_t(random()%129u)-64)*.25f;
        s.positionRadius[3]=float(1+random()%12u)*.125f;
    }
    float size=float(1+random()%4u)*.5f;
    uint32_t slots=uint32_t(1)<<(4+random()%7u),cap=1+random()%16u;
    uint64_t budget=uint64_t(slots)*32+4*(random()%4096u);
    compare(surfaces,size,slots,cap,budget);
 }
 std::vector<DdgiSpatialSurface> surfaces(1);auto& s=surfaces[0];s.positionRadius[3]=.25f;
 for(float x:{-1048576.f,-1048575.f,-1.f,0.f,1.f,1048575.f,1048576.f}){
    s.positionRadius[0]=x;compare(surfaces,1.f,256,8,65536);
 }
 s.positionRadius[0]=std::numeric_limits<float>::infinity();compare(surfaces,1.f,256,8,65536);
 s.positionRadius[0]=0.f;s.positionRadius[3]=32.f;compare(surfaces,1.f,256,8,65536);
 s.positionRadius[3]=.25f;compare(surfaces,0.f,256,8,65536);
 compare(surfaces,1.f,256,8,8192);compare(surfaces,1.f,256,8,65536);
 check(accepted>100&&refused>100);
}
