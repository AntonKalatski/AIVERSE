#pragma once
// Camera-local PRISMA execution diagnostics; no pixel ownership inference.
#include "MarkupFrameKey.h"
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aiverse::markup {
struct PostEffectExecution {
    std::string id;
    bool authored=false,requested=false,prepared=false,encoded=false,degraded=false;
};
inline bool postEffectId(std::string_view id) noexcept {
    if(id.empty()||id.size()>64)return false;
    for(char c:id)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    return true;
}
struct PostExecution {
    FrameKey frame{};
    std::uint64_t viewId=0,sequence=0;
    std::uint32_t sourceWidth=0,sourceHeight=0;
    unsigned quality=0,compositorPasses=0;
    bool sceneReady=false,hdr=false,compositeEncoded=false,toneMapping=false,manualExposure=false;
    bool graphFallback=false,reactiveAccepted=false,velocityAccepted=false,truncated=false;
    float manualEV=0;
    std::vector<PostEffectExecution> effects;
    static constexpr std::size_t MaxEffects=64;
    bool matches(FrameKey current)const noexcept {
        return frame.valid()&&frame==current&&viewId&&sequence&&sourceWidth&&sourceHeight&&
            sourceWidth<=16384&&sourceHeight<=16384&&quality<=3&&effects.size()<=MaxEffects&&
            (!manualExposure||std::isfinite(manualEV));
    }
    void add(PostEffectExecution e) {
        if(effects.size()>=MaxEffects||!postEffectId(e.id)){truncated=true;return;}
        effects.push_back(std::move(e));
    }
};
// Called after the owner's resolve; a previous report must not be relabelled.
inline bool postExecutionMatches(FrameKey capture,std::uint64_t expectedView,std::uint64_t priorSequence,
        std::uint64_t reportedView,std::uint64_t reportedSequence,std::uint64_t reportedSerial,
        int outputWidth,int outputHeight) noexcept {
    return capture.valid()&&expectedView&&reportedView==expectedView&&reportedSequence&&
        reportedSequence!=priorSequence&&reportedSerial==capture.serial&&outputWidth==int(capture.width)&&
        outputHeight==int(capture.height);
}
inline std::optional<std::string> postExecutionReport(FrameKey current,const PostExecution& p) {
    if(!p.matches(current))return {};
    std::ostringstream out;out.imbue(std::locale::classic());
    out<<"\nPRISMA primary-camera execution (frame-wide CPU encoding evidence; NOT measured pixel contribution or GPU completion).\n";
    out<<"  view="<<p.viewId<<" sequence="<<p.sequence<<" scene="<<p.sourceWidth<<"x"<<p.sourceHeight
       <<" output="<<p.frame.width<<"x"<<p.frame.height<<" quality="<<p.quality
       <<" sceneReady="<<p.sceneReady<<" HDR="<<p.hdr<<" compositeEncoded="<<p.compositeEncoded<<"\n";
    out<<"  toneMappingEncoded="<<p.toneMapping<<" manualExposureEncoded="<<p.manualExposure;
    if(p.manualExposure)out<<" EV="<<p.manualEV;
    out<<" compositorPasses="<<p.compositorPasses<<" graphFallback="<<p.graphFallback
       <<" reactiveAccepted="<<p.reactiveAccepted<<" velocityAccepted="<<p.velocityAccepted<<"\n";
    for(const auto& e:p.effects) {
        if(!postEffectId(e.id))return {};
        out<<"  "<<e.id<<": authored="<<e.authored<<" requested="<<e.requested<<" prepared="<<e.prepared
           <<" encoded="<<e.encoded<<" degraded="<<e.degraded<<"\n";
    }
    if(p.truncated)out<<"  Effect list truncated or invalid ID omitted.\n";
    out<<"  Effects can share a composite pass; no per-region effect attribution is certified.\n";
    return out.str();
}
} // namespace aiverse::markup
