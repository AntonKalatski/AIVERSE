// Chest-mounted body camera motion for renderbench --walk (presentation only, no simulation state).
// Recipe: "walk": {"bodyCam": {...}} (all keys optional; absent block = the plain first-person look).
// Upstreamed from the external walk demo (#485, #486). Off for --capture stills, --still / ?still and the
// autopilot, so fixed-pose captures stay pixel-identical. AIVERSE_BODYCAM=0 turns it off too.
// It turns the steady first-person eye into a worn camera: the view follows the mouse through a short
// critically damped lag (the torso turns, not a gimbal), the gait drives a vertical dip on every footfall,
// a lateral sway once per stride and a matching roll, footfalls add a short pitch jolt, landings compress,
// breathing and small hand-held tremor keep it alive while standing still. Everything is a pure function of
// the walk state and presentation time, sampled once per rendered frame.
#pragma once
#include "engine/render/CameraBehavior.h"
#include "engine/data/Json.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace aiverse::bench {
struct WalkBodyCam {
    bool enabled = false;
    float stride = 0.74f;          // metres per footstep
    float bob = 0.032f;            // vertical dip per footfall at walk speed (m)
    float runBob = 1.7f;           // bob/sway multiplier at run speed
    float sway = 0.022f;           // lateral sway per stride (m)
    float rollDeg = 1.6f;          // roll with the stride
    float joltDeg = 0.9f;          // pitch kick at every footfall
    float breathDeg = 0.35f;       // breathing pitch amplitude
    float tremorDeg = 0.22f;       // hand-held tremor (yaw/pitch/roll noise)
    float lag = 0.075f;            // seconds: look follows the mouse through this lag
    float landDip = 0.09f;         // maximum landing compression (m)
    float leanDeg = 2.2f;          // roll into strafes / turns
    float walkSpeed = 3.2f;

    // state
    double time = 0;
    float yaw = 0, pitch = 0;      // smoothed look (turns)
    bool seeded = false;
    float phase = 0, speed = 0, strafe = 0, turnRate = 0;
    float land = 0, landVel = 0, fallSpeed = 0;
    bool wasGrounded = true;

    void configure(const Json& j, float walk) {
        enabled = j.isObject() && j.getBool("enabled", true);
        seeded = false;
        if (const char* e = std::getenv("AIVERSE_BODYCAM"); e && *e == '0') enabled = false;
        if (!enabled) return;
        auto num = [&](const char* k, float v) { return float(j[k].toDouble(v)); };
        stride = std::max(0.2f, num("strideLength", stride));
        bob = num("bob", bob); runBob = num("runBob", runBob); sway = num("sway", sway);
        rollDeg = num("rollDegrees", rollDeg); joltDeg = num("joltDegrees", joltDeg);
        breathDeg = num("breathDegrees", breathDeg); tremorDeg = num("tremorDegrees", tremorDeg);
        lag = std::max(0.0f, num("lagSeconds", lag)); landDip = num("landDip", landDip);
        leanDeg = num("leanDegrees", leanDeg);
        walkSpeed = std::max(0.1f, walk);
    }

    // Smooth band-limited noise in [-1, 1]: a few incommensurate sines (deterministic, no allocation).
    static float wobble(double t, float seed) {
        return float(0.5 * std::sin(t * 1.37 + seed) + 0.3 * std::sin(t * 2.71 + seed * 1.9) +
                     0.2 * std::sin(t * 5.13 + seed * 3.7));
    }

    // look: mouse look (turns); eye: interpolated eye position; velocity: character velocity (m/s);
    // moveX: strafe input [-1,1]; grounded: on the floor; flying: free fly (motion damped).
    render::Camera apply(const render::CameraLook& look, render::float3 eye, double dt,
                         render::float3 velocity, float moveX, bool grounded, bool flying) {
        constexpr float tau = 6.28318530718f, deg = tau / 360.0f;
        dt = std::clamp(dt, 0.0, 0.1);
        time += dt;
        if (!seeded) { yaw = look.yaw; pitch = look.pitch; seeded = true; }
        // critically damped follow of the mouse look
        const float k = lag > 0 ? float(1.0 - std::exp(-dt / lag)) : 1.0f;
        float dyaw = std::fmod(look.yaw - yaw + 1.5f, 1.0f) - 0.5f;
        yaw = std::fmod(yaw + dyaw * k + 1.0f, 1.0f);
        pitch += (look.pitch - pitch) * k;
        const float rate = dt > 0 ? float(dyaw * k / dt) : 0.0f;          // turns per second
        turnRate += (rate - turnRate) * float(1.0 - std::exp(-dt / 0.18));

        const float horizontal = flying ? 0.0f : std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        speed += (horizontal - speed) * float(1.0 - std::exp(-dt / 0.12));
        strafe += (moveX - strafe) * float(1.0 - std::exp(-dt / 0.25));
        if (grounded) phase += float(speed * dt / stride) * (tau * 0.5f);
        const float gait = std::clamp(speed / walkSpeed, 0.0f, 2.2f);
        const float walk01 = std::min(1.0f, gait), run = 1.0f + (runBob - 1.0f) * std::clamp(gait - 1.0f, 0.0f, 1.0f);

        // landing compression: a damped spring kicked by the fall speed
        if (!grounded) fallSpeed = std::max(fallSpeed, -velocity.y);
        if (grounded && !wasGrounded && fallSpeed > 1.5f) landVel -= std::min(fallSpeed * 0.35f, 3.0f);
        if (grounded) fallSpeed = 0;
        wasGrounded = grounded;
        const float w0 = 14.0f, zeta = 0.55f;
        landVel += (-w0 * w0 * land - 2 * zeta * w0 * landVel) * float(dt);
        land = std::clamp(land + landVel * float(dt), -landDip, landDip);

        const float step = 0.5f + 0.5f * std::cos(2 * phase);              // 1 at each footfall
        const float dip = -bob * run * walk01 * std::pow(step, 1.6f);
        const float side = std::sin(phase) * sway * run * walk01;
        const float breath = std::sin(float(time) * tau * 0.23f);
        const float tremor = tremorDeg * (0.45f + 0.9f * walk01);
        const float yawOff = (wobble(time * 0.9, 1.3f) * tremor * 0.6f + std::sin(phase) * 0.35f * walk01) * deg;
        const float pitchOff = (breath * breathDeg + wobble(time * 1.1, 4.1f) * tremor
                                - joltDeg * walk01 * std::pow(step, 6.0f) + land * 12.0f) * deg;
        const float roll = (std::sin(phase) * rollDeg * run * walk01 + wobble(time * 0.8, 7.7f) * tremor
                            - strafe * leanDeg - std::clamp(turnRate * 6.0f, -1.0f, 1.0f) * leanDeg * 0.6f) * deg;

        const float y = yaw * tau, p = pitch * tau;
        const render::float3 right{-std::cos(y), 0, std::sin(y)};
        const render::float3 pos = eye + right * side + render::float3{0, dip + land + breath * 0.004f, 0};
        const render::quat q = render::quat::axisAngle({0, 1, 0}, y + yawOff + tau * 0.5f) *
                               render::quat::axisAngle({1, 0, 0}, p + pitchOff) *
                               render::quat::axisAngle({0, 0, 1}, roll);
        render::Camera cam = look.camera(pos);
        cam.setPose(pos, q);
        return cam;
    }
};
}  // namespace aiverse::bench
