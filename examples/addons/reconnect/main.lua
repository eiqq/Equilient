local words = save.get().words or "ban\nwhitelist\n차단\n화이트리스트"

client.on("leave", function(info)
  if info.kind ~= "kicked" and info.kind ~= "lost" and info.kind ~= "failed" then return end
  if info.attempt >= setting("attempts") then return end
  local reason = info.reason:lower()
  for line in words:gmatch("[^\r\n]+") do
    local word = line:match("^%s*(.-)%s*$"):lower()
    if word ~= "" and reason:find(word, 1, true) then return end
  end
  return {reconnect = math.min(600, setting("wait") + info.attempt * setting("extra"))}
end)

client.command("reconnect", {
  help = "Edit the list of reasons that stop automatic reconnects",
  run = function()
    local draft, ko = words, client.language() == "ko_kr"
    local title = ko and "다시 연결하지 않을 문구 (한 줄에 하나씩)" or "Skip reconnect for these words (one per line)"
    screen.open{
      title = title,
      draw = function(g, x, y)
        g:text(title, 12, 10, 0xffffff)
      end,
      layout = function(s, w, h)
        s:textarea{x = 12, y = 26, w = w - 24, h = h - 64, max = 1024,
               text = draft, hint = "ban", on = function(text) draft = text end}
        s:button{x = w//2 - 84, y = h - 30, w = 80, text = ko and "저장" or "Save",
                 on = function()
                   words = draft
                   save.set{words = words}
                   s:close()
                 end}
        s:button{x = w//2 + 4, y = h - 30, w = 80, text = ko and "취소" or "Cancel",
                 on = function() s:close() end}
      end
    }
  end
})
