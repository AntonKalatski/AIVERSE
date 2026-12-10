#pragma once
// Static rigid box batch registration in a host-owned physics scene.
// This is a runtime resource lease, not an ECS state store or physics solver.
#include "engine/physics/StaticBoxOrientation.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::physics {
struct StaticBoxInput {
    std::array<double,3> centerM{}, halfExtentsM{};
    StaticBoxAxes axes=kStaticBoxIdentity; // local basis vectors, Y-up world
};
struct StaticBoxBody {
    std::array<float,3> position{}, size{};
    std::array<float,4> rotation{0,0,0,1}; // x,y,z,w
};
inline constexpr std::size_t kStaticBoxBatchLimit = 4096;

// Y-up metres, rigid orientation. Reject thin boxes and descriptor conversion
// that would move a requested corner coordinate by more than 1 mm.
inline bool prepareStaticBoxes(const std::array<double,3>& translation,
                               const std::vector<StaticBoxInput>& boxes,
                               std::vector<StaticBoxBody>& out) {
    if (boxes.empty() || boxes.size() > kStaticBoxBatchLimit) return false;
    for (double t : translation) if (!std::isfinite(t) || std::abs(t) > 100000) return false;
    std::vector<StaticBoxBody> next;
    next.reserve(boxes.size());
    for (const auto& b : boxes) {
        StaticBoxBody d;
        StaticBoxAxes actual;
        if(!static_box_detail::rotation(b.axes,d.rotation,actual))return false;
        std::array<double,3> center{};
        for (std::size_t a=0; a<3; ++a) {
            const double c=b.centerM[a]+translation[a], h=b.halfExtentsM[a];
            if (!std::isfinite(b.centerM[a]) || !std::isfinite(h) || h<0.005 || h>10000 ||
                !std::isfinite(c) || std::abs(c)>100000) return false;
            center[a]=c;
            d.position[a]=static_cast<float>(c); d.size[a]=static_cast<float>(2*h);
        }
        // The entire world OBB must fit the backend coordinate envelope
        // (SPATIUM world extent). Worst corner error per coordinate
        // (including quaternion conversion).
        const auto extent=spatial::obbWorldExtent<double>(b.axes,b.halfExtentsM);
        for(std::size_t a=0;a<3;++a) {
            double error=std::abs(double(d.position[a])-center[a]);
            for(std::size_t i=0;i<3;++i)
                error+=std::abs(actual[i][a]*(double(d.size[i])/2)-b.axes[i][a]*b.halfExtentsM[i]);
            if(std::abs(center[a])+extent[a]>100000||error>0.001)return false;
        }
        next.push_back(d);
    }
    // Reject overlapping interiors in source-local coordinates. Shared faces
    // are intentional; 1 nm numerical noise is tolerated, not a contact margin.
    for (std::size_t i=0; i<boxes.size(); ++i) for (std::size_t j=0; j<i; ++j) {
        const auto& x=boxes[i];const auto& y=boxes[j];
        if(static_box_detail::interiorsOverlap(x.centerM,x.axes,x.halfExtentsM,y.centerM,y.axes,y.halfExtentsM))return false;
    }
    std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){
        if(a.position!=b.position)return a.position<b.position;
        if(a.size!=b.size)return a.size<b.size;
        return a.rotation<b.rotation;
    });
    out.swap(next);
    return true;
}

// Backend wraps the existing scene; it must outlive the lease and run on the
// scene owner thread. createStatic returns 0 on refusal, destroy tolerates
// dead handles. Host erases the lease at its ECS structural barrier, before
// destroying the scene. The handles are transient and must not be serialized.
template<class Backend>
class StaticBoxBatch {
public:
    explicit StaticBoxBatch(Backend backend) : backend_(backend) {}
    ~StaticBoxBatch() { detach(); }
    StaticBoxBatch(const StaticBoxBatch&)=delete;
    StaticBoxBatch& operator=(const StaticBoxBatch&)=delete;
    StaticBoxBatch(StaticBoxBatch&&)=delete;
    StaticBoxBatch& operator=(StaticBoxBatch&&)=delete;

    bool attach(const std::array<double,3>& translation,const std::vector<StaticBoxInput>& boxes,
                std::uint32_t ownerToken) {
        if (!handles_.empty() || ownerToken==0) return false;
        std::vector<StaticBoxBody> plan;
        if (!prepareStaticBoxes(translation,boxes,plan)) return false;
        const auto count=backend_.bodyCount(), limit=backend_.maxBodies();
        if (count>limit || plan.size()>limit-count) return false;
        handles_.reserve(plan.size()); // no vector allocation after create
        try {
            for (const auto& d : plan) {
                const auto h=backend_.createStatic(d,ownerToken);
                if (!h) { detach(); return false; }
                handles_.push_back(h);
            }
        } catch (...) {
            detach();
            throw;
        }
        return true;
    }
    void detach() {
        for (auto it=handles_.rbegin(); it!=handles_.rend(); ++it) backend_.destroy(*it);
        handles_.clear();
    }
    const std::vector<std::uint32_t>& handles() const { return handles_; }
private:
    Backend backend_;
    std::vector<std::uint32_t> handles_;
};
} // namespace aiverse::physics
