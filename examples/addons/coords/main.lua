-- Position, facing and biome in a corner of the screen. The key hides it; the choice is kept between sessions.
local korean = client.language() == "ko_kr"
local facings = korean and {"남쪽", "서쪽", "북쪽", "동쪽"} or {"south", "west", "north", "east"}
local shown = save.get().shown ~= false

client.on("key", function(id, pressed)
  if id == "toggle" and pressed then
    shown = not shown
    save.set({shown = shown})
  end
end)

client.on("draw_hud", function(g)
  local x, y, z = player.pos()
  if not shown or not x then return end -- x is nil while not in a world
  local yaw = player.rotation()
  local lines = {
    string.format("XYZ %d %d %d", math.floor(x), math.floor(y), math.floor(z)),
    (korean and "방향 " or "Facing ") .. facings[math.floor((yaw + 45) / 90) % 4 + 1],
  }
  local biome = world.biome()
  if setting("biome") and biome then lines[#lines + 1] = (biome:gsub("^minecraft:", "")) end

  local width = 0
  for _, line in ipairs(lines) do width = math.max(width, g:width(line)) end
  local w, h = g:size()
  local corner = setting("corner") -- 1 top left, 2 top right, 3 bottom left, 4 bottom right
  local left = corner % 2 == 1 and 4 or w - width - 4
  local top = corner <= 2 and 4 or h - #lines * 10 - 4
  if setting("background") then g:fill(left - 2, top - 2, width + 4, #lines * 10 + 2, 0x80000000) end
  for i, line in ipairs(lines) do g:text(line, left, top + (i - 1) * 10, 0xffffff) end
end)
