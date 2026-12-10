#include "engine/render/StrataMetalIcbInstanceRows.h"
#include <cstdlib>
#include <limits>
using namespace aiverse::render::strata;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    const float world[16]={1,0,0,0,0,1,0,0,0,0,1,0,.25f,-.5f,2,1};
    MetalIcbInstanceRow row{};
    std::memcpy(row.data(),world,sizeof(world));
    for(size_t i=16;i<row.size();++i)row[i]=float(i)*.125f;
    MetalIcbInstanceRows out{};
    for(uint32_t n=2;n<=256;++n){
        check(repeatMetalIcbInstanceRow(row,world,n,out));
        check(out.count==n);
        for(uint32_t j=0;j<n;++j){
            check(out.sourceSlots[j]==j);
            check(!std::memcmp(out.rows.data()+size_t(j)*36,row.data(),sizeof(row)));
        }
    }
    const auto previous=out;
    auto unchanged=[&](){return previous.count==out.count&&previous.sourceSlots==out.sourceSlots&&previous.rows==out.rows;};
    check(!repeatMetalIcbInstanceRow(row,world,0,out)&&unchanged());
    check(!repeatMetalIcbInstanceRow(row,world,1,out)&&unchanged());
    check(!repeatMetalIcbInstanceRow(row,world,257,out)&&unchanged());
    auto wrong=row;wrong[12]+=.25f;
    check(!repeatMetalIcbInstanceRow(wrong,world,8,out)&&unchanged());
    wrong=row;wrong[35]=std::numeric_limits<float>::quiet_NaN();
    check(!repeatMetalIcbInstanceRow(wrong,world,8,out)&&unchanged());
    wrong=row;wrong[16]=std::numeric_limits<float>::infinity();
    check(!repeatMetalIcbInstanceRow(wrong,world,8,out)&&unchanged());
    return 0;
}
