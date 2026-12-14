// A pointer gesture that starts in a Studio window which is not the key window
// (an agent's background click, or a person's click into an inactive window that
// accepts the first mouse) still belongs to the WebView it was pressed in.
// The host treats that WebView as focused for its panel-input samples while the
// button is held and for a short grace after release, so a dock tab, splitter or
// workbench drag resolves through InputFlow without making Studio active.
// Only gestures that BEGAN in the background qualify: a foreground gesture keeps
// the normal rule and is cancelled when its window loses key focus. Keys are
// never granted here (an inactive window receives no key events).
#pragma once
#include <cstdint>

namespace aiverse::studio {

class StudioBackgroundPointer {
public:
    static constexpr double Grace=0.75;      // seconds after release for trailing samples
    static constexpr double MaxHeld=30.0;    // a stuck "held" state expires
    void press(std::uintptr_t view,bool windowKey,double now){
        view_=windowKey?0:view;
        held_=!windowKey;
        since_=now;
    }
    void release(std::uintptr_t view,double now){
        if(view!=view_||!held_)return;
        held_=false;
        since_=now;
    }
    /** The window became key, closed, or another view took the pointer. */
    void cancel(std::uintptr_t view){ if(view==view_){view_=0;held_=false;} }
    bool owns(std::uintptr_t view,double now) const {
        if(!view||view!=view_)return false;
        return held_?now-since_<=MaxHeld:now-since_<=Grace;
    }
private:
    std::uintptr_t view_=0;
    bool held_=false;
    double since_=0;
};

}
