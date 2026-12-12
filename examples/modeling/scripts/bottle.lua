-- Bottle: loft from a rounded square base through a round shoulder to the neck (stage M9), with a cap.
local h = parameter("height", 0.28)
local w = parameter("width", 0.08)
material{id = "glass", preset = "glass", color = {0.25, 0.55, 0.35}}
material{id = "cap", preset = "steel", color = {0.75, 0.75, 0.72}}
local neck = w * 0.18
node{id = "body", material = "glass", geometry = {kind = "loft", steps = 6, samples = 48, sections = {
  {profile = {type = "rect", size = {w, w}, radius = w * 0.2}, at = {0, 0, 0}, rotate = {-90, 0, 0}},
  {profile = {type = "rect", size = {w, w}, radius = w * 0.25}, at = {0, h * 0.55, 0}, rotate = {-90, 0, 0}},
  {profile = {type = "circle", radius = w * 0.3}, at = {0, h * 0.75, 0}, rotate = {-90, 0, 0}},
  {profile = {type = "circle", radius = neck}, at = {0, h * 0.9, 0}, rotate = {-90, 0, 0}}}}}
node{id = "cap", material = "cap", translation = {0, h * 0.93, 0},
     geometry = {kind = "cylinder", radius = neck * 1.15, height = h * 0.07, segments = 32}}
