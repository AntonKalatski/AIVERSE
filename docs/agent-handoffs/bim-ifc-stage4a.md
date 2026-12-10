# H15c.2a — stair flight attribute evidence

Base 44ff25afd304fc44120c246a2957be283e1e59fa. Adds optional neutral schema 1 stairDimensions for a two-landing stair with one direct IfcStairFlight; explicit counts and SI dimensions must match storey rise within 1cm. Missing/invalid evidence omitted, topology unchanged. No actual mesh, lift dimensions, runtime, safety or accessibility validation. No new dependency.

Actual isolated Linux: python3 -m unittest -v test_ifc_stair_dimensions, 3/3 PASS; exact tested blobs 51ccd863df20b83da75c496c0debb945bc44ac93 and 45b3289bc14fc4bfffc4bca99b27b0b3077f0f1d. Extractor integration, existing suite, real IfcOpenShell, catalog generate/check and full platform acceptance NOT RUN. Engine main unchanged. Next: verify actual representation, orientation/width and slab openings; lift geometry/clearance, host preview and export remain separate.
