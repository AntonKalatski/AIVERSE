// AIVERSE LENS: authoring components for cinematic and procedural cameras.
// Fixed-point ECS data; no graphics handles or presentation clocks stored here.
#pragma once
#include "CommonComponents.h"
#include <array>
#include <cstdint>

namespace aiverse {
// Chase / FirstPerson (appended) run the same math as the view cameras (render/CameraBehavior.h):
//   Chase       - behind the target's heading: distance, pitch, offset.y = height, offset.z = lead ahead,
//                 yaw = turn around the heading (radians);
//   FirstPerson - eyes at target + offset (offset turns with the target), looking along the target's +Z,
//                 yaw / pitch added on top.
enum class CameraRigMode : uint8_t { Static, LookAt, Follow, Orbit, Rail, Chase, FirstPerson, Shoulder };
struct CameraRigComponent {
    CameraRigMode mode=CameraRigMode::Static;
    Entity target=kNullEntity;                // stable generation checked target
    Vec3 offset{0_fx,2_fx,-5_fx};            // world-space follow offset
    Real distance=5_fx, yaw=0_fx, pitch=0_fx; // angles in radians
    Real smoothing=8_fx;                    // presentation damping, 0 = instant
    bool trackTarget=true;
    bool enabled=true;
    constexpr bool operator==(const CameraRigComponent&) const = default;
};
// Optional modifiers of the Follow rig mode (the shared follow body, render/CameraBehavior.h): when present, a
// Follow rig frames its target like the game follow camera (angle, distance, smoothing, velocity lead, speed zoom,
// bounds) instead of a fixed offset. Angles in degrees; distances in world units. Scene JSON: "follow": {"preset"...}.
struct CameraFollowComponent {
    Real pitch=58_fx, yaw=0_fx;
    Real distance=20_fx, minDistance=10_fx, maxDistance=40_fx;
    Real smoothing=6_fx, lookAheadSmoothing=3_fx;
    Real velocityLookAhead=0_fx, maxLookAhead=0_fx;          // seconds of velocity ahead; cap (0: none)
    Real speedFrom=0_fx, speedTo=0_fx, speedDistance=0_fx, speedSmoothing=Real::fromRatio(3,2);
    Real fov=0_fx;                                           // degrees, 0 = keep the camera's
    bool bounds=false;                                        // keep the focus inside [minX..maxX] x [minZ..maxZ]
    Real minX=0_fx, minZ=0_fx, maxX=0_fx, maxZ=0_fx, margin=0_fx;
    constexpr bool operator==(const CameraFollowComponent&) const = default;
};
// Optional modifiers of the Shoulder rig mode (third-person view, the shared boom of
// engine/gameplay/ThirdPersonCamera.h): when present, the boom uses these instead of the rig's defaults. The rig keeps
// offset.x = shoulder (sign = side), offset.y = pivot height above the target, distance, pitch. headingResponse > 0
// turns on heading follow: the camera trails the target's heading and the host's look input (InputFlow camera orbit)
// swings an orbit that eases back after recenterAfter seconds. Angles in degrees, distances in metres, rates in 1/s.
// Scene JSON: "shoulder": {...} next to "rig".
struct CameraShoulderComponent {
    Real minDistance=Real::fromRatio(3,5), probeRadius=Real::fromRatio(1,4);
    Real minPitch=-60_fx, maxPitch=70_fx, pitch=10_fx;               // pitch: starting angle, positive looks down
    Real pullInResponse=40_fx, pushOutResponse=4_fx, angleResponse=18_fx;
    Real headingResponse=0_fx;                                        // 0 = free look (view angles drive the boom)
    Real recenterAfter=Real::fromRatio(5,2), recenterResponse=2_fx;
    bool returnWhileMoving=false;                                     // the orbit returns only while the target moves
    Real orbitSensitivity=Real::fromRatio(1,4);                       // degrees of orbit per pixel of look input (x)
    Real pitchSensitivity=0_fx;                                       // degrees of pitch per pixel (y; 0 = fixed)
    Real fov=0_fx;                                                    // degrees, 0 = keep the camera's
    constexpr bool operator==(const CameraShoulderComponent&) const = default;
};
enum class CameraRailInterpolation : uint8_t { Linear, CatmullRom };
enum class CameraRailEase : uint8_t { None, InOut };
struct CameraRailComponent {
    std::array<Vec3,8> points{};             // local view-world points
    uint8_t count=0;
    Real duration=5_fx;
    bool loop=false;
    // Appended (aggregate order preserved; defaults = the original linear rail).
    // CatmullRom: centripetal spline through every point. constantSpeed:
    // arc-length timing. InOut ease: smoothstep start/stop over the duration.
    CameraRailInterpolation interpolation=CameraRailInterpolation::Linear;
    bool constantSpeed=false;
    CameraRailEase ease=CameraRailEase::None;
    constexpr bool operator==(const CameraRailComponent&) const = default;
};
enum class CameraShakeStyle : uint8_t { Sine, Noise };
struct CameraShakeComponent {
    Real positionAmplitude=0_fx, rotationAmplitude=0_fx; // m / radians
    Real frequency=12_fx;
    Real startTime=0_fx, duration=0_fx;     // presentation seconds
    // Appended. Noise: smooth seeded noise on 3 position + 3 rotation axes
    // (pitch/yaw/roll). fadeExponent shapes (1-age/duration)^k; 1 = linear.
    CameraShakeStyle style=CameraShakeStyle::Sine;
    uint32_t seed=0;
    Real fadeExponent=1_fx;
    constexpr bool operator==(const CameraShakeComponent&) const = default;
};
// These are physical-lens metadata. Sensor/focal length determine the vertical
// FOV; f-number, shutter and ISO feed per-camera post processing later.
struct CameraLensComponent {
    Real sensorHeightMm=24_fx, focalLengthMm=50_fx;
    Real fNumber=Real::fromRatio(28,10);
    Real focusDistance=10_fx;
    Real shutterSeconds=Real::fromRatio(1,60);
    Real iso=100_fx;
    bool physicalFov=false;
    // Appended (aggregate order preserved). Opt-in presentation drives:
    // exposure = stops relative to the default lens (f/2.8, 1/60 s, ISO 100)
    // plus compensation; depth of field = thin-lens near/far focus limits.
    // circleOfConfusionMm 0 = automatic (sensor height / 800).
    bool driveExposure=false, driveDepthOfField=false;
    Real exposureCompensation=0_fx;
    Real circleOfConfusionMm=0_fx;
    constexpr bool operator==(const CameraLensComponent&) const = default;
};
} // namespace aiverse
