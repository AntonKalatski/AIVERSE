#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace aiverse::ui {
// Register after Rml::Initialise and before parsing any RCSS.
void registerUiPatch();

namespace patch {
enum class Mode { Stretch, Repeat, Round, Mirror, Hidden, Invalid };
inline Mode mode(std::string_view s) {
    if (s=="stretch") return Mode::Stretch;
    if (s=="repeat") return Mode::Repeat;
    if (s=="round") return Mode::Round;
    if (s=="mirror") return Mode::Mirror;
    if (s=="hidden") return Mode::Hidden;
    return Mode::Invalid;
}

// GPU-TWIN: exempt — bounded UI layout at decoration creation/resize.
// The renderer submits the resulting mesh through the regular UI GPU path.
struct Axis {
    int length, count;
    float period;
    bool mirror;

    Axis(Mode m, int extent, int source, float scale)
        : length(extent), count(1), period(float(extent)), mirror(m==Mode::Mirror) {
        if (m==Mode::Stretch || extent<=0) return;
        const float natural=std::max(1.f,source*scale);
        const float copies=extent/natural;
        // Bound both mesh memory and index range even on tiny atlas samples.
        if (m==Mode::Repeat && copies<=64) {
            count=std::max(1,int(std::ceil(copies)));
            period=natural;
        } else {
            // Odd count keeps the original endpoints on both sides.
            count=mirror ? 2*int(std::min(31.f,copies*.5f))+1
                         : std::clamp(int(std::round(std::min(64.f,copies))),1,64);
            period=float(extent)/count;
        }
    }

    struct Span { float start, end, uv0, uv1; };
    Span span(int i) const {
        float a=i*period, b=i+1==count ? float(length) : (i+1)*period;
        float portion=std::clamp((b-a)/period,0.f,1.f);
        if (mirror && (i&1)) return {a,b,1,1-portion};
        return {a,b,0,portion};
    }
    int sample(int pixel,int size) const {
        float t=(pixel+.5f)/period;
        int tile=std::min(int(t),count-1);
        float f=t-tile;
        if (mirror && (tile&1)) f=1-f;
        return std::clamp(int(f*size),0,size-1);
    }
};

struct Rect { int x,y,w,h; };
struct Layout {
    Rect outer,inner;
    Rect crest{},fill{}; // optional protected ornament and independent center sample
    bool valid() const {
        auto inside=[](Rect a,Rect b) {
            return b.w>0 && b.h>0 && b.x>=a.x && b.y>=a.y &&
                   b.x+b.w<=a.x+a.w && b.y+b.h<=a.y+a.h;
        };
        return outer.x>=0 && outer.y>=0 && inside(outer,inner) &&
            (!crest.w || inside(inner,crest)) && (!fill.w || inside(outer,fill));
    }

    // Both RCSS geometry and offline part extraction use the same cuts.
    // The cell indices are 0..4, including a protected middle at index 2.
    template<class Emit>
    void visit(int width,int height,float density,Emit emit) const {
        const float unit=std::min({density,float(width)/outer.w,float(height)/outer.h});
        struct Bands { std::array<int,6> src,dst; };
        auto bands=[&](int origin,int total,int start,int length,int mid,int fixed,int target) {
            const int a=std::clamp(int(std::round((start-origin)*unit)),0,target);
            const int b=std::max(a,target-int(std::round((origin+total-start-length)*unit)));
            const int n=std::min(b-a,int(std::round(fixed*unit)));
            const int c=a+(b-a-n)/2;
            if (!fixed) mid=start;
            return Bands{{origin,start,mid,mid+fixed,start+length,origin+total},
                         {0,a,c,c+n,b,target}};
        };
        auto x=bands(outer.x,outer.w,inner.x,inner.w,crest.x,crest.w,width);
        auto y=bands(outer.y,outer.h,inner.y,inner.h,crest.y,crest.h,height);
        emit(2,2,fill.w ? fill : inner,Rect{x.dst[1],y.dst[1],x.dst[4]-x.dst[1],y.dst[4]-y.dst[1]},unit);
        auto cell=[&](int i,int j,int right,int bottom) {
            emit(i,j,Rect{x.src[i],y.src[j],x.src[right]-x.src[i],y.src[bottom]-y.src[j]},
                 Rect{x.dst[i],y.dst[j],x.dst[right]-x.dst[i],y.dst[bottom]-y.dst[j]},
                 crest.w ? unit*2 : unit);
        };
        for (int j : {0,4}) {
            cell(0,j,1,j+1);
            if (crest.w) for (int i=1;i<=3;++i) cell(i,j,i+1,j+1);
            else cell(1,j,4,j+1);
            cell(4,j,5,j+1);
        }
        for (int i : {0,4}) {
            if (crest.w) for (int j=1;j<=3;++j) cell(i,j,i+1,j+1);
            else cell(i,1,i+1,4);
        }
    }
};
} // namespace patch
} // namespace aiverse::ui
