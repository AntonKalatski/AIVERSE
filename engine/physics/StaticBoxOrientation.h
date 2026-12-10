#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "engine/spatial/OrientedBox.h"

namespace aiverse::physics {
using StaticBoxAxes=std::array<std::array<double,3>,3>;
inline constexpr StaticBoxAxes kStaticBoxIdentity{{{1,0,0},{0,1,0},{0,0,1}}};

namespace static_box_detail {
using V=std::array<double,3>;
// Frame validation and the OBB SAT are SPATIUM's (engine/spatial/OrientedBox.h);
// these adapters keep the physics tolerances (1e-8 frame, 1 nm SAT).
inline bool validAxes(const StaticBoxAxes& a) {
    return spatial::obbAxesOrthonormal<double>(a,1e-8);
}
// Axes are columns of the local-to-world rotation. Quaternion order x,y,z,w.
inline bool rotation(const StaticBoxAxes& a,std::array<float,4>& out,StaticBoxAxes& reconstructed) {
    if(!validAxes(a))return false;
    const auto m=[&](int row,int col){return a[col][row];};
    std::array<double,4> q{};
    const double trace=m(0,0)+m(1,1)+m(2,2);
    if(trace>0) {
        const double s=2*std::sqrt(1+trace);
        q={(m(2,1)-m(1,2))/s,(m(0,2)-m(2,0))/s,(m(1,0)-m(0,1))/s,s/4};
    } else {
        int i=0;
        if(m(1,1)>m(i,i))i=1;
        if(m(2,2)>m(i,i))i=2;
        const int j=(i+1)%3,k=(i+2)%3;
        const double s=2*std::sqrt(1+m(i,i)-m(j,j)-m(k,k));
        q[i]=s/4;q[j]=(m(j,i)+m(i,j))/s;q[k]=(m(k,i)+m(i,k))/s;
        q[3]=(m(k,j)-m(j,k))/s;
    }
    const double n=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
    if(!std::isfinite(n)||n<=0)return false;
    // Canonical sign (including half turns), independent of matrix branch.
    for(int i=3;i>=0;--i)if(q[i]!=0){if(q[i]<0)for(auto& x:q)x=-x;break;}
    for(int i=0;i<4;++i)out[i]=static_cast<float>(q[i]/n);
    // Model the Scene's float quaternion normalization; precision check below
    // compares corners in double from the quantized, normalized descriptor.
    const float l=std::sqrt(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]+out[3]*out[3]);
    if(!std::isfinite(l)||l<=0)return false;
    const double x=out[0]/l,y=out[1]/l,z=out[2]/l,w=out[3]/l;
    reconstructed={{{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)},
                    {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)},
                    {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)}}};
    return true;
}
inline double projectedRadius(const StaticBoxAxes& a,const V& h,const V& n) {
    return spatial::obbProjectedRadius<double>(a,h,n);
}
// Source OBB SAT, with the original 1 nm shared-face tolerance. No contact
// margin or solver claim. Fast world-axis rejection precedes the 15 axes.
inline bool interiorsOverlap(const V& c,const StaticBoxAxes& a,const V& h,
                             const V& d,const StaticBoxAxes& b,const V& k) {
    return spatial::obbInteriorsOverlap<double>({c,a,h},{d,b,k},1e-9,1e-12);
}
} // namespace static_box_detail
} // namespace aiverse::physics
