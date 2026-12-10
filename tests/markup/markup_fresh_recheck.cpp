#include "apps/studio-native/StudioMarkupFreshRecheck.h"
#include <cstdlib>
#include <iostream>
#include <limits>
using aiverse::studio::StudioMarkupFreshRecheck;
using aiverse::markup::FrameKey;
static unsigned count=0;
static void check(bool b){if(!b){std::cerr<<"fresh recheck check "<<count+1<<" failed\n";std::abort();}++count;}
int main(){
    StudioMarkupFreshRecheck gate;
    const std::string feedback(64,'a'),run(32,'b');
    const FrameKey frame{1,2,640,480},other{1,3,640,480};
    const auto arm=[&]{return gate.arm(1,"project",feedback,run,"game",10);};
    check(!gate.arm(0,"project",feedback,run,"game",10));
    check(!gate.arm(1,"project","bad",run,"game",10));
    check(!gate.arm(1,"project",feedback,run,"other",10));
    check(!gate.begin(2,true,"project","game","lease",11));
    check(arm());
    check(!gate.preview(2,true,"project","game","lease","preview",frame,11));
    check(!gate.begin(2,true,"project","scene","lease",11));
    check(gate.begin(2,true,"project","game","lease",11));
    check(!gate.take(2,true,"project","game","lease","preview",frame,12));
    check(!gate.preview(3,true,"project","game","lease","preview",frame,12));
    check(!gate.preview(2,false,"project","game","lease","preview",frame,12));
    check(!gate.preview(2,true,"project","game","lease","preview",{},12));
    check(gate.preview(2,true,"project","game","lease","preview",frame,12));
    check(!gate.take(2,true,"project","game","old","preview",frame,13));
    check(!gate.take(2,true,"project","game","lease","old",frame,13));
    check(!gate.take(2,true,"project","game","lease","preview",other,13));
    check(!gate.take(2,true,"other","game","lease","preview",frame,13));
    check(!gate.take(3,true,"project","game","lease","preview",frame,13));
    const auto receipt=gate.take(2,true,"project","game","lease","preview",frame,13);
    check(receipt&&receipt->feedback==feedback&&receipt->run==run);
    check(!gate.take(2,true,"project","game","lease","preview",frame,13));
    check(arm());check(!gate.begin(2,false,"project","game","lease",11));
    check(!gate.begin(2,true,"project","game","lease",12));
    check(arm());check(!gate.begin(2,true,"other","game","lease",11));
    check(!gate.begin(2,true,"project","game","lease",12));
    check(arm());gate.retire(1);check(!gate.begin(2,true,"project","game","lease",11));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));
    gate.retire(2);check(!gate.preview(2,true,"project","game","lease","preview",frame,12));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));gate.cancelCapture("game");
    check(!gate.preview(2,true,"project","game","lease","preview",frame,12));
    check(arm());check(!gate.begin(2,true,"project","game","lease",130));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));
    check(!gate.begin(2,true,"project","game","new",12));
    check(!gate.preview(2,true,"project","game","lease","preview",frame,13));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));
    check(gate.preview(2,true,"project","game","lease","first",frame,12));
    check(gate.preview(2,true,"project","game","lease","second",other,13));
    check(!gate.take(2,true,"project","game","lease","first",frame,14));
    check(bool(gate.take(2,true,"project","game","lease","second",other,14)));
    check(arm());check(gate.protectsRun("project",run,11));
    check(!gate.protectsRun("other",run,11));
    check(!gate.protectsRun("project",std::string(32,'c'),11));
    check(!gate.protectsRun("project",run,130));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));
    check(gate.protectsRun("project",run,12));gate.cancelCapture("game");
    check(!gate.protectsRun("project",run,13));
    check(!gate.arm(1,"project",feedback,run,"game",-1));
    check(!gate.arm(1,"project",feedback,run,"game",std::numeric_limits<double>::max()));
    check(arm());check(!gate.protectsRun("project",run,9));
    check(!gate.begin(2,true,"project","game","lease",11));
    check(arm());check(gate.begin(2,true,"project","game","lease",11));
    check(gate.preview(2,true,"project","game","lease","preview",frame,12));
    check(!gate.take(2,true,"project","game","lease","preview",frame,9));
    check(!gate.take(2,true,"project","game","lease","preview",frame,13));
    std::cout<<"MARKUP fresh recheck: "<<count<<" checks passed\n";
}
