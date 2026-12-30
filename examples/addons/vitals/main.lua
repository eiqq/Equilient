-- Saturation under the hunger, the elytra's durability above the hearts, and a toast before something breaks.
local korean = client.language() == "ko_kr"
local slots = {"mainhand", "offhand", "head", "chest", "legs", "feet"}

-- A golden line between the hunger and the experience bar, as long as the saturation.
hud.after("food", function(g, x, y, w, h)
  local _, saturation = player.food()
  if not setting("saturation") or not saturation then return end
  local n = math.floor(w * math.min(saturation, 20) / 20 + 0.5)
  g:fill(x + w - n, y + h, n, 1, 0xffcc33)
end)

local wings -- what is left of the elytra, from 0 to 1
local bar = hud.bar("left", 5, function(g, x, y, w, h)
  g:fill(x, y, w, h, 0x90000000)
  g:fill(x + 1, y + 1, math.floor((w - 2) * wings), h - 2, wings > 0.2 and 0xb0a8d8 or 0xff5555)
end)
bar:show(false)

local warned = {} -- which kinds of items in which slots
client.on("join", function(returning) if not returning then warned = {} end end)
client.on("tick", function()
  wings = nil
  for _, slot in ipairs(slots) do
    local item = player.item(slot)
    if item and item.max_damage then -- only items that wear out have damage and max_damage
      local left = 1 - item.damage / item.max_damage
      if slot == "chest" and item.id == "minecraft:elytra" then wings = left end
      local kind = slot .. item.id
      if left * 100 >= setting("warn") then
        warned[kind] = nil
      elseif not warned[kind] then -- false while too many toasts are waiting, so it tries again
        warned[kind] = hud.toast{title = item.name, text = korean and "곧 부서집니다" or "About to break", icon = item}
      end
    end
  end
  bar:show(wings ~= nil and setting("elytra"))
end)

hud.debug(function()
  local food, saturation = player.food()
  if food then return {string.format("Food %d, saturation %.1f", food, saturation)} end
end)
