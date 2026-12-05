#pragma once
// Procedural 3D SPAS-12 shotgun viewmodel (presentation-only) with recoil kick,
// pump slide motion, muzzle flash, and 8-shell tube magazine state.

#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>

namespace aiverse::demo::anatomy_fps {

class SpasWeaponView final {
public:
    static constexpr int kMagazineCapacity = 8;

    void init(gfx::Device& device) {
        using namespace render;
        MeshBuilder gun;
        const uint32_t darkSteel = rgba(38, 41, 46);
        const uint32_t matteReceiver = rgba(26, 28, 32);
        const uint32_t heatshield = rgba(52, 56, 62);
        const uint32_t polymerGrip = rgba(22, 23, 25);
        const uint32_t sightOrange = rgba(235, 95, 35);

        // Receiver body (elongated tactical box)
        gun.color(matteReceiver).box({0.0f, -0.01f, -0.05f}, {0.052f, 0.072f, 0.28f});
        // Signature SPAS-12 perforated heatshield shroud over the barrel
        gun.color(heatshield).box({0.0f, 0.028f, -0.34f}, {0.044f, 0.036f, 0.36f});
        // Main 12-gauge barrel extending out of the heatshield
        gun.color(darkSteel).transform(mat4::rotateX(1.5707963f))
            .cylinder({0.0f, -0.58f, -0.022f}, 0.014f, 0.50f, 12, true);
        // Underbarrel 8-shell tubular magazine
        gun.color(darkSteel).transform(mat4::rotateX(1.5707963f))
            .cylinder({0.0f, -0.54f, 0.010f}, 0.012f, 0.45f, 12, true);
        // Ribbed forend pump grip
        gun.transform(mat4::identity()).color(polymerGrip)
            .box({0.0f, -0.016f, -0.30f}, {0.054f, 0.046f, 0.17f});
        // Pistol grip + folded top-hook stock rail
        gun.color(polymerGrip).box({0.0f, -0.075f, 0.055f}, {0.040f, 0.095f, 0.048f});
        gun.color(heatshield).box({0.0f, 0.048f, -0.04f}, {0.042f, 0.012f, 0.24f});
        // Front ghost-ring sight blade
        gun.color(sightOrange).box({0.0f, 0.052f, -0.51f}, {0.008f, 0.016f, 0.012f});
        gunMesh_ = gun.upload(device);

        MeshBuilder flash;
        flash.color(rgba(255, 215, 110, 255))
            .cone({0.0f, 0.0f, 0.0f}, 0.09f, 0.22f, 10);
        flashMesh_ = flash.upload(device);
    }

    void shutdown(gfx::Device& device) {
        if (gunMesh_.vb.valid()) device.destroyBuffer(gunMesh_.vb);
        if (gunMesh_.ib.valid()) device.destroyBuffer(gunMesh_.ib);
        if (flashMesh_.vb.valid()) device.destroyBuffer(flashMesh_.vb);
        if (flashMesh_.ib.valid()) device.destroyBuffer(flashMesh_.ib);
        gunMesh_ = {};
        flashMesh_ = {};
    }

    void forceReadyForSmoke() noexcept {
        cooldown_ = 0.0f;
        reloadTimer_ = 0.0f;
        shells_ = kMagazineCapacity;
    }

    bool canFire() const noexcept {
        return shells_ > 0 && cooldown_ <= 0.0f && reloadTimer_ <= 0.0f;
    }

    bool tryFire(bool isSlug) noexcept {
        if (!canFire()) {
            return false;
        }
        --shells_;
        cooldown_ = isSlug ? 0.44f : 0.36f;
        recoilKick_ = isSlug ? 1.0f : 0.85f;
        muzzleFlashTimer_ = 0.055f;
        return true;
    }

    void startReload() noexcept {
        if (shells_ < kMagazineCapacity && reloadTimer_ <= 0.0f) {
            reloadTimer_ = 1.05f;
        }
    }

    void update(float dt, float walkSpeedRatio) noexcept {
        cooldown_ = std::max(0.0f, cooldown_ - dt);
        muzzleFlashTimer_ = std::max(0.0f, muzzleFlashTimer_ - dt);
        recoilKick_ = std::max(0.0f, recoilKick_ - dt * 4.5f);

        if (reloadTimer_ > 0.0f) {
            reloadTimer_ -= dt;
            if (reloadTimer_ <= 0.0f) {
                reloadTimer_ = 0.0f;
                shells_ = kMagazineCapacity;
            }
        }
        bobPhase_ += dt * (2.5f + walkSpeedRatio * 7.5f);
        bobAmp_ = 0.004f + walkSpeedRatio * 0.012f;
    }

    void draw(render::Renderer3D& renderer,
              const render::float3& cameraPos,
              const render::quat& cameraRot) const {
        using namespace render;
        const float bobX = std::cos(bobPhase_) * bobAmp_;
        const float bobY = std::abs(std::sin(bobPhase_)) * bobAmp_;
        const float reloadDip = reloadTimer_ > 0.0f
            ? std::sin((reloadTimer_ / 1.05f) * 3.14159265f) * 0.14f
            : 0.0f;

        const float3 localOffset{
            0.22f + bobX,
            -0.21f - bobY - reloadDip,
            -0.36f + recoilKick_ * 0.095f
        };
        const mat4 camWorld = mat4::translate(cameraPos) * mat4::rotate(cameraRot);
        const mat4 weaponLocal =
            mat4::translate(localOffset) *
            mat4::rotateX(recoilKick_ * 0.24f - reloadDip * 1.4f);

        renderer.drawMesh(gunMesh_, camWorld * weaponLocal, {1, 1, 1, 1}, 0, 0.45f, 0.0f);

        if (muzzleFlashTimer_ > 0.0f) {
            const mat4 flashXf = camWorld * weaponLocal *
                mat4::translate({0.0f, 0.025f, -0.62f}) *
                mat4::rotateX(-1.5707963f);
            renderer.drawMesh(flashMesh_, flashXf, {1.0f, 0.85f, 0.45f, 1.0f}, 0, 0.0f, 2.5f);
        }
    }

    int shells() const noexcept { return shells_; }
    bool reloading() const noexcept { return reloadTimer_ > 0.0f; }

private:
    render::Mesh gunMesh_{};
    render::Mesh flashMesh_{};
    int shells_ = kMagazineCapacity;
    float cooldown_ = 0.0f;
    float reloadTimer_ = 0.0f;
    float recoilKick_ = 0.0f;
    float muzzleFlashTimer_ = 0.0f;
    float bobPhase_ = 0.0f;
    float bobAmp_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
