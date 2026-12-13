# Stage 44.5f10e1 — finite ECS rigid actor benchmark (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base d6921c2d9f4faf231fc03ae28abc1fdb2090084a.

- Generic SunVsmActorRoster verifies exact stable live entity membership, one actual draw per ID, duplicate/missing/unexpected refusal and exact rigid pose bounds within a finite guarded surface domain. Uses existing ModelDraw caster and its original page invalidation; no second animation evaluation, alternate mesh, genre-specific renderer or additional GPU allocations.
- AIVERSE_GEOMETRY_ACTORS=1 extends geometry+terrain benchmark only. Native no-FX spectator and other host guards remain. GameView validates the actual ECS scene and presentation state, disables its early camera culling during the certified actor frame, validates actual placement, vehicle body, construction/damage choice and rigid node pose, assigns immutable Model publication generation, then submits ordinary ModelDraw once. Late missing/changed membership, effect/ground-shadow source or unsupported draw refuses VSM.
- Narrow initial subset: resident opaque rigid models without authored LOD chains, sprites/projectiles/corpses, hidden objects, attachments, custom material/geometry, active entity FX or generic/skinned/morph/baked poses. Reserve 64 world units around the certified surface envelope; actual out-of-domain draws refuse, not inferred complete. Dynamic actor state is not certified merely from camera visibility.
- CPU roster and rigid pose regression added. NOT RUN.

Next: native build and GPU acceptance (including off-camera movement), then attachment identity and exact MotionWeave/skinned/morph/baked owner certificates, FX, NEREID/local terrain receiver and finite forest. General gameplay and secondary VSM remain excluded.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
