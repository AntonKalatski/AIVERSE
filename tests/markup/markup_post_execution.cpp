#include "engine/markup/MarkupPostExecution.h"
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace aiverse::markup;
static unsigned count=0;
static void check(bool result) {
    if(!result){std::cerr<<"MARKUP post execution check "<<count+1<<" failed\n";std::abort();}
    ++count;
}
int main() {
    const FrameKey key{5,17,1920,1080};
    check(postExecutionMatches(key,3,8,3,9,17,1920,1080));
    check(!postExecutionMatches(key,3,8,3,8,17,1920,1080));
    check(!postExecutionMatches(key,3,8,4,9,17,1920,1080));
    check(!postExecutionMatches(key,3,8,3,9,16,1920,1080));
    check(!postExecutionMatches(key,3,8,3,9,17,1280,720));
    check(!postExecutionMatches(key,3,8,3,0,17,1920,1080));
    check(!postExecutionMatches({},3,8,3,9,17,1920,1080));
    PostExecution p;p.frame=key;p.viewId=3;p.sequence=9;p.sourceWidth=1280;p.sourceHeight=720;
    p.quality=3;p.sceneReady=true;p.hdr=true;p.compositeEncoded=true;p.toneMapping=true;
    p.manualExposure=true;p.manualEV=-1.5f;
    p.add({"bloom",true,true,true,true,false});
    p.add({"ssr",true,true,false,false,false});
    p.add({"motionBlur",true,true,true,true,true});
    auto report=postExecutionReport(key,p);
    check(report&&report->find("NOT measured pixel contribution")!=std::string::npos);
    check(report->find("scene=1280x720 output=1920x1080")!=std::string::npos);
    check(report->find("EV=-1.5")!=std::string::npos);
    check(report->find("ssr: authored=1 requested=1 prepared=0 encoded=0 degraded=0")!=std::string::npos);
    check(report->find("motionBlur: authored=1 requested=1 prepared=1 encoded=1 degraded=1")!=std::string::npos);
    auto stale=key;++stale.epoch;check(!postExecutionReport(stale,p));
    stale=key;++stale.serial;check(!postExecutionReport(stale,p));
    stale=key;++stale.width;check(!postExecutionReport(stale,p));
    p.add({"/private/file",true});check(p.truncated&&p.effects.size()==3);
    for(unsigned i=0;i<80;++i)p.add({"bloom",true});
    check(p.effects.size()==PostExecution::MaxEffects&&p.truncated);
    p.manualEV=std::numeric_limits<float>::quiet_NaN();check(!postExecutionReport(key,p));
    p.manualExposure=false;check(postExecutionReport(key,p).has_value());
    p.quality=4;check(!postExecutionReport(key,p));
    std::cout<<"MARKUP post execution: "<<count<<" checks passed\n";
}
