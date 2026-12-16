// Presentation-only liquid surface rendering (float): no CPU reference and no twin pair, checked by captured frames.
#include "engine/fluid/LiquaRender.h"
#include "engine/fluid/LiquaShaders.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace aiverse::fluid {

LiquaRenderMaterial liquaRenderPreset(LiquaPreset preset) {
    LiquaRenderMaterial m;
    switch (preset) {
    case LiquaPreset::Water: m.color = {0.55f, 0.80f, 0.95f}; m.absorption = 6; break;
    case LiquaPreset::Oil: m.color = {0.85f, 0.70f, 0.25f}; m.absorption = 14; m.opacity = 0.15f; break;
    case LiquaPreset::Honey: m.color = {0.95f, 0.62f, 0.12f}; m.absorption = 18; m.opacity = 0.35f; break;
    case LiquaPreset::Mud: m.color = {0.36f, 0.25f, 0.16f}; m.absorption = 40; m.opacity = 1; break;
    case LiquaPreset::Lava:
        m.color = {0.18f, 0.12f, 0.10f}; m.absorption = 40; m.opacity = 1;
        m.emission = 1.8f; m.hotTemp = 1300; m.coldTemp = 600; break;
    }
    return m;
}

namespace {
constexpr int kColumns = 1024;
std::string metalWith(const char* vs, const char* fs) {
    if (!shaders::kMetal[0]) return {};
    return std::string("#define ") + vs + " vs_main\n#define " + fs + " fs_main\n" + shaders::kMetal;
}
} // namespace

bool LiquaRenderer::init(gfx::Device& d) {
    shutdown();
    device_ = &d;
    auto fail = [&](const char* what) { error_ = std::string(what) + ": " + d.lastError(); shutdown(); return false; };
    const std::string mDepth = metalWith("vs_splat", "fs_depth"), mThick = metalWith("vs_splat", "fs_thickness");
    const std::string mSmooth = metalWith("vs_screen", "fs_smooth"), mComp = metalWith("vs_screen", "fs_composite");
    auto shader = [&](const char* vs, const char* fs, const std::string& msl, int textures, const char* label) {
        gfx::ShaderDesc s; s.glslVertex = vs; s.glslFragment = fs; s.msl = msl.empty() ? nullptr : msl.c_str();
        s.textureSlots = textures; s.uniformSlots = 1; s.label = label; return d.createShader(s);
    };
    depthShader_ = shader(shaders::kSplatVertex, shaders::kDepthFragment, mDepth, 1, "liqua depth splat");
    thicknessShader_ = shader(shaders::kSplatVertex, shaders::kThicknessFragment, mThick, 1, "liqua thickness");
    smoothShader_ = shader(shaders::kScreenVertex, shaders::kSmoothFragment, mSmooth, 1, "liqua depth smoothing");
    compositeShader_ = shader(shaders::kScreenVertex, shaders::kCompositeFragment, mComp, 3, "liqua composite");
    if (!depthShader_.valid() || !thicknessShader_.valid() || !smoothShader_.valid() || !compositeShader_.valid())
        return fail("liqua shaders");

    const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const uint16_t idx[] = {0, 1, 2, 1, 3, 2};
    const float tri[] = {-1, -1, 3, -1, -1, 3};
    quadVb_ = d.createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof quad, quad, "liqua splat quad"});
    quadIb_ = d.createBuffer({gfx::BufferType::Index, gfx::Usage::Immutable, sizeof idx, idx, "liqua splat indices"});
    triangle_ = d.createBuffer({gfx::BufferType::Vertex, gfx::Usage::Immutable, sizeof tri, tri, "liqua screen triangle"});
    if (!quadVb_.valid() || !quadIb_.valid() || !triangle_.valid()) return fail("liqua buffers");

    gfx::PipelineDesc p;
    p.attrs[0] = {0, gfx::VertexFormat::Float2, 0}; p.attrCount = 1; p.stride = 8;
    p.cull = gfx::CullMode::None; p.colorFormat = gfx::PixelFormat::RGBA16F;
    p.shader = depthShader_; p.indexType = gfx::IndexType::UInt16; p.label = "liqua depth splat";
    depthPipe_ = d.createPipeline(p);
    p.shader = thicknessShader_; p.blend = gfx::BlendMode::AdditiveUnweighted; p.depthTest = p.depthWrite = false;
    p.label = "liqua thickness"; thicknessPipe_ = d.createPipeline(p);
    p.shader = smoothShader_; p.blend = gfx::BlendMode::Opaque; p.indexType = gfx::IndexType::None;
    p.label = "liqua depth smoothing"; smoothPipe_ = d.createPipeline(p);
    if (!depthPipe_.valid() || !thicknessPipe_.valid() || !smoothPipe_.valid()) return fail("liqua pipelines");

    gfx::TextureDesc t; t.width = t.height = 1; t.format = gfx::PixelFormat::RGBA8; t.filter = gfx::Filter::Nearest;
    const uint8_t black[4] = {0, 0, 0, 255}; t.data = black; t.label = "liqua no scene";
    dummy_ = d.createTexture(t);
    if (!dummy_.valid()) return fail("liqua dummy texture");
    materials_[0] = liquaRenderPreset(LiquaPreset::Water);
    error_.clear();
    return true;
}

bool LiquaRenderer::upload(std::span<const LiquaRenderParticle> particles) {
    uploadBytes_ = 0; count_ = 0; prepared_ = false;
    if (!device_ || particles.size() > size_t(kMaxParticles)) return false;
    count_ = particles.size();
    if (!count_) return true;
    const int rows = int((count_ + kColumns - 1) / kColumns);
    slot_ = (slot_ + 1) % int(particleTex_.size());
    auto& tex = particleTex_[size_t(slot_)];
    if (particleRows_[size_t(slot_)] < rows) {
        gfx::TextureDesc t; t.width = kColumns; t.height = rows; t.format = gfx::PixelFormat::RGBA32F;
        t.filter = gfx::Filter::Nearest; t.label = "liqua particles";
        auto grown = device_->createTexture(t);
        if (!grown.valid()) { count_ = 0; error_ = "liqua particle texture: " + device_->lastError(); return false; }
        if (tex.valid()) device_->destroyTexture(tex);
        tex = grown; particleRows_[size_t(slot_)] = rows;
    }
    texels_.assign(size_t(rows) * kColumns, render::float4{});
    for (size_t i = 0; i < count_; ++i) {
        const auto& q = particles[i];
        const float temp = std::clamp(std::isfinite(q.temperature) ? q.temperature : 20.f, -1000.f, 7000.f);
        texels_[i] = {q.x, q.y, q.z, float(std::min<uint32_t>(q.material, kLiquaMaxMaterials - 1)) * 8192.f + temp + 1000.f};
    }
    device_->updateTexture(tex, 0, 0, kColumns, rows, texels_.data(), kColumns * int(sizeof(render::float4)));
    uploadBytes_ = size_t(rows) * kColumns * sizeof(render::float4);
    return true;
}

bool LiquaRenderer::ensureTargets(int w, int h) {
    if (w == width_ && h == height_ && depth_.valid()) return true;
    for (auto* t : {&surface_[0], &surface_[1], &thickness_, &depth_})
        if (t->valid()) { device_->destroyTexture(*t); *t = {}; }
    width_ = height_ = 0;
    gfx::TextureDesc t; t.width = w; t.height = h; t.renderTarget = true; t.filter = gfx::Filter::Nearest;
    t.format = gfx::PixelFormat::RGBA16F;
    t.label = "liqua surface A"; surface_[0] = device_->createTexture(t);
    t.label = "liqua surface B"; surface_[1] = device_->createTexture(t);
    t.label = "liqua thickness"; thickness_ = device_->createTexture(t);
    t.format = gfx::PixelFormat::Depth; t.label = "liqua depth"; depth_ = device_->createTexture(t);
    if (!surface_[0].valid() || !surface_[1].valid() || !thickness_.valid() || !depth_.valid()) {
        error_ = "liqua targets: " + device_->lastError(); return false;
    }
    width_ = w; height_ = h;
    return true;
}

void LiquaRenderer::fillUniforms(const LiquaCamera& c) {
    u_.view = c.view; u_.proj = c.proj;
    u_.cfg = {radius_, c.depthZeroToOne ? 1.f : 0.f, thicknessScale_, float(kColumns)};
    u_.cam = {1.f / c.proj.at(0, 0), 1.f / c.proj.at(1, 1), float(c.width), float(c.height)};
    // Depth reference: the nearest particle's view depth less one radius (never negative), so the half-float
    // targets store small values (sub-millimetre steps instead of centimetre bands at 10+ m).
    float nearest = 1e30f;
    for (size_t i = 0; i < count_; ++i) {
        const auto& t = texels_[i];
        const float z = c.view.at(2, 0) * t.x + c.view.at(2, 1) * t.y + c.view.at(2, 2) * t.z + c.view.at(2, 3);
        nearest = std::min(nearest, -z);
    }
    const int clips = fadeCount_ ? std::min(clipCount_, 7) : clipCount_;
    u_.ref = {count_ ? std::max(0.f, nearest - 2.f * radius_) : 0.f, float(scale_), float(clips), float(fadeCount_)};
    for (int i = 0; i < fadeCount_; ++i)
        u_.boxes[14 + i] = {fade_[size_t(i)].x, fade_[size_t(i)].z, fade_[size_t(i)].radius, fade_[size_t(i)].width};
    for (int i = 0; i < clips; ++i) {
        u_.boxes[i * 2] = {clip_[size_t(i)].lo.x, clip_[size_t(i)].lo.y, clip_[size_t(i)].lo.z, 0.f};
        u_.boxes[i * 2 + 1] = {clip_[size_t(i)].hi.x, clip_[size_t(i)].hi.y, clip_[size_t(i)].hi.z, 0.f};
    }
    const auto l = render::normalize(c.lightDir);
    const render::float3 v = render::normalize(render::float3{
        c.view.at(0, 0) * l.x + c.view.at(0, 1) * l.y + c.view.at(0, 2) * l.z,
        c.view.at(1, 0) * l.x + c.view.at(1, 1) * l.y + c.view.at(1, 2) * l.z,
        c.view.at(2, 0) * l.x + c.view.at(2, 1) * l.y + c.view.at(2, 2) * l.z});
    u_.light = {v.x, v.y, v.z, c.ambient};
    u_.pass = {0, 0, 0, refraction_};
    for (size_t i = 0; i < materials_.size(); ++i) {
        const auto& m = materials_[i];
        u_.mats[i * 2] = {m.color.x, m.color.y, m.color.z, std::clamp(m.opacity, 0.f, 1.f)};
        u_.mats[i * 2 + 1] = {std::max(m.emission, 0.f), m.hotTemp, m.coldTemp, std::max(m.absorption, 0.f)};
    }
}

bool LiquaRenderer::ensureWaterPipeline() {
    if (waterPipe_.valid()) return true;
    if (!waterShader_.valid()) {
        const auto msl = metalWith("vs_mesh", "fs_mesh");
        gfx::ShaderDesc s;
        s.glslVertex = shaders::kMeshVertex;
        s.glslFragment = shaders::kMeshFragment;
        s.msl = msl.empty() ? nullptr : msl.c_str();
        s.uniformSlots = 1;
        s.textureSlots = 0;
        s.label = "liqua mesh depth";
        waterShader_ = device_->createShader(s);
        if (!waterShader_.valid()) return false;
    }
    gfx::PipelineDesc p;
    p.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
    p.attrCount = 1;
    p.stride = 28;
    p.indexType = gfx::IndexType::UInt32;
    p.cull = gfx::CullMode::None;
    p.colorFormat = gfx::PixelFormat::RGBA16F;
    p.shader = waterShader_;
    p.label = "liqua mesh depth";
    waterPipe_ = device_->createPipeline(p);
    return waterPipe_.valid();
}

bool LiquaRenderer::prepare(const LiquaCamera& camera) {
    return prepare(camera, {});
}

bool LiquaRenderer::prepare(const LiquaCamera& camera, const WaterSurface& surface) {
    prepared_ = false;
    if (!device_ || !count_ || camera.width <= 0 || camera.height <= 0) return false;
    // Own targets at 1/scale_ of the caller's pass (half resolution for weak GPUs); the composite upsamples.
    const int tw = (camera.width + scale_ - 1) / scale_, th = (camera.height + scale_ - 1) / scale_;
    if (!particleTex_[size_t(slot_)].valid() || !ensureTargets(tw, th)) return false;
    if (surface.count && (surface.count > count_ ||
        !surface.indices || surface.indices % 3 || !surface.vb.valid() || !surface.ib.valid() ||
        !ensureWaterPipeline())) return false;
    fillUniforms(camera);
    auto& d = *device_;
    const gfx::Rect vp{0, 0, width_, height_};

    gfx::PassDesc pass; pass.colorTarget = surface_[0]; pass.depthTarget = depth_;
    for (float& c : pass.clearColor) c = 0;
    d.beginPass(pass); d.setViewport(vp);
    if (surface.count) {
        d.setPipeline(waterPipe_);
        d.setVertexBuffer(surface.vb);
        d.setIndexBuffer(surface.ib);
        d.setUniforms(0, &u_, sizeof u_);
        d.drawIndexed(surface.indices);
    }
    if (count_ > surface.count) {
        d.setPipeline(depthPipe_); d.setVertexBuffer(quadVb_); d.setIndexBuffer(quadIb_);
        d.setTexture(0, particleTex_[size_t(slot_)]); d.setUniforms(0, &u_, sizeof u_);
        d.drawIndexed(6, 0, 0, uint32_t(count_ - surface.count));
    }
    d.endPass();

    pass.colorTarget = thickness_; pass.clearDepthEnabled = false;
    d.beginPass(pass); d.setViewport(vp);
    d.setPipeline(thicknessPipe_); d.setVertexBuffer(quadVb_); d.setIndexBuffer(quadIb_);
    d.setTexture(0, particleTex_[size_t(slot_)]); d.setUniforms(0, &u_, sizeof u_);
    d.drawIndexed(6, 0, 0, uint32_t(count_));
    d.endPass();

    // Three rounds of horizontal + vertical narrow-range smoothing (ping-pong; the result ends in surface_[0]):
    // fewer leave the particle spheres visible as bumps and grain on the surface.
    for (int step = 0; step < 6; ++step) {
        const int axis = step & 1;
        pass.colorTarget = surface_[axis ^ 1];
        d.beginPass(pass); d.setViewport(vp);
        Uniforms u = u_; u.pass = {axis == 0 ? 1.f : 0.f, axis == 0 ? 0.f : 1.f, 0, 0};
        d.setPipeline(smoothPipe_); d.setVertexBuffer(triangle_); d.setTexture(0, surface_[axis]);
        d.setUniforms(0, &u, sizeof u); d.draw(3);
        d.endPass();
    }
    prepared_ = true;
    return true;
}

gfx::PipelineHandle LiquaRenderer::compositePipeline(gfx::PixelFormat format, bool depthTested) {
    for (auto& c : compositePipes_) if (c.format == format && c.depth == depthTested) return c.pipe;
    gfx::PipelineDesc p; p.shader = compositeShader_;
    p.attrs[0] = {0, gfx::VertexFormat::Float2, 0}; p.attrCount = 1; p.stride = 8;
    p.indexType = gfx::IndexType::None; p.cull = gfx::CullMode::None; p.blend = gfx::BlendMode::Alpha;
    p.depthTest = depthTested; p.depthWrite = false; p.colorFormat = format; p.label = "liqua composite";
    auto pipe = device_->createPipeline(p);
    if (pipe.valid()) compositePipes_.push_back({format, depthTested, pipe});
    return pipe;
}

void LiquaRenderer::composite(gfx::PixelFormat format, gfx::TextureHandle scene, bool depthTested) {
    if (!device_ || !prepared_) return;
    auto pipe = compositePipeline(format, depthTested);
    if (!pipe.valid()) { error_ = "liqua composite pipeline: " + device_->lastError(); return; }
    Uniforms u = u_; u.pass.z = scene.valid() ? 1.f : 0.f;
    auto& d = *device_;
    d.setPipeline(pipe); d.setVertexBuffer(triangle_);
    d.setTexture(0, surface_[0]); d.setTexture(1, thickness_); d.setTexture(2, scene.valid() ? scene : dummy_);
    d.setUniforms(0, &u, sizeof u); d.draw(3);
}

void LiquaRenderer::shutdown() {
    if (!device_) return;
    auto& d = *device_;
    for (auto* s : {&waterShader_, &depthShader_, &thicknessShader_, &smoothShader_, &compositeShader_}) if (s->valid()) d.destroyShader(*s);
    for (auto* p : {&waterPipe_, &depthPipe_, &thicknessPipe_, &smoothPipe_}) if (p->valid()) d.destroyPipeline(*p);
    for (auto& c : compositePipes_) d.destroyPipeline(c.pipe);
    for (auto* b : {&quadVb_, &quadIb_, &triangle_}) if (b->valid()) d.destroyBuffer(*b);
    for (auto& t : particleTex_) if (t.valid()) d.destroyTexture(t);
    for (auto* t : {&surface_[0], &surface_[1], &thickness_, &depth_, &dummy_}) if (t->valid()) d.destroyTexture(*t);
    device_ = nullptr;
    waterShader_ = depthShader_ = thicknessShader_ = smoothShader_ = compositeShader_ = {};
    waterPipe_ = depthPipe_ = thicknessPipe_ = smoothPipe_ = {};
    compositePipes_.clear(); quadVb_ = quadIb_ = triangle_ = {};
    particleTex_ = {}; particleRows_ = {}; slot_ = 0;
    surface_[0] = surface_[1] = thickness_ = depth_ = dummy_ = {};
    width_ = height_ = 0; count_ = uploadBytes_ = 0; prepared_ = false; texels_.clear();
}

} // namespace aiverse::fluid
