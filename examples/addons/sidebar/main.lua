-- Draws the scoreboard again. The game calls this only while it has one to show.
hud.replace("scoreboard", function(g)
  local board = server.scoreboard()
  if not board then return end

  local numbers = setting("numbers")
  local title = g:width(board.title_parts)
  local width = title
  for _, line in ipairs(board.lines) do
    local shown = numbers or line.value ~= tostring(line.score)  -- a server can write something of its own here
    line.right = shown and g:width(line.value_parts) or 0
    width = math.max(width, g:width(line.parts) + (line.right > 0 and line.right + 8 or 0))
  end

  local w, h = g:size()
  local x = setting("side") == 1 and 4 or w - width - 4
  local y = h // 2 - #board.lines * 6
  g:fill(x - 2, y - 11, width + 4, 11, 0x66000000)
  g:fill(x - 2, y, width + 4, #board.lines * 9 + 1, 0x4d000000)
  g:text(board.title_parts, x + (width - title) // 2, y - 10)
  for i, line in ipairs(board.lines) do
    local top = y + (i - 1) * 9 + 1
    g:text(line.parts, x, top)
    if line.right > 0 then g:text(line.value_parts, x + width - line.right, top) end
  end
end)
