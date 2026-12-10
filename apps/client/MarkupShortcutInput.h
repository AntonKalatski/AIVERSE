#pragma once
// Standalone Debug MARKUP shortcut owner. Physical samples are normalized by
// the canonical platform adapter; semantic actions do not own pause or capture.
#include "engine/platform/EnhancedInputAdapter.h"
#include <array>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

namespace aiverse::client {
namespace mfi = aiverse::lib::gameplay::inputflow;
class MarkupShortcutInput {
public:
    using Key=platform::Key;
    using Event=platform::Event;
    enum class Command { None, Toggle, Clip, Close };
    struct Result { Command command=Command::None; bool consumed=false; };
    static constexpr std::array<const char*,3> contexts{"Markup.Shortcuts","Markup.Clip","Markup.Modal"};
    static constexpr std::array<std::uint64_t,3> ids{1,2,3};
    static constexpr std::array<Key,3> defaults{Key::F9,Key::F10,Key::Escape};
    static constexpr const char* touchContext="Markup.Entry";
    MarkupShortcutInput():adapter_(flow_) {
        using namespace mfi;
        constexpr std::array<const char*,3> names{"Markup.Toggle","Markup.ClipToggle","Markup.Close"};
        for(std::size_t i=0;i<names.size();++i){
            if(!flow_.defineAction({names[i],ValueType::Boolean}))throw std::logic_error("MARKUP input action");
            InputContext ctx{contexts[i]};
            ctx.bind(names[i],{Device::Keyboard,int(defaults[i])},{},{Trigger::pressed()});
            ctx.mappings.back().id=ids[i];
            if(!flow_.registerContext(std::move(ctx)))throw std::logic_error("MARKUP input context");
        }
        if(!flow_.defineAction({"Markup.TouchOpen",ValueType::Boolean}))throw std::logic_error("MARKUP touch action");
        InputContext touch{touchContext};
        touch.bind("Markup.TouchOpen",{Device::Touch,0,0},{},{Trigger::pressed()});
        touch.mappings.back().id=4;
        if(!flow_.registerContext(std::move(touch)))throw std::logic_error("MARKUP touch context");
        flow_.activateContext(contexts[0]);
    }
    MarkupShortcutInput(const MarkupShortcutInput&)=delete;
    MarkupShortcutInput& operator=(const MarkupShortcutInput&)=delete;
    // Use stable mapping IDs, never write gameplay or project input profiles.
    bool configure(const std::array<Key,3>& keys) {
        for(auto key:keys)if(key<=Key::Unknown||key>=Key::Count)return false;
        if(keys[0]==keys[1]||keys[0]==keys[2]||keys[1]==keys[2])return false;
        auto staged=flow_;
        for(std::size_t i=0;i<keys.size();++i)
            if(!staged.rebind(contexts[i],ids[i],{mfi::Device::Keyboard,int(keys[i])}))return false;
        flow_=std::move(staged);
        return true;
    }
    void reset() {
        adapter_.focusLost();(void)flow_.update(0);
        capturedKeys_.clear();touch_.reset();focused_=false;
    }
    // touchHit is ordinary widget hit-testing, not an action binding. Only the
    // finger admitted to the entry widget is forwarded to this separate context.
    // Its terminal event stays captured even if MARKUP is already closed.
    Result route(const Event& e,bool modal,bool clipAllowed,bool touchHit=false) {
        using E=platform::EventType;
        if(e.type==E::FocusLost){reset();return {};}
        if(e.type==E::FocusGained){focused_=true;return {};}
        if(!focused_)return {};
        context(contexts[1],!modal&&clipAllowed);
        context(contexts[2],modal);
        context(touchContext,!modal);
        if(e.type==E::KeyDown||e.type==E::KeyUp){
            if(e.type==E::KeyDown&&e.repeat)return {Command::None,capturedKeys_.contains(e.key)};
            const bool captured=capturedKeys_.contains(e.key);
            adapter_.onEvent(e);
            const auto command=triggered();
            if(e.type==E::KeyUp){capturedKeys_.erase(e.key);return {Command::None,captured};}
            if(command!=Command::None)capturedKeys_.insert(e.key);
            return {command,captured||command!=Command::None};
        }
        const bool touchEvent=e.type==E::TouchBegin||e.type==E::TouchMove||
            e.type==E::TouchEnd||e.type==E::TouchCancel;
        if(!touchEvent)return {};
        if(e.type==E::TouchBegin&&!touch_&&!modal&&touchHit)touch_=e.touchId;
        if(!touch_||*touch_!=e.touchId)return {};
        adapter_.onEvent(e);
        const auto command=triggered();
        if(e.type==E::TouchEnd||e.type==E::TouchCancel)touch_.reset();
        return {command,true};
    }
private:
    mfi::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
    std::set<Key> capturedKeys_;
    std::optional<std::int64_t> touch_;
    bool focused_=true;
    void context(const char* name,bool enabled){
        if(enabled&&!flow_.isContextActive(name))flow_.activateContext(name);
        else if(!enabled&&flow_.isContextActive(name))flow_.deactivateContext(name);
    }
    Command triggered(){
        Command result=Command::None;
        for(const auto& event:flow_.update(0)){
            if(event.phase!=mfi::Phase::Triggered)continue;
            if(event.action=="Markup.Toggle"||event.action=="Markup.TouchOpen")result=Command::Toggle;
            else if(event.action=="Markup.Close"&&result==Command::None)result=Command::Close;
            else if(event.action=="Markup.ClipToggle"&&result==Command::None)result=Command::Clip;
        }
        return result;
    }
};
} // namespace aiverse::client
