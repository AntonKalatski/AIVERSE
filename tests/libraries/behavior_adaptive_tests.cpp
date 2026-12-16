#include <aiverselib/BehaviorAdaptive.h>
#include <aiverselib/BehaviorSocial.h>
#include <array>
#include <cstdlib>
#include <iostream>
using namespace aiverse::lib;
static void check(bool ok){if(!ok)std::abort();}
static void difficultyProfiles() {
    DifficultyPower power;
    for (auto& metric:power.metrics) metric={100,100};
    check(difficultyPowerPercent(power)==100);
    power.metrics[0]={150,100};
    power.metrics[4]={0,100};
    check(difficultyPowerPercent(power)==105);
    power.metrics[1].reference=0;
    check(!difficultyPowerPercent(power));
    DifficultyPolicy policy;
    DifficultyObservation o;
    AiDirectorState state;
    auto advice=[&](DifficultyMode mode,int base=500){
        policy.mode=mode;
        auto r=adviseDifficulty(policy,state,o,base,state.lastTick+1);
        check(bool(r));
        return *r;
    };
    o.levelPercent=200;
    check(advice(DifficultyMode::Off).target==500 && !state.initialized);
    for(int i=1;i<=6;++i) check(advice(DifficultyMode::Level).offset==std::min(200,i*50));
    check(!adviseDifficulty(policy,state,o,500,state.lastTick));
    o.ranked=true;
    check(advice(DifficultyMode::Level).offset==0 && state.lastTick==6);
    o.ranked=false;o.excluded=true;
    check(advice(DifficultyMode::Level).offset==0 && state.lastTick==6);
    o.excluded=false;
    state={};policy.step=500;o.powerPercent=110;
    check(advice(DifficultyMode::Power).offset==60);
    check(advice(DifficultyMode::Power,980).target==1000);
    o.wins=o.games=9;
    check(!advice(DifficultyMode::WinRate).calibrated && state.difficulty==500);
    o.games=10;
    check(advice(DifficultyMode::WinRate).offset==100);
    o.ratingGap=-900;
    check(advice(DifficultyMode::Rating).offset==-250);
    o.failures=3;
    auto hint=advice(DifficultyMode::Assistance);
    check(hint.hint && !hint.resource && hint.offset==0);
    o.failures=4;
    check(advice(DifficultyMode::Assistance).resource);
    o.failures=5;
    check(advice(DifficultyMode::Assistance).offset==-50);
    o.failures=7;
    check(advice(DifficultyMode::Assistance).offset==-100);
    o.failures=10;
    auto help=advice(DifficultyMode::Assistance);
    check(help.offerEasy && help.offset==-200);
    o.performance=700;
    check(advice(DifficultyMode::Performance).offset==100);
    o.pressure=850;
    check(advice(DifficultyMode::Director).cue==AiDirectorCue::Rest);
    o.pressure=50;
    check(advice(DifficultyMode::Director).cue==AiDirectorCue::None);
    check(advice(DifficultyMode::Director).cue==AiDirectorCue::None);
    check(advice(DifficultyMode::Director).cue==AiDirectorCue::Challenge);
    check(advice(DifficultyMode::Smart).offset==37);
    policy.weights[0]++;
    check(!validDifficultyPolicy(policy));
}
int main(){
    difficultyProfiles();
    AiDirectorConfig c;
    AiDirectorState s;
    auto d=stepAiDirector(c,s,{900,900},0);
    check(d && d->difficulty==525 && d->cue==AiDirectorCue::Rest);
    check(!stepAiDirector(c,s,{900,0},0));
    d=stepAiDirector(c,s,{900,0},1);
    check(d && d->difficulty==525 && d->cue==AiDirectorCue::None);
    d=stepAiDirector(c,s,{100,0},10);
    check(d && d->difficulty==500 && d->cue==AiDirectorCue::None);
    d=stepAiDirector(c,s,{520,0},60);
    check(d && d->difficulty==500 && d->cue==AiDirectorCue::Challenge);
    check(!stepAiDirector(c,s,{-1,0},70) && s.lastTick==60);
    c.maximum=500;
    d=stepAiDirector(c,s,{1000,500},70);
    check(d && d->difficulty==500);

    AiFrozenPolicy model{1,{{1,{}},{2,{}}}};
    AiFeatures left{-1000,0,0,0,0,0,0,0},right{1000,0,0,0,0,0,0,0};
    const auto any=[](auto){return true;};
    std::array<AiTrainingSample,2> samples{{{2,right,2},{1,left,1}}};
    check(chooseLearnedAction(model,right,any)==1);
    const auto trained=trainAiImitation(model,samples,4,1);
    check(trained && chooseLearnedAction(*trained,left,any)==1 && chooseLearnedAction(*trained,right,any)==2);
    check(chooseLearnedAction(*trained,right,[](auto id){return id==1;})==1);
    check(!chooseLearnedAction(*trained,right,[](auto){return false;}));
    std::reverse(samples.begin(),samples.end());
    const auto again=trainAiImitation(model,samples,4,1);
    check(again && again->actions[0].weights==trained->actions[0].weights && again->actions[1].weights==trained->actions[1].weights);
    samples[1].id=samples[0].id;
    check(!trainAiImitation(model,samples,4,1));
    check(!trainAiImitation(model,samples,17,1));
    model.actions[1].id=1;
    check(!chooseLearnedAction(model,left,any));

    std::array<AiSocialOption,4> options{{{4,1,100,200,100,true},{3,2,900,0,100,true},{2,1,900,0,10,true},{1,1,900,0,10,true}}};
    auto social=chooseSocialAction(1,options,4);
    check(social.valid && social.action==1);
    check(chooseSocialAction(0,options,4).valid && !chooseSocialAction(0,options,4).action);
    check(!chooseSocialAction(1,options,3).valid);
    options[0].id=options[1].id;
    check(!chooseSocialAction(1,options,4).valid);

    const std::array<AiNegotiatingParty,3> parties{{{3,5},{1,0},{2,0}}};
    std::array<AiNegotiationOffer,4> offers{{{4,{{1,100},{2,-1},{3,100}}},{3,{{3,10},{2,5},{1,5}}},{2,{{1,6},{2,6},{3,11}}},{1,{{1,6},{2,6},{3,11}}}}};
    const auto deal=chooseNegotiation(parties,offers,12);
    check(deal.valid && deal.offer==1 && deal.minimumSurplus==6 && deal.totalSurplus==18);
    std::reverse(offers.begin(),offers.end());
    check(chooseNegotiation(parties,offers,12).offer==1);
    check(!chooseNegotiation(parties,offers,11).valid);
    offers[0].utilities[0].party=2;
    check(!chooseNegotiation(parties,offers,12).valid);
    std::cout<<"behavior adaptive and social policies passed\n";
}
