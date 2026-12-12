-- Shop sign: a board on two posts with raised 3D lettering (text geometry, built-in Inter font,
-- rounded bevel). Rests on y = 0; the letters face +Z and overlap the board by 1 mm.
local w = parameter("width", 1.2)
local h = parameter("boardHeight", 0.4)
local postH = parameter("postHeight", 1.4)
local t = 0.04
material{id = "wood", preset = "wood", color = {0.45, 0.3, 0.18}}
material{id = "paint", preset = "plastic", color = {0.95, 0.82, 0.3}}
for i, x in ipairs({-w / 2 + 0.06, w / 2 - 0.06}) do
  node{id = "post" .. i, material = "wood", translation = {x, postH / 2, 0},
       geometry = {kind = "box", size = {0.06, postH, 0.06}}}
end
local boardY = postH - h / 2 - 0.05
node{id = "board", material = "wood", translation = {0, boardY, 0.03 + t / 2},
     geometry = {kind = "box", size = {w, h, t}}}
-- size is the cap height; anchor "center" puts the middle of the letters at the node origin
local depth = 0.02
node{id = "lettering", material = "paint",
     translation = {0, boardY, 0.03 + t + depth / 2 - 0.001},
     geometry = {kind = "text", text = "BAKERY", size = h * 0.45, depth = depth, anchor = "center",
                 bevel = 0.003, bevelProfile = "round", bevelSegments = 3}}
