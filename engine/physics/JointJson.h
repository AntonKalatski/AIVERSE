// Box3D joints from scene JSON, shared by physics::World and physics::Scene (docs/physics.md, "joints").
// kinds: distance, hinge, slider, ball, fixed. Anchors: anchorA / anchorB (body-local) or one world "pivot"; "axis" is a
// world axis (hinge / ball: frame Z, slider: frame X) taken from the bodies' scene poses; "value" is the joint value of
// that pose (hinge radians, slider metres), so limits, motor and spring targets are joint values.
#pragma once
#include "engine/data/Json.h"
#include <box3d/box3d.h>
#include <cmath>
#include <functional>
#include <string>

namespace aiverse::physics {
// A scene joint (scene "joints" order): kind, body indices and the local frames it was made with.
struct JointInfo {
    std::string kind;
    size_t a=0,b=0;
    b3Transform frameA{},frameB{};
};
// Creates the joint or calls fail (which must throw) with a readable message.
inline b3JointId createJsonJoint(b3WorldId world,const Json& j,b3BodyId bodyA,b3BodyId bodyB,JointInfo& info,
                         const std::function<void(const std::string&)>& fail){
    auto ok=[&](bool c,const std::string& m){if(!c)fail(m);};
    auto num=[&](const Json& o,const char* key,float fallback,float lo,float hi){
        if(!o.has(key))return fallback;ok(o[key].isNumber(),std::string(key)+" must be numeric");
        const double v=o[key].fx().toDouble();ok(std::isfinite(v)&&v>=lo&&v<=hi,std::string(key)+" out of range");return float(v);};
    auto v3=[&](const Json& o,b3Vec3 fallback,float limit=10000){
        if(o.isNull())return fallback;ok(o.isArray()&&o.size()==3,"vector requires three numbers");b3Vec3 v;float* out[]={&v.x,&v.y,&v.z};
        for(int i=0;i<3;++i){ok(o[i].isNumber(),"vector must be numeric");const double x=o[i].fx().toDouble();ok(std::isfinite(x)&&std::abs(x)<=limit,"vector out of range");*out[i]=float(x);}
        return v;};
    auto kind=j.getStr("kind","distance");auto aa=v3(j["anchorA"],{0,0,0}),ab=v3(j["anchorB"],{0,0,0});
    info.kind=kind;
    const auto ta=b3Body_GetTransform(bodyA),tb=b3Body_GetTransform(bodyB);
    // pivot: one world point instead of anchorA/anchorB; axis: world joint axis (hinge/ball: frame Z, slider: frame X),
    // both taken from the bodies' scene poses. value: joint value in that pose (limits/targets are given in values).
    if(j.has("pivot")){const auto pw=v3(j["pivot"],{0,0,0});aa=b3InvTransformPoint(ta,pw);ab=b3InvTransformPoint(tb,pw);}
    b3Quat q=b3Quat_identity;
    if(j.has("axis")){auto ax=v3(j["axis"],{0,0,1},1000);float len=std::sqrt(ax.x*ax.x+ax.y*ax.y+ax.z*ax.z);ok(len>1e-6f,"joint axis is zero");
        ax={ax.x/len,ax.y/len,ax.z/len};const b3Vec3 ref=kind=="slider"?b3Vec3{1,0,0}:b3Vec3{0,0,1};
        const float c=ref.x*ax.x+ref.y*ax.y+ref.z*ax.z;
        if(c<-0.999999f)q=kind=="slider"?b3Quat{{0,0,1},0}:b3Quat{{1,0,0},0};   // half turn about a perpendicular axis
        else{b3Vec3 v{ref.y*ax.z-ref.z*ax.y,ref.z*ax.x-ref.x*ax.z,ref.x*ax.y-ref.y*ax.x};float w=1+c;float n=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z+w*w);q={{v.x/n,v.y/n,v.z/n},w/n};}
    }
    // Without "axis" the frames keep each body's own local axes (the original hinge convention). "value" is the joint
    // value of the scene pose: frame B of a hinge is turned (and anchor A of a slider moved) so that the joint reads
    // that value now, and limits, spring targets and jointValue() are all in joint values.
    const bool worldAxis=j.has("axis");
    const float value=num(j,"value",0,-1000,1000);
    b3Quat qa=worldAxis?b3MulQuat(b3Conjugate(ta.q),q):b3Quat_identity,qb=worldAxis?b3MulQuat(b3Conjugate(tb.q),q):b3Quat_identity;
    if(kind=="hinge"&&value!=0)qb=b3MulQuat(qb,b3Quat{{0,0,std::sin(value*0.5f)},std::cos(value*0.5f)});
    if(kind=="slider"&&value!=0){const auto ax=b3RotateVector(b3MulQuat(ta.q,qa),b3Vec3{1,0,0});const auto w=b3TransformPoint(ta,aa);
        aa=b3InvTransformPoint(ta,b3Vec3{w.x-ax.x*value,w.y-ax.y*value,w.z-ax.z*value});}
    auto frames=[&](b3JointDef& d){d.bodyIdA=bodyA;d.bodyIdB=bodyB;d.localFrameA.p=aa;d.localFrameB.p=ab;d.localFrameA.q=qa;d.localFrameB.q=qb;
        d.collideConnected=j.getBool("collide",false);info.frameA=d.localFrameA;info.frameB=d.localFrameB;};
    auto limits=[&](float lo,float hi,float& low,float& high){const auto& l=j["limits"];if(l.isNull())return false;
        ok(l.isArray()&&l.size()==2&&l[0].isNumber()&&l[1].isNumber(),kind+" limits need [min,max]");
        low=float(l[0].fx().toDouble());high=float(l[1].fx().toDouble());
        ok(std::isfinite(low)&&std::isfinite(high)&&low>=lo&&high<=hi&&low<high,kind+" limits out of range");return true;};
    const auto& motor=j["motor"];const auto& spring=j["spring"];
    ok(motor.isNull()||motor.isObject(),"motor must be an object");ok(spring.isNull()||spring.isObject(),"spring must be an object");
    b3JointId id{};
    if(kind=="distance"){auto d=b3DefaultDistanceJointDef();d.base.bodyIdA=bodyA;d.base.bodyIdB=bodyB;d.base.localFrameA.p=aa;d.base.localFrameB.p=ab;d.length=num(j,"length",1,0.01f,1000);id=b3CreateDistanceJoint(world,&d);info.frameA.p=aa;info.frameB.p=ab;}
    else if(kind=="hinge"){
        auto d=b3DefaultRevoluteJointDef();frames(d.base);
        d.enableLimit=limits(-3.1416f,3.1416f,d.lowerAngle,d.upperAngle);
        if(motor.isObject()){d.enableMotor=true;d.motorSpeed=num(motor,"speed",0,-1000,1000);d.maxMotorTorque=num(motor,"maxTorque",10,0,1e9f);}
        if(spring.isObject()){d.enableSpring=true;d.hertz=num(spring,"hertz",1,0,1000);d.dampingRatio=num(spring,"damping",0.7f,0,100);d.targetAngle=num(spring,"target",0,-3.14f,3.14f);}
        id=b3CreateRevoluteJoint(world,&d);
    }
    else if(kind=="slider"){
        auto d=b3DefaultPrismaticJointDef();frames(d.base);
        d.enableLimit=limits(-10000,10000,d.lowerTranslation,d.upperTranslation);
        if(motor.isObject()){d.enableMotor=true;d.motorSpeed=num(motor,"speed",0,-1000,1000);d.maxMotorForce=num(motor,"maxForce",100,0,1e9f);}
        if(spring.isObject()){d.enableSpring=true;d.hertz=num(spring,"hertz",1,0,1000);d.dampingRatio=num(spring,"damping",0.7f,0,100);d.targetTranslation=num(spring,"target",0,-10000,10000);}
        id=b3CreatePrismaticJoint(world,&d);
    }
    else if(kind=="ball"){
        auto d=b3DefaultSphericalJointDef();frames(d.base);
        if(j.has("cone")){d.enableConeLimit=true;d.coneAngle=num(j,"cone",1,0,3.14159f);}
        if(j.has("twist")){const auto& t=j["twist"];ok(t.isArray()&&t.size()==2&&t[0].isNumber()&&t[1].isNumber(),"twist needs [min,max]");
            d.enableTwistLimit=true;d.lowerTwistAngle=float(t[0].fx().toDouble());d.upperTwistAngle=float(t[1].fx().toDouble());
            ok(d.lowerTwistAngle>=-3.11f&&d.upperTwistAngle<=3.11f&&d.lowerTwistAngle<d.upperTwistAngle,"twist out of range");}
        if(spring.isObject()){d.enableSpring=true;d.hertz=num(spring,"hertz",1,0,1000);d.dampingRatio=num(spring,"damping",0.7f,0,100);}
        id=b3CreateSphericalJoint(world,&d);
    }
    else if(kind=="fixed"){auto d=b3DefaultWeldJointDef();frames(d.base);id=b3CreateWeldJoint(world,&d);}
    else ok(false,"unsupported joint "+kind);
    ok(b3Joint_IsValid(id),"invalid "+kind+" joint");
    return id;
}
}
