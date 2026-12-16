#include "Renderer3D.h"
#include "Renderer3DMotionShaders.h"
#include "Renderer3DReactiveShaders.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupReactiveReadback.h"
#endif
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace aiverse::render {

// Current-pose coverage is independent of previous transforms and RGBA16F
// velocity support. In particular, it must still run after a camera cut,
// initial frame, or viewport resize, provided the scene depth is readable.
void Renderer3D::renderCurrentFrameReactiveMask(
    PostProcess& post, ObjectMotionHistory& history,
    gfx::TextureHandle sceneDepth, int w, int h) {
    if (!dev_ || !sceneDepth.valid()) return;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    std::uint32_t markupWaterDraws=0;
#endif
    struct MotionU { float current[16], previous[16], params[4]; };
    // Conservative translucent coverage: surfaces whose true motion
    // cannot be reconstructed suppress blur locally via a reactive mask.
    // No previous-pose approximation, no readback, no ECS state changes.
    auto reactiveEligible = [&](const ModelItem& it) {
        if (!it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            it.indexCount == 0 || !it.rigid || it.joints >= 0 ||
            it.baked || it.morph >= 0 || it.model->geometry ||
            it.mat->shaderGraph || it.materialRole == 1 ||
            it.shadowRole == 2) return false;
        const bool translucent = it.tint.w < 0.99f ||
            it.mat->transparent || alphaBlended(it.mat->alpha) ||
            (it.flags & kDrawTransparent) != 0;
        // Fade parts are skipped by the velocity overlay until their
        // coverage is reproduced. Mark only actual dithered fragments
        // reactive so these LOD boundaries cannot smear the background.
        const bool fade = (it.lodThreshold < 1.0f || it.lodInvert) &&
            it.mat->alpha == AlphaMode::Opaque;
        // Alpha-mask silhouettes (foliage/grilles) require precise material
        // texture cutout; dissolving objects require object-space noise.
        const bool cutout = it.mat->alpha == AlphaMode::Mask;
        const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
            (it.flags & kDrawActorReveal);
        return translucent || fade || cutout || it.dissolve > 0.0f || reveal;
    };
    auto reactiveAnimatedEligible = [&](const ModelItem& it) {
        if (!it.inView || !it.model || !it.prim || !it.mat ||
            !it.model->vb.valid() || !it.model->ib.valid() ||
            !it.indexCount || it.model->geometry ||
            it.materialRole == 1 || it.shadowRole == 2 ||
            it.mat->shaderGraph) return false;
        const bool deform = it.joints >= 0 || it.baked ||
            (it.prim->morphTargets > 0 && it.model->morphTex.valid());
        const bool translucent = it.tint.w < 0.99f ||
            it.mat->transparent || alphaBlended(it.mat->alpha) ||
            (it.flags & kDrawTransparent) != 0;
        // Current-pose reactive silhouettes also protect animated LOD
        // fades and dissolving characters. LOD dither is reproduced in
        // the reactive shader; dissolve is conservative for animated
        // vertex deformation (the exact noise lives in ModelShaders).
        const bool fade = (it.lodThreshold < 1.0f || it.lodInvert) &&
            it.mat->alpha == AlphaMode::Opaque;
        const bool dissolve = it.dissolve > 0.0f && it.dissolve < 1.0f;
        const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
            (it.flags & kDrawActorReveal);
        const bool cutout = it.mat->alpha == AlphaMode::Mask;
        return deform && (translucent || fade || dissolve || reveal || cutout) &&
            (!it.baked || it.model->baked.tex.valid());
    };
    // Water sheets and other immediate MeshVertex draws use DrawItem
    // rather than ModelItem. Their opacity is part of DrawItem::color;
    // the reactive pass reuses those same GPU buffers and transforms.
    const auto meshReactiveEligible = [this](const DrawItem& item) {
        if(!item.mesh || !item.mesh->vb.valid() || !item.mesh->ib.valid() ||
           !item.mesh->indexCount || !(item.color.w>0.001f && item.color.w<0.99f))
            return false;
        if(!(item.flags&kDrawWaterSurface))return true;
        if(!item.waterFlow.validForReplay())return false;
        if(item.waterIndexCount &&
           (item.waterFirstIndex>item.mesh->indexCount ||
            item.waterIndexCount>item.mesh->indexCount-item.waterFirstIndex))return false;
        return !nereidRangeCullingEnabled_ ||
            nereidRangeVisible(item.waterBounds,item.model,viewProj_,clipDepthZeroToOne());
    };
    bool meshReactiveNeeded = false;
    for (const auto& item : items_)
        meshReactiveNeeded |= meshReactiveEligible(item);
    bool rigidReactiveNeeded = false, animatedReactiveNeeded = false;
    bool cutoutReactiveNeeded = false, simpleRigidReactiveNeeded = false;
    bool animatedBakedNeeded = false, animatedSkinNeeded = false;
    for (const auto& it : modelItems_) {
        const bool rigid = reactiveEligible(it);
        rigidReactiveNeeded |= rigid;
        const bool detailed = rigid &&
            (it.mat->alpha == AlphaMode::Mask || it.dissolve > 0.0f ||
             (geometryMainView_ && actorReveal.w > 0.0f &&
              (it.flags & kDrawActorReveal)));
        cutoutReactiveNeeded |= detailed;
        simpleRigidReactiveNeeded |= rigid && !detailed;
        const bool animated = reactiveAnimatedEligible(it);
        animatedReactiveNeeded |= animated;
        if (animated) {
            animatedBakedNeeded |= it.baked;
            animatedSkinNeeded |= !it.baked;
        }
    }
    const bool reactiveNeeded = rigidReactiveNeeded ||
        animatedReactiveNeeded || meshReactiveNeeded ||
        !motionReactiveDraws_.empty();
    // A reactive-only first frame/cut needs its own private scratch
    // depth even when no RGBA16F velocity target can be prepared.
    if (reactiveNeeded && !history.depth.valid()) {
        gfx::TextureDesc scratch{};
        scratch.width = w; scratch.height = h;
        scratch.renderTarget = true;
        scratch.format = gfx::PixelFormat::Depth;
        scratch.filter = gfx::Filter::Nearest;
        scratch.label = "prisma reactive scratch depth";
        history.depth = dev_->createTexture(scratch);
    }
    if (reactiveNeeded && !history.reactive.valid()) {
        gfx::TextureDesc target;
        target.width = w; target.height = h;
        target.renderTarget = true;
        target.format = gfx::PixelFormat::RGBA8;
        target.filter = gfx::Filter::Nearest;
        target.label = "prisma motion reactive mask";
        history.reactive = dev_->createTexture(target);
    }
    if ((rigidReactiveNeeded || meshReactiveNeeded) && !objectMotionReactiveShader_.valid()) {
        gfx::ShaderDesc shader;
        shader.glslVertex = reactive_shaders::kVS;
        shader.glslFragment = reactive_shaders::kFS;
        shader.msl = reactive_shaders::kMSL;
        shader.textureSlots = 1;
        shader.uniformSlots = 1;
        shader.label = "prisma motion reactive coverage";
        objectMotionReactiveShader_ = dev_->createShader(shader);
        if (objectMotionReactiveShader_.valid()) {
            gfx::PipelineDesc pipeline;
            pipeline.shader = objectMotionReactiveShader_;
            pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
            pipeline.attrCount = 1;
            pipeline.stride = sizeof(ModelVertex);
            pipeline.indexType = gfx::IndexType::UInt32;
            pipeline.cull = gfx::CullMode::Back;
            pipeline.depthTest = false;
            pipeline.depthWrite = false;
            pipeline.colorFormat = gfx::PixelFormat::RGBA8;
            pipeline.label = "prisma motion reactive coverage";
            objectMotionReactivePipeline_ = dev_->createPipeline(pipeline);
        }
    }
    // Dedicated rigid pass recreates the SAME material alpha cutout and
    // object-space dissolve discard as normal ModelShaders. The simpler
    // untextured shader remains for water and ordinary blended materials.
    if (cutoutReactiveNeeded && !objectMotionReactiveCutoutShader_.valid()) {
        gfx::ShaderDesc shader{};
        shader.glslVertex = reactive_shaders::kCutoutVS;
        shader.glslFragment = reactive_shaders::kCutoutFS;
        shader.msl = reactive_shaders::kCutoutMSL;
        shader.textureSlots = 2; // TEX0 scene depth, TEX1 model base alpha
        shader.uniformSlots = 1;
        shader.label = "prisma rigid alpha/dissolve reactive coverage";
        objectMotionReactiveCutoutShader_ = dev_->createShader(shader);
        if (objectMotionReactiveCutoutShader_.valid()) {
            gfx::PipelineDesc pd{};
            pd.shader = objectMotionReactiveCutoutShader_;
            pd.attrs[0] = {0,gfx::VertexFormat::Float3,0};
            pd.attrs[1] = {2,gfx::VertexFormat::Float2,
                           uint32_t(offsetof(ModelVertex,uv))};
            pd.attrs[2] = {4,gfx::VertexFormat::UByte4N,
                           uint32_t(offsetof(ModelVertex,color))};
            pd.attrCount = 3;
            pd.stride = sizeof(ModelVertex);
            pd.indexType = gfx::IndexType::UInt32;
            pd.cull = gfx::CullMode::None; // alpha-cutout foliage may be two-sided
            pd.depthTest = false; pd.depthWrite = false;
            pd.blend = gfx::BlendMode::Screen;
            pd.colorFormat = gfx::PixelFormat::RGBA8;
            pd.label = shader.label;
            objectMotionReactiveCutoutPipeline_ = dev_->createPipeline(pd);
        }
    }
    if (meshReactiveNeeded && !objectMotionReactiveMeshPipeline_.valid() &&
        objectMotionReactiveShader_.valid()) {
        gfx::PipelineDesc pipeline;
        pipeline.shader = objectMotionReactiveShader_;
        pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
        pipeline.attrCount = 1;
        pipeline.stride = sizeof(MeshVertex);
        pipeline.indexType = gfx::IndexType::UInt32;
        pipeline.cull = gfx::CullMode::None; // water sheets are two-sided
        pipeline.depthTest = false;
        pipeline.depthWrite = false;
        pipeline.blend = gfx::BlendMode::Screen;
        pipeline.colorFormat = gfx::PixelFormat::RGBA8;
        pipeline.label = "prisma mesh water reactive coverage";
        objectMotionReactiveMeshPipeline_ = dev_->createPipeline(pipeline);
    }
    // Deformable translucent models use the same GPU current-pose
    // vertex deformation as their motion shaders, but a coverage-only
    // fragment. The Metal fragment is swapped at shader creation time.
    auto prepareAnimatedReactive = [&](bool baked) {
        auto& shaderHandle = baked ? objectMotionReactiveBakedShader_
                                   : objectMotionReactiveSkinShader_;
        auto& pipelineHandle = baked ? objectMotionReactiveBakedPipeline_
                                     : objectMotionReactiveSkinPipeline_;
        if (shaderHandle.valid()) return;
        const char* vertex = baked ? motion_shaders::kBakedVS :
                                       motion_shaders::kDeformedVS;
        const char* vertexMsl = baked ? motion_shaders::kBakedMSL :
                                          motion_shaders::kDeformedMSL;
        const std::string glsl = reactive_shaders::animatedVertexGlsl(vertex,baked);
        const std::string msl = reactive_shaders::animatedMsl(vertexMsl,baked);
        if (glsl.empty() || (dev_->info().backend==gfx::Backend::Metal && msl.empty())) return; // validate active backend
        gfx::ShaderDesc shader;
        shader.glslVertex = glsl.c_str();
        shader.glslFragment = reactive_shaders::kAnimatedFS;
        shader.msl = msl.c_str();
        shader.textureSlots = 9; // scene depth 0 + morph atlas 8 / baked 7
        shader.uniformSlots = 6;
        shader.label = baked ? "prisma animated baked reactive" :
                               "prisma animated skin reactive";
        shaderHandle = dev_->createShader(shader);
        if (!shaderHandle.valid()) return;
        gfx::PipelineDesc pipeline;
        pipeline.shader = shaderHandle;
        pipeline.attrs[0] = {0,gfx::VertexFormat::Float3,0};
        pipeline.attrs[1] = {2,gfx::VertexFormat::Float2,
                             uint32_t(offsetof(ModelVertex,uv))};
        pipeline.attrs[2] = {4,gfx::VertexFormat::UByte4N,
                             uint32_t(offsetof(ModelVertex,color))};
        pipeline.attrs[3] = {5,gfx::VertexFormat::UByte4,
                             uint32_t(offsetof(ModelVertex,joints))};
        pipeline.attrs[4] = {6,gfx::VertexFormat::UByte4N,
                             uint32_t(offsetof(ModelVertex,weights))};
        pipeline.attrCount = 5;
        pipeline.stride = sizeof(ModelVertex);
        pipeline.indexType = gfx::IndexType::UInt32;
        pipeline.cull = gfx::CullMode::Back;
        pipeline.depthTest = false;
        pipeline.depthWrite = false;
        pipeline.blend = gfx::BlendMode::Screen;
        pipeline.colorFormat = gfx::PixelFormat::RGBA8;
        pipeline.label = shader.label;
        pipelineHandle = dev_->createPipeline(pipeline);
    };
    if (animatedReactiveNeeded) {
        if (animatedBakedNeeded) prepareAnimatedReactive(true);
        if (animatedSkinNeeded) prepareAnimatedReactive(false);
    }
    // Check the pipeline for the ACTUAL provider type. A failed cutout
    // shader must not publish an empty mask merely because the simple
    // water/blend pipeline happened to be prepared.
    const bool anyReactiveProviderReady =
        (simpleRigidReactiveNeeded && objectMotionReactivePipeline_.valid()) ||
        (cutoutReactiveNeeded && objectMotionReactiveCutoutPipeline_.valid()) ||
        (animatedSkinNeeded && objectMotionReactiveSkinPipeline_.valid()) ||
        (animatedBakedNeeded && objectMotionReactiveBakedPipeline_.valid()) ||
        (meshReactiveNeeded && objectMotionReactiveMeshPipeline_.valid()) ||
        !motionReactiveDraws_.empty();
    if (reactiveNeeded && history.reactive.valid() &&
        history.depth.valid() && sceneDepth.valid() && anyReactiveProviderReady) {
        struct ReactiveUniforms {
            float mvp[16], params[4], lod[4];
        };
        static_assert(sizeof(ReactiveUniforms) == 96);
        struct ReactiveCutoutUniforms {
            float mvp[16], params[4], lod[4], uv0[4], uv1[4], maskInfo[4];
            float world[16], reveal[4], revealAxis[4];
        };
        static_assert(sizeof(ReactiveCutoutUniforms) == 240);
        // U1 for the current animated draw; U0 and U3/U4/U5 remain the
        // existing skin/morph/baked deformation ABI. No CPU mesh readback.
        struct ReactiveAnimatedU1 {
            float lod[4], uv0[4], uv1[4], maskInfo[4];
            float world[16], reveal[4], revealAxis[4];
        };
        static_assert(sizeof(ReactiveAnimatedU1) == 160);
        const auto putActorReveal = [&](const ModelItem& it,
                float* world, float* reveal, float* axis) {
            std::memcpy(world,it.world.m,sizeof it.world.m);
            if (!(geometryMainView_ && actorReveal.w > 0.0f &&
                  (it.flags & kDrawActorReveal))) return;
            reveal[0]=actorReveal.x;reveal[1]=actorReveal.y;
            reveal[2]=actorReveal.z;reveal[3]=actorReveal.w;
            const float3 centre{actorReveal.x,actorReveal.y,actorReveal.z};
            const float3 direction=normalize(cam_.ortho ?
                cam_.eye()-cam_.target : cam_.eye()-centre);
            axis[0]=direction.x;axis[1]=direction.y;axis[2]=direction.z;
            axis[3]=cam_.ortho ? 0.0f :
                1.0f/std::max(0.01f,length(cam_.eye()-centre));
        };
        struct ReactiveMorphU {
            float currentW[8] = {}, previousW[8] = {};
            float info[4] = {}, info2[4] = {};
        };
        gfx::PassDesc maskPass;
        maskPass.colorTarget = history.reactive;
        maskPass.depthTarget = history.depth;
        maskPass.clearColor[0] = maskPass.clearColor[1] =
            maskPass.clearColor[2] = maskPass.clearColor[3] = 0.0f;
        maskPass.clearColorEnabled = true;
        maskPass.clearDepthEnabled = true;
        dev_->beginPass(maskPass);
        dev_->setViewport({0,0,w,h});
        dev_->setTexture(0,sceneDepth);
        for (const auto& it : modelItems_) {
            if (!reactiveEligible(it)) continue;
            const bool cutout = it.mat->alpha == AlphaMode::Mask;
            const bool dissolve = it.dissolve > 0.0f;
            const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
                (it.flags & kDrawActorReveal);
            const bool detailed = cutout || dissolve || reveal;
            const auto pipeline = detailed ? objectMotionReactiveCutoutPipeline_ :
                                             objectMotionReactivePipeline_;
            if (!pipeline.valid()) { ++objectMotionStats_.rejected; continue; }
            dev_->setPipeline(pipeline);
            const mat4 mvp = viewProj_ * it.world;
            const bool fade = it.lodThreshold < 1.0f || it.lodInvert;
            if (fade) ++objectMotionStats_.lodReactiveDraws;
            if (detailed) {
                ReactiveCutoutUniforms u{};
                std::memcpy(u.mvp,mvp.m,sizeof u.mvp);
                u.params[0] = float(w); u.params[1] = float(h);
                u.params[2] = 1.0f;
                u.lod[0] = it.lodThreshold;
                u.lod[1] = it.lodInvert ? 1.0f : 0.0f;
                u.lod[2] = fade ? 1.0f : 0.0f;
                u.uv0[0] = it.mat->uvOffset.x;
                u.uv0[1] = it.mat->uvOffset.y;
                u.uv0[2] = it.mat->uvScale.x;
                u.uv0[3] = it.mat->uvScale.y;
                u.uv1[0] = it.mat->uvRotation;
                u.maskInfo[0] = it.mat->baseColor.w;
                // TeamMode::BaseAlpha / VertexAlpha override base.a in
                // ModelShaders; a vertex color alpha must NOT be multiplied
                // a second time for their ALPHAMASK discard decision.
                const bool overrideAlpha = it.mat->team == TeamMode::BaseAlpha ||
                                           it.mat->team == TeamMode::VertexAlpha;
                u.maskInfo[1] = it.mat->vertexColors &&
                    !it.mat->vertexOcclusion && !overrideAlpha ? 1.0f : 0.0f;
                u.maskInfo[2] = cutout ? it.mat->alphaCutoff : -1.0f;
                u.maskInfo[3] = dissolve ? std::clamp(it.dissolve,0.0f,1.0f) : 0.0f;
                putActorReveal(it,u.world,u.reveal,u.revealAxis);
                if (reveal) ++objectMotionStats_.actorRevealReactiveDraws;
                gfx::TextureHandle base = white_;
                // BaseAlpha explicitly ignores the source texture's alpha
                // in the normal material shader (only its team tint uses it).
                if (it.mat->team != TeamMode::BaseAlpha &&
                    it.mat->baseTex >= 0 &&
                    size_t(it.mat->baseTex) < it.model->images.size()) {
                    const auto t=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                    if (t.valid()) base=t;
                }
                dev_->setUniforms(0,&u,sizeof u);
                dev_->setTexture(1,base);
                ++objectMotionStats_.cutoutReactiveDraws;
                if (dissolve) ++objectMotionStats_.dissolveReactiveDraws;
            } else {
                ReactiveUniforms u{};
                std::memcpy(u.mvp,mvp.m,sizeof u.mvp);
                u.params[0] = float(w); u.params[1] = float(h);
                u.params[2] = 1.0f; // conservative coverage, not alpha parity
                u.lod[0] = it.lodThreshold;
                u.lod[1] = it.lodInvert ? 1.0f : 0.0f;
                u.lod[2] = fade ? 1.0f : 0.0f;
                dev_->setUniforms(0,&u,sizeof u);
            }
            dev_->setVertexBuffer(it.model->vb);
            dev_->setIndexBuffer(it.model->ib);
            dev_->drawIndexed(it.indexCount,
                it.firstIndex + it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex));
            ++objectMotionStats_.reactiveDraws;
        }

        // Actual water/transparent immediate mesh submissions. This
        // includes unit TerrainRenderer water surfaces, which queue
        // Renderer3D::drawMesh(water_, ..., waterColor) before render.
        // We reuse exactly the submitted mesh GPU geometry and matrix.
        if (objectMotionReactiveMeshPipeline_.valid()) {
            dev_->setPipeline(objectMotionReactiveMeshPipeline_);
            dev_->setTexture(0,sceneDepth);
            for (const DrawItem& item : items_) {
                if (!meshReactiveEligible(item)) continue;
                ReactiveUniforms uniforms{};
                const mat4 mvp = viewProj_ * item.model;
                std::memcpy(uniforms.mvp,mvp.m,sizeof uniforms.mvp);
                uniforms.params[0] = float(w);
                uniforms.params[1] = float(h);
                uniforms.params[2] = std::clamp(item.color.w,0.0f,1.0f);
                dev_->setUniforms(0,&uniforms,sizeof uniforms);
                dev_->setVertexBuffer(item.mesh->vb);
                dev_->setIndexBuffer(item.mesh->ib);
                // A tiled NEREID mesh shares its VB/IB. Replaying the full
                // mesh for every range would multiply coverage and work.
                const bool ranged=(item.flags&kDrawWaterSurface)&&item.waterIndexCount;
                dev_->drawIndexed(ranged?item.waterIndexCount:item.mesh->indexCount,
                                  ranged?item.waterFirstIndex:0);
                ++objectMotionStats_.reactiveMeshDraws;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
                if(markupReactiveRequest_.valid()&&(item.flags&kDrawWaterSurface))++markupWaterDraws;
#endif
            }
        }
        // Animated translucent current-pose silhouettes. We intentionally
        // use the current pose for both vertex parameters: the fragment
        // writes coverage, NOT velocity. Thus this works without an ID.
        for (const auto& it : modelItems_) {
            if (!reactiveAnimatedEligible(it)) continue;
            const bool baked = it.baked;
            const auto pipeline = baked ? objectMotionReactiveBakedPipeline_
                                         : objectMotionReactiveSkinPipeline_;
            if (!pipeline.valid()) continue;
            const bool morph = it.prim->morphTargets > 0 &&
                               it.model->morphTex.valid();
            const bool skin = it.joints >= 0;
            if (skin &&
                (it.joints < 0 ||
                 size_t(it.joints) + size_t(kMaxPaletteJoints) * 12 >
                     jointData_.size())) {
                ++objectMotionStats_.rejected;
                continue;
            }
            if (morph && it.morph >= 0 &&
                size_t(it.morph) + size_t(kMaxMorphTargets) >
                    morphData_.size()) {
                ++objectMotionStats_.rejected;
                continue;
            }
            MotionU position{};
            const mat4 mvp = viewProj_ * it.world;
            std::memcpy(position.current,mvp.m,sizeof position.current);
            std::memcpy(position.previous,mvp.m,sizeof position.previous);
            position.params[0] = float(w);
            position.params[1] = float(h);
            position.params[2] = baked ? (morph ? 1.0f : 0.0f) :
                                         (skin ? 1.0f : 0.0f);
            position.params[3] = !baked && morph ? 1.0f : 0.0f;

            ReactiveMorphU mo{};
            if (morph) {
                if (it.morph >= 0) {
                    std::memcpy(mo.currentW,morphData_.data()+it.morph,
                                sizeof mo.currentW);
                    std::memcpy(mo.previousW,mo.currentW,sizeof mo.previousW);
                }
                mo.info[0] = float(it.prim->morphTexel);
                mo.info[1] = float(it.prim->firstVertex);
                mo.info[2] = float(it.prim->vertexCount);
                mo.info[3] = float(it.prim->morphTargets);
                mo.info2[0] = float(it.model->morphTexWidth);
            }

            dev_->setPipeline(pipeline);
            dev_->setUniforms(0,&position,sizeof position);
            const bool fade = it.lodThreshold < 1.0f || it.lodInvert;
            const bool cutout = it.mat->alpha == AlphaMode::Mask;
            const bool dissolve = it.dissolve > 0.0f;
            const bool reveal = geometryMainView_ && actorReveal.w > 0.0f &&
                (it.flags & kDrawActorReveal);
            ReactiveAnimatedU1 coverage{};
            coverage.lod[0] = it.lodThreshold;
            coverage.lod[1] = it.lodInvert ? 1.0f : 0.0f;
            coverage.lod[2] = fade ? 1.0f : 0.0f;
            coverage.uv0[0] = it.mat->uvOffset.x;
            coverage.uv0[1] = it.mat->uvOffset.y;
            coverage.uv0[2] = it.mat->uvScale.x;
            coverage.uv0[3] = it.mat->uvScale.y;
            coverage.uv1[0] = it.mat->uvRotation;
            coverage.maskInfo[0] = it.mat->baseColor.w;
            const bool overrideAlpha = it.mat->team == TeamMode::BaseAlpha ||
                                       it.mat->team == TeamMode::VertexAlpha;
            coverage.maskInfo[1] = it.mat->vertexColors &&
                !it.mat->vertexOcclusion && !overrideAlpha ? 1.0f : 0.0f;
            coverage.maskInfo[2] = cutout ? it.mat->alphaCutoff : -1.0f;
            coverage.maskInfo[3] = dissolve ?
                std::clamp(it.dissolve,0.0f,1.0f) : 0.0f;
            putActorReveal(it,coverage.world,coverage.reveal,coverage.revealAxis);
            dev_->setUniforms(1,&coverage,sizeof coverage);
            if (fade) ++objectMotionStats_.lodReactiveDraws;
            if (dissolve) ++objectMotionStats_.dissolveReactiveDraws;
            if (cutout) ++objectMotionStats_.cutoutReactiveDraws;
            if (reveal) ++objectMotionStats_.actorRevealReactiveDraws;
            dev_->setTexture(0,sceneDepth);
            gfx::TextureHandle base=white_;
            if (it.mat->team != TeamMode::BaseAlpha &&
                it.mat->baseTex >= 0 &&
                size_t(it.mat->baseTex) < it.model->images.size()) {
                const auto t=resolvedMaterialTexture(*it.model,*it.mat,&Material::baseTex);
                if (t.valid()) base=t;
            }
            dev_->setTexture(1,base);
            if (baked) {
                float palette[80] = {};
                for (size_t j=0;j<it.prim->jointPalette.size() && j<80;++j)
                    palette[j] = float(it.prim->jointPalette[j]);
                float animation[8] = {
                    it.anim.x,it.anim.y,it.anim.z,it.anim.w,
                    it.anim.x,it.anim.y,it.anim.z,it.anim.w
                };
                dev_->setUniforms(3,palette,sizeof palette);
                dev_->setUniforms(4,animation,sizeof animation);
                dev_->setUniforms(5,&mo,sizeof mo);
                dev_->setTexture(7,it.model->baked.tex);
            } else {
                float joints[size_t(kMaxPaletteJoints)*12] = {};
                if (skin)
                    std::memcpy(joints,jointData_.data()+it.joints,
                                sizeof joints);
                dev_->setUniforms(3,joints,sizeof joints);
                dev_->setUniforms(4,joints,sizeof joints);
                dev_->setUniforms(5,&mo,sizeof mo);
            }
            dev_->setTexture(8,morph ? it.model->morphTex : white_);
            dev_->setVertexBuffer(it.model->vb);
            dev_->setIndexBuffer(it.model->ib);
            dev_->drawIndexed(it.indexCount,
                it.firstIndex + it.model->gpuFirstIndex,
                int32_t(it.model->gpuBaseVertex));
            ++objectMotionStats_.reactiveAnimatedDraws;
        }

        // Optional water/particles/custom extensions. The GPU pass and
        // viewport are already active. Clients must blend coverage over
        // previous layers (Screen union) and must not end the pass.
        for (auto& renderReactive : motionReactiveDraws_) {
            renderReactive(*dev_,sceneDepth,w,h);
            ++objectMotionStats_.reactiveCallbacks;
        }
        dev_->endPass();
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(markupReactiveRequest_.valid()&&w>0&&h>0&&
           markupReactiveRequest_.width==std::uint32_t(w)&&markupReactiveRequest_.height==std::uint32_t(h)) {
            const markup::ReactiveDrawCounts counts{
                objectMotionStats_.reactiveDraws,objectMotionStats_.reactiveAnimatedDraws,
                objectMotionStats_.reactiveMeshDraws,markupWaterDraws,objectMotionStats_.reactiveCallbacks};
            markupReactiveResult_=markup::scheduleReactiveReadback(*dev_,markupReactiveRequest_,history.reactive,counts);
        }
#endif
        post.acceptMotionReactiveMask(MotionTextureInput::declared(
            history.reactive,w,h,gfx::PixelFormat::RGBA8));
        objectMotionStats_.reactiveSubmitted = true;
    } else {
        // Callbacks are frame-scoped and discarded at resolvePrisma().
        // Expose why an authored callback could not be invoked rather
        // than reusing it in another camera's subsequent scene.
        objectMotionStats_.reactiveCallbacksDropped +=
            static_cast<uint32_t>(motionReactiveDraws_.size());
    }

}

} // namespace aiverse::render
