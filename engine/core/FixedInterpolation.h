#pragma once
#include "Fixed.h"
#include <optional>
namespace aiverse {
// Bounded endpoints prevent signed overflow in differences and interpolation.
inline std::optional<Real> fxLerpBounded(Real a,Real b,Real t){
    constexpr int64_t limit=int64_t(1)<<60;
    if(q16(a) < -limit||q16(a)>limit||q16(b) < -limit||q16(b)>limit)return {};
    t=fxClamp(t,Real{},Real::fromInt(1));
    return a+(b-a)*t;
}
enum class FixedEase {Linear,InQuad,OutQuad,InOutQuad,SmoothStep,SmootherStep};
inline Real fxEase(Real t,FixedEase mode){
    auto one=Real::fromInt(1);t=fxClamp(t,Real{},one);
    switch(mode){
    case FixedEase::InQuad:return t*t;
    case FixedEase::OutQuad:return one-(one-t)*(one-t);
    case FixedEase::InOutQuad:return q16(t)<kQ16One/2?t*t*2:one-(one-t)*(one-t)*2;
    case FixedEase::SmoothStep:return fxClamp(t*t*(Real::fromInt(3)-t*2),Real{},one);
    case FixedEase::SmootherStep:return fxClamp(t*t*t*(t*(t*6-Real::fromInt(15))+Real::fromInt(10)),Real{},one);
    default:return t;
    }
}
inline std::optional<Real> fxBezierBounded(Real a,Real b,Real c,Real d,Real t){
    auto ab=fxLerpBounded(a,b,t),bc=fxLerpBounded(b,c,t),cd=fxLerpBounded(c,d,t);
    if(!ab||!bc||!cd)return {};
    auto x=fxLerpBounded(*ab,*bc,t),y=fxLerpBounded(*bc,*cd,t);
    if(!x||!y)return {};return fxLerpBounded(*x,*y,t);
}
inline std::optional<Vec3> fxLerpBounded(Vec3 a,Vec3 b,Real t){
    auto x=fxLerpBounded(a.x,b.x,t),y=fxLerpBounded(a.y,b.y,t),z=fxLerpBounded(a.z,b.z,t);
    if(!x||!y||!z)return {};return Vec3{*x,*y,*z};
}
}
