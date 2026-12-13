#pragma once
// Presentation-only frozen-image gesture owner. InputFlow resolves the physical
// press/release; this adapter binds a semantic gesture to one visible frame.
#include "engine/markup/MarkupSession.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

namespace aiverse::client {
namespace mdi = aiverse::lib::gameplay::inputflow;
class MarkupDrawingInput {
public:
    using Event=platform::Event;
    enum class Phase { Begin, Move, End, Cancel };
    struct Gesture {Phase phase; markup::FrameKey frame; markup::Point point;};
    // Presentation-only view request for the frozen image (zoom/pan); never a stroke.
    struct ViewDelta {float zoom=1.f; float focusX=0,focusY=0; float panX=0,panY=0;
        bool any()const{return zoom!=1.f||panX!=0||panY!=0;}};
    static constexpr const char* context="Markup.Drawing";
    MarkupDrawingInput():adapter_(flow_) {
        using namespace mdi;
        if(!flow_.defineAction({"Markup.DrawMouse",ValueType::Boolean})||
           !flow_.defineAction({"Markup.DrawTouch",ValueType::Boolean})||
           !flow_.defineAction({"Markup.ViewWheel",ValueType::Axis1D})||
           !flow_.defineAction({"Markup.ViewDrag",ValueType::Boolean})||
           !flow_.defineAction({"Markup.ViewPinch",ValueType::Axis1D})||
           !flow_.defineAction({"Markup.ViewTouchPan",ValueType::Axis2D}))
            throw std::logic_error("MARKUP drawing actions");
        InputContext ctx{context};
        ctx.bind("Markup.DrawMouse",{Device::MouseButton,0},{},{Trigger::pressed()});
        ctx.mappings.back().id=1;
        ctx.bind("Markup.DrawTouch",{Device::Touch,0,0},{},{Trigger::pressed()});
        ctx.mappings.back().id=2;
        // Frozen-image view: wheel zooms, middle or right drag pans, pinch and
        // two-finger drag zoom/pan. Shared adapter codes 3/4/5 carry the gesture.
        ctx.bind("Markup.ViewWheel",{Device::MouseWheel,1},{},{},false);
        ctx.mappings.back().id=3;
        ctx.bind("Markup.ViewDrag",{Device::MouseButton,2},{},{},false);
        ctx.mappings.back().id=4;
        ctx.bind("Markup.ViewDrag",{Device::MouseButton,1},{},{},false);
        ctx.mappings.back().id=5;
        ctx.bind("Markup.ViewPinch",{Device::Touch,3,0},{},{},false);
        ctx.mappings.back().id=6;
        ctx.bind("Markup.ViewTouchPan",{Device::Touch,4,0},{},{},false);
        ctx.mappings.back().id=7;
        ctx.bind("Markup.ViewTouchPan",{Device::Touch,5,0},{mdi::Modifier::swapXY()},{},false);
        ctx.mappings.back().id=8;
        if(!flow_.registerContext(std::move(ctx)))throw std::logic_error("MARKUP drawing context");
    }
    MarkupDrawingInput(const MarkupDrawingInput&)=delete;
    MarkupDrawingInput& operator=(const MarkupDrawingInput&)=delete;

    // Layout/FrameKey changes cancel a held stroke without resetting physical
    // levels. A held press cannot begin another stroke on the replacement image.
    // `rect` is the whole image on screen (larger than `clip` when zoomed);
    // presses and moves outside `clip` (the visible frame) never draw.
    std::optional<Gesture> surface(markup::FrameKey frame,markup::ViewRect rect,bool enabled,
                                   std::optional<markup::ViewRect> clip={}) {
        const auto visible=clip.value_or(rect);
        const bool valid=enabled&&frame.valid()&&
            markup::imagePoint(rect,rect.x,rect.y).has_value()&&
            markup::imagePoint(visible,visible.x,visible.y).has_value();
        if(valid&&frame==frame_&&sameRect(rect,rect_)&&sameRect(visible,clip_)&&flow_.isContextActive(context))return {};
        auto old=cancel();
        // Same frame, new on-screen rectangle (zoom/pan/layout): keep the
        // context and the pending view request; only the held stroke ends.
        const bool keepContext=valid&&frame==frame_&&flow_.isContextActive(context);
        if(!keepContext)view_={};
        frame_={};
        if(!keepContext){flow_.deactivateContext(context);(void)flow_.update(0);}
        if(valid){frame_=frame;rect_=rect;clip_=visible;if(!keepContext)flow_.activateContext(context);}
        return old;
    }
    // Accumulated view request since the last call (applied by the host to its MarkupView).
    std::optional<ViewDelta> takeView(){
        if(!view_.any())return {};
        auto v=view_;view_={};return v;
    }
    bool dragging()const noexcept{return panning_;}
    std::optional<Gesture> clear(){return surface({}, {},false);}
    // Floating controls drawn over the frame (window coordinates). A press that
    // lands on one belongs to that control and never begins a stroke; a stroke
    // already in progress may pass under them. Updating them cancels nothing.
    void setOccluders(std::vector<markup::ViewRect> rects){occluders_=std::move(rects);}
    std::optional<Gesture> route(const Event& e) {
        using E=platform::EventType;
        if(e.type==E::FocusLost){
            auto old=cancel();adapter_.focusLost();(void)flow_.update(0);
            touch_.reset();touches_.clear();panning_=false;view_={};focused_=false;return old;
        }
        if(e.type==E::FocusGained){focused_=true;return {};}
        if(!focused_)return {};
        if(e.type==E::Resized||e.type==E::KeyboardChanged)return clear();
        const bool wheel=e.type==E::MouseWheel;
        const bool mouse=e.type==E::MouseDown||e.type==E::MouseUp||e.type==E::MouseMove;
        const bool touch=e.type==E::TouchBegin||e.type==E::TouchMove||
            e.type==E::TouchEnd||e.type==E::TouchCancel;
        if(!mouse&&!touch&&!wheel)return {};
        if(mouse||wheel){pointerX_=e.x;pointerY_=e.y;}
        // Every finger reaches the shared adapter (pinch needs two); only the
        // first finger of a single-finger contact may draw.
        bool drawFinger=false;
        if(touch){
            if(e.type==E::TouchBegin&&!touch_&&touches_.empty())touch_=e.touchId;
            drawFinger=touch_&&*touch_==e.touchId;
        }
        const bool wasMulti=touches_.size()>1;
        float pinchBefore=touchDistance();
        if(touch){
            if(e.type==E::TouchBegin||e.type==E::TouchMove)touches_[e.touchId]={e.x,e.y};
        }
        const bool matching=owner_&&(mouse?*owner_==Source::Mouse:touch&&drawFinger&&*owner_==Source::Touch);
        adapter_.onEvent(e);
        const auto events=flow_.update(0);
        if(touch&&(e.type==E::TouchEnd||e.type==E::TouchCancel)){
            touches_.erase(e.touchId);
            if(drawFinger)touch_.reset();
            if(touches_.empty())touch_.reset();
        }
        readView(e,wasMulti,pinchBefore);
        // A second finger turns the contact into a view gesture: drop the stroke.
        if(owner_&&*owner_==Source::Touch&&touches_.size()>1)return cancel();
        if(owner_&&*owner_==Source::Mouse&&panning_)return cancel();
        if(touch&&!drawFinger)return {};
        // Cancel, never complete, on a platform touch interruption.
        if(matching&&e.type==E::TouchCancel)return cancel();
        if(matching){
            for(const auto& a:events){
                if(!isOwnerAction(a.action))continue;
                if(a.phase==mdi::Phase::Canceled)return cancel();
                if(a.phase==mdi::Phase::Completed){
                    if(auto p=markup::imagePoint(rect_,e.x,e.y);p&&inside(clip_,e.x,e.y))last_=*p;
                    auto end=Gesture{Phase::End,frame_,last_};owner_.reset();return end;
                }
            }
            if(e.type==E::MouseMove||e.type==E::TouchMove){
                if(!inside(clip_,e.x,e.y))return {};
                if(auto p=markup::imagePoint(rect_,e.x,e.y);p&&*p!=last_){
                    last_=*p;return Gesture{Phase::Move,frame_,last_};
                }
            }
            return {};
        }
        if(owner_||!frame_.valid()||panning_||touches_.size()>1)return {};
        for(const auto& a:events){
            if(a.phase!=mdi::Phase::Triggered)continue;
            const bool hitMouse=mouse&&a.action=="Markup.DrawMouse";
            const bool hitTouch=touch&&a.action=="Markup.DrawTouch";
            if(!hitMouse&&!hitTouch)continue;
            if(occluded(e.x,e.y)||!inside(clip_,e.x,e.y))return {};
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
    markup::ViewRect rect_{},clip_{};
    struct Touch {float x=0,y=0;};
    std::map<std::int64_t,Touch> touches_;
    ViewDelta view_{};
    float pointerX_=0,pointerY_=0;
    bool panning_=false;
    markup::Point last_{};
    std::vector<markup::ViewRect> occluders_;
    bool focused_=true;
    static bool inside(markup::ViewRect r,float x,float y){
        return x>=r.x&&y>=r.y&&x<=r.x+r.width&&y<=r.y+r.height;
    }
    float touchDistance()const{
        if(touches_.size()!=2)return 0;
        const auto& a=touches_.begin()->second;const auto& b=std::next(touches_.begin())->second;
        return std::hypot(a.x-b.x,a.y-b.y);
    }
    mdi::Value value(const char* n)const{const auto* s=flow_.state(n);return s&&s->active?s->value:mdi::Value{};}
    // InputFlow resolves the semantic view actions; the event position only
    // anchors the zoom focus and the drag distance (presentation geometry).
    void readView(const Event& e,bool wasMulti,float pinchBefore){
        using E=platform::EventType;
        if(!frame_.valid()){panning_=false;return;}
        if(const float w=value("Markup.ViewWheel").x;w!=0&&inside(clip_,e.x,e.y)&&!occluded(e.x,e.y)){
            view_.zoom*=std::pow(1.15f,std::clamp(w,-10.f,10.f));view_.focusX=e.x;view_.focusY=e.y;
        }
        const bool drag=value("Markup.ViewDrag").actuated();
        if(drag&&!panning_&&e.type==E::MouseDown&&!owner_&&inside(clip_,e.x,e.y)&&!occluded(e.x,e.y)){
            panning_=true;dragX_=e.x;dragY_=e.y;
        } else if(panning_&&!drag) panning_=false;
        else if(panning_&&e.type==E::MouseMove){
            view_.panX+=e.x-dragX_;view_.panY+=e.y-dragY_;dragX_=e.x;dragY_=e.y;
        }
        if(touches_.size()==2&&wasMulti){
            const float pinch=value("Markup.ViewPinch").x;
            const auto pan=value("Markup.ViewTouchPan");
            const auto& a=touches_.begin()->second;const auto& b=std::next(touches_.begin())->second;
            if(pinch!=0&&pinchBefore>1.f){
                view_.zoom*=std::clamp((pinchBefore+pinch)/pinchBefore,.25f,4.f);
                view_.focusX=(a.x+b.x)*.5f;view_.focusY=(a.y+b.y)*.5f;
            }
            view_.panX+=pan.x;view_.panY+=pan.y;
        }
    }
    float dragX_=0,dragY_=0;
    bool occluded(float x,float y)const{
        for(const auto& r:occluders_)
            if(x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height)return true;
        return false;
    }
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
