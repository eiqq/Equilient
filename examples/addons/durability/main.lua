local limit, mode
client.on("tick", function()
  local nextLimit, nextMode = setting("limit"), setting("mode")
  if nextLimit ~= limit or nextMode ~= mode then
    limit, mode = nextLimit, nextMode
    item.redraw()
  end
end)

client.on("item", function(g, stack, where)
  if where == "cursor" or not stack.maxDamage or stack.damage <= 0 then return end
  local left = stack.maxDamage - stack.damage
  local percent = 100 * left / stack.maxDamage
  if percent > setting("limit") then return end
  local color = percent <= 10 and 0xff5555 or percent <= 30 and 0xffcc55 or 0x77ff88
  if setting("mode") == 1 then
    local text = tostring(left)
    g:scale(0.6)
    g:text(text, 26 - g:width(text), 0, color)
  else
    g:fill(0, 0, 16, 2, color)
  end
end)
