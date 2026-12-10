#pragma once
// Presentation-only frozen-image gesture owner. InputFlow resolves the physical
// press/release; this adapter binds a semantic gesture to one visible frame.
#include "engine/markup/MarkupSession.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include <optional>
#include <stdexcept>

namespace aiverse::client {
namespace mdi = aiverse::lib::gameplay::inputflow;
class MarkupDrawingInput {
public:
    using Event=platform::Event;
    enum class Phase { Begin, Move, End, Cancel };
    struct Gesture {Phase phase; markup::FrameKey frame; markup::Point point;};
    static constexpr const char* context="Markup.Drawing";
    MarkupDrawingInput():adapter_(flow_) {
        using namespace mdi;
        if(!flow_.defineAction({"Markup.DrawMouse",ValueType::Boolean})||
           !flow_.defineAction({"Markup.DrawTouch",ValueType::Boolean}))
            throw std::logic_error("MARKUP drawing actions");
        InputContext ctx{context};
        ctx.bind("Markup.DrawMouse",{Device::MouseButton,0},{},{Trigger::pressed()});
        ctx.mappings.back().id=1;
        ctx.bind("Markup.DrawTouch",{Device::Touch,0,0},{},{Trigger::pressed()});
        ctx.mappings.back().id=2;
        if(!flow_.registerContext(std::move(ctx)))throw std::logic_error("MARKUP drawing context");
    }
    MarkupDrawingInput(const MarkupDrawingInput&)=delete;
    MarkupDrawingInput& operator=(const MarkupDrawingInput&)=delete;

    // Layout/FrameKey changes cancel a held stroke without resetting physical
    // levels. A held press cannot begin another stroke on the replacement image.
    std::optional<Gesture> surface(markup::FrameKey frame,markup::ViewRect rect,bool enabled) {
        const bool valid=enabled&&frame.valid()&&
            markup::imagePoint(rect,rect.x,rect.y).has_value();
        if(valid&&frame==frame_&&sameRect(rect,rect_)&&flow_.isContextActive(context))return {};
        auto old=cancel();
        frame_={};
        flow_.deactivateContext(context);(void)flow_.update(0);
        if(valid){frame_=frame;rect_=rect;flow_.activateContext(context);}
        return old;
    }
    std::optional<Gesture> clear(){return surface({}, {},false);}
    std::optional<Gesture> route(const Event& e) {
        using E=platform::EventType;
        if(e.type==E::FocusLost){
            auto old=cancel();adapter_.focusLost();(void)flow_.update(0);
            touch_.reset();focused_=false;return old;
        }
        if(e.type==E::FocusGained){focused_=true;return {};}
        if(!focused_)return {};
        if(e.type==E::Resized||e.type==E::KeyboardChanged)return clear();
        const bool mouse=e.type==E::MouseDown||e.type==E::MouseUp||e.type==E::MouseMove;
        const bool touch=e.type==E::TouchBegin||e.type==E::TouchMove||
            e.type==E::TouchEnd||e.type==E::TouchCancel;
        if(!mouse&&!touch)return {};
        if(touch){
            if(e.type==E::TouchBegin&&!touch_)touch_=e.touchId;
            if(!touch_||*touch_!=e.touchId)return {};
        }
        const bool matching=owner_&&(mouse?*owner_==Source::Mouse:*owner_==Source::Touch);
        adapter_.onEvent(e);
        const auto events=flow_.update(0);
        if(touch&&(e.type==E::TouchEnd||e.type==E::TouchCancel))touch_.reset();
        // Cancel, never complete, on a platform touch interruption.
        if(matching&&e.type==E::TouchCancel)return cancel();
        if(matching){
            for(const auto& a:events){
                if(!isOwnerAction(a.action))continue;
                if(a.phase==mdi::Phase::Canceled)return cancel();
                if(a.phase==mdi::Phase::Completed){
                    if(auto p=markup::imagePoint(rect_,e.x,e.y))last_=*p;
                    auto end=Gesture{Phase::End,frame_,last_};owner_.reset();return end;
                }
            }
            if(e.type==E::MouseMove||e.type==E::TouchMove){
                if(auto p=markup::imagePoint(rect_,e.x,e.y);p&&*p!=last_){
                    last_=*p;return Gesture{Phase::Move,frame_,last_};
                }
            }
            return {};
        }
        if(owner_||!frame_.valid())return {};
        for(const auto& a:events){
            if(a.phase!=mdi::Phase::Triggered)continue;
            const bool hitMouse=mouse&&a.action=="Markup.DrawMouse";
            const bool hitTouch=touch&&a.action=="Markup.DrawTouch";
            if(!hitMouse&&!hitTouch)continue;
            if(auto p=markup::imagePoint(rect_,e.x,e.y)){
                owner_=hitMouse?Source::Mouse:Source::Touch;last_=*p;
                return Gesture{Phase::Begin,frame_,last_};
            }
        }
        return {};
    }
private:
    enum class Source { Mouse, Touch };
    mdi::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
    std::optional<Source> owner_;
    std::optional<std::int64_t> touch_;
    markup::FrameKey frame_{};
    markup::ViewRect rect_{};
    markup::Point last_{};
    bool focused_=true;
    static bool sameRect(markup::ViewRect a,markup::ViewRect b){
        return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height;
    }
    bool isOwnerAction(const std::string& action)const{
        return owner_&&action==(*owner_==Source::Mouse?"Markup.DrawMouse":"Markup.DrawTouch");
    }
    std::optional<Gesture> cancel(){
        if(!owner_)return {};
        auto old=Gesture{Phase::Cancel,frame_,last_};owner_.reset();return old;
    }
};
} // namespace aiverse::client
