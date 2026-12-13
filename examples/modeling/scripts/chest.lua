-- Storage chest with moving parts (4.1.0 joints): a lid on a limited hinge driven by the "open" parameter, a drawer
-- in a pocket on a slider with a spring for physics, swinging side handles and an "Open" clip. Rests on y = 0.
-- Try: modeling_joint_pose {values: {lid: 75}}, modeling_joint_sweep {node: "lid"}, modeling_joint_physics.
local w, d, h = parameter("width", 0.9), parameter("depth", 0.5), parameter("height", 0.45)
local open = parameter("open", 0)
local wall, lidT = 0.02, 0.04
material{id = "wood", preset = "wood", color = {0.5, 0.32, 0.18}}
material{id = "iron", preset = "steel", color = {0.22, 0.22, 0.24}}
-- Body: a box with a pocket for the drawer (the pocket is 5 mm larger than the drawer on every side, so the joint
-- sweep finds the drawer free to slide).
local dw, dh, dd = w * 0.7, 0.1, 0.24
local dy = -h / 2 + 0.07
node{id = "shell", construction = true, geometry = {kind = "box", size = {w, h, d}}}
node{id = "pocket", construction = true,
     geometry = {kind = "box", size = {dw + 0.01, dh + 0.01, dd + 0.02}, modifiers = {{kind = "transform", translation = {0, dy, d / 2 - dd / 2 + 0.005}}}}}
node{id = "body", material = "wood", translation = {0, h / 2, 0},
     geometry = {kind = "boolean", operation = "subtract", a = "shell", b = "pocket"}}
-- Lid hinged on the back top edge; positive degrees open it (axis -X), limited to 0..105.
node{id = "lid", parent = "body", material = "wood", translation = {0, h / 2 + lidT / 2, 0},
     geometry = {kind = "box", size = {w + 0.02, lidT, d + 0.02}, modifiers = {{kind = "fillet", amount = 0.01}}},
     joint = {type = "hinge", axis = {-1, 0, 0}, pivot = {0, h / 2, -d / 2 - 0.01}, limits = {0, 105}, value = {param = "open"},
              physics = {density = 400}}}
-- Iron band across the lid moves with it.
node{id = "band", parent = "lid", material = "iron", translation = {0, lidT / 2 + 0.003, 0},
     geometry = {kind = "box", size = {0.05, 0.006, d + 0.03}}}
-- Drawer in the front of the base: slides out along +Z up to 0.3 m; in physics a spring pulls it to 0.05.
node{id = "drawer", parent = "body", material = "wood", translation = {0, dy, d / 2 - dd / 2},
     geometry = {kind = "box", size = {dw, dh, dd}},
     joint = {type = "slider", axis = {0, 0, 1}, limits = {0, 0.3}, value = 0,
              physics = {spring = {hertz = 1.5, damping = 0.9, target = 0.05}}}}
node{id = "pull", parent = "drawer", material = "iron", translation = {0, 0, 0.13},
     geometry = {kind = "cylinder", radius = 0.012, height = 0.02, segments = 16}, rotation = euler(90, 0, 0)}
-- Side handles swing on hinges along Z at their top edge (mirrored left / right).
for _, side in ipairs({-1, 1}) do
  local id = side < 0 and "handleL" or "handleR"
  node{id = id, parent = "body", material = "iron", translation = {side * (w / 2 + 0.006), h * 0.2 - 0.03, 0},
       geometry = {kind = "box", size = {0.012, 0.06, 0.16}},
       joint = {type = "hinge", axis = {0, 0, side}, pivot = {side * (w / 2 + 0.006), h * 0.2, 0}, limits = {0, 90}, value = 0}}
end
-- Clip: the lid opens and closes, the drawer slides out and back.
clip{id = "Open", channels = {
  {node = "lid", path = "joint", times = {0, 1, 2}, values = {0, 100, 0}},
  {node = "drawer", path = "joint", times = {0, 1, 2}, values = {0, 0.25, 0}}}}
