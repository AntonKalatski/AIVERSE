#pragma once
// Ballistics for 5.56 Carbine, SPAS-12 Buckshot/Slug, and Frag Grenade,
// plus floor-gore physics and blood/spark particle updates.

#include "SofArenaLevel.h"
#include "SpasAudioSystem.h"
#include "VividEnemyActor.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct ThrownGrenade {
    render::float3 pos{};
    render::float3 vel{};
    float fuseSec = 1.15f;
};

struct SparkParticle {
    render::float3 pos{};
    render::float3 vel{};
    float age = 0.0f;
    float maxAge = 0.28f;
};

struct BlastFlash {
    render::float3 pos{};
    float age = 0.0f;
    float maxAge = 0.32f;
};

struct SpasBallisticsWorld {
    const lib::mechanics::AnatomyProfileDef& activeProfile;
    const DemoGoreSettings& goreSettings;
    VividRagdollWorld* ragWorld;
    const SofArenaLevel& level;
    SpasAudioSystem& audio;
    std::vector<std::unique_ptr<VividEnemyActor>>& enemies;
    std::vector<SeveredLimbPiece>& pieces;
    std::vector<BloodParticle>& particles;
    std::vector<BloodPool>& bloodPools;
    std::vector<SparkParticle>& sparks;
    std::vector<ThrownGrenade>& grenades;
    std::vector<BlastFlash>& blastFlashes;
    Random& rng;
    uint32_t& simTick;
    int& smokeTotalHits;
    int& smokeTotalSevered;
    int& smokeFloorPieceHits;
    std::size_t& smokePeakPieces;
    std::string& lastHitSummary;
};

struct SpasBallistics final {
    static Vec3 toFixedVec(render::float3 v) noexcept {
        return {
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.x * 1000.0f)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.y * 1000.0f)), 1000),
            Fixed::fromRatio(static_cast<int64_t>(std::round(v.z * 1000.0f)), 1000)
        };
    }

    static bool raySphereHit(render::float3 ro,
                             render::float3 rd,
                             float maxT,
                             render::float3 center,
                             float radius,
                             float& outT) noexcept {
        const render::float3 oc = ro - center;
        const float b = render::dot(oc, rd);
        const float c = render::dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc < 0.0f) return false;
        const float sq = std::sqrt(disc);
        float t = -b - sq;
        if (t < 0.0f) t = -b + sq;
        if (t < 0.0f || t > maxT) return false;
        outT = t;
        return true;
    }

    static void spawnSparks(std::vector<SparkParticle>& sparks,
                            Random& rng,
                            const render::float3& pos,
                            const render::float3& normal,
                            int count) {
        for (int i = 0; i < count; ++i) {
            SparkParticle s;
            s.pos = pos + normal * 0.02f;
            s.vel = normal * 2.5f + render::float3{
                (float(rng.below(2001)) - 1000.0f) * 0.0025f,
                (float(rng.below(1501)) + 200.0f) * 0.0025f,
                (float(rng.below(2001)) - 1000.0f) * 0.0025f
            };
            s.maxAge = 0.18f + float(rng.below(18)) * 0.01f;
            sparks.push_back(s);
            if (sparks.size() > 160) {
                sparks.erase(sparks.begin());
            }
        }
    }

    static void fireWeapon(SpasBallisticsWorld& w,
                           const render::float3& playerPos,
                           const render::quat& camRot,
                           DemoWeaponKind weapon) {
        using namespace lib::mechanics;
        ++w.simTick;

        const bool isCarbine = (weapon == DemoWeaponKind::TacticalCarbine);
        const bool isSlug = (weapon == DemoWeaponKind::SpasSlug);
        const bool isBuckshot = !isCarbine && !isSlug;
        const bool isArcade = (w.goreSettings.preset == DamageRealismPreset::ArcadeSof);
        const bool isDeepFlesh = (w.goreSettings.preset == DamageRealismPreset::DeepWoundsFlesh);

        w.audio.play2D(isSlug ? "shot_slug" : "shot_buckshot", isCarbine ? 0.72f : 1.0f);

        const render::float3 eyePos{playerPos.x, playerPos.y + 1.62f, playerPos.z};
        const render::float3 forward = camRot.rotate({0, 0, -1});
        const render::float3 right = camRot.rotate({1, 0, 0});
        const render::float3 up = camRot.rotate({0, 1, 0});

        const int pelletCount = isBuckshot ? 9 : 1;
        const float spreadAngle = isBuckshot ? 0.052f : 0.0f;
        const int32_t basePower = isCarbine ? 210 : (isSlug ? (isArcade ? 980 : 760) : (isArcade ? 210 : 125));
        const int32_t caliberMm = isCarbine ? 11 : (isSlug ? (isDeepFlesh ? 34 : 24) : (isDeepFlesh ? 16 : 11));
        const int32_t impulseMilli = isCarbine ? 820 : (isSlug ? 1480 : 1020);
        // Single-zone primary penetration prevents one slug from ripping off both forearms at once.
        const uint32_t penetrations = 1u;

        struct PelletRay {
            render::float3 dir;
            float maxDist;
            RaySolidHit solidHit;
        };
        std::vector<PelletRay> pellets;
        pellets.reserve(static_cast<std::size_t>(pelletCount));
        for (int p = 0; p < pelletCount; ++p) {
            float sx = 0.0f;
            float sy = 0.0f;
            if (isBuckshot && p > 0) {
                const float ringAngle = float(p - 1) * (6.2831853f / float(pelletCount - 1));
                const float jitter = 0.58f + float(w.rng.below(420)) * 0.001f;
                sx = std::cos(ringAngle) * spreadAngle * jitter;
                sy = std::sin(ringAngle) * spreadAngle * jitter;
            }
            const render::float3 dir = render::normalize(forward + right * sx + up * sy);
            const RaySolidHit sh = w.level.raycastSolids(eyePos, dir, 36.0f);
            pellets.push_back({dir, sh.hit ? sh.distance : 36.0f, sh});
        }

        int totalZonesHit = 0;
        int totalWounds = 0;
        int totalFractures = 0;
        int totalSevered = 0;
        int totalGibs = 0;
        bool anyArmorShattered = false;
        std::string hitZoneNames;
        std::string exposedLayerLabel;

        auto layerKindName = [](AnatomyLayerKind k) -> const char* {
            switch (k) {
                case AnatomyLayerKind::Armor: return "Armor";
                case AnatomyLayerKind::Skin: return "Skin";
                case AnatomyLayerKind::Flesh: return "Flesh";
                case AnatomyLayerKind::Bone: return "Bone";
                case AnatomyLayerKind::Internal: return "Internal";
                case AnatomyLayerKind::Shell: return "Shell";
                case AnatomyLayerKind::Mechanical: return "Mech";
            }
            return "Tissue";
        };

        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        for (auto& enemy : w.enemies) {
            if (enemy->isObliterated()) continue;
            const AnatomyProfileDef posedProfile = enemy->buildAnimatedHitboxProfile(w.activeProfile);
            const float targetDist = render::length(enemy->worldPos() - playerPos);
            // Realistic shotgun range curve: point-blank buckshot (<3.2m) carries heavy concentrated kinetic force.
            const int32_t distPower = (isBuckshot && !isArcade && targetDist < 3.2f)
                ? static_cast<int32_t>(basePower + 55)
                : basePower;

            std::vector<AnatomyHitInput> rawPelletHits;
            for (const auto& pr : pellets) {
                const render::float3 localOrigin = enemy->bodyLocalPointFromWorld(eyePos);
                const render::float3 localEnd = enemy->bodyLocalPointFromWorld(eyePos + pr.dir * pr.maxDist);
                const auto resolved = AnatomyHitResolver::resolveRayHits(
                    posedProfile, enemy->anatomyState(), identityPose,
                    toFixedVec(localOrigin), toFixedVec(localEnd),
                    AnatomyDamageType::Ballistic,
                    distPower, penetrations, 300, impulseMilli);
                if (resolved) {
                    for (auto h : *resolved) {
                        h.caliberRadiusMilli = caliberMm;
                        rawPelletHits.push_back(h);
                    }
                }
            }

            std::vector<AnatomyHitInput> enemyHits;
            if (isBuckshot && !isArcade && targetDist >= 3.2f) {
                // Beyond point-blank range, keep individual pellet wounds distinct (capped per zone)
                // so buckshot leaves a realistic cluster of neat pellet holes instead of insta-gibbing!
                std::map<int64_t, int> perZoneCount;
                for (const auto& h : rawPelletHits) {
                    if (perZoneCount[h.zoneId] < 4) {
                        enemyHits.push_back(h);
                        ++perZoneCount[h.zoneId];
                    }
                }
            } else {
                // Point-blank buckshot or Arcade SoF aggregates same-zone pellets into a single concentrated impact.
                for (const auto& h : rawPelletHits) {
                    auto it = std::find_if(enemyHits.begin(), enemyHits.end(),
                        [&](const AnatomyHitInput& existing) {
                            return existing.zoneId == h.zoneId && existing.damageType == h.damageType;
                        });
                    if (it == enemyHits.end()) {
                        enemyHits.push_back(h);
                    } else {
                        it->amount = static_cast<int32_t>(std::min<int64_t>(
                            int64_t(it->amount) + int64_t(h.amount), kAnatomyMaxLayerIntegrity));
                        it->caliberRadiusMilli = std::min<int32_t>(42, it->caliberRadiusMilli + 4);
                        it->impulseScaleMilli = static_cast<int32_t>(std::min<int64_t>(
                            int64_t(it->impulseScaleMilli) + int64_t(h.impulseScaleMilli) / 2, 3200));
                        it->traumaAmountMilli = static_cast<int32_t>(std::min<int64_t>(
                            int64_t(it->traumaAmountMilli) + int64_t(h.traumaAmountMilli) / 2, 1000));
                    }
                }
            }

            if (w.goreSettings.pointBlankBlast && isBuckshot && !enemyHits.empty() && targetDist < 3.5f) {
                const render::float3 blastWorld = eyePos + forward * (targetDist * 0.92f);
                const render::float3 blastLocal = enemy->bodyLocalPointFromWorld(blastWorld);
                const auto blast = AnatomyHitResolver::resolveBlastHits(
                    posedProfile, enemy->anatomyState(), identityPose,
                    toFixedVec(blastLocal), policyMilli(450),
                    AnatomyDamageType::Explosive, 920, 1500);
                if (blast) {
                    for (auto bh : *blast) {
                        bh.caliberRadiusMilli = 44;
                        enemyHits.push_back(bh);
                    }
                }
            }

            if (enemyHits.empty()) continue;
            const auto res = stepAnatomy(w.activeProfile, enemy->anatomyState(), w.simTick, enemyHits);
            if (!res) continue;

            const auto outcome = enemy->applyAnatomyOutcome(
                w.activeProfile, *res, w.goreSettings, w.ragWorld,
                w.pieces, w.particles, w.bloodPools, w.rng);
            w.smokePeakPieces = std::max<std::size_t>(w.smokePeakPieces, w.pieces.size());

            if (outcome.armorShattered) {
                anyArmorShattered = true;
                w.audio.play3D("armor_hit", outcome.mainImpactWorld, 1.0f);
                spawnSparks(w.sparks, w.rng, outcome.mainImpactWorld, forward * -1.0f, 12);
            }
            if (outcome.anyGib) w.audio.play3D("gib_splat", outcome.mainImpactWorld, 1.0f);
            else if (outcome.anyCleanSever) w.audio.play3D("dismember", outcome.mainImpactWorld, 1.0f);
            else if (outcome.anyFracture) w.audio.play3D("bone_crack", outcome.mainImpactWorld, 0.95f);
            else if (outcome.hitArmorOnly) {
                w.audio.play3D("armor_hit", outcome.mainImpactWorld, 0.90f);
                spawnSparks(w.sparks, w.rng, outcome.mainImpactWorld, forward * -1.0f, 6);
            } else if (!outcome.armorShattered) {
                w.audio.play3D("flesh_hit", outcome.mainImpactWorld, 0.85f);
            }

            totalZonesHit += static_cast<int>(rawPelletHits.size());
            totalWounds += static_cast<int>(res->wounds.size());
            totalFractures += static_cast<int>(res->fractures.size());
            if (!res->surfaceCues.empty()) {
                exposedLayerLabel = layerKindName(res->surfaceCues.back().exposedKind);
            }
            std::set<int64_t> countedGibZones;
            for (const auto& f : res->severedFragments) {
                if (f.isGib) {
                    if (countedGibZones.insert(f.rootZoneId).second) ++totalGibs;
                } else {
                    ++totalSevered;
                }
            }
            for (const auto& h : enemyHits) {
                if (const auto zIt = w.activeProfile.zones.find(h.zoneId);
                    zIt != w.activeProfile.zones.end() && hitZoneNames.size() < 44) {
                    if (hitZoneNames.find(zIt->second.name) == std::string::npos) {
                        if (!hitZoneNames.empty()) hitZoneNames += ", ";
                        hitZoneNames += zIt->second.name;
                    }
                }
            }
        }

        // Shoot severed limbs & chunks lying on the floor.
        int floorLimbsShredded = 0;
        int floorChunksKicked = 0;
        const bool allowFloorShred = w.goreSettings.goreChunkIntensity >= 0.45f && !isCarbine;
        if (!w.pieces.empty()) {
            std::vector<bool> shredLimb(w.pieces.size(), false);
            std::vector<render::float3> shredDir(w.pieces.size(), forward);
            for (const auto& pr : pellets) {
                float bestT = pr.maxDist;
                int bestIdx = -1;
                for (std::size_t idx = 0; idx < w.pieces.size(); ++idx) {
                    if (shredLimb[idx]) continue;
                    float hitT = 0.0f;
                    if (raySphereHit(eyePos, pr.dir, bestT, w.pieces[idx].pos, w.pieces[idx].hitRadius, hitT)) {
                        bestT = hitT;
                        bestIdx = static_cast<int>(idx);
                    }
                }
                if (bestIdx < 0) continue;
                auto& pc = w.pieces[static_cast<std::size_t>(bestIdx)];
                if (pc.pieceKind == 0 && allowFloorShred) {
                    shredLimb[static_cast<std::size_t>(bestIdx)] = true;
                    shredDir[static_cast<std::size_t>(bestIdx)] = pr.dir;
                    ++floorLimbsShredded;
                } else {
                    const float impulse = isSlug ? 5.2f : (isCarbine ? 2.4f : 3.2f);
                    pc.vel += pr.dir * impulse + render::float3{
                        (float(w.rng.below(2001)) - 1000.0f) * 0.0012f,
                        1.1f + float(w.rng.below(1000)) * 0.0010f,
                        (float(w.rng.below(2001)) - 1000.0f) * 0.0012f
                    };
                    pc.angVel = {
                        (float(w.rng.below(2001)) - 1000.0f) * 0.010f,
                        (float(w.rng.below(2001)) - 1000.0f) * 0.010f,
                        (float(w.rng.below(2001)) - 1000.0f) * 0.010f
                    };
                    pc.settled = false;
                    ++floorChunksKicked;
                    if (pc.pieceKind == 2) {
                        spawnSparks(w.sparks, w.rng, pc.pos, {0, 1, 0}, 5);
                        w.audio.play3D("ricochet", pc.pos, 0.7f);
                    } else {
                        VividGoreSpawner::spawnBloodBurst(
                            pc.pos, pr.dir * -0.4f + render::float3{0, 0.6f, 0}, 6, w.particles, w.rng);
                        w.audio.play3D("flesh_hit", pc.pos, 0.72f);
                    }
                }
            }
            if (floorLimbsShredded > 0) {
                struct ShredJob { SeveredLimbPiece limb; render::float3 dir; };
                std::vector<ShredJob> jobs;
                std::vector<SeveredLimbPiece> remaining;
                remaining.reserve(w.pieces.size());
                for (std::size_t idx = 0; idx < w.pieces.size(); ++idx) {
                    if (shredLimb[idx]) jobs.push_back({std::move(w.pieces[idx]), shredDir[idx]});
                    else remaining.push_back(std::move(w.pieces[idx]));
                }
                w.pieces = std::move(remaining);
                for (const auto& job : jobs) {
                    VividGoreSpawner::shredWholeFloorLimb(job.limb, job.dir, w.pieces, w.rng);
                    VividGoreSpawner::spawnBloodBurst(job.limb.pos, {0.0f, 1.0f, 0.0f}, 16, w.particles, w.rng);
                    VividGoreSpawner::spawnBloodPool(w.bloodPools, {job.limb.pos.x, 0.018f, job.limb.pos.z}, 0.36f, w.rng);
                    w.audio.play3D("gib_splat", job.limb.pos, 0.90f);
                }
            }
            w.smokeFloorPieceHits += floorLimbsShredded + floorChunksKicked;
            w.smokePeakPieces = std::max<std::size_t>(w.smokePeakPieces, w.pieces.size());
        }

        const char* wName = isCarbine ? "5.56 Carbine" : (isSlug ? "SPAS Slug" : "SPAS Buckshot");
        if (totalZonesHit == 0 && floorLimbsShredded == 0 && floorChunksKicked == 0) {
            bool playedRicochet = false;
            for (const auto& pr : pellets) {
                if (pr.solidHit.hit) {
                    spawnSparks(w.sparks, w.rng, pr.solidHit.point, pr.solidHit.normal, isSlug ? 7 : 3);
                    if (!playedRicochet) {
                        w.audio.play3D("ricochet", pr.solidHit.point, pr.solidHit.metallic ? 0.85f : 0.45f);
                        playedRicochet = true;
                    }
                }
            }
            w.lastHitSummary = std::string(wName) + ": cover/miss";
        } else if (totalZonesHit == 0) {
            w.lastHitSummary = std::string(wName) +
                " | Floor piece impact (shred=" + std::to_string(floorLimbsShredded) +
                ", kicked=" + std::to_string(floorChunksKicked) + ")";
        } else {
            w.smokeTotalHits += totalZonesHit;
            w.smokeTotalSevered += totalSevered + totalGibs;
            w.lastHitSummary = std::string(wName) +
                " | [" + hitZoneNames + "]" +
                " | wounds=" + std::to_string(totalWounds) +
                (exposedLayerLabel.empty() ? "" : (" | " + exposedLayerLabel)) +
                (anyArmorShattered ? " [ARMOR BROKEN]" : "") +
                (totalFractures > 0 ? (" | frac=" + std::to_string(totalFractures)) : "") +
                (totalSevered > 0 ? (" | sev=" + std::to_string(totalSevered)) : "") +
                (totalGibs > 0 ? (" | gib=" + std::to_string(totalGibs)) : "");
        }
    }

    static void detonateGrenade(SpasBallisticsWorld& w, const render::float3& center) {
        using namespace lib::mechanics;
        ++w.simTick;
        w.audio.play3D("blast_boom", center, 1.0f);
        w.blastFlashes.push_back({center, 0.0f, 0.34f});
        spawnSparks(w.sparks, w.rng, center + render::float3{0, 0.2f, 0}, {0, 1, 0}, 22);

        const CombatPose identityPose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
        int totalSev = 0;
        int totalGib = 0;
        for (auto& enemy : w.enemies) {
            if (render::length(enemy->worldPos() - center) > 5.0f) continue;
            const AnatomyProfileDef posedProfile = enemy->buildAnimatedHitboxProfile(w.activeProfile);
            const render::float3 blastLocal = enemy->bodyLocalPointFromWorld(center);
            const auto hits = AnatomyHitResolver::resolveBlastHits(
                posedProfile, enemy->anatomyState(), identityPose,
                toFixedVec(blastLocal), policyMilli(4200),
                AnatomyDamageType::Explosive, 1650, 1800);
            if (!hits || hits->empty()) continue;
            auto blastHits = *hits;
            for (auto& bh : blastHits) {
                bh.caliberRadiusMilli = 48;
            }
            const auto res = stepAnatomy(w.activeProfile, enemy->anatomyState(), w.simTick, blastHits);
            if (!res) continue;
            const auto outcome = enemy->applyAnatomyOutcome(
                w.activeProfile, *res, w.goreSettings, w.ragWorld,
                w.pieces, w.particles, w.bloodPools, w.rng);
            if (outcome.anyGib) w.audio.play3D("gib_splat", outcome.mainImpactWorld, 1.0f);
            else if (outcome.anyCleanSever) w.audio.play3D("dismember", outcome.mainImpactWorld, 0.95f);
            std::set<int64_t> gibZones;
            for (const auto& f : res->severedFragments) {
                if (f.isGib) {
                    if (gibZones.insert(f.rootZoneId).second) ++totalGib;
                } else {
                    ++totalSev;
                }
            }
        }
        if (!w.pieces.empty()) {
            for (auto& pc : w.pieces) {
                const render::float3 delta = pc.pos - center;
                const float d = render::length(delta);
                if (d < 4.5f) {
                    const render::float3 dir = d > 0.05f ? (delta * (1.0f / d)) : render::float3{0, 1, 0};
                    const float falloff = 1.0f - (d / 4.5f);
                    pc.vel += dir * (5.5f * falloff) + render::float3{0.0f, 3.0f * falloff + 0.8f, 0.0f};
                    pc.settled = false;
                }
            }
        }
        w.lastHitSummary = "Frag Grenade Blast | severed=" + std::to_string(totalSev) +
                           " | gibs=" + std::to_string(totalGib);
    }

    static void updateGrenades(SpasBallisticsWorld& w, float dt) {
        for (auto it = w.grenades.begin(); it != w.grenades.end();) {
            it->fuseSec -= dt;
            it->vel.y -= 14.5f * dt;
            it->pos += it->vel * dt;
            bool bounced = false;
            w.level.collideFragment(it->pos, it->vel, 0.08f, bounced);
            if (it->pos.y < 0.08f) {
                it->pos.y = 0.08f;
                it->vel.y = -it->vel.y * 0.42f;
                it->vel.x *= 0.72f;
                it->vel.z *= 0.72f;
                bounced = true;
            }
            if (bounced && render::length(it->vel) > 0.8f) {
                w.audio.play3D("ricochet", it->pos, 0.45f, 0.8f);
            }
            if (it->fuseSec <= 0.0f) {
                const render::float3 c = it->pos;
                it = w.grenades.erase(it);
                detonateGrenade(w, c);
            } else {
                ++it;
            }
        }
        for (auto& bf : w.blastFlashes) bf.age += dt;
        std::erase_if(w.blastFlashes, [](const BlastFlash& b) { return b.age >= b.maxAge; });
    }

    static void updatePiecesAndParticles(SpasBallisticsWorld& w, float dt) {
        for (auto& piece : w.pieces) {
            piece.age += dt;
            if (!piece.settled) {
                piece.vel.y -= 14.5f * dt;
                piece.pos += piece.vel * dt;
                piece.rot += piece.angVel * dt;

                bool wallBounce = false;
                w.level.collideFragment(piece.pos, piece.vel, piece.restRadius, wallBounce);
                if (wallBounce && render::length(piece.vel) > 0.9f) {
                    w.audio.play3D("limb_thud", piece.pos, 0.65f);
                }

                if (piece.pos.y <= piece.restRadius) {
                    piece.pos.y = piece.restRadius;
                    const float impactSpeed = std::abs(piece.vel.y);
                    if (!piece.playedImpactSound && impactSpeed > 0.6f) {
                        piece.playedImpactSound = true;
                        w.audio.play3D("limb_thud", piece.pos, std::clamp(impactSpeed * 0.22f, 0.35f, 1.0f));
                    }
                    if (!piece.spawnedPool) {
                        piece.spawnedPool = true;
                        if (piece.pieceKind != 2) {
                            VividGoreSpawner::spawnBloodPool(
                                w.bloodPools, {piece.pos.x, 0.018f, piece.pos.z},
                                piece.pieceKind == 1 ? 0.24f : 0.36f, w.rng);
                        }
                    }
                    piece.vel.y = -piece.vel.y * 0.22f;
                    piece.vel.x *= 0.56f;
                    piece.vel.z *= 0.56f;
                    piece.angVel = piece.angVel * 0.50f;
                    if (std::abs(piece.vel.y) < 0.25f &&
                        std::hypot(piece.vel.x, piece.vel.z) < 0.22f) {
                        piece.vel = {};
                        piece.angVel = {};
                        piece.settled = true;
                    }
                }
            }
        }

        for (auto& pool : w.bloodPools) {
            if (pool.currentRadius < pool.targetRadius) {
                pool.currentRadius = std::min(pool.targetRadius, pool.currentRadius + dt * 0.34f);
            }
        }
        for (auto& p : w.particles) {
            p.age += dt;
            p.vel.y -= 13.5f * dt;
            p.pos += p.vel * dt;
            if (p.pos.y < 0.015f) {
                p.pos.y = 0.015f;
                p.vel = {};
            }
        }
        std::erase_if(w.particles, [](const BloodParticle& p) { return p.age >= p.maxAge; });

        for (auto& s : w.sparks) {
            s.age += dt;
            s.vel.y -= 9.5f * dt;
            s.pos += s.vel * dt;
        }
        std::erase_if(w.sparks, [](const SparkParticle& s) { return s.age >= s.maxAge; });
    }
};

} // namespace aiverse::demo::anatomy_fps
