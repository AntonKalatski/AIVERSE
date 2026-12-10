#include <aiverselib/process/ProcessValidation.h>
#include <iostream>
using namespace aiverse::lib::process;
#define CHECK(x) do { if (!(x)) {std::cerr<<"check failed at "<<__LINE__<<'\n';return 1;} } while(false)
int main() {
    Scenario s{40,{{1,1}},{{1,0,{{1,8}}},{2,10,{{1,8}}},{3,20,{{1,8}},{},100}}};
    OptimizeLimits l; l.minCompleted=3;l.maxMeanWait=0;l.maxGroupMeanWait=0;l.seed=42;
    HoldoutLimits h{20,0,4000};
    const auto r=validateCandidate(s,l,h);
    CHECK(r.nominal.passed==20 && r.peak.passed==0 && r.peak.waitFailures==20);
    CHECK(r.nominal.meanWait==0 && r.peak.meanWait>0 && r.peak.worstCompleted==3);
    CHECK(r==validateCandidate(s,l,h));
    auto bigger=s;bigger.pools[0].capacity=3;
    CHECK(validateCandidate(bigger,l,h).peak.passed==20);
    h.arrivalJitter=5;
    const auto randomized=holdoutDemand(s,h,10,false);
    CHECK(randomized.jobs.size()==s.jobs.size() && randomized.jobs[2].id==3);
    CHECK(randomized.jobs[2].arrival>=15 && randomized.jobs[2].arrival<=25);
    std::reverse(s.jobs.begin(),s.jobs.end());
    CHECK(validateCandidate(s,l,h)==validateCandidate(Scenario{40,{{1,1}},{{1,0,{{1,8}}},{2,10,{{1,8}}},{3,20,{{1,8}},{},100}}},l,h));
    CHECK(aiverse::lib::algorithms::deriveSeed(l.seed,0,0)!=aiverse::lib::algorithms::deriveSeed(l.seed,0x484f4c44535256ULL,0));
    std::vector<PoolChoices> choices{{1,{{1,{1,1},0},{2,{1,3},1}}}};
    l.budget=1;auto ranked=optimize(s,choices,l);
    CHECK(ranked.ranked.size()==2);
    CHECK(selectedScenario(s,choices,ranked.ranked[1]).pools[0].capacity==3);
    bool rejected=false;h.peakPermille=999;
    try{(void)validateCandidate(s,l,h);}catch(const std::invalid_argument&){rejected=true;}CHECK(rejected);
    std::cout<<"Holdout independent seeds, demand compression, constraints and reproducibility PASS\n";
}
