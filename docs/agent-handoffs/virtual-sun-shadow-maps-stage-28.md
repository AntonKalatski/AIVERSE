# VSM Stage 28 — exact STRATA leaf proof and light-page selection

Source e7e66e6a; fixture 443f4751. Branch feature/virtual-sun-shadow-maps.

SunShadowStrataLeaves.h supplies a bounded CPU reference: validate the hierarchy, require resident leaves, prove exact oriented triangle multiset equality (cyclic rotations allowed, reversed winding rejected), verify every referenced vertex lies within its leaf bounds, reject overlapping leaf index ranges. Maximum 4096 leaves/primitive and 3 Mi indices for proof. Transform bounds to world and stable light plane, select touching pages, coalesce adjacent selected index spans. Empty selection is valid only after successful proof; no approximation using parent LOD. CPU fixture extends sun_vsm_caster_roster. No GPU allocations or runtime raster change yet.

Next: compute proof before GeometryScene uploads/releases original CPU geometry, associate with immutable PortableSource sidecar and exact source revision; use qualified full-resident non-compacted index ranges at page raster, keep original roster identity and fail back to full source on missing proof, streaming/compaction or budget refusal. Do not retain duplicate CPU geometry or bypass index lifetime/checked draws. Add native depth parity and triangle count evidence. Deformation and composite hosts remain pending.

NOT RUN: compile, CTest, Metal/Vulkan, catalog generation/check. No local checkout/build. Main unchanged.
