# UI sprites in Branding

2026-12-13 · feature/aiv20261213_ui_sprites · 5f1fd4b725726ffe3c7c3dfacf3c4743cd6de2db

Open Branding → UI sprites. The inspector sends a debounced recipe to
`ui_sprites_preview`. Create uses the same recipe plus a new pack name and the
current project identity. No physical input mappings or project writes in React.
No undo entry is claimed for a file export.

TypeScript, Vite, the focused real StudioSession test and the MCP integration
test passed. Chrome viewport checks below use actual exported artwork via
fixture responses. Still needed before release: native WKWebView interaction
and screenshots, cross-platform QA and the merged-tree Mac quick gate.
See [full evidence](../../agent-handoffs/ui-sprites-2026-12-13.md).

![Branding sprite tab at 780 px](ui-sprites-780.png)
![Branding sprite tab in a 240 px dock](ui-sprites-240.png)

## Generated styles • 2026-12-13

Implementation `9cccaee2ba87fa1f7f2f82d0a1c160c55d753fdd` on `feature/aiv20261213_ui_sprites`.

Generate a style opens with a new seed. New style refreshes the recipe. A manual
accent stays until Reset. An invalid seed or a preview for another seed cannot
be exported. The StudioSession test exercised the real host with seed 4294967295.
These Chrome views of the React panel use a native CLI fixture for seed 7.
Check the native WKWebView with a live project before release.

![Seed 7 in the 780 px Studio panel](ui-sprites-auto-780.png)
![Seed 7 in the narrow 240 px panel](ui-sprites-auto-240.png)

The standalone WebAssembly example below runs the shared baker locally.

![Standalone generator with seed 7 at double resolution](ui-sprites-generator.png)

## Illustrated designs and 50 resources • 2026-12-13

`feature/aiv20261213_ui_sprites` at `9f7e7b06a999b9e1ee05b2abec2ce072886d23f2`.

Choose Illustrated in Branding → UI sprites. New design changes the drawing
and palette. Use New palette for a fixed drawing or override Accent for a fixed
tint. Artwork and palette seed are separate. Resources switches between 10 and
50. The React fixture below uses a fixed native CLI sheet for design 26 and
echoes the requested seed. The StudioSession test exercised live dispatch for
design 100. Native window QA is still pending.

![Studio isolated panel](ui-sprites-illustrated.png)

The standalone example runs the real C++ baker via WebAssembly. The gallery
uses seed N for variant N. Its mobile view shows all 50 resource icons.

![Gallery in Chrome](ui-sprites-gallery.png)
![Mobile viewport at 375 px](ui-sprites-mobile.png)

## Modular controls and runtime patches • 2026-12-13

Implementation `bb57dd4d2015be7412d0bb1fed27de2e99cc307b`.

Branding → UI sprites → Output offers an atlas, individual control or button set.
For Frame and Button, adjust the two pairs of edges and center separately.
The screen below uses the real React panel with a native CLI fixture for a
520 × 300 Modern frame. TypeScript and Vite passed with a chunk-size warning.
The native StudioSession dispatch test verified the Modern set of 64 states.
This capture does not exercise a native window.

![Frame options at 780 px](ui-sprites-studio-controls.png)

The standalone constructor uses the compiled C++ baker. Chrome Playwright
checked the initial load and reload, a resize to 685 px, independent modes,
individual parts and two ZIP downloads. Verified CRCs and file counts for
the 21-file frame and 67-file Modern set. The comparison below displays
native CLI output at the same size for each edge mapping.

![Offline generator](ui-sprites-constructor.png)
![Button states in a 375 px viewport](ui-sprites-buttons-mobile.png)
![Component styles and fill modes](ui-sprites-controls.png)

## Integration • 2026-12-13

Implementation `b02083103990d90d9aeb8e5542079d3d26c709cd`. The built
client rendered the layouts from `examples/ui-sprites/patches.rml`.
The frame and button packs use illustrated variant 1 with seed 1.

![Metal patch comparison](ui-sprites-metal.png)

## Native host and site demo • 2026-12-13

Website demo commit `79b006a14225425799164990d5a2f458514adfe1`.
Native panel checked on the `5efb21fb56` sync build, with the same panel and
native operation code. The built Mac Studio ran in background mode with an
isolated project, using a local test script in a temporary app copy following
the overlay-plan test pattern. The original host and user project were untouched.
The first launch timed out at 80 seconds. Removing the temporary
CFFIXED_USER_HOME override allowed the native WKWebView scenario to complete.

- Previewed the 59-entry atlas and all eight component kinds in Branding.
  Exported five packs from the UI. Each saved sprites.png matched its preview
  by CRC32. Only the single frame and button included patch.png.
- The illustrated 412 × 197 frame used a #3344ff border, round top and bottom,
  repeat sides and a transparent center. Verified alpha zero in the middle,
  disabled center mode and 17 parts. The Modern hover button used 240 × 80,
  stretch, repeat and mirror with nine parts.
- Also exported the 64-state button atlas, Flat checkbox and slider at 31%.
  Radio, switch and progress previews rendered. The 320 and 992 px panel widths
  had no horizontal overflow. No screen capture of the user's desktop.
  No Windows or Linux desktop interaction is claimed.
