#pragma once
// Owner-thread capability for an explicitly admitted local Studio Object
// transaction. This is not a simulation owner, Session, or remote token.
#include <cstdint>

namespace aiverse::livepatch {
class StudioObjectAuthority {
public:
    StudioObjectAuthority()=default;
    StudioObjectAuthority(const StudioObjectAuthority&)=delete;
    StudioObjectAuthority& operator=(const StudioObjectAuthority&)=delete;
    bool acquire(const void* owner,std::uint64_t tick,bool eligible) noexcept {
        if(locked()||!owner||!eligible)return false;
        owner_=owner;tick_=tick;return true;
    }
    bool permits(const void* owner,std::uint64_t tick,bool eligible)const noexcept {
        return locked()&&owner==owner_&&tick==tick_&&eligible;
    }
    bool release(const void* owner,std::uint64_t tick,bool resolved) noexcept {
        if(!permits(owner,tick,resolved))return false;
        owner_=nullptr;tick_=0;return true;
    }
    bool locked()const noexcept{return owner_!=nullptr;}
private:
    const void* owner_=nullptr;
    std::uint64_t tick_=0;
};
} // namespace aiverse::livepatch
