#pragma once
// Owner-thread, local-only storage for a reviewed Object draft.
// Review IDs correlate a native review, not authentication or publication authority.
#include "engine/markup/MarkupFrameKey.h"
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace aiverse::studio {
struct StudioMarkupReviewBinding {
    std::string project, lease, previewId;
    markup::FrameKey frame{};
    std::uint64_t tick=0;
    bool valid() const noexcept {
        return !project.empty()&&!lease.empty()&&!previewId.empty()&&frame.valid();
    }
    friend bool operator==(const StudioMarkupReviewBinding&,const StudioMarkupReviewBinding&)=default;
};
template<class T> class StudioMarkupReviewedDraft {
public:
    struct Review {
        std::string id;
        StudioMarkupReviewBinding binding;
        T request, draft;
    };
    void clear() noexcept {review_.reset();}
    bool issue(std::string id,StudioMarkupReviewBinding binding,T request,T draft) {
        clear();
        if(id.empty()||!binding.valid())return false;
        review_.emplace(Review{std::move(id),std::move(binding),std::move(request),std::move(draft)});
        return true;
    }
    bool available(const std::string& id,const StudioMarkupReviewBinding& current) const {
        return review_&&current.valid()&&review_->id==id&&review_->binding==current;
    }
    // Consume on every attempt, including a stale binding. The caller must
    // independently establish trusted Scope and revalidate the real owner.
    std::optional<Review> take(const std::string& id,const StudioMarkupReviewBinding& current) {
        if(!available(id,current)){clear();return {};}
        auto result=std::move(review_);clear();return result;
    }
private:
    std::optional<Review> review_;
};
} // namespace aiverse::studio
