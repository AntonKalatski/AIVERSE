-- Vase: one smooth lathe from a Catmull-Rom profile (stage M9 curves). Rests on y = 0.
local h = parameter("height", 0.32)
local r = parameter("radius", 0.09)
material{id = "glaze", preset = "ceramic", color = {0.55, 0.22, 0.18}}
node{id = "body", material = "glaze", geometry = {kind = "lathe", segments = 64,
     profile = {type = "catmullRom", samples = 10, points = {
       {0, 0}, {r * 0.7, 0}, {r * 0.74, h * 0.012}, {r, h * 0.25}, {r * 0.85, h * 0.55}, {r * 0.45, h * 0.8}, {r * 0.55, h}, {0, h}}}}}
