// CPU-only contract for one explicitly admitted opaque receiver group.
// No resource ownership, game, lighting algorithm or GPU allocation.
#pragma once
#include <cstdint>

namespace aiverse::render {
struct CheckedSurfaceReceiverPlan {
    uint64_t sceneToken=0,geometryRevision=0;
    constexpr bool valid()const noexcept{return sceneToken&&geometryRevision;}
    bool operator==(const CheckedSurfaceReceiverPlan&)const=default;
};
enum class CheckedSurfacePass:uint8_t {Colour=1,Material=2,Surface=4};
class CheckedSurfaceReceiverFrame {
public:
    bool begin(CheckedSurfaceReceiverPlan plan)noexcept{
        if(!plan.valid()||plan_.valid())return false;
        plan_=plan;seen_=0;failed_=false;return true;
    }
    void encoded(CheckedSurfacePass pass,bool ok)noexcept{
        const auto bit=uint8_t(pass);
        if(!plan_.valid()||(bit!=1&&bit!=2&&bit!=4)||(seen_&bit)||!ok){
            failed_=true;return;
        }
        seen_|=bit;
    }
    // Additional members of the same checked scene (e.g. ModelDraw
    // displaced receivers) can poison the group without forging another
    // registration or consuming one of its three terrain callback bits.
    void invalidate()noexcept{failed_=true;}
    bool complete()const noexcept{return plan_.valid()&&seen_==7&&!failed_;}
    bool failed()const noexcept{return failed_;}
    CheckedSurfaceReceiverPlan plan()const noexcept{return plan_;}
    void clear()noexcept{plan_={};seen_=0;failed_=false;}
private:
    CheckedSurfaceReceiverPlan plan_{};
    uint8_t seen_=0;
    bool failed_=false;
};

// A replacement-terrain BVH is not an ordinary scene BVH. Its restriction
// persists across view departure until a genuinely newer ordinary packet is
// successfully published. A rejected registration must never light fallback
// with the replacement packet or allow the next view to reuse it.
class CheckedSurfaceOccluderPublication {
public:
    bool requiresChecked()const noexcept{return restricted_;}
    bool allowsOrdinaryPublication(uint64_t revision)const noexcept{
        return !restricted_||revision>plan_.geometryRevision;
    }
    void ordinaryPublished()noexcept{restricted_=false;plan_={};}
    bool checkedPublished(CheckedSurfaceReceiverPlan plan)noexcept{
        if(!plan.valid()||(restricted_&&plan.geometryRevision<=plan_.geometryRevision))return false;
        restricted_=true;plan_=plan;return true;
    }
    bool allowsChecked(CheckedSurfaceReceiverPlan plan)const noexcept{
        return !restricted_||(plan.valid()&&plan==plan_);
    }
    void leaveView()noexcept{plan_.sceneToken=0;}
private:
    bool restricted_=false;
    CheckedSurfaceReceiverPlan plan_{};
};
} // namespace aiverse::render
