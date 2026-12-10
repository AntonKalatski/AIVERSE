#include <aiverselib/process/ProcessOptimizer.h>
#include <iostream>
using namespace aiverse::lib::process;
#define CHECK(x) do { if (!(x)) { std::cerr << "check failed at " << __LINE__ << '\n'; return 1; } } while(false)
int main() {
    Scenario s{20,{{1,1},{2,1}},{{1,0,{{1,5},{2,2}}},{2,0,{{1,5},{2,2}},{},100},{3,0,{{1,5},{2,2}}}}};
    std::vector<PoolChoices> choices{{1,{{1,{1,1},10},{2,{1,2},20},{3,{1,3},30}}},{2,{{1,{2,1},5},{2,{2,2},10}}}};
    OptimizeLimits l; l.budget=40; l.fixedCost=2; l.minCompleted=3; l.maxMeanWait=4; l.maxGroupMeanWait=5; l.repeats=3;
    const auto a=optimize(s,choices,l);
    CHECK(a.combinations==6 && a.overBudget==1 && a.evaluated==5 && a.feasible+a.infeasible==a.evaluated);
    CHECK(!a.ranked.empty() && a.ranked.front().cost==27 && a.ranked.front().selection[0].second==2);
    CHECK(a.ranked.front().worstCompleted==3 && a.ranked.front().worstGroupMeanWait<=5);
    std::reverse(choices.begin(),choices.end()); std::reverse(choices[1].options.begin(),choices[1].options.end());
    CHECK(optimize(s,choices,l)==a);
    l.objective=Objective::lowestWait; l.budget=50;
    const auto fastest=optimize(s,choices,l);
    CHECK(fastest.ranked.front().meanWait<a.ranked.front().meanWait);
    l.budget=1; const auto none=optimize(s,choices,l);
    CHECK(none.ranked.empty() && none.overBudget==6 && none.evaluated==0);
    l.budget=50; l.maxMeanWait=0; l.maxGroupMeanWait=0;
    CHECK(optimize(s,choices,l).ranked.empty());
    // Calendar option can reopen a completely closed resource; all draws are paired.
    Scenario c{10,{{1,1}},{{1,0,{{1,2,1}}}}};
    std::vector<PoolChoices> calendar{{1,{{1,{1,1,{{0,0}}},0},{2,{1,1,{{0,0},{3,1}}},2}}}};
    l={};l.budget=2;l.minCompleted=1;l.repeats=10;
    const auto opened=optimize(c,calendar,l);
    CHECK(opened.feasible==1 && opened.infeasible==1 && opened.ranked[0].meanWait==3);
    CHECK(opened.ranked[0].completedAcrossRuns==10 && opened.ranked[0].selection[0].second==2);
    bool rejected=false; calendar[0].options[0].pool.calendar.push_back({0,1});
    try {(void)optimize(c,calendar,l);}catch(const std::invalid_argument&){rejected=true;}
    CHECK(rejected);
    // A deterministic inserted travel step must not perturb the keyed service draw.
    Step keyed{1,5,3,{},1};
    CHECK(sampledDuration(keyed,17,1,0)==sampledDuration(keyed,17,1,3));
    Scenario near{30,{{1,1}},{{1,0,{{1,5,3,{},1}}}}};
    auto far=near; far.jobs[0].steps.insert(far.jobs[0].steps.begin(),Step{1,7});
    std::vector<PoolChoices> only{{1,{{1,{1,1},0}}}};
    l={};l.minCompleted=1;l.repeats=20;l.objective=Objective::lowestElapsed;
    const auto nr=optimize(near,only,l), fr=optimize(far,only,l);
    CHECK(nr.ranked[0].meanWait==0 && fr.ranked[0].meanWait==0);
    CHECK(fr.ranked[0].meanElapsed-nr.ranked[0].meanElapsed==7);
    CHECK(rankLess(nr.ranked[0],fr.ranked[0],l.objective));
    l.maxMeanElapsed=8; CHECK(optimize(far,only,l).ranked.empty());
    auto duplicate=near;duplicate.jobs[0].steps.push_back(keyed);
    rejected=false;try{(void)run(duplicate);}catch(const std::invalid_argument&){rejected=true;}CHECK(rejected);
    std::cout << "optimizer exact search, constraints, calendars, deterministic rank and elapsed PASS\n";
}
