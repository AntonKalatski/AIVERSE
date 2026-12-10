# H15c.2c — explicit slab through-opening evidence

Base 8268ed94c697b0be233d1ca3a726955c2d250823. Adds optional neutral slabOpenings with source slab/void/storey GlobalIDs and rectangular world SI bounds. Explicit unique void relation, supported slab type, unfilled opening, strict interior XY and full depth. No runtime, mesh mutation, stair association or accessibility change. Multiple voids per slab allowed; overlapping voids and duplicate slab entity IDs must be rejected before mesh assembly. No new dependency.

Actual isolated Linux: python -m unittest -v, 3/3 PASS on exact new helper/test blobs 298eb594750c6324f9e5c88b15a93218ceeaa14e and 0f3b06c2892d190aba1045941f20fc03d313d5af. Extractor integration, existing suite, actual IFC parser, catalog and platform acceptance NOT RUN. Engine main unchanged. Next: independent host preview, complete slab topology validation and explicit geometric association before mesh subtraction.
