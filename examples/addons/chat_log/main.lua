local ko = client.language() == "ko_kr"
local function tr(en, kr) return ko and kr or en end
local function today() return client.date("%Y-%m-%d") end
local function clean(s) return ((s or ""):gsub("[%c]", " ")) end

local pending, bytes, lastWrite, warning = {}, 0, 0, ""
local page, list, day, query
local entries, results, source, cursor, newer, size

local function save()
  lastWrite = client.time()
  for date, lines in pairs(pending) do
    local text = table.concat(lines)
    if not pcall(file.append, date .. ".tsv", text) then
      warning = tr("Could not save the log", "기록을 저장하지 못했습니다")
      return
    end
    pending[date], bytes = nil, bytes - #text
  end
end
client.on("stop", save)

local function matches(row)
  return query == "" or row.search:find(query, 1, true)
end

local function add(line, live)
  local time, kind, who, text = line:match("^([^\t]*)\t([^\t]*)\t([^\t]*)\t(.*)$")
  if not time then return end
  local row = {time = time, kind = kind, who = who, text = text, search = line:lower()}
  size = size + #line
  entries[#entries + 1] = row
  if matches(row) then results[#results + 1] = row end
  if #entries > 40000 or size > 2400000 then
    local keep = {}
    results = {}
    for i, old in ipairs(entries) do
      if i < #entries and (i <= #entries // 10 or size > 2000000) then
        size = size - #old.search
      else
        keep[#keep + 1] = old
        if matches(old) then results[#results + 1] = old end
      end
    end
    entries = keep
  end
  if live and list then list:set{count = #results} end
end

client.on("chat", function(text, info)
  local date = today()
  local who = clean(info.uuid or info.sender)
  local line = table.concat({client.date("%H:%M:%S"), info.kind, who, clean(text)}, "\t")
  if bytes + #line + 1 > 900000 then save() end
  if bytes + #line + 1 > 900000 then return end
  local lines = pending[date] or {}
  pending[date] = lines
  lines[#lines + 1] = line .. "\n"
  bytes = bytes + #line + 1
  if page and day == date then
    if source then newer[#newer + 1] = line .. "\n" else add(line, true) end
  end
end)

local function search(text)
  query, results = text:lower(), {}
  for _, row in ipairs(entries) do
    if matches(row) then results[#results + 1] = row end
  end
  list:set{count = #results, scroll = 0, selected = 0}
end

local function load(date)
  day, entries, results, cursor = date, {}, {}, 1
  newer, size = {}, 0
  local ok, text = pcall(file.read, day .. ".tsv")
  if not ok then warning = tr("Open the folder for large files", "큰 기록은 폴더에서 여세요") end
  source = (ok and text or "") .. table.concat(pending[day] or {})
  -- 화면에는 최근 기록만 올리고 파일은 그대로 둔다
  if #source > 2000000 then
    source = source:sub(-2000000)
    cursor = (source:find("\n", 1, true) or 0) + 1
  end
  if list then list:set{count = 0, scroll = 0, selected = 0} end
end

client.on("tick", function()
  if bytes > 0 and client.time() - lastWrite >= 1500 then save() end
  if not page or not source or not list then return end
  -- 한 틱에 조금씩 읽어 검색과 스크롤을 막지 않는다
  for i = 1, 400 do
    local stop = source:find("\n", cursor, true)
    if not stop then
      source, cursor, newer = #newer > 0 and table.concat(newer) or nil, 1, {}
      break
    end
    add(source:sub(cursor, stop - 1))
    cursor = stop + 1
  end
  list:set{count = #results}
end)

local function drawRow(g, i, x, y, w, h, hovered)
  local row = results[#results - i + 1]
  if hovered then g:fill(x, y, w, h, 0x304080ff) end
  if row.who ~= "" and #row.who <= 64 then g:face(row.who, x + 3, y + 3, 16) end
  g:text(row.time, x + 23, y + 7, 0xb0b0b0)
  g:text(row.kind, x + 75, y + 7, row.kind == "player" and 0x80ddff or 0xffcc88)
  g:clip(x + 138, y, math.max(0, w - 140), h)
  local text = row.text
  if #text > 1000 then text = text:sub(1, utf8.offset(text, 0, 998) - 1) .. "..." end
  g:text(text, x + 138, y + 7, 0xffffff)
  g:unclip()
end

local function show()
  save()
  local days = {}
  for _, name in ipairs(file.list("")) do
    local date = name:match("^(%d%d%d%d%-%d%d%-%d%d)%.tsv$")
    if date then days[#days + 1] = date end
  end
  if days[#days] ~= today() then days[#days + 1] = today() end
  local index = #days
  query = ""
  load(days[index])

  page = screen.open{
    title = tr("Chat log", "채팅 기록"),
    layout = function(s, w, h)
      local function move(delta)
        index = math.max(1, math.min(#days, index + delta))
        if days[index] ~= day then load(days[index]) end
      end
      s:button{x=8, y=30, w=20, text="<", on=function() move(-1) end}
      s:button{x=104, y=30, w=20, text=">", on=function() move(1) end}
      s:field{x=130, y=30, w=math.max(30, w-224), hint=tr("Search...", "검색..."), text=query, max=100, on=search}
      s:button{x=w-88, y=30, w=80, text=tr("Folder", "폴더 열기"), on=function() file.show_folder() end}
      list = s:list{x=0, y=57, w=w, h=math.max(40, h-92), row=22, count=#results, draw=drawRow}
      s:button{x=w//2-40, y=h-26, w=80, text=client.translate("gui.done"), on=function() s:close() end}
    end,
    draw = function(g)
      local _, h = g:size()
      g:text(day, 34, 36, 0xffffff)
      g:text(warning ~= "" and warning or (#results .. (source and "..." or "")), 8, h-19, 0xdddddd)
    end,
    close = function()
      page, list, source, entries, results, newer = nil, nil, nil, nil, nil, nil
    end
  }
end

client.on("key", function(id, pressed)
  if id == "log" and pressed and not screen.is_open() then show() end
end)
