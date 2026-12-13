#pragma once
#include "FixedInterpolation.h"
#include "CurveKernels.h"
#include <vector>
#include <algorithm>
#include <initializer_list>
namespace aiverse {
inline bool fxCurveBounded(Vec3 p){
    constexpr int64_t l=int64_t(1)<<30;
    for(auto v:{p.x,p.y,p.z})if(q16(v) < -l||q16(v)>l)return false;
    return true;
}
// Formula bodies live in CurveKernels.h (shared with the float presentation curves); this header adds the overflow
// guards of the Q47.16 representation.
inline std::optional<Vec3> fxHermite(Vec3 a,Vec3 b,Vec3 ta,Vec3 tb,Real t){
    for(auto p:{a,b,ta,tb})if(!fxCurveBounded(p))return {};
    return curveHermite(a,b,ta,tb,t);
}
inline std::optional<Vec3> fxHermiteDerivative(Vec3 a,Vec3 b,Vec3 ta,Vec3 tb,Real t){
    for(auto p:{a,b,ta,tb})if(!fxCurveBounded(p))return {};
    return curveHermiteDerivative(a,b,ta,tb,t);
}
inline std::optional<Vec3> fxCatmullRom(Vec3 a,Vec3 b,Vec3 c,Vec3 d,Real t){
    for(auto p:{a,b,c,d})if(!fxCurveBounded(p))return {};
    return curveCatmullRom(a,b,c,d,t,Real::fromRatio(1,2));
}
inline std::optional<Vec3> fxUniformBSpline(Vec3 a,Vec3 b,Vec3 c,Vec3 d,Real t){
    for(auto p:{a,b,c,d})if(!fxCurveBounded(p))return {};
    return curveUniformBSpline(a,b,c,d,t);
}
struct FixedArcTable {std::vector<Real> cumulative;};
template<class Curve> inline std::optional<FixedArcTable> fxSampleArcLength(Curve curve,size_t segments=128){
    if(!segments||segments>4096)return {};
    auto prev=curve(0_fx);if(!prev||!fxCurveBounded(*prev))return {};
    FixedArcTable out;out.cumulative.push_back(0_fx);
    for(size_t i=1;i<=segments;++i){
        auto p=curve(Real::fromRatio(i,segments));if(!p||!fxCurveBounded(*p))return {};
        out.cumulative.push_back(out.cumulative.back()+(*p-*prev).length());prev=p;
    }return out;
}
inline std::optional<Real> fxArcParameter(const FixedArcTable& table,Real distance){
    auto& a=table.cumulative;if(a.size()<2||a.size()>4097||a.front() != Real{}||!std::is_sorted(a.begin(),a.end())||q16(a.back())>(int64_t(1)<<46))return {};
    return curveArcParameter(a,distance);
}
}
