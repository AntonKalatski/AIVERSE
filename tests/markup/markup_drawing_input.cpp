#include "apps/client/MarkupDrawingInput.h"
#include <cstdlib>
#include <iostream>
using aiverse::client::MarkupDrawingInput;
using aiverse::markup::FrameKey;
using aiverse::markup::ViewRect;
using aiverse::platform::Event;
using aiverse::platform::EventType;
using Phase=MarkupDrawingInput::Phase;
static unsigned checks=0;
static void check(bool ok){if(!ok){std::cerr<<"MARKUP drawing check "<<checks+1<<" failed\n";std::abort();}++checks;}
static Event sample(EventType type,float x=0,float y=0,int button=0,std::int64_t finger=0){
    Event e{};e.type=type;e.x=x;e.y=y;e.button=button;e.touchId=finger;return e;
}
int main(){
    MarkupDrawingInput input;
    const FrameKey a{1,2,640,480},b{1,3,640,480};const ViewRect rect{10,20,100,100};
    const auto mouse=[&](EventType t,float x,float y,int button=0){return input.route(sample(t,x,y,button));};
    const auto touch=[&](EventType t,float x,float y,std::int64_t id){return input.route(sample(t,x,y,0,id));};
    const auto is=[&](auto v,Phase phase,FrameKey key){return v&&v->phase==phase&&v->frame==key;};
    check(!mouse(EventType::MouseDown,30,40));check(!input.surface(a,rect,true));
    check(!mouse(EventType::MouseMove,40,50));check(!mouse(EventType::MouseUp,40,50));
    check(!mouse(EventType::MouseDown,0,0));check(!mouse(EventType::MouseMove,40,50));check(!mouse(EventType::MouseUp,40,50));
    check(!mouse(EventType::MouseDown,30,40,1));check(!mouse(EventType::MouseUp,30,40,1));
    auto g=mouse(EventType::MouseDown,10,20);check(is(g,Phase::Begin,a)&&g->point.x==0&&g->point.y==0);
    check(!mouse(EventType::MouseDown,10,20));
    g=mouse(EventType::MouseMove,60,70);check(is(g,Phase::Move,a)&&g->point.x==.5f&&g->point.y==.5f);
    check(!mouse(EventType::MouseMove,200,200));
    g=mouse(EventType::MouseUp,110,120);check(is(g,Phase::End,a)&&g->point.x==1&&g->point.y==1);
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,a));
    check(is(input.surface(b,rect,true),Phase::Cancel,a));
    check(!mouse(EventType::MouseMove,50,60));check(!mouse(EventType::MouseUp,50,60));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(is(input.route(sample(EventType::FocusLost)),Phase::Cancel,b));
    check(!mouse(EventType::MouseUp,50,60));check(!input.route(sample(EventType::FocusGained)));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(is(input.route(sample(EventType::Resized)),Phase::Cancel,b));
    check(!mouse(EventType::MouseUp,50,60));check(!input.surface(b,rect,true));
    check(is(touch(EventType::TouchBegin,20,30,7),Phase::Begin,b));
    check(!touch(EventType::TouchBegin,40,50,8));
    check(!touch(EventType::TouchMove,60,70,8));
    check(!touch(EventType::TouchEnd,60,70,8));
    check(is(touch(EventType::TouchMove,60,70,7),Phase::Move,b));
    check(is(touch(EventType::TouchCancel,60,70,7),Phase::Cancel,b));
    check(!touch(EventType::TouchEnd,60,70,7));
    check(is(touch(EventType::TouchBegin,20,30,9),Phase::Begin,b));
    check(is(touch(EventType::TouchEnd,60,70,9),Phase::End,b));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(!touch(EventType::TouchBegin,20,30,10));
    check(!touch(EventType::TouchEnd,60,70,10));
    check(is(mouse(EventType::MouseUp,30,40),Phase::End,b));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(is(input.clear(),Phase::Cancel,b));check(!input.clear());
    check(!mouse(EventType::MouseUp,50,60));
    std::cout<<"MARKUP drawing input: "<<checks<<" checks passed\n";
}
