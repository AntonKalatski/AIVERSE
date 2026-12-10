#pragma once
#include "Bvh.h"
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial {

// Coherent ray packets over the integer SPATIUM Bvh (SPATIUM stage 44).
//
// A packet holds up to P (4, 8 or 16) double-precision rays. Traversal wraps
// Bvh::visitVisible (no second BVH): every node is first tested against the
// whole packet with interval arithmetic over the packet's origins and
// reciprocal directions (axes whose directions are sign-coherent across the
// active rays); a failing interval test rejects the node for every ray at
// once. Surviving nodes compute a per-ray active mask with the scalar slab
// test; an entry's primitive callback runs only for the rays active on that
// entry's own box. Bvh exposes no per-node stack hook, so the mask is
// recomputed per node instead of being inherited from the parent.
//
// Exactness: the slab test is monotone in the box (a larger integer box
// never yields a smaller accepted interval, because every operation is a
// correctly rounded monotone function), and the interval test bounds the very
// same rounded per-ray values, so node rejection never removes a hit the
// scalar per-ray test would accept. Closest hits use a total order
// (t, then smaller id), so bvhPacketClosest returns bit-identical results to
// bvhRayClosest for the same callback. The callback must be a pure function
// and should only report hits that lie inside the entry's box (otherwise the
// hit can be culled exactly as in the scalar traversal). Integer box
// coordinates are converted to double: keep them within +-2^53 for exact
// geometry. Directions must be finite; an axis whose reciprocal is not
// finite (zero or subnormal component) is treated as parallel.

template<std::size_t N>
struct Ray {
    std::array<double,N> origin{},direction{};
    double tmin=0,tmax=std::numeric_limits<double>::infinity();
};

template<class Id>
struct RayHit {
    bool hit=false;
    double t=std::numeric_limits<double>::infinity();
    Id id{};
};

struct RayPacketStats {
    std::size_t nodeTests=0;       // classifier calls (nodes and leaf entries)
    std::size_t packetRejects=0;   // rejected by the packet interval test
    std::size_t rayBoxTests=0;     // scalar per-ray slab tests
    std::size_t primitiveTests=0;  // primitive callback invocations
};

template<std::size_t N>
struct PreparedRay {
    std::array<double,N> origin{},inverse{};
    uint32_t parallelMask=0;       // bit k: axis k is treated as parallel
    double tmin=0,tmax=std::numeric_limits<double>::infinity();
};

template<std::size_t N>
inline PreparedRay<N> prepareRay(const Ray<N>& r){
    static_assert(N>0&&N<=32);
    PreparedRay<N> p;
    if(std::isnan(r.tmin)||std::isnan(r.tmax)||!(r.tmin<=r.tmax)||r.tmin==std::numeric_limits<double>::infinity())
        throw std::invalid_argument("invalid ray interval");
    p.tmin=r.tmin;p.tmax=r.tmax;
    for(std::size_t k=0;k<N;++k){
        if(!std::isfinite(r.origin[k])||!std::isfinite(r.direction[k]))throw std::invalid_argument("invalid ray");
        p.origin[k]=r.origin[k];
        const double inv=r.direction[k]==0?0.0:1.0/r.direction[k];
        if(r.direction[k]==0||!std::isfinite(inv)){p.parallelMask|=uint32_t(1)<<k;p.inverse[k]=0;}
        else p.inverse[k]=inv;
    }
    return p;
}

// Scalar slab test against an inclusive integer box restricted to
// [tmin,tmax]; on success tnear is the entry distance (>= tmin).
template<std::size_t N,class Bounds>
inline bool rayIntervalAabb(const PreparedRay<N>& r,const Bounds& b,double tmin,double tmax,double& tnear) noexcept {
    double lo=tmin,hi=tmax;
    for(std::size_t k=0;k<N;++k){
        const double mn=double(b.min[k]),mx=double(b.max[k]);
        if(r.parallelMask>>k&1u){
            if(r.origin[k]<mn||r.origin[k]>mx)return false;
            continue;
        }
        double a=(mn-r.origin[k])*r.inverse[k],c=(mx-r.origin[k])*r.inverse[k];
        if(r.inverse[k]<0){const double s=a;a=c;c=s;}
        lo=std::max(lo,a);hi=std::min(hi,c);
        if(lo>hi)return false;
    }
    tnear=lo;
    return true;
}

// Ray against a double box (same arithmetic as the integer overload).
template<std::size_t N>
inline bool rayIntervalBox(const PreparedRay<N>& r,const std::array<double,N>& mn,const std::array<double,N>& mx,
                           double tmin,double tmax,double& tnear) noexcept {
    double lo=tmin,hi=tmax;
    for(std::size_t k=0;k<N;++k){
        if(r.parallelMask>>k&1u){
            if(r.origin[k]<mn[k]||r.origin[k]>mx[k])return false;
            continue;
        }
        double a=(mn[k]-r.origin[k])*r.inverse[k],c=(mx[k]-r.origin[k])*r.inverse[k];
        if(r.inverse[k]<0){const double s=a;a=c;c=s;}
        lo=std::max(lo,a);hi=std::min(hi,c);
        if(lo>hi)return false;
    }
    tnear=lo;
    return true;
}

template<std::size_t N,std::size_t P>
struct RayPacket {
    static_assert(P==4||P==8||P==16,"packet size must be 4, 8 or 16");
    std::array<Ray<N>,P> rays{};
    uint32_t count=P;              // active rays: rays[0..count)
};

namespace ray_packet_detail {
template<class Id>
inline bool better(double t,const Id& id,const RayHit<Id>& best){
    return !best.hit||t<best.t||(t==best.t&&id<best.id);
}
template<class Id,std::size_t N>
inline void offer(const Ray<N>& ray,const Id& id,const std::optional<double>& t,RayHit<Id>& best){
    if(!t||std::isnan(*t)||*t<ray.tmin||*t>ray.tmax)return;
    if(better(*t,id,best)){best.hit=true;best.t=*t;best.id=id;}
}
} // namespace ray_packet_detail

// Closest hit of one ray. intersect(id, ray) -> std::optional<double>.
template<std::size_t N,class Id,std::size_t W,class Intersect>
RayHit<Id> bvhRayClosest(const lib::algorithms::Bvh<N,Id,W>& bvh,const Ray<N>& ray,Intersect&& intersect,
                         RayPacketStats* stats=nullptr){
    using Bounds=typename lib::algorithms::Bvh<N,Id,W>::Bounds;
    const PreparedRay<N> pr=prepareRay(ray);
    RayHit<Id> best;
    RayPacketStats st;
    auto classify=[&](const Bounds& b){
        ++st.nodeTests;++st.rayBoxTests;
        double tn;
        const double hi=best.hit?best.t:pr.tmax;
        return rayIntervalAabb(pr,b,pr.tmin,hi,tn)?lib::algorithms::RegionClass::Partial:lib::algorithms::RegionClass::Outside;
    };
    bvh.visitVisible(classify,[&](Id id){
        ++st.primitiveTests;
        ray_packet_detail::offer(ray,id,std::optional<double>(intersect(id,ray)),best);
    });
    if(stats){stats->nodeTests+=st.nodeTests;stats->packetRejects+=st.packetRejects;stats->rayBoxTests+=st.rayBoxTests;stats->primitiveTests+=st.primitiveTests;}
    return best;
}

// Closest hits of a packet; result[i] for rays[i], i < count (others empty).
template<std::size_t N,class Id,std::size_t W,std::size_t P,class Intersect>
std::array<RayHit<Id>,P> bvhPacketClosest(const lib::algorithms::Bvh<N,Id,W>& bvh,const RayPacket<N,P>& packet,
                                          Intersect&& intersect,RayPacketStats* stats=nullptr){
    using Bounds=typename lib::algorithms::Bvh<N,Id,W>::Bounds;
    if(packet.count>P)throw std::invalid_argument("invalid packet count");
    std::array<RayHit<Id>,P> best{};
    std::array<PreparedRay<N>,P> pr{};
    const uint32_t count=packet.count;
    for(uint32_t i=0;i<count;++i)pr[i]=prepareRay(packet.rays[i]);
    // Packet interval data per sign-coherent axis.
    struct Axis {bool coherent=false;bool positive=false;double olo=0,ohi=0,ilo=0,ihi=0;};
    std::array<Axis,N> axes{};
    double minLo=std::numeric_limits<double>::infinity();
    for(uint32_t i=0;i<count;++i)minLo=std::min(minLo,pr[i].tmin);
    for(std::size_t k=0;k<N&&count;++k){
        Axis a;a.coherent=true;
        for(uint32_t i=0;i<count&&a.coherent;++i){
            if(pr[i].parallelMask>>k&1u){a.coherent=false;break;}
            const bool pos=pr[i].inverse[k]>0;
            if(i==0){a.positive=pos;a.olo=a.ohi=pr[i].origin[k];a.ilo=a.ihi=pr[i].inverse[k];continue;}
            if(pos!=a.positive){a.coherent=false;break;}
            a.olo=std::min(a.olo,pr[i].origin[k]);a.ohi=std::max(a.ohi,pr[i].origin[k]);
            a.ilo=std::min(a.ilo,pr[i].inverse[k]);a.ihi=std::max(a.ihi,pr[i].inverse[k]);
        }
        axes[k]=a;
    }
    auto hiOf=[&](uint32_t i){return best[i].hit?best[i].t:pr[i].tmax;};
    double maxHi=-std::numeric_limits<double>::infinity();
    for(uint32_t i=0;i<count;++i)maxHi=std::max(maxHi,hiOf(i));
    RayPacketStats st;
    uint32_t lastMask=0;
    // Bounds of x*y for x in [x0,x1], y in [y0,y1] (correctly rounded corners
    // bound every rounded product because rounding is monotone).
    auto prodLo=[](double x0,double x1,double y0,double y1){return std::min(std::min(x0*y0,x0*y1),std::min(x1*y0,x1*y1));};
    auto prodHi=[](double x0,double x1,double y0,double y1){return std::max(std::max(x0*y0,x0*y1),std::max(x1*y0,x1*y1));};
    auto packetRejects=[&](const Bounds& b){
        double lb=minLo,ub=maxHi;
        for(std::size_t k=0;k<N;++k){
            const Axis& a=axes[k];
            if(!a.coherent)continue;
            const double mn=double(b.min[k]),mx=double(b.max[k]);
            const double nearPlane=a.positive?mn:mx,farPlane=a.positive?mx:mn;
            lb=std::max(lb,prodLo(nearPlane-a.ohi,nearPlane-a.olo,a.ilo,a.ihi));
            ub=std::min(ub,prodHi(farPlane-a.ohi,farPlane-a.olo,a.ilo,a.ihi));
            if(lb>ub)return true;
        }
        return false;
    };
    auto classify=[&](const Bounds& b){
        ++st.nodeTests;
        lastMask=0;
        if(packetRejects(b)){++st.packetRejects;return lib::algorithms::RegionClass::Outside;}
        for(uint32_t i=0;i<count;++i){
            ++st.rayBoxTests;double tn;
            if(rayIntervalAabb(pr[i],b,pr[i].tmin,hiOf(i),tn))lastMask|=uint32_t(1)<<i;
        }
        return lastMask?lib::algorithms::RegionClass::Partial:lib::algorithms::RegionClass::Outside;
    };
    // visitVisible calls classify(entry bounds) immediately before visitor(id)
    // and the classifier never answers Inside, so lastMask is the entry mask.
    bvh.visitVisible(classify,[&](Id id){
        bool improved=false;
        for(uint32_t m=lastMask;m;m&=m-1){
            const uint32_t i=uint32_t(std::countr_zero(m));
            ++st.primitiveTests;
            const bool had=best[i].hit;const double oldT=best[i].t;
            ray_packet_detail::offer(packet.rays[i],id,std::optional<double>(intersect(id,packet.rays[i])),best[i]);
            improved|=best[i].hit!=had||best[i].t!=oldT;
        }
        if(improved){
            maxHi=-std::numeric_limits<double>::infinity();
            for(uint32_t i=0;i<count;++i)maxHi=std::max(maxHi,hiOf(i));
        }
    });
    if(stats){stats->nodeTests+=st.nodeTests;stats->packetRejects+=st.packetRejects;stats->rayBoxTests+=st.rayBoxTests;stats->primitiveTests+=st.primitiveTests;}
    return best;
}

// Batch helper: groups rays into packets of P in input order.
template<std::size_t P,std::size_t N,class Id,std::size_t W,class Intersect>
void bvhRaysClosest(const lib::algorithms::Bvh<N,Id,W>& bvh,std::span<const Ray<N>> rays,Intersect&& intersect,
                    std::vector<RayHit<Id>>& out,RayPacketStats* stats=nullptr){
    out.assign(rays.size(),RayHit<Id>{});
    for(std::size_t base=0;base<rays.size();base+=P){
        RayPacket<N,P> packet;
        packet.count=uint32_t(std::min<std::size_t>(P,rays.size()-base));
        for(uint32_t i=0;i<packet.count;++i)packet.rays[i]=rays[base+i];
        const auto hits=bvhPacketClosest(bvh,packet,intersect,stats);
        for(uint32_t i=0;i<packet.count;++i)out[base+i]=hits[i];
    }
}

} // namespace aiverse::spatial
