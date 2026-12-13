# Projected blade shadows across mixed ground

Reproduce a diagonal grass shadow in the granular sand / soil transition at millimetre viewing distance. Keep the scene, camera and sunlight fixed, compare shadow sampling on and off, and verify contact contrast and continuity with both materials present.

Change 72bd5bbf7 uses the shared receiver plane and interpolated blocker weights for magnified surfaces. Renderbench concentrates the stabilized shadow projection when the complete viewport intersects nearby review terrain. Launch ground-shadow for the shoulder camera and four tree views.

At the fixed 960 × 540 mixed-ground camera the reported shadow texel decreased from 0.1610 to 0.0336 mm. Native Metal on/off captures of a straight strip over the same soil recorded a 90th-percentile edge deviation from a fitted line of 7.20 pixels before and 3.03 after (7-pixel median filter, 38% relative darkening). Compare docs/evidence/macro-sand-grass-20261202/ground-shadow-steps.webp. The full scene comparison is ground-shadow-review/mixed-ground-shadow.webp in the BUILD_VOLUME build.

Nine focused native tests passed. All fifteen shadow and transmission frames ran against the final scene: native shadow A/B passed, 99th-percentile contact jump 8, median backlit leaf gain 103.8. The next step is interactive review on PR 276.
