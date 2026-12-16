# LIQUA optical tank

Use the repository Emscripten SDK. From the repository root run
`sh demos/liqua-optics/build.sh --target web "$LIQUA_DEMO"` and serve the output
over local HTTP. The output consists of index.html, index.js and index.wasm.
For verification with Playwright and Chrome run
`node tests/fluid/liqua_web.cjs` with LIQUA_DEMO exported. The test stores
PNG comparisons locally next to the build. Only the three build files ship.

Choose the surface, solver step and refraction in pixels, then render.
The same initial 1,000 particles run for the selected number of fixed steps
on each visit. The form only edits startup settings. No raw input mapping.
The scene shares the optical test floor, CPU marching cubes and LiquaRenderer.
It requires WebGL2 and EXT_color_buffer_float. WebGPU compute parity is
checked separately. The game uses resident compute where supported.
