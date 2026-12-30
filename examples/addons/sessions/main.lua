local chats, titles = {}, {}

client.on("key", function(id, pressed)
  if not pressed then return end
  if id == "new" then return sessions.open() end
  local all = sessions.list()
  for i, session in ipairs(all) do
    if session.front then return all[i % #all + 1]:show() end
  end
end)

client.on("session", function(session)
  if session.kind == "closed" then chats[session.id], titles[session.id] = nil, nil end
end)

client.on("session_chat", function(session, text)
  local lines = chats[session.id] or {}
  chats[session.id] = lines
  table.insert(lines, text)
  if #lines > 3 then table.remove(lines, 1) end
end)

-- 대기열의 순번은 대개 제목이나 액션바로 온다
client.on("session_title", function(session, kind, text) titles[session.id] = text end)

client.on("draw_hud", function(g)
  local width, height = g:size()
  local x, y = width - 124, 20
  for _, session in ipairs(sessions.list()) do
    if y + 70 > height then return end  -- 더 놓을 자리가 없다
    if not session.front then
      session:volume(setting("volume") / 100)
      local picture = session:picture{live = setting("live")}
      g:fill(x - 1, y - 1, 122, 70, 0xff000000)
      if picture then g:image(picture, x, y, 120, 68) end
      g:text(session.name, x + 3, y + 3)
      if session.state == "lost" then g:text(session.reason or "", x + 3, y + 14, 0xff5555) end
      if titles[session.id] then g:text(titles[session.id], x + 3, y + 56, 0xffff55) end
      y = y + 72
      for _, line in ipairs(chats[session.id] or {}) do
        g:clip(x, y, 120, 9)
        g:text(line, x, y, 0xc0c0c0)
        g:unclip()
        y = y + 10
      end
      y = y + 6
    end
  end
end)

client.command("to", {
  help = "Send chat to a session behind the screen",
  usage = "<number> <text>",
  run = function(words, text)
    local session = sessions.list()[tonumber(words[1])]
    if not session or not session:chat(text:match("^%S+%s+(.+)") or "") then chat.show("There is no such session in a world.") end
  end
})
