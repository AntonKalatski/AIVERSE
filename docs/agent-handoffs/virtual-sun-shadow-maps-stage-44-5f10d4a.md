# Stage 44.5f10d4a — complete GroundFX dig caster domain (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 0cc64fcbccace75b97516fd5ce35e39b2cf8a370.

- GroundFX currently builds only visible dirty chunks, with a 16-chunk upload cap. Native VSM preflight now independently checks all authored dig cells against exact visible-memory bytes (no fog), complete rectangular chunk grid, every occupied chunk clean and backed by a successful immutable rock publication, and no stale empty-chunk meshes. Unbuilt empty chunks may pass; dirty occupied/off-camera chunks refuse the whole view. No fabricated omission bounds.
- Nonrecycled generation follows the existing rock/vein/gem staged mesh transaction. Preflight inspects the actual PreparedFrame or committed owner, including full reset, and consumes an exact renderer/device/fence/revision/geometry/visible-list receipt only after commit. Includes all rock caster bounds and ordinary noncasting companion bounds. No new GPU allocations.
- Private Renderer3D source entry adds all resident rock casters, including off-camera ones, to the shared roster. Visible rock draws retain their normal flags and camera capture but skip duplicate VSM roster collection only. Other ordinary custom overlay packets remain unqualified; empty GroundFX callback skipped for qualified path.
- CPU occupancy, stale memory and generation regression added, NOT RUN.

Next: connect receipt to GameView benchmark, independent actual decorative packet qualification and bounded off-camera dirty handling (or explicit fallback), then actors/FX and finite forest. General gameplay and production activation remain pending. No new host calls this API yet.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
