#pragma once
#include "engine/mechanics/Namespace.h"
// vehicle-controllers: deterministic kinematic vehicle controllers (wheeled arcade-sim, tracked, hover, flight).
// Fixed math, integer ticks, no physics backend authority. The collision owner reports ground/wheel contacts
// (VehicleContacts) and resolves collisions after the step (vehicleResolveCollision); the controller integrates
// the pose itself. Determinism/network model: VehicleState is the authoritative record (save/hash it; clients
// predict by running the same step and roll back by restoring it). A Box3D world may only mirror the result.
// Axes: X/Z ground plane, Y up; yaw in turns around +Y (yaw 0 faces +Z, +X is right, positive yaw turns right).
#include "engine/core/Fixed.h"
#include "engine/core/FixedMath.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
namespace aiverse::lib::mechanics {
inline constexpr Fixed kVehicleCoordLimit=Fixed::fromInt(100000),kVehicleMaxSpeed=Fixed::fromInt(1000),kVehicleMaxMass=Fixed::fromInt(1000000),
    kVehicleMaxExtent=Fixed::fromInt(1000),kVehicleTwoPi=Fixed::fromRatio(6283185,1000000),kVehicleRpmPerRadS=Fixed::fromRatio(9549297,1000000);
inline constexpr std::size_t kVehicleMaxWheels=16,kVehicleMaxCurve=64,kVehicleMaxGears=16;

enum class VehicleKind:uint8_t{Wheeled,Tracked,Hover,Flight};
enum class VehicleEventKind:uint8_t{
    None,GearChanged,DriftStarted,DriftEnded,Airborne,Landed,Stalled,StallRecovered,WheelSpin,              // controllers
    ZoneDamaged,ZoneDestroyed,ZoneRepaired,Disabled,Repaired,DamageIgnored,                               // damage zones
    SeatEntered,SeatExited,SeatSwitched,EnterRefused,ExitRefused,SwitchRefused,Ejected,Locked,Unlocked    // seats
};
// subject: zone/seat/wheel id; actor: occupant; value: gear, milli speed/impulse, health or reason code.
struct VehicleEvent{VehicleEventKind kind=VehicleEventKind::None;int64_t subject=0,actor=0,value=0;bool operator==(const VehicleEvent&)const=default;};

// Piecewise-linear curve (x ascending), clamped outside: torque over rpm, grip over slip.
struct VehicleCurvePoint{Fixed x,y;bool operator==(const VehicleCurvePoint&)const=default;};
using VehicleCurve=std::vector<VehicleCurvePoint>;

struct VehicleWheelDef{Vec3 offset{};Fixed radius=Fixed::fromRatio(33,100);bool driven=false,steered=false,braked=true,handbrake=false;};
// Per-wheel spring/damper suspension (opt-in: stiffness 0 keeps the quasi-static load transfer of earlier versions and
// leaves the body slots zero, so states, saves and hashes stay byte-identical). The sprung body has heave, pitch and
// roll; each wheel spring carries load = stiffness * compression + damping * compression rate (+ bump stop past
// `travel`, + anti-roll between mirrored wheels of an axle) and that load is the tyre's normal force. The body is
// integrated in fixed sub-steps of at most 1/240 s (more for stiff setups), so 30, 60 and 120 Hz ticks agree.
struct VehicleSuspensionConfig{
    Fixed stiffness{};                                   // N/m per wheel; 0 = off
    Fixed damping=Fixed::fromInt(3000);                  // N*s/m per wheel
    Fixed travel=Fixed::fromRatio(2,10);                 // m of compression from full droop to the bump stop
    Fixed bumpStop=Fixed::fromInt(10);                   // stiffness multiplier past `travel`
    Fixed antiRoll{};                                    // N/m between the two wheels of an axle (mirrored x, same z)
    bool enabled()const{return stiffness>Fixed{};}
};
struct VehicleWheeledConfig{
    Fixed mass=Fixed::fromInt(1200),gravity=Fixed::fromRatio(981,100),cgHeight=Fixed::fromRatio(45,100);
    VehicleCurve torque{{Fixed::fromInt(900),Fixed::fromInt(170)},{Fixed::fromInt(4500),Fixed::fromInt(260)},{Fixed::fromInt(7000),Fixed::fromInt(200)}}; // rpm -> Nm
    Fixed idleRpm=Fixed::fromInt(900),redlineRpm=Fixed::fromInt(7000),shiftUpRpm=Fixed::fromInt(6300),shiftDownRpm=Fixed::fromInt(2600);
    std::vector<Fixed> gears{Fixed::fromRatio(32,10),Fixed::fromRatio(21,10),Fixed::fromRatio(15,10),Fixed::fromRatio(115,100),Fixed::fromRatio(92,100)};
    Fixed reverseGear=Fixed::fromRatio(3,1),finalDrive=Fixed::fromRatio(37,10),efficiency=Fixed::fromRatio(85,100);
    uint32_t shiftTicks=12;bool automatic=true;
    Fixed brakeForce=Fixed::fromInt(14000),handbrakeForce=Fixed::fromInt(6000),handbrakeGrip=Fixed::fromRatio(35,100); // N total, lateral grip multiplier
    Fixed maxSteer=Fixed::fromRatio(1,10),steerRate=Fixed::fromRatio(1,2),steerFalloffSpeed=Fixed::fromInt(40);        // turns, turns/s, m/s
    Fixed friction=Fixed::fromRatio(11,10);                                                                            // peak tyre mu
    VehicleCurve longitudinalGrip{{1_fx,1_fx},{2_fx,Fixed::fromRatio(8,10)}};                                          // demand/limit -> grip
    VehicleCurve lateralGrip{{Fixed{},Fixed{}},{Fixed::fromRatio(2,100),1_fx},{Fixed::fromRatio(8,100),Fixed::fromRatio(85,100)}}; // slip turns -> grip
    Fixed drag=Fixed::fromRatio(4,10),rolling=Fixed::fromInt(12);                                                       // N/(m/s)^2, N/(m/s)
    Fixed driftEnter=Fixed::fromRatio(3,100),driftExit=Fixed::fromRatio(15,1000),driftMinSpeed=Fixed::fromInt(8);       // rear slip turns
    std::vector<VehicleWheelDef> wheels{
        {{-Fixed::fromRatio(8,10),{},Fixed::fromRatio(13,10)},Fixed::fromRatio(33,100),false,true,true,false},
        {{Fixed::fromRatio(8,10),{},Fixed::fromRatio(13,10)},Fixed::fromRatio(33,100),false,true,true,false},
        {{-Fixed::fromRatio(8,10),{},-Fixed::fromRatio(13,10)},Fixed::fromRatio(33,100),true,false,true,true},
        {{Fixed::fromRatio(8,10),{},-Fixed::fromRatio(13,10)},Fixed::fromRatio(33,100),true,false,true,true}};
    VehicleSuspensionConfig suspension;                                                                                 // off by default
};
// Differential steering: each track approaches its target speed (throttle +/- steer); pivot turns at zero throttle.
struct VehicleTrackedConfig{
    Fixed mass=Fixed::fromInt(30000),gravity=Fixed::fromRatio(981,100),maxSpeed=Fixed::fromInt(15),reverseSpeed=Fixed::fromInt(6);
    Fixed acceleration=Fixed::fromInt(4),braking=Fixed::fromInt(8),trackWidth=Fixed::fromRatio(28,10),lateralGrip=Fixed::fromInt(8),drag=Fixed::fromRatio(1,10);
    Fixed pivotSpeed=Fixed::fromInt(3);   // track speed difference (each side) at full steer, m/s
};
// Altitude hold over the owner-reported ground height, thrust along the heading, lateral drift damping.
struct VehicleHoverConfig{
    Fixed mass=Fixed::fromInt(800),gravity=Fixed::fromRatio(981,100),height=Fixed::fromRatio(15,10),stiffness=Fixed::fromInt(30),damping=Fixed::fromInt(9);
    Fixed thrust=Fixed::fromInt(9000),reverseThrust=Fixed::fromInt(4000),drag=Fixed::fromRatio(15,10),lateralDamping=Fixed::fromRatio(15,10);
    Fixed turnRate=Fixed::fromRatio(45,100),yawResponse=Fixed::fromInt(3);          // turns/s, turns/s^2
};
// Arcade flight: thrust/drag airspeed, pitch/roll/yaw rates, banked turns, lift below stallSpeed fades to a sink.
struct VehicleFlightConfig{
    Fixed mass=Fixed::fromInt(5000),gravity=Fixed::fromRatio(981,100),thrust=Fixed::fromInt(60000),drag=Fixed::fromRatio(15,10);
    Fixed stallSpeed=Fixed::fromInt(35),recoverSpeed=Fixed::fromInt(42),pitchRate=Fixed::fromRatio(2,10),rollRate=Fixed::fromRatio(5,10),yawRate=Fixed::fromRatio(5,100);
    Fixed maxPitch=Fixed::fromRatio(2,10),maxRoll=Fixed::fromRatio(2,10),bankTurnRate=Fixed::fromRatio(12,100),levelRate=Fixed::fromRatio(15,100);
    Fixed stallAuthority=Fixed::fromRatio(3,10),stallPitchDrop=Fixed::fromRatio(8,100),sinkRecovery=Fixed::fromInt(4),groundFriction=Fixed::fromInt(2);
};
struct VehicleControllerDef{VehicleKind kind=VehicleKind::Wheeled;VehicleWheeledConfig wheeled;VehicleTrackedConfig tracked;VehicleHoverConfig hover;VehicleFlightConfig flight;};

// Player-equivalent input (bots produce the same struct). throttle/brake 0..1, steer/pitch/roll/yaw -1..1.
// Wheeled automatic: brake at a standstill engages reverse, where brake drives backward and throttle brakes.
struct VehicleInput{Fixed throttle{},brake{},steer{},pitch{},roll{},yaw{};bool handbrake=false,shiftUp=false,shiftDown=false;};
// Owner-reported contacts for this tick. wheels empty = every wheel follows `grounded`; else one per wheel.
// groundHeight: support height under the vehicle (hover: height below within its sensor range, grounded=false: none).
// Surfaces (VehicleSurfaces.h): grip multiplies the tyre friction limit, rolling the rolling resistance (0..16), surface
// is the host's surface id (telemetry only). height: support height under this wheel relative to groundHeight (m,
// kerbs and bumps; read only with suspension).
struct VehicleWheelContact{bool grounded=true;Fixed grip=1_fx,rolling=1_fx,height{};int64_t surface=0;};
struct VehicleContacts{bool grounded=true;Fixed groundHeight{};Vec3 groundNormal{Fixed{},1_fx,Fixed{}};Fixed grip=1_fx,rolling=1_fx;int64_t surface=0;std::vector<VehicleWheelContact> wheels;};
// Multipliers from damage zones (vehiclePerformance) or owner modifiers, each 0..1.
struct VehiclePerformance{Fixed engine=1_fx,grip=1_fx,steering=1_fx,brakes=1_fx,lift=1_fx;bool operator==(const VehiclePerformance&)const=default;};

struct VehicleState{
    Vec3 position{},velocity{};
    Fixed yaw,yawRate,pitch,roll,steer,rpm,airspeed,sink,longAccel,trackLeft,trackRight;
    int32_t gear=1;uint32_t shiftUntil=0,slipMask=0,lastTick=0;
    bool grounded=true,drifting=false,stalled=false,initialized=false;
};
// Wheeled vehicles keep their sprung-body motion in slots the other kinds use for their own state (flight pitch/roll/
// sink/airspeed, tracked track speeds), so VehicleState records (kind 88), host saves, hashes and region transfers keep
// their layout: sink = heave (m of compression at the body reference, + = lower), airspeed = heave rate (m/s),
// pitch (turns, + = nose up) / trackLeft = pitch rate (turns/s), roll (turns, + = right side down) / trackRight = roll
// rate. Always zero without suspension. Read and write them only through vehicleBody / setVehicleBody.
struct VehicleBodyMotion{Fixed heave,heaveRate,pitch,pitchRate,roll,rollRate;bool operator==(const VehicleBodyMotion&)const=default;};
inline VehicleBodyMotion vehicleBody(const VehicleState& s){return {s.sink,s.airspeed,s.pitch,s.trackLeft,s.roll,s.trackRight};}
inline void setVehicleBody(VehicleState& s,const VehicleBodyMotion& b){s.sink=b.heave;s.airspeed=b.heaveRate;s.pitch=b.pitch;s.trackLeft=b.pitchRate;s.roll=b.roll;s.trackRight=b.rollRate;}

// Per-step telemetry (presentation, HUD, tuning, tests; never fed back into the simulation). Wheel values in the
// wheel's own frame: load N (tyre normal force), compression m (suspension, 0 without), longForce / latForce N,
// slip turns (lateral slip angle). braking: the brake pedal acts on this wheel; locked: the brake (or handbrake)
// demand exceeded the tyre limit (a skidding wheel); slipping: any friction-circle limit hit (spin, skid or slide).
struct VehicleWheelTelemetry{Fixed load,compression,longForce,latForce,slip;int64_t surface=0;bool grounded=false,braking=false,locked=false,slipping=false;
    bool operator==(const VehicleWheelTelemetry&)const=default;};
struct VehicleTelemetry{
    uint32_t wheelCount=0;std::array<VehicleWheelTelemetry,kVehicleMaxWheels> wheels{};
    Fixed speed,longAccel,latAccel,brakeForce;      // m/s, m/s^2 (vehicle frame), N of applied brake force
    VehicleBodyMotion body{};                       // after the step (zero without suspension)
    bool suspended=false,braking=false,skidding=false,drifting=false;
    bool operator==(const VehicleTelemetry&)const=default;
};
struct VehicleStepResult{std::vector<VehicleEvent> events;Fixed forwardSpeed,slipAngle;uint32_t slipMask=0;Vec3 from{},to{};VehicleTelemetry telemetry;};

namespace vehicleDetail {
inline bool tickOk(bool initialized,uint32_t last,uint32_t tick){return !initialized||tick>last;}
inline bool vehicleBounded(Vec3 p,Fixed m){return p.x>= -m&&p.x<=m&&p.y>= -m&&p.y<=m&&p.z>= -m&&p.z<=m;}
inline bool vehiclePositive(Fixed v,Fixed hi){return v>Fixed{}&&v<=hi;}
inline bool vehicleNonneg(Fixed v,Fixed hi){return v>=Fixed{}&&v<=hi;}
inline bool vehicleUnitRange(Fixed v,bool signedRange){return v<=1_fx&&v>=(signedRange? -1_fx:Fixed{});}
inline Fixed wrap(Fixed t){int64_t r=t.raw%Fixed::kOne;if(r>Fixed::kOne/2)r-=Fixed::kOne;else if(r<= -Fixed::kOne/2)r+=Fixed::kOne;return Fixed::fromRaw(r);}
inline Fixed sign(Fixed v){return v>Fixed{}?1_fx:v<Fixed{}? -1_fx:Fixed{};}
inline Fixed toward(Fixed v,Fixed target,Fixed step){if(v<target)return fxMin(target,v+step);return fxMax(target,v-step);}
inline Vec2 forward(Fixed yaw){return {fxSinTurns(yaw),fxCosTurns(yaw)};}
inline Vec2 rightOf(Vec2 f){return {f.y,-f.x};}
inline Vec2 rotate(Vec2 f,Fixed turns){auto c=fxCosTurns(turns),s=fxSinTurns(turns);return {f.x*c+f.y*s,f.y*c-f.x*s};}
inline bool curveOk(const VehicleCurve& c){
    if(c.empty()||c.size()>kVehicleMaxCurve)return false;
    for(std::size_t i=0;i<c.size();++i){if(fxAbs(c[i].x)>Fixed::fromInt(100000)||fxAbs(c[i].y)>Fixed::fromInt(100000))return false;if(i&&!(c[i-1].x<c[i].x))return false;}return true;
}
inline Fixed curve(const VehicleCurve& c,Fixed x){
    if(x<=c.front().x)return c.front().y;
    for(std::size_t i=1;i<c.size();++i)if(x<=c[i].x){auto t=(x-c[i-1].x)/(c[i].x-c[i-1].x);return c[i-1].y+(c[i].y-c[i-1].y)*t;}
    return c.back().y;
}
inline Fixed capped(Fixed v,Fixed limit){return fxClamp(v,-limit,limit);}
inline void vertical(VehicleState& s,const VehicleContacts& k,Fixed gravity,Fixed dt,VehicleStepResult& out){
    if(k.grounded){
        if(!s.grounded)out.events.push_back({VehicleEventKind::Landed,0,0,(fxAbs(s.velocity.y)*Fixed::fromInt(1000)).toInt()});
        s.position.y=k.groundHeight;s.velocity.y={};s.grounded=true;
    }else{
        if(s.grounded)out.events.push_back({VehicleEventKind::Airborne,0,0,0});
        s.grounded=false;s.velocity.y-=gravity*dt;s.position.y+=s.velocity.y*dt;
    }
}
}

inline bool valid(const VehicleWheeledConfig& c){
    using namespace vehicleDetail;
    if(!vehiclePositive(c.mass,kVehicleMaxMass)||!vehicleNonneg(c.gravity,Fixed::fromInt(100))||!vehicleNonneg(c.cgHeight,Fixed::fromInt(10))||!curveOk(c.torque)||!curveOk(c.longitudinalGrip)||!curveOk(c.lateralGrip))return false;
    if(!(c.idleRpm>Fixed{}&&c.idleRpm<c.redlineRpm&&c.redlineRpm<=Fixed::fromInt(30000)&&c.shiftDownRpm>=c.idleRpm&&c.shiftDownRpm<c.shiftUpRpm&&c.shiftUpRpm<=c.redlineRpm))return false;
    if(c.gears.empty()||c.gears.size()>kVehicleMaxGears||!vehiclePositive(c.reverseGear,Fixed::fromInt(50))||!vehiclePositive(c.finalDrive,Fixed::fromInt(50))||!vehiclePositive(c.efficiency,1_fx)||c.shiftTicks>600)return false;
    for(std::size_t i=0;i<c.gears.size();++i)if(!vehiclePositive(c.gears[i],Fixed::fromInt(50))||(i&&!(c.gears[i]<c.gears[i-1])))return false;
    if(!vehicleNonneg(c.brakeForce,Fixed::fromInt(10000000))||!vehicleNonneg(c.handbrakeForce,Fixed::fromInt(10000000))||!vehicleNonneg(c.handbrakeGrip,1_fx)||!vehicleNonneg(c.maxSteer,Fixed::fromRatio(1,4))||!vehicleNonneg(c.steerRate,Fixed::fromInt(10))||!vehicleNonneg(c.steerFalloffSpeed,kVehicleMaxSpeed))return false;
    if(!vehiclePositive(c.friction,Fixed::fromInt(10))||!vehicleNonneg(c.drag,Fixed::fromInt(1000))||!vehicleNonneg(c.rolling,Fixed::fromInt(100000))||!vehicleNonneg(c.driftExit,c.driftEnter)||c.driftEnter>Fixed::fromRatio(1,4)||!vehicleNonneg(c.driftMinSpeed,kVehicleMaxSpeed))return false;
    if(c.wheels.empty()||c.wheels.size()>kVehicleMaxWheels)return false;
    bool driven=false;for(const auto& w:c.wheels){if(!vehicleBounded(w.offset,Fixed::fromInt(50))||!vehiclePositive(w.radius,Fixed::fromInt(5)))return false;driven=driven||w.driven;}
    const auto& sp=c.suspension;
    if(!vehicleNonneg(sp.stiffness,Fixed::fromInt(1000000))||!vehicleNonneg(sp.damping,Fixed::fromInt(200000))||!vehiclePositive(sp.travel,Fixed::fromInt(2))
        ||!vehicleNonneg(sp.bumpStop,Fixed::fromInt(100))||!vehicleNonneg(sp.antiRoll,Fixed::fromInt(1000000)))return false;
    return driven;
}
inline bool valid(const VehicleTrackedConfig& c){
    using namespace vehicleDetail;
    return vehiclePositive(c.mass,kVehicleMaxMass)&&vehicleNonneg(c.gravity,Fixed::fromInt(100))&&vehiclePositive(c.maxSpeed,kVehicleMaxSpeed)&&vehicleNonneg(c.reverseSpeed,kVehicleMaxSpeed)&&vehiclePositive(c.acceleration,Fixed::fromInt(1000))
        &&vehiclePositive(c.braking,Fixed::fromInt(1000))&&vehiclePositive(c.trackWidth,Fixed::fromInt(50))&&vehicleNonneg(c.lateralGrip,Fixed::fromInt(1000))&&vehicleNonneg(c.drag,Fixed::fromInt(100))&&vehicleNonneg(c.pivotSpeed,kVehicleMaxSpeed);
}
inline bool valid(const VehicleHoverConfig& c){
    using namespace vehicleDetail;
    return vehiclePositive(c.mass,kVehicleMaxMass)&&vehicleNonneg(c.gravity,Fixed::fromInt(100))&&vehiclePositive(c.height,Fixed::fromInt(100))&&vehicleNonneg(c.stiffness,Fixed::fromInt(1000))&&vehicleNonneg(c.damping,Fixed::fromInt(1000))
        &&vehicleNonneg(c.thrust,Fixed::fromInt(100000000))&&vehicleNonneg(c.reverseThrust,Fixed::fromInt(100000000))&&vehicleNonneg(c.drag,Fixed::fromInt(10000))&&vehicleNonneg(c.lateralDamping,Fixed::fromInt(1000))
        &&vehicleNonneg(c.turnRate,Fixed::fromInt(10))&&vehiclePositive(c.yawResponse,Fixed::fromInt(100));
}
inline bool valid(const VehicleFlightConfig& c){
    using namespace vehicleDetail;
    return vehiclePositive(c.mass,kVehicleMaxMass)&&vehicleNonneg(c.gravity,Fixed::fromInt(100))&&vehicleNonneg(c.thrust,Fixed::fromInt(100000000))&&vehicleNonneg(c.drag,Fixed::fromInt(10000))
        &&vehiclePositive(c.stallSpeed,kVehicleMaxSpeed)&&c.recoverSpeed>=c.stallSpeed&&c.recoverSpeed<=kVehicleMaxSpeed&&vehicleNonneg(c.pitchRate,Fixed::fromInt(10))&&vehicleNonneg(c.rollRate,Fixed::fromInt(10))
        &&vehicleNonneg(c.yawRate,Fixed::fromInt(10))&&vehiclePositive(c.maxPitch,Fixed::fromRatio(24,100))&&vehiclePositive(c.maxRoll,Fixed::fromRatio(24,100))&&vehicleNonneg(c.bankTurnRate,Fixed::fromInt(10))
        &&vehicleNonneg(c.levelRate,Fixed::fromInt(10))&&vehicleNonneg(c.stallAuthority,1_fx)&&vehicleNonneg(c.stallPitchDrop,Fixed::fromInt(10))&&vehicleNonneg(c.sinkRecovery,Fixed::fromInt(1000))&&vehicleNonneg(c.groundFriction,Fixed::fromInt(1000));
}
inline bool valid(const VehicleControllerDef& d){
    switch(d.kind){
    case VehicleKind::Wheeled:return valid(d.wheeled);
    case VehicleKind::Tracked:return valid(d.tracked);
    case VehicleKind::Hover:return valid(d.hover);
    case VehicleKind::Flight:return valid(d.flight);
    }
    return false;
}
inline bool valid(const VehicleInput& in){
    using vehicleDetail::vehicleUnitRange;
    return vehicleUnitRange(in.throttle,false)&&vehicleUnitRange(in.brake,false)&&vehicleUnitRange(in.steer,true)&&vehicleUnitRange(in.pitch,true)&&vehicleUnitRange(in.roll,true)&&vehicleUnitRange(in.yaw,true);
}
inline bool valid(const VehiclePerformance& p){
    using vehicleDetail::vehicleNonneg;return vehicleNonneg(p.engine,1_fx)&&vehicleNonneg(p.grip,1_fx)&&vehicleNonneg(p.steering,1_fx)&&vehicleNonneg(p.brakes,1_fx)&&vehicleNonneg(p.lift,1_fx);
}
inline bool valid(const VehicleContacts& k){
    using vehicleDetail::vehicleNonneg;
    if(!vehicleDetail::vehicleBounded({Fixed{},k.groundHeight,Fixed{}},kVehicleCoordLimit)||!vehicleDetail::vehicleBounded(k.groundNormal,1_fx)||k.groundNormal.y<=Fixed{}||!vehicleNonneg(k.grip,Fixed::fromInt(4))
        ||!vehicleNonneg(k.rolling,Fixed::fromInt(16))||k.wheels.size()>kVehicleMaxWheels)return false;
    for(const auto& w:k.wheels)if(!vehicleNonneg(w.grip,Fixed::fromInt(4))||!vehicleNonneg(w.rolling,Fixed::fromInt(16))||fxAbs(w.height)>Fixed::fromInt(10))return false;return true;
}
inline bool valid(const VehicleState& s){
    using namespace vehicleDetail;
    auto turnOk=[](Fixed t){return t>= -1_fx&&t<=1_fx;};
    return vehicleBounded(s.position,kVehicleCoordLimit)&&vehicleBounded(s.velocity,kVehicleMaxSpeed)&&turnOk(s.yaw)&&turnOk(s.pitch)&&turnOk(s.roll)&&turnOk(s.steer)&&fxAbs(s.yawRate)<=Fixed::fromInt(100)
        &&s.rpm>=Fixed{}&&s.rpm<=Fixed::fromInt(30000)&&fxAbs(s.airspeed)<=kVehicleMaxSpeed&&fxAbs(s.sink)<=kVehicleMaxSpeed&&fxAbs(s.longAccel)<=Fixed::fromInt(100000)
        &&fxAbs(s.trackLeft)<=kVehicleMaxSpeed&&fxAbs(s.trackRight)<=kVehicleMaxSpeed&&s.gear>= -1&&s.gear<=int32_t(kVehicleMaxGears)&&(!s.initialized||s.shiftUntil<=s.lastTick+601);
}

// Static compression of every spring on level ground (m): mass * gravity / wheels / stiffness; 0 without suspension.
inline Fixed vehicleStaticSag(const VehicleWheeledConfig& c){
    if(!c.suspension.enabled()||c.wheels.empty())return {};
    return fxMin(c.mass*c.gravity/int64_t(c.wheels.size())/c.suspension.stiffness,Fixed::fromInt(4));
}
// Initial state at a pose (gear 1, idle rpm, grounded; a suspended body rests at its static sag).
inline VehicleState makeVehicleState(const VehicleControllerDef& d,Vec3 position,Fixed yaw){
    VehicleState s;s.position=position;s.yaw=vehicleDetail::wrap(yaw);s.rpm=d.kind==VehicleKind::Wheeled?d.wheeled.idleRpm:Fixed{};s.grounded=true;
    if(d.kind==VehicleKind::Wheeled)s.sink=vehicleStaticSag(d.wheeled);
    return s;
}
// Teleport (respawn) keeping gear and initialization: zero motion, idle engine.
inline void respawnVehicle(const VehicleControllerDef& d,VehicleState& s,Vec3 position,Fixed yaw){
    auto keep=s;s=makeVehicleState(d,position,yaw);s.lastTick=keep.lastTick;s.initialized=keep.initialized;s.gear=keep.gear<1?1:keep.gear;if(d.kind==VehicleKind::Wheeled)s.gear=1;
}
// Collision response after the owner's sweep: place at `position`, remove the velocity into `normal` (unit, pointing
// out of the obstacle) with restitution 0..1. Returns the normal impulse per unit mass (m/s) for damage rules.
inline Fixed vehicleResolveCollision(VehicleState& s,Vec3 position,Vec3 normal,Fixed restitution=Fixed{}){
    s.position=position;auto into=s.velocity.dot(normal);if(into>=Fixed{})return {};
    auto change=-into*(1_fx+fxClamp(restitution,Fixed{},1_fx));s.velocity+=normal*change;return change;
}
// Car against car after the owner found the overlap: `normal` is unit, pointing from b to a. Exchanges the closing
// speed along the normal with restitution 0..1, weighted by mass (equal masses: half each way, the grid-map host's
// rule). Positions stay with the owner (it pushes the bodies apart). Returns the velocity change of a along the
// normal (m/s, 0 when separating) for crash damage.
inline Fixed vehicleResolvePair(VehicleState& a,VehicleState& b,Vec3 normal,Fixed restitution,Fixed massA=1_fx,Fixed massB=1_fx){
    auto vrel=(a.velocity-b.velocity).dot(normal);if(vrel>=Fixed{})return {};
    auto e=1_fx+fxClamp(restitution,Fixed{},1_fx);
    if(massA==massB){auto j=-vrel*e/2;a.velocity+=normal*j;b.velocity=b.velocity-normal*j;return j;}
    if(massA<=Fixed{}||massB<=Fixed{})return {};
    auto ja=-vrel*e*massB/(massA+massB),jb=-vrel*e*massA/(massA+massB);
    a.velocity+=normal*ja;b.velocity=b.velocity-normal*jb;return ja;
}
inline Fixed vehicleForwardSpeed(const VehicleState& s){auto f=vehicleDetail::forward(s.yaw);return s.velocity.x*f.x+s.velocity.z*f.y;}

namespace vehicleDetail {
// Sprung body over the wheel springs (VehicleSuspensionConfig). Point masses at the wheels give the pitch and roll
// inertia; angles and rates are radians inside the step and turns in the state slots (vehicleBody).
struct SuspensionSetup{
    int n=0;bool any=false;Fixed wheelMass,pitchInertia,rollInertia;
    std::array<Fixed,kVehicleMaxWheels> x{},z{},road{};std::array<bool,kVehicleMaxWheels> grounded{};std::array<int8_t,kVehicleMaxWheels> mate{};
};
struct SuspensionPose{Fixed heave,heaveRate,pitch,pitchRate,roll,rollRate;};   // m, m/s, rad, rad/s
inline SuspensionSetup suspensionSetup(const VehicleWheeledConfig& c,const VehicleContacts& k){
    SuspensionSetup u;u.n=int(c.wheels.size());u.wheelMass=c.mass/int64_t(u.n);Fixed zz{},xx{};const auto bump=c.suspension.travel*2;
    for(std::size_t i=0;i<c.wheels.size();++i){
        const auto& w=c.wheels[i];u.x[i]=w.offset.x;u.z[i]=w.offset.z;zz+=w.offset.z*w.offset.z;xx+=w.offset.x*w.offset.x;
        u.grounded[i]=k.wheels.empty()?k.grounded:k.wheels[i].grounded;u.road[i]=k.wheels.empty()?Fixed{}:fxClamp(k.wheels[i].height,-bump,bump);
        u.any=u.any||u.grounded[i];u.mate[i]=-1;
        if(w.offset.x!=Fixed{})for(std::size_t j=0;j<c.wheels.size();++j)
            if(j!=i&&c.wheels[j].offset.z==w.offset.z&&c.wheels[j].offset.x==-w.offset.x){u.mate[i]=int8_t(j);break;}
    }
    u.pitchInertia=c.mass*fxMax(zz/int64_t(u.n),Fixed::fromRatio(1,10));u.rollInertia=c.mass*fxMax(xx/int64_t(u.n),Fixed::fromRatio(1,10));
    return u;
}
inline SuspensionPose suspensionPose(const VehicleState& s){
    auto b=vehicleBody(s);return {b.heave,b.heaveRate,b.pitch*kVehicleTwoPi,b.pitchRate*kVehicleTwoPi,b.roll*kVehicleTwoPi,b.rollRate*kVehicleTwoPi};
}
// Spring loads (N) and compressions (m) of every wheel at a body pose. Wheel compression = heave - z * pitch + x * roll
// + road height. Grounded wheels push only (>= 0); fully airborne, the springs pull the body back to full droop.
inline void suspensionLoads(const VehicleSuspensionConfig& sp,const SuspensionSetup& u,const SuspensionPose& b,
    std::array<Fixed,kVehicleMaxWheels>& load,std::array<Fixed,kVehicleMaxWheels>& comp){
    std::array<Fixed,kVehicleMaxWheels> rate{};
    for(int i=0;i<u.n;++i){comp[i]=b.heave-u.z[i]*b.pitch+u.x[i]*b.roll+(u.grounded[i]?u.road[i]:Fixed{});rate[i]=b.heaveRate-u.z[i]*b.pitchRate+u.x[i]*b.rollRate;}
    for(int i=0;i<u.n;++i){
        bool loaded=u.grounded[i]&&comp[i]>Fixed{};
        if(u.any&&!loaded){load[i]={};continue;}
        auto f=sp.stiffness*comp[i]+sp.damping*rate[i];
        if(comp[i]>sp.travel)f+=sp.stiffness*sp.bumpStop*(comp[i]-sp.travel);
        int j=u.mate[i];if(j>=0&&(!u.any||(u.grounded[j]&&comp[j]>Fixed{})))f+=sp.antiRoll*(comp[i]-comp[j]);
        load[i]=u.any?fxMax(f,Fixed{}):f;
    }
}
// Integrates the body over one tick: sub-steps of at most 1/240 s and at least two per period of the stiffest mode
// (bump stop, anti-roll), capped at 64. aLong / aLat: this tick's chassis acceleration (m/s^2, forward / right).
inline void suspensionStep(const VehicleWheeledConfig& c,const SuspensionSetup& u,VehicleState& s,Fixed dt,Fixed aLong,Fixed aLat,Fixed gravity){
    const auto& sp=c.suspension;auto b=suspensionPose(s);
    auto stiff=sp.stiffness*(1_fx+sp.bumpStop)+sp.antiRoll*2;
    auto rate=fxSqrt(stiff/u.wheelMass)+sp.damping/u.wheelMass;
    auto ceilRaw=[](int64_t raw){return (raw+Fixed::kOne-1)/Fixed::kOne;};
    int64_t steps=std::clamp<int64_t>(std::max(ceilRaw(dt.raw*240),ceilRaw((dt*rate*2).raw)),1,64);
    auto h=dt/steps;std::array<Fixed,kVehicleMaxWheels> load{},comp{};
    const Fixed angleLimit=Fixed::fromRatio(1,2),rateLimit=Fixed::fromInt(50);
    for(int64_t k=0;k<steps;++k){
        suspensionLoads(sp,u,b,load,comp);
        Fixed sum{},pitchMoment{},rollMoment{};
        for(int i=0;i<u.n;++i){sum+=load[i];pitchMoment+=load[i]*u.z[i];rollMoment-=load[i]*u.x[i];}
        Fixed hdd,pdd,rdd;
        if(u.any){hdd=gravity-sum/c.mass;pdd=(pitchMoment+c.mass*aLong*c.cgHeight)/u.pitchInertia;rdd=(rollMoment-c.mass*aLat*c.cgHeight)/u.rollInertia;}
        else{hdd=-sum/c.mass;pdd=pitchMoment/u.pitchInertia;rdd=rollMoment/u.rollInertia;}
        b.heaveRate=fxClamp(b.heaveRate+hdd*h,-rateLimit,rateLimit);b.heave=fxClamp(b.heave+b.heaveRate*h,-sp.travel*4,sp.travel*4+1_fx);
        b.pitchRate=fxClamp(b.pitchRate+pdd*h,-rateLimit,rateLimit);b.pitch=fxClamp(b.pitch+b.pitchRate*h,-angleLimit,angleLimit);
        b.rollRate=fxClamp(b.rollRate+rdd*h,-rateLimit,rateLimit);b.roll=fxClamp(b.roll+b.rollRate*h,-angleLimit,angleLimit);
    }
    // Settled: below the resolution of a sub-step the rates are noise; zero them so a parked car can sleep.
    const auto still=Fixed::fromRatio(1,512);
    if(u.any&&fxAbs(b.heaveRate)<still&&fxAbs(b.pitchRate)<still&&fxAbs(b.rollRate)<still)b.heaveRate=b.pitchRate=b.rollRate={};
    setVehicleBody(s,{b.heave,b.heaveRate,b.pitch/kVehicleTwoPi,b.pitchRate/kVehicleTwoPi,b.roll/kVehicleTwoPi,b.rollRate/kVehicleTwoPi});
}
inline void wheeled(const VehicleWheeledConfig& c,VehicleState& s,uint32_t tick,Fixed dt,const VehicleInput& in,const VehicleContacts& k,const VehiclePerformance& p,VehicleStepResult& out){
    auto fwd=forward(s.yaw);auto right=rightOf(fwd);Vec2 v{s.velocity.x,s.velocity.z};
    auto vLong=v.dot(fwd);auto speedAbs=fxAbs(vLong);
    auto steerLimit=c.maxSteer*p.steering;if(c.steerFalloffSpeed>Fixed{})steerLimit=steerLimit*c.steerFalloffSpeed/(c.steerFalloffSpeed+speedAbs);
    s.steer=toward(s.steer,in.steer*steerLimit,c.steerRate*dt);
    // Gearbox: automatic engages reverse from a standstill with the brake; manual shifts on edges.
    const int32_t top=int32_t(c.gears.size());const auto stop=Fixed::fromRatio(1,2);
    auto shiftTo=[&](int32_t g){if(g==s.gear)return;s.gear=g;s.shiftUntil=tick+c.shiftTicks;out.events.push_back({VehicleEventKind::GearChanged,0,0,g});};
    if(c.automatic){
        if(s.gear>=1&&in.brake>Fixed{}&&in.throttle==Fixed{}&&vLong<stop)shiftTo(-1);
        else if(s.gear<=0&&in.throttle>Fixed{}&&vLong> -stop)shiftTo(1);
        else if(s.gear==0&&in.brake>Fixed{}&&vLong<stop)shiftTo(-1);
    }else if(in.shiftUp&&s.gear<top)shiftTo(s.gear+1);
    else if(in.shiftDown&&s.gear> -1)shiftTo(s.gear-1);
    bool reverseSwap=c.automatic&&s.gear==-1;
    auto drive=reverseSwap?in.brake:in.throttle,brake=reverseSwap?in.throttle:in.brake;
    bool shifting=tick<s.shiftUntil;
    auto ratio=s.gear>0?c.gears[std::size_t(s.gear-1)]:s.gear<0? -c.reverseGear:Fixed{};
    // Engine speed follows the driven wheels; neutral/clutch revs freely with the throttle.
    Fixed drivenSpeed{},radius{};int drivenCount=0;
    for(const auto& w:c.wheels)if(w.driven){radius+=w.radius;++drivenCount;}
    radius=radius/int64_t(drivenCount);drivenSpeed=vLong;
    auto coupled=fxAbs(drivenSpeed)/radius*kVehicleRpmPerRadS*fxAbs(ratio)*c.finalDrive;
    s.rpm=(s.gear==0||shifting)?c.idleRpm+(c.redlineRpm-c.idleRpm)*drive/2:fxClamp(fxMax(c.idleRpm,coupled),c.idleRpm,c.redlineRpm);
    auto torque=coupled>=c.redlineRpm?Fixed{}:curve(c.torque,s.rpm)*drive*p.engine;
    auto driveForce=(shifting||s.gear==0)?Fixed{}:torque*ratio*c.finalDrive/radius*c.efficiency;
    if(c.automatic&&s.gear>=1&&!shifting){if(coupled>=c.shiftUpRpm&&s.gear<top)shiftTo(s.gear+1);else if(coupled<=c.shiftDownRpm&&s.gear>1)shiftTo(s.gear-1);}
    // Tyres: static load + longitudinal weight transfer, demand vs. friction limit, lateral slip curve, friction circle.
    const int64_t n=int64_t(c.wheels.size());auto wheelMass=c.mass/n;Fixed wheelbase{};Fixed inertiaSum{};
    int braked=0,hand=0,drivenGrounded=0;Fixed front{},rear{};
    for(std::size_t i=0;i<c.wheels.size();++i){
        const auto& w=c.wheels[i];inertiaSum+=w.offset.x*w.offset.x+w.offset.z*w.offset.z;front=fxMax(front,w.offset.z);rear=fxMin(rear,w.offset.z);
        bool g=k.wheels.empty()?k.grounded:k.wheels[i].grounded;if(!g)continue;braked+=w.braked;hand+=w.handbrake;drivenGrounded+=w.driven;
    }
    wheelbase=front-rear;
    auto transfer=wheelbase>Fixed{}?c.mass*s.longAccel*c.cgHeight/wheelbase/fxMax(1_fx,Fixed::fromInt(n)/2):Fixed{};
    // Suspension: the spring loads of the body pose at the start of the tick are the tyre normal forces.
    const bool suspended=c.suspension.enabled();SuspensionSetup setup;std::array<Fixed,kVehicleMaxWheels> springLoad{},springComp{};
    if(suspended){setup=suspensionSetup(c,k);suspensionLoads(c.suspension,setup,suspensionPose(s),springLoad,springComp);}
    auto& tel=out.telemetry;tel.wheelCount=uint32_t(c.wheels.size());tel.suspended=suspended;
    Vec2 force{};Fixed torqueYaw{},rearSlip{},rollingSum{};uint32_t slip=0;int grounded=0;
    auto omega=s.yawRate*kVehicleTwoPi;
    for(std::size_t i=0;i<c.wheels.size();++i){
        const auto& w=c.wheels[i];bool g=k.wheels.empty()?k.grounded:k.wheels[i].grounded;
        auto& wt_=tel.wheels[i];wt_.surface=k.wheels.empty()?k.surface:k.wheels[i].surface;wt_.compression=suspended?fxMax(springComp[i],Fixed{}):Fixed{};
        if(!g)continue;++grounded;wt_.grounded=true;rollingSum+=k.wheels.empty()?1_fx:k.wheels[i].rolling;
        auto grip=k.grip*(k.wheels.empty()?1_fx:k.wheels[i].grip)*p.grip;
        auto wf=w.steered?rotate(fwd,s.steer):fwd;auto wr=rightOf(wf);
        auto vp=v+right*(omega*w.offset.z)-fwd*(omega*w.offset.x);
        auto wl=vp.dot(wf),wt=vp.dot(wr);
        auto load=suspended?springLoad[i]:fxMax(Fixed{},c.mass*c.gravity/n+(w.offset.z>Fixed{}? -transfer:w.offset.z<Fixed{}?transfer:Fixed{}));
        auto limit=c.friction*load*grip;
        Fixed fl=w.driven&&drivenGrounded?driveForce/int64_t(drivenGrounded):Fixed{},latScale=1_fx;
        auto stopCap=wheelMass*fxAbs(wl)/dt;bool braking=false;
        if(w.braked&&braked&&brake>Fixed{}){auto b=fxMin(c.brakeForce*brake*p.brakes/int64_t(braked),stopCap);fl-=sign(wl)*b;tel.brakeForce+=b;braking=true;}
        if(w.handbrake&&hand&&in.handbrake){fl=-sign(wl)*fxMin(c.handbrakeForce/int64_t(hand),stopCap);latScale=c.handbrakeGrip;braking=true;}
        bool slipping=false;
        if(limit>Fixed{}&&fxAbs(fl)>limit){fl=sign(fl)*limit*curve(c.longitudinalGrip,fxAbs(fl)/limit);slipping=true;wt_.locked=braking;}
        if(limit==Fixed{})fl={};
        auto alpha=fxAtan2Turns(fxAbs(wt),fxMax(fxAbs(wl),Fixed::fromRatio(1,2)));
        auto ft=capped(-sign(wt)*limit*curve(c.lateralGrip,alpha)*latScale,wheelMass*fxAbs(wt)/dt/2);
        auto mag=Vec2{fl,ft}.length();
        if(mag>limit&&mag>Fixed{}){auto scale=limit/mag;fl=fl*scale;ft=ft*scale;slipping=true;}
        if(!w.steered)rearSlip=fxMax(rearSlip,alpha);
        if(slipping)slip|=1u<<i;
        wt_.load=load;wt_.longForce=fl;wt_.latForce=ft;wt_.slip=alpha;wt_.braking=braking;wt_.slipping=slipping;
        auto f=wf*fl+wr*ft;force+=f;
        torqueYaw+=w.offset.z*f.dot(right)-w.offset.x*f.dot(fwd);
    }
    auto speed=v.length();
    // Surface rolling resistance: the contacts' multiplier times the mean of the grounded wheels (1 = the config value).
    auto rollingScale=k.wheels.empty()?k.rolling:k.rolling*(grounded?rollingSum/int64_t(grounded):1_fx);
    force=force-v*(speed*c.drag)-(grounded?v*(c.rolling*rollingScale):Vec2{});
    if(grounded)force+=Vec2{k.groundNormal.x,k.groundNormal.z}*(c.mass*c.gravity*k.groundNormal.y);
    // finite coast-down on grounded wheels, without selecting reverse.
    // Mass-scaled 0.8 m/s^2 engine/rolling resistance; preserve airborne motion.
    if(grounded && drive==Fixed{} && speed>Fixed{})
        force=force-v/speed*fxMin(c.mass*Fixed::fromRatio(4,5),c.mass*speed/dt);
    auto accel=force/c.mass;v+=accel*dt;s.longAccel=accel.dot(fwd);
    tel.longAccel=s.longAccel;tel.latAccel=accel.dot(right);tel.braking=tel.brakeForce>Fixed{};
    if(grounded && drive==Fixed{} && k.groundNormal.x==Fixed{} && k.groundNormal.z==Fixed{} && v.dot(Vec2{s.velocity.x,s.velocity.z})<=Fixed{})v={};
    auto inertia=c.mass*fxMax(inertiaSum/n,Fixed::fromRatio(1,10));
    s.yawRate+=torqueYaw/inertia/kVehicleTwoPi*dt;
    // Parked: no creep or spin from rounding.
    if(grounded&&drive==Fixed{}&&v.length()<Fixed::fromRatio(5,100)&&accel.length()<Fixed::fromRatio(5,10)&&fxAbs(s.yawRate)<Fixed::fromRatio(1,100)){v={};s.yawRate={};}
    s.yaw=wrap(s.yaw+s.yawRate*dt);
    s.velocity.x=v.x;s.velocity.z=v.y;s.position.x+=v.x*dt;s.position.z+=v.y*dt;
    if(slip&~s.slipMask)out.events.push_back({VehicleEventKind::WheelSpin,0,0,int64_t(slip)});
    s.slipMask=slip;out.slipMask=slip;out.slipAngle=rearSlip;
    auto now=v.length();
    if(!s.drifting&&grounded&&now>=c.driftMinSpeed&&rearSlip>=c.driftEnter){s.drifting=true;out.events.push_back({VehicleEventKind::DriftStarted,0,0,(rearSlip*Fixed::fromInt(1000)).toInt()});}
    else if(s.drifting&&(rearSlip<c.driftExit||now<c.driftMinSpeed/2||!grounded)){s.drifting=false;out.events.push_back({VehicleEventKind::DriftEnded,0,0,0});}
    if(suspended)suspensionStep(c,setup,s,dt,tel.longAccel,tel.latAccel,c.gravity*(grounded?k.groundNormal.y:1_fx));
    tel.drifting=s.drifting;tel.skidding=s.drifting;for(uint32_t i=0;i<tel.wheelCount;++i)tel.skidding=tel.skidding||tel.wheels[i].locked;
    tel.body=vehicleBody(s);
}
inline void tracked(const VehicleTrackedConfig& c,VehicleState& s,Fixed dt,const VehicleInput& in,const VehicleContacts& k,const VehiclePerformance& p){
    auto fwd=forward(s.yaw);auto right=rightOf(fwd);Vec2 v{s.velocity.x,s.velocity.z};
    auto throttle=in.throttle-in.brake;auto steer=in.steer*p.steering*c.pivotSpeed;
    auto base=throttle>=Fixed{}?throttle*c.maxSpeed*p.engine:throttle*c.reverseSpeed*p.engine;
    auto limit=[&](Fixed v){return fxClamp(v,-c.reverseSpeed*p.engine,c.maxSpeed*p.engine);};
    auto left=limit(base+steer),rightTrack=limit(base-steer);
    auto grip=k.grounded?k.grip*p.grip:Fixed{};
    auto stepTrack=[&](Fixed& track,Fixed target){
        bool braking=(target==Fixed{})||(sign(target)!=sign(track)&&track!=Fixed{});
        track=toward(track,target,(braking?c.braking*p.brakes:c.acceleration)*grip*dt);
    };
    stepTrack(s.trackLeft,left);stepTrack(s.trackRight,rightTrack);
    auto vLong=(s.trackLeft+s.trackRight)/2;
    auto lat=v.dot(right);lat=lat*fxMax(Fixed{},1_fx-c.lateralGrip*grip*dt);
    s.yawRate=k.grounded?(s.trackLeft-s.trackRight)/c.trackWidth/kVehicleTwoPi:s.yawRate;
    vLong=vLong-vLong*fxMin(1_fx,c.drag*dt);
    if(k.grounded)v=fwd*vLong+right*lat+Vec2{k.groundNormal.x,k.groundNormal.z}*(c.gravity*k.groundNormal.y*dt);
    s.yaw=wrap(s.yaw+s.yawRate*dt);s.velocity.x=v.x;s.velocity.z=v.y;s.position.x+=v.x*dt;s.position.z+=v.y*dt;
}
inline void hover(const VehicleHoverConfig& c,VehicleState& s,Fixed dt,const VehicleInput& in,const VehicleContacts& k,const VehiclePerformance& p,VehicleStepResult& out){
    auto fwd=forward(s.yaw);auto right=rightOf(fwd);Vec2 v{s.velocity.x,s.velocity.z};
    s.yawRate=toward(s.yawRate,in.steer*c.turnRate*p.steering,c.yawResponse*dt);
    auto thrust=(in.throttle*c.thrust-in.brake*c.reverseThrust)*p.engine;
    auto longV=v.dot(fwd),lat=v.dot(right);
    longV+=(thrust-longV*fxAbs(longV)*c.drag)/c.mass*dt;
    lat=lat*fxMax(Fixed{},1_fx-c.lateralDamping*dt);
    v=fwd*longV+right*lat;
    bool support=k.grounded;
    Fixed ay=support?(k.groundHeight+c.height-s.position.y)*c.stiffness*p.lift-s.velocity.y*c.damping:-c.gravity;
    s.velocity.y+=ay*dt;s.position.y+=s.velocity.y*dt;
    if(support&&s.position.y<k.groundHeight){if(s.velocity.y<Fixed{})out.events.push_back({VehicleEventKind::Landed,0,0,(fxAbs(s.velocity.y)*Fixed::fromInt(1000)).toInt()});s.position.y=k.groundHeight;s.velocity.y=fxMax(s.velocity.y,Fixed{});}
    if(support!=s.grounded)out.events.push_back({support?VehicleEventKind::Landed:VehicleEventKind::Airborne,0,0,0});
    s.grounded=support;
    s.yaw=wrap(s.yaw+s.yawRate*dt);s.velocity.x=v.x;s.velocity.z=v.y;s.position.x+=v.x*dt;s.position.z+=v.y*dt;
}
inline void flight(const VehicleFlightConfig& c,VehicleState& s,Fixed dt,const VehicleInput& in,const VehicleContacts& k,const VehiclePerformance& p,VehicleStepResult& out){
    s.airspeed=fxMax(s.airspeed,Fixed{});   // the slot is signed for the wheeled heave rate (vehicleBody)
    auto authority=s.stalled?c.stallAuthority:1_fx;
    s.pitch=fxClamp(s.pitch+(in.pitch*c.pitchRate*authority-(s.stalled?c.stallPitchDrop:Fixed{}))*dt,-c.maxPitch,c.maxPitch);
    if(in.roll!=Fixed{})s.roll=fxClamp(s.roll+in.roll*c.rollRate*authority*dt,-c.maxRoll,c.maxRoll);else s.roll=toward(s.roll,Fixed{},c.levelRate*dt);
    auto lift=c.stallSpeed>Fixed{}?fxMin(1_fx,s.airspeed*s.airspeed/(c.stallSpeed*c.stallSpeed))*p.lift:Fixed{};
    s.yawRate=(in.yaw*c.yawRate+s.roll/c.maxRoll*c.bankTurnRate*lift)*p.steering;
    auto accel=(in.throttle*c.thrust*p.engine-s.airspeed*s.airspeed*c.drag)/c.mass-c.gravity*fxSinTurns(s.pitch);
    if(s.grounded)accel-=c.groundFriction*in.brake;
    s.airspeed=fxClamp(s.airspeed+accel*dt,Fixed{},kVehicleMaxSpeed);
    if(lift<1_fx&&!s.grounded)s.sink+=c.gravity*(1_fx-lift)*dt;else s.sink=fxMax(Fixed{},s.sink-c.sinkRecovery*dt);
    s.sink=fxMin(s.sink,kVehicleMaxSpeed/2);
    if(!s.grounded&&!s.stalled&&s.airspeed<c.stallSpeed){s.stalled=true;out.events.push_back({VehicleEventKind::Stalled,0,0,(s.airspeed*Fixed::fromInt(1000)).toInt()});}
    else if(s.stalled&&(s.airspeed>=c.recoverSpeed||s.grounded)){s.stalled=false;out.events.push_back({VehicleEventKind::StallRecovered,0,0,0});}
    s.yaw=wrap(s.yaw+s.yawRate*dt);
    auto cp=fxCosTurns(s.pitch);auto f=forward(s.yaw);
    s.velocity={f.x*cp*s.airspeed,fxSinTurns(s.pitch)*s.airspeed-s.sink,f.y*cp*s.airspeed};
    auto next=s.position+s.velocity*dt;
    if(k.grounded&&next.y<=k.groundHeight){
        if(!s.grounded)out.events.push_back({VehicleEventKind::Landed,0,0,(fxAbs(s.velocity.y)*Fixed::fromInt(1000)).toInt()});
        next.y=k.groundHeight;s.velocity.y={};s.sink={};s.pitch=fxMax(s.pitch,Fixed{});s.roll={};s.grounded=true;
    }else if(s.grounded&&next.y>k.groundHeight){s.grounded=false;out.events.push_back({VehicleEventKind::Airborne,0,0,0});}
    else if(!k.grounded&&s.grounded){s.grounded=false;out.events.push_back({VehicleEventKind::Airborne,0,0,0});}
    s.position=next;
}
}

// One authoritative step per vehicle per strictly increasing tick. Invalid def/state/input/contacts, dt outside
// (0,1] or a repeated/backwards tick return nullopt and leave the state untouched.
inline std::optional<VehicleStepResult> stepVehicle(const VehicleControllerDef& d,VehicleState& s,uint32_t tick,Fixed dt,const VehicleInput& in,
    const VehicleContacts& k,const VehiclePerformance& p={}){
    if(!valid(d)||!valid(s)||!valid(in)||!valid(k)||!valid(p)||dt<=Fixed{}||dt>1_fx||!vehicleDetail::tickOk(s.initialized,s.lastTick,tick))return {};
    if(d.kind==VehicleKind::Wheeled&&!k.wheels.empty()&&k.wheels.size()!=d.wheeled.wheels.size())return {};
    if(d.kind==VehicleKind::Wheeled&&s.gear>int32_t(d.wheeled.gears.size()))return {};
    auto next=s;VehicleStepResult out;out.from=s.position;
    switch(d.kind){
    case VehicleKind::Wheeled:{
        const auto fall=next.velocity.y;const bool wasGrounded=next.grounded;
        vehicleDetail::vertical(next,k,d.wheeled.gravity,dt,out);
        // Landing with suspension: the fall speed goes into the springs (heave rate) instead of vanishing.
        if(d.wheeled.suspension.enabled()&&!wasGrounded&&next.grounded&&fall<Fixed{}){auto b=vehicleBody(next);b.heaveRate=fxMin(b.heaveRate-fall,Fixed::fromInt(50));setVehicleBody(next,b);}
        vehicleDetail::wheeled(d.wheeled,next,tick,dt,in,k,p,out);break;}
    case VehicleKind::Tracked:vehicleDetail::vertical(next,k,d.tracked.gravity,dt,out);vehicleDetail::tracked(d.tracked,next,dt,in,k,p);break;
    case VehicleKind::Hover:vehicleDetail::hover(d.hover,next,dt,in,k,p,out);break;
    case VehicleKind::Flight:vehicleDetail::flight(d.flight,next,dt,in,k,p,out);break;
    }
    next.position={fxClamp(next.position.x,-kVehicleCoordLimit,kVehicleCoordLimit),fxClamp(next.position.y,-kVehicleCoordLimit,kVehicleCoordLimit),fxClamp(next.position.z,-kVehicleCoordLimit,kVehicleCoordLimit)};
    next.velocity={fxClamp(next.velocity.x,-kVehicleMaxSpeed,kVehicleMaxSpeed),fxClamp(next.velocity.y,-kVehicleMaxSpeed,kVehicleMaxSpeed),fxClamp(next.velocity.z,-kVehicleMaxSpeed,kVehicleMaxSpeed)};
    next.yawRate=fxClamp(next.yawRate,-Fixed::fromInt(100),Fixed::fromInt(100));next.longAccel=fxClamp(next.longAccel,-Fixed::fromInt(100000),Fixed::fromInt(100000));
    next.lastTick=tick;next.initialized=true;
    if(next.shiftUntil>tick+601)next.shiftUntil=tick+601;
    s=next;out.to=s.position;out.forwardSpeed=vehicleForwardSpeed(s);out.telemetry.speed=out.forwardSpeed;
    if(d.kind!=VehicleKind::Wheeled)out.telemetry.longAccel=s.longAccel;
    return out;
}
}
