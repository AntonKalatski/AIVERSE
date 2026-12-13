# Stage 44.5f10d3 — noncasting surface companions and weather transactions

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 422d55fa20ae628f3e83f0873455bd9408946eb6.

- Road weather-only candidate receipts use the original rigid geometry and exact selected staged or resident film/puddle buffers, without mutating live state or rebuilding the caster domain. Ghost previews remain excluded.
- Shore foam uses a separate rigid noncasting blend receipt; referenced materials must explicitly be transparent Blend with castShadow false. It contributes receiver bounds and exact identity, never an opaque caster record. Ordinary no-cast transparent ModelDraw retained.
- Native legacy translucent terrain water can accompany the existing explicit benchmark when its actual mesh/colour/handles/bounds are valid and stable across owner commit. No authored/NEREID water admitted. Existing no-cast Mesh draw and conventional water shading unchanged. No water VSM receiver.
- Reset the qualified road overlay count at beginScene, including the spaced clear site missed previously. Arbitrary custom callbacks remain refused.
- CPU receipt regression for noncasting foam added. NOT RUN.

Next: GroundFX/actor/FX independently qualified source owners, then NEREID and local terrain receiver. Native build, CTest, Metal/Vulkan, visual parity, performance and merged-tree Mac gate NOT RUN. No default activation. Main unchanged.
