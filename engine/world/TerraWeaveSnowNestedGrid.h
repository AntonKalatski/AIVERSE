#pragma once
// Shared bounded nested chart topology. Planar policy retains its original
// 8x cap; a single planetary climate cell may explicitly request up to 128x.
#include <cstdint>

namespace aiverse::terraweave {
constexpr uint8_t snowEdgeWest=1,snowEdgeEast=2,snowEdgeSouth=4,snowEdgeNorth=8;
constexpr uint8_t snowAllEdges=15;
inline bool validSnowNestedGridLimited(uint32_t base,uint32_t fine,uint8_t edges,uint32_t maxRatio)noexcept{
    return maxRatio>=2&&maxRatio<=128&&base>=2&&fine>base&&fine<=129&&
        (fine-1)%(base-1)==0&&(fine-1)/(base-1)<=maxRatio&&!(edges&~snowAllEdges);
}
inline bool validSnowNestedGrid(uint32_t base,uint32_t fine,uint8_t edges)noexcept{
    return validSnowNestedGridLimited(base,fine,edges,8);
}
inline uint32_t snowNestedTriangleCountLimited(uint32_t base,uint32_t fine,uint8_t edges,uint32_t maxRatio)noexcept{
    if(!validSnowNestedGridLimited(base,fine,edges,maxRatio))return 0;
    uint32_t coarseEdges=0;
    for(uint8_t bit=1;bit<=8;bit<<=1)coarseEdges+=(edges&bit)==0;
    return 2*(fine-1)*(fine-1)-coarseEdges*(fine-base);
}
inline uint32_t snowNestedTriangleCount(uint32_t base,uint32_t fine,uint8_t edges)noexcept{
    return snowNestedTriangleCountLimited(base,fine,edges,8);
}
struct SnowGridTriangle {uint32_t a=0,b=0,c=0;};
template<class Visitor>
inline bool visitSnowNestedTrianglesLimited(uint32_t base,uint32_t fine,uint8_t edges,uint32_t maxRatio,Visitor&& visit){
    const auto expected=snowNestedTriangleCountLimited(base,fine,edges,maxRatio);
    if(!expected)return false;
    const uint32_t end=fine-1,ratio=end/(base-1);
    const auto vertex=[&](uint32_t x,uint32_t z){
        if((x==0&&!(edges&snowEdgeWest))||(x==end&&!(edges&snowEdgeEast)))z=z/ratio*ratio;
        if((z==0&&!(edges&snowEdgeSouth))||(z==end&&!(edges&snowEdgeNorth)))x=x/ratio*ratio;
        return z*fine+x;
    };
    uint32_t count=0;
    const auto emit=[&](uint32_t a,uint32_t b,uint32_t c){
        const int ax=int(a%fine),az=int(a/fine),bx=int(b%fine),bz=int(b/fine),cx=int(c%fine),cz=int(c/fine);
        const int cross=(bz-az)*(cx-ax)-(bx-ax)*(cz-az); // +Y winding, outward on spatial::CubeSphere
        if(cross<0)return false;
        if(cross){visit(SnowGridTriangle{a,b,c});++count;}
        return true;
    };
    for(uint32_t z=0;z<end;++z)for(uint32_t x=0;x<end;++x){
        const auto a=vertex(x,z),b=vertex(x+1,z),c=vertex(x+1,z+1),d=vertex(x,z+1);
        if(!emit(a,c,b)||!emit(a,d,c))return false;
    }
    return count==expected;
}
template<class Visitor>
inline bool visitSnowNestedTriangles(uint32_t base,uint32_t fine,uint8_t edges,Visitor&& visit){
    return visitSnowNestedTrianglesLimited(base,fine,edges,8,visit);
}
} // namespace aiverse::terraweave
