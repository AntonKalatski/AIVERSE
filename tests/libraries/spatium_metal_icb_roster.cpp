#include "engine/render/StrataMetalIcbRoster.h"
#include <array>
#include <cstdlib>
#include <limits>
using namespace aiverse::render::strata;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    int source=0,other=0;
    float a[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float b[16];std::memcpy(b,a,sizeof(a));b[12]=1;
    std::array<MetalIcbRosterEntry,kMetalIcbMaxRoster> roster{};
    roster[0]={&source,a};roster[1]={&source,b};roster[2]={&other,a};
    auto entry=[&](uint32_t i){return roster.at(i);};
    check(uniqueMetalIcbItem(3,&source,a,entry)==0);
    check(uniqueMetalIcbItem(3,&source,b,entry)==1);
    check(uniqueMetalIcbItem(3,&other,a,entry)==2);
    check(uniqueMetalIcbItem(0,&source,a,entry)==kMetalIcbInvalidItem);
    check(uniqueMetalIcbItem(17,&source,a,entry)==kMetalIcbInvalidItem);
    check(uniqueMetalIcbItem(3,nullptr,a,entry)==kMetalIcbInvalidItem);
    roster[3]={&source,a};
    check(uniqueMetalIcbItem(4,&source,a,entry)==kMetalIcbInvalidItem);
    roster[3]={&source,nullptr};
    check(uniqueMetalIcbItem(16,&source,a,entry)==0);
    b[12]=std::numeric_limits<float>::quiet_NaN();
    check(uniqueMetalIcbItem(16,&source,b,entry)==kMetalIcbInvalidItem);
    b[12]=std::numeric_limits<float>::infinity();
    check(uniqueMetalIcbItem(16,&source,b,entry)==kMetalIcbInvalidItem);
    b[12]=2;
    check(uniqueMetalIcbItem(16,&source,b,entry)==1);
    float unmatched[16];std::memcpy(unmatched,a,sizeof(a));unmatched[12]=3;
    check(uniqueMetalIcbItem(16,&source,unmatched,entry)==kMetalIcbInvalidItem);

    std::array<int,kMetalIcbMaxRoster+1> probes{};
    std::array<MetalIcbRequestKey,kMetalIcbMaxRoster> keys{};
    auto keyAt=[&](std::size_t i){return keys.at(i);};
    for(uint32_t i=0;i<kMetalIcbMaxRoster;++i){
        MetalIcbRequestKey k{i,&probes[i],i+1};
        check(canQueueMetalIcbKey(16,i,k,keyAt));keys[i]=k;
        check(!canQueueMetalIcbKey(16,i+1,k,keyAt));
        if(i+1<16){
            check(!canQueueMetalIcbKey(16,i+1,{i+1,k.probe,i+2},keyAt));
            check(!canQueueMetalIcbKey(16,i+1,{i+1,&probes[i+1],k.token},keyAt));
            check(!canQueueMetalIcbKey(16,i+1,{i,&probes[i+1],i+2},keyAt));
        }
    }
    check(!canQueueMetalIcbKey(16,16,{0,&probes[16],17},keyAt));
    check(!canQueueMetalIcbKey(17,0,{0,&probes[0],1},keyAt));
    check(!canQueueMetalIcbKey(0,0,{0,&probes[0],1},keyAt));
    check(!canQueueMetalIcbKey(1,0,{1,&probes[0],1},keyAt));
    check(!canQueueMetalIcbKey(1,0,{0,nullptr,1},keyAt));
    check(!canQueueMetalIcbKey(1,0,{0,&probes[0],0},keyAt));
    return 0;
}
