# XR room

A small room played with the shared XR pieces: InputFlow XR bindings, the XR rig, grab and throw, teleport and an
in-world UI panel (`engine/xr/XrPanelView.h`) with a laser and cursor. In a browser with WebXR, **Enter VR** / **Enter AR** start a session: each eye is rendered into its own
target and presented into the XR layer (`engine/xr/WebXrHost.h`). Add `?ar-preview` to see a synthetic phone camera picture behind the room (`engine/xr/ArCameraBackground.h`, the
same class a phone AR build uses)); `?ar-preview&ar-occlusion` adds a synthetic depth map whose left half is a real surface 0.3 m away, so the room is hidden there (depth occlusion). A second live panel right of the table (its own UiLayer) shows the held cubes and has a Ping button. Without a headset the page replays scripted
controllers (pick up a cube, lift it, press the panel button with the left laser, aim a teleport) and draws the simulated head's view on the canvas.

Build an Emscripten client with WebXR on, then link the demo:

```
emcmake cmake -S . -B $BUILD_ROOT/web-xr -G Ninja -DCMAKE_BUILD_TYPE=Release -DAIVERSE_WEB_XR=ON \
  -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_HEADLESS=OFF
ninja -C $BUILD_ROOT/web-xr aiverse_client
bash demos/xr-room/build.sh $BUILD_ROOT/web-xr <output>
```

Serve the output over HTTPS (WebXR needs a secure context; `localhost` counts) and run
`node demos/xr-room/check.cjs <url> <capture-dir>` for the replay check and captures.
