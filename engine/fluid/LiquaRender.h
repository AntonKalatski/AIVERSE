// LIQUA liquid surface rendering: screen-space spheres -> smoothed depth surface, thickness, composite.
//
// Presentation only (float, never feeds the simulation): render code outside the twin catalog, compared visually
// through captured frames (docs/agents/liqua.md). Passes, all owned by this renderer:
//   1. depth splat: instanced sphere impostors into an RGBA16F target (linear view depth, temperature, material)
//      with a real depth buffer (front-most sphere wins);
//   2. thickness: additive path length through every sphere (rgb = material colour * length, a = length);
//   3. narrow-range smoothing of the depth, three rounds of horizontal then vertical, radius scaled by the projected particle size;
//   4. composite into the caller's pass: normals from the smoothed depth, Fresnel sky reflection, specular,
//      absorption by thickness, refraction of an optional scene colour texture, opaque materials (mud),
//      blackbody glow and dark crust for hot materials (lava).
// Spray, foam and splashes belong to SpectraFX; full-screen effects to PRISMA (render contract).
#pragma once
#include "engine/fluid/Liqua.h"
#include "engine/gfx/Gfx.h"
#include "engine/render/Math3D.h"
#include <array>
#include <span>
#include <vector>

namespace aiverse::fluid {

struct LiquaRenderMaterial {
    render::float3 color{0.55f, 0.80f, 0.95f}; // transmitted tint (transparent) or albedo (opaque)
    float opacity = 0;                         // 0 clear liquid, 1 opaque body (mud, lava crust)
    float emission = 0;                        // glow strength at hotTemp (lava)
    float hotTemp = 0, coldTemp = 0;           // glow ramp in degrees C (hot > cold enables it)
    float absorption = 6;                      // per metre of thickness
};
LiquaRenderMaterial liquaRenderPreset(LiquaPreset preset);
// Overlap correction for the thickness pass: particle volume (spacing^3) over splat sphere volume, in [0.05, 1].
inline float liquaThicknessScale(float spacing, float radius) {
    if (spacing <= 0 || radius <= 0) return 1.f;
    const float s = spacing * spacing * spacing / (4.18879f * radius * radius * radius);
    return s < 0.05f ? 0.05f : s > 1.f ? 1.f : s;
}

struct LiquaRenderParticle {
    float x = 0, y = 0, z = 0; // world position, metres
    float temperature = 20;    // degrees C
    uint32_t material = 0;
};

template <class S>
void liquaRenderParticles(const BasicLiquaSolver<S>& solver, std::vector<LiquaRenderParticle>& out) {
    const size_t n = solver.positions().size();
    out.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const auto w = solver.worldPosition(i);
        out[i] = {float(w.x.toDouble()), float(w.y.toDouble()), float(w.z.toDouble()),
                  float(solver.temperatures()[i].toDouble()), solver.materials()[i]};
    }
}

struct LiquaCamera {
    render::mat4 view, proj;
    int width = 0, height = 0;
    bool depthZeroToOne = false;           // DeviceInfo::clipDepthZeroToOne used to build proj
    render::float3 lightDir{0.4f, 0.8f, 0.45f}; // world direction towards the light
    float ambient = 0.35f;
};

class LiquaRenderer {
public:
    static constexpr int kMaxParticles = 1 << 20;
    LiquaRenderer() = default;
    LiquaRenderer(const LiquaRenderer&) = delete;
    LiquaRenderer& operator=(const LiquaRenderer&) = delete;
    ~LiquaRenderer() { shutdown(); }

    bool init(gfx::Device& device);
    void setMaterial(uint32_t index, const LiquaRenderMaterial& m) { if (index < materials_.size()) materials_[index] = m; }
    const LiquaRenderMaterial& material(uint32_t index) const { return materials_[index < materials_.size() ? index : 0]; }
    void setRadius(float metres) { radius_ = metres > 0 ? metres : radius_; }
    float radius() const { return radius_; }
    void setRefraction(float pixels) { refraction_ = pixels; }
    // Thickness per splat is scaled by this (overlapping spheres count the same water several times): about
    // spacing^3 / (4/3 pi radius^3), see liquaThicknessScale. 1 = raw sum of sphere chords.
    void setThicknessScale(float s) { thicknessScale_ = s > 0 ? s : 1.f; }
    // World boxes (up to 8) the surface is cut to, usually the volumes' simulation boxes: liquid then meets a
    // container's walls and floor flat instead of bulging through them. Empty (default): no cut.
    struct ClipBox { render::float3 lo, hi; };
    void setClipBoxes(std::span<const ClipBox> boxes) {
        clipCount_ = 0;
        for (const auto& b : boxes) { if (clipCount_ == 8) break; clip_[clipCount_++] = b; }
    }
    // Particle zones (up to 2, LiquaZone): the surface fades out over [radius - width, radius] around (x, z) so it
    // meets the NEREID mesh beyond without a rim. With fade circles at most 7 clip boxes are used.
    struct FadeCircle { float x = 0, z = 0, radius = 0, width = 0; };
    void setFadeCircles(std::span<const FadeCircle> circles) {
        fadeCount_ = 0;
        for (const auto& c : circles) { if (fadeCount_ == 2) break; fade_[fadeCount_++] = c; }
    }
    // Resolution divisor of the offscreen surface passes: 1 full (default), 2 half (a quarter of the pixels for
    // splats, smoothing and thickness; for weak GPUs, phones and the web). The composite stays at full resolution.
    void setResolutionScale(int divisor) { scale_ = divisor < 1 ? 1 : divisor > 4 ? 4 : divisor; }
    int resolutionScale() const { return scale_; }

    // Once per frame after beginFrame, outside passes.
    bool upload(std::span<const LiquaRenderParticle> particles);
    // Encodes passes 1-3 into own targets (outside any pass). False when nothing will be composited.
    bool prepare(const LiquaCamera& camera);
    // Replace the final count water depth splats with indexed, world-space
    // MeshVertex geometry. All particles still contribute optical thickness.
    struct WaterSurface {
        gfx::BufferHandle vb, ib;
        uint32_t indices = 0;
        size_t count = 0;
    };
    bool prepare(const LiquaCamera& camera, const WaterSurface& surface);
    // Inside the caller's pass of the same size; sceneColor (optional, same size) is refracted. With depthTested the
    // surface depth is tested against the pass's depth buffer (scene geometry in front hides the liquid).
    void composite(gfx::PixelFormat targetFormat = gfx::PixelFormat::RGBA8, gfx::TextureHandle sceneColor = {},
                   bool depthTested = true);
    void shutdown();

    size_t particles() const { return count_; }
    size_t uploadBytes() const { return uploadBytes_; }
    gfx::TextureHandle surfaceTexture() const { return surface_[0]; } // smoothed depth/temperature/material
    gfx::TextureHandle thicknessTexture() const { return thickness_; }
    const std::string& error() const { return error_; }

private:
    struct Uniforms {
        render::mat4 view, proj;
        render::float4 cfg, cam, light, pass, ref;
        render::float4 mats[16];
        render::float4 boxes[16];
    };
    bool ensureTargets(int w, int h);
    gfx::PipelineHandle compositePipeline(gfx::PixelFormat format, bool depthTested);
    void fillUniforms(const LiquaCamera& camera);

    gfx::Device* device_ = nullptr;
    bool ensureWaterPipeline();
    gfx::ShaderHandle waterShader_;
    gfx::PipelineHandle waterPipe_;
    gfx::ShaderHandle depthShader_, thicknessShader_, smoothShader_, compositeShader_;
    gfx::PipelineHandle depthPipe_, thicknessPipe_, smoothPipe_;
    struct CompositePipe { gfx::PixelFormat format; bool depth; gfx::PipelineHandle pipe; };
    std::vector<CompositePipe> compositePipes_;
    gfx::BufferHandle quadVb_, quadIb_, triangle_;
    std::array<gfx::TextureHandle, 3> particleTex_{}; // Metal: up to three frames in flight
    std::array<int, 3> particleRows_{};
    int slot_ = 0;
    gfx::TextureHandle surface_[2], thickness_, depth_, dummy_;
    int width_ = 0, height_ = 0, scale_ = 1;
    size_t count_ = 0, uploadBytes_ = 0;
    float radius_ = 0.03f, refraction_ = 18.f, thicknessScale_ = 1.f;
    std::array<ClipBox, 8> clip_{};
    int clipCount_ = 0;
    std::array<FadeCircle, 2> fade_{};
    int fadeCount_ = 0;
    bool prepared_ = false;
    Uniforms u_{};
    std::array<LiquaRenderMaterial, kLiquaMaxMaterials> materials_{};
    std::vector<render::float4> texels_;
    std::string error_;
};

} // namespace aiverse::fluid
