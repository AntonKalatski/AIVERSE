#pragma once
// MARKUP Stage 11A: conservative bounds of actual RmlUi draw submissions.
// Bounds and optional real linear-layer alpha, not proof of element identity or final colour.
#include "MarkupSession.h"
#include "MarkupAlphaStats.h"
#include <memory>

namespace aiverse::markup {

// The RHI completion callback runs on the graphics owner thread. No GPU
// handle or borrowed scene/UI pointer is retained by this shared snapshot.
struct UiAlphaEvidence {
    FrameKey frame{};
    bool done=false;
    std::vector<std::uint8_t> alpha;
    bool available(FrameKey current)const noexcept {
        return done&&frame.valid()&&current==frame&&validUiAlphaSize(frame.width,frame.height)&&
            alpha.size()==std::size_t(frame.width)*frame.height;
    }
    std::optional<UiAlphaStats> inspect(FrameKey current,const Stroke& stroke,std::uint64_t& budget)const {
        if(!available(current))return {};
        const auto b=diagnosticMarkBounds(frame,stroke);
        if(!b)return {};
        const auto floorPixel=[](float v,std::uint32_t extent) {
            return std::uint32_t(std::floor(double(std::clamp(v,0.f,1.f))*extent));
        };
        const auto ceilPixel=[](float v,std::uint32_t extent) {
            return std::uint32_t(std::ceil(double(std::clamp(v,0.f,1.f))*extent));
        };
        return inspectUiAlpha(frame.width,frame.height,alpha,
            floorPixel(b->left,frame.width),floorPixel(b->top,frame.height),
            ceilPixel(b->right,frame.width),ceilPixel(b->bottom,frame.height),budget);
    }
};

struct UiCoverage {
    FrameKey frame{};
    static constexpr std::size_t MaxBounds=512;
    std::vector<Bounds> regions; // normalized, top-down framebuffer coordinates
    bool recorded=false, fullFrame=false;
    std::uint32_t draws=0;
    std::shared_ptr<UiAlphaEvidence> alphaEvidence;

    // Uncertain transforms or capacity overflow conservatively cover the frame.
    void uncertain() {
        fullFrame=true;
        regions.clear();
    }
    void add(double left,double top,double right,double bottom,bool transformed=false) {
        if(draws!=UINT32_MAX)++draws;
        if(fullFrame)return;
        if(!frame.valid()||transformed||!std::isfinite(left)||!std::isfinite(top)||
           !std::isfinite(right)||!std::isfinite(bottom)||left>right||top>bottom) {
            uncertain();return;
        }
        // Expand by a pixel for rasterization and floating-point rounding;
        // clipping/alpha are deliberately ignored (false positives allowed).
        const double w=frame.width,h=frame.height;
        left-=1;top-=1;right+=1;bottom+=1;
        if(right<0||bottom<0||left>w||top>h)return;
        if(regions.size()>=MaxBounds){uncertain();return;}
        regions.push_back({float(std::clamp(left/w,0.,1.)),float(std::clamp(top/h,0.,1.)),
                           float(std::clamp(right/w,0.,1.)),float(std::clamp(bottom/h,0.,1.))});
    }
    bool matches(FrameKey current)const noexcept {
        return recorded&&frame.valid()&&frame==current;
    }
    // nullopt means no certified same-frame bounds or invalid mark.
    std::optional<bool> possibleOverlap(FrameKey current,const Stroke& stroke)const {
        if(!matches(current))return {};
        const auto b=diagnosticMarkBounds(frame,stroke);
        if(!b)return {};
        if(fullFrame)return true;
        for(const auto& region:regions)
            if(b->left<=region.right&&b->right>=region.left&&b->top<=region.bottom&&b->bottom>=region.top)
                return true;
        return false;
    }
};

inline std::optional<std::string> uiCoverageReport(const Annotation& a,const UiCoverage& ui) {
    if(!ui.matches(a.frame)||a.strokes.empty()||a.strokes.size()>Session::MaxStrokes)return {};
    std::ostringstream out;
    out<<"\nRmlUi submitted geometry: "<<ui.draws<<" draws; conservative draw bounds (not element IDs).\n";
    if(ui.fullFrame)out<<"  Bounds uncertain: conservatively cover the full frame.\n";
    const bool alphaReady=ui.alphaEvidence&&ui.alphaEvidence->available(a.frame);
    if(alphaReady)out<<"  Linear layer alpha: native UNORM8 texels, region bounding rectangles (not element IDs).\n";
    else out<<"  Linear layer alpha: "<<(ui.alphaEvidence&&ui.alphaEvidence->frame==a.frame&&!ui.alphaEvidence->done?"pending":"unavailable")<<".\n";
    std::uint64_t alphaBudget=16000000;
    for(std::size_t i=0;i<a.strokes.size();++i) {
        const auto overlap=ui.possibleOverlap(a.frame,a.strokes[i]);
        out<<"  Region "<<i+1<<": "<<(!overlap?"unknown":*overlap?"possible RmlUi overlap; opaque owner may be behind UI":"no RmlUi draw bounds overlap")<<"\n";
        if(alphaReady) {
            const auto stats=ui.alphaEvidence->inspect(a.frame,a.strokes[i],alphaBudget);
            if(stats)out<<"    Alpha bounds pixels="<<stats->pixels
                <<" zero="<<stats->pixels-stats->partial-stats->opaque
                <<" partial="<<stats->partial<<" opaque="<<stats->opaque
                <<" maxAlpha8="<<unsigned(stats->maxAlpha)<<" alphaSum8="<<stats->alphaSum<<"\n";
            else out<<"    Alpha bounds unavailable (empty/invalid region or work limit).\n";
        }
    }
    out<<"  Other HUD/overlays, transparent scene and post-processing are not certified.\n";
    return out.str();
}

} // namespace aiverse::markup
