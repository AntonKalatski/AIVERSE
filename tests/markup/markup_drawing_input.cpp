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
    // A second finger turns the contact into a view gesture: the stroke is dropped, never completed.
    check(is(touch(EventType::TouchBegin,40,50,8),Phase::Cancel,b));
    check(!touch(EventType::TouchMove,60,70,8));
    check(!touch(EventType::TouchEnd,60,70,8));
    check(!touch(EventType::TouchMove,60,70,7));
    check(!touch(EventType::TouchCancel,60,70,7));
    check(!touch(EventType::TouchEnd,60,70,7));
    // A single finger that stays down after the pinch never starts a stroke.
    check(is(touch(EventType::TouchBegin,20,30,12),Phase::Begin,b));
    check(is(touch(EventType::TouchMove,30,40,12),Phase::Move,b));
    check(is(touch(EventType::TouchEnd,30,40,12),Phase::End,b));
    check(is(touch(EventType::TouchBegin,20,30,9),Phase::Begin,b));
    check(is(touch(EventType::TouchEnd,60,70,9),Phase::End,b));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(!touch(EventType::TouchBegin,20,30,10));
    check(!touch(EventType::TouchEnd,60,70,10));
    check(is(mouse(EventType::MouseUp,30,40),Phase::End,b));
    check(is(mouse(EventType::MouseDown,30,40),Phase::Begin,b));
    check(is(input.clear(),Phase::Cancel,b));check(!input.clear());
    check(!mouse(EventType::MouseUp,50,60));
    // Floating controls over the frame own presses under them; strokes may pass beneath.
    check(!input.surface(b,rect,true));
    input.setOccluders({{10,20,30,30}});
    check(!mouse(EventType::MouseDown,25,35));check(!mouse(EventType::MouseMove,60,70));check(!mouse(EventType::MouseUp,60,70));
    check(!touch(EventType::TouchBegin,25,35,11));check(!touch(EventType::TouchEnd,25,35,11));
    g=mouse(EventType::MouseDown,60,70);check(is(g,Phase::Begin,b));
    g=mouse(EventType::MouseMove,25,35);check(is(g,Phase::Move,b));
    check(is(mouse(EventType::MouseUp,25,35),Phase::End,b));
    input.setOccluders({});
    check(is(mouse(EventType::MouseDown,25,35),Phase::Begin,b));check(is(mouse(EventType::MouseUp,25,35),Phase::End,b));
    // Frozen-image view (zoom/pan): InputFlow actions, presentation only.
    {
        MarkupDrawingInput view;
        const auto ev=[&](EventType t,float x,float y,int button=0,std::int64_t id=0){return view.route(sample(t,x,y,button,id));};
        // Zoomed image is larger than the visible frame: clip (10,20,100,100), image 200x200.
        const ViewRect whole{-40,-30,200,200},clip{10,20,100,100};
        check(!view.surface(a,whole,true,clip));
        check(!view.takeView());
        Event w=sample(EventType::MouseWheel,60,70);w.wheelY=1;check(!view.route(w));
        auto d=view.takeView();check(d&&d->zoom>1.14f&&d->zoom<1.16f&&d->focusX==60&&d->focusY==70);
        check(!view.takeView());
        // Wheel outside the visible frame or over a floating control does nothing.
        w.x=5;w.y=5;check(!view.route(w));check(!view.takeView());
        view.setOccluders({{50,60,20,20}});w.x=60;w.y=70;check(!view.route(w));check(!view.takeView());
        view.setOccluders({});
        // Presses outside the clip never draw, although they are inside the image.
        check(!ev(EventType::MouseDown,0,0));check(!ev(EventType::MouseUp,0,0));
        // Middle drag pans and never draws.
        check(!ev(EventType::MouseDown,40,50,2));check(view.dragging());
        check(!ev(EventType::MouseMove,55,45,2));
        d=view.takeView();check(d&&d->zoom==1.f&&d->panX==15&&d->panY==-5);
        check(!ev(EventType::MouseUp,55,45,2));check(!view.dragging());
        // Right drag pans too.
        check(!ev(EventType::MouseDown,40,50,1));check(!ev(EventType::MouseMove,30,50,1));
        d=view.takeView();check(d&&d->panX==-10);check(!ev(EventType::MouseUp,30,50,1));
        // A stroke moving outside the visible frame keeps its last visible point.
        auto s=ev(EventType::MouseDown,60,70);check(is(s,Phase::Begin,a));
        check(!ev(EventType::MouseMove,150,150));
        s=ev(EventType::MouseUp,150,150);check(is(s,Phase::End,a)&&s->point.x==.5f&&s->point.y==.5f);
        // Same frame, new on-screen rect: no Begin replay, view request kept.
        w.x=60;w.y=70;check(!view.route(w));
        check(!view.surface(a,{-90,-80,300,300},true,clip));
        d=view.takeView();check(d&&d->zoom>1.f);
        // Pinch: two fingers spreading zoom in around their centre; two-finger drag pans.
        check(is(ev(EventType::TouchBegin,40,60,0,1),Phase::Begin,a));
        check(is(ev(EventType::TouchBegin,80,60,0,2),Phase::Cancel,a));
        check(!view.takeView());
        check(!ev(EventType::TouchMove,90,60,0,2));
        d=view.takeView();check(d&&d->zoom>1.2f&&d->zoom<1.3f&&d->focusX==65&&d->focusY==60);
        check(!ev(EventType::TouchMove,40,70,0,1));check(!ev(EventType::TouchMove,90,70,0,2));
        d=view.takeView();check(d&&d->panY>9.9f&&d->panY<10.1f);
        check(!ev(EventType::TouchEnd,40,70,0,1));check(!ev(EventType::TouchMove,95,75,0,2));
        check(!view.takeView());check(!ev(EventType::TouchEnd,95,75,0,2));
        // A new frame drops any pending view request.
        check(!view.route(w));check(!view.surface(b,whole,true,clip));check(!view.takeView());
        check(!view.route(sample(EventType::FocusLost)));check(!view.dragging());
    }
    std::cout<<"MARKUP drawing input: "<<checks<<" checks passed\n";
}
