#pragma once
#include "engine/markup/MarkupFrameKey.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace aiverse::studio {
// Receipt for delivery to one trusted native view, not proof of human attention.
class StudioMarkupFrameDelivery {
public:
    void clear() noexcept {view_=0;lease_.clear();frame_={};}
    bool record(std::uintptr_t view,std::string_view lease,markup::FrameKey frame) {
        clear();
        if(!view||lease.empty()||lease.size()>48||!frame.valid())return false;
        lease_=lease;view_=view;frame_=frame;return true;
    }
    bool matches(std::uintptr_t view,std::string_view lease,markup::FrameKey frame)const noexcept {
        return view&&view==view_&&lease==lease_&&frame.valid()&&frame==frame_;
    }
private:
    std::uintptr_t view_=0;
    std::string lease_;
    markup::FrameKey frame_{};
};
} // namespace aiverse::studio
