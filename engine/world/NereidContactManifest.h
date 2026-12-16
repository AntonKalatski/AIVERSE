// Fixed-point part of the authored NEREID surface. Shared by native map
// sampling and presentation without pulling graphics types into the motor.
#pragma once
#include "engine/world/NereidEntityManifest.h"
#include "engine/mechanics/world/WorldAssets.h"
#include "engine/world/nereid/NereidRiverGrade.h"
#include "engine/world/nereid/NereidVortices.h"

namespace aiverse::world::nereid_manifest_detail {
inline Real coordinate(const Json& j,const char* field,Real max=100000_fx) {
    if(!j.isNumber() || j.fx() < -max || j.fx() > max)
        throw JsonError(std::string("nereidWater.")+field+": invalid number");
    return j.fx();
}
inline Real positive(const Json& j,const char* field,Real max=100000_fx) {
    const Real x=coordinate(j,field,max);
    if(x<=0_fx)throw JsonError(std::string("nereidWater.")+field+": must be positive");
    return x;
}
inline lib::nereid::WaterKind kind(const std::string& s) {
    using K=lib::nereid::WaterKind;
    if(s=="ocean")return K::Ocean;
    if(s=="lake")return K::Lake;
    if(s=="river")return K::River;
    if(s=="pool")return K::Pool;
    if(s=="puddle")return K::Puddle;
    throw JsonError("nereidWater.kind: unknown value");
}
template<class Surface>
void readContact(const Json& j, Surface& s, lib::nereid::WaterRiverGradeComponent& grade, bool& useGrade) {
    using namespace lib::nereid;
    if(!j.isObject())throw JsonError("nereidWater.surface: expected object");
    if(j.has("id"))s.id=uint64_t(worldInteger(j,"id",0,1,2147483647));
    s.body.kind=kind(j.getStr("kind","lake"));
    const auto shape=j.getStr("shape","box");
    if(shape=="infinite")s.body.footprint=WaterFootprint::Infinite;
    else if(shape=="box")s.body.footprint=WaterFootprint::Box;
    else if(shape=="disc")s.body.footprint=WaterFootprint::Disc;
    else if(shape=="polygon"||shape=="river") {
        s.useGeometry=true;
        s.geometry.kind=shape=="polygon"?WaterGeometryKind::Polygon:WaterGeometryKind::RiverSpline;
    }else throw JsonError("nereidWater.shape: unknown value");
    s.body.enabled=j.getBool("enabled",true);
    s.body.surfaceY=coordinate(j["surfaceY"],"surfaceY");
    s.body.bottomY=coordinate(j["bottomY"],"bottomY");
    if(s.body.surfaceY<=s.body.bottomY)
        throw JsonError("nereidWater: surfaceY must exceed bottomY");
    if(j.has("center"))s.body.center=worldVector(j["center"],100000_fx);
    if(j.has("flow"))s.body.flow=worldVector(j["flow"],1000_fx);
    if(j.has("priority"))s.body.priority=int32_t(worldInteger(j,"priority",0,-1000000,1000000));
    if(s.body.footprint==WaterFootprint::Box&&!s.useGeometry) {
        if(!j["halfExtents"].isArray()||j["halfExtents"].size()!=2)
            throw JsonError("nereidWater.halfExtents: expected [x,z]");
        s.body.halfExtents={
            positive(j["halfExtents"][0],"halfExtents",100000_fx),
            positive(j["halfExtents"][1],"halfExtents",100000_fx)};
    }
    if(s.body.footprint==WaterFootprint::Disc&&!s.useGeometry)
        s.body.radius=positive(j["radius"],"radius");
    if(s.useGeometry) {
        const auto& pts=j["points"];
        if(!pts.isArray()||pts.size()>kMaxWaterGeometryPoints)
            throw JsonError("nereidWater.points: invalid array");
        for(const auto& p:pts.items()) {
            const size_t required=s.geometry.kind==WaterGeometryKind::Polygon?2:3;
            if(!p.isArray()||p.size()!=required)
                throw JsonError("nereidWater.points: expected [x,z] or [x,z,width]");
            WaterGeometryPoint point;
            point.x=coordinate(p[0],"point.x");
            point.z=coordinate(p[1],"point.z");
            if(required==3)point.halfWidth=positive(p[2],"point.width");
            s.geometry.points.push_back(point);
        }
        if(!validWaterGeometry(s.geometry))
            throw JsonError("nereidWater.geometry: insufficient or invalid points");
    }
    if(j.has("currentField")) {
        const auto& current=j["currentField"];
        if(!current.isObject() || !s.useGeometry ||
           s.geometry.kind!=WaterGeometryKind::RiverSpline)
            throw JsonError("nereidWater.currentField: expected river spline profile");
        auto& field=s.currentField;
        field.enabled=current.getBool("enabled",true);
        if(current.has("bankFade"))
            field.bankFade=coordinate(current["bankFade"],"current.bankFade",1_fx);
        const auto& nodes=current["nodes"];
        if(!nodes.isArray() || nodes.size()!=s.geometry.points.size())
            throw JsonError("nereidWater.currentField.nodes: expected one [downstream,lateral,shear] per river point");
        for(const auto& node:nodes.items()) {
            if(!node.isArray() || node.size()!=3)
                throw JsonError("nereidWater.currentField.nodes: expected triple");
            field.nodes.push_back({
                coordinate(node[0],"current.downstream",1000_fx),
                coordinate(node[1],"current.lateral",1000_fx),
                coordinate(node[2],"current.shear",1000_fx)});
        }
        if(field.enabled && !validWaterCurrentField(field,&s.geometry))
            throw JsonError("nereidWater.currentField: invalid river current profile");
        s.useCurrentField=true;
    }
    if(j.has("vortices")) {
        const auto& vortices=j["vortices"];
        if(!vortices.isArray() || vortices.size()>kMaxWaterVortices)
            throw JsonError("nereidWater.vortices: expected at most 16 entries");
        for(const auto& entry:vortices.items()) {
            if(!entry.isArray() || entry.size()!=5)
                throw JsonError("nereidWater.vortices: expected [x,z,radius,circulation,radial]");
            WaterVortex vortex;
            vortex.center={
                coordinate(entry[0],"vortex.x"),
                coordinate(entry[1],"vortex.z")};
            vortex.radius=positive(entry[2],"vortex.radius",10000_fx);
            vortex.circulation=coordinate(entry[3],"vortex.circulation",1000_fx);
            vortex.radial=coordinate(entry[4],"vortex.radial",1000_fx);
            s.vortices.vortices.push_back(vortex);
        }
        s.useVortices=true;
        if(!validWaterVortexField(s.vortices))
            throw JsonError("nereidWater.vortices: invalid vortex field");
    }
    if(j.has("grade")){
        const auto& g=j["grade"];if(!g.isObject()||!s.useGeometry||s.geometry.kind!=WaterGeometryKind::RiverSpline)throw JsonError("nereidWater.grade requires river");
        useGrade=true;
        if(g.has("origin")){if(!g["origin"].isArray()||g["origin"].size()!=2)throw JsonError("nereidWater.grade.origin");grade.origin={coordinate(g["origin"][0],"grade.origin"),coordinate(g["origin"][1],"grade.origin")};}
        if(g.has("risePerMetre")){if(!g["risePerMetre"].isArray()||g["risePerMetre"].size()!=2)throw JsonError("nereidWater.grade.risePerMetre");grade.risePerMetre={coordinate(g["risePerMetre"][0],"grade.rise",1_fx),coordinate(g["risePerMetre"][1],"grade.rise",1_fx)};}
        if(g.has("slopeDegrees")){
            const auto slope=coordinate(g["slopeDegrees"],"grade.slopeDegrees",20_fx);
            const auto heading=g.has("downhillHeadingDegrees")?coordinate(g["downhillHeadingDegrees"],"grade.heading",360_fx):0_fx;
            const auto angle=slope/360_fx;const auto rise=fxSinTurns(angle)/fxCosTurns(angle);
            grade.risePerMetre={-fxSinTurns(heading/360_fx)*rise,-fxCosTurns(heading/360_fx)*rise};
        }
        grade.automaticCurrent=g.getBool("automaticCurrent",true);
        if(g.has("responseSeconds"))grade.responseSeconds=positive(g["responseSeconds"],"grade.response",60_fx);
        if(g.has("maxSpeed"))grade.maxSpeed=positive(g["maxSpeed"],"grade.maxSpeed",100_fx);
        if(!validWaterRiverGrade(grade))throw JsonError("nereidWater.grade invalid");
    }
}
} // namespace aiverse::world::nereid_manifest_detail
