#pragma once
#include "engine/mechanics/Namespace.h"
// vehicle-controllers: road surfaces for every host (grid maps, metre maps, any project). A surface is a named grip
// and rolling-resistance multiplier; the host finds the surface under each wheel (authored zones, collider tags, its
// own terrain data) and reports it through VehicleWheelContact. The controller never looks surfaces up itself.
// Built-in names (ids 0..10, in this order): default, asphalt, concrete, wet_asphalt, gravel, dirt, grass, sand, mud,
// snow, ice. Projects override them or add their own (readVehicleSurfaces, VehicleData.h). Weather-driven grip
// (wetness, snow, ice) stays with PHYSIS: a host may map PHYSIS surface conditions to these names.
#include "engine/mechanics/VehicleControllers.h"
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace aiverse::lib::mechanics {
inline constexpr std::size_t kVehicleMaxSurfaces=256,kVehicleMaxSurfaceZones=4096;

struct VehicleSurfaceDef{int64_t id=0;std::string name;Real grip=1_fx,rolling=1_fx;bool operator==(const VehicleSurfaceDef&)const=default;};
// Ascending id, unique names; id 0 ("default", grip 1, rolling 1) always exists.
struct VehicleSurfaceTable{std::vector<VehicleSurfaceDef> surfaces;bool operator==(const VehicleSurfaceTable&)const=default;};
// Axis-aligned rectangle in the host's ground units (x, z). Later zones win where zones overlap.
struct VehicleSurfaceZone{Real minX,minZ,maxX,maxZ;int64_t surface=0;bool operator==(const VehicleSurfaceZone&)const=default;};

inline VehicleSurfaceTable defaultVehicleSurfaces(){
    auto r=[](int64_t a,int64_t b){return Real::fromRatio(a,b);};
    return {{{0,"default",1_fx,1_fx},{1,"asphalt",1_fx,1_fx},{2,"concrete",r(95,100),1_fx},{3,"wet_asphalt",r(70,100),r(11,10)},
        {4,"gravel",r(65,100),Real::fromInt(3)},{5,"dirt",r(70,100),Real::fromInt(2)},{6,"grass",r(55,100),Real::fromInt(3)},
        {7,"sand",r(50,100),Real::fromInt(6)},{8,"mud",r(40,100),Real::fromInt(5)},{9,"snow",r(35,100),r(15,10)},{10,"ice",r(12,100),1_fx}}};
}
inline bool valid(const VehicleSurfaceTable& t){
    if(t.surfaces.empty()||t.surfaces.size()>kVehicleMaxSurfaces||t.surfaces.front().id!=0)return false;
    for(std::size_t i=0;i<t.surfaces.size();++i){
        const auto& s=t.surfaces[i];
        if(s.name.empty()||s.name.size()>64||s.grip<Real{}||s.grip>Real::fromInt(4)||s.rolling<Real{}||s.rolling>Real::fromInt(16))return false;
        if(i&&!(t.surfaces[i-1].id<s.id))return false;
        for(std::size_t j=0;j<i;++j)if(t.surfaces[j].name==s.name)return false;
    }
    return true;
}
inline const VehicleSurfaceDef* vehicleSurface(const VehicleSurfaceTable& t,int64_t id){
    auto it=std::lower_bound(t.surfaces.begin(),t.surfaces.end(),id,[](const VehicleSurfaceDef& s,int64_t x){return s.id<x;});
    return it!=t.surfaces.end()&&it->id==id?&*it:nullptr;
}
// -1 when the name is unknown.
inline int64_t vehicleSurfaceId(const VehicleSurfaceTable& t,std::string_view name){
    for(const auto& s:t.surfaces)if(s.name==name)return s.id;return -1;
}
// Surface id at a ground point: the last zone containing it (edges inclusive), else `fallback`.
inline int64_t vehicleSurfaceAt(std::span<const VehicleSurfaceZone> zones,Real x,Real z,int64_t fallback=0){
    for(std::size_t i=zones.size();i-->0;){const auto& q=zones[i];if(x>=q.minX&&x<=q.maxX&&z>=q.minZ&&z<=q.maxZ)return q.surface;}
    return fallback;
}
// Writes the surface's grip, rolling and id into a wheel contact (unknown ids act as "default").
inline void applyVehicleSurface(const VehicleSurfaceTable& t,int64_t id,VehicleWheelContact& w){
    const auto* s=vehicleSurface(t,id);w.surface=s?id:0;w.grip=s?s->grip:1_fx;w.rolling=s?s->rolling:1_fx;
}
// Per-wheel contacts of a wheeled vehicle from surface zones: every wheel takes `k.grounded` and the surface under its
// world point (metres; the zones in host units: zone = metres / metresPerUnit), else `fallback`. Leaves k untouched
// for other kinds or without zones and with fallback 0 (the legacy contacts, bit for bit).
inline void vehicleWheelSurfaces(const VehicleControllerDef& d,const VehicleState& s,const VehicleSurfaceTable& t,std::span<const VehicleSurfaceZone> zones,
    VehicleContacts& k,int64_t fallback=0,Real metresPerUnit=1_fx){
    if(d.kind!=VehicleKind::Wheeled||(zones.empty()&&fallback==0)||metresPerUnit<=Real{})return;
    const auto& wheels=d.wheeled.wheels;
    if(k.wheels.size()!=wheels.size()){k.wheels.assign(wheels.size(),VehicleWheelContact{});for(auto& w:k.wheels)w.grounded=k.grounded;}
    auto f=vehicleDetail::forward(s.yaw);auto r=vehicleDetail::rightOf(f);
    for(std::size_t i=0;i<wheels.size();++i){
        auto h=r*wheels[i].offset.x+f*wheels[i].offset.z;
        auto id=vehicleSurfaceAt(zones,(s.position.x+h.x)/metresPerUnit,(s.position.z+h.y)/metresPerUnit,fallback);
        applyVehicleSurface(t,id,k.wheels[i]);
    }
}
}
