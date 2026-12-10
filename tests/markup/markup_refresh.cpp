#include "engine/markup/MarkupPauseGate.h"
#include <cstdlib>
#include <iostream>
using namespace aiverse::markup;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP refresh check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    using A=PauseGate::Action;
    using P=PauseGate::Phase;
    const FrameKey first{4,12,8,4},next{4,13,8,4};
    PauseGate g;
    check(!g.requestRefresh(first,true));
    check(g.enter(4,true,false)==A::Pause);
    check(!g.requestRefresh(first,true));
    check(g.pauseConfirmed(4,true)==A::Capture);
    check(g.frameReady(first,true));
    check(!g.requestRefresh(first,false));
    check(!g.requestRefresh({4,11,8,4},true));
    check(!g.requestRefresh({5,12,8,4},true));
    check(!g.requestRefresh({4,12,4,8},true));
    check(g.requestRefresh(first,true));
    check(g.phase()==P::AwaitFrame&&g.blocksGameplayInput()&&!g.canDraw(4,true));
    check(!g.requestRefresh(first,true));
    check(!g.frameReady(first,true));
    check(!g.frameReady({4,11,8,4},true));
    check(!g.frameReady({5,13,8,4},true));
    check(!g.frameReady(next,false));
    check(g.frameReady(next,true));
    check(g.canDraw(4,true));
    check(!g.requestRefresh(first,true));
    check(g.requestRefresh(next,true));
    check(g.leave(4,true)==A::Resume);
    check(g.resumeConfirmed(4,false));
    check(!g.blocksGameplayInput());
    check(g.enter(4,true,true)==A::Capture);
    check(g.frameReady(first,true));
    check(g.requestRefresh(first,true));
    check(g.leave(4,true)==A::None);
    check(!g.blocksGameplayInput());
    check(g.enter(4,true,true)==A::Capture&&g.frameReady(first,true));
    check(g.requestRefresh(first,true));
    g.runtimeReplaced();
    check(!g.frameReady(next,true)&&!g.blocksGameplayInput());
    std::cout<<"MARKUP refresh: "<<count<<" checks passed\n";
}
