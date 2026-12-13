-- A fenced garden: a fence along a closed path, bushes and rocks scattered by seed, a low-poly tree.
local w = parameter("width", 12)
local d = parameter("depth", 9)
local seed = parameter("seed", 4)
material{id = "grass", color = {0.33, 0.5, 0.22, 1}, roughness = 0.95}
node{id = "lawn", material = "grass", translation = {0, 0.025, 0}, geometry = {kind = "box", size = {w, 0.05, d}}}
local hw, hd = w / 2, d / 2
-- The fence follows a rounded rectangle curve (Curves: rect with corner radius); posts keep their spacing.
generator{id = "fence", kind = "fence", seed = seed, parameters = {style = 0},
          path = {type = "rect", size = {w - 0.4, d - 0.4}, radius = 1.5}}
for i = 0, 5 do
  local a = i / 6 * math.pi * 2
  generator{id = "bush" .. i, kind = "bush", seed = seed + i,
            translation = {math.cos(a) * hw * 0.65, 0, math.sin(a) * hd * 0.6}}
end
for i = 0, 2 do
  generator{id = "rock" .. i, kind = "rock", seed = seed * 7 + i, translation = {-hw * 0.4 + i * 1.6, 0, hd * 0.1},
            parameters = {size = 0.5 + 0.3 * i, resolution = 20}}
end
generator{id = "tree", kind = "tree", seed = seed, parameters = {style = 2, height = 5}, translation = {hw * 0.3, 0, -hd * 0.2}}
