# UI sprite constructor

[Open the live constructor](https://chromealex.github.io/AIVERSE/demos/ui-sprites/).
Choose a style and switch between a control and an atlas. Adjust a frame's
dimensions and independent edge and center modes, then download the ZIP.
The ZIP contains both fixed PNGs and a source for the in-game patch decorator.

The demo reuses [the standalone builder](../../examples/ui-sprites/generator.html).
With Emscripten active, run `bash demos/ui-sprites/build.sh "$DEMO_ROOT"`
on the designated build volume. Serve the resulting `ui-sprites/` directory
or open its index locally. Check both first load and reload, a mixed-mode
frame and the Modern button archive. Only pin verified files in
`site/manifest.json`. Use `--demo-root "$DEMO_ROOT"` for the first site build
and publication. Subsequent builds reuse these exact assets from the site.
