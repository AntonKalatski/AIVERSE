// Bottom control bar for renderbench --walk: a row of groups, each with a title, buttons (optional
// number-key shortcut) and at most one slider. Labels and actions are data supplied by the host;
// drawn with the engine's ImGuiLayer (engine UI font, Latin + Cyrillic), no other UI library.
// Input contract: while the mouse is released, clicks over the bar go to the bar and never capture the
// mouse-look; while mouse-look is captured, the bar is shown but only its keyboard shortcuts work.
#pragma once
#include "engine/render/ImGuiLayer.h"
#include "engine/platform/Platform.h"
#include "imgui.h"
#include <functional>
#include <string>
#include <vector>

namespace aiverse::bench {
struct WalkBar {
    struct Button {
        std::string label;
        int key=0;                              // 1..9: number key (0: none)
        std::function<void()> press;
        std::function<bool()> active;           // highlighted when true (optional)
    };
    struct Slider {
        std::string label, format="%.2f";
        float min=0, max=1, value=0;
        std::function<void(float)> change;      // called on every change by the user
    };
    struct Group {
        std::string id, title;
        std::vector<Button> buttons;
        bool hasSlider=false; Slider slider;
        bool visible=true;
    };
    std::vector<Group> groups;
    std::string help;                           // one line under the controls
    std::string hint;                           // centre-screen prompt (e.g. "E — свет"), empty: none
    std::function<void()> extra;               // host widgets on their own row (e.g. the tree timeline)
    std::function<void()> overlay;             // host window drawn even without the bar (walk stats)
    bool crosshair=true;                        // small dot in the centre while mouse-look is captured
    bool hideWhenLocked=false;                  // recipe walk.hideBarWhenLocked: only the crosshair while looking
    render::ImGuiLayer ui;
    bool ready=false, shown=true;
    ImVec2 panelMin{}, panelMax{};
    int64_t panelFinger=-1;

    bool init(gfx::Device& d,const std::string& fontPath) { ready=ui.init(d,fontPath.c_str(),17.0f);return ready; }
    void shutdown() { if(ready)ui.shutdown();ready=false; }
    Group& group(const std::string& id,const std::string& title) {
        for(auto& g:groups)if(g.id==id){g.title=title;return g;}
        groups.push_back({});groups.back().id=id;groups.back().title=title;return groups.back();
    }
    Group* find(const std::string& id) { for(auto& g:groups)if(g.id==id)return &g;return nullptr; }
    // Returns true when the event belongs to the bar (the host must not act on it).
    bool event(const platform::Event& e) {
        using platform::EventType;
        if(!ready||!shown)return false;
        if(e.type==EventType::KeyDown&&!e.repeat&&e.key>=platform::Key::Num1&&e.key<=platform::Key::Num9) {
            const int n=int(e.key)-int(platform::Key::Num0);
            for(auto& g:groups)if(g.visible)for(auto& b:g.buttons)if(b.key==n&&b.press){b.press();return true;}
        }
        const bool mouse=e.type==EventType::MouseMove||e.type==EventType::MouseDown||e.type==EventType::MouseUp||e.type==EventType::MouseWheel;
        const bool touch=e.type==EventType::TouchBegin||e.type==EventType::TouchMove||
                         e.type==EventType::TouchEnd||e.type==EventType::TouchCancel;
        if(touch) {
            if(e.type==EventType::TouchBegin) {
                if(panelFinger!=-1||e.x<panelMin.x||e.x>panelMax.x||e.y<panelMin.y||e.y>panelMax.y)return false;
                panelFinger=e.touchId;
            }
            if(e.touchId!=panelFinger)return false;
            ui.handleEvent(e);
            if(e.type==EventType::TouchEnd||e.type==EventType::TouchCancel)panelFinger=-1;
            return true;
        }
        if(e.type==EventType::FocusLost)panelFinger=-1;
        if(!mouse)return false;
        if(platform::pointerLocked())return false;   // mouse-look owns the pointer
        const bool wanted=ui.handleEvent(e);
        return wanted&&e.type!=EventType::MouseMove;
    }
    // Inside the open screen pass, after the post-processed scene.
    void draw(double dt) {
        if(!ready||(!shown&&!overlay))return;
        ui.newFrame(dt);
        const ImGuiViewport* vp=ImGui::GetMainViewport();
        const bool locked=platform::pointerLocked();
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x+vp->Size.x*0.5f,vp->Pos.y+vp->Size.y-10-platform::safeAreaInsets().bottom),ImGuiCond_Always,ImVec2(0.5f,1.0f));
        ImGui::SetNextWindowBgAlpha(locked?0.35f:0.6f);
        const ImGuiWindowFlags flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|
            ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|(locked?ImGuiWindowFlags_NoInputs:0);
        const bool bar=shown&&!(locked&&hideWhenLocked);
        if(!bar)panelMin=panelMax={};   // hidden: no panel area takes pointer events
        if(bar&&ImGui::Begin("##walkbar",nullptr,flags)) {
            panelMin=ImGui::GetWindowPos();
            const auto size=ImGui::GetWindowSize();
            panelMax={panelMin.x+size.x,panelMin.y+size.y};
            bool first=true;
            auto next=[&first]{if(!first)ImGui::SameLine();first=false;};   // one row of items
            for(auto& g:groups) {
                if(!g.visible)continue;
                if(platform::isTouchDevice()) {
                    if(g.id!="quality" && g.id!="time")continue;
                    first=true;
                } else if(!first){ImGui::SameLine();ImGui::TextDisabled("|");}
                ImGui::PushID(g.id.c_str());
                if(!g.title.empty()){next();ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(g.title.c_str());}
                for(size_t i=0;i<g.buttons.size();++i) {
                    auto& b=g.buttons[i];
                    const bool on=b.active&&b.active();
                    next();
                    if(on)ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                    const std::string text=b.key>0?b.label+"  ["+std::to_string(b.key)+"]":b.label;
                    ImGui::PushID(int(i));
                    if(ImGui::Button(text.c_str())&&b.press)b.press();
                    ImGui::PopID();
                    if(on)ImGui::PopStyleColor();
                }
                if(g.hasSlider) {
                    auto& s=g.slider;
                    if(!s.label.empty()){next();ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(s.label.c_str());}
                    next();ImGui::SetNextItemWidth(220);
                    if(ImGui::SliderFloat("##slider",&s.value,s.min,s.max,s.format.c_str())&&s.change)s.change(s.value);
                }
                ImGui::PopID();
            }
            if(extra&&!platform::isTouchDevice())extra();
            if(!platform::isTouchDevice()&&!help.empty())ImGui::TextDisabled("%s",help.c_str());
            ImGui::End();
        } else if(bar) ImGui::End();
        if(shown&&locked&&crosshair)ImGui::GetForegroundDrawList()->AddCircleFilled(ImVec2(vp->Pos.x+vp->Size.x*.5f,vp->Pos.y+vp->Size.y*.5f),2.5f,IM_COL32(255,255,255,170));
        if(shown&&!hint.empty()) {
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x+vp->Size.x*.5f,vp->Pos.y+vp->Size.y*.5f+28),ImGuiCond_Always,ImVec2(.5f,0));
            ImGui::SetNextWindowBgAlpha(.55f);
            if(ImGui::Begin("##walkhint",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoMove|
                            ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoInputs))
                ImGui::TextUnformatted(hint.c_str());
            ImGui::End();
        }
        if(overlay)overlay();
        ui.render();
    }
};
}
