#pragma once
// MARKUP Stage 9A: short clip. Opt-in, Debug-only ring buffer of the last few
// seconds of presented frames, downscaled on the CPU after the existing tagged
// frame readback, each with its device frame serial and simulation tick, so
// the developer can annotate a frame that has already passed. Bounded memory;
// older frames are evicted first. Clip frames carry only image provenance:
// scene candidates, GPU ownership, repro and performance belong to the live
// paused frame and are reported unavailable for clip frames.
#include "MarkupSession.h"
#include <array>
#include <cstdint>
#include <cmath>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace aiverse::markup {

// One pending readback may refer to a later submission. Keep a short
// history of presentation metadata only. Unmatched serials have no known tick.
class ClipSubmissions {
public:
    struct Stamp {
        std::uint64_t serial=0;
        std::optional<std::uint64_t> tick;
        double seconds=0;
    };
    void remember(std::uint64_t serial,std::optional<std::uint64_t> tick,double seconds) {
        if(serial)stamps_[serial%stamps_.size()]={serial,tick,seconds};
    }
    std::optional<Stamp> find(std::uint64_t serial) const {
        const auto& stamp=stamps_[serial%stamps_.size()];
        if(serial&&stamp.serial==serial)return stamp;
        return {};
    }
private:
    std::array<Stamp,8> stamps_{};
};

struct ClipFrame {
    std::uint64_t serial=0;
    std::optional<std::uint64_t> tick;
    double seconds=0; // host monotonic time of capture
    int width=0,height=0;
    std::vector<std::uint8_t> rgba;
};

// Box-filter downscale of a tightly packed RGBA8 image so the longer side is
// at most maxSide (never upscales). Alpha forced opaque.
inline std::optional<ClipFrame> clipDownscale(std::span<const std::uint8_t> rgba,int w,int h,int maxSide) {
    if(w<=0||h<=0||w>4096||h>4096||maxSide<16||maxSide>1024||rgba.size()!=std::size_t(w)*h*4)return {};
    const int longer=std::max(w,h);
    const int factor=std::max(1,(longer+maxSide-1)/maxSide);
    // Round up so the partial box at the right/bottom is not discarded.
    ClipFrame f;f.width=(w+factor-1)/factor;f.height=(h+factor-1)/factor;
    f.rgba.resize(std::size_t(f.width)*f.height*4);
    for(int y=0;y<f.height;++y)for(int x=0;x<f.width;++x) {
        std::uint32_t sum[3]{};
        int n=0;
        for(int dy=0;dy<factor;++dy)for(int dx=0;dx<factor;++dx) {
            const int sx=x*factor+dx,sy=y*factor+dy;
            if(sx>=w||sy>=h)continue;
            const auto* p=rgba.data()+(std::size_t(sy)*w+sx)*4;
            sum[0]+=p[0];sum[1]+=p[1];sum[2]+=p[2];++n;
        }
        auto* o=f.rgba.data()+(std::size_t(y)*f.width+x)*4;
        for(int i=0;i<3;++i)o[i]=std::uint8_t((sum[i]+std::uint32_t(n/2))/std::uint32_t(n));
        o[3]=255;
    }
    return f;
}

class ClipRing {
public:
    struct Limits {
        double seconds=4.0;                 // keep frames newer than this
        std::size_t maxFrames=150;          // hard frame cap
        std::size_t maxBytes=48u<<20;       // hard memory cap
        double minInterval=1.0/15.0;        // sample at most 15 fps
    };
    ClipRing():limits_(Limits{}) {}
    explicit ClipRing(Limits l):limits_(l) {}
    const Limits& limits()const noexcept{return limits_;}
    // True when the host should request a readback for a frame presented at now.
    bool wants(double now)const noexcept {
        return std::isfinite(now)&&now>=0&&limits_.maxFrames>0&&limits_.maxBytes>0&&
            (frames_.empty()||now-frames_.back().seconds>=limits_.minInterval);
    }
    bool push(ClipFrame f) {
        if(f.width<=0||f.height<=0||f.width>1024||f.height>1024||
           f.rgba.size()!=std::size_t(f.width)*f.height*4||!f.serial||
           !std::isfinite(f.seconds)||f.seconds<0||!limits_.maxFrames||f.rgba.size()>limits_.maxBytes)return false;
        if(!frames_.empty()&&(f.serial<=frames_.back().serial||f.seconds<frames_.back().seconds))return false;
        const auto incoming=f.rgba.size();
        // Evict before storing; subtraction avoids overflow in the byte budget.
        while(!frames_.empty()&&(frames_.size()>=limits_.maxFrames||bytes_>limits_.maxBytes-incoming||
              f.seconds-frames_.front().seconds>limits_.seconds)) {
            bytes_-=frames_.front().rgba.size();frames_.pop_front();
        }
        frames_.push_back(std::move(f));
        bytes_+=incoming;
        return true;
    }
    void clear(){frames_.clear();bytes_=0;}
    std::size_t size()const noexcept{return frames_.size();}
    std::size_t bytes()const noexcept{return bytes_;}
    const ClipFrame* at(std::size_t i)const noexcept{return i<frames_.size()?&frames_[i]:nullptr;}
    // Frame key for annotating clip frame i inside the given MARKUP epoch.
    std::optional<FrameKey> key(std::size_t i,std::uint64_t epoch)const noexcept {
        const auto* f=at(i);
        if(!f||!epoch)return {};
        return FrameKey{epoch,f->serial,std::uint32_t(f->width),std::uint32_t(f->height)};
    }
private:
    Limits limits_;
    std::deque<ClipFrame> frames_;
    std::size_t bytes_=0;
};

} // namespace aiverse::markup
