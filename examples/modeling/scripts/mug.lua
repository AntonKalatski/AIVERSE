-- Mug: hollow lathe cup (wall and floor in one closed profile) and a swept handle. Rests on y = 0.
local h = parameter("height", 0.1)
local r = parameter("radius", 0.042)
local wall = 0.005
material{id = "ceramic", preset = "ceramic", color = {0.2, 0.42, 0.65}}
node{id = "cup", material = "ceramic", geometry = {kind = "lathe", segments = 48,
     profile = {{0, 0}, {r, 0}, {r, h}, {r - wall, h}, {r - wall, wall * 1.5}, {0, wall * 1.5}}}}
local path = {}
for k = 0, 10 do
  local a = -math.pi / 2 + k / 10 * math.pi
  path[#path + 1] = {r - 0.002 + math.cos(a) * h * 0.3, h * 0.5 + math.sin(a) * h * 0.3, 0}
end
node{id = "handle", material = "ceramic",
     geometry = {kind = "sweep", path = path, profile = {{-0.006, -0.004}, {0.006, -0.004}, {0.006, 0.004}, {-0.006, 0.004}}}}
