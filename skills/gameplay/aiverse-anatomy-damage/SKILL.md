---
name: aiverse-anatomy-damage
description: Deterministic layered anatomical damage, bone fractures, cascading limb severing, overkill gibbing, limb capability loss, CombatShape ray-penetration and blast queries, wounds-disease bridge and optional ECS persistence.
---

# Anatomy damage and dismemberment

Use this skill when entities need data-driven body-part hierarchies with tissue or armour layers, fractures, cascading limb detachment, overkill gibbing, or per-limb functional loss (locomotion drop to crawling, grip/mount disarming, vital-zone lethality). Every profile is data-driven: humanoids, multi-legged creatures and modular vehicles share the same code without genre branches.

## Headers and build target

- Umbrella header (pure simulation): `libraries/include/aiverselib/mechanics/anatomy/Anatomy.h` (`#include <aiverselib/mechanics/anatomy/Anatomy.h>`)
- Component headers (Archon-style small classes):
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyTypes.h`
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyBuilder.h` (`AnatomyProfileBuilder`, `AnatomyProfileValidator`, `AnatomyLayerFactory`, `makeAnatomyBodyState`)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyGeometry.h` (`AnatomyHitResolver`: ray penetration, radial blast, cut-angle alignment over `CombatShape`)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyPipeline.h` (`AnatomyDamagePipeline`, `IAnatomyLayerDamagePolicy`, `LayeredFleshDamagePolicy`, `IAnatomyOutcomePass`, `WoundEmissionPass`, `AnatomyRepairService`, `stepAnatomy`)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyWoundAndSupport.h` (`AnatomyWoundHelper`, `AnatomySupportEvaluator`: persistent local entry/exit wound records and morphology-agnostic support/balance/limp/impact telemetry)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyData.h` (`AnatomyJsonReader`, `readAnatomyProfile`)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyPersistence.h` (`AnatomySerializer::store`/`restore`, `saveAnatomy`, `loadAnatomy`, `anatomyHash`, `storeAnatomy`, `restoreAnatomy`)
  - `libraries/include/aiverselib/mechanics/anatomy/AnatomyWoundsBridge.h` (`AnatomyWoundsBridge::buildRequests` for `engine/mechanics/WoundsDisease.h`)
- Optional ECS adapter: `libraries/include/aiverselib/mechanics/anatomy/AnatomyEcs.h` (`AnatomyProfileRegistry`, `AnatomyBodyComponent`, `AnatomyCommandQueue`, `AnatomyTickEventLog`, `AnatomyEcsSystem`)
- Build selection: CMake target `AIVERSE::lib_anatomy_damage` (links `aiverse_engine`, depends on `combat-actions` and `wounds-disease`); native OBJECT modules call `aiverse_native_use_libraries(target anatomy-damage)`.

## Data first (presets and JSON schema)

Start from the three validated example profiles under `examples/libraries/mechanics/anatomy/`:

- `examples/libraries/mechanics/anatomy/humanoid_sof.json` — 14-zone single-layer zonal dismemberment aligned with canonical VIVID figure joints (`pelvis`, `spine_01`, `spine_03`, `head`, `upperarm_l/r`, `lowerarm_l/r`, `hand_l/r`, `thigh_l/r`, `calf_l/r`).
- `examples/libraries/mechanics/anatomy/humanoid_flesh.json` — matching 14-zone multi-layer tissue model (`armor -> skin -> flesh -> bone`) aligned with the same VIVID joints, with damage-type multipliers, pass-through trauma, fractures, cross-cut severing and overkill gibs.
- `examples/libraries/mechanics/anatomy/combat_mech.json` — modular vehicle hierarchy with `regrowable: true` weapon mounts and struts for hangar reattachment.
- Headless executable example: `examples/libraries/mechanics/anatomy/AnatomyExample.cpp`.
- Interactive 3D FPS reference demo (opt-in `AIVERSE_BUILD_ANATOMY_FPS_DEMO=ON`): `demos/anatomy-fps-spas/` — binds `AIVERSE::lib_anatomy_damage` to native VIVID 3D actors, localized per-actor `ModelDraw::vertexOverride` + `AlphaMode::Mask` bullet holes/cutout cavities (`VividWoundDeformer.h`), biomechanical limp/IK collapse (`VividEnemyPose.h`), articulated Box3D ragdoll via `blendPhysicalPose` (`VividRagdoll.h`), 3 realism presets (`Realistic Tactical`, `Deep Wounds / FLESH`, `Arcade SoF`), 4 weapons (`1-4`), 4 reaction modes, verbatim JSON fallback (`EmbeddedAnatomyPresets.h`), pause-only control menu and canonical `InputFlow` (`AIVERSE::InputFlow`).

`AnatomyJsonReader::parse` rejects unknown keys, fractional numbers, invalid enums, out-of-range milli-units and hierarchy cycles with path-qualified `JsonError`.

## Tick order and authority boundaries

1. **Hit resolution:** supply direct `AnatomyHitInput` records (from a host collider or `CombatActions`), or call `AnatomyHitResolver::resolveRayHits` / `resolveBlastHits` over each zone's `CombatShape` (detached and gibbed zones are skipped automatically). For animated actors, either transform each zone's `CombatShape` from the live rendered skeleton matrices or query in a frozen combat pose. For `Slash` hits, cross-cut sever bonuses require both a perpendicular swing `direction` and (when non-zero) a `cutNormal` aligned with the zone's `localBoneAxis`. Each `AnatomyHitInput` is processed sequentially in deterministic order; hosts that combine simultaneous shotgun pellets into one hit produce higher single-stroke overkill than submitting per-pellet hits separately.
2. **External DoT:** thermal, acid or bleed timers belong to `status-effects` or `wounds-disease`; feed per-tick thermal/acid damage in as ordinary `AnatomyHitInput` hits.
3. **Authoritative step:** call `stepAnatomy(profile, state, tick, hits, repairs)` once per strictly increasing tick, or register `AnatomyEcsSystem::addSystem(sim, "anatomy.damage", callback)`. Setting `state.dead = true` does not block subsequent hits: corpse dismemberment and gibbing remain permitted until the host stops submitting hits.
4. **Apply outputs to existing owners:**
   - Apply `result.totalBodyDamage` and `result.fatal` to the canonical health owner (`HitPointsComponent` / `DamageQueue`).
   - Drive movement, limp/tilt, crawling, knockdown, stagger, collapse/ragdoll handover and weapon drops from `result.capabilities` (`slotsMilli`, `crawling`, `knockedDown`, `staggered`, `disarmedSlots`, and morphology-agnostic `support`: `totalSupportZones`, `intactSupportZones`, `balanceShiftMilli`, `limpFactorMilli`, `collapseReason`, `disabledSupportZoneIds`, `lastImpactDirection` — works uniformly across bipeds, quadrupeds, spiders, mechs, winged creatures and vehicles).
   - Tune realism/gore policy per profile or at runtime via `AnatomyProfileDef::damageConfig` (`allowDismemberment`, `allowGibbing`, `allowExitWounds`, `allowCavityWounds`, `severThresholdScaleMilli`, `gibThresholdScaleMilli`, `woundRadiusScaleMilli`, `maxGibChunksPerZone`) and `maxPersistentWounds`.
   - Forward `AnatomyWoundsBridge::buildRequests(profile, bodyId, result)` to `stepHealth` in `engine/mechanics/WoundsDisease.h`.
   - Feed `result.wounds`, `result.retiredWoundIds`, `result.hiddenZoneIds`, `result.stumpCaps`, `result.severedFragments`, `result.retiredFragments` and `result.surfaceCues` to presentation only (VIVID mesh cutout wounds/decals, IK/Box3D ragdoll via `blendPhysicalPose`, SpectraFX).
   - Route all interactive aiming, firing, camera and UI controls strictly through canonical `InputFlow` (`skills/ui/aiverse-input/SKILL.md`, `AIVERSE::InputFlow` + `platform::InputFlowAdapter`) — never dispatch raw platform or DOM events directly into gameplay or ECS.
5. **Repairs and prosthetics:** submit `AnatomyRepairCommand` (`HealLayer`, `RepairArmor`, `ReattachZone`). `ReattachZone` succeeds only when `zone.regrowable` is true and the parent zone is alive. When repairs or reattachments restore every `vital` zone to an alive state with positive structural integrity, `state.dead` clears to `false`.

## Determinism and persistence

- Simulation uses Q47.16 `Fixed` and integer arithmetic, ordered maps and an explicit PCG32 stream stored inside `AnatomyBodyState`.
- Invalid inputs, repeated ticks or backward ticks return `std::nullopt` and leave state untouched.
- Persist `AnatomyBodyState` via `saveAnatomy` / `loadAnatomy` (v1 format preserved when `maxPersistentWounds == 0`, v2 format when persistent wounds are enabled; reserved save record kinds `136..143` in `docs/mechanics-packages.md`) and hash with `anatomyHash`. For ECS hosts, call `AnatomyEcsSystem::registerPersistence(sim)` during `GameModule::setup` to register `"anatomy.body"` v1 and `"anatomy.queue"` v1 for save v10 and COW rollback.

## Validation and limits

- Unit and preset suite: CTest `library_anatomy_damage` (`tests/libraries/anatomy_tests.cpp`) and `library_anatomy_example` (`examples/libraries/mechanics/anatomy/AnatomyExample.cpp`).
- Cross-genre ECS proof: CTest `ecs_cross_genre_anatomy_test` (`tests/ecs_cross_genre_anatomy_test.cpp`).
- Catalog and layer checks: `python3 tools/libraries/catalog.py check`, `python3 tools/skills/catalog.py check`, `python3 tools/skills/audit.py --strict`, `python3 tools/layers/check_layers.py`.
- Limits: this library is pure deterministic simulation; it does not slice arbitrary triangle meshes at runtime, own ragdoll physics or mutate renderer GPU buffers directly.
