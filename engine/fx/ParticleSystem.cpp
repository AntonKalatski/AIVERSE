#include "FxDisplayShaders.h"
#include "ParticleSystem.h"
#include "SpectraStaticSphereCollision.h"
#include "../gfx/GpuTier.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <type_traits>
#include "FxInternal.h"
#include "FxNoise.h"
#include "ParticleShaders.h"
#include "engine/render/graph/ShaderGraph.h"
#include "engine/render/GpuResourceRetirement.h"

namespace aiverse::fx {

namespace {

// Keep native shader graph source generation intact (including native contract
// tests), but never construct or edit the unavailable Metal stage on WebGL.
#if defined(__EMSCRIPTEN__)
constexpr bool kBuildParticleMsl = false;
#else
constexpr bool kBuildParticleMsl = true;
#endif

const std::vector<std::string> kBuiltins = {"soft", "spark", "ring", "smoke"};
const std::vector<std::string> kBuiltinMeshes = {"cube", "sphere", "capsule", "cylinder", "plane", "quad"};

float emitterTime(const EmitterDef& d, float time) {
    if (d.duration <= 0) return 0;
    float t = std::max(0.0f, time) / d.duration;
    return d.loop ? t - std::floor(t) : std::min(t, 1.0f);
}

gfx::BlendMode gfxBlend(int i) {
    switch (FxBlend(i)) {
    case FxBlend::Alpha: return gfx::BlendMode::Alpha;
    case FxBlend::Additive: return gfx::BlendMode::Additive;
    case FxBlend::Premultiplied: return gfx::BlendMode::Premultiplied;
    case FxBlend::Multiply: return gfx::BlendMode::Multiply;
    case FxBlend::Subtract: return gfx::BlendMode::Subtract;
    case FxBlend::Opaque: break;
    }
    return gfx::BlendMode::Opaque;
}

} // namespace

QualityLimits limitsFor(FxQuality q) {
    switch (q) {
    case FxQuality::Off: return {0, 0, 0, 0, false};
    case FxQuality::Low: return {600, 0.4f, 0.12f, 60, false};
    case FxQuality::Medium: return {2500, 0.7f, 0.25f, 120, true};
    case FxQuality::High: break;
    }
    return {12000, 1.0f, 0.45f, 250, true};
}

FxQuality defaultQualityFor(const std::string& n, bool mobile) {
    if (const char* q = std::getenv("AIVERSE_PARTICLES")) {
        FxQuality v;
        if (qualityFromName(q, v)) return v;
    }
    if (n.find("llvmpipe") != std::string::npos || n.find("SwiftShader") != std::string::npos) return FxQuality::Low;
    if (mobile) {
        if (gfx::isWeakMobileGpu(n)) return FxQuality::Low;   // GpuTier.h
        return FxQuality::Medium;
    }
    return FxQuality::High;
}

FxQuality defaultQualityFor(const gfx::Device& dev, bool mobile) { return defaultQualityFor(dev.info().name, mobile); }

const std::vector<std::string>& ParticleSystem::builtinTextures() { return kBuiltins; }
const std::vector<std::string>& ParticleSystem::builtinMeshes() { return kBuiltinMeshes; }

// ------------------------------------------------------------------------------------------------ Impl

float4 ParticleSystem::Impl::colorNow(const Particle& p) const {
    const auto& er = rtOf(p);
    const EmitterDef& d = defOf(p);
    const size_t li = lutIndex(lifeT(p));
    float4 c = er.color[li];
    if (!d.colorMin.empty()) c = lerp4(er.colorMinLut[li], c, prand(p.uid, 51));
    return mul(c, p.tint);
}

float ParticleSystem::Impl::sizeNow(const Particle& p, float t) const {
    const auto& er = rtOf(p);
    const EmitterDef& d = defOf(p);
    const size_t li = lutIndex(t);
    float k = er.size[li];
    if (!d.sizeOverLifeMin.empty()) k = er.sizeMinLut[li] + (k - er.sizeMinLut[li]) * prand(p.uid, 52);
    float s = p.size * k * p.nsize;
    if (!d.sizeBySpeed.empty()) s *= speedLut(er.sizeSpeed, d.sizeSpeed, render::length(p.vtot) / p.scale);
    return s;
}

FxTexture ParticleSystem::Impl::builtin(size_t i) const {
    FxTexture t;
    t.tex = atlas;
    const float W = float(kAtlasCell * kAtlasCells);
    t.u0 = (float(i) * kAtlasCell + 0.5f) / W; t.u1 = (float(i + 1) * kAtlasCell - 0.5f) / W;
    t.v0 = 0.5f / kAtlasCell; t.v1 = 1 - 0.5f / kAtlasCell;
    return t;
}

FxTexture ParticleSystem::Impl::texture(const std::string& name, std::vector<std::string>& errors, const std::string& where) {
    if (name.rfind("builtin:", 0) == 0) {
        std::string b = name.substr(8);
        for (size_t i = 0; i < kBuiltins.size(); ++i) if (b == kBuiltins[i]) return builtin(i);
        errors.push_back(where + ": unknown builtin texture '" + b + "' (soft, spark, ring, smoke)");
        return builtin(0);
    }
    auto it = textures.find(name);
    if (it != textures.end()) return it->second;
    FxTexture t;
    if (!dev) t = builtin(0);   // headless: texture names only matter for batching
    else if (!loader || !loader(name, t) || !t.tex.valid()) {
        errors.push_back(where + ": texture '" + name + "' could not be loaded" + (loader ? "" : " (no sprite loader connected)"));
        t = builtin(0);
    }
    textures[name] = t;
    return t;
}

int ParticleSystem::Impl::mesh(const std::string& name, std::vector<std::string>& errors, const std::string& where) {
    auto it = meshByName.find(name);
    if (it != meshByName.end()) return it->second;
    FxMesh src;
    bool ok = false;
    if (name.rfind("builtin:", 0) == 0) {
        ok = builtinMesh(name.substr(8), src);
        if (!ok) errors.push_back(where + ": unknown builtin mesh '" + name.substr(8) + "' (cube, sphere, capsule, cylinder, plane, quad)");
    } else {
        ok = meshLoader && meshLoader(name, src);
        if (!ok) errors.push_back(where + ": mesh '" + name + "' could not be loaded" + (meshLoader ? "" : " (no mesh loader connected)"));
    }
    if (!ok) builtinMesh("sphere", src);   // something visible instead
    MeshRT m;
    m.pos = std::move(src.pos);
    m.uv = std::move(src.uv);
    m.idx = std::move(src.idx);
    if (m.idx.size() % 3) m.idx.resize(m.idx.size() / 3 * 3);
    for (auto i : m.idx) if (i >= m.pos.size()) { m.idx.clear(); break; }
    if (src.nrm.size() == m.pos.size()) m.nrm = std::move(src.nrm);
    else {   // area-weighted vertex normals
        m.nrm.assign(m.pos.size(), float3{0, 0, 0});
        for (size_t t = 0; t + 2 < m.idx.size(); t += 3) {
            float3 n = render::cross(m.pos[m.idx[t + 1]] - m.pos[m.idx[t]], m.pos[m.idx[t + 2]] - m.pos[m.idx[t]]);
            for (int k = 0; k < 3; ++k) m.nrm[m.idx[t + size_t(k)]] += n;
        }
        for (auto& n : m.nrm) n = render::length(n) > 1e-8f ? render::normalize(n) : float3{0, 1, 0};
    }
    if (m.uv.size() != m.pos.size()) m.uv.assign(m.pos.size(), float2{0.5f, 0.5f});
    float acc = 0;
    for (size_t t = 0; t + 2 < m.idx.size(); t += 3) {
        acc += 0.5f * render::length(render::cross(m.pos[m.idx[t + 1]] - m.pos[m.idx[t]], m.pos[m.idx[t + 2]] - m.pos[m.idx[t]]));
        m.area.push_back(acc);
    }
    if (m.area.empty() || m.area.back() <= 0) m.area.assign(std::max<size_t>(1, m.idx.size() / 3), 1.0f);
    m.radius = 0;
    for (auto& p : m.pos) m.radius = std::max(m.radius, render::length(p));
    m.valid = !m.pos.empty();
    meshes.push_back(std::move(m));
    meshByName[name] = int(meshes.size() - 1);
    return int(meshes.size() - 1);
}

uint16_t ParticleSystem::Impl::batchFor(const FxTexture& t, FxBlend blend, const Json& graphData, FxBlendSpace space) {
    const std::string key = graphData.isNull() ? "" : graphData.dump(-1);
    for (size_t i = 0; i < batches.size(); ++i)
        if (batches[i].texId == t.tex.id && batches[i].blend == blend && batches[i].blendSpace == space && batches[i].graphKey == key) return uint16_t(i);
    Batch batch{};
    batch.texId=t.tex.id;batch.blend=blend;batch.tex=t.tex;batch.graphKey=key;
    batch.blendSpace=space;
    if (dev && !key.empty()) {
        try {
            const auto program = render::graph::compile(graphData, "particle");
            std::string vs=shaders::kParticleVS, msl=shaders::kParticleMSL;
            auto replace=[](std::string& s,const std::string& from,const std::string& to){const auto at=s.find(from);if(at!=std::string::npos)s.replace(at,from.size(),to);};
            replace(vs,"void main() {","layout(location=3) in vec4 a_graph; out vec4 v_graph; out vec3 v_world; out vec4 v_clip;\nvoid main() {v_graph=a_graph;v_world=a_pos;v_clip=u_viewProj*vec4(a_pos,1.0);");
            if constexpr (kBuildParticleMsl) {
                replace(msl,"float4 col [[attribute(2)]];","float4 col [[attribute(2)]]; float4 graph [[attribute(3)]];");
                replace(msl,"half4 col; };","half4 col; float4 graph; float3 world; float4 clip; };");
                replace(msl,"    VOut o;","    VOut o; o.graph=in.graph; o.world=in.pos; o.clip=u.viewProj*float4(in.pos,1.0);");
            }
            std::string declarations, args, gm, mm;
            for(size_t i=0;i<program.textures.size();++i) {
                std::vector<std::string> issues;auto tx=texture(program.textures[i],issues,"shader graph");
                if(!issues.empty())throw std::runtime_error(issues.front());
                batch.graphTextures.push_back(tx);
                const auto slot=std::to_string(i+1),idx=std::to_string(i);
                declarations+="uniform sampler2D tex"+slot+";\n";
                if constexpr (kBuildParticleMsl)
                    args+=", texture2d<float> tex"+slot+" [[texture("+slot+")]], sampler s"+slot+" [[sampler("+slot+")]]";
                const std::string uv="(vec2("+std::to_string(tx.u0)+","+std::to_string(tx.v0)+")+fract(uv)*vec2("+std::to_string(tx.u1-tx.u0)+","+std::to_string(tx.v1-tx.v0)+"))";
                gm+="#define SG_TEXTURE"+idx+"(uv) texture(tex"+slot+","+uv+")\n";
                if constexpr (kBuildParticleMsl) {
                    std::string muv=uv;size_t at=0;while((at=muv.find("vec2",at))!=std::string::npos){muv.replace(at,4,"float2");at+=6;}
                    mm+="#define SG_TEXTURE"+idx+"(uv) tex"+slot+".sample(s"+slot+","+muv+")\n";
                }
            }
            std::string fs="precision highp float; layout(std140) uniform U0 {mat4 u_viewProj; vec4 u_fog; vec4 u_camPos; vec4 u_params;}; uniform sampler2D tex0; in mediump vec2 v_uv; in lowp vec4 v_col; in vec4 v_graph; in vec3 v_world; in vec4 v_clip; out vec4 o_color;\n"+declarations+gm+
                "#define SG_SAMPLE(uv) texture(tex0,uv)\nvoid main(){vec2 sg_uv=v_uv,sg_screen=v_clip.xy/max(abs(v_clip.w),0.00001)*0.5+0.5;vec3 sg_world=v_world,sg_view=u_camPos.xyz-v_world;vec4 sg_color=v_col,sg_particle=v_graph;float sg_time=u_params.w;vec4 sg_input=texture(tex0,v_uv)*v_col;\n"+program.glsl+"vec4 c="+program.outputs.at("color")+";o_color="+(blend==FxBlend::Multiply?"vec4(mix(vec3(1.0),c.rgb,c.a),c.a)":"c")+";}";
            // Graphs supply the entire fragment stage. Keep the shared particle
            // vertex stage without depending on the default blend shader body.
            if constexpr (kBuildParticleMsl) {
                msl.erase(msl.find("fragment half4 fs_main("));
                msl+="fragment half4 fs_main(VOut in [[stage_in]], constant U0& u [[buffer(1)]], "
                     "texture2d<half> tex0 [[texture(0)]], sampler s0 [[sampler(0)]]"+args+") {\n";
                const std::string code="\n#define SG_SAMPLE(uv) float4(tex0.sample(s0,uv))\n"+mm+"float2 sg_uv=in.uv,sg_screen=in.clip.xy/max(abs(in.clip.w),0.00001)*0.5+0.5;float3 sg_world=in.world,sg_view=u.camPos.xyz-in.world;float4 sg_color=float4(in.col),sg_particle=in.graph;float sg_time=u.params.w;float4 sg_input=float4(tex0.sample(s0,in.uv)*in.col);\n"+program.msl+"float4 c="+program.outputs.at("color")+";return half4("+(blend==FxBlend::Multiply?"float4(mix(float3(1.0),c.rgb,c.a),c.a)":"c")+");";
                msl+=code+"\n}\n";
            }
            const auto normalVs=vs,normalFs=fs,normalMsl=msl;
            if(space==FxBlendSpace::Display) {
                vs=display_shaders::kVS;fs=display_shaders::kFS;msl=display_shaders::kMSL;
                const auto depthSlot=std::to_string(program.textures.size()+1);
                replace(vs,"out vec2 v_uv;","layout(location=3) in vec4 a_graph; out vec4 v_graph; out vec3 v_world; out vec4 v_clip;\nout vec2 v_uv;");
                replace(vs,"v_uv=a_uv;","v_graph=a_graph;v_world=a_pos;v_clip=gl_Position;v_uv=a_uv;");
                replace(fs,"uniform sampler2D tex1;","uniform sampler2D tex"+depthSlot+";\n"+declarations+gm);
                replace(fs,"texture(tex1,uv)","texture(tex"+depthSlot+",uv)");
                replace(fs,"in vec2 v_uv;","in vec4 v_graph; in vec3 v_world; in vec4 v_clip;\nin vec2 v_uv;");
                replace(fs,"    o_color=texture(tex0,v_uv)*v_color;",
                    "vec2 sg_uv=v_uv,sg_screen=v_clip.xy/max(abs(v_clip.w),0.00001)*0.5+0.5;vec3 sg_world=v_world,sg_view=cameraFog.xyz-v_world;vec4 sg_color=v_color,sg_particle=v_graph;float sg_time=outputSize.z;vec4 sg_input=texture(tex0,v_uv)*v_color;\n"+program.glsl+"o_color="+program.outputs.at("color")+";");
                fs="#define SG_SAMPLE(uv) texture(tex0,uv)\n"+fs;
                if constexpr (kBuildParticleMsl) {
                    replace(msl,"float4 color [[attribute(2)]];","float4 color [[attribute(2)]];float4 graph [[attribute(3)]];");
                    replace(msl,"float4 color;};","float4 color;float4 graph;float3 world;float4 clip;};");
                    replace(msl,"VOut o;o.pos=","VOut o;o.graph=in.graph;o.world=in.pos;o.clip=u.viewProj*float4(in.pos,1);o.pos=");
                    replace(msl,"depth2d<float> tex1 [[texture(1)]],sampler s1 [[sampler(1)]]",
                        "depth2d<float> depthTex [[texture("+depthSlot+")]],sampler depthSampler [[sampler("+depthSlot+")]]"+args);
                    replace(msl,"tex1.sample(s1,","depthTex.sample(depthSampler,");
                    replace(msl,"    return tex0.sample(s0,in.uv)*in.color;",
                        "float2 sg_uv=in.uv,sg_screen=in.clip.xy/max(abs(in.clip.w),0.00001)*0.5+0.5;float3 sg_world=in.world,sg_view=u.cameraFog.xyz-in.world;float4 sg_color=in.color,sg_particle=in.graph;float sg_time=u.outputSize.z;float4 sg_input=tex0.sample(s0,in.uv)*in.color;\n"+program.msl+"return "+program.outputs.at("color")+";");
                    msl="#define SG_SAMPLE(uv) tex0.sample(s0,uv)\n"+mm+msl;
                }
            }
            for(int pass=0;pass<(space==FxBlendSpace::Display?2:1);++pass) {
                const bool display=pass==1;
                gfx::ShaderDesc sd;
                sd.glslVertex=display?vs.c_str():normalVs.c_str();
                sd.glslFragment=display?fs.c_str():normalFs.c_str();
                sd.msl=display?msl.c_str():normalMsl.c_str();
                sd.textureSlots=1+int(program.textures.size())+(display?1:0);sd.uniformSlots=1;
                auto& shader=display?batch.displayShader:batch.shader;
                shader=dev->createShader(sd);
                if(!shader.valid())throw std::runtime_error(dev->lastError());
                for(int mesh=0;mesh<2;++mesh) {
                    gfx::PipelineDesc pd;pd.shader=shader;
                    pd.attrs[0]={0,gfx::VertexFormat::Float3,0};pd.attrs[1]={1,gfx::VertexFormat::Float2,12};
                    pd.attrs[2]={2,gfx::VertexFormat::UByte4N,20};pd.attrs[3]={3,gfx::VertexFormat::Float4,24};
                    pd.attrCount=4;pd.stride=sizeof(Vertex);pd.indexType=mesh?gfx::IndexType::None:gfx::IndexType::UInt16;
                    pd.cull=gfx::CullMode::None;pd.blend=gfxBlend(int(blend));pd.depthWrite=blend==FxBlend::Opaque;
                    if(display){pd.depthTest=false;pd.depthWrite=false;}
                    auto& pipe=display?batch.displayPipe[mesh]:batch.graphPipe[mesh];
                    pipe=dev->createPipeline(pd);
                    if(!pipe.valid())throw std::runtime_error(dev->lastError());
                }
            }
        } catch(const std::exception& ex) { batch.error=ex.what(); std::fprintf(stderr,"particle shader graph: %s\n",ex.what()); }
    }
    batches.push_back(std::move(batch));
    return uint16_t(batches.size() - 1);
}

void ParticleSystem::Impl::build(EffectRT& e, std::vector<std::string>& errors) {
    e.em.clear();
    e.looping = e.def.looping();
    e.emitEnd = e.def.model.source.empty() ? 0 : e.def.model.duration;
    e.extent = 0.5f;
    for (size_t i = 0; i < e.def.emitters.size(); ++i) {
        const EmitterDef& d = e.def.emitters[i];
        const std::string where = "fx/" + e.name + ".json: emitters[" + std::to_string(i) + "]";
        EmitterRT r;
        if(!d.particleProgram.isNull())
            spectra::program::compile(d.particleProgram,r.particleProgram,errors);
        if(d.graphInputs.isArray()) {
            for(size_t lane=0;lane<4;++lane) {
                const std::string& name=d.graphInputs[lane].str();
                uint8_t source=3; // zero
                if(name=="age")source=0;
                else if(name=="lifetime")source=1;
                else if(name=="random")source=2;
                else {
                    for(uint8_t slot=0;slot<8;++slot) {
                        if(name=="attribute"+std::to_string(slot))source=uint8_t(4+slot);
                        else if(name=="param"+std::to_string(slot))source=uint8_t(12+slot);
                    }
                }
                r.graphInputSources[lane]=source;
            }
        }
        r.tex = texture(d.texture, errors, where);
        r.batch = batchFor(r.tex, d.blend, d.shaderGraph,d.blendSpace);
        if(!batches[r.batch].error.empty()) errors.push_back(where + ": " + batches[r.batch].error);
        lutColor(r.color, d.color);
        float maxK = 0;
        for (auto& k : d.sizeOverLife) maxK = std::max(maxK, k.k);
        for (auto& k : d.sizeOverLifeMin) maxK = std::max(maxK, k.k);
        lutScalar(r.size, d.sizeOverLife);
        r.frames = d.frameCols * d.frameRows;
        r.du = (r.tex.u1 - r.tex.u0) / float(d.frameCols);
        r.dv = (r.tex.v1 - r.tex.v0) / float(d.frameRows);
        // Texture dimensions belong to the entire atlas, even when the
        // flipbook is a nested region. Resolve once, never per particle.
        gfx::TextureInfo info;
        if (r.frames > 1 && d.sprites.empty() && dev && r.tex.tex.valid() &&
            dev->textureInfo(r.tex.tex, info) && info.width > 0 && info.height > 0) {
            const auto inset = [](float step, int pixels) {
                return std::copysign(0.5f * std::min(std::abs(step), 1.f / float(pixels)), step);
            };
            if (d.frameCols > 1) r.insetU = inset(r.du, info.width);
            if (d.frameRows > 1) r.insetV = inset(r.dv, info.height);
        }
        const EmitterDef base;
        r.anim = d.velocityOverLife.enabled || (d.inheritVelocity.enabled && d.inheritVelocity.current);
        r.modules = d.localSpace || d.maxParticles > 0 || d.speedLimit.max > 0 || d.speedLimit.curved() || d.noise.enabled() || d.collision.enabled ||
                    !d.subEmitters.empty() || d.trail.enabled || d.light.enabled || d.velocity.x != 0 || d.velocity.y != 0 || d.velocity.z != 0 ||
                    r.anim || d.force.enabled || d.speedLimitAxes.enabled || d.externalForces > 0 || d.trigger.enabled || d.spin3D ||
                    d.spinBySpeed.enabled || d.ringBuffer ||
                    !d.particleProgram.isNull();
        lutColor(r.startLut, d.startColor);
        lutColor(r.startMinLut, d.startColorMin);
        lutColor(r.colorSpeed, d.colorBySpeed);
        lutColor(r.colorMinLut, d.colorMin);
        lutScalar(r.sizeSpeed, d.sizeBySpeed);
        lutScalar(r.sizeMinLut, d.sizeOverLifeMin);
        lutScalar(r.sizeYLut, d.sizeOverLifeY);
        lutScalar(r.sizeZLut, d.sizeOverLifeZ);
        lutScalar(r.spinSpeed, d.spinBySpeed.keys, 0);
        lutScalar(r.lightRadius, d.light.radiusOverLife);
        lutScalar(r.lightIntensity, d.light.intensityOverLife);
        lutScalar(r.noiseRemap, d.noise.remap, 0);
        if (d.trail.enabled) {
            lutColor(r.trailColor, d.trail.color);
            lutColor(r.trailLife, d.trail.lifeColor);
            lutScalar(r.trailWidth, d.trail.width);
            r.trailTex = texture(d.trail.texture, errors, where + ".trail");
            r.trailBatch = batchFor(r.trailTex, d.trail.blend,{},d.trail.blendSpace);
        }
        r.shapeRot = Mat3::euler(d.shapeRotation);
        if (d.shape == FxShape::Mesh && !d.mesh.empty()) r.shapeMesh = mesh(d.mesh, errors, where + ".mesh");
        float meshRadius = 0;
        for (auto& m : d.meshes) {
            int id = mesh(m, errors, where + ".meshes");
            r.meshIds.push_back(id);
            meshRadius = std::max(meshRadius, meshes[size_t(id)].radius);
        }
        for (auto& sp : d.sprites) {
            FxTexture t = texture(sp, errors, where + ".sprites");
            r.spriteTex.push_back(t);
            r.spriteBatch.push_back(batchFor(t, d.blend, d.shaderGraph,d.blendSpace));
        }
        e.em.push_back(r);
        if (!d.loop) e.emitEnd = std::max(e.emitEnd, d.endTime());
        // rough reach of its particles (off-screen culling of one-shots)
        const float life = d.life.max * (d.lifeBySpeed.enabled ? 2.0f : 1.0f);
        float g = render::length(d.gravity) * std::max(std::fabs(d.gravityScale.min), std::fabs(d.gravityScale.max));
        float spd = std::max(std::fabs(d.speed.min), std::fabs(d.speed.max));
        float travel = d.drag.max > 0 && !d.drag.curved() ? spd / d.drag.max : spd * life;
        float extra = 0;
        if (d.velocityOverLife.enabled) {
            const auto& v = d.velocityOverLife;
            auto mx = [](const FxRange& x) { return std::max(std::fabs(x.min), std::fabs(x.max)); };
            extra += (mx(v.x) + mx(v.y) + mx(v.z) + mx(v.radial)) * life;
        }
        if (d.force.enabled) {
            auto mx = [](const FxRange& x) { return std::max(std::fabs(x.min), std::fabs(x.max)); };
            g += mx(d.force.x) + mx(d.force.y) + mx(d.force.z);
        }
        if (d.noise.enabled()) extra += d.noise.strength.max * life * d.noise.position;
        e.extent = std::max(e.extent, render::length(d.offset) + std::max({d.radius + d.donutRadius + d.length, render::length(d.box) * 0.5f}) +
                                      std::min(travel, spd * life) + 0.5f * g * life * life + extra + d.randomPosition +
                                      d.size.max * std::max(1.0f, maxK) * std::max(1.0f, meshRadius * 2));
    }
}

void ParticleSystem::Impl::release(Particle& p) {
    if (p.trail >= 0) { freeTrails.push_back(p.trail); p.trail = -1; }
    if (p.child) {
        auto it = children.find(p.uid);
        if (it != children.end()) { if (auto* c = inst(it->second.id)) c->stopped = true; children.erase(it); }
        p.child = false;
    }
}

void ParticleSystem::Impl::queueSub(const Particle& p, FxSubEvent on, float3 at) {
    const int depthOf = p.depth;
    const EmitterDef& d = defOf(p);
    for (size_t k = 0; k < d.subEmitters.size(); ++k) {
        const FxSubEmitter& se = d.subEmitters[k];
        if (se.on != on || pending.size() >= kMaxPendingSubs || depthOf + 1 > kMaxSubDepth) continue;
        if (se.chance < 1 && rng.unit() >= se.chance) continue;
        const float3 dir{0, 1, 0};   // like Unity: a sub-emitter keeps its own orientation, not the particle's velocity
        float4 tint = p.tint;
        if (se.inheritColor) { float4 c = colorNow(p); tint = {c.x, c.y, c.z, p.tint.w}; }
        const float t = lifeT(p);
        SubSpawn sp{p.effect, p.emitter, uint8_t(k), uint8_t(depthOf + 1), at, dir, p.scale, tint, on == FxSubEvent::Birth ? p.uid : 0u,
                    1, 0, 1, 0};
        if (se.inheritSize) sp.sizeMul = sizeNow(p, t) / p.scale;
        if (se.inheritRotation) sp.rotAdd = p.rot;
        if (se.inheritLifetime) sp.lifeMul = std::max(0.05f, 1 - t);
        if (se.inheritDuration) sp.timeScale = std::max(0.02f, (1 - t) / p.invLife);   // remaining seconds (resolved when played)
        pending.push_back(sp);
    }
}

void ParticleSystem::Impl::freeInstance(size_t slot) {
    auto& in = instances[slot];
    if (!in.used) return;
    in.used = false;
    freeInstances.push_back(int(slot));
}

// Removes particle i (swap with the last): death events, counters, trail.
void ParticleSystem::Impl::die(size_t i, bool events) {
    Particle& p = particles[i];
    Instance* in = inst(p.owner);
    if (in) {
        if (in->alive[p.emitter] > 0) --in->alive[p.emitter];
        if (in->live > 0) --in->live;
    }
    const EmitterDef& d = defOf(p);
    if(events)runProgram(p,spectra::program::Stage::Death,0.f);
    if (events && rtOf(p).modules) queueSub(p, FxSubEvent::Death, p.pos);
    if (p.trail >= 0 && !d.trail.dieWithParticles && trails[size_t(p.trail)].count > 1) {   // the trail fades out on its own
        orphans.push_back({p.trail, p.effect, p.emitter, p.scale, sizeNow(p, lifeT(p)), d.trail.inheritColor ? colorNow(p) : p.tint});
        p.trail = -1;
    }
    release(p);
    if (in && !in->emitting && in->live == 0) freeInstance(size_t((p.owner & 0xffff) - 1));
    p = particles.back();
    particles.pop_back();
}

void ParticleSystem::Impl::emitInstance(size_t slot, float dt, float spawn, int& dropped) {
    auto& in = instances[slot];
    if (!in.used) return;
    const auto& e = effects[size_t(in.effect)];
    const uint32_t owner = (uint32_t(in.gen) << 16) | uint32_t(slot + 1);
    const float edt = dt * in.timeScale;
    if (in.emitting && !in.stopped) {
        for (size_t k = 0; k < e.def.emitters.size(); ++k) {
            const EmitterDef& d = e.def.emitters[k];
            if (d.minQuality > quality) continue;
            const float t0 = in.time - in.delay[k], t1 = t0 + edt;
            if (t1 < 0) continue;
            if (!in.burstDone[k]) {
                in.burstDone[k] = true;
                int n = d.burst > 0 ? std::max(1, rng.roundCount(float(d.burst) * spawn)) : 0;
                for (int i = 0; i < n; ++i) emit(in, owner, in.effect, int(k), in.pos, dropped, 0, float(i) / float(n));
            }
            for (auto& b : d.bursts) {   // timed bursts in [t0, t1); a looping emitter repeats them every duration
                const float period = d.loop && d.duration > 0 ? d.duration : 0;
                int cycles = b.cycles;
                if (cycles == 0) {   // forever: every interval until the loop (or the duration) ends
                    const float span = (period > 0 ? period : std::max(d.duration, b.interval)) - b.time;
                    cycles = std::max(1, int(std::ceil(span / std::max(1e-3f, b.interval))));
                    if (period <= 0 && d.duration <= 0) cycles = std::max(cycles, int(std::ceil((t1 - b.time) / std::max(1e-3f, b.interval))) + 1);
                }
                for (int c = 0; c < cycles; ++c) {
                    const float tb = b.time + float(c) * b.interval;
                    if (period <= 0 && (tb < t0 || tb >= t1)) continue;
                    float k0 = period > 0 ? std::max(0.0f, std::ceil((t0 - tb) / period)) : 0;
                    for (float tk = tb + k0 * period; tk < t1; tk += period) {
                        if (tk >= t0 && (b.chance >= 1 || rng.unit() < b.chance)) {
                            const FxRange& cnt = b.count;
                            int n = rng.roundCount((cnt.curved() ? cnt.at(emitterTime(d, tk), rng.unit()) : rng.range(cnt)) * spawn);
                            for (int i = 0; i < n; ++i) emit(in, owner, in.effect, int(k), in.pos, dropped, 0, float(i) / float(std::max(1, n)));
                        }
                        if (period <= 0) break;
                    }
                }
            }
            const bool active = d.loop || t0 < d.duration;
            if (!active) continue;
            float count = 0;
            const float a = std::max(t0, 0.0f), bEnd = d.loop ? t1 : std::min(t1, d.duration);
            if ((d.rate.max > 0 || d.rate.curved()) && bEnd > a) {
                const float rate = d.rate.constant() ? d.rate.min : d.rate.at(emitterTime(d, (a + bEnd) * 0.5f), rng.unit());
                count += rate * spawn * (bEnd - a);
            }
            if (d.perMeter.max > 0 || d.perMeter.curved()) {
                const float pm = d.perMeter.constant() ? d.perMeter.min : d.perMeter.at(emitterTime(d, t0), rng.unit());
                count += pm * spawn * render::length(in.pos - in.prev) / in.scale;
            }
            in.accum[k] += count;
            int n = int(in.accum[k]);
            in.accum[k] -= float(n);
            const bool endpoint = in.finishing && spawn > 0 &&
                (d.perMeter.max > 0 || d.perMeter.curved()) && render::length(in.pos - in.prev) > 1e-6f;
            if (endpoint) n = std::max(1, n);
            for (int i = 0; i < n; ++i) {   // spread along the path moved this frame (smooth trails)
                float f = endpoint && i == n - 1 ? 1.f : (float(i) + rng.unit()) / float(n);
                emit(in, owner, in.effect, int(k), render::lerp(in.prev, in.pos, f), dropped, f * edt, float(i) / float(n));
            }
            if (d.arcMode == FxArcMode::Loop || d.arcMode == FxArcMode::PingPong) in.arcPhase[k] += d.arcSpeed * edt;
        }
    }
    in.time += edt;
    in.delta = in.pos - in.prev;
    if (dt > 0) in.vel = in.delta * (1.0f / dt);
    in.prev = in.pos;
    if (in.finishing) in.stopped = true;
    if (in.emitting && (in.stopped || (!e.looping && in.time >= e.emitEnd))) in.emitting = false;
    if (!in.emitting && in.live == 0) freeInstance(slot);
}

void ParticleSystem::Impl::stepParticle(size_t& i, float dt, bool& removed) {
    removed = false;
    auto& p = particles[i];
    const auto previousPosition=p.pos;
    p.age += dt;
    const EmitterDef& d = defOf(p);
    if (p.age * p.invLife >= 1.0f) {
        if (d.ringBuffer) p.age = 0.999f / p.invLife;   // stays at its last moment until a new particle replaces it
        else { die(i, true); removed = true; return; }
    }
    const EmitterRT& er = rtOf(p);
    const bool modules = er.modules;
    const float t = lifeT(p);
    if (upFn) p.vel += upRotate(upFn(p.pos), d.gravity) * (dt * p.scale * p.grav);   // curved worlds: towards the local down
    else p.vel += d.gravity * (dt * p.scale * p.grav);
    if (d.drag.max > 0 || d.drag.curved()) {
        float k = d.drag.constant() ? d.drag.min : d.drag.at(t, prand(p.uid, 3));
        if (d.dragBySize) { float s = p.size / p.scale; k *= s * s; }
        if (d.dragBySpeed) k *= render::length(p.vel) / p.scale;
        p.vel = p.vel * (1.0f / (1.0f + k * dt));
    }
    float3 vt = p.vel;
    if (modules) {
        Instance* in = inst(p.owner);
        const EffectRT& e = effects[p.effect];
        if (d.force.enabled) {
            const FxForce& f = d.force;
            const float rx = f.randomize ? rng.unit() : prand(p.uid, 11), ry = f.randomize ? rng.unit() : prand(p.uid, 12),
                        rz = f.randomize ? rng.unit() : prand(p.uid, 13);
            float3 fv{f.x.at(t, rx), f.y.at(t, ry), f.z.at(t, rz)};
            if (!f.world && in) fv = in->toWorld(fv);
            p.vel += fv * (p.scale * dt);
        }
        if (d.externalForces > 0) {
            p.vel += (upFn ? upRotate(upFn(p.pos), wind) : wind) * (d.externalForces * dt);
            if (in && !e.def.forceFields.empty()) {
                for (const FxForceField& ff : e.def.forceFields) {
                    const float3 c = in->pos + in->toWorld(ff.position) * in->scale;
                    float3 r = p.pos - c;
                    if (ff.cylinder) {
                        const float along = render::dot(r, in->dir);
                        if (ff.length > 0 && std::fabs(along) > ff.length * 0.5f * in->scale) continue;
                        r = r - in->dir * along;
                    }
                    const float dist = render::length(r);
                    if (dist > ff.radius * in->scale || dist < ff.startRadius * in->scale) continue;
                    const float k = d.externalForces;
                    if (ff.direction.x != 0 || ff.direction.y != 0 || ff.direction.z != 0) p.vel += in->toWorld(ff.direction) * (k * in->scale * dt);
                    if (ff.gravity != 0 && dist > 1e-4f) {
                        const float focus = ff.gravityFocus * ff.radius * in->scale;
                        const float sgn = dist > focus ? -1.0f : 1.0f;   // towards the focus shell
                        p.vel += r * (sgn * ff.gravity * k * in->scale * dt / dist);
                    }
                    if (ff.rotation != 0 && dist > 1e-4f) {   // vortex around the field's Y axis: carried around at constant radius
                        p.pos = c + rotateAxis(p.pos - c, in->dir, ff.rotation * kDeg * k * dt);
                        if (ff.rotationAttraction > 0) {   // pulled into the orbit: radial velocity damped away
                            const float3 rd = r * (1.0f / dist);
                            const float a = std::min(1.0f, ff.rotationAttraction * k * dt * 10);
                            p.vel = p.vel - rd * (render::dot(p.vel, rd) * a);
                        }
                    }
                    if (ff.drag > 0) p.vel = p.vel * (1.0f / (1.0f + ff.drag * k * dt));
                }
            }
        }
        const float damp = d.limitDampen >= 1 ? 1.0f : 1.0f - std::pow(1.0f - d.limitDampen, dt * 30.0f);
        if (d.speedLimit.max > 0 || d.speedLimit.curved()) {
            float sp = render::length(p.vel), lim = (d.speedLimit.constant() ? d.speedLimit.min : d.speedLimit.at(t, prand(p.uid, 5))) * p.scale;
            if (sp > lim && sp > 0) p.vel = p.vel * ((sp - (sp - lim) * damp) / sp);
        }
        if (d.speedLimitAxes.enabled) {
            const FxLimitAxes& l = d.speedLimitAxes;
            const bool local = !l.world && in;
            float3 v = local ? float3{render::dot(p.vel, in->bt), render::dot(p.vel, in->dir), render::dot(p.vel, in->bb)} : p.vel;
            auto clampAxis = [&](float& c, const FxRange& r, uint32_t salt) {
                const float lim = r.at(t, prand(p.uid, salt)) * p.scale;
                const float a = std::fabs(c);
                if (a > lim) c = (c > 0 ? 1.0f : -1.0f) * (a - (a - lim) * damp);
            };
            clampAxis(v.x, l.x, 6); clampAxis(v.y, l.y, 7); clampAxis(v.z, l.z, 8);
            p.vel = local ? in->toWorld(v) : v;
        }
        if (d.localSpace && in) p.pos += in->delta;
        // animated velocity: added each frame, not accumulated (Unity "velocity over lifetime")
        float3 anim = p.addVel;
        float speedMod = 1;
        if (d.velocityOverLife.enabled) {
            const FxVelocityOverLife& v = d.velocityOverLife;
            float3 lin{v.x.at(t, prand(p.uid, 21)), v.y.at(t, prand(p.uid, 22)), v.z.at(t, prand(p.uid, 23))};
            if (!v.world && in) lin = in->toWorld(lin);
            anim += lin * p.scale;
            if (in) {
                const float3 c = in->pos + in->toWorld(v.orbitalOffset) * in->scale;
                const float3 rel = p.pos - c;
                const float3 w{v.orbitalX.at(t, prand(p.uid, 24)), v.orbitalY.at(t, prand(p.uid, 25)), v.orbitalZ.at(t, prand(p.uid, 26))};
                if (w.x != 0 || w.y != 0 || w.z != 0) anim += render::cross(in->toWorld(w) * kDeg, rel);
                const float rad = v.radial.at(t, prand(p.uid, 27));
                if (rad != 0 && render::length(rel) > 1e-5f) anim += render::normalize(rel) * (rad * p.scale);
            }
            speedMod = v.speedModifier.at(t, prand(p.uid, 28));
        }
        if (d.inheritVelocity.enabled && d.inheritVelocity.current && in) anim += in->vel * d.inheritVelocity.amount.at(t, prand(p.uid, 29));
        vt = (p.vel + anim) * speedMod;
        if (d.noise.enabled()) {
            const FxNoise& n = d.noise;
            const int oct = std::min(n.octaves, quality <= FxQuality::Low ? 1 : quality == FxQuality::Medium ? 2 : 4);
            float str = (n.strength.constant() ? n.strength.min : n.strength.at(t, prand(p.uid, 41))) * p.scale;
            if (n.damping) str *= n.frequency;
            const float3 sp = p.pos * (n.frequency / p.scale) + float3{0, clock * n.scroll, 0};
            float3 nv{0, 0, 0};
            if (oct <= 1) nv = noise3(sp);
            else {
                float amp = 1, norm = 0, f = 1;
                for (int o = 0; o < oct; ++o) { nv += noise3(sp * f) * amp; norm += amp; amp *= n.octaveMultiplier; f *= n.octaveScale; }
                nv = nv * (1.0f / std::max(1e-4f, norm));
            }
            if (!n.remap.empty()) {
                auto rm = [&](float c) { return er.noiseRemap[lutIndex((c + 1) * 0.5f)]; };
                nv = {rm(nv.x), rm(nv.y), rm(nv.z)};
            }
            nv = mul3(nv, n.axes);
            p.pos += nv * (str * n.position * dt);
            if (n.rotation != 0) p.rot += nv.z * n.rotation * kDeg * dt;
            if (n.size != 0) p.nsize = std::max(0.0f, 1 + nv.y * n.size);
        }
    }
    p.pos += vt * dt;
    p.vtot = vt;
    // Additional expression-program updates run once after standard
    // integration, before collision/triggers, without replacing base physics.
    if(er.particleProgram.enabled(spectra::program::Stage::Update)) {
        runProgram(p,spectra::program::Stage::Update,dt);
        p.vtot=p.vel; // expose any scripted velocity change to the renderer
    }
    if (d.spin.curved()) p.rot += d.spin.at(t, prand(p.uid, 31)) * kDeg * dt * ((p.flags & 32) ? -1.0f : 1.0f);
    else p.rot += p.spin * dt;
    if (modules) {
        if (d.spinBySpeed.enabled) p.rot += speedLut(er.spinSpeed, d.spinBySpeed.speed, render::length(vt) / p.scale) * kDeg * dt;
        if (d.spin3D) { p.rotX += d.spinX.at(t, prand(p.uid, 32)) * kDeg * dt; p.rotY += d.spinY.at(t, prand(p.uid, 33)) * kDeg * dt; }
        Instance* in = inst(p.owner);
        if (d.collision.enabled) {
            const FxCollision& c = d.collision;
            const float rad = c.radius > 0 ? c.radius * 0.5f * p.size : 0.0f;
            const float before = render::length(p.vel);
            bool hit = false;
            if(c.staticSphereRadius>0 && dt>0 && resolveStaticSphere(previousPosition,p.pos,p.vel,
                    c.staticSphereCenter,c.staticSphereRadius+rad,c.bounce,c.dampen)) {
                p.vtot=p.vel;hit=true;
            }
            if(c.staticSdf.dimension && dt>0 && resolveStaticSdf(c.staticSdf,previousPosition,p.pos,p.vel,rad,c.bounce,c.dampen)) {
                p.vtot=p.vel;hit=true;
            }
            if(c.scene && sceneCollision && dt>0) {
                if(sceneCollisionStats.queries>=sceneCollisionBudget)++sceneCollisionStats.budgetDenied;
                else {
                    ++sceneCollisionStats.queries;
                    SceneCollisionHit contact;
                    const SceneCollisionQuery query{previousPosition,p.pos,rad};
                    if(sceneCollision->sweep(query,contact,sceneCollisionStats)) {
                        const auto n=contact.normal;
                        const float vn=render::dot(p.vel,n);
                        const float approach=render::dot(p.pos-previousPosition,n);
                        if(contact.penetration>0||approach<0||vn<0) {
                            p.pos=previousPosition+(p.pos-previousPosition)*contact.fraction+
                                  n*(contact.penetration+0.001f);
                            if(vn<0)p.vel=(p.vel-n*vn)*(1-c.dampen)-n*(vn*c.bounce);
                            p.vtot=p.vel;
                            ++sceneCollisionStats.hits;
                            hit=true;
                        }
                    }
                }
            }
            if (c.ground && upFn && altFn) { // curved worlds: the ground along the local up
                const float3 n = upFn(p.pos);
                const float below = c.height * p.scale + rad - altFn(p.pos);
                const float vn = render::dot(p.vel, n);
                if (below > 0 && vn < 0) {
                    p.pos += n * below;
                    p.vel = (p.vel - n * vn) * (1 - c.dampen) - n * (vn * c.bounce);
                    hit = true;
                }
            } else if (c.ground) {
                float plane = (ground ? ground(p.pos.x, p.pos.z) : 0.0f) + c.height * p.scale;
                if (p.pos.y - rad < plane && p.vel.y < 0) {
                    p.pos.y = plane + rad;
                    p.vel.y = -p.vel.y * c.bounce;
                    p.vel.x *= 1 - c.dampen; p.vel.z *= 1 - c.dampen;
                    hit = true;
                }
            }
            for (const FxPlane& pl : c.planes) {
                const float3 pp = in ? in->pos + in->toWorld(pl.point) * in->scale : pl.point;
                const float3 nn = in ? render::normalize(in->toWorld(pl.normal)) : pl.normal;
                const float dist = render::dot(p.pos - pp, nn) - rad;
                const float vn = render::dot(p.vel, nn);
                if (dist < 0 && vn < 0) {
                    p.pos = p.pos - nn * dist;
                    const float3 tang = p.vel - nn * vn;
                    p.vel = tang * (1 - c.dampen) - nn * (vn * c.bounce);
                    hit = true;
                }
            }
            if (hit) {
                p.age += c.lifeLoss / p.invLife;
                runProgram(p,spectra::program::Stage::Collision,dt);
                queueSub(p, FxSubEvent::Collision, p.pos);
                const float sp = render::length(p.vel);
                if (sp < c.minKillSpeed * p.scale || (c.maxKillSpeed > 0 && before > c.maxKillSpeed * p.scale) || p.age * p.invLife >= 1.0f) {
                    die(i, true); removed = true; return;
                }
            }
        }
        if (d.trigger.enabled && in) {
            const FxTriggerDef& tg = d.trigger;
            const float rad = tg.radius * 0.5f * p.size;
            bool inside = false;
            for (const FxSphere& s : tg.volumes) {
                const float3 c = in->pos + in->toWorld(s.center) * in->scale;
                if (render::length(p.pos - c) <= s.radius * in->scale + rad) { inside = true; break; }
            }
            const bool known = p.flags & 8, was = p.flags & 4;
            p.flags = uint8_t((p.flags & ~12) | 8 | (inside ? 4 : 0));
            FxTriggerAction act = inside ? tg.inside : tg.outside;
            if((known && inside!=was) || (!known && act==FxTriggerAction::Callback))
                runProgram(p,spectra::program::Stage::Trigger,dt);
            if (known && inside != was) {
                FxTriggerAction edge = inside ? tg.enter : tg.exit;
                if (edge == FxTriggerAction::Kill) act = edge;
                else if (edge == FxTriggerAction::Callback) queueSub(p, FxSubEvent::Trigger, p.pos);
            }
            if (act == FxTriggerAction::Callback && (!known || inside != was)) queueSub(p, FxSubEvent::Trigger, p.pos);
            if (act == FxTriggerAction::Kill) { die(i, true); removed = true; return; }
        }
        if (p.trail >= 0) {
            auto& tr = trails[size_t(p.trail)];
            const float step = tr.time / float(kTrailPts - 1);
            if (clock - tr.timeAt(0) >= step && (d.trail.minDistance <= 0 || render::length(p.pos - tr.at(0)) >= d.trail.minDistance * p.scale)) {
                tr.head = (tr.head + 1) % kTrailPts;
                tr.p[size_t(tr.head)] = p.pos; tr.t[size_t(tr.head)] = clock;
                tr.count = std::min(tr.count + 1, kTrailPts);
            }
            while (tr.count > 1 && clock - tr.timeAt(tr.count - 1) > tr.time) --tr.count;
        }
        if (p.child) {
            auto it = children.find(p.uid);
            if (it == children.end()) p.child = false;
            else if (auto* c = inst(it->second.id)) c->pos = p.pos;
            else { children.erase(it); p.child = false; }
        }
    }
}

// ------------------------------------------------------------------------------------------------ API

ParticleSystem::ParticleSystem() : impl_(std::make_unique<Impl>()) {}
ParticleSystem::~ParticleSystem() { shutdown(); }

render::GpuOwnedMemoryStats ParticleSystem::ownedGpuMemoryStats() const {
    if (!impl_ || !impl_->dev) return {};
    render::GpuOwnedMemoryCounter counter(*impl_->dev);
    // Only buffers/atlas created in init(). Batch textures, custom mesh
    // VBOs, graph images and loader sprites are owned by their providers.
    counter.buffer(impl_->vb);
    counter.buffer(impl_->ib);
    counter.texture(impl_->atlas);
    return counter.stats();
}

bool ParticleSystem::init(gfx::Device* dev) {
    if(dev && !deviceLeaseValid(*dev)) {
        error_="particles: GPU device generation expired";
        return false;
    }
    shutdown();
    auto& I = *impl_;
    I.dev = dev;
    I.limits = effectiveLimits(quality_);
    I.quality = quality_;
    I.particles.reserve(size_t(I.limits.maxParticles));
    if (!dev) return true;

    gfx::ShaderDesc sd;
    sd.glslVertex = shaders::kParticleVS; sd.glslFragment = shaders::kParticleFS; sd.msl = shaders::kParticleMSL;
    sd.textureSlots = 1; sd.uniformSlots = 1; sd.label = "particles";
    I.shader = dev->createShader(sd);
    if (!I.shader.valid()) { error_ = "particles: shader: " + dev->lastError(); I.dev = nullptr; return false; }
    sd.glslFragment = shaders::kParticleMulFS; sd.msl = shaders::kParticleMulMSL; sd.label = "particles-multiply";
    I.mulShader = dev->createShader(sd);
    if (!I.mulShader.valid()) { error_ = "particles: shader: " + dev->lastError(); I.dev = nullptr; return false; }
    static const char* kLabels[] = {"particles-alpha", "particles-add", "particles-premul", "particles-mul", "particles-sub", "particles-opaque"};
    for (int mesh = 0; mesh < 2; ++mesh)
        for (int i = 0; i < 6; ++i) {
            gfx::PipelineDesc pd;
            pd.shader = FxBlend(i) == FxBlend::Multiply ? I.mulShader : I.shader;
            pd.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
            pd.attrs[1] = {1, gfx::VertexFormat::Float2, 12};
            pd.attrs[2] = {2, gfx::VertexFormat::UByte4N, 20};
            pd.attrCount = 3;
            pd.stride = sizeof(Vertex);
            pd.indexType = mesh ? gfx::IndexType::None : gfx::IndexType::UInt16;
            pd.cull = gfx::CullMode::None;
            pd.blend = gfxBlend(i);
            pd.depthTest = true;
            pd.depthWrite = FxBlend(i) == FxBlend::Opaque;
            pd.label = kLabels[i];
            gfx::PipelineHandle h = dev->createPipeline(pd);
            if (!h.valid()) { error_ = "particles: pipeline: " + dev->lastError(); I.dev = nullptr; return false; }
            (mesh ? I.meshPipe : I.pipe)[i] = h;
        }
    std::vector<uint16_t> idx(size_t(kQuadsPerDraw) * 6);
    for (uint32_t q = 0; q < kQuadsPerDraw; ++q) {
        uint16_t b = uint16_t(q * 4);
        uint16_t* o = &idx[size_t(q) * 6];
        o[0] = b; o[1] = uint16_t(b + 1); o[2] = uint16_t(b + 2); o[3] = b; o[4] = uint16_t(b + 2); o[5] = uint16_t(b + 3);
    }
    gfx::BufferDesc ibd;
    ibd.type = gfx::BufferType::Index; ibd.size = idx.size() * 2; ibd.data = idx.data(); ibd.label = "particles-ib";
    I.ib = dev->createBuffer(ibd);
    gfx::BufferDesc vbd;
    vbd.type = gfx::BufferType::Vertex; vbd.usage = gfx::Usage::Dynamic;
    vbd.size = size_t(std::min(I.limits.maxParticles, 4096) + 64) * 4 * sizeof(Vertex); vbd.label = "particles-vb";
    I.vb = dev->createBuffer(vbd);
    auto px = makeBuiltinAtlas();
    gfx::TextureDesc td;
    td.width = kAtlasCell * kAtlasCells; td.height = kAtlasCell; td.data = px.data(); td.label = "particles-builtin";
    I.atlas = dev->createTexture(td);
    return I.ib.valid() && I.vb.valid() && I.atlas.valid();
}

void ParticleSystem::shutdown() {
    if (!impl_) return;
    auto& I = *impl_;
    if(I.dev && !deviceLeaseValid(*I.dev)) {
        // Destructor-safe fail closed: no Device call with an expired epoch.
        // Any orphaned GPU handles remain for device teardown, not early free.
        error_="particles: GPU resource shutdown after device generation expired";
        I.dev=nullptr;
    }
    if (I.dev) {
        auto releasePipeline = [&](gfx::PipelineHandle& p) {
            if (!p.valid()) return;
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,p);
            else { I.dev->destroyPipeline(p); p={}; }
        };
        auto releaseShader = [&](gfx::ShaderHandle& p) {
            if (!p.valid()) return;
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,p);
            else { I.dev->destroyShader(p); p={}; }
        };
        auto releaseBuffer = [&](gfx::BufferHandle& p) {
            if (!p.valid()) return;
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,p);
            else { I.dev->destroyBuffer(p); p={}; }
        };
        auto releaseTexture = [&](gfx::TextureHandle& p) {
            if (!p.valid()) return;
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,p);
            else { I.dev->destroyTexture(p); p={}; }
        };
        for (auto& batch : I.batches) {
            for (auto& p : batch.graphPipe) releasePipeline(p);
            releaseShader(batch.shader);
            for(auto& p:batch.displayPipe)releasePipeline(p);
            releaseShader(batch.displayShader);
        }
        for (auto& p : I.pipe) releasePipeline(p);
        for (auto& p : I.meshPipe) releasePipeline(p);
        releasePipeline(I.reactiveQuadPipe);
        releasePipeline(I.reactiveMeshPipe);
        releasePipeline(I.displayQuadPipe);
        releasePipeline(I.displayMeshPipe);
        releaseShader(I.shader);
        releaseShader(I.mulShader);
        releaseShader(I.reactiveShader);
        releaseShader(I.displayShader);
        releaseBuffer(I.vb);
        releaseBuffer(I.ib);
        releaseTexture(I.atlas);
    }
    TextureLoader keep = std::move(I.loader);
    MeshLoader keepMesh = std::move(I.meshLoader);
    auto ground = std::move(I.ground);
    auto upFn = std::move(I.upFn);
    auto altFn = std::move(I.altFn);
    const float3 wind = I.wind, light = I.lightDir;
    impl_ = std::make_unique<Impl>();
    impl_->loader = std::move(keep);
    impl_->meshLoader = std::move(keepMesh);
    impl_->ground = std::move(ground);
    impl_->upFn = std::move(upFn);
    impl_->altFn = std::move(altFn);
    impl_->wind = wind;
    impl_->lightDir = light;
    impl_->quality = quality_;
    impl_->limits = effectiveLimits(quality_);
}

QualityLimits ParticleSystem::effectiveLimits(FxQuality q) const {
    QualityLimits limits = limitsFor(q);
    if (q >= FxQuality::Low && q <= FxQuality::High) {
        const int budget = particleBudgets_[size_t(q) - size_t(FxQuality::Low)];
        if (budget >= 0) limits.maxParticles = budget;
    }
    return limits;
}

void ParticleSystem::setParticleBudgets(std::array<int,3> budgets) {
    for (int& budget : budgets) budget = std::clamp(budget, -1, maxConfiguredParticles);
    particleBudgets_ = budgets;
    setQuality(quality_);
}

void ParticleSystem::setQuality(FxQuality q) {
    quality_ = q;
    auto& I = *impl_;
    I.quality = q;
    I.limits = effectiveLimits(q);
    while (int(I.particles.size()) > I.limits.maxParticles) I.die(I.particles.size() - 1, false);
    if (q == FxQuality::Off) clear();
}

void ParticleSystem::setGroundHeight(std::function<float(float, float)> fn) { impl_->ground = std::move(fn); }
void ParticleSystem::setSceneCollisionRegistry(std::shared_ptr<const SceneCollisionRegistry> registry,uint32_t maxQueries) {
    impl_->sceneCollision=std::move(registry);
    impl_->sceneCollisionBudget=std::min(maxQueries,65536u);
    impl_->sceneCollisionStats={};
}
SceneCollisionStats ParticleSystem::sceneCollisionStats() const {return impl_->sceneCollisionStats;}
void ParticleSystem::setWind(float3 wind) { impl_->wind = wind; }
void ParticleSystem::setLightDir(float3 dir) { if (render::length(dir) > 1e-5f) impl_->lightDir = render::normalize(dir); }
void ParticleSystem::setUpFunction(std::function<float3(float3)> fn) { impl_->upFn = std::move(fn); }
void ParticleSystem::setAltitudeFunction(std::function<float(float3)> fn) { impl_->altFn = std::move(fn); }
void ParticleSystem::setViewSpace(const mat4* toView) {
    impl_->haveSpace = toView != nullptr;
    if (toView) impl_->space = *toView;
}

void ParticleSystem::setTextureLoader(TextureLoader l) {
    impl_->loader = std::move(l);
    impl_->textures.clear();
    for (auto& e : impl_->effects) if (e.valid) impl_->build(e, errors_);
}

void ParticleSystem::setMeshLoader(MeshLoader l) {
    impl_->meshLoader = std::move(l);
    impl_->meshes.clear();
    impl_->meshByName.clear();
    for (auto& e : impl_->effects) if (e.valid) impl_->build(e, errors_);
}

int ParticleSystem::define(const std::string& name, const EffectDef& def) {
    auto& I = *impl_;
    int id;
    auto it = I.byName.find(name);
    if (it != I.byName.end()) {
        id = it->second;
        for (size_t i = I.particles.size(); i-- > 0;) if (I.particles[i].effect == uint16_t(id)) I.die(i, false);
        I.orphans.erase(std::remove_if(I.orphans.begin(), I.orphans.end(), [&](const Impl::Orphan& o) {
            if (o.effect != uint16_t(id)) return false;
            I.freeTrails.push_back(o.trail);
            return true;
        }), I.orphans.end());
        for (size_t i = 0; i < I.instances.size(); ++i)
            if (I.instances[i].used && I.instances[i].effect == id) I.freeInstance(i);
    } else {
        id = int(I.effects.size());
        I.effects.emplace_back();
        I.byName[name] = id;
    }
    auto& e = I.effects[size_t(id)];
    e.name = name;
    e.liveAppearance={};e.appearancePublication=nextLiveAppearancePublication();e.appearanceVersion=1;
    e.def = def;
    if (e.def.emitters.size() > size_t(kMaxEmitters)) e.def.emitters.resize(size_t(kMaxEmitters));
    e.valid = !def.emitters.empty() || !def.model.source.empty();
    I.build(e, errors_);
    return e.valid ? id : -1;
}

bool ParticleSystem::undefine(int id) {
    auto& I = *impl_;
    if (id < 0 || size_t(id) >= I.effects.size() || !I.effects[size_t(id)].valid) return false;
    for (size_t i = I.particles.size(); i-- > 0;) if (I.particles[i].effect == uint16_t(id)) I.die(i, false);
    I.orphans.erase(std::remove_if(I.orphans.begin(), I.orphans.end(), [&](const Impl::Orphan& o) {
        if (o.effect != uint16_t(id)) return false;
        I.freeTrails.push_back(o.trail);
        return true;
    }), I.orphans.end());
    for (size_t i = 0; i < I.instances.size(); ++i)
        if (I.instances[i].used && I.instances[i].effect == id) I.freeInstance(i);
    auto& e = I.effects[size_t(id)];
    auto it = I.byName.find(e.name);
    if (it != I.byName.end() && it->second == id) I.byName.erase(it);
    e.name.clear();
    e.valid = false;
    e.liveAppearance={};e.appearancePublication=0;e.appearanceVersion=1;
    e.def = EffectDef{};
    e.em.clear();
    e.em.shrink_to_fit();
    return true;
}

int ParticleSystem::effect(const std::string& name) {
    auto& I = *impl_;
    auto it = I.byName.find(name);
    if (it != I.byName.end()) return I.effects[size_t(it->second)].valid ? it->second : -1;
    const std::string path = "fx/" + name + ".json";
    EffectDef def;
    std::string text;
    bool ok = false;
    if (!reader_) errors_.push_back(path + ": no file reader");
    else if (!reader_(path, text)) errors_.push_back(path + ": file not found");
    else {
        try { ok = parseEffect(Json::parse(text), path, def, errors_,reader_); }
        catch (const std::exception& ex) { errors_.push_back(path + ": " + ex.what()); }
    }
    if (!ok) {   // remembered as invalid: not retried every event
        I.byName[name] = int(I.effects.size());
        I.effects.emplace_back();
        I.effects.back().name = name;
        return -1;
    }
    return define(name, def);
}

void ParticleSystem::reloadAll() {
    auto& I = *impl_;
    clear();
    I.effects.clear();
    I.byName.clear();
    I.textures.clear();
    if (I.dev) for (auto& batch : I.batches) {
        // Old shader graph variants can still be referenced by an in-flight
        // particle draw. The editor opt-in moves them to the GPU fence
        // lifetime service; gameplay clients keep their existing owner path.
        for (auto& p : batch.graphPipe) {
            if (!p.valid()) continue;
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,p);
            else { I.dev->destroyPipeline(p); p={}; }
        }
        if (batch.shader.valid()) {
            if (gpuRetirement_) gpuRetirement_->retire(*I.dev,batch.shader);
            else { I.dev->destroyShader(batch.shader); batch.shader={}; }
        }
    }
    I.batches.clear();
    I.meshes.clear();
    I.meshByName.clear();
}

namespace {
bool supportsLiveAppearance(const EffectDef& def) noexcept {
    if(!def.model.source.empty()||def.emitters.empty())return false;
    for(const auto& e:def.emitters)
        if(e.trail.enabled||e.light.enabled||!e.meshes.empty()||!e.shaderGraph.isNull()||
           e.hidden||(e.blend!=FxBlend::Alpha&&e.blend!=FxBlend::Additive&&
                       e.blend!=FxBlend::Premultiplied))return false;
    return true;
}
}
uint64_t ParticleSystem::nextLiveAppearancePublication() noexcept {
    if(liveAppearanceSerial_==std::numeric_limits<uint64_t>::max())return 0;
    return ++liveAppearanceSerial_;
}
std::optional<LiveFxTarget> ParticleSystem::liveAppearanceTarget(int id) const {
    const auto& I=*impl_;
    if(id<0||id>65535||size_t(id)>=I.effects.size())return {};
    const auto& e=I.effects[size_t(id)];
    if(!e.valid||!e.appearancePublication||!supportsLiveAppearance(e.def))return {};
    uint32_t count=0;
    for(const auto& p:I.particles)if(p.effect==id)++count;
    return LiveFxTarget{id,e.appearancePublication,e.appearanceVersion,e.liveAppearance,count,e.name};
}
std::vector<LiveFxTarget> ParticleSystem::liveAppearanceTargets(std::size_t limit) const {
    std::vector<LiveFxTarget> out;
    limit=std::min<std::size_t>(limit,24);
    const auto& I=*impl_;
    // Discover actual active CPU effect IDs; never load effects by name.
    for(const auto& p:I.particles) {
        auto it=std::find_if(out.begin(),out.end(),[&](const auto& t){return t.effect==p.effect;});
        if(it!=out.end()){++it->particles;continue;}
        if(out.size()>=limit||p.effect>=I.effects.size())continue;
        const auto& e=I.effects[p.effect];
        if(!e.valid||!e.appearancePublication||!supportsLiveAppearance(e.def))continue;
        out.push_back({int(p.effect),e.appearancePublication,e.appearanceVersion,e.liveAppearance,1,e.name});
    }
    return out;
}
bool ParticleSystem::publishLiveAppearance(int id,uint64_t publication,uint64_t version,
        const LiveFxAppearance& value) noexcept {
    auto& I=*impl_;
    if(!value.valid()||id<0||id>65535||size_t(id)>=I.effects.size())return false;
    auto& e=I.effects[size_t(id)];
    if(!e.valid||!publication||publication!=e.appearancePublication||
       version!=e.appearanceVersion||version==std::numeric_limits<uint64_t>::max()||
       !supportsLiveAppearance(e.def))return false;
    e.liveAppearance=value;++e.appearanceVersion;return true;
}

const EffectDef* ParticleSystem::def(int id) const {
    auto& I = *impl_;
    return id >= 0 && size_t(id) < I.effects.size() && I.effects[size_t(id)].valid ? &I.effects[size_t(id)].def : nullptr;
}

const std::string& ParticleSystem::effectName(int id) const {
    static const std::string none;
    auto& I = *impl_;
    return id >= 0 && size_t(id) < I.effects.size() ? I.effects[size_t(id)].name : none;
}

FxHandle ParticleSystem::play(const std::string& name, float3 pos, float3 dir, float scale, float4 tint) {
    int id = effect(name);
    return id < 0 ? FxHandle{} : play(id, pos, dir, scale, tint);
}

FxHandle ParticleSystem::play(int effect, float3 pos, float3 dir, float scale, float4 tint) {
    return playWithProgramParameters(effect,pos,dir,scale,tint,{});
}
FxHandle ParticleSystem::playWithProgramParameters(
    int effect,float3 pos,float3 dir,float scale,float4 tint,
    const std::array<float,8>& params) {
    for(float value:params)if(!spectra::program::number(value))return {};
    auto& I = *impl_;
    if (quality_ == FxQuality::Off || effect < 0 || size_t(effect) >= I.effects.size() || !I.effects[size_t(effect)].valid) return {};
    auto& e = I.effects[size_t(effect)];
    if (!e.looping && I.haveView) {   // one-shots out of sight are not worth a single particle
        float r = e.extent * scale;
        float4 c = I.viewProj * float4{pos.x, pos.y, pos.z, 1};
        float m = r * I.p11 * 1.2f;
        bool off = c.w < -r || c.x - m > c.w || c.x + m < -c.w || c.y - m > c.w || c.y + m < -c.w;
        if (off || render::length(pos - I.eye) > I.limits.cullDistance + r) { ++stats_.culled; return {}; }
    }
    int slot;
    if (!I.freeInstances.empty()) { slot = I.freeInstances.back(); I.freeInstances.pop_back(); }
    else if (I.instances.size() < size_t(kMaxInstances)) { slot = int(I.instances.size()); I.instances.emplace_back(); }
    else { ++stats_.dropped; return {}; }
    auto& in = I.instances[size_t(slot)];
    uint16_t gen = uint16_t(in.gen + 1 == 0 ? 1 : in.gen + 1);
    in = {};
    in.gen = gen;
    if(telemetryInstanceSerial_!=std::numeric_limits<uint64_t>::max())++telemetryInstanceSerial_;
    in.telemetrySerial=telemetryInstanceSerial_;
    in.used = true;
    in.effect = effect;
    in.pos = in.prev = pos;
    in.setDir(render::length(dir) > 1e-5f ? render::normalize(dir) : float3{0, 1, 0});
    in.scale = std::max(0.01f, scale);
    in.tint = tint;
    in.programParams = params; // before prewarm emits any particles
    bool prewarm = false;
    float warm = 0;
    for (size_t k = 0; k < e.def.emitters.size(); ++k) {
        const EmitterDef& d = e.def.emitters[k];
        in.delay[k] = d.delay.constant() ? d.delay.min : d.delay.at(0, I.rng.unit());
        if (d.prewarm && d.loop && d.duration > 0) { prewarm = true; warm = std::max(warm, d.duration); }
    }
    const FxHandle h{(uint32_t(gen) << 16) | uint32_t(slot + 1)};
    if (prewarm) {   // run one loop up front (coarser steps on weak devices)
        const float step = quality_ <= FxQuality::Low ? 0.125f : 1.0f / 15.0f;
        const float spawn = I.limits.spawnScale;
        for (float t = 0; t < warm; t += step) {
            I.emitInstance(size_t(slot), step, spawn, stats_.dropped);
            for (size_t i = 0; i < I.particles.size();) {
                if (I.particles[i].owner != h.id) { ++i; continue; }
                bool removed;
                I.stepParticle(i, step, removed);
                if (!removed) ++i;
            }
        }
        for (auto& d : I.instances[size_t(slot)].delay) d = 0;   // already running
    }
    return h;
}

namespace {
template <class I> auto* findInstance(I& impl, FxHandle h) {
    using T = std::remove_reference_t<decltype(impl.instances[0])>;
    if (!h.valid()) return static_cast<T*>(nullptr);
    size_t slot = (h.id & 0xffff) - 1;
    if (slot >= impl.instances.size()) return static_cast<T*>(nullptr);
    auto& in = impl.instances[slot];
    return in.used && in.gen == uint16_t(h.id >> 16) ? &in : static_cast<T*>(nullptr);
}
} // namespace

bool ParticleSystem::setProgramParameter(FxHandle h, uint32_t slot, float value,
                                         bool affectExisting) {
    if(slot>=8 || !spectra::program::number(value))return false;
    auto& I=*impl_;
    auto* in=findInstance(I,h);
    // A one-shot may finish emitting while its particles continue living.
    // In that case update surviving owned particles, but never reuse an
    // obsolete handle as a future-birth instance.
    if(!in && !affectExisting)return false;
    bool changed=false;
    if(in) {
        in->programParams[slot]=value;
        changed=true;
    }
    if(affectExisting)
        for(auto& p:I.particles)
            if(p.owner==h.id) {
                p.programParams[slot]=value;
                changed=true;
            }
    return changed;
}
void ParticleSystem::modelInstances(std::vector<ModelInstance>& out) const {
    out.clear();
    for (size_t slot=0; slot<impl_->instances.size(); ++slot) {
        const auto& instance = impl_->instances[slot];
        if (!instance.used || instance.stopped || !instance.emitting) continue;
        const auto& model = impl_->effects[size_t(instance.effect)].def.model;
        if (model.source.empty() || (!model.loop && instance.time >= model.duration)) continue;
        auto world = render::mat4::translate(instance.pos);
        const float3 axes[] = {{1,0,0},{0,1,0},{0,0,1}};
        for (int col=0; col<3; ++col) {
            const auto axis = upRotate(instance.dir,axes[col]) * instance.scale;
            world.at(0,col) = axis.x; world.at(1,col) = axis.y; world.at(2,col) = axis.z;
        }
        if (impl_->haveSpace) world = impl_->space * world;
        out.push_back({{(uint32_t(instance.gen)<<16)|uint32_t(slot+1)},instance.effect,
            world,instance.time,instance.tint});
    }
}

void ParticleSystem::move(FxHandle h, float3 pos) { if (auto* in = findInstance(*impl_, h); in && !in->finishing) in->pos = pos; }
void ParticleSystem::move(FxHandle h, float3 pos, float3 dir) {
    if (auto* in = findInstance(*impl_, h); in && !in->finishing) { in->pos = pos; if (render::length(dir) > 1e-5f) in->setDir(render::normalize(dir)); }
}
void ParticleSystem::finish(FxHandle h, float3 position) {
    if (auto* in = findInstance(*impl_, h); in && in->emitting && !in->stopped && !in->finishing) {
        in->pos = position;
        in->finishing = true;
    }
}
void ParticleSystem::stop(FxHandle h) { if (auto* in = findInstance(*impl_, h)) in->stopped = true; }
void ParticleSystem::kill(FxHandle h) {
    auto& I = *impl_;
    if (auto* in = findInstance(I, h)) {
        in->emitting = false;
        for (size_t i = I.particles.size(); i-- > 0;) if (I.particles[i].owner == h.id) I.die(i, false);
        I.freeInstance((h.id & 0xffff) - 1);
    }
}
ParticleSystem::InstanceTelemetry ParticleSystem::instanceTelemetry(FxHandle h) const {
    if(!impl_)return {};
    const auto* in=findInstance(*impl_,h);
    if(!in||!in->telemetrySerial||in->telemetrySerial==std::numeric_limits<uint64_t>::max())return {};
    return {in->telemetrySerial,in->effect,in->live,in->emitting&&!in->stopped,in->time};
}
bool ParticleSystem::alive(FxHandle h) const {
    return findInstance(*impl_, h) != nullptr;
}
bool ParticleSystem::playing(FxHandle h) const {
    const auto* in = findInstance(*impl_, h);
    return in && in->emitting && !in->stopped;
}
void ParticleSystem::emitManual(FxHandle h) {
    auto& I = *impl_;
    if (!findInstance(I, h)) return;
    for (const auto& p : I.particles) if (p.owner == h.id) I.queueSub(p, FxSubEvent::Manual, p.pos);
}

bool ParticleSystem::importLiveParticles(
    int effect,const std::vector<FxImportedParticle>& input) {
    auto& I=*impl_;
    if(effect<0 || size_t(effect)>=I.effects.size() ||
       !I.effects[size_t(effect)].valid ||
       I.effects[size_t(effect)].def.emitters.size()!=1 ||
       I.effects[size_t(effect)].em.empty())return false;
    if(input.size()>size_t(I.limits.maxParticles) ||
       I.particles.size()>size_t(I.limits.maxParticles)-input.size())
        return false;
    // Strictly restrict imported checkpoint particles to the simple GPU
    // emitter subset. No trailing instance, sub-emitter, ribbons or geometry
    // ownership may be created implicitly.
    const auto& emitter=I.effects[size_t(effect)].def.emitters[0];
    if(emitter.trail.enabled || emitter.collision.enabled ||
       emitter.trigger.enabled || !emitter.subEmitters.empty() ||
       !emitter.meshes.empty() || !emitter.sprites.empty() ||
       emitter.localSpace || emitter.ringBuffer)return false;
    const auto valid=[](float v) {
        return std::isfinite(v) && std::abs(v)<=1.0e7f;
    };
    const auto valid3=[&](float3 v) {
        return valid(v.x)&&valid(v.y)&&valid(v.z);
    };
    const auto valid4=[&](float4 v) {
        return valid(v.x)&&valid(v.y)&&valid(v.z)&&valid(v.w);
    };
    std::vector<Impl::Particle> staged;
    staged.reserve(input.size());
    for(const auto& src:input) {
        if(!valid3(src.pos) || !valid3(src.vel) ||
           !valid4(src.tint) || src.age<0 || !valid(src.age) ||
           !valid(src.lifetime) || src.lifetime<=0.0f ||
           src.age>=src.lifetime || !valid(src.size) || src.size<0)
            return false;
        for(float v:src.programParams)if(!valid(v))return false;
        for(float v:src.customAttributes)if(!valid(v))return false;
        Impl::Particle p{};
        p.pos=src.pos;
        p.vel=p.vtot=src.vel;
        p.age=src.age;
        p.invLife=1.0f/src.lifetime;
        p.size=src.size;
        p.tint=src.tint;
        p.programParams=src.programParams;
        p.customAttributes=src.customAttributes;
        p.scale=p.nsize=p.aspect=p.depthK=p.grav=1.0f;
        p.effect=uint16_t(effect);
        p.emitter=0;
        p.batch=I.effects[size_t(effect)].em[0].batch;
        p.owner=0; // no emitter instance is revived or allowed to emit
        p.trail=-1;
        p.dir0={0,1,0};
        staged.push_back(p);
    }
    // No changes to the CPU pool occur before all input has validated.
    I.particles.reserve(I.particles.size()+staged.size());
    for(auto& particle:staged) {
        particle.uid=++I.nextUid;
        I.particles.push_back(std::move(particle));
    }
    return true;
}

void ParticleSystem::snapshot(std::vector<FxParticleInfo>& out) const {
    const auto& I = *impl_;
    out.clear();
    for (const auto& p : I.particles)
        out.push_back({p.pos, p.vtot, I.sizeNow(p, I.lifeT(p)), p.age, 1.0f / p.invLife, p.rot, I.colorNow(p), int(p.effect), int(p.emitter)});
}

void ParticleSystem::clear() {
    auto& I = *impl_;
    // New match / replay reset must invalidate outstanding appearance IDs.
    for(auto& e:I.effects){e.liveAppearance={};e.appearancePublication=e.valid?nextLiveAppearancePublication():0;e.appearanceVersion=1;}
    I.particles.clear();
    I.trails.clear();
    I.freeTrails.clear();
    I.orphans.clear();
    I.children.clear();
    I.pending.clear();
    I.freeInstances.clear();
    for (size_t i = 0; i < I.instances.size(); ++i) { I.instances[i].used = false; I.freeInstances.push_back(int(i)); }
}

void ParticleSystem::resetDeterministicSeed(uint32_t seed) {
    clear();
    auto& I=*impl_;
    I.rng.s=seed==0?0x9E3779B9u:seed; // xorshift32 zero state is absorbing
    I.nextUid=0;
}

void ParticleSystem::setView(const SpectraFxView& view) {
    if(!view.valid()) return;
    auto& I = *impl_;
    I.haveView = true;
    I.viewProj = view.viewProj;
    I.eye = view.eye;
    float3 f = render::normalize(view.forward);
    // Take camera up from the supplied view. A world-Y assumption breaks
    // rolled/cinematic cameras and degenerates at a straight-down view.
    float3 worldUp = view.up;
    if (I.haveSpace) { // particles live in their own space: the camera into it, the projection from it
        const mat4 inv = I.space.inverse();
        I.viewProj = view.viewProj * I.space;
        I.eye = inv.transformPoint(I.eye);
        f = render::normalize(inv.transformDir(f));
        worldUp = render::normalize(inv.transformDir(worldUp));
    }
    I.right = render::normalize(render::cross(f, worldUp));
    I.up = render::cross(I.right, f);
    // Screen-size budgets and culling use clip-space scale, including ortho zoom.
    I.p11 = view.projectionYScale;
    I.fbW = std::max(1, view.width);
    I.fbH = std::max(1, view.height);
    I.aspect = float(I.fbW) / float(I.fbH);
}

void ParticleSystem::update(float dt) {
    auto& I = *impl_;
    I.sceneCollisionStats={};
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (I.haveView) {   // camera velocity ("cameraStretch")
        if (I.haveLastEye && dt > 0) I.camVel = (I.eye - I.lastEye) * (1.0f / dt);
        I.lastEye = I.eye;
        I.haveLastEye = true;
    }
    const float spawn = I.limits.spawnScale;
    for (size_t slot = 0; slot < I.instances.size(); ++slot) I.emitInstance(slot, dt, spawn, stats_.dropped);
    I.clock += dt;
    for (size_t i = 0; i < I.particles.size();) {
        bool removed;
        I.stepParticle(i, dt, removed);
        if (!removed) ++i;
    }
    // trails of dead particles fade out on their own
    for (size_t k = 0; k < I.orphans.size();) {
        auto& tr = I.trails[size_t(I.orphans[k].trail)];
        while (tr.count > 0 && I.clock - tr.timeAt(tr.count - 1) > tr.time) --tr.count;
        if (tr.count < 2) { I.freeTrails.push_back(I.orphans[k].trail); I.orphans[k] = I.orphans.back(); I.orphans.pop_back(); }
        else ++k;
    }
    // sub-emitters queued this frame (birth / death / collision / trigger / manual): played as effects of their own
    if (!I.pending.empty()) {
        auto subs = std::move(I.pending);
        I.pending.clear();
        for (auto& sp : subs) {
            int id = I.effects[sp.effect].em[sp.emitter].subIds[sp.sub];
            if (id == -2) {
                const std::string name = I.effects[sp.effect].def.emitters[sp.emitter].subEmitters[sp.sub].effect;
                id = effect(name);   // may grow the effect list: no references kept across this call
                I.effects[sp.effect].em[sp.emitter].subIds[sp.sub] = id;
            }
            if (id < 0) continue;
            FxHandle h = play(id, sp.pos, sp.dir, sp.scale, sp.tint);
            if (auto* in = I.inst(h.id)) {
                in->depth = sp.depth;
                in->sizeMul = sp.sizeMul;
                in->rotAdd = sp.rotAdd;
                in->lifeMul = sp.lifeMul;
                const float end = I.effects[size_t(id)].emitEnd;
                if (sp.timeScale > 0 && end > 0 && std::isfinite(end)) in->timeScale = std::clamp(end / sp.timeScale, 0.1f, 20.0f);
            }
            if (sp.uid && h.valid()) I.children[sp.uid] = h;
        }
    }
    stats_.particles = int(I.particles.size());
    int live = 0;
    for (auto& in : I.instances) live += in.used ? 1 : 0;
    stats_.instances = live;
    if(telemetryUpdateSerial_!=std::numeric_limits<uint64_t>::max())++telemetryUpdateSerial_;
}

} // namespace aiverse::fx
