# Video screen (REEL)

Two in-world screens play `videos/reel-demo.mov` (Motion-JPEG + PCM, decoded by the engine's built-in codec on
every platform). The left screen loops with positional sound; the right one plays muted at half speed. Each screen
is a placed entity with a `VideoSource` component in the map:

```json
{"type": "screen", "pos": [5, 6], "facing": 180, "components": {"VideoSource": {
  "path": "videos/reel-demo.mov", "loop": true, "positional": true, "screenMaterial": 1, "glow": 1.2}}}
```

`screenMaterial` is the material of the type's model that shows the picture (here material 1, `screen`, of
`models/screen.gltf`); other entities of the same type keep their own picture. See [docs/video.md](../../docs/video.md).

Run: `AiverseGame --project demos/video-screen --map 0`. The video was generated with ffmpeg's `mandelbrot` and
`sine` sources.
