-- Writing desk (stage M10 tools): filleted top, chamfered legs mirrored from one, a drawer with a symmetric handle,
-- brass studs along a curve on the front edge, and a lamp placed onto the top with place(). Rests on y = 0.
local w, d, h = parameter("width", 1.2), parameter("depth", 0.6), parameter("height", 0.75)
local top = 0.035
material{id = "oak", preset = "wood", color = {0.55, 0.36, 0.2}}
material{id = "brass", preset = "gold", color = {0.78, 0.6, 0.3}}
material{id = "shade", preset = "fabric", color = {0.92, 0.88, 0.78}, doubleSided = true}
-- Top: a box with all edges rounded.
node{id = "top", material = "oak", translation = {0, h - top / 2, 0},
     geometry = {kind = "box", size = {w, top, d}, modifiers = {{kind = "fillet", amount = 0.012}}}}
-- One leg with chamfered edges, mirrored to the other three corners.
local legH = h - top
node{id = "legFL", material = "oak", translation = {w / 2 - 0.05, legH / 2, d / 2 - 0.05},
     geometry = {kind = "box", size = {0.05, legH, 0.05}, modifiers = {{kind = "bevelEdges", amount = 0.006}}}}
mirror("legFL", "legFR", "x")
mirror("legFL", "legBL", "z")
mirror("legFR", "legBR", "z")
-- Drawer under the top, with a handle swept along a curve and symmetrized.
node{id = "drawer", material = "oak", translation = {0, h - top - 0.054, d / 2 - 0.02},
     geometry = {kind = "box", size = {w * 0.5, 0.11, 0.03}, modifiers = {{kind = "bevelEdges", amount = 0.004}}}}
node{id = "handle", material = "brass", parent = "drawer", translation = {0, 0, 0.015},
     geometry = {kind = "sweep", profile = {type = "circle", radius = 0.005, samples = 12},
                 -- half an arch past the middle; symmetrize cuts it at x = 0 and mirrors it
                 path = {type = "catmullRom", points = {{-0.06, 0, 0}, {-0.045, 0, 0.022}, {0, 0, 0.028}, {0.02, 0, 0.028}}},
                 modifiers = {{kind = "symmetrize", axis = "x", keep = "negative"}}}}
-- Brass studs at equal spacing along the front edge of the top (a curve pattern of a small part).
part{id = "stud", nodes = {{id = "s", material = "brass", geometry = {kind = "sphere", radius = 0.006, segments = 12, rings = 8}}}}
node{id = "studs", translation = {0, h - top / 2, d / 2 + 0.002},
     instance = {part = "stud", pattern = {kind = "curve", count = 9,
                 curve = {type = "polyline", points = {{-w / 2 + 0.06, 0, 0}, {w / 2 - 0.06, 0, 0}}}}}}
-- A small lamp, dropped onto the top at the back left and turned toward the chair.
node{id = "lampBase", material = "brass", geometry = {kind = "cylinder", radius = 0.06, height = 0.02, segments = 32}}
place("lampBase", "top", {origin = {-w / 2 + 0.15, 2, -d / 2 + 0.15}, direction = {0, -1, 0}, offset = 0.01, spin = 30})
node{id = "lampStem", material = "brass", parent = "lampBase", translation = {0, 0.17, 0},
     geometry = {kind = "cylinder", radius = 0.006, height = 0.32, segments = 12}}
node{id = "lampShade", material = "shade", parent = "lampBase", translation = {0, 0.28, 0},
     geometry = {kind = "lathe", segments = 40, profile = {{0.1, 0}, {0.055, 0.12}, {0.051, 0.12}, {0.096, 0}}}}
