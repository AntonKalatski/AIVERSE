#pragma once
// Unified Schism Ballistics & Plane-Slicer dispatch across ALL 5 weapons
// (5.56 Carbine, SPAS-12 Buckshot, SPAS-12 Slug, M67 Frag Grenade, Schism Slicer)
// and ALL 5 range target archetypes (Humanoid VIVID, Combat Mech, 8-Legged Spider,
// Tempered Glass Pane, Destructible Concrete Wall), plus Box3D debris/explosion physics.

#include "CombatMechActor.h"
#include "DemoSceneState.h"
#include "DestructiblePropActor.h"
#include "SchismPhysicsWorld.h"
#include "SofArenaLevel.h"
#include "SpasArmoryTypes.h"
#include "SpasAudioSystem.h"
#include "SpiderArachnidActor.h"
#include "VividEnemyActor.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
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
    gfx::Device& device;
    render::Renderer3D* renderer;
    const SchismMaterialBank& materialBank;
    SchismGpuRetirementManager& retirement;
    const SchismProfileSet& profiles;
    const DemoGoreSettings& goreSettings;
    SchismPhysicsWorld& physWorld;
    const SofArenaLevel& level;
    SpasAudioSystem& audio;
    ProjectedSplatterBuffer& splatters;
    std::vector<std::unique_ptr<VividEnemyActor>>& humanoids;
    std::vector<std::unique_ptr<CombatMechActor>>& mechs;
    std::vector<std::unique_ptr<SpiderArachnidActor>>& spiders;
    std::vector<std::unique_ptr<DestructiblePropActor>>& props;
    std::vector<SeveredLimbPiece>& pieces;
    std::vector<BloodParticle>& particles;
    std::vector<BloodPool>& bloodPools;
    std::vector<SparkParticle>& sparks;
    std::vector<ThrownGrenade>& grenades;
    std::vector<BlastFlash>& blastFlashes;
    Random& rng;
    DemoRuntimeTelemetry& telemetry;
};

struct SpasBallistics final {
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
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0025f,
                (static_cast<float>(rng.below(1501)) + 200.0f) * 0.0025f,
                (static_cast<float>(rng.below(2001)) - 1000.0f) * 0.0025f
            };
            s.maxAge = 0.18f + static_cast<float>(rng.below(18)) * 0.01f;
            sparks.push_back(s);
            if (sparks.size() > 160u) {
                sparks.erase(sparks.begin());
            }
        }
    }

    static const char* layerKindName(lib::mechanics::AnatomyLayerKind k) noexcept {
        using namespace lib::mechanics;
        switch (k) {
            case AnatomyLayerKind::Armor:      return "Armor";
            case AnatomyLayerKind::Skin:       return "Skin";
            case AnatomyLayerKind::Flesh:      return "Flesh";
            case AnatomyLayerKind::Bone:       return "Bone";
            case AnatomyLayerKind::Internal:   return "Internal";
            case AnatomyLayerKind::Shell:      return "Shell";
            case AnatomyLayerKind::Mechanical: return "Mech";
        }
        return "Tissue";
    }

    // Executes an exact arbitrary-plane Schism Slicer [5] cut on Glass/Wall props OR Slash-severs targets!
    static void fireSlicer(SpasBallisticsWorld& w, const SlicerPlaneQuery& query) {
        using namespace lib::mechanics;
        ++w.telemetry.simTick;
        w.audio.play2D("slicer_cut", 0.90f);

        // 1) Check Destructible Mesh-Split Props (Tempered Glass & Concrete Wall) first.
        DestructiblePropActor* bestProp = nullptr;
        float bestPropDist = query.maxRangeMeters;
        for (auto& prop : w.props) {
            if (!prop || prop->isObliterated()) continue;
            const PropRayHit ph = prop->raycastAnchored(query.origin, query.aimDir, bestPropDist);
            if (ph.hit && ph.distance < bestPropDist) {
                bestPropDist = ph.distance;
                bestProp = prop.get();
            }
        }
        if (bestProp) {
            const RangePlaneSliceResult sr = bestProp->applyPlaneSliceWithRenderer(
                query, w.device, w.renderer, w.rng);
            if (sr.sliced) {
                ++w.telemetry.totalHits;
                w.telemetry.totalPropShards += sr.shardsCreated;
                if (bestProp->targetKind() == RangeTargetKind::GlassPaneProp) {
                    ++w.telemetry.totalGlassShatters;
                    w.audio.play3D("glass_shatter", sr.impactWorld, 0.92f);
                } else {
                    ++w.telemetry.totalWallSlices;
                    w.audio.play3D("concrete_fracture", sr.impactWorld, 0.92f);
                }
                spawnSparks(w.sparks, w.rng, sr.impactWorld, query.aimDir * -1.0f, 12);
                w.telemetry.lastHitSummary = sr.summary;
                return;
            }
        }

        // 2) Apply high-energy Slash cut aligned to query.planeNormal against live anatomy targets!
        const render::float3 rayEnd = query.origin + query.aimDir * query.maxRangeMeters;
        int totalSevered = 0;
        std::string hitSummary;

        auto applySlashCut = [&](auto& actorList, const AnatomyProfileDef& prof, auto&& handleOutcome) {
            for (auto& actor : actorList) {
                if (!actor || actor->isObliterated()) continue;
                const auto resolved = actor->hitboxSync().resolveRayHits(
                    *actor->anatomyState(), actor->inverseBodyFrameMatrix(),
                    query.origin, rayEnd, AnatomyDamageType::Slash, 1900, 1u, 150, 1400);
                if (!resolved || resolved->empty()) continue;
                auto hits = *resolved;
                const render::float3 localCutN = render::normalize(
                    actor->inverseBodyFrameMatrix().transformDir(query.planeNormal));
                for (auto& h : hits) {
                    h.cutNormal = ActorHitboxSync::toFixedMillimeters(localCutN);
                    h.caliberRadiusMilli = 32;
                }
                const auto stepRes = stepAnatomy(prof, *actor->anatomyState(), w.telemetry.simTick, hits);
                if (!stepRes) continue;
                handleOutcome(*actor, *stepRes);
                ++w.telemetry.totalHits;
                w.telemetry.totalWoundsRecorded += static_cast<int>(stepRes->wounds.size());
                for (const auto& f : stepRes->severedFragments) {
                    if (!f.isGib) ++totalSevered;
                }
                if (hitSummary.empty()) {
                    hitSummary = "Schism Slicer | " + actor->hudStatus().displayName +
                                 " | sever=" + std::to_string(stepRes->severedFragments.size());
                }
            }
        };

        applySlashCut(w.humanoids, w.profiles.humanoidEffective, [&](VividEnemyActor& a, const AnatomyStepResult& r) {
            const auto o = a.applyAnatomyOutcome(
                w.profiles.humanoidEffective, r, w.goreSettings, &w.physWorld, w.level,
                w.splatters, w.pieces, w.particles, w.bloodPools, w.rng);
            if (o.anyCleanSever || o.anyGib) w.audio.play3D("dismember", o.mainImpactWorld, 1.0f);
            else w.audio.play3D("flesh_hit", o.mainImpactWorld, 0.9f);
        });
        applySlashCut(w.mechs, w.profiles.combatMech, [&](CombatMechActor& a, const AnatomyStepResult& r) {
            const auto o = a.applyAnatomyOutcome(
                r, w.device, w.materialBank, &w.physWorld, &w.retirement, w.level, w.splatters, w.rng);
            spawnSparks(w.sparks, w.rng, o.mainImpactWorld, query.aimDir * -1.0f, 16);
            w.audio.play3D((o.anyCleanSever || o.anyArmorBroken) ? "mech_hydraulic_snap" : "armor_hit", o.mainImpactWorld, 1.0f);
        });
        applySlashCut(w.spiders, w.profiles.spiderArachnid, [&](SpiderArachnidActor& a, const AnatomyStepResult& r) {
            const auto o = a.applyAnatomyOutcome(r, &w.physWorld, w.level, w.splatters, w.rng);
            w.audio.play3D(o.anyCleanSever ? "chitin_crack" : "flesh_hit", o.mainImpactWorld, 0.95f);
        });

        w.telemetry.totalSevered += totalSevered;
        w.telemetry.peakPieces = std::max(w.telemetry.peakPieces, w.pieces.size() + w.physWorld.dynamicShardCount());
        w.telemetry.lastHitSummary = hitSummary.empty()
            ? "Schism Slicer: no target in cut beam"
            : hitSummary;
    }

    static void fireBallisticWeapon(SpasBallisticsWorld& w,
                                    const render::float3& playerPos,
                                    const render::quat& camRot,
                                    ArmoryWeaponKind weapon) {
        using namespace lib::mechanics;
        ++w.telemetry.simTick;

        const bool isCarbine = (weapon == ArmoryWeaponKind::TacticalCarbine);
        const bool isSlug = (weapon == ArmoryWeaponKind::SpasSlug);
        const bool isBuckshot = !isCarbine && !isSlug;
        const bool isArcade = (w.goreSettings.preset == DamageRealismPreset::ArcadeSof);
        const bool isDeepFlesh = (w.goreSettings.preset == DamageRealismPreset::DeepWoundsFlesh);

        // Distinct weapon-specific audio (Carbine NEVER plays shotgun boom!).
        w.audio.play2D(armoryWeaponSpec(weapon).fireAudio, 1.0f);

        const render::float3 eyePos{playerPos.x, playerPos.y + 1.62f, playerPos.z};
        const render::float3 forward = camRot.rotate({0, 0, -1});
        const render::float3 right = camRot.rotate({1, 0, 0});
        const render::float3 up = camRot.rotate({0, 1, 0});

        const int pelletCount = isBuckshot ? 9 : 1;
        const float spreadAngle = isBuckshot ? 0.052f : 0.0f;
        const int32_t basePower = isCarbine ? 210 : (isSlug ? (isArcade ? 980 : 760) : (isArcade ? 210 : 125));
        const int32_t caliberMm = isCarbine ? 11 : (isSlug ? (isDeepFlesh ? 34 : 24) : (isDeepFlesh ? 16 : 11));
        const int32_t impulseMilli = isCarbine ? 820 : (isSlug ? 1480 : 1020);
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
                const float ringAngle = static_cast<float>(p - 1) * (6.2831853f / static_cast<float>(pelletCount - 1));
                const float jitter = 0.58f + static_cast<float>(w.rng.below(420)) * 0.001f;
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

        // 1) Resolve hits against VIVID Humanoids (using cached ActorHitboxSync!).
        for (auto& enemy : w.humanoids) {
            if (!enemy || enemy->isObliterated()) continue;
            const float targetDist = render::length(enemy->worldPos() - playerPos);
            const int32_t distPower = (isBuckshot && !isArcade && targetDist < 3.2f)
                ? static_cast<int32_t>(basePower + 55)
                : basePower;

            std::vector<AnatomyHitInput> rawPelletHits;
            for (const auto& pr : pellets) {
                const auto resolved = enemy->hitboxSync().resolveRayHits(
                    *enemy->anatomyState(), enemy->inverseBodyFrameMatrix(),
                    eyePos, eyePos + pr.dir * pr.maxDist,
                    AnatomyDamageType::Ballistic, distPower, penetrations, 300, impulseMilli);
                if (resolved) {
                    for (auto h : *resolved) {
                        h.caliberRadiusMilli = caliberMm;
                        rawPelletHits.push_back(h);
                    }
                }
            }

            std::vector<AnatomyHitInput> enemyHits;
            if (isBuckshot && !isArcade && targetDist >= 3.2f) {
                std::map<int64_t, int> perZoneCount;
                for (const auto& h : rawPelletHits) {
                    if (perZoneCount[h.zoneId] < 4) {
                        enemyHits.push_back(h);
                        ++perZoneCount[h.zoneId];
                    }
                }
            } else {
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
                const auto blast = enemy->hitboxSync().resolveBlastHits(
                    *enemy->anatomyState(), enemy->inverseBodyFrameMatrix(),
                    blastWorld, policyMilli(450), AnatomyDamageType::Explosive, 920, 1500);
                if (blast) {
                    for (auto bh : *blast) {
                        bh.caliberRadiusMilli = 44;
                        enemyHits.push_back(bh);
                    }
                }
            }

            if (enemyHits.empty()) continue;
            const auto res = stepAnatomy(w.profiles.humanoidEffective, *enemy->anatomyState(), w.telemetry.simTick, enemyHits);
            if (!res) continue;

            const auto outcome = enemy->applyAnatomyOutcome(
                w.profiles.humanoidEffective, *res, w.goreSettings, &w.physWorld, w.level,
                w.splatters, w.pieces, w.particles, w.bloodPools, w.rng);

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
                if (const auto zIt = w.profiles.humanoidEffective.zones.find(h.zoneId);
                    zIt != w.profiles.humanoidEffective.zones.end() && hitZoneNames.size() < 44u) {
                    if (hitZoneNames.find(zIt->second.name) == std::string::npos) {
                        if (!hitZoneNames.empty()) hitZoneNames += ", ";
                        hitZoneNames += zIt->second.name;
                    }
                }
            }
        }

        // 2) Resolve hits against Combat Mechs (6-DOF OBB hitboxes + Voronoi armor plate shatter!).
        for (auto& mech : w.mechs) {
            if (!mech || mech->isObliterated()) continue;
            std::vector<AnatomyHitInput> mechHits;
            for (const auto& pr : pellets) {
                const auto resolved = mech->hitboxSync().resolveRayHits(
                    *mech->anatomyState(), mech->inverseBodyFrameMatrix(),
                    eyePos, eyePos + pr.dir * pr.maxDist,
                    AnatomyDamageType::Ballistic, basePower, penetrations, 220, impulseMilli);
                if (resolved) {
                    for (auto h : *resolved) {
                        auto it = std::find_if(mechHits.begin(), mechHits.end(),
                            [&](const AnatomyHitInput& e) { return e.zoneId == h.zoneId; });
                        if (it == mechHits.end()) mechHits.push_back(h);
                        else it->amount = static_cast<int32_t>(std::min<int64_t>(
                            int64_t(it->amount) + int64_t(h.amount), kAnatomyMaxLayerIntegrity));
                    }
                }
            }
            if (mechHits.empty()) continue;
            const auto res = stepAnatomy(w.profiles.combatMech, *mech->anatomyState(), w.telemetry.simTick, mechHits);
            if (!res) continue;
            const auto o = mech->applyAnatomyOutcome(
                *res, w.device, w.materialBank, &w.physWorld, &w.retirement, w.level, w.splatters, w.rng);
            spawnSparks(w.sparks, w.rng, o.mainImpactWorld, forward * -1.0f, o.anyArmorBroken ? 18 : 10);
            if (o.anyArmorBroken) anyArmorShattered = true;
            if (o.anyCleanSever || o.anyGib || o.anyArmorBroken) {
                w.audio.play3D("mech_hydraulic_snap", o.mainImpactWorld, 1.0f);
            } else {
                w.audio.play3D("armor_hit", o.mainImpactWorld, 0.95f);
            }
            totalZonesHit += static_cast<int>(mechHits.size());
            totalWounds += static_cast<int>(res->wounds.size());
            totalFractures += static_cast<int>(res->fractures.size());
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGibs;
                else ++totalSevered;
            }
            for (const auto& h : mechHits) {
                if (const auto zIt = w.profiles.combatMech.zones.find(h.zoneId);
                    zIt != w.profiles.combatMech.zones.end() && hitZoneNames.size() < 44u) {
                    if (hitZoneNames.find(zIt->second.name) == std::string::npos) {
                        if (!hitZoneNames.empty()) hitZoneNames += ", ";
                        hitZoneNames += zIt->second.name;
                    }
                }
            }
        }

        // 3) Resolve hits against 8-Legged Spiders (live hip->foot IK capsule hitboxes!).
        for (auto& spider : w.spiders) {
            if (!spider || spider->isObliterated()) continue;
            std::vector<AnatomyHitInput> spHits;
            for (const auto& pr : pellets) {
                const auto resolved = spider->hitboxSync().resolveRayHits(
                    *spider->anatomyState(), spider->inverseBodyFrameMatrix(),
                    eyePos, eyePos + pr.dir * pr.maxDist,
                    AnatomyDamageType::Ballistic, basePower, penetrations, 250, impulseMilli);
                if (resolved) {
                    for (auto h : *resolved) {
                        auto it = std::find_if(spHits.begin(), spHits.end(),
                            [&](const AnatomyHitInput& e) { return e.zoneId == h.zoneId; });
                        if (it == spHits.end()) spHits.push_back(h);
                        else it->amount = static_cast<int32_t>(std::min<int64_t>(
                            int64_t(it->amount) + int64_t(h.amount), kAnatomyMaxLayerIntegrity));
                    }
                }
            }
            if (spHits.empty()) continue;
            const auto res = stepAnatomy(w.profiles.spiderArachnid, *spider->anatomyState(), w.telemetry.simTick, spHits);
            if (!res) continue;
            const auto o = spider->applyAnatomyOutcome(*res, &w.physWorld, w.level, w.splatters, w.rng);
            if (o.anyCleanSever || o.anyGib || o.anyFracture) {
                w.audio.play3D("chitin_crack", o.mainImpactWorld, 1.0f);
            } else {
                w.audio.play3D("flesh_hit", o.mainImpactWorld, 0.85f);
            }
            totalZonesHit += static_cast<int>(spHits.size());
            totalWounds += static_cast<int>(res->wounds.size());
            totalFractures += static_cast<int>(res->fractures.size());
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGibs;
                else ++totalSevered;
            }
            for (const auto& h : spHits) {
                if (const auto zIt = w.profiles.spiderArachnid.zones.find(h.zoneId);
                    zIt != w.profiles.spiderArachnid.zones.end() && hitZoneNames.size() < 44u) {
                    if (hitZoneNames.find(zIt->second.name) == std::string::npos) {
                        if (!hitZoneNames.empty()) hitZoneNames += ", ";
                        hitZoneNames += zIt->second.name;
                    }
                }
            }
        }

        // 4) Resolve hits against Destructible Mesh-Split Props (Tempered Glass & Concrete Wall).
        int propShardsNew = 0;
        std::string propSummary;
        if (totalZonesHit == 0 && !w.props.empty()) {
            const float propImpulse = isSlug ? 5.6f : (isBuckshot ? 4.4f : 3.4f);
            DestructiblePropActor* bestProp = nullptr;
            PropRayHit bestHit;
            bestHit.distance = pellets[0].maxDist;
            for (auto& prop : w.props) {
                if (!prop || prop->isObliterated()) continue;
                const PropRayHit ph = prop->raycastAnchored(eyePos, forward, bestHit.distance);
                if (ph.hit && ph.distance < bestHit.distance) {
                    bestHit = ph;
                    bestProp = prop.get();
                }
            }
            if (bestProp) {
                const PropImpactResult pir = bestProp->applyBallisticImpact(
                    bestHit, forward, propImpulse, w.device, w.renderer, w.rng);
                if (pir.fractured) {
                    propShardsNew += pir.newDynamicShards;
                    ++w.telemetry.totalHits;
                    w.telemetry.totalPropShards += pir.newDynamicShards;
                    if (bestProp->targetKind() == RangeTargetKind::GlassPaneProp) {
                        ++w.telemetry.totalGlassShatters;
                        w.audio.play3D("glass_shatter", pir.impactWorld, 1.0f);
                    } else {
                        ++w.telemetry.totalWallSlices;
                        w.audio.play3D("concrete_fracture", pir.impactWorld, 1.0f);
                    }
                    spawnSparks(w.sparks, w.rng, pir.impactWorld, bestHit.normalWorld, 8);
                    propSummary = pir.summary;
                }
            }
        }

        // 5) Shoot dynamic Box3D shards (glass/concrete/metal/chitin) via Box3D broadphase raycast!
        int boxShardsKicked = 0;
        if (totalZonesHit == 0 && propShardsNew == 0) {
            const SchismShardRaycastHit sHit = w.physWorld.raycastShards(eyePos, forward, pellets[0].maxDist);
            if (sHit.hit) {
                const float kick = isSlug ? 14.0f : (isCarbine ? 6.0f : 9.5f);
                (void)w.physWorld.applyShardImpulse(sHit.shardId, forward * kick + render::float3{0, 2.2f, 0}, sHit.point);
                ++boxShardsKicked;
                ++w.telemetry.floorPieceHits;
                if (sHit.material == SchismPhysicsMaterial::Glass) {
                    w.audio.play3D("glass_shatter", sHit.point, 0.55f, 1.15f);
                } else if (sHit.material == SchismPhysicsMaterial::Metal) {
                    w.audio.play3D("ricochet", sHit.point, 0.80f);
                    spawnSparks(w.sparks, w.rng, sHit.point, sHit.normal, 7);
                } else {
                    w.audio.play3D("concrete_fracture", sHit.point, 0.55f);
                }
            }
        }

        // 6) Shoot severed organic limbs & floor gib chunks.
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
                        (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.0012f,
                        1.1f + static_cast<float>(w.rng.below(1000)) * 0.0010f,
                        (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.0012f
                    };
                    pc.angVel = {
                        (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f,
                        (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f,
                        (static_cast<float>(w.rng.below(2001)) - 1000.0f) * 0.010f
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
            w.telemetry.floorPieceHits += floorLimbsShredded + floorChunksKicked;
        }

        w.telemetry.peakPieces = std::max(w.telemetry.peakPieces, w.pieces.size() + w.physWorld.dynamicShardCount());

        const char* wName = armoryWeaponShortName(weapon);
        if (propShardsNew > 0) {
            w.telemetry.lastHitSummary = std::string(wName) + " | " + propSummary;
        } else if (totalZonesHit == 0 && floorLimbsShredded == 0 && floorChunksKicked == 0 && boxShardsKicked == 0) {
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
            w.telemetry.lastHitSummary = std::string(wName) + ": cover/miss";
        } else if (totalZonesHit == 0) {
            w.telemetry.lastHitSummary = std::string(wName) +
                " | Debris hit (shred=" + std::to_string(floorLimbsShredded) +
                ", kicked=" + std::to_string(floorChunksKicked + boxShardsKicked) + ")";
        } else {
            w.telemetry.totalHits += totalZonesHit;
            w.telemetry.totalWoundsRecorded += totalWounds;
            w.telemetry.totalSevered += totalSevered + totalGibs;
            w.telemetry.lastHitSummary = std::string(wName) +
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
        ++w.telemetry.simTick;
        w.audio.play3D("blast_boom", center, 1.0f);
        w.blastFlashes.push_back({center, 0.0f, 0.34f});
        spawnSparks(w.sparks, w.rng, center + render::float3{0, 0.2f, 0}, {0, 1, 0}, 22);

        // Native Box3D radial shockwave across ragdolls & dynamic fractured shards!
        w.physWorld.applyExplosion(center, 4.8f, 1.8f, 18.0f);

        int totalSev = 0;
        int totalGib = 0;
        int totalPropBlast = 0;

        for (auto& enemy : w.humanoids) {
            if (!enemy || render::length(enemy->worldPos() - center) > 5.0f) continue;
            const auto hits = enemy->hitboxSync().resolveBlastHits(
                *enemy->anatomyState(), enemy->inverseBodyFrameMatrix(),
                center, policyMilli(4200), AnatomyDamageType::Explosive, 1650, 1800);
            if (!hits || hits->empty()) continue;
            auto blastHits = *hits;
            for (auto& bh : blastHits) bh.caliberRadiusMilli = 48;
            const auto res = stepAnatomy(w.profiles.humanoidEffective, *enemy->anatomyState(), w.telemetry.simTick, blastHits);
            if (!res) continue;
            const auto outcome = enemy->applyAnatomyOutcome(
                w.profiles.humanoidEffective, *res, w.goreSettings, &w.physWorld, w.level,
                w.splatters, w.pieces, w.particles, w.bloodPools, w.rng);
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

        for (auto& mech : w.mechs) {
            if (!mech || render::length(mech->worldPos() - center) > 5.5f) continue;
            const auto hits = mech->hitboxSync().resolveBlastHits(
                *mech->anatomyState(), mech->inverseBodyFrameMatrix(),
                center, policyMilli(4500), AnatomyDamageType::Explosive, 1800, 2200);
            if (!hits || hits->empty()) continue;
            const auto res = stepAnatomy(w.profiles.combatMech, *mech->anatomyState(), w.telemetry.simTick, *hits);
            if (!res) continue;
            (void)mech->applyAnatomyOutcome(
                *res, w.device, w.materialBank, &w.physWorld, &w.retirement, w.level, w.splatters, w.rng);
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGib; else ++totalSev;
            }
        }

        for (auto& spider : w.spiders) {
            if (!spider || render::length(spider->worldPos() - center) > 5.0f) continue;
            const auto hits = spider->hitboxSync().resolveBlastHits(
                *spider->anatomyState(), spider->inverseBodyFrameMatrix(),
                center, policyMilli(4200), AnatomyDamageType::Explosive, 1450, 1600);
            if (!hits || hits->empty()) continue;
            const auto res = stepAnatomy(w.profiles.spiderArachnid, *spider->anatomyState(), w.telemetry.simTick, *hits);
            if (!res) continue;
            (void)spider->applyAnatomyOutcome(*res, &w.physWorld, w.level, w.splatters, w.rng);
            for (const auto& f : res->severedFragments) {
                if (f.isGib) ++totalGib; else ++totalSev;
            }
        }

        for (auto& prop : w.props) {
            if (!prop || prop->isObliterated()) continue;
            totalPropBlast += prop->applyBlastImpact(center, 4.4f, w.device, w.renderer, w.rng);
        }
        w.telemetry.totalPropShards += totalPropBlast;
        w.telemetry.totalSevered += totalSev + totalGib;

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
        w.telemetry.lastHitSummary = "M67 Frag Blast | sev=" + std::to_string(totalSev) +
                                     " | gib=" + std::to_string(totalGib) +
                                     (totalPropBlast > 0 ? (" | shards=" + std::to_string(totalPropBlast)) : "");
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
        // Play material-appropriate impact sounds from Box3D dynamic shard collisions.
        for (const auto& ch : w.physWorld.contactHits()) {
            const float vol = std::clamp(ch.approachSpeed * 0.14f, 0.28f, 0.88f);
            if (ch.material == SchismPhysicsMaterial::Glass) {
                w.audio.play3D("glass_shatter", ch.point, vol * 0.65f, 1.22f);
            } else if (ch.material == SchismPhysicsMaterial::Metal) {
                w.audio.play3D("ricochet", ch.point, vol * 0.75f, 0.85f);
            } else if (ch.material == SchismPhysicsMaterial::Concrete) {
                w.audio.play3D("concrete_fracture", ch.point, vol * 0.60f, 1.05f);
            } else {
                w.audio.play3D("limb_thud", ch.point, vol * 0.70f);
            }
        }
        w.physWorld.clearContactHits();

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
