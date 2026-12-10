#pragma once
// MARKUP observes the existing PRISMA motion-reactive mask. Its red
// channel is a conservative suppression weight, NOT alpha or ownership.
#include "MarkupSession.h"
#include "MarkupAlphaStats.h"
#include <memory>

namespace aiverse::markup {
struct ReactiveDrawCounts {
    std::uint32_t rigid=0,animated=0,mesh=0,water=0,callbacks=0;
};
struct ReactiveCoverage {
    FrameKey frame{};
    ReactiveDrawCounts draws{};
    bool done=false;
    std::vector<std::uint8_t> weights;
    bool available(FrameKey current)const noexcept {
        return done&&frame.valid()&&current==frame&&validUiAlphaSize(frame.width,frame.height)&&
            weights.size()==std::size_t(frame.width)*frame.height;
    }
    std::optional<Unorm8RegionStats> inspect(FrameKey current,const Stroke& stroke,std::uint64_t& budget)const {
        if(!available(current))return {};
        const auto b=diagnosticMarkBounds(frame,stroke);
        if(!b)return {};
        const auto low=[](float v,std::uint32_t extent) {
            return std::uint32_t(std::floor(double(std::clamp(v,0.f,1.f))*extent));
        };
        const auto high=[](float v,std::uint32_t extent) {
            return std::uint32_t(std::ceil(double(std::clamp(v,0.f,1.f))*extent));
        };
        return inspectUnorm8Region(frame.width,frame.height,weights,
            low(b->left,frame.width),low(b->top,frame.height),
            high(b->right,frame.width),high(b->bottom,frame.height),budget);
    }
};
inline std::optional<std::string> reactiveCoverageReport(const Annotation& a,const ReactiveCoverage& m) {
    if(!a.frame.valid()||m.frame!=a.frame||a.strokes.empty()||a.strokes.size()>Session::MaxStrokes)return {};
    std::ostringstream out;
    out<<"\nPRISMA motion-reactive mask (conservative suppression weights; NOT opacity, colour contribution or IDs).\n";
    out<<"  Encoded frame-wide providers: rigid draws="<<m.draws.rigid
       <<" animated draws="<<m.draws.animated<<" immediate mesh draws="<<m.draws.mesh
       <<" (water subset="<<m.draws.water<<") extension callbacks invoked="<<m.draws.callbacks<<"\n";
    if(!m.available(a.frame)) {
        out<<"  Mask readback: "<<(m.done?"unavailable":"pending")<<".\n";
        return out.str();
    }
    out<<"  Native red-channel UNORM8; bounding rectangles, arrow-tip 5-pixel radius bounds, pen bounds expanded by 2 pixels.\n";
    std::uint64_t budget=16000000;
    for(std::size_t i=0;i<a.strokes.size();++i) {
        const auto s=m.inspect(a.frame,a.strokes[i],budget);
        out<<"  Region "<<i+1<<": ";
        if(!s){out<<"unavailable (invalid/empty region or work limit)\n";continue;}
        out<<"pixels="<<s->pixels<<" zero="<<s->pixels-s->intermediate-s->saturated
           <<" intermediate="<<s->intermediate<<" saturated="<<s->saturated
           <<" maxWeight8="<<unsigned(s->maxValue)<<" weightSum8="<<s->sum<<"\n";
    }
    out<<"  Zero weight does not prove absence of translucency. Water/particle/material source IDs and exact final pixel coverage are not certified.\n";
    return out.str();
}
} // namespace aiverse::markup
