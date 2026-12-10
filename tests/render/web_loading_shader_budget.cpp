#include "engine/gfx/PendingProgramBind.h"
using namespace aiverse::gfx;
constexpr bool test(){
    LoadingShaderLinkBudget b;
    if(!b.admit(true,false))return false;
    b.begin(1);
    if(!b.admit(false,false)||b.remaining!=1)return false;
    if(!b.admit(true,true)||b.remaining!=1)return false;
    if(!b.admit(true,false)||b.admit(true,false))return false;
    if(!b.admit(false,false)||!b.admit(true,true))return false;
    b.end();if(!b.admit(true,false))return false;
    b.begin(1);return b.admit(true,false)&&!b.admit(true,false);
}
static_assert(test());
static_assert(needsSlicedLoadingShaderWarmup(true,true,false,false));
static_assert(!needsSlicedLoadingShaderWarmup(false,true,false,false));
static_assert(!needsSlicedLoadingShaderWarmup(true,true,true,false));
static_assert(!needsSlicedLoadingShaderWarmup(true,false,false,false));
static_assert(!needsSlicedLoadingShaderWarmup(true,true,false,true));
int main(){return test()?0:1;}
