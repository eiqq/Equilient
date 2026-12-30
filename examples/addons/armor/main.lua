-- Worn armor and held items at the side of the screen, each with its remaining durability.
local slots = {"head", "chest", "legs", "feet", "mainhand", "offhand"}

client.on("draw_hud", function(g)
  local rows = {}
  for i, slot in ipairs(slots) do
    local item = (i <= 4 or setting("hands")) and player.item(slot) -- nil for an empty slot and outside a world
    if item then rows[#rows + 1] = item end
  end

  local w, h = g:size()
  local right = setting("side") == 2
  local x, y = right and w - 20 or 4, (h - #rows * 18) // 2
  for _, item in ipairs(rows) do
    local label, color = "", 0xffffff
    if item.max_damage then -- only items that wear out have damage and max_damage
      local left = item.max_damage - item.damage
      local part = left / item.max_damage
      label = setting("percent") and math.floor(part * 100 + 0.5) .. "%" or tostring(left)
      color = part > 0.5 and 0x55ff55 or part > 0.2 and 0xffff55 or 0xff5555
    elseif item.count > 1 then
      label = tostring(item.count)
    end
    g:item(item, x, y)
    g:text(label, right and x - 2 - g:width(label) or x + 18, y + 4, color)
    y = y + 18
  end
end)
