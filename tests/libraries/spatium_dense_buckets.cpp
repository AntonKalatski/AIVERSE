#include "engine/spatial/DenseBuckets.h"
#include <cstdlib>
#include <iostream>

using namespace aiverse::spatial;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM dense bucket parity failure\n";std::exit(1);}}
struct Legacy {
    int cell=4,w=0,h=0;
    std::vector<std::vector<uint32_t>> buckets;
    std::vector<int32_t> used;
    void reset(int worldW,int worldH,int cellSize){
        cell=cellSize;w=(worldW+cell-1)/cell+1;h=(worldH+cell-1)/cell+1;
        if(buckets.size()!=size_t(w*h)){buckets.assign(size_t(w*h),{});used.clear();}
        for(int32_t i:used)buckets[size_t(i)].clear();
        used.clear();
    }
    void insert(uint32_t id,int x,int y){
        x=std::clamp(x/cell,0,w-1);y=std::clamp(y/cell,0,h-1);
        auto& b=buckets[size_t(y*w+x)];
        if(b.empty())used.push_back(y*w+x);
        b.push_back(id);
    }
    std::vector<uint32_t> query(int x,int y,int radius,bool& sparse)const{
        const int r=radius/cell+1,cx=x/cell,cy=y/cell;
        const int x0=std::max(0,cx-r),x1=std::min(w-1,cx+r);
        const int y0=std::max(0,cy-r),y1=std::min(h-1,cy+r);
        std::vector<uint32_t> out;
        sparse=false;
        if(x0>x1||y0>y1)return out;
        auto visit=[&](int i){for(auto id:buckets[size_t(i)])out.push_back(id);};
        if(size_t(x1-x0+1)*size_t(y1-y0+1)>used.size()*4+16){
            sparse=true;
            std::vector<int32_t> hit;
            hit.reserve(used.size());
            for(int32_t i:used){
                const int bx=i%w,by=i/w;
                if(bx>=x0&&bx<=x1&&by>=y0&&by<=y1)hit.push_back(i);
            }
            std::sort(hit.begin(),hit.end());
            for(int32_t i:hit)visit(i);
        }else for(int by=y0;by<=y1;++by)
            for(int bx=x0;bx<=x1;++bx)visit(by*w+bx);
        return out;
    }
};
int main(){
    DenseBuckets<uint32_t> index;
    Legacy legacy;
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    size_t queries=0,sparseQueries=0,crowdChecks=0;
    for(int stage=0;stage<8;++stage){
        const int w=stage%3==0?64:256,h=stage%3==0?256:64;
        const int cell=stage%2?4:7;
        index.resetPlanar(w,h,cell);legacy.reset(w,h,cell);
        check(index.buckets==legacy.buckets&&index.used==legacy.used);
        const uint32_t count=stage%2?800u:17u;
        for(uint32_t i=0;i<count;++i){
            const int x=int(random()%uint32_t(w+40))-20,y=int(random()%uint32_t(h+40))-20;
            const auto id=i%13; // duplicate IDs and insertion order
            index.insertPlanar(id,x,y);legacy.insert(id,x,y);
            const auto p=index.planarCell(x,y);
            check(p.x==std::clamp(x/cell,0,index.w-1)&&p.y==std::clamp(y/cell,0,index.h-1));
        }
        check(index.buckets==legacy.buckets&&index.used==legacy.used&&
              index.w==legacy.w&&index.h==legacy.h&&index.cell==legacy.cell);
        for(int i=0;i<2000;++i){
            const int x=int(random()%uint32_t(w+100))-50,y=int(random()%uint32_t(h+100))-50;
            const int radius=int(random()%350u)-15;
            bool sparse=false;
            const auto expected=legacy.query(x,y,radius,sparse);
            std::vector<uint32_t> actual;
            index.queryPlanar(x,y,radius,[&](auto id){actual.push_back(id);});
            check(actual==expected);++queries;sparseQueries+=sparse;
            const auto rect=index.planarWindow(x,y,radius);
            for(int j=0;j<8;++j){
                const int bx=int(random()%uint32_t(index.w)),by=int(random()%uint32_t(index.h));
                const int hr=radius/cell+1,hcx=x/cell,hcy=y/cell;
                check(rect.contains(bx,by)==(std::abs(bx-hcx)<=hr&&std::abs(by-hcy)<=hr));
                ++crowdChecks;
            }
        }
        // Copy is independent (same fields used by GameCore state copies).
        auto snapshot=index;
        index.resetPlanar(w,h,cell);
        check(index.used.empty()&&snapshot.buckets==legacy.buckets);
        for(auto& b:index.buckets)check(b.empty());
    }
    // Topology provider controls order, including repeated bucket indices.
    index.resetBuckets(5);index.insertBucket(3,8);index.insertBucket(1,9);
    index.insertBucket(3,7);index.insertBucket(3,8);
    const int32_t ids[]={3,1,3,4};
    std::vector<uint32_t> result;
    index.queryBuckets(ids,[&](auto id){result.push_back(id);});
    check(result==std::vector<uint32_t>({8,7,8,9,8,7,8}));
    index.resetBuckets(5);check(index.used.empty());
    for(const auto& b:index.buckets)check(b.empty());
    index.resetPlanar(8,8,4);
    index.insertPlanar(7,0,0);
    const auto min=std::numeric_limits<int64_t>::min(),max=std::numeric_limits<int64_t>::max();
    check(index.planarWindow(min,min,0).empty());
    check(index.planarWindow(max,max,0).empty());
    check(index.planarWindow(0,0,max).contains(2,2));
    check(index.planarWindow(0,0,min).empty());
    bool rejected=false;
    try{index.resetPlanar(1,1,0);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&index.buckets[0]==std::vector<uint32_t>{7});
    rejected=false;
    try{index.resetPlanar(std::numeric_limits<int>::max(),std::numeric_limits<int>::max(),1);}
    catch(const std::invalid_argument&){rejected=true;}
    check(rejected);
    std::vector<size_t> cells;
    forEachBucketCell({1,3,2,3},5,[&](size_t i){cells.push_back(i);});
    check(cells==std::vector<size_t>({11,12,13,16,17,18}));
    check(sparseQueries>0&&sparseQueries<queries);
    std::cout<<"SPATIUM dense buckets ordered parity PASS queries="<<queries
             <<" sparse="<<sparseQueries<<" crowdChecks="<<crowdChecks<<"\n";
}
