// walk.bodyCam (apps/renderbench/WalkBodyCam.h): off = no change, walking = bounded footfall motion.
#include "apps/renderbench/WalkBodyCam.h"
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    using namespace aiverse;
    bench::WalkBodyCam body;
    body.configure(Json(), 3.2f);
    assert(!body.enabled);   // no block: plain first-person look
    body.configure(Json::parse(R"({"enabled": false})"), 3.2f);
    assert(!body.enabled);
    body.configure(Json::parse(R"({"bob": 0.04, "breathDegrees": 0, "tremorDegrees": 0})"), 3.2f);
    assert(body.enabled && std::fabs(body.bob - 0.04f) < 1e-6f);
    render::CameraLook look; look.yaw = 0.1f; look.pitch = 0;
    const render::float3 eye{1, 1.65f, 2};
    // Standing still: only the 4 mm breathing lift remains.
    for (int i = 0; i < 30; ++i) {
        const auto cam = body.apply(look, eye, 1.0 / 60.0, {0, 0, 0}, 0, true, false);
        assert(std::fabs(cam.eye().y - eye.y) < 5e-3f && std::fabs(cam.eye().x - eye.x) < 1e-3f);
    }
    // Walking at walk speed: vertical dip within the bob amplitude, and it moves.
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 240; ++i) {
        const auto cam = body.apply(look, eye, 1.0 / 60.0, {3.2f, 0, 0}, 0, true, false);
        lo = std::min(lo, cam.eye().y); hi = std::max(hi, cam.eye().y);
    }
    assert(hi - lo > 0.01f && hi - lo < 0.05f);
    // Flying damps the gait.
    bench::WalkBodyCam fly; fly.configure(Json::parse(R"({"breathDegrees": 0, "tremorDegrees": 0})"), 3.2f);
    for (int i = 0; i < 120; ++i) {
        const auto cam = fly.apply(look, eye, 1.0 / 60.0, {3.2f, 0, 0}, 0, false, true);
        assert(std::fabs(cam.eye().y - eye.y) < 0.01f);
    }
    std::puts("walk body cam passed");
    return 0;
}
