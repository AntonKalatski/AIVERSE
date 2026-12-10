#include "engine/gfx/GpuBackgroundWorkBudget.h"
#include <cstdlib>
using namespace aiverse::gfx;
static void check(bool v){if(!v)std::abort();}
int main(){
    using B=GpuBackgroundWorkBudget;
    using R=B::Result;
    B device,otherDevice;
    auto sceneA=[&](uint64_t f,uint64_t fence,uint64_t done){
        return device.reserve(f,fence,done,1024,4096);
    };
    auto sceneB=[&](uint64_t f,uint64_t fence,uint64_t done){
        return device.reserve(f,fence,done,65536,512u*1024u);
    };
    check(sceneA(0,1,0)==R::Invalid);
    check(device.reserve(1,1,0,65537,1)==R::Invalid);
    check(device.reserve(1,1,0,1,512u*1024u+1)==R::Invalid);
    check(sceneA(1,1,0)==R::Accepted);
    check(sceneB(1,1,0)==R::Busy);
    check(sceneB(9,9,0)==R::Busy);
    check(sceneB(9,9,1)==R::Accepted);
    check(sceneA(10,10,9)==R::Cadence);
    check(sceneA(8,10,9)==R::Invalid);
    check(sceneA(17,9,9)==R::Invalid);
    check(otherDevice.reserve(1,1,0,1024,4096)==R::Accepted);
    // A failed encode or disappearing scene cannot reset the shared ledger.
    for(uint64_t f=17;f<=121;f+=8)
        check(sceneA(f,f,f-1)==R::Accepted);
    check(device.stats().accepted==16);
    check(sceneB(128,128,121)==R::Cadence);
    check(sceneB(129,129,121)==R::Accepted);
    check(device.stats().accepted==17&&device.stats().lastFence==129);
    check(device.stats().busy==2&&device.stats().cadence==2&&device.stats().invalid==5);
    check(sceneA(137,137,128)==R::Busy);
    check(sceneA(137,137,129)==R::Accepted);
    return 0;
}
