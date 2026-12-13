// RT reflections, stage 5: reflection denoiser (rt/denoise). Compute on Vulkan and Metal, no ML.
// Runs inside Prisma::resolve after the ray-query kernel (RtReflections.h) and before the composite:
//   1. temporal: firefly clamp, history reprojection by the surface AND by the virtual reflected point
//      (surface + view ray x hit distance; mixed by roughness), history rejection (reflector plane
//      distance / disocclusion, normal, roughness, off screen), YCoCg variance clipping of the history,
//      history length per texel (adaptive blend 1/len up to historyFrames; short on mirrors), luminance
//      moments -> variance (spatial estimate while the history is short);
//   2. a-trous: `iterations` SVGF-like passes (steps 1, 2, 4, ...) with plane / normal / roughness /
//      luminance edge stopping and a spatial radius = the GGX lobe footprint on screen (roughness, hit
//      distance); mirrors pass through;
//   3. upsample (resolutionScale < 1): depth- and normal-aware reflection -> scene resolution.
// The history (colour / moments / geometry ping-pong) lives per view in Prisma (rtViews_; CameraPostFxPool
// gives each camera its own Prisma), reset on camera cuts, failed frames, resize and denoise off.
// Output: premultiplied rgb + confidence at scene resolution (or reflection resolution when it is the
// scene size); PRISMA kRtComposite reads it with p1.z = 1 (no second upsample).
// Game-independent; shaders in RtDenoiseShaders.h (GLSL + MSL from one body).
#pragma once

#include "../gfx/Gfx.h"

#include <cstdint>
#include <string>

namespace aiverse::render {

// Per-view images (allocated by RtDenoisePass::ensure, released by the owner through forEach).
struct RtDenoiseImages {
    gfx::TextureHandle color[2], moments[2], geometry[2];   // history ping-pong (reflection size)
    gfx::TextureHandle scratch[2], variance[2];              // a-trous ping-pong (reflection size)
    gfx::TextureHandle full;                                 // upsampled output (scene size, scale < 1)
    int width = 0, height = 0, fullWidth = 0, fullHeight = 0;
    int current = 0;                                         // history index written last frame
    template <class F> void forEach(F&& f) {
        for (auto& t : color) f(t);
        for (auto& t : moments) f(t);
        for (auto& t : geometry) f(t);
        for (auto& t : scratch) f(t);
        for (auto& t : variance) f(t);
        f(full);
    }
};

struct RtDenoiseView {
    float invViewProj[16] = {}, prevViewProj[16] = {}, prevInvViewProj[16] = {};
    float eye[3] = {0, 0, 0}, prevEye[3] = {0, 0, 0};
    bool flipY = false, zeroToOne = true;
    int width = 0, height = 0, sceneWidth = 0, sceneHeight = 0;
    bool historyValid = false;   // false: reset (first frame, camera cut, resize, failed frame)
    bool temporal = true;        // false: spatial only (no history read)
    float historyFrames = 32;    // maximum history length
    float fireflyClamp = 4;      // x neighbourhood mean luminance; 0 = off
    int iterations = 3;          // a-trous passes 0..5
    float maxRoughness = 0.5f, mirrorRoughness = 0.05f;
    float maxRadius = 32;        // a-trous footprint cap (reflection pixels)
    float sigmaLuminance = 4, normalPower = 64, planeTolerance = 1, sigmaRoughness = 0.08f, clipGamma = 1.25f;
};

struct RtDenoiseInputs {
    gfx::TextureHandle reflection, aux;     // RtReflectionPass outputs (reflection size)
    gfx::TextureHandle depth, surfaceGbuffer;   // scene size
};

struct RtDenoiseResult {
    gfx::TextureHandle output;   // premultiplied rgb, confidence
    bool sceneResolution = false;
    int passes = 0;              // dispatches encoded
};

class RtDenoisePass {
public:
    bool init(gfx::Device& dev);   // compiles the three kernels once; false + lastError() otherwise
    void shutdown();
    bool ready() const { return temporal_.valid() && atrous_.valid() && upsample_.valid(); }
    // True when the images match the sizes (the owner retires them through forEach when they do not).
    static bool matches(const RtDenoiseImages& im, int width, int height, int sceneWidth, int sceneHeight);
    // Allocates missing images for the sizes (scene-size output only when it differs from the reflection size).
    bool ensure(RtDenoiseImages& im, int width, int height, int sceneWidth, int sceneHeight);
    // Encodes temporal + a-trous + upsample (inside a frame, outside passes). Swaps im.current.
    bool run(const RtDenoiseView& view, const RtDenoiseInputs& in, RtDenoiseImages& im, RtDenoiseResult& out);
    const std::string& lastError() const { return error_; }
private:
    bool dispatch(gfx::ComputeHandle k, const void* u, size_t size, std::initializer_list<gfx::TextureHandle> outputs,
                  std::initializer_list<gfx::TextureHandle> inputs, int w, int h);
    gfx::Device* dev_ = nullptr;
    gfx::ComputeHandle temporal_, atrous_, upsample_;
    bool failed_ = false;
    std::string error_;
};

// Kernel sources (tests compile every one of them): GLSL bodies for Vulkan, MSL for Metal.
std::string rtDenoiseTemporalGlsl();
std::string rtDenoiseAtrousGlsl();
std::string rtDenoiseUpsampleGlsl();
std::string rtDenoiseTemporalMsl();
std::string rtDenoiseAtrousMsl();
std::string rtDenoiseUpsampleMsl();

} // namespace aiverse::render
