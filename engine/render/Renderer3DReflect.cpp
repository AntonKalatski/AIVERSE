// Lighting passes (lighting agent). Planar water reflection: on the High light tier, the opaque meshes, models and
// light glows are drawn once more, mirrored in the water plane, into a half-resolution target that
// the lit shader blends over the water (LightShaders.h, waterReflect). Terrain (custom renderers)
// and effects are skipped: a riverbed mirrored above the surface would cover everything, and the
// sky colour behind the objects reads as the reflected sky anyway.
#include "Renderer3D.h"
#include <chrono>
#include <cstring>

namespace aiverse::render {

namespace {
struct DrawUniformsR { float model[16]; float color[4]; float params[4]; float waterRipples[64]; float waterWakeShapes[64]; float waterWind[4]; float waterHydraulics[4]; float waterRapidColor[4]; float waterFlowRect[4]; };   // = DrawUniforms (Renderer3D.cpp)
} // namespace

void Renderer3D::renderReflection() {
    if (!lights.reflectionsWanted()){lights.releaseNereidSecondaryReflection();return;}
    const auto t0 = std::chrono::steady_clock::now();
    // Prefer explicit NEREID water over unrelated translucent glossy surfaces
    // (glass can also have specular > 0.85). For old RTS maps, preserve the
    // original first-glossy-water fallback when no tagged NEREID water exists.
    const DrawItem* water = nullptr;
    for (const auto& it : items_) {
        if ((it.flags & kDrawWaterSurface) &&
            !(it.flags & kDrawNereidCascade) && it.color.w < 0.99f &&
            it.specular >= 0.85f && !(it.flags & kDrawUnlit)) {
            water = &it; break;
        }
    }
    if (!water) {
        for (const auto& it : items_) {
            if (it.color.w < 0.99f && !(it.flags & kDrawNereidCascade) &&
                it.specular >= 0.85f &&
                !(it.flags & kDrawUnlit)) {water = &it;break;}
        }
    }
    if (!water){lights.releaseNereidSecondaryReflection();return;}
    const float planeY = water->model.transformPoint((water->mesh->boundsMin + water->mesh->boundsMax) * 0.5f).y;
    const int w = sceneW_ > 0 ? sceneW_ : dev_->framebufferWidth(), h = sceneH_ > 0 ? sceneH_ : dev_->framebufferHeight();
    const bool tagged=(water->flags&kDrawWaterSurface)!=0;
    if(tagged)nereidTaggedReflectionSeen_=true;
    const int divisor=tagged?int(waterGovernorBudget_.reflectionDivisor):2;
    lights.setNereidReflectionWeight(tagged?waterGovernorBudget_.reflectionWeight:1.f);

    // mirror across y = planeY; flipping clip-space x as well keeps the triangle winding (back-face
    // culling stays valid), the shader flips u back
    mat4 mirror;
    mirror.at(1, 1) = -1;
    mirror.at(1, 3) = 2 * planeY;
    const mat4 savedVP = viewProj_;
    const float3 savedCam = camPos_;
    viewProj_ = mat4::scale({-1, 1, 1}) * viewProj_ * mirror;
    camPos_ = {camPos_.x, 2 * planeY - camPos_.y, camPos_.z};
    const float3 sky = (lighting.fogColor + lighting.skyColor) * 0.5f;
    const unsigned second=waterGovernorBudget_.reflectionSecondaryDivisor;
    const auto pairBytes=nereidReflectionPairBytes(w,h,unsigned(divisor),second);
    const bool dual=tagged&&nereidDualReflectionPipelineReady_&&second>=2&&second<=4&&
        pairBytes<=waterGovernorBudget_.reflectionPairMaxBytes&&pendingTargetRetirements()<=2;
    if(dual)lights.orientNereidReflectionPair(w,h,divisor,int(second));
    else lights.releaseNereidSecondaryReflection();
    const auto renderTarget=[&](int targetDivisor,bool secondary){
        // Re-select STRATA for each actual mirrored target before its encoder.
        prepareStrataAuxiliaryGpuPackets(GpuIndexedPass::PlanarReflection,viewProj_,
            targetDivisor==2?w:std::max(w/targetDivisor,16),targetDivisor==2?h:std::max(h/targetDivisor,16));
        const bool opened=secondary?lights.beginNereidSecondaryReflection(w,h,sky,targetDivisor):
            lights.beginReflection(w,h,sky,targetDivisor);
        if(!opened)return false;
        reflectionPlaneY_ = planeY;
        reflectionPlaneValid_ = true;
        dev_->setPipeline(litPipe_);
        uploadFrameUniforms(false);
        bindShadowMap(0);
        lights.bind(2, 1, 2);   // not ready yet: binds black for the reflection slot
        bindTraceTextures();    // height field (terrain shadows in the mirror image), scene placeholders
        dev_->setTexture(6,white_);
        for (const auto& it : items_) {
            if (it.color.w < 0.99f) continue;
            // Kingston: ground decals are visible through water, never mirrored.
            const auto center=(it.mesh->boundsMin+it.mesh->boundsMax)*.5f;
            const auto extent=(it.mesh->boundsMax-it.mesh->boundsMin)*.5f;
            const float top=it.model.transformPoint(center).y + std::abs(it.model.at(1,0))*extent.x + std::abs(it.model.at(1,1))*extent.y + std::abs(it.model.at(1,2))*extent.z;
            if(top<=planeY+.01f)continue;
            DrawUniformsR u{};
            std::memcpy(u.model, it.model.m, sizeof u.model);
            u.color[0] = it.color.x; u.color[1] = it.color.y; u.color[2] = it.color.z; u.color[3] = it.color.w;
            u.params[0] = (it.flags & kDrawUnlit) ? 1.f : 0.f;
            u.params[1] = it.specular;
            u.params[2] = (it.flags & kDrawNoReceiveShadow) ? 0.f : 1.f;
            u.params[3] = it.emissive;
            dev_->setUniforms(0, &u, sizeof u);
            dev_->setVertexBuffer(it.mesh->vb);
            dev_->setIndexBuffer(it.mesh->ib);
            dev_->drawIndexed(it.mesh->indexCount);
            ++drawCalls_;
        }
        auxiliaryModelPass_ = true; geometryMainView_ = false;
        renderModels(1);
        auxiliaryModelPass_ = false; geometryMainView_ = true;
        lights.drawHalos(viewProj_, false);   // lights glitter in the water; no ground decals
        if(secondary)lights.endNereidSecondaryReflection();else lights.endReflection();
        return dev_->gpuHealthy();
    };
    const bool secondaryOk=dual&&renderTarget(int(second),true);
    bool primaryOk=renderTarget(divisor,false);
    if(secondaryOk&&primaryOk)lights.activateNereidDualReflection(waterGovernorBudget_.reflectionSecondaryWeight,pairBytes);
    else if(dual){
        if(!primaryOk&&secondaryOk)primaryOk=lights.promoteNereidSecondaryReflection();
        lights.releaseNereidSecondaryReflection();
    }
    reflectionPlaneValid_=primaryOk;
    viewProj_ = savedVP;
    camPos_ = savedCam;
    lights.noteReflectionTime(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void Renderer3D::renderSpotShadow() {
    if (!lights.prepareSpotShadow()) return;
    // the sun shadow pipeline and casters, seen from the spot (perspective; the sun pass culling
    // decides what may cast — good enough for the area around the camera)
    const mat4 savedLVP = lightViewProj_;
    lightViewProj_ = lights.spotShadowMatrix();
    geometryShadowSize_=lights.spotShadowSize();
    // Spot shadow uses a DIFFERENT light matrix from the sun. Build a
    // fresh GPU cluster selection before opening this depth render pass.
    prepareStrataAuxiliaryGpuPackets(
        GpuIndexedPass::SpotShadow,lightViewProj_,
        geometryShadowSize_,geometryShadowSize_);
    dev_->beginPass(lights.spotShadowPass());
    dev_->setViewport({0, 0, lights.spotShadowSize(), lights.spotShadowSize()});
    dev_->setPipeline(shadowPipe_);
    uploadFrameUniforms(true);
    for (const auto& it : items_) {
        if (it.flags & (kDrawNoCastShadow | kDrawUnlit) || it.color.w < 0.99f) continue;
        DrawUniformsR u{};
        std::memcpy(u.model, it.model.m, sizeof u.model);
        dev_->setUniforms(0, &u, sizeof u);
        dev_->setVertexBuffer(it.mesh->vb);
        dev_->setIndexBuffer(it.mesh->ib);
        dev_->drawIndexed(it.mesh->indexCount);
        ++drawCalls_;
    }
    auxiliaryModelPass_ = true; renderModels(0); auxiliaryModelPass_ = false;
    bool complete=true;
    for(auto& fn:customSpotShadow_){
        ++customAuxiliaryStats_.spotAttempted;
        if(!fn(*dev_)||!dev_->gpuHealthy()){
            ++customAuxiliaryStats_.spotFailed;complete=false;
        }
    }
    dev_->endPass();
    // Never let the light map sample an incomplete spot shadow. Keep
    // the selected light as an ordinary unshadowed light for this frame.
    if(!complete)lights.invalidateSpotShadowForFrame();
    lightViewProj_ = savedLVP;
    geometryShadowSize_=shadowSize_;
}

} // namespace aiverse::render
