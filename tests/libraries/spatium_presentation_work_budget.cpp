#include "engine/gfx/GpuPresentationWorkBudget.h"
#include <cstdlib>
using B=aiverse::gfx::GpuPresentationWorkBudget;
static void check(bool v){if(!v)std::abort();}
int main(){
    using R=B::Result;
    for(uint32_t n=1;n<=16;++n)for(uint32_t c=1;c<=256;++c){
        const auto w=B::plan(n,c,17);
        check(w.items==n&&w.commandSlots==n*(c<2?2:c));
        check(w.nodeVisits==n*17&&w.rangePairs==uint64_t(n)*c*(c-1)/2);
    }
    check(!B::plan(17,1,1).items&&!B::plan(1,257,1).items&&!B::plan(1,1,UINT64_MAX).items);
    B b;
    auto w=B::plan(2,128,1000);
    for(int i=0;i<4;++i)check(b.reserve(1,10,9,w)==R::Accepted);
    check(b.used().commandSlots==1024&&b.used().items==8);
    check(b.reserve(1,10,9,w)==R::Exhausted&&b.used().commandSlots==1024);
    check(b.reserve(1,11,9,w)==R::Invalid);
    check(b.reserve(2,10,9,w)==R::Invalid);
    check(b.reserve(2,11,9,w)==R::Accepted&&b.used().items==2);
    check(b.reserve(1,10,9,w)==R::Invalid);
    check(b.reserve(3,12,12,w)==R::Invalid);
    check(b.reserve(3,12,10,B::plan(5,256,1))==R::Exhausted);
    check(b.reserve(3,12,10,B::plan(4,256,1))==R::Accepted);
    check(b.used().rangePairs==130560);
    check(b.reserve(4,13,10,B::plan(2,1,131072))==R::Accepted);
    check(b.reserve(4,13,10,B::plan(1,1,1))==R::Exhausted);
    check(b.reserve(5,14,10,B::plan(16,1,1))==R::Accepted);
    check(b.reserve(5,14,10,B::plan(1,1,1))==R::Exhausted);
    check(b.reserve(6,15,10,{1,1,1,UINT64_MAX})==R::Exhausted);
    check(b.reserve(6,15,10,{})==R::Invalid);
}
