local function contents(stack)
  local slots = item.component(stack, "minecraft:container")
  if slots and #slots > 0 then
    local grid = {}
    for i = 1, 27 do grid[i] = false end
    for _, entry in ipairs(slots) do
      if entry.slot >= 0 and entry.slot < 27 then grid[entry.slot + 1] = entry.item end
    end
    return grid, 9
  end
  local bundle = item.component(stack, "minecraft:bundle_contents")
  if bundle and #bundle > 0 then return bundle, 8 end
end

client.on("tooltip", function(stack, lines, info)
  if setting("food") then
    local food = item.component(stack, "minecraft:food")
    if food then
      local label = ("Food %d   Saturation %.1f"):format(food.nutrition, food.saturation)
      table.insert(lines, {{text = label, color = 0xffbf66}})
    end
  end
  if setting("wear") and stack.max_damage then
    table.insert(lines, ("Durability %d / %d"):format(stack.max_damage - stack.damage, stack.max_damage))
  end
  if setting("contents") then
    local grid, columns = contents(stack)
    if grid then table.insert(lines, {items = grid, columns = columns}) end
  end
  if info.shift and setting("id") then
    table.insert(lines, {{text = stack.id, color = 0xaaaaaa}})
  end
end)
