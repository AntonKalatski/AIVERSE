-- Dining chair: seat at 0.45 m, four legs, a back with two posts and two rails. Sizes in metres; rests on y = 0.
local seatH = parameter("seatHeight", 0.45)
local w = parameter("width", 0.44)
local d = parameter("depth", 0.42)
local backH = parameter("backHeight", 0.45)
local leg, t = 0.035, 0.03
material{id = "wood", preset = "wood"}
node{id = "seat", material = "wood", translation = {0, seatH - t / 2, 0},
     geometry = {kind = "bevelBox", size = {w, t, d}, bevel = 0.006, steps = 2}}
for i, s in ipairs({{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}) do
  node{id = "leg" .. i, material = "wood",
       translation = {s[1] * (w / 2 - leg / 2), (seatH - t) / 2, s[2] * (d / 2 - leg / 2)},
       geometry = {kind = "box", size = {leg, seatH - t, leg}}}
end
for i, x in ipairs({-1, 1}) do
  node{id = "post" .. i, material = "wood", translation = {x * (w / 2 - leg / 2), seatH + backH / 2, -d / 2 + leg / 2},
       geometry = {kind = "box", size = {leg, backH, leg}}}
end
for i, y in ipairs({0.55, 0.92}) do
  node{id = "rail" .. i, material = "wood", translation = {0, seatH + backH * y, -d / 2 + leg / 2},
       geometry = {kind = "bevelBox", size = {w - leg * 2 + 0.002, backH * 0.16, 0.02}, bevel = 0.004, steps = 2}}
end
