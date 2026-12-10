#include "engine/buildings/BuildingLiftAuthoredPose.h"
#include <iostream>
#include <stdexcept>
using namespace aiverse;
using namespace aiverse::building;
using namespace aiverse::lib::systems;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){
    const auto json=Json::parse(R"layout({"schema":1,"format":"aiverse-lift-motion-layout","synthetic":true,"units":"mm","axis":"Y-up","sourceAnchorM":[-0.2,-0.3,-1],"referencePlatformYmm":900,"floorThicknessMm":100,"platformXZMm":[300,-2200,2100,-400],"floors":[{"id":"stop-0","platformYmm":900},{"id":"stop-1","platformYmm":3900}],"nodes":[{"id":"c-east","group":"cabin","closedMm":[2000,1000,-500],"slideMm":[0,0,0],"stopMask":0},{"id":"c-floor","group":"cabin","closedMm":[300,900,-400],"slideMm":[0,0,0],"stopMask":0},{"id":"c-north","group":"cabin","closedMm":[300,1000,-2100],"slideMm":[0,0,0],"stopMask":0},{"id":"c-opening-left","group":"cabin-door","closedMm":[850,1000,-510],"slideMm":[-350,0,0],"stopMask":3},{"id":"c-opening-right","group":"cabin-door","closedMm":[1200,1000,-510],"slideMm":[350,0,0],"stopMask":3},{"id":"c-roof","group":"cabin","closedMm":[300,3300,-400],"slideMm":[0,0,0],"stopMask":0},{"id":"c-south","group":"cabin","closedMm":[300,1000,-400],"slideMm":[0,0,0],"stopMask":0},{"id":"c-west","group":"cabin","closedMm":[300,1000,-500],"slideMm":[0,0,0],"stopMask":0},{"id":"e","group":"shaft","closedMm":[2200,0,-300],"slideMm":[0,0,0],"stopMask":0},{"id":"n","group":"shaft","closedMm":[0,0,-2300],"slideMm":[0,0,0],"stopMask":0},{"id":"opening-0-left","group":"landing-door","closedMm":[850,1000,0],"slideMm":[-350,0,0],"stopMask":1},{"id":"opening-0-right","group":"landing-door","closedMm":[1200,1000,0],"slideMm":[350,0,0],"stopMask":1},{"id":"opening-1-left","group":"landing-door","closedMm":[850,4000,0],"slideMm":[-350,0,0],"stopMask":2},{"id":"opening-1-right","group":"landing-door","closedMm":[1200,4000,0],"slideMm":[350,0,0],"stopMask":2},{"id":"s","group":"shaft","closedMm":[0,0,-100],"slideMm":[0,0,0],"stopMask":0},{"id":"w","group":"shaft","closedMm":[0,0,-300],"slideMm":[0,0,0],"stopMask":0}]})layout");
    auto layout=BuildingLiftAuthoredLayout::read(json,17);
    check(bool(layout),"read actual synthetic layout");
    BuildingLiftController lift;
    check(layout->initialize(lift)&&!layout->initialize(lift),"initial registration only");
    auto frame=layout->project(lift);
    auto node=[&](const char* id)->BuildingLiftAuthoredNodePose{
        check(bool(frame),"valid frame");
        for(const auto& n:frame->nodes)if(n.id==id)return n;
        throw std::runtime_error("node not found");
    };
    check(node("c-floor").translationM[1]==.9&&node("c-opening-left").openFraction==1&&
          node("opening-0-left").openFraction==1&&node("opening-1-left").openFraction==0,"initial stop");
    check(lift.call(1),"call existing lift");lift.advance(200);frame=layout->project(lift);
    check(node("c-opening-left").openFraction>0&&node("c-opening-left").openFraction<1&&
          node("opening-1-left").openFraction==0,"partial closing");
    check(lift.interruptClosing(),"existing obstruction interrupt");frame=layout->project(lift);
    check(node("c-opening-left").openFraction==1,"obstruction reopens");
    check(lift.call(1),"retry trip");lift.advance(650);lift.advance(100);frame=layout->project(lift);
    check(lift.snapshot().phase==BuildingLiftPhase::Traveling&&node("c-opening-left").openFraction==0&&
          node("opening-0-left").openFraction==0&&node("opening-1-left").openFraction==0,"travel closed");
    check(std::abs(node("c-floor").translationM[1]-1.04)<1e-8,"exact motion");
    lift.takePlatformMotion();BuildingLiftCheckpoint saved;
    check(lift.captureCheckpoint(saved),"checkpoint");
    for(int i=0;i<100&&!lift.readyAt(1);++i){lift.advance(100);lift.takePlatformMotion();}
    frame=layout->project(lift);check(lift.readyAt(1)&&node("c-floor").translationM[1]==3.9&&
        node("c-opening-left").openFraction==1&&node("opening-1-left").openFraction==1&&node("opening-0-left").openFraction==0,"arrive upper");
    check(lift.restoreCheckpoint(saved),"restore existing checkpoint");frame=layout->project(lift);
    check(std::abs(node("c-floor").translationM[1]-1.04)<1e-8&&node("c-opening-left").openFraction==0,"restored pose");
    auto bad=json;bad.member("nodes").at(3).set("stopMask",Json::number(int64_t(0)));
    check(!BuildingLiftAuthoredLayout::read(bad,17),"missing door pair rejected");
    bad=json;bad.member("floors").at(1).set("platformYmm",Json::numberText("3900.1"));
    check(!BuildingLiftAuthoredLayout::read(bad,17),"sub-mm rejected");
    BuildingLiftController unrelated;check(!layout->project(unrelated),"unbound controller rejected");
    std::cout<<"PASS existing lift controller authored geometry, travel, obstruction, checkpoint and pose projection\n";
}
