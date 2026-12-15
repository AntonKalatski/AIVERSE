# TerraWeave Caverns — mandatory AIVERSE area rules

This is the Caverns-specific supplement to the modular root `AGENTS.md`. Follow *all* common contracts in `docs/agents/contracts/`, particularly architecture, world ownership, reuse, workflow and build/testing. Read `skills/world/aiverse-terraweave-caverns/SKILL.md`, `skills/world/aiverse-pathfinding/SKILL.md`, `docs/nav.md`, and the latest applicable `docs/agent-handoffs/caverns-stage*-2026-11-24.md` before changing cave code.

## Source and resource ownership

- The authoritative signed-centimetre SDF is immutable and versioned. Cave geometry, streaming, physics collision, native navigation and GPU visuals must derive from one committed epoch. CPU worker completion does not ACK gameplay publication.
- Cave CPU/streaming/physics APIs live in `engine/world/TerraWeaveCaverns*.h`; presentation GPU ownership lives in `engine/render/TerraWeaveCaverns*.h`. Do not invent new genre-specific cave streams or duplicate owners. Retain GPU resources until genuine completion proof; STRATA sidecars still need explicit idle in Stage38.
- `CaveGameplayRuntimeFrame` coordinates stream and all-owner publication with a real exclusive game-world barrier. On partial native commit failure, quarantine and rebuild from the last-good authored SDF. Preview-only `GameClient` / `HostedClient` rendering is NOT an authoritative Box3D/SpatialWorld/NavMesh commit.
- The existing `engine/net/server/Server.h` is a lockstep **input relay**, not a simulation host. Do not install GPU, Box3D or a second SDF authority in that server.

## Algorithm-neutral navigation

- The generic implementations of graph A*, Dijkstra, HPA-style search and Flow Fields live under `engine/nav`. Caverns provides the common SDF navigation data provider, 3D grid, portals, integer costs, dirty-range events, adapters and custom solver registration. Native NavMesh is just one optional solver. Do not copy pathfinders into Caverns, actor, FPS or RTS.
- Existing `game::MapGrid` A*/HPA*/Flow/Hybrid remain specialized to 2D path-layer state; they have not been migrated to generic 3D cave graphs. Do not claim otherwise.
- Stage43 ECS navigation persists `CaveRouteFollower` schema v2 and `CaveRouteIntent` v1 with SDF/environment epochs and rollback invalidation. NEREID and PHYSIS are read from the same frozen authoritative ECS World rather than duplicated water/weather simulations. Box3D float queries must not be treated as deterministic across cross-platform lockstep peers.
- Stage44 `engine/nav/GraphRegionCache.h` and `engine/world/TerraWeaveCavernsNavigationRegionCache.h` cache derived 3D adjacency, HPA portals and goal-based flow. Dirty updates rebuild affected graph edges and portal groups; flow integration is invalidated rather than incrementally repaired.

## Stage45 architectural correction (binding)

Stage44 `ActorHost` integration is **superseded and reverted**. `engine/actor/ActorModule.h` and `ActorModule.cpp` returned to their pre-Stage44 contents. Obsolete `engine/nav/CaveActorMotorSteering.h` and ActorHost-specific collision headers were deleted. DO NOT reintroduce actor/genre-specific imports in Caverns or shared nav.

Use `engine/world/TerraWeaveCavernsSpatialRevisionOwner.h` for a generic versioned SpatialWorld collision candidate; publish only with actual native world quiescence and all necessary other-owner coordination. Use `engine/world/CaveEcsSteering.h` to emit a versioned ECS desired-motion intent without writing physical position or velocity. An actual game's existing motor is the **only** position writer. `nav::installCaveRepathSimulation` installs fixed-tick route persistence and repath WITHOUT a Transform follower. Do not install two movement controllers on the same entity. External custom solvers remain valid through `CavePathRouter`.

## Stage handoff and verification

Read `docs/agent-handoffs/caverns-stage45-2026-11-24.md` and later dated handoffs. Stage44 handoff is historical/superseded where it mentions ActorHost. After each stage update the skill and independent handoff, with exact SHA, paths, actual PASS/FAIL/NOT RUN evidence, risks and next work. The Caverns feature branch contains many source changes **not yet natively compiled or acceptance tested**; do not claim them complete. All modular main contracts remain binding, including the Mac quick gate before any merge into main.

## Main sync (2026-11-24)

Main commit `71aa5c93afa5993c4e45ba39f1bf5454343389ea` was merged into Caverns feature commit `6a9c437da0208dc9060da0057d5be93545a32294`. AGENTS.md conflict resolution keeps main's modular entry point and this area-specific file; main remains unchanged.

## Stage46 — motor-neutral ECS integration (2026-11-24)

Use `nav::installCaveMotorNavigationBefore(sim, hooks, position, motorSystem, maxEntities)` from `engine/world/CaveEcsSteering.h` after the real movement system is registered, or `CaveGameplayRuntimeFrame::installMotorNavigationInSimulation`. The installer inserts repath and steering in that order immediately before the uniquely named existing motor and rejects duplicate navigation installation. No actor module, new motor, or position/velocity writer is created. `CaveWorldPositionSource` reads an optional signed-centimetre point from the current const ECS World and entity; do not capture component pointers across rollback. `readCaveTransformPosition` is the default for direct Transform following only; custom positions need no Transform component or collision callback for route search. Actual movement/contact checks remain with the motor.

Use `assignCaveMotorGoal` on an already authorized command/tick to create the route intent, follower and steering request; `cancelCaveMotorGoal` clears intent, `reportCaveMotorBlocked` invalidates the request and queues repath on matching epochs. Consume `caveMotorRequest` only after the producer has run this tick and only against the same committed provider. A missing request means no cave steering. Dynamic-obstacle cache invalidation remains the existing authority's responsibility. Each tick clears old requests, including those outside the rotating deterministic steering budget, missing route, canceled goal, and unavailable published source. Both SDF and environment revisions must match, and waypoint count and coordinates are bounded. If the budget is below entity count, only that tick's selected slots receive movement intent. Restoration invalidates derived caches without rewriting restored persistent route/intent/request bytes; the next tick validates epochs before movement. The component schema versions are unchanged. The authoritative runtime accessor `gameplayNavigationSource()` refuses reads while closed, quarantined or pending nav invalidations. This is an opt-in generic host integration API, not proof of a game-specific motor connection or native world publication. Never use the visual-only preview or lockstep relay as gameplay authority.

Native compile, save/replay, actual motor, physics and GPU acceptance: NOT RUN (features-first sequence). See `docs/agent-handoffs/caverns-stage46-2026-11-24.md`.

## Stage56a — shared GI publication (2026-11-24)

Use `engine/view/game/caverns/TerraWeaveCavernsPlanetGiPublication.h` for real `GiGeometryScene` publication through the existing CPU/GPU GI bridge. It leases exact baseline leaf IDs and globally reserved volume IDs, replaces the actual same-space triangles, and restores original material/geometry on retirement. Bind canonical navigation inputs first; existing GI/nav callbacks must not be overwritten. Require stable body-relative projection, host resource readiness and real exclusive reader barrier. Changed orbital/rebase transforms require coordinated retirement and republish. Never treat a recording-target fixture as GPU evidence. Actual default host wiring, flight/swim integration, surface transition acceptance and native tests remain pending.

## Stage56b — optional shared native host

Use `engine/view/game/caverns/TerraWeaveCavernsPlanetNativeHost.h`: `installPlanetCavesInNativeSimulation` registers existing map authority and canonical navigation in module setup; `CavePlanetCpuNativeHost` / `CavePlanetGpuNativeHost` bind existing Simulation, Box3D, SpatialWorld, GameView and real GI scene/bridge. Supply genuine host exclusion, coverage, baseline GI identity/material/projection and allocation proofs. Call beforeFrame at exclusive owner barrier, admitNativeTick for occupied/requested charts, beforeMotor after canonical capture, then the existing motor once. Restore notifications coalesce and invalidate derived native generation before frame publication; never write GPU state from simulation restore. bindIndirect refuses stale GI; shutdown explicitly, retain owner if it fails. Default GameClient and GameCore remain unmodified; their missing authoritative planetary physics and baseline GI owner must be supplied by a real host. Moving-body/rebase, swim/fly and transitions remain pending. No native tests run in this feature-first stage.


## Stage56c — coordinated GI coordinate transaction (source)

`CavePlanetGiPublication::reproject` / `CavePlanetNativeHost::reprojectGi` use exact fixed body-space cut/volume/original triangles, preserving original material indices, and publish the existing shared scene once with full GI history invalidation. Supply value-captured `CavePlanetGiProject` for all body IDs and `CavePlanetGiOtherProject` for every unleased chunk (explicit identity for unaffected chunks). Call at the existing exclusive frame barrier, before changing presentation coordinates; on refusal retain the old frame and retry. Coordinate light/environment/probe-focus inputs with the actual GI owner before binding; do not change Box3D simulation anchors or navigation revisions. This does not migrate GameClient or create baseline leaves; native host adoption, real GPU, performance and Mac QA remain pending. No new authored schema.


## Stage56d — native terrain GI source and view coordinates

Opt-in `CavePlanetGiBindings::baselineUnowned` + `baselineAlbedo` use exact `PlanetRenderer::captureCaveSurfaceSlots` before native staging; existing baseline geometry must match and missing leaves require host-reserved IDs and proof of no overlapping GI producer. Refusal retains the candidate for retry; restored terrain remains the host's ordinary GI coverage, so the host owns its eviction and ID lifecycle. `CavePlanetGiViewFrame::capture(planet.world(), frame, seconds)` captures the same LENS frame and orbit centers as the terrain renderer. Use `projector()` at construction and `remapFrom(previous, bodyForChunk)` at reprojectGi; the host maps every other GI chunk explicitly (including other independently moving objects via its own callback), coordinates lighting and retains the accepted frame until publication succeeds. No default GameClient adoption; actual native physics host and end-to-end GPU acceptance remain open.


## Stage56e — native volumetric locomotion

`physics::sweepCharacterVelocityOriented` reuses Box3D's capsule mover, true-plane sweep and velocity clipping, with no ground snap, gravity or Scene step. `stepAdmittedCavePlanetVolume` admits current scoped Flying/Swimming routes, checks the actual native proxy/Scene/environment lease, applies the route cap, sweeps, validates the resulting segment and publishes the same proxy/state once. Flying requires the existing host's read-only velocity proposal (zero-G chart orientation supported); Swimming reuses `LocomotionModes` and NEREID depth compatible with PHYSIS up, with caller-owned existing locomotion state, committed only after collision admission. No second ECS position writer, independent flight policy, water solver or new save schema. Host must choose one motor per tick; stateful flight proposals stage state until success. Surface/swim exits, climbing and actual playable host wiring remain separate; native tests not run.


## Stage57a — native cave travel handoff

Opt in to `registerCavePlanetTravel(sim)` before sealing the save schema. `CavePlanetTravel` records occupied region and pending mouth separately from route scope; `cavePlanetTravelPins` augments native host admission and streaming, even after route arrival or cancel. `requestCavePlanetCrossing` is a gameplay command; the existing motor chooses exactly one `cavePlanetTravelMotor` (exterior/interior/crossing). `commitCavePlanetCrossing` uses authoritative position readback, committed cut rim, capsule clearance, current native navigation lease and the actual collision owner's swept-body/exterior-coverage proof, then switches existing route scope without writing transforms. Refusal retains pins; cancel requires safe original-side occupancy proof. `changeCavePlanetTraversal` validates the new profile at current position and goal before replacing the existing route. Native API is not lockstep admission. Optional component changes save manifest; no old-save migration claimed. Actual exterior motor integration and live crossing QA remain pending.


## Stage57b — multi-tick crossing receipts

`CavePlanetTravel` schema v2 retains approach/clearance phase, last accepted tick and authored SDF revision of cap crossing. `advanceCavePlanetCrossing` takes actual swept movement and whole-capsule side proof from the existing motor owner, returns Refused/Approaching/Clearing/Completed. Keep exterior and cave coverage until Completed; refusal requires halt/recovery. A cap crossing alone cannot release occupancy. Entering additionally needs a traversable landing and goal; exiting requires whole-body destination clearance. Reverse crossing resets progress; changed SDF invalidates prior evidence. Use `cavePlanetCrossingGuidance` for chart-local rim approach/clearance targets; not a movement or path solver. No teleport, no native epoch persisted. New save manifest v2, migration/restore verification pending. No default client integration. The legacy one-step commit is for whole-body cleared steps only; use explicit multi-tick API for normal travel.


## Stage57c — staged native motor and traversal selection

`chooseCavePlanetTraversalGoal` selects legal ground/swim/flight for the actual start and goal using committed provider, PHYSIS gravity, NEREID immersion and explicit project capabilities (swim hysteresis; no granted flight). The existing pathfinder still computes the route. `CavePlanetNativeHost::stepCrossing` / `stepAdmittedCavePlanetCrossing` run the existing oriented ground motor or velocity sweep against the same Box3D proxy; require host proof of complete swept envelope and exterior coverage; classify the real capsule; submit motion only after receipt preflight. An irreversible proxy or ECS publication failure quarantines runtime; no false rollback claim. Caller owns exactly one Scene step, authoritative position and staged policy state. No new saved fields. Actual exterior coverage owner, playable host integration, automatic mixed-mode path planning and real QA remain pending.


## Stage58a — single native gameplay motor dispatch

Use `CavePlanetNativeHost::dispatchMotor` from the existing motor system with the bound Simulation/Scene, a tracked `CavePlanetTravel` entity and actual proxy/state. `CavePlanetMotorTickGuard` claims each entity/proxy at most once per physics tick; the same physics tick cannot be reused after the simulation tick advances. Restore clears only the derived dispatch receipt at the host barrier; the project must restore the actual proxy/state. `CavePlanetMotorDispatchInput` provides existing exterior controller, crossing policy/coverage, optional swim/flight capability selection and the one authoritative position publisher/readback. Dispatch routes exterior/crossing/interior, holds unavailable routes, defers mode-change movement until canonical repath, and quarantines on irreversible publication failure. Caller owns Scene::step, existing policy state and idle/gravity behavior. Do not mix direct lower-level motor calls with this dispatch path. No additional persisted state. Native example exposes dispatchPlanetCaveActor; runnable world/exterior coverage and actual QA still pending.


## Stage58b — exterior collision leaf ownership

`CavePlanetExteriorCollision` loads exact finest PlanetRenderer leaves into the existing Box3D/SpatialWorld and shared reserved collider pool. Bind paired borrow/return hooks before constructing native host (set actual exclusive, unownedLeaf, volumeCell and coverage-release proofs separately). Use the same cell allocator; a loan transfers live baseline entries/handles without recreating physics; after cave close restored originals return to the exterior registry. `covers` verifies a supplied complete leaf set using real solid/committed cave owners, not camera visibility. The project must conservatively compute the complete swept envelope leaf set and certify other coverage, reserve global ID/cell namespace, manage exterior streaming and retire safely. No global planet collision coverage or runnable host claim. No new saved data. Tests not run.


## Stage58c — optional native chamber executable

Enable `AIVERSE_ENABLE_PHYSICS=ON` and `AIVERSE_BUILD_CAVERNS_PLANET_DEMO=ON` on desktop, build `aiverse_caverns_planet_demo`. The bounded sealed-chamber example composes actual Surface, Simulation, PHYSIS/NEREID, Box3D, SpatialWorld, exterior registry, PlanetRenderer and CPU GI, uses a scripted native flight route and the single host tick/dispatch. It uses a fixed planet view frame and one local leaf patch, not whole-planet streaming. `--frames N` requests a bounded arrival smoke run; failure returns nonzero. Open-mouth crossing, swimming, dynamic frame, restore and broader coverage remain separate. Source only; not built or run.


## Stage58d1 — portal and swim demo scenarios

The optional native demo accepts `--portal` for authored shaft entry → chamber A* route → return → physical exit, and `--swim` for a separate submerged chamber using actual NEREID sphere water and the shared swim policy. Each uses the same dispatch/Scene, persistent journey phase and locomotion state. Portal motion proves committed region and all finest terrain leaves in its conservative swept envelope; geometry certification or missing coverage refuses rather than creating a fake opening. `--frames N` combines with either scenario. The demo retains fixed view/one bounded patch and scripted controls. These are new source scenarios, not validated runtime evidence. Dynamic frame and synchronized native restore remain pending.


## Stage58d2 — moving planet view

`--moving-view` combines with chamber, portal or swim. Surface owns actual star/planet orbit; the demo follows the body and publishes a discrete translation/rotation of the LENS view origin every 30 simulation ticks while resident. Rendering, body-attached lamp, sun direction, GI geometry and focus use the same frozen frame and time. GI history is fully invalidated per rebase; fixed bounded CPU probe lattice, not continuous scrolling. `exactCavePlanetGiBaselineRemap` maps unleased host baseline vertices directly from canonical body-fixed source, refuses unknown/ambiguous vertices, and never accumulates inverse float drift. ECS checksum, physics tick and SpatialWorld mutation identity must remain unchanged. `--frames N` also requires at least one rebase in moving mode. Source-only, no live acceptance yet.


## Stage58d3 — synchronized native checkpoint

`--restore` saves a bounded versioned checkpoint after an actual Simulation/Scene step, advances 12 ticks, restores ECS and the real airborne/volume actor proxy, then resumes only after native restore proof and rebuilt Caverns generation. In portal mode it captures an in-progress clearance receipt; swim policy is already in ECS. `CaveNativeAirborneCheckpoint` encodes exact controller floats and proxy orientation with bounded Simulation bytes; does not serialize native handles or dynamic bodies. Kinematic drive velocity is cleared at restore while controller velocity is preserved. `CavePlanetNativeHost::setNativeRestoreProof` is required before resuming a restored Simulation; native owner must verify all affected actors/resources at the exclusive barrier. Moving-view rebuild is deferred until restored coverage is ready. Demo frame limit requires actual restore and resumed route completion. Source only; no full physics world serialization or verified replay claimed.

### Stage 6c7k10 — checked flat-world Caverns visibility integration

The actual native Caverns owner can opt into retained source geometry before opening/staging. The existing shard GeometryScene instances retain the same raster Model bytes, including ordinary and portable STRATA paths. A translation-only non-HLOD GeometryScene draw carries one parent translation through ordinary draw, residency demands, portable selection, GPU frontier transforms and debug output; no world instance or simulation coordinate mutation. Caverns uses these actual committed shards, not a reconstruction from collision or SDF, and refuses catalog-only/external ownership, pending graphics stages, uncommitted edits, closed rim barriers, restore/recovery or stale revisions. Existing ordinary draw remains available. The mixed host gains a CheckedGeometry owner route that claims one composite identity and submits each actual disjoint child once, sharing the existing global roster budget. For a nonzero terrain surface epoch, the host now requires exactly one current typed surface-group proof, not only the old scope boolean. makeCaveLumaSceneOwner binds the identical immutable native rim group and terrain binding, actual committed volume revision/physics leases, soil revision, terrain residency and protected cut-tile classification; only terrain fallback owns surface rim triangles, and volume/collar geometry remains untagged. Existing suppression cannot replace cut tiles with a full heightfield. All proofs are borrowed for one synchronous view; the existing renderer/physics/GPU retirement owners remain authoritative. No independent cave scene or ray solver, no gameplay schema changes, no implicit default-client or planetary activation. Authored recording regression checks composite route shape, exact epoch/soil, duplicate and stale proof, catalog-only refusal, retention policy and signed rebase. Full build, CTest, catalog, native Metal/Vulkan, portal lighting/pixel parity and performance NOT RUN.

## Cave navigation stage log (moved from the former pathfinding page)

### TerraWeave Caverns: shared navigation inputs (Stage41, 2026-11-24)

The cave SDF is an **authoritative geometry source**, not another pathfinding
algorithm. `CaveNavigationDataProvider` in
`engine/world/TerraWeaveCavernsNavigationData.h` evaluates deterministic
clearance, floor support, flooded state, area cost and directed transitions
from one published immutable cave snapshot. The agent profile selects ground,
flight, swimming, climbing or custom policies, with external same-epoch
NEREID/PHYSIS/ECS callbacks where required.

`CaveNavigationGridView` provides a bounded integer 3D graph (signed X/Y/Z,
stable node IDs, six face neighbors and 3D HPA cluster portals). This graph
can feed *existing* A*, HPA*, Flow Fields or Hybrid solvers through an engine
adapter, or an independently registered custom solver. The goal is reuse:
Caverns itself never contains a second A*/Dijkstra/flow-field implementation.

`CaveSharedNavSource` directly exposes `nav::Source`'s multilevel spans and
links for the existing `nav::Mesh` algorithm, from the SAME shared data
provider. Free-flying or 3D-swimming agents must use a true 3D graph; a
2.5D ground NavMesh should not silently represent free flight.

`CaveNavigationPublication` announces revisioned half-open dirty SDF bounds
*after* the real all-owner game commit. It has explicit consumer IDs for
A*, HPA*, Flow Field, NavMesh, Hybrid and Custom. Stream-in/out notifications
also invalidate derived graph topology at an unchanged SDF revision.
`CaveNavigationInvalidation.h` converts those events into 3D grid ranges,
HPA cluster ranges and the existing `nav::Mesh::markDirty` columns.
`CavePathRouter` calls a registered engine/custom callback and rejects
queries against the wrong SDF revision or pending invalidations.

**Integration boundary:** the current `game::MapGrid::findPath`,
`hybridPath`, `flowAcquire`, and HPA* implementations are bound to
`MapGrid`'s 2D path-layer cells. Stage41 provides the 3D graph and
registration API but does not yet refactor those exact implementations to
accept a generic cave 3D graph. They should be adapted via shared engine
pathfinding interfaces, not copied into Caverns, and only then described as
fully native-wired. This feature has not been compiled or runtime-tested yet
under the feature-first workflow; see
`docs/agent-handoffs/caverns-stage41-2026-11-24.md`.

### Shared graph solvers for 3D Caverns (Stage42, 2026-11-24)

The engine now has `engine/nav/GraphSearch.h` (`nav::findGraphAStar`,
`nav::findGraphDijkstra`, `nav::buildGraphFlow`) and
`engine/nav/GraphHierarchy.h` (`nav::findGraphHierarchical`).
They operate over a small common graph protocol
`size() / passable(node) / neighbors(node,vector<nav::GraphEdge>&)`, integer
costs, fixed node IDs, deterministic tie-breaking and bounded visits. All
generic algorithms are in `engine/nav`; no copies of A*/HPA*/Flow algorithms
reside under `TerraWeaveCaverns*`.

`TerraWeaveCavernsNavigationGraph.h` adapts the cave's true 3D ±X/±Y/±Z
adjacency to `nav::GraphEdge`. `TerraWeaveCavernsGraphSolvers.h` constructs a
bounded 3D query region from start/goal and agent profile, supports named
`astar`, `hpa`, `flow`, `hybrid` backends, and returns versioned 3D cm
waypoints. HPA uses a shared hierarchy abstraction, then fine-graph search,
with a global fallback; Hybrid picks that route or direct A* according to
graph size. The flow backend traces the reverse directed integration field.
`CaveGameplayRuntimeFrame` registers these four algorithms by default,
supports configured graph budgets, and still accepts arbitrary named custom
C++ solver callbacks.

`TerraWeaveCavernsNativeNavSolver.h` binds the existing
`engine/nav/NavMesh.h::Mesh` to the common `CaveSharedNavSource`.
Call `registerNativeNavMeshSolver(config)` on the owning runtime; it is
ground/climb multilevel navigation, not a true 3D free-flight volume solver.
The current adapter builds a native mesh on-demand per query rather than
caching tile refreshes, so it is correct API integration but not a proven
high-throughput production NavMesh cache.

`engine/world/CaveEcsRouteFollow.h` adds a real shared ECS
`CaveRouteFollower` component, `assignCaveRoute(world,entity,route,...)`
and `updateCaveRouteFollowers(world,publishedProvider,physicsCallback)`.
All interpolation uses integer cm and `Fixed` transforms. An out-of-date
SDF revision marks `needsRepath`; without a real same-epoch Box3D/
SpatialWorld collision callback the follower refuses motion. The actual
simulation authority must register this update in its fixed-tick system
schedule and include authoritative route components in state hashing,
serialization and replay as needed. The visual-only GameClient/Editor Play
and lockstep relay server do not control authoritative physics movement.

**Legacy distinction:** `MapGrid::astarCells`, `MapHpa.cpp`,
`FlowField.cpp` and `MapGrid::hybridPath` remain 2D specialized engine
implementations. They have not been rewritten/migrated to use the new
generic 3D graph protocol; the common `engine/nav` graph solvers are newly
shared reusable implementations and do not silently change established
2D gameplay. A future opt-in migration can route MapGrid through common
interfaces after behavior-equivalence QA.

Stage42 is a source implementation awaiting native compilation and
acceptance; no CMake/CTest or gameplay physics tests have been run under
the user's features-before-tests instruction. See
`docs/agent-handoffs/caverns-stage42-2026-11-24.md`.

### Caverns Stage43: authoritative ECS route lifecycle and environment epochs

An actual game or simulated authority can opt into
`engine/world/CaveSimulationNavigation.h` during `GameModule::setup` using
`CaveGameplayRuntimeFrame::installNavigationInSimulation`. This registers
persistent `CaveRouteFollower` **schema v2**, `CaveRouteIntent` v1,
`caverns.navigation.repath` and `caverns.navigation.follow` as ordered
`Simulation::addSystem` fixed-tick systems and a rollback restore hook.
`assignCaveGoal` writes a goal and backend name into a real ECS entity.
Deterministic repath uses at most the configured number of entities per
simulation tick, with per-agent cooldown and bounded solver visits. On source
or environment epoch changes the agent marks `needsRepath`, and on stale
native collision it does not cross the obstacle. The host MUST provide a
same-epoch native collision callback; GameClient visual previews cannot do so.

`engine/world/CaveMovementPhysics.h` provides an optional adapter to the
game's real `SpatialWorld::cast/blocked` (deterministic `Fixed`) and
`physics::Scene::raycast/overlapCapsule` (Box3D float, SERVER-AUTHORITY ONLY,
not deterministic across independent lockstep clients). Either way it uses
the original native collision owners, not a duplicate cave physics scene.

`engine/world/TerraWeaveCavernsNavigationEnvironment.h` provides
read-only NEREID `lib::nereid::sampleWater` and PHYSIS
`physis::environmentAt` callbacks from a copied immutable ECS World
snapshot. Swim passability follows published water state; snow, wetness and
ice affect integer traction costs. `CaveNavigationPublication` now tracks
`environmentRevision` independently of authored SDF `sourceRevision`,
and `CaveGameplayRuntimeFrame::publishNavigationEnvironmentFromSimulation`
allows a fixed-tick owner to publish that immutable state with dirty bounds.
All such notifications invalidate the derived solver caches.

`engine/world/CavePathQueryCache.h` memoizes successful A*/HPA/Flow/Hybrid
route results with bounded LRU (256 entries / 8MiB default) and a key
including source revision, environment epoch, solver, endpoints, full agent
profile and visit budget; `Custom` solvers bypass this cache. Native
`CaveNativeNavMeshCache` reuses the actual nav::Mesh build across queries
within an identical SDF/environment epoch and agent/config tuple (max four
instances by default). A failed physics step, new SDF, water/weather epoch,
stream residency update, rollback or graph-policy change invalidates
relevant cache data. These are NONAUTHORITATIVE derived structures and never
belong in the game checksum.

The default `GameCore` is not modified to unconditionally install cave
navigation, since many projects and the Editor Play presentation do not
own a compatible native physical collision epoch. Explicit opt-in from
the ACTUAL game authority is required; any route/component saves created
with schema v1 require an explicit migration to v2. Stage43 source changes
have not been compiled or runtime-tested under the features-first policy;
see `docs/agent-handoffs/caverns-stage43-2026-11-24.md`.

### Caverns Stage44 — ActorHost single motor and persistent 3D regions

`engine/actor/ActorModule.cpp` now supports explicit
`map.cavernsNavigation.enabled` on a world-space game using
`actor::ActorHost`. With an authored `terraweaveCaverns` SDF and
1..64 bounded `cavernsNavigation.collisionChunks` triplets, the owning
host generates initial full-resolution cave meshes, derives triangles
through `prepareCaveVolumeCollision`, and adds them to its **existing**
`SpatialWorld collision_` before character spawn and motor setup.
No additional CharacterBody/Transform motor or genre-specific physics
world is created. Native Box3D and live Carve/Fill collision replacement
require the Stage35 exclusive owner publication path separately.

`nav::assignCaveActorGoal(world,actor,goal,profile,backend,speed,budget)`
and `ActorHost::navigateCaveActor(sim,actor,...)` write the same persistent
Stage43 `CaveRouteIntent` and `CaveRouteFollower` into actual
`actor::CharacterBody` entities (not the Transform-only follower).
In the **existing** ActorHost fixed-tick character loop,
`repathCaveActorRoutes` selects an integer-revision route; the
`steerCaveActorMotor` adapter converts the next waypoint into a normal
`actor::Input` before `moveActor` or `moveActorModes`. Only the
original character motor advances physical state, preserving collision,
gravity, stance and weapon action semantics. A map without the explicit
opt-in retains existing ActorHost and bots-library users unchanged.
`ActorHost::setCaveRouteResolver` permits a named custom C++ solver
callback over an owned frozen SDF source; no NavMesh inheritance needed.

`engine/nav/GraphRegionCache.h` is a **shared reusable derived cache**
of deterministic graph passability, adjacency and HPA portal edges.
`refresh(graph,dirtyNodeIDs)` re-samples the affected nodes and
rebuilds outgoing portals for their corresponding clusters; a caller
includes a one-cell halo for incoming links. The cache keeps bounded
complete reverse Dijkstra/Flow integrations per goal with LRU reuse,
discarding them when the graph changes. It uses existing
`nav::findGraphDijkstra`, not a cave-specific solver clone. Full
incremental shortest-path repair inside an affected flow field is
**not** implemented yet: after a dirty event the next query rebuilds
that goal field. `CaveNavigationRegionCache` adapts this reusable
cache to signed centimetre 3D cave cells and half-open SDF dirty
bounds. `CaveGameplayRuntimeFrame::enableRegionalNavigation` registers
`regional.astar`, `regional.hpa`, `regional.flow`,
`regional.hybrid`. An optional `map.cavernsNavigation.region`
lets ActorHost reuse those paths without a full SDF graph build
per route; fallback is the Stage42 bounded general 3D search.

`ActorHost::acceptCommittedCaveNavigation(provider,change,exclusive)`
may switch to a new immutable source and refresh regional data **only
after** the actual native SpatialWorld collision change has been
published under a held readers/simulation barrier. This API does not
itself replace Box3D or GPU owners. Both authored and environment
revisions remain authoritative repath constraints.

Stage44 source commits are not proof of compilation, gameplay parity or
all-owner rollback. Native builds and test campaigns remain deferred by
the user's features-first request. See
`docs/agent-handoffs/caverns-stage44-2026-11-24.md`.

### Stage45 architecture correction — ActorHost coupling retired (2026-11-24)

The Stage44 ActorHost-specific native cave integration documented above was **reverted** in the feature branch after review of the engine's genre-neutral architecture. Do not use it as a current API. Both `engine/actor/ActorModule.h` and `engine/actor/ActorModule.cpp` were returned to their pre-Stage44 content; `CaveActorMotorSteering.h` and ActorHost-specific collision catalog/commit headers were deleted.

Use these **common C++ interfaces** instead:

- `engine/world/TerraWeaveCavernsSpatialRevisionOwner.h` owns bounded versioned cave collision leases in an existing `world::SpatialWorld`; staged changes use an independent complete snapshot and an exclusive-owner publish barrier. It does not import ActorHost or assert any automatic Box3D, NavMesh, or GPU publication.
- `engine/world/CaveSimulationNavigation.h::installCaveRepathSimulation` opts into the authoritative ECS route-intent/persistence/replanning systems **without installing a movement controller**.
- `engine/world/CaveEcsSteering.h::prepareCaveSteering` takes a shared ECS entity-position callback and produces a versioned `CaveSteeringRequest`; a project's existing walking/flying/swimming/vehicle motor consumes it. `installCaveSteeringSystem` is an optional fixed-tick producer. Only the selected motor mutates physical position; do not also install the direct Transform follower for the same entity.

Every algorithm still consumes the immutable Cave SDF provider, not a genre-specific entity representation. See `docs/agent-handoffs/caverns-stage45-2026-11-24.md`. These changes are committed source awaiting native build/verification.

### Stage46 — motor-neutral ECS integration (2026-11-24)

Use `nav::installCaveMotorNavigationBefore(sim, hooks, position, motorSystem, maxEntities)` from `engine/world/CaveEcsSteering.h` after the real movement system is registered, or `CaveGameplayRuntimeFrame::installMotorNavigationInSimulation`. The installer inserts repath and steering in that order immediately before the uniquely named existing motor and rejects duplicate navigation installation. No actor module, new motor, or position/velocity writer is created. `CaveWorldPositionSource` reads an optional signed-centimetre point from the current const ECS World and entity; do not capture component pointers across rollback. `readCaveTransformPosition` is the default for direct Transform following only; custom positions need no Transform component or collision callback for route search. Actual movement/contact checks remain with the motor.

Use `assignCaveMotorGoal` on an already authorized command/tick to create the route intent, follower and steering request; `cancelCaveMotorGoal` clears intent, `reportCaveMotorBlocked` invalidates the request and queues repath on matching epochs. Consume `caveMotorRequest` only after the producer has run this tick and only against the same committed provider. A missing request means no cave steering. Dynamic-obstacle cache invalidation remains the existing authority's responsibility. Each tick clears old requests, including those outside the rotating deterministic steering budget, missing route, canceled goal, and unavailable published source. Both SDF and environment revisions must match, and waypoint count and coordinates are bounded. If the budget is below entity count, only that tick's selected slots receive movement intent. Restoration invalidates derived caches without rewriting restored persistent route/intent/request bytes; the next tick validates epochs before movement. The component schema versions are unchanged. The authoritative runtime accessor `gameplayNavigationSource()` refuses reads while closed, quarantined or pending nav invalidations. This is an opt-in generic host integration API, not proof of a game-specific motor connection or native world publication. Never use the visual-only preview or lockstep relay as gameplay authority.

Native compile, save/replay, actual motor, physics and GPU acceptance: NOT RUN (features-first sequence). See `docs/agent-handoffs/caverns-stage46-2026-11-24.md`.

## Compute GPU twins stage 7 (2026-12-12) — density and mesh twins

`engine/render/TerraWeaveCavernsGpuMesh.h` (`GpuCaveMesh`, render side per the GPU ownership rule above). The density
twin (`field`, `gridValues`) is bit-identical to `caveFieldCmUnchecked`. The marching-tetrahedra mesh twin is
`GPU-TWIN: exempt — derived visual/collision geometry, not the authoritative field; tolerance-verified`: the CPU
rounds a double edge interpolation and computes normals in double; the GPU uses the exact rational rounding (equal
except possible misrounded x.5 ties, flagged, 1 cm allowance) and float normals (1e-4). Triangle order, layout and the
zero-area cull match the CPU. The CPU mesh stays the reference and the default producer; no publication path changed.
Tests `compute_gpu_*` (docs/compute-gpu.md "Cave density and mesh").

### Adreno: chunk meshes on the CPU for 4.0 (2026-12-12)

`GpuCaveMesh::meshSupported(device)` is false on Adreno: the chunk grid, count and emit kernels refuse to encode and
chunk meshes stay on `generateCaveMesh`. Galaxy A05s (Adreno 610) lost the device (KGSL timestamp timeout) in the
33^3 grid dispatch and in emit dispatches over about 100 triangles. `compute_gpu_*` still checks the point density
there and prints the mesh skip. The proper fix (thread per edge vertex, normals from integer gradients, cheap
int32 divisions in the field, mesh bit-identical to the CPU) is roadmap item `caverns-gpu-mobile` for 4.1.0.

### GPU cave mesh for mobile GPUs, bit-identical (4.1.0)

Branch `claude/project-thread-cj6lt0`. `GpuCaveMesh` rebuilt: `edgeMasks` + `gpuCaveEdgeTable` + `edgeVertices`
(thread per crossing edge, six field evaluations) + `emitTriangles` (no field evaluation) + `gpuCaveCompact` (CPU
normals from integer gradients, CPU tie vertices). `cavField` takes int32 paths with an int64 fallback. The CPU
mesher's vertex, normal and cull code moved into `caveEdgeVertex`, `caveMeshVertex`, `caveFacetDegenerate`,
`kCaveCorners`, `kCaveTetra` (output unchanged: FNV hash of 14 chunks identical before and after). Catalog
`caverns.mesh` is now BitExact. `meshSupported` no longer excludes Adreno; that needs the A05s run before landing.
