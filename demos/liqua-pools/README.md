# LIQUA pools

Three liquid volumes from the map's `liqua` section, drawn by the standard game view: a water fountain with an
overflow drain, a mud dam that slumps and stops at its yield speed, and lava poured from a nozzle that spreads,
cools and crusts over before it reaches the drain. No game code: the map data is the whole demo.

Run the client on the project folder, for example
`AiverseGame --project demos/liqua-pools --map 0 --gfx vulkan`.

The volumes use a 35 cm kernel (17.5 cm particle spacing) and 2 solver steps per tick, about 1 500 particles in
all, so the CPU solver keeps up in the deterministic numeric mode in the browser too (about 5 ms per tick natively). Containers are boxes; their walls are not drawn.
