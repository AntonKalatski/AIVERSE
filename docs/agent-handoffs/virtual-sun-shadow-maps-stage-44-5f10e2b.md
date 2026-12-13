# Stage 44.5f10e2b — native current-pose skinning bounds

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base e61c247f60cb8e97b8b28886e8611ca2b9a94762.

- Optional bounded upload-time catalog retains per-primitive, per-positive-weight palette-slot AABBs of actual indexed vertices. Validates index ranges, nonzero normalized-weight inputs and joint palette slots. No CPU vertex retention or GPU allocation; geometry revisions revoke catalog; exact Model and VB/IB identity checked.
- Current MotionWeave/legacy node matrices use the existing modelSkinJointMatrix operation; transformed boxes bound convex normalized skin blend. Union in model space supplies the existing native skin shader certificate; rigid companion bounds also checked in world space. Actor benchmark consumes final exact pose and refuses missing/stale/unsupported data.
- Supports dedicated, nonpooled opaque skinning with no morph, baked pose, custom vertex stream or alternate LOD. Existing ordinary draw and palette upload unchanged. Morph and baked atlas bounds require separate publication, not guessed from bind AABB.
- CPU regression covers two-bone blend, source vertex release and geometry invalidation. NOT RUN.

Next: morph-delta bounds, baked atlas envelope, then GPU acceptance and remaining actors/FX/NEREID/local terrain/forest owners. No production activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
