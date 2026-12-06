#pragma once
// Procedural 3D SPAS-12 shotgun viewmodel (presentation-only) with recoil kick,
// animated forend pump slide, muzzle flash + world muzzle position, and 8-shell magazine.

#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>

namespace aiverse::demo::anatomy_fps {

struct WeaponAudioCues {
    bool playPumpRack = false;
    bool playReloadShell = false;
};

class SpasWeaponView final {
public:
    static constexpr int kMagazineCapacity = 8;

    void init(gfx::Device& device) {
        using namespace render;
        MeshBuilder gun;
        const uint32_t darkSteel = rgba(38, 42, 48);
        const uint32_t matteReceiver = rgba(26, 28, 32);
        const uint32_t heatshield = rgba(56, 61, 68);
        const uint32_t polymerGrip = rgba(22, 23, 25);
        const uint32_t sightOrange = rgba(242, 100, 36);
        const uint32_t brassAccent = rgba(196, 152, 62);

        // Receiver body
        gun.color(matteReceiver).box({0.0f, -0.01f, -0.05f}, {0.054f, 0.074f, 0.29f});
        // Ejection port detail on right side
        gun.color(brassAccent).box({0.026f, 0.002f, -0.04f}, {0.006f, 0.022f, 0.068f});
        // Signature SPAS-12 perforated heatshield shroud over the barrel
        gun.color(heatshield).box({0.0f, 0.029f, -0.35f}, {0.046f, 0.036f, 0.37f});
        // Main 12-gauge barrel extending out of the heatshield
        gun.color(darkSteel).transform(mat4::rotateX(1.5707963f))
            .cylinder({0.0f, -0.59f, -0.022f}, 0.014f, 0.52f, 12, true);
        // Underbarrel 8-shell tubular magazine
        gun.color(darkSteel).transform(mat4::rotateX(1.5707963f))
            .cylinder({0.0f, -0.55f, 0.010f}, 0.012f, 0.46f, 12, true);
        // Pistol grip + iconic top folding stock bar
        gun.transform(mat4::identity()).color(polymerGrip)
            .box({0.0f, -0.076f, 0.055f}, {0.040f, 0.096f, 0.048f});
        gun.color(heatshield).box({0.0f, 0.050f, -0.04f}, {0.042f, 0.012f, 0.25f});
        gun.color(heatshield).box({0.0f, 0.054f, 0.095f}, {0.038f, 0.026f, 0.016f});
        // Front high-visibility ghost-ring sight blade
        gun.color(sightOrange).box({0.0f, 0.054f, -0.52f}, {0.008f, 0.018f, 0.012f});
        gunMesh_ = gun.upload(device);

        // Separate forend pump grip so it racks back and forth after each shot!
        MeshBuilder pump;
        pump.color(polymerGrip).box({0.0f, -0.017f, -0.31f}, {0.056f, 0.048f, 0.175f});
        for (int r = 0; r < 5; ++r) {
            const float rz = -0.37f + float(r) * 0.03f;
            pump.color(darkSteel).box({0.0f, -0.017f, rz}, {0.059f, 0.042f, 0.008f});
        }
        pumpMesh_ = pump.upload(device);

        // Compact directional star-shaped muzzle flash (three crossed tapered streaks + hot core).
        MeshBuilder flash;
        flash.color(rgba(255, 240, 180, 255)).sphere({0.0f, 0.0f, -0.02f}, 0.028f, 6, 8);
        flash.color(rgba(255, 195, 75, 255)).box({0.0f, 0.0f, -0.09f}, {0.012f, 0.095f, 0.14f});
        flash.color(rgba(255, 195, 75, 255)).box({0.0f, 0.0f, -0.09f}, {0.095f, 0.012f, 0.14f});
        flash.color(rgba(255, 145, 40, 255))
            .transform(mat4::rotateZ(0.785398f))
            .box({0.0f, 0.0f, -0.075f}, {0.010f, 0.075f, 0.11f});
        flash.transform(mat4::rotateZ(-0.785398f))
            .box({0.0f, 0.0f, -0.075f}, {0.010f, 0.075f, 0.11f});
        flashMesh_ = flash.upload(device);
    }

    void shutdown(gfx::Device& device) {
        auto freeM = [&](render::Mesh& m) {
            if (m.vb.valid()) device.destroyBuffer(m.vb);
            if (m.ib.valid()) device.destroyBuffer(m.ib);
            m = {};
        };
        freeM(gunMesh_);
        freeM(pumpMesh_);
        freeM(flashMesh_);
    }

    void forceReadyForSmoke() noexcept {
        cooldown_ = 0.0f;
        reloadTimer_ = 0.0f;
        pumpTimer_ = 0.0f;
        shells_ = kMagazineCapacity;
    }

    bool canFire(bool infiniteAmmo) const noexcept {
        return (infiniteAmmo || shells_ > 0) && cooldown_ <= 0.0f && reloadTimer_ <= 0.0f;
    }

    bool tryFire(bool isSlug, bool infiniteAmmo) noexcept {
        if (!canFire(infiniteAmmo)) {
            return false;
        }
        if (!infiniteAmmo && shells_ > 0) {
            --shells_;
        }
        cooldown_ = isSlug ? 0.46f : 0.38f;
        recoilKick_ = isSlug ? 1.0f : 0.88f;
        muzzleFlashTimer_ = 0.065f;
        pumpDelayTimer_ = 0.14f;
        pumpTimer_ = 0.0f;
        return true;
    }

    bool startReload() noexcept {
        if (shells_ < kMagazineCapacity && reloadTimer_ <= 0.0f) {
            reloadTimer_ = 1.05f;
            reloadSoundTimer_ = 0.16f;
            return true;
        }
        return false;
    }

    WeaponAudioCues update(float dt, float walkSpeedRatio) noexcept {
        WeaponAudioCues cues;
        cooldown_ = std::max(0.0f, cooldown_ - dt);
        muzzleFlashTimer_ = std::max(0.0f, muzzleFlashTimer_ - dt);
        recoilKick_ = std::max(0.0f, recoilKick_ - dt * 4.2f);

        if (pumpDelayTimer_ > 0.0f) {
            pumpDelayTimer_ -= dt;
            if (pumpDelayTimer_ <= 0.0f) {
                pumpDelayTimer_ = 0.0f;
                pumpTimer_ = 0.22f;
                cues.playPumpRack = true;
            }
        }
        if (pumpTimer_ > 0.0f) {
            pumpTimer_ = std::max(0.0f, pumpTimer_ - dt);
        }

        if (reloadTimer_ > 0.0f) {
            reloadTimer_ -= dt;
            reloadSoundTimer_ -= dt;
            if (reloadSoundTimer_ <= 0.0f && reloadTimer_ > 0.20f) {
                reloadSoundTimer_ = 0.24f;
                cues.playReloadShell = true;
            }
            if (reloadTimer_ <= 0.0f) {
                reloadTimer_ = 0.0f;
                shells_ = kMagazineCapacity;
                pumpTimer_ = 0.22f;
                cues.playPumpRack = true;
            }
        }
        bobPhase_ += dt * (2.4f + walkSpeedRatio * 7.2f);
        bobAmp_ = 0.0035f + walkSpeedRatio * 0.011f;
        return cues;
    }

    render::float3 worldMuzzlePosition(const render::float3& cameraPos,
                                       const render::quat& cameraRot) const noexcept {
        using namespace render;
        const mat4 camWorld = mat4::translate(cameraPos) * mat4::rotate(cameraRot);
        return camWorld.transformPoint({0.22f, -0.18f, -0.98f});
    }

    float muzzleLightStrength() const noexcept {
        return std::clamp(muzzleFlashTimer_ / 0.065f, 0.0f, 1.0f);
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
        const float pumpSlideBack = pumpTimer_ > 0.0f
            ? std::sin((pumpTimer_ / 0.22f) * 3.14159265f) * 0.085f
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
        renderer.drawMesh(pumpMesh_,
                          camWorld * weaponLocal * mat4::translate({0.0f, 0.0f, pumpSlideBack}),
                          {1, 1, 1, 1}, 0, 0.35f, 0.0f);

        if (muzzleFlashTimer_ > 0.0f) {
            const mat4 flashXf = camWorld * weaponLocal *
                mat4::translate({0.0f, 0.024f, -0.60f});
            renderer.drawMesh(flashMesh_, flashXf, {1.0f, 0.86f, 0.44f, 1.0f}, 0, 0.0f, 3.0f);
        }
    }

    int shells() const noexcept { return shells_; }
    bool reloading() const noexcept { return reloadTimer_ > 0.0f; }

private:
    render::Mesh gunMesh_{};
    render::Mesh pumpMesh_{};
    render::Mesh flashMesh_{};
    int shells_ = kMagazineCapacity;
    float cooldown_ = 0.0f;
    float reloadTimer_ = 0.0f;
    float reloadSoundTimer_ = 0.0f;
    float recoilKick_ = 0.0f;
    float muzzleFlashTimer_ = 0.0f;
    float pumpDelayTimer_ = 0.0f;
    float pumpTimer_ = 0.0f;
    float bobPhase_ = 0.0f;
    float bobAmp_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
