# Fog memory

The engine's fog of war with memory (docs/fog-of-war.md). The scout looks at the fort and comes home. While nobody of
yours watches, the fort's tower falls, yet you still see it and the barracks as ghosts: the last state you saw. Then
two grunts attack the barracks ghost: they walk to where it was seen and attack it for real once it is in sight. Two
attack the tower ghost: they find the spot empty and the order ends. You can give the same orders yourself: select
the grunts and right-click a ghost.

The scripted tour is the project's C++ module `fogtour` (`native/FogTour.cpp`); memory and orders on ghosts are the
engine's (`"fogOfWar": {"memory": "structures"}`). Try the six looks in Studio's **Туман войны** / **Fog of war**
panel (preset buttons) or with `fog_preset` over MCP: classic, memory, clouds, paper, tactical, pixel.

To build the browser version with the engine builder and an active Emscripten SDK, run from the repository root:

```sh
aiversebuild --project demos/fog-memory --engine . --out "$DEMO_OUTPUT" --target web --audio off
```

Serve the resulting `web/` directory over HTTP and open `index.html?map=0&lang=en`.
