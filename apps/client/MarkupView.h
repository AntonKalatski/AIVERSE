#pragma once
// Presentation-only zoom/pan of the frozen MARKUP frame. Marks stay in
// normalized image coordinates; the game camera and paused state are untouched.
#include "engine/markup/MarkupSession.h"
#include <algorithm>
#include <cmath>

namespace aiverse::client {
struct MarkupView {
    static constexpr float MaxZoom=8.f;
    float zoom=1.f;
    float cx=.5f,cy=.5f; // image point shown at the centre of the fit rectangle
    bool zoomed() const noexcept {return zoom>1.001f;}
    void reset() noexcept {*this=MarkupView{};}
    // On-screen rectangle of the whole image; callers clip drawing and input to `fit`.
    markup::ViewRect apply(markup::ViewRect fit) const noexcept {
        const double w=fit.width*zoom,h=fit.height*zoom;
        return {fit.x+fit.width*.5f-cx*w,fit.y+fit.height*.5f-cy*h,w,h};
    }
    // Zoom by `factor`, keeping the image point under (sx,sy) in place.
    void zoomAt(markup::ViewRect fit,float factor,double sx,double sy) noexcept {
        if(!valid(fit)||!std::isfinite(factor)||factor<=0||!std::isfinite(sx)||!std::isfinite(sy))return;
        sx=std::clamp(sx,fit.x,fit.x+fit.width);sy=std::clamp(sy,fit.y,fit.y+fit.height);
        const auto r=apply(fit);
        const double u=(sx-r.x)/r.width,v=(sy-r.y)/r.height;
        zoom=std::clamp(zoom*factor,1.f,MaxZoom);
        cx=float(u-(sx-fit.x-fit.width*.5)/(fit.width*zoom));
        cy=float(v-(sy-fit.y-fit.height*.5)/(fit.height*zoom));
        clampCenter();
    }
    // Drag the image by a screen delta.
    void pan(markup::ViewRect fit,double dx,double dy) noexcept {
        if(!valid(fit)||!std::isfinite(dx)||!std::isfinite(dy))return;
        cx-=float(dx/(fit.width*zoom));cy-=float(dy/(fit.height*zoom));
        clampCenter();
    }
private:
    static bool valid(markup::ViewRect r) noexcept {
        return std::isfinite(r.x)&&std::isfinite(r.y)&&std::isfinite(r.width)&&std::isfinite(r.height)&&r.width>0&&r.height>0;
    }
    void clampCenter() noexcept {
        const float half=.5f/zoom;
        cx=std::clamp(cx,half,1.f-half);cy=std::clamp(cy,half,1.f-half);
        if(!zoomed()){zoom=1.f;cx=cy=.5f;}
    }
};
} // namespace aiverse::client
