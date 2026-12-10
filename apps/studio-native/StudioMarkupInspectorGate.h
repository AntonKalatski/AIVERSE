#pragma once
// Local inspector admission for a reviewed MARKUP preview; no ECS mutation.
#include "engine/markup/MarkupFrameKey.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace aiverse::studio {
class StudioMarkupInspectorGate {
public:
    static constexpr std::size_t MaxCandidates=32;
    explicit StudioMarkupInspectorGate(markup::FrameKey frame={}):frame_(frame){}
    bool offer(std::uint64_t ref,std::uint64_t pixels,std::optional<bool> overlap,bool complete) {
        if(!frame_.valid()||!ref||std::uint32_t(ref)==UINT32_MAX||!pixels||
           !overlap||*overlap||!complete||refs_.size()>=MaxCandidates)return false;
        const auto id=std::to_string(ref);
        if(std::find(refs_.begin(),refs_.end(),id)!=refs_.end())return false;
        refs_.push_back(id);return true;
    }
    bool permits(markup::FrameKey current,const std::string& ref)const {
        return current.valid()&&current==frame_&&
            std::find(refs_.begin(),refs_.end(),ref)!=refs_.end();
    }
    const std::vector<std::string>& refs()const noexcept{return refs_;}
private:
    markup::FrameKey frame_{};
    std::vector<std::string> refs_;
};
} // namespace aiverse::studio
