#pragma once
// One-shot local Studio intent, not a capture owner or a verdict.
#include "engine/markup/MarkupFrameKey.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <cmath>

namespace aiverse::studio {
class StudioMarkupFreshRecheck {
public:
    using View=std::uintptr_t;
    struct Intent {
        View owner=0;
        std::string project,feedback,run,surface;
        double expires=0;
        double armedAt=0;
    };
    static constexpr double Lifetime=120.0;
    bool arm(View owner,std::string project,std::string feedback,std::string run,std::string surface,double now) {
        if(!owner||project.empty()||!hex(feedback,64)||!hex(run,32)||
           (surface!="game"&&surface!="scene")||!std::isfinite(now)||now<0||
           !std::isfinite(now+Lifetime)||now+Lifetime<=now)return false;
        clear();
        intent_=Intent{owner,std::move(project),std::move(feedback),std::move(run),std::move(surface),now+Lifetime,now};
        return true;
    }
    void clear() noexcept {intent_.reset();captureView_=0;lease_.clear();preview_.clear();frame_={};}
    void retire(View view) noexcept {
        if(intent_&&view&&(intent_->owner==view||captureView_==view))clear();
    }
    void cancelCapture(std::string_view surface) noexcept {
        if(intent_&&captureView_&&intent_->surface==surface)clear();
    }
    void expire(double now) noexcept {
        if(intent_&&(!std::isfinite(now)||now<intent_->armedAt||now>=intent_->expires))clear();
    }
    bool protectsRun(std::string_view project,std::string_view run,double now) noexcept {
        expire(now);
        return intent_&&intent_->project==project&&intent_->run==run;
    }
    bool begin(View view,bool focused,std::string_view project,std::string_view surface,
               std::string lease,double now) {
        expire(now);
        if(!intent_)return false;
        if(project!=intent_->project){clear();return false;}
        if(surface!=intent_->surface)return false;
        // A second start cannot reuse a previously bound intent.
        if(captureView_||!view||!focused||lease.empty()){clear();return false;}
        captureView_=view;lease_=std::move(lease);return true;
    }
    bool preview(View view,bool focused,std::string_view project,std::string_view surface,
                 std::string_view lease,std::string id,markup::FrameKey key,double now) {
        expire(now);
        if(!matches(view,focused,project,surface,lease)||id.empty()||!key.valid())return false;
        preview_=std::move(id);frame_=key;return true;
    }
    std::optional<Intent> take(View view,bool focused,std::string_view project,std::string_view surface,
                               std::string_view lease,std::string_view id,markup::FrameKey key,double now) {
        expire(now);
        if(!matches(view,focused,project,surface,lease)||preview_.empty()||preview_!=id||frame_!=key||!key.valid())return {};
        auto result=std::move(intent_);clear();return result;
    }
private:
    std::optional<Intent> intent_;
    View captureView_=0;
    std::string lease_,preview_;
    markup::FrameKey frame_{};
    static bool hex(std::string_view s,std::size_t n) noexcept {
        return s.size()==n&&s.find_first_not_of("0123456789abcdef")==std::string_view::npos;
    }
    bool matches(View view,bool focused,std::string_view project,std::string_view surface,std::string_view lease) const noexcept {
        return intent_&&view&&focused&&captureView_==view&&intent_->project==project&&intent_->surface==surface&&lease_==lease;
    }
};
} // namespace aiverse::studio
