-- Table: top with rounded edges on four tapered legs joined by an apron. Rests on y = 0.
local h = parameter("height", 0.75)
local w = parameter("width", 1.4)
local d = parameter("depth", 0.8)
local top = 0.035
material{id = "oak", preset = "wood", color = {0.62, 0.45, 0.28}}
node{id = "top", material = "oak", translation = {0, h - top / 2, 0},
     geometry = {kind = "bevelBox", size = {w, top, d}, bevel = 0.01, steps = 3}}
local inset = 0.07
for i, s in ipairs({{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}) do
  node{id = "leg" .. i, material = "oak", translation = {s[1] * (w / 2 - inset), (h - top) / 2, s[2] * (d / 2 - inset)},
       geometry = {kind = "cylinder", radius = 0.022, topRadius = 0.032, height = h - top, segments = 16}}
end
local apron = 0.09
node{id = "apronFront", material = "oak", translation = {0, h - top - apron / 2, d / 2 - inset},
     geometry = {kind = "box", size = {w - inset * 2, apron, 0.02}}}
node{id = "apronBack", material = "oak", translation = {0, h - top - apron / 2, -(d / 2 - inset)},
     geometry = {kind = "box", size = {w - inset * 2, apron, 0.02}}}
