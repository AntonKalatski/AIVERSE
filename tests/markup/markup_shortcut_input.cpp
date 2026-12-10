#include "apps/client/MarkupShortcutInput.h"
#include <cstdlib>
#include <iostream>
using aiverse::client::MarkupShortcutInput;
using aiverse::platform::Event;
using aiverse::platform::EventType;
using aiverse::platform::Key;
using Command=MarkupShortcutInput::Command;
static unsigned checks=0;
static void check(bool ok){if(!ok){std::cerr<<"MARKUP shortcut check "<<checks+1<<" failed\n";std::abort();}++checks;}
static Event key(EventType type,Key value,bool repeat=false){Event e{};e.type=type;e.key=value;e.repeat=repeat;return e;}
static Event touch(EventType type,std::int64_t id){Event e{};e.type=type;e.touchId=id;return e;}
int main(){
    MarkupShortcutInput input;
    const auto down=[&](Key k,bool modal=false,bool clip=true,bool repeat=false){return input.route(key(EventType::KeyDown,k,repeat),modal,clip);};
    const auto up=[&](Key k,bool modal=false){return input.route(key(EventType::KeyUp,k),modal,true);};
    check(down(Key::F9).command==Command::Toggle);
    auto r=down(Key::F9,true,true,true);check(r.command==Command::None&&r.consumed);
    check(down(Key::F9,true).command==Command::None);
    check(up(Key::F9,true).consumed);
    check(down(Key::F9,true).command==Command::Toggle);check(up(Key::F9).consumed);
    check(!down(Key::Escape).consumed);
    check(down(Key::Escape,true).command==Command::None); // held before modal admission
    check(!up(Key::Escape,true).consumed);
    check(down(Key::Escape,true).command==Command::Close);check(up(Key::Escape).consumed);
    check(down(Key::F10,false,false).command==Command::None);
    check(down(Key::F10,false,true).command==Command::None); // held before clip eligibility
    check(!up(Key::F10).consumed);
    check(down(Key::F10).command==Command::Clip);
    check(up(Key::F10,true).consumed);
    check(down(Key::F10,true).command==Command::None);(void)up(Key::F10,true);
    check(!down(Key::A).consumed);check(!up(Key::A).consumed);
    check(!input.route(touch(EventType::TouchBegin,9),false,true,false).consumed);
    r=input.route(touch(EventType::TouchBegin,10),false,true,true);
    check(r.command==Command::Toggle&&r.consumed);
    check(input.route(touch(EventType::TouchMove,10),true,true).consumed);
    check(!input.route(touch(EventType::TouchBegin,11),true,true,true).consumed);
    check(input.route(touch(EventType::TouchEnd,10),false,true).consumed);
    r=input.route(touch(EventType::TouchBegin,12),false,true,true);check(r.command==Command::Toggle);
    check(input.route(touch(EventType::TouchCancel,12),true,true).consumed);
    check(!input.route(touch(EventType::TouchEnd,12),false,true).consumed);
    check(down(Key::F9).command==Command::Toggle);
    Event lost{};lost.type=EventType::FocusLost;(void)input.route(lost,true,true);
    check(down(Key::F9,true).command==Command::None);
    Event gained{};gained.type=EventType::FocusGained;(void)input.route(gained,true,true);
    check(down(Key::F9,true,true,true).command==Command::None);
    check(down(Key::F9,true).command==Command::Toggle);(void)up(Key::F9);
    check(!input.configure({Key::F8,Key::F8,Key::Escape}));
    check(!input.configure({Key::Unknown,Key::F7,Key::F6}));
    check(input.configure({Key::F8,Key::F7,Key::F6}));
    check(!down(Key::F9).consumed);(void)up(Key::F9);
    check(down(Key::F8).command==Command::Toggle);check(up(Key::F8,true).consumed);
    check(down(Key::F6,true).command==Command::Close);(void)up(Key::F6);
    check(down(Key::F7).command==Command::Clip);(void)up(Key::F7);
    std::cout<<"MARKUP shortcuts: "<<checks<<" checks passed\n";
}
