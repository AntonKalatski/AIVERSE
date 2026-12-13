# LIQUA pools

Three liquid volumes from the map's `liqua` section, drawn by the standard game view: a water fountain with an
overflow drain, a mud dam that slumps and stops at its yield speed, and lava poured from a nozzle that spreads,
cools and crusts over before it reaches the drain. No game code: the map data is the whole demo.

Run the client on the project folder, for example
`AiverseGame --project demos/liqua-pools --map 0 --gfx vulkan`.

The volumes use a 25 cm kernel (12.5 cm particle spacing) and 3 solver steps per tick, so the CPU solver keeps up
in the deterministic numeric mode. Containers are boxes; their walls are not drawn.
