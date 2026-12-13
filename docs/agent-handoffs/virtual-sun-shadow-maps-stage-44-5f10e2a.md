# Stage 44.5f10e2a — exact final MotionWeave rigid pose and socket attachments

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base fcd96c8be8ae818064086138865ed47f56c198ea.

- Generic View exposes synchronous final ModelDraw check after exact ECS pose resolution, preserving old submitOne signature and default path. No second animation evaluation. The actor benchmark validates the final rigid pose (including a rigid animated graph), not the pre-resolution adapter packet; stale/missing graph pose refuses VSM.
- Rigid socket attachments have immutable publication generation, authored load/socket failure guard and per-parent slot identity in the actor roster. Existing active attachment selection and composition is shared with ordinary rendering; a failed selected composition, unsupported pose/material or duplicate slot refuses VSM. Ordinary child persistentId remains transient. No attachment on the generic ECS path is newly admitted (existing GameView generic path excludes attachments).
- CPU attachment receipt regression added. NOT RUN.
- Skinning, morph targets, baked poses and predeformed GPU streams are still refused by actor proof: Model upload drops CPU source geometry, and bind AABBs are not a deformation certificate. Next stage must publish checked per-primitive skin/morph/baked bounds from actual immutable upload before admitting these paths.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. General gameplay and secondary VSM remain excluded. Main unchanged.
