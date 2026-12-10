#pragma once
#include "engine/markup/MarkupFrameKey.h"
#include <array>
#include <cstdint>
#include <string_view>

namespace aiverse::studio {
struct StudioMarkupStateStamp {
    std::uint64_t checksum{},executedCommands{};
    friend bool operator==(const StudioMarkupStateStamp&,const StudioMarkupStateStamp&)=default;
};
// Native terminal evidence, not a second transaction or replay authority.
// Fixed-size so recording the successful owner's decision cannot allocate.
struct StudioMarkupObjectOutcome {
    enum class Kind : std::uint8_t { Accepted, RolledBack };
    Kind kind{};
    std::array<char,32> patchId{};
    markup::FrameKey beforeFrame{},finalFrame{};
    StudioMarkupStateStamp before{},final{};
    std::uint64_t tick=0;
    std::string_view id()const noexcept{return {patchId.data(),patchId.size()};}
    bool valid()const noexcept {
        if(id().find_first_not_of("0123456789abcdef")!=std::string_view::npos||
           !beforeFrame.valid()||!finalFrame.valid()||
           beforeFrame.epoch!=finalFrame.epoch||beforeFrame.width!=finalFrame.width||
           beforeFrame.height!=finalFrame.height||finalFrame.serial<=beforeFrame.serial)return false;
        if(kind==Kind::RolledBack)return final==before;
        return kind==Kind::Accepted&&before.executedCommands!=UINT64_MAX&&
            final.executedCommands==before.executedCommands+1;
    }
};
} // namespace aiverse::studio
