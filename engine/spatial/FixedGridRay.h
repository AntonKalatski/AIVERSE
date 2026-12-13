#pragma once
// SPATIUM deterministic fixed-point grid ray walk (Amanatides-Woo DDA in a
// 1-unit cell lattice) for authoritative simulation code that works in
// aiverse::Fixed (or any type with the same raw/fromRaw/fromInt/floorInt and
// arithmetic API). Every step is fixed-point, so results are bit-identical on
// every platform and replays stay valid. Floating-point walks over arbitrary
// cell sizes live in GridDda.h / GridSegment.h.
#include <array>
#include <cstdint>

namespace aiverse::spatial {

// Visits the cells after the start cell crossed by start..start+delta,
// t in [0,1]. Ties between axes step x before y before z. enter(cell, before,
// axis, step, t) is called for each newly entered cell, where step is +1/-1
// along axis and t is the parameter of the entered face; returning true stops
// the walk. Returns true when enter stopped it, false when the segment ended
// or maxSteps cells were entered. The start cell itself is the caller's test.
template<class T,class Enter>
bool walkFixedGridRay(const std::array<T,3>& start,const std::array<T,3>& delta,
                      int maxSteps,Enter&& enter){
    std::array<std::int32_t,3> cell{};
    for(int a=0;a<3;++a)cell[a]=static_cast<std::int32_t>(start[a].floorInt());
    const T one=T::fromInt(1);
    const T huge=T::fromInt(std::int64_t(1)<<30);  // 2^30 (Q16 raw 2^46)
    int step[3];T tMax[3],tDelta[3];
    for(int a=0;a<3;++a){
        const T d=delta[a],s=start[a];const auto c=cell[a];
        if(d == T{}){step[a]=0;tMax[a]=huge;tDelta[a]=huge;continue;}
        step[a]=d > T{}?1:-1;const T ad=d < T{}?-d:d;tDelta[a]=one/ad;
        const T boundary=d > T{}?T::fromInt(c+1)-s:s-T::fromInt(c);tMax[a]=boundary/ad;
    }
    for(int i=0;i<maxSteps;++i){
        const int a=tMax[0]<=tMax[1]?(tMax[0]<=tMax[2]?0:2):(tMax[1]<=tMax[2]?1:2);
        if(tMax[a]>one)return false;
        const auto before=cell;cell[a]+=step[a];const T t=tMax[a];tMax[a]+=tDelta[a];
        if(enter(cell,before,a,step[a],t))return true;
    }
    return false;
}

} // namespace aiverse::spatial
