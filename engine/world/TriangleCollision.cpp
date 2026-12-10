#include "SpatialWorld.h"
#include <algorithm>
#include <array>
#include <cstdlib>


namespace aiverse::world {
namespace {
Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
Vec3 unit(Vec3 v) {
    // Scale before squaring so short, representable edges retain their direction.
    const auto scale=fxMax(fxAbs(v.x),fxMax(fxAbs(v.y),fxAbs(v.z)));
    if(!scale.raw)return {};
    const auto scaled=v/scale;
    return scaled/scaled.length();
}
// Edges admitted by prepareTriangle fit signed 64-bit cross products in raw Q16 units.
Vec3 faceNormal(const Triangle& t) {
    const auto u=t.b-t.a, v=t.c-t.a;
    const int64_t x=u.y.raw*v.z.raw-u.z.raw*v.y.raw;
    const int64_t y=u.z.raw*v.x.raw-u.x.raw*v.z.raw;
    const int64_t z=u.x.raw*v.y.raw-u.y.raw*v.x.raw;
    const auto largest=std::max({std::abs(x),std::abs(y),std::abs(z)});
    const auto divisor=std::max<int64_t>(1,largest/Fixed::kOne);
    return unit({Fixed::fromRaw(x/divisor),Fixed::fromRaw(y/divisor),Fixed::fromRaw(z/divisor)});
}
bool triangleCast(Vec3 p,Vec3 delta,Vec3 half,const Triangle& triangle,Fixed& fraction,Vec3& normal) {
    // Translate before projections: precision and intermediate magnitudes depend on local geometry.
    const auto a=triangle.a-p,b=triangle.b-p,c=triangle.c-p;
    const Vec3 edges[]={unit(triangle.b-triangle.a),unit(triangle.c-triangle.b),unit(triangle.a-triangle.c)};
    const Vec3 basis[]={{1_fx,{},{}},{{},1_fx,{}},{{},{},1_fx}};
    std::array<Vec3,13> axes;size_t count=0;
    for(auto v:basis)axes[count++]=v;
    axes[count++]=faceNormal(triangle);
    for(auto edge:edges)for(auto v:basis)axes[count++]=cross(edge,v);
    Fixed enter=-1_fx,leave=1_fx;Vec3 entryNormal{};bool boundary=false;
    for(auto axis:axes) {
        if(axis.lengthSq().raw<=1)continue;
        auto x=a.dot(axis),y=b.dot(axis),z=c.dot(axis);
        auto radius=fxAbs(axis.x)*half.x+fxAbs(axis.y)*half.y+fxAbs(axis.z)*half.z;
        auto low=fxMin(x,fxMin(y,z))-radius,high=fxMax(x,fxMax(y,z))+radius;
        auto velocity=delta.dot(axis);
        boundary|=low>=0_fx||high<=0_fx;
        if(!velocity.raw){if(low>0_fx||high<0_fx)return false;continue;}
        auto first=low/velocity,last=high/velocity;auto n=axis*(-1_fx);
        if(first>last){std::swap(first,last);n=axis;}
        if(first>enter){enter=first;entryNormal=n;}
        // A plane axis (the face normal, or an edge axis parallel to it) has a zero-width interval: its entry and exit
        // come from two separately rounded axis vectors, so allow a few raw units before calling it a separation.
        leave=fxMin(leave,last);if(enter>leave+Fixed::fromRaw(8))return false;
    }
    if(leave<0_fx||enter>1_fx)return false;
    // Tangent contact with a floor must not arrest horizontal movement.
    if(enter<0_fx&&boundary)return false;
    fraction=fxMax(0_fx,enter);normal=unit(entryNormal);
    if(normal.lengthSq().raw==0){if(boundary)return false;normal={0_fx,1_fx,0_fx};}
    return true;
}
}
namespace {
// Exactly the checks addTriangle()/add() apply, so validTriangle() can be
// used to prevalidate a batch before mutating a SpatialWorld in place.
bool prepareTriangle(const Triangle& triangle,Bounds& bounds) {
    for(auto p:{triangle.a,triangle.b,triangle.c})if(p.x< -1000000_fx||p.x>1000000_fx||p.y< -1000000_fx||p.y>1000000_fx||p.z< -1000000_fx||p.z>1000000_fx)return false;
    // Chunk-local edges keep all SAT arithmetic within Fixed's supported range.
    for(auto e:{triangle.b-triangle.a,triangle.c-triangle.a})if(fxAbs(e.x)>4096_fx||fxAbs(e.y)>20000_fx||fxAbs(e.z)>4096_fx)return false;
    if(faceNormal(triangle)==Vec3{})return false;
    bounds={{fxMin(triangle.a.x,fxMin(triangle.b.x,triangle.c.x)),fxMin(triangle.a.y,fxMin(triangle.b.y,triangle.c.y)),fxMin(triangle.a.z,fxMin(triangle.b.z,triangle.c.z))},
            {fxMax(triangle.a.x,fxMax(triangle.b.x,triangle.c.x)),fxMax(triangle.a.y,fxMax(triangle.b.y,triangle.c.y)),fxMax(triangle.a.z,fxMax(triangle.b.z,triangle.c.z))}};
    const auto epsilon=Fixed::fromRaw(1);
    if(bounds.min.x==bounds.max.x)bounds.max.x+=epsilon;
    if(bounds.min.y==bounds.max.y)bounds.max.y+=epsilon;
    if(bounds.min.z==bounds.max.z)bounds.max.z+=epsilon;
    // Same bound limit as SpatialWorld::add().
    constexpr auto limit=Fixed::fromInt(1000000);
    for(auto p:{bounds.min,bounds.max})if(fxAbs(p.x)>limit||fxAbs(p.y)>limit||fxAbs(p.z)>limit)return false;
    return true;
}
}
bool SpatialWorld::validTriangle(const Triangle& triangle) {
    Bounds bounds;
    return prepareTriangle(triangle,bounds);
}
bool SpatialWorld::addTriangle(uint32_t id,Triangle triangle) {
    Bounds bounds;
    if(!prepareTriangle(triangle,bounds))return false;
    if(!add({id,bounds}))return false;
    triangles_[id]=triangle;
    for(size_t a=0;a<3;++a){
        const auto lo=a==0?bounds.min.x:a==1?bounds.min.y:bounds.min.z,hi=a==0?bounds.max.x:a==1?bounds.max.y:bounds.max.z;
        maxTriangleExtentRaw_=std::max(maxTriangleExtentRaw_,(hi-lo).raw);
    }
    return true;
}
bool SpatialWorld::blocked(Bounds bounds)const {
    const auto center=(bounds.min+bounds.max)*Fixed::fromRatio(1,2);
    const auto half=(bounds.max-bounds.min)*Fixed::fromRatio(1,2);
    for(auto id:query(bounds))if(!triangles_.contains(id)||castCollider(id,center,{},half).hit)return true;
    return false;
}
Hit SpatialWorld::castCollider(uint32_t id,Vec3 p,Vec3 delta,Vec3 half)const {
    auto collider=colliders_.find(id);if(collider==colliders_.end())return {};
    Fixed t;Vec3 normal;bool hit=false;
    auto triangle=triangles_.find(id);
    if(triangle!=triangles_.end())hit=triangleCast(p,delta,half,triangle->second,t,normal);
    else {const auto& box=collider->second.bounds;hit=intersect(p,delta,{box.min-half,box.max+half},t,normal);}
    return hit?Hit{true,id,t,normal}:Hit{};
}
}
