// First-person walking for renderbench scenes (--walk): presentation-only, no simulation state.
// Reuses the engine's kinematic capsule (physics::stepCharacter on a static Box3D mesh built from
// the scene's opaque triangles) and the first-person look (render::CameraLook).
// Controls: click captures the mouse; WASD move, Shift run, Space jump, F toggles flying
// (no collision; E/Q up/down), Esc releases the mouse, Esc again quits. The bottom bar (WalkBar.h,
// owned by Bench) adds time-of-day keys 1-4 and clickable buttons while the mouse is released.
#pragma once
#include "engine/render/CameraBehavior.h"
#include "engine/render/GiModelGeometry.h"
#include "engine/platform/Platform.h"
#include "engine/data/Json.h"
#include "WalkTree.h"
#include "WalkBodyCam.h"
#ifdef AIVERSE_BENCH_WALK
#include "engine/physics/Character.h"
#include "engine/physics/Scene.h"
#endif
#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef AIVERSE_MUSEUM_IOS
#include "engine/view/game/DirectControls.h"
#endif
namespace aiverse::bench {
struct WalkHost {
    bool enabled=false, flying=false;
#ifdef AIVERSE_MUSEUM_IOS
    game::VirtualStick movementStick;
    int64_t lookFinger=-1;
    float lookX=0, lookY=0;
    void touchEvent(const platform::Event& e) {
        using platform::EventType;
        if(e.type==EventType::FocusLost) {
            movementStick.cancel(); lookFinger=-1;
        } else if(e.type==EventType::TouchBegin) {
            if(movementStick.begin(e.touchId,e.x,e.y,platform::windowWidth(),platform::windowHeight()))return;
            if(lookFinger==-1&&e.x>=platform::windowWidth()*0.5f) {
                lookFinger=e.touchId; lookX=e.x; lookY=e.y;
            }
        } else if(e.type==EventType::TouchMove) {
            movementStick.move(e.touchId,e.x,e.y);
            if(e.touchId==lookFinger) {
                look.motion(e.x-lookX,e.y-lookY);
                lookX=e.x; lookY=e.y;
            }
        } else if(e.type==EventType::TouchEnd||e.type==EventType::TouchCancel) {
            movementStick.end(e.touchId);
            if(e.touchId==lookFinger)lookFinger=-1;
        }
    }
#endif
    float eyeHeight=1.65f;
    render::CameraLook look;
    render::float3 flyEye{0,1.65f,0};
    render::float3 previousEye{0,1.65f,0};   // eye before the last fixed step: rendering interpolates
                                             // between steps (60 Hz physics on 120 Hz displays judders)
    bool keys[size_t(platform::Key::Count)]{};
    double accumulator=0;
    size_t collisionTriangles=0;
    // Optional autopilot (verification): walk through xz waypoints, then report. Enabled by the host.
    std::vector<render::float3> waypoints; size_t waypoint=0; bool autopilot=false, autopilotDone=false;
    double sweepLeft=0,sweepTotal=1;float sweepYaw0=0;uint64_t sweepFrames=0;   // AIVERSE_WALK_AUTOPILOT_SWEEP
    float maxHeight=0; int stuckSteps=0; size_t lastWaypoint=0;
    WalkBodyCam body;   // walk.bodyCam: worn-camera motion (WalkBodyCam.h); presentation only
    float lastMoveX=0;
    bool stillCamera=false;   // host: --capture / --still keep the plain eye (pixel-identical stills)
    WalkTree tree; // growing/dying tree (WalkTree.h); its controls go into the shared bar (WalkBar.h)
    std::function<void(platform::Key)> onKeyDown;   // host hook: extra keys (e.g. L = LOD levels view)
#ifdef AIVERSE_BENCH_WALK
    std::unique_ptr<physics::Scene> world;
    physics::CharacterParams params;
    physics::CharacterState state;
    physics::BodyHandle self=physics::kNoBody;
#endif
    static constexpr float kTau=6.28318530718f;

    // `geometry`: world-space opaque triangles of every collidable model.
    void initialize(const Json& settings,const render::StaticShadowGeometry& geometry,float fovYRadians) {
#ifndef AIVERSE_BENCH_WALK
        (void)settings;(void)geometry;(void)fovYRadians;
        throw std::runtime_error("--walk needs renderbench built with the physics library (AIVERSE::physics)");
#else
        auto v3=[](const Json& j,render::float3 f){return j.isArray()&&j.size()==3?render::float3{float(j[0].toDouble()),float(j[1].toDouble()),float(j[2].toDouble())}:f;};
        const auto start=v3(settings["start"],{0,0,0});
        eyeHeight=float(settings["eyeHeight"].toDouble(1.65));
        params.walkSpeed=float(settings["walkSpeed"].toDouble(3.2));
        params.runSpeed=float(settings["runSpeed"].toDouble(6.5));
        params.radius=float(settings["radius"].toDouble(0.3));
        params.height=float(settings["height"].toDouble(1.8));
        params.stepHeight=float(settings["stepHeight"].toDouble(0.35));
        if(!physics::validParams(params))throw std::runtime_error("walk: invalid character parameters");
        look.settings.fovY=fovYRadians;look.settings.zNear=0.05f;look.settings.zFar=400;
        look.settings.sensitivity=float(settings["sensitivity"].toDouble(0.00035));
        look.yaw=float(settings["yawDegrees"].toDouble(0))/360.0f;
        look.pitch=float(settings["pitchDegrees"].toDouble(0))/360.0f;
        physics::SceneConfig config;config.gravity={0,-9.81f,0};
        world=std::make_unique<physics::Scene>(config);
        // The physics scene caps one static mesh at 65536 vertices / 131072 triangles, so the collision
        // geometry is welded (shared corners) and split into as many static mesh bodies as needed.
        constexpr size_t kChunkVertices=60000,kChunkTriangles=120000;
        physics::BodyDesc mesh;
        std::unordered_map<uint64_t,int32_t> weld;
        size_t bodies=0;collisionTriangles=0;
        const auto reset=[&]{mesh=physics::BodyDesc{};mesh.motion=physics::Motion::Static;mesh.shape=physics::ShapeKind::Mesh;weld.clear();};
        const auto flush=[&]{
            if(mesh.indices.empty())return;
            if(world->create(mesh)==physics::kNoBody)
                throw std::runtime_error("walk: collision mesh rejected ("+std::to_string(mesh.vertices.size())+" vertices, "+
                                         std::to_string(mesh.indices.size()/3)+" triangles)");
            ++bodies;reset();
        };
        const auto key=[](const render::float3& p){   // 1 mm grid: identical corners from adjacent triangles weld
            const auto q=[](float v){return uint64_t(int64_t(std::llround(double(v)*1000.0))&0x1FFFFF);};
            return q(p.x)|(q(p.y)<<21)|(q(p.z)<<42);
        };
        reset();
        for(const auto& t:geometry.triangles) {
            const render::float3 e1=t.b-t.a,e2=t.c-t.a,n=render::cross(e1,e2);
            if(render::dot(n,n)<1e-12f)continue;               // degenerate: Box3D rejects it
            if(mesh.vertices.size()+3>kChunkVertices||mesh.indices.size()/3+1>kChunkTriangles)flush();
            for(const auto& p:{t.a,t.b,t.c}) {
                const auto [it,added]=weld.try_emplace(key(p),int32_t(mesh.vertices.size()));
                if(added)mesh.vertices.push_back({p.x,p.y,p.z});
                mesh.indices.push_back(it->second);
            }
            ++collisionTriangles;
        }
        flush();
        if(collisionTriangles==0)throw std::runtime_error("walk: no collision geometry");
        std::fprintf(stderr,"walk: collision %zu triangles in %zu static mesh bodies\n",collisionTriangles,bodies);
        state.position={start.x,start.y,start.z};
        self=world->createCharacter(params,state.position);
        flyEye={start.x,start.y+eyeHeight,start.z};previousEye=flyEye;
        body.configure(settings.has("bodyCam")?settings["bodyCam"]:settings["bodycam"],params.walkSpeed);
        for(const auto& w:settings["autopilot"]["waypoints"].items())waypoints.push_back(v3(w,{0,0,0}));
        enabled=true;
#endif
    }
    // Tree life cycle and the bottom bar; walk.tree in the recipe (WalkTree.h).
    void attach(gfx::Device& d,const Json& settings,SceneAssets& assets) {
        if(!enabled)return;
#ifdef AIVERSE_BENCH_WALK
        if(settings.has("tree"))tree.initialize(d,settings["tree"],assets,world.get());
#else
        if(settings.has("tree"))tree.initialize(d,settings["tree"],assets,nullptr);
#endif
    }
    void release(gfx::Device& d){tree.release(d);}
    void event(const platform::Event& e) {
        if(!enabled)return;
#ifdef AIVERSE_MUSEUM_IOS
        touchEvent(e);
#endif
        if(tree.event(e))return;
        using platform::EventType;
        if(e.type==EventType::MouseDown&&!platform::pointerLocked()){platform::setPointerLock(true);return;}
        if(e.type==EventType::MouseMove&&platform::pointerLocked()){look.motion(e.deltaX,e.deltaY);return;}
        if(e.type==EventType::FocusLost){for(auto& k:keys)k=false;platform::setPointerLock(false);return;}
        if(e.type!=EventType::KeyDown&&e.type!=EventType::KeyUp)return;
        const auto k=size_t(e.key);if(k>=size_t(platform::Key::Count))return;
        const bool down=e.type==EventType::KeyDown;
        if(down&&!e.repeat&&e.key==platform::Key::Escape){
            if(platform::pointerLocked())platform::setPointerLock(false);else platform::requestQuit();
        }
        if(down&&!e.repeat&&e.key==platform::Key::F)toggleFly();
        if(down&&!e.repeat&&onKeyDown)onKeyDown(e.key);
        keys[k]=down;
    }
    bool key(platform::Key k)const{return keys[size_t(k)];}
    void toggleFly() {
#ifdef AIVERSE_BENCH_WALK
        if(!flying){flyEye={state.position.x,state.position.y+eyeHeight,state.position.z};previousEye=flyEye;flying=true;return;}
        // Landing: put the capsule where the flying eye is; the next steps let it fall.
        state.position={flyEye.x,flyEye.y-eyeHeight,flyEye.z};state.velocity={0,0,0};previousEye=flyEye;
        world->moveCharacter(self,state,true);flying=false;
#endif
    }
    // Advances in fixed 1/60 s steps and returns the eye camera.
    render::Camera update(double dt) {
        render::float3 eye=flyEye;
        tree.update(dt);
#ifdef AIVERSE_BENCH_WALK
        using platform::Key;
        float mx=float(key(Key::D)||key(Key::Right))-float(key(Key::A)||key(Key::Left));
        float mz=float(key(Key::W)||key(Key::Up))-float(key(Key::S)||key(Key::Down));
#ifdef AIVERSE_MUSEUM_IOS
        if(movementStick.active()) { movementStick.value(mx,mz); mz=-mz; }
#endif
        if(autopilot&&!flying) {
            while(waypoint<waypoints.size()&&std::hypot(waypoints[waypoint].x-state.position.x,waypoints[waypoint].z-state.position.z)<0.5f)++waypoint;
            if(waypoint!=lastWaypoint){
                lastWaypoint=waypoint;stuckSteps=0;
                // AIVERSE_WALK_AUTOPILOT_SWEEP=<seconds>: at every waypoint stand and turn a full circle
                // (stall check: camera turns must not publish / release or compile anything).
                static const double sweep=[]{const char* e=std::getenv("AIVERSE_WALK_AUTOPILOT_SWEEP");return e?std::atof(e):0.0;}();
                if(sweep>0){sweepLeft=sweep;sweepTotal=sweep;sweepYaw0=look.yaw;}
            }
            if(sweepLeft>0&&!autopilotDone) {                // fixed 1/60 s per update in autopilot
                sweepLeft-=1.0/60.0;++sweepFrames;
                look.yaw=float(sweepYaw0+(1.0-std::max(0.0,sweepLeft)/sweepTotal));look.pitch=0;mx=0;mz=0;
            } else if(++stuckSteps>900)autopilotDone=true;  // no progress for 15 s: stop and report
            if(sweepLeft>0&&!autopilotDone) {}
            else if(waypoint<waypoints.size()&&!autopilotDone) {
                const auto& w=waypoints[waypoint];
                look.yaw=std::atan2(w.x-state.position.x,w.z-state.position.z)/kTau;look.pitch=0;mx=0;mz=1;
            } else {mz=0;autopilotDone=true;}
        }
        lastMoveX=mx;
        const bool run=key(Key::LeftShift)||key(Key::RightShift);
        accumulator=std::min(accumulator+std::max(0.0,dt),0.25);
        const float step=1.0f/60.0f;
        auto stepEye=[&]{return flying?flyEye:render::float3{state.position.x,state.position.y+eyeHeight,state.position.z};};
        while(accumulator>=step) {
            accumulator-=step;previousEye=stepEye();
            if(flying) {
                const float yaw=look.yaw*kTau,pitch=look.pitch*kTau;
                const render::float3 fwd{std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
                const render::float3 right{-std::cos(yaw),0,std::sin(yaw)};
                const float up=float(key(Key::E)||key(Key::Space))-float(key(Key::Q)||key(Key::LeftCtrl));
                const float speed=(run?12.0f:5.0f)*step;
                flyEye=flyEye+fwd*(mz*speed)+right*(mx*speed)+render::float3{0,up*speed,0};
                continue;
            }
            physics::CharacterInput input;input.moveX=mx;input.moveZ=mz;input.run=run;input.jump=key(Key::Space);
            input.yaw=look.yaw*kTau+kTau*0.5f;                   // character yaw 0 looks along -Z
            physics::stepCharacter(world->world(),params,state,input,step,nullptr,self);
            world->moveCharacter(self,state);
            if(state.position.y<-50){state.position={0,1,0};state.velocity={0,0,0};world->moveCharacter(self,state,true);previousEye=stepEye();} // fell out
        }
        // Interpolate between the last two fixed steps (one step of latency, no judder).
        const render::float3 current=stepEye();
        eye=autopilot?current:previousEye+(current-previousEye)*float(std::clamp(accumulator/step,0.0,1.0));
        maxHeight=std::max(maxHeight,state.position.y);
        if(body.enabled&&!stillCamera&&!autopilot)
            return body.apply(look,eye,dt,{state.velocity.x,state.velocity.y,state.velocity.z},lastMoveX,state.grounded,flying);
#else
        (void)dt;
#endif
        return look.camera(eye);
    }
};
}
