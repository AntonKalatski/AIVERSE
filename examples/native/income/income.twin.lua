-- Lua twin of Income.cpp (docs/native-modules.md "Lua twins", LivePatch Stage 39). Same logic as Income::tick;
-- aiverse_headless --lua-twin-parity checks it against the C++ every tick. C++ stays the source of truth.
function tick(s)
  if game.tick() % game.tick_rate() ~= 0 then return end
  local resource = twin.resource_name(s.v.resource)
  local amount = fx.raw(s.v.amount)
  for _, p in ipairs(game.players()) do
    if game.player_alive(p) then game.give(p, resource, amount) end
  end
end
