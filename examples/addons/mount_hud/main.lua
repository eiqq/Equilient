hud.show("food", true)
hud.show("experience", true)
hud.move("jump", 0, -46)

local charging, riding
client.on("tick", function()
  local mount = player.vehicle()
  if riding ~= (mount ~= nil) then
    riding = mount ~= nil
    hud.move("locator", 0, riding and -46 or 0)
  end
  local jumping = mount ~= nil and mount.can_jump and mount.jump > 0
  if jumping ~= charging then
    hud.show("jump", jumping)
    charging = jumping
  end
end)

hud.replace("mount", function(g)
  local mount = player.vehicle()
  if not mount or mount.max_health <= 0 then return end

  local width = g:size()
  local right, margin, y = setting("side") == 2, setting("margin"), setting("height")
  local health, max = math.ceil(mount.health), math.ceil(mount.max_health)
  if setting("style") == 1 then
    local label = mount.name .. " " .. health .. " / " .. max
    local w = g:width(label)
    local x = right and width - margin - w or margin
    g:fill(x - 2, y - 2, w + 4, 13, 0x90000000)
    g:text(label, x, y, 0xffffff)
  else
    local count = math.min(100, math.ceil(max / 2))
    local left = right and width - margin - math.min(count, 10) * 8 - 1 or margin
    for i = 0, count - 1 do
      local x, top = left + (i % 10) * 8, y + (i // 10) * 10
      g:sprite("hud/heart/vehicle_container", x, top, 9, 9)
      local n = health - i * 2
      if n > 0 then
        g:sprite(n == 1 and "hud/heart/vehicle_half" or "hud/heart/vehicle_full", x, top, 9, 9)
      end
    end
  end
end)
