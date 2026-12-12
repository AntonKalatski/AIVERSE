-- Toy rocket: lathe fuselage with a nose cone, four swept fins and a nozzle. Stands on its fins at y = 0.
local h = parameter("height", 1.2)
local r = parameter("radius", 0.09)
local fins = parameter("fins", 4)
material{id = "hull", preset = "paint", color = {0.92, 0.92, 0.95}}
material{id = "accent", preset = "paint", color = {0.85, 0.15, 0.12}}
material{id = "nozzle", preset = "steel"}
local base = 0.08
node{id = "nozzle", material = "nozzle", translation = {0, base / 2, 0},
     geometry = {kind = "cylinder", radius = r * 0.7, topRadius = r * 0.5, height = base, segments = 32}}
node{id = "body", material = "hull", geometry = {kind = "lathe", segments = 40,
     profile = {{0, base}, {r, base}, {r, base + h * 0.7}, {r * 0.75, base + h * 0.85}, {0, base + h}}}}
node{id = "band", material = "accent", translation = {0, base + h * 0.55, 0},
     geometry = {kind = "cylinder", radius = r * 1.01, height = h * 0.05, segments = 40}}
for k = 0, fins - 1 do
  local a = k / fins * math.pi * 2
  -- Fin profile in its own XY plane, extruded by its thickness; rotated around Y to its slot.
  node{id = "fin" .. k, material = "accent", translation = {0, 0, 0},
       rotation = {0, math.sin(a / 2), 0, math.cos(a / 2)},
       geometry = {kind = "extrude", height = 0.012,
                   profile = {{r * 0.9, 0}, {r * 2.4, 0}, {r * 1.0, h * 0.32}, {r * 0.9, h * 0.32}}}}
end
