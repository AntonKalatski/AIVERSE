#include "engine/spatial/MortonBatchTrialBudget.h"
#include <cstdlib>
using namespace aiverse::spatial;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    MortonBatchTrialBudget budget;
    MortonBatchTrialLimits limits;
    limits.minFrameGap=3;limits.windowFrames=16;limits.maxAttemptsPerWindow=2;
    limits.maxInstances=4;limits.maxNodeVisits=64;limits.maxReadbackBytes=1024;
    check(limits.valid());
    check(!budget.reserve(0,4,16,4,limits));
    check(!budget.reserve(1,1,16,4,limits));
    check(!budget.reserve(1,5,16,4,limits));
    check(!budget.reserve(1,4,17,4,limits));
    check(!budget.reserve(1,4,UINT64_MAX,4,limits));
    check(!budget.reserve(1,4,16,5,limits));
    check(!budget.reserve(1,4,16,0,limits));
    check(!budget.reserve(1,4,16,2049,limits));
    check(budget.lastAttempt()==0);
    check(budget.reserve(1,4,16,4,limits));
    // No completion or success flag: a failed encode still consumed budget.
    check(!budget.reserve(1,4,16,4,limits));
    check(!budget.reserve(3,4,16,4,limits));
    check(budget.reserve(4,4,16,4,limits));
    check(!budget.reserve(7,4,16,4,limits));
    check(!budget.reserve(16,4,16,4,limits));
    check(budget.reserve(17,4,16,4,limits));
    check(!budget.reserve(16,4,16,4,limits));
    check(budget.reserve(20,4,16,4,limits));
    limits.maxAttemptsPerWindow=17;
    check(!budget.reserve(33,4,16,4,limits));
    limits.maxAttemptsPerWindow=2;
    budget.reset();
    check(budget.reserve(1,4,16,4,limits));
    MortonBatchTrialLimits defaults;
    check(defaults.valid());
    MortonBatchTrialBudget production;
    for(uint64_t f=1;f<=121;f+=8)check(production.reserve(f,16,4096,512,defaults));
    check(!production.reserve(128,16,4096,512,defaults));
    check(production.reserve(129,16,4096,512,defaults));
    check(!production.reserve(137,16,4097,512,defaults));
    check(!production.reserve(137,16,4096,2048,defaults));
    return 0;
}
