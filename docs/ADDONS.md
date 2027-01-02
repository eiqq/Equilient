# Add-ons for Equilient

An add-on is a folder, or a zip of that folder named `something.eqa`, placed in the `addons` folder of an instance. It holds a description (`addon.json`), Lua scripts and optionally pictures and sounds. Nothing has to be built. This page is the whole interface: everything an add-on can do is listed here.

## A complete example

This add-on shows the time of day in the top left corner and has a key that hides it.

Make a folder `clock` with two files.

`clock/addon.json`

```json
{
  "api": 1,
  "id": "clock",
  "name": {"en": "Clock", "ko": "시계"},
  "description": {"en": "Shows the time in a corner.", "ko": "화면 구석에 시각을 보여 줍니다."},
  "version": "1.0",
  "author": "You",
  "keys": [{"id": "toggle", "name": {"en": "Show or hide the clock", "ko": "시계 보이기/숨기기"}, "default": "k"}],
  "settings": [
    {"type": "toggle", "id": "seconds", "name": {"en": "Seconds", "ko": "초"}, "default": false}
  ]
}
```

`clock/main.lua`

```lua
local shown = true

client.on("key", function(id, pressed)
  if id == "toggle" and pressed then shown = not shown end
end)

client.on("draw_hud", function(g)
  if not shown then return end
  local text = client.date(setting("seconds") and "%H:%M:%S" or "%H:%M")
  g:fill(2, 2, g:width(text) + 4, 12, 0x80000000)
  g:text(text, 4, 4, 0xffffff)
end)
```

Where to put it:

1. In the launcher, select the instance and press `Edit`, then `Open folder`. This opens the instance's `.minecraft` folder.
2. Put the `clock` folder into the `addons` folder there. Or press `Add add-on...` above the list and choose a `.eqa` file, or drag the folder or file onto the launcher window while `Edit` is open; it is copied for you.
3. `Edit` lists the add-on with a check box. A new add-on is on. Untick it to switch it off for that instance.
4. Start the instance. The key is in Options, Controls, under the add-on's name. The setting is in the Equilient options under a header with the add-on's name.

Seeing errors:

- An error is shown in chat in red, once per different message, for example `[Clock] main.lua:9: attempt to call a nil value`. Only you see it.
- The same error with a traceback, and everything `print` writes, goes to `logs/latest.log` in the instance's `.minecraft` folder. The lines look like those of vanilla. One from `print` is `[19:42:07] [Render thread/INFO]: [clock] text`. You can read the file while the game runs. Logs of earlier sessions are next to it, as `2026-12-30-1.log.gz`.
- If `addon.json` is wrong, the launcher shows the reason in red in the `Edit` list (it starts with `addon.json:`) and the add-on cannot be switched on.

Editing while the game runs: change the files, then press `F3+T` in the game. Scripts, pictures and sounds are read again and the script starts from the beginning. Changes to `addon.json` (new keys, new settings, names) need a restart of the game.

To remove an add-on, delete its folder or `.eqa` file. To remove its saved data too, delete `addons-data/<id>.json`, `addons-data/<id>.secrets.json` and the folder `addons-data/<id>/`.

## The package

```
clock/                (or clock.eqa, a zip of the folder's contents)
  addon.json          required
  main.lua            runs first, optional in a resource pack
  other.lua           more scripts, also in subfolders; loaded with require
  pictures/*.png      pictures for tooltips and g:image
  textures/*.png      pictures for g:image
  resources/assets/   optional resource pack
  sounds/*.ogg        sounds for sound.play
```

Use lower-case file names without spaces. Limits: 256 add-ons per instance, 64 MB and 4096 files per add-on (unpacked), 256 KB for `addon.json`, 1 MB per `.lua` file, 16 MB and 2048 x 2048 pixels per picture, 4 MB, 10 minutes and 192 kHz per sound. Nothing from a package is ever written to disk.

### addon.json

| Field | Required | Meaning |
| --- | --- | --- |
| `api` | yes | `1`. |
| `id` | yes | 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. Must differ from every other add-on of the instance and from the built-in ones. It names the saved settings and the saved data, so do not change it later. |
| `name` | yes | Shown in the launcher, in Controls, in the options and in front of error messages. |
| `description` | no | One sentence for the launcher's list. |
| `version`, `author` | no | Short texts shown in grey in the launcher's list. |
| `minecraft` | no | List of game versions the add-on is made for, for example `["26.4", "26.4.1"]`. In an instance of another version the add-on is refused. Without this field it runs on every version. |
| `needs` | no | Up to 16 different ids of add-ons to start before this one. A missing, invalid or switched-off dependency or a circle prevents loading. The launcher updates the reason as you switch add-ons on and off. |
| `resources` | no | `"top"` places this add-on's resources above packs chosen by the player. Leave out the field for the normal order. |
| `keys` | no | List of keys, at most 32. See below. |
| `settings` | no | List of settings, at most 64. See below. |
| `web` | no | Up to 16 distinct host names, for example `["api.example.com", "images.example.com"]`. The player decides separately for each host. See “Web requests”. |

Every text (`name`, `description`, names of keys and settings, `help`, `unit`, `options`) is either a string or `{"en": "...", "ko": "..."}`. Korean instances and a Korean launcher show `ko`, everyone else `en`. If only one of the two is given, it is used for both.

A key:

```json
{"id": "toggle", "name": "Show or hide", "default": "h"}
```

`id` is what the script receives and passes to `key.down` (1 to 32 letters, digits or `_`). `default` is the name of a key as in the game's `key.keyboard.<name>`: `a` to `z`, `0` to `9`, `f1` to `f12`, `space`, `tab`, `left.shift`, `keypad.1`, `up`, and so on. Without `default` the key starts unbound. The player can change it in Controls.

Settings:

```json
{"type": "toggle", "id": "shadow", "name": "Shadow", "default": true, "help": "Draws the text with a shadow."}
{"type": "slider", "id": "size", "name": "Size", "min": 1, "max": 4, "step": 1, "default": 2, "unit": "x"}
{"type": "choice", "id": "corner", "name": "Corner", "options": ["Top left", "Top right"], "default": 1}
{"type": "text", "id": "words", "name": {"en": "Words", "ko": "알릴 말"}, "max": 200, "default": "", "help": "One line to show"}
{"type": "text", "id": "key", "name": "API key", "secret": true}
```

- `id`: 1 to 32 letters, digits or `_`, each used once.
- `toggle`: `setting(id)` gives `true` or `false`.
- `slider`: whole numbers from `min` to `max` in steps of `step` (default 1), at most 1000 steps. `unit` is shown after the number. `setting(id)` gives the number.
- `choice`: 2 to 16 `options`. `setting(id)` and `default` are the number of the option, counted from 1.
- For `text`, `setting(id)` gives a one-line string. The default is `""`. `max` counts Unicode characters, defaults to 100 and can be 1 to 1000. Control characters and line breaks are refused. A missing, damaged or overlong saved value gives the default.
- `header`: a title above the settings that follow, with only a `name`: `{"type": "header", "name": "Alerts"}`. It has no `id` or `help` and does not count towards the 64 settings. Settings and headers together can be 128.
- `help` (any type) is the tooltip.

Settings are saved in the instance's `options.txt` as `equilient.<addon id>.<setting id>`. Text values use JSON quotes. With `"secret": true`, a text field shows asterisks and its value goes into `addons-data/<id>.secrets.json` beside the add-on's `save` data. **This file is plain text on disk.** Keep it private. The add-on can read the value with `setting`. The client masks secret values of four or more bytes in its log, but a script can still use or send what it reads. Never enter your game or server password.

### A resource pack in the package

Put the root of the pack in `resources/`. For example, `crosshair` contains just `addon.json` and `resources/assets/minecraft/textures/gui/sprites/hud/crosshair.png`. A pack can also come with `main.lua`. Use the usual pack layout for models, item definitions, textures, sounds, languages, fonts, core shaders and post effects. `resources/pack.mcmeta` is optional. Pack filters and overlays work as in a pack the player chose.

From bottom to top the client reads the game's files, ordinary add-on packs, the player's packs, add-ons with `"resources": "top"`, then server packs. In each group of add-ons, later ids win for files that replace one another. Switching off the add-on in the launcher also takes its pack away. These packs have no separate switch in the resource pack screen. Press `F3+T` to read the files again, including files inside a `.eqa`. The size and file limits above include `resources/`. Use the launcher's red message to find a bad package, path or metadata file.

## The script

Scripts are Lua 5.4. `main.lua` runs once when the game has loaded (and again after `F3+T`). It registers functions with `client.on`; the client calls them later. Variables keep their values between calls until the next reload or until the game is closed.

Available from Lua itself: the basic functions (`pairs`, `ipairs`, `pcall`, `error`, `tostring`, `tonumber`, `type`, `select`, `setmetatable`, ...), `table`, `string`, `math`, `utf8`, `coroutine`. `print(...)` writes to the log. `require "sub.file"` runs `sub/file.lua` of the same add-on once and returns what it returned. `load(text)` compiles Lua source given as text.

Not available: `io`, `os`, `debug`, `package`, `dofile`, `loadfile`, `collectgarbage`, `string.dump`, and loading compiled (binary) Lua. `__gc` metamethods are never called (`__close` works).

Limits:

- One call from the client (one event) may run for 100 ms; loading `main.lua` may take 2 s. A script that runs longer is stopped, also in the middle of a long `string`, `table` or `coroutine` function. Time spent waiting for the disk in `file` and `save` does not count, up to one second for each call.
- 64 MB of memory per add-on.
- An add-on that runs out of time or memory, or raises 10 errors, is switched off until the next reload (`F3+T`) or restart. A chat line says so. Errors you catch yourself with `pcall` do not count.

General rules of the functions below:

- A function returns `nil` where the answer is unknown: not in a world, empty slot, nothing targeted. Check before using the value.
- Texts may contain the game's `§` formatting codes (`§a` green, `§l` bold, `§r` reset, ...).
- Where the game shows styled text you get it twice: `text` has the letters you see, and `parts` is the same text as a list of styled parts. In the same way `title_parts` belongs to `title`, and so on. Parts go straight into `g:text`, `g:width` and `chat.show`. See "Styled text". A long text gives its first 128 parts and 64 KB.
- Colours are numbers: `0xRRGGBB`, or `0xAARRGGBB` with transparency (`AA` from `01` almost invisible to `ff` solid). Values up to `0xffffff` are solid.
- World positions are block coordinates. HUD positions are GUI pixels from the top left corner; the size of the screen in these pixels is `g:size()`.
- Wrong arguments raise an error that names the argument.

### Autocompletion

[equilient.lua](equilient.lua) describes every function, event and field to an editor. In Visual Studio Code, install the extension **Lua** by sumneko, save that file into the `addons` folder of an instance and open the folder. Names, arguments and explanations then appear while you type. The game does not read the file.

### Events

`client.on(event, fn)` registers `fn` for an event. Several functions may be registered for the same event (at most 64).

| Event | Arguments | When |
| --- | --- | --- |
| `"join"` | `returning` | The player entered a world or server. Also once after a reload inside a world. `returning` is `true` when the player only came back to an open session. See “Sessions” below. |
| `"leave"` | `info` | The player left, lost the connection or could not reconnect. Runs before `"stop"`. See “Leaving and reconnecting” below. |
| `"dimension"` | `name` | The dimension changed, for example to `"minecraft:the_nether"`. |
| `"screenshot"` | `shot` | The player took a screenshot with the key. Return `false` to skip the file and the chat line. Any one handler can cancel saving. |
| `"screenshot_saved"` | `path` | The player's screenshot was saved successfully. The path works with `file.read`, for example `"/screenshots/2027-01-01_12.00.00.png"`. |
| `"tick"` | | 20 times per second while in a world. |
| `"draw_hud"` | `g` | The HUD is drawn. See "Drawing". |
| `"draw_world"` | `w` | The world is drawn. See "Drawing in the world". |
| `"chat"` | `text`, `info` | A chat or system message arrived. Handlers receive plain text and its styled parts. Lines written by add-ons are skipped. See "Chat" below for the return value. |
| `"title"` | `kind, text, info` | A title, subtitle, action bar, time change or clear. |
| `"transfer"` | `info` | The server is about to send the player to another server. Return `{ask = true}` to let the player decide, and `escape = "stay"` with it to make Escape stay here. With `back = true`, cancelling on the way leads back here. See “Asking before a transfer” below. |
| `"toast"` | `kind, title, text` | The game is about to show a toast. Return `false` to keep it away. See "Bars, F3 and toasts". |
| `"tooltip"` | `stack, lines, info` | Change an item tooltip in place. |
| `"draw_item"` | `g, stack, where` | Draw over an item icon. The result is recorded. |
| `"entities"`, `"block_entities"`, `"chunks"` | lists | Batched changes before `"tick"`. See "Changes in the world". |
| `"wheel"` | `amount` | The wheel turned while playing with no screen open. The amount can be fractional. Return `true` to use it and keep the hotbar still. |
| `"stop"` | | Save any remaining data here. Called on leaving a world, switching off, reloading or quitting. The usual time, memory and file limits apply. Joining again starts another session with the same script variables. |
| `"setting"` | `id` | The player changed this setting of the add-on. `setting(id)` gives the new value. Comes at most once per tick for each setting, also on the title screen. Values from before your first `client.on("setting", ...)` are not reported. |
| `"focus"` | `focused` | The player switched to another window (`false`) or came back (`true`). Only while in a world. |
| `"key"` | `id`, `pressed` | One of the add-on's keys was pressed (`true`) or released (`false`). Works in play, over the HUD and in containers. Chat, other screens and text fields keep their keys private. |

### Leaving and reconnecting

```lua
client.on("leave", function(info)
  if info.kind ~= "lost" and info.kind ~= "kicked" and info.kind ~= "failed" then return end
  if info.attempt < 3 then return {reconnect = 10 * (info.attempt + 1)} end
end)
```

| Field | Meaning |
| --- | --- |
| `kind` | `"left"` for leaving on purpose, `"kicked"` for a disconnect sent by the server, `"lost"` for a broken connection, `"transfer"` for a move to another server, `"failed"` for a reconnect or a transfer that did not reach the world of the next server, `"session"` when another session came to the front and this one stays connected. |
| `reason` | The text shown to the player, in plain text. Empty when there is no message. |
| `address` | The server the player left. |
| `target` | Where a transfer goes, otherwise an empty string. |
| `attempt` | Zero when leaving a world and when a transfer fails. A failed reconnect gives 1, then 2 and so on until the player joins again. |

Return `{reconnect = seconds}` to offer another try after a kick, loss or failed attempt. Use 3 to 600 seconds, or 0 to go back to another server without waiting, as described below. The longest wait requested by an enabled add-on wins. Return nothing to sit this one out. Each handler gets its own table. The client ignores requests after a voluntary exit, a transfer, a failed login, and the game's own messages for a name in use or a login elsewhere. After its messages for a ban or the whitelist it goes only to another server, as described below. Many servers write their own messages. Check `info.reason` for those, as the `reconnect` example does.

After a transfer the client connects to the server that was lost, which may be closed by then. Two more fields choose another one:

| Field | Where the client goes |
| --- | --- |
| `origin = true` | The server the player chose in the beginning, however many transfers came after it. |
| `previous = true` | The server the player was on before the last transfer. |

```lua
client.on("leave", function(info)
  if info.kind ~= "lost" and info.kind ~= "kicked" and info.kind ~= "failed" then return end
  if info.attempt == 0 then return {reconnect = 0, previous = true} end
  return {reconnect = 5, origin = true}
end)
```

The disconnect screen names that server. One add-on asking for it is enough, and `origin` wins when both are asked for. Without a transfer they change nothing. The client joins as an ordinary connection, so after going back with `previous` there is no previous server any more and the next attempts try the same one again. Ask for `origin` then, as above, to go to the first one.

With `reconnect = 0` the client goes back at once and the disconnect screen does not appear. This works when the player was in the world of the lost server or a transfer to it failed, `origin` or `previous` leads to another one and the client has not done this in the last 30 seconds. In every other case 0 means 3 seconds.

The player can also go back without losing the connection, with [`session:reconnect`](#sessions). This adds a button under **Disconnect** while there is a server to go back to. **Disconnect** itself always leaves:

```lua
client.on("screen", function(info, s)
  local here = sessions.current()
  if info.name ~= "pause" or not here or not here.previous then return end
  s:button{at = s:find("menu.disconnect"), y = 24, text = "Back to the last server",
           on = function() here:reconnect{previous = true} end}
end)
```

Asking for a session turns on the [bar](#sessions), which also shows over the pause menu. Call `sessions.bar(false)` if you do not want it.

The disconnect screen counts down. The player can choose **Reconnect now** or **Cancel**. Escape, leaving the screen or using another menu action ends the countdown. Switching off removes that add-on's request. Reloading clears all requests. Only these servers and the same account can be used. There is no address argument. A failed attempt calls `"leave"` again before `"stop"` even without a world. The script keeps its variables between attempts.

### Asking before a transfer

A server can send the player to another server. The client then moves on at once, as in the original game, unless an add-on asks for a question first:

```lua
client.on("transfer", function(info)  -- info.address is this server, info.target the next one
  return {ask = true}
end)

client.on("screen", function(info, s)
  if info.name ~= "transfer" then return end
  s:draw(function()
    local now = transfer.status()
    if now and now.players and now.players < 30 then transfer.go() end
  end)
end)
```

The screen names the target and offers **Go there**, **Go without telling it was a transfer** and **Back to Server List**. The player stays connected to the old server until one of them is chosen. If that connection ends meanwhile, the question stays, without the add-ons. Transfers before the player has entered a world, and in sessions behind the screen, are not asked about.

Escape does the same as **Back to Server List**. With `{ask = true, escape = "stay"}` it does the same as `transfer.stay()` instead. One add-on that returns it is enough, but `escape` alone does not open the question.

Leaving the connecting screen with **Cancel** normally ends at the title screen or the server list. With `{back = true}`, which works with and without `ask`, the button is called **Back to the last server** and joins the server the player was on again, with the same account and as an ordinary connection. Cancelling that one leads to the server list. It does nothing when the new server cannot be reached or refuses the player. `"leave"` then comes with `"failed"`, and `{reconnect = 0, previous = true}` goes back, see [Leaving and reconnecting](#leaving-and-reconnecting). One add-on that returns `back` is enough.

These functions work while that screen is open. Otherwise they give `nil` or `false`. The screen itself is reported to `"screen"` as `transfer`, where you can add your own controls in the left margin.

| Function | Result | What it does |
| --- | --- | --- |
| `transfer.target()` | string or nil | The address the server wants to send the player to. |
| `transfer.status()` | table or nil | What that server last answered: `online` and, when it is, `ping`, `version`, `text` and, if the server tells them, `players` and `max`. Asks again when the last answer is a second old, so call it as often as you like. `nil` until the first answer. |
| `transfer.go()` | boolean | Goes there. Only the first answer counts: `false` when the player or another add-on has chosen already. |
| `transfer.go{quiet = true}` | boolean | The same, but the server sees an ordinary connection and gets no cookies from the old server. |
| `transfer.cancel()` | boolean | Leaves this server for the server list. |
| `transfer.stay()` | boolean | Drops the request, closes the question and goes on playing here. If the server asks again, `"transfer"` comes again. The screen has no button for this, so add your own in its left margin. Some servers close the connection themselves after they have sent a player on. |

### Sessions

With sessions, one window stays connected to several servers at once. A session is one connection with its own world, player, account and chat. There can be up to eight, and they share the settings, resource packs and add-ons of the instance, unless a session is opened with [settings of its own](#settings-of-one-session). One is in front. The others keep their connection, their world and their chat, without a picture. An open chest, a death screen or a question from the server waits in its session until the player comes back.

```lua
client.on("key", function(id, pressed)
  if id ~= "next" or not pressed then return end
  local all = sessions.list()
  for i, session in ipairs(all) do
    if session.front then return all[i % #all + 1]:show() end
  end
end)

client.on("session_chat", function(session, text, info)
  if info.sender and text:find("Alex", 1, true) then
    sound.play("minecraft:entity.experience_orb.pickup")
    session:chat("One moment, please")
  end
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `sessions.open(address, options)` | session or nil | Connects to a server in a new session. Without an address the player picks one from the server list. Works only while handling a key or a click, also one on a game screen or in a session menu. The client shows an address to the player and asks before it is used for the first time. Players with more than one account choose there which one to use. The other functions work on the session from its `"opened"` event on. If the player says no, `"closed"` comes instead. `nil` when a session cannot be opened now. |
| `sessions.list()` | list | The open sessions from left to right. |
| `sessions.current()` | session or nil | The one in front. |
| `sessions.get(id)` | session or nil | The one with this number. |
| `sessions.bar(on)` | | `false` hides the bar at the top of the window, for an add-on that draws its own. One add-on is enough to hide it. |

A session is a table that says how things were when you got it. It has `id`, `name`, `address`, `state` (`"connecting"`, `"playing"` or `"lost"`), `front`, `unread`, `window` while it has a window to look at, `reason` after a lost connection, and `origin` and `previous`, the addresses `session:reconnect` can go back to, as long as they are not the one it is on. Ask again for new values. These functions work on it at any time:

| Function | Result | What it does |
| --- | --- | --- |
| `session:show()` | boolean | Brings it to the front. `false` when it is gone. |
| `session:close()` | boolean | Leaves that server. Closing the one in front shows the one seen last. |
| `session:chat(text)` | boolean | Sends chat or, with a leading `/`, a command to that server without changing sessions. The rules and limits of `chat.send` apply. `false` while it is not in a world. |
| `session:volume(v)` | boolean | How loud the sounds sent by that server are while the session is behind the screen, from 0 to 1. They come from the direction they have around the player there and use that server's resource pack. Steps and other sounds the client makes on its own stay silent. The default is 0. |
| `session:volume()` | number | The present value. |
| `session:picture(options)` | string or nil | What the session looks like, for `g:image` and `w:image`. Call it each time you draw. Without options it is the last screen before the session went behind, up to 512 pixels wide. With `{live = true}` it is the world there as it is now. `nil` for the session in front and while there is nothing to show. |
| `session:detach(options)` | boolean, string or nil | Shows the session in a window of its own, to look at. See [below](#a-window-to-look-at). `false` and the reason when it cannot. |
| `session:attach()` | boolean | Closes that window. `false` when there was none. |
| `session:rename(name)` | boolean | Another name for the bar and for `name`, up to 64 bytes. Leave it out to go back to the server's. |
| `session:move(place)` | boolean | Moves it to this place in the list, counted from 1. |
| `session:reconnect(options)` | boolean | Joins the same server again with the same account, for a session behind the screen whose `state` is `"lost"`. With `{origin = true}` it goes to the server the player chose in the beginning, if that one had sent the player on, and with `{previous = true}` to the one before the last transfer. With one of these two the session in front can also go there. It leaves the server it is on, and this works only while handling a key or a click. `false` when there is no such server. |

`sessions.show(id)` is the same as `session:show()`, and so on for the others.

A live picture shows the world and the hand, without the HUD, particles, shader packs and screen effects. It moves for as long as you keep asking for it. This puts the servers behind the screen into the corner:

```lua
client.on("draw_hud", function(g)
  local x, y = g:size() - 164, 20
  for _, session in ipairs(sessions.list()) do
    local picture = session:picture{live = true}
    if picture then
      g:image(picture, x, y, 160, 90)
      g:text(session.name, x + 3, y + 3)
      y = y + 94
    end
  end
end)
```

| Option | Meaning |
| --- | --- |
| `live` | `true` for the world as it is now. Until its first picture is ready you get the last screen. |
| `width`, `height` | The size in pixels, 16 to 1280 and 16 to 720. Default 480 and 270. |
| `distance` | How many chunks far it shows, 2 to 16. Default 6. |
| `fps` | How often it is drawn, 1 to 60 times a second. Default 30. Several pictures take turns, one per frame of the game. |

Add-ons that ask for the same session share one picture. It has the largest size, distance and rate that any of them wants.

The first picture of a session makes the game stop for a moment, as changing sessions does. Each live picture needs graphics memory for the world it shows. The memory is given back ten seconds after you stop asking.

| Event | Arguments | When it runs |
| --- | --- | --- |
| `"session"` | `session` | A session changed. `session.kind` is `"opened"`, `"playing"`, `"shown"`, `"attached"`, `"lost"` or `"closed"`. `"attached"` means that its window to look at has closed. A session that loses its connection behind the screen stays in the list. One in front closes and makes way for the disconnect screen. `"closed"` is always the last event of a session. |
| `"session_chat"` | `session, text, info` | A line of chat arrived behind the screen. `text` and `info` are the same as in `"chat"`. `info.line` can be read and changed once that session is in front. |
| `"session_menu"` | `session` | The player clicked a session in the bar with the right mouse button. Return a list of items for its menu. See below. |
| `"session_title"` | `session, kind, text` | A `"title"`, `"subtitle"` or `"actionbar"` arrived behind the screen, for example the place in a queue. |

#### A window to look at

`session:detach{view = true}` opens a second window with what goes on in a session behind the screen: the world, the hand, the HUD and the chat, for example to watch a queue on another monitor.

```lua
client.on("session_menu", function(session)
  if session.front then return end
  if session.window then return {{text = "Close its window", on = function() session:attach() end}} end
  return {{text = "Watch in a window", on = function()
    local ok, why = session:detach{view = true, width = 640, height = 360}
    if not ok then chat.show("No window: " .. why) end
  end}}
end)
```

| Option | Meaning |
| --- | --- |
| `view` | Must be `true`. There are only windows to look at. |
| `x`, `y` | Where its picture begins, counted like `x` and `y` of `window.monitors()`. Leave both out and the system chooses. |
| `width`, `height` | The size it opens with, at least 160 and 90 and at most 7680 and 4320. Default 854 and 480. The player can change it. With more pixels than 2560 × 1440 the picture is enlarged. |
| `distance` | How many chunks far it shows, 2 to 32, but never farther than the game does. Default 10. |
| `fps` | How often it is drawn, 1 to 240 times a second. Default 30. |
| `hud` | `false` leaves out the HUD and the chat. |

The window takes no keys and no mouse. A click on it brings the session to the front, as `session:show()` does. It closes when its session comes to the front or is closed, when the player closes it, when `session:attach()` is called or when the graphics card gives up on it. A session that loses its connection keeps the window, with a note in its title, so it goes on after `session:reconnect()`. Each time but when the session is closed there is `"session"` with `kind == "attached"`. Call `detach` again while it is open to change `distance`, `fps` and `hud`.

The reason after `false` is `"in front"` for the session the player is in, `"closed"` for one that is gone and `"failed"` when the graphics card or the system refused.

The HUD is the one of vanilla, without the crosshair and without what add-ons draw or move. Particles, shader packs and screen effects are missing, as in a live picture. An add-on that asks for a live picture of the same session gets that of the window, without the HUD. Each window costs about as much as a live picture of its size, so a small one with few frames is best for waiting.

Everything else, such as `player`, `world`, `server`, `input`, `chat.send` and all other events, is about the session in front. When the player changes sessions, a script gets `"leave"` with `kind == "session"` and `"stop"` for the old one, then `"join"` for the new one. Check the argument before sending a command on joining, or it will be sent again on every change:

```lua
client.on("join", function(returning)
  if not returning then chat.send("/lobby") end
end)
```

A menu for a session in the bar:

```lua
local quiet = {}
client.on("session_menu", function(session)
  return {
    {text = "Mute", checked = quiet[session.id] == true, on = function()
      quiet[session.id] = not quiet[session.id] or nil
      session:volume(quiet[session.id] and 0 or 1)
    end},
    {text = "Reconnect", on = function() session:reconnect() end}
  }
end)
```

Each item has a `text` of up to 256 bytes, which can be styled, and `on`, a function to call when the player picks it. With `checked` it shows a box, ticked or empty. An add-on can have 16 items. Those of several add-ons follow each other, and **Close** always comes last. The client draws the menu, so it works wherever the bar does, also over the pause menu. Without any item the right button does nothing.

The first call of any of these functions turns on the bar at the top of the window. It shows in play when there are two or more sessions, and also over chat, containers, the pause menu, the death screen, the disconnect screen and the server list. Click a session to show it. Click its cross or press the wheel to close it. The right button opens the menu of `"session_menu"`. The plus opens the server list in a new session.

### Settings of one session

`sessions.open` takes settings and resource packs that count only for the new session. This opens a server to wait on, which needs little:

```lua
sessions.open("play.example.com", {
  options = {renderDistance = 4, maxFps = 60},
  packs = {"Simple.zip"},
  shaders = false
})
```

| Option | Meaning |
| --- | --- |
| `options` | Game settings with the names and values of `options.set`, except `graphicsPreset`. The server is told this render distance too. |
| `packs` | The resource packs in place of those the player chose, from bottom to top. The names are those in the folder `resourcepacks`, as `file.list("/resourcepacks")` gives them, or `"programmer_art"` and `"high_contrast"`. `{}` is for none. Packs of add-ons and of the server still apply. |
| `shaders` | `true` or `false` turns the shaders on or off. They can only be on when the add-on Shaders is switched on in the launcher. |

What you leave out stays as in the other sessions. These values are used for this session alone and are not written to `options.txt`. When the player or a script changes one of them in that session, the change stays with that session. They last until the session is closed, also when it moves to another server or is joined again. A wrong name or value and a pack that does not exist raise an error.

Different packs take their own graphics memory, and the first time they are loaded the game stops for a moment. Changing between the sessions afterwards does not load them again. Without an address the settings go to the server that the player picks.

### Recording

An add-on can write a connection to a file: everything the server sends that can be seen or heard, and the player's own movements, hands and inventory. The files are in the folder `replays` of the instance and end in `.eqr`.

A world cannot be recorded from the middle, because the server sends a chunk or an entity only once. So the client has to follow the connection from its beginning. `replay.arm(true)` in `main.lua` makes it do that from the next connection on, and `replay.record(name)` decides later whether to keep it:

```lua
replay.arm(true)
local rec

client.on("key", function(id, pressed)
  if id ~= "record" or not pressed then return end
  if rec and rec:state() == "recording" then return rec:stop() end
  local why
  rec, why = replay.record(client.date("%Y-%m-%d %H.%M.%S"))
  if not rec then chat.show("Cannot record: " .. why) end
end)

client.on("draw_hud", function(g)
  if rec and rec:state() == "recording" then
    g:text(("REC %d:%02d"):format(rec:time() // 60, rec:time() // 1 % 60), 4, 4, 0xff5555)
  end
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `replay.arm(on, options)` | | With `true` every connection from the next one on is written to a temporary file from its beginning. With `{again = true}` a connection can be recorded more than once, see below. Without `replay.record` that file is gone when the player leaves, also after a crash. One add-on is enough to switch it on. It is off again when the add-on is switched off or reloaded without calling it. |
| `replay.record(name)` | recording or nil, reason | Starts the recording now. It begins with the world, the player and the inventory as they are at this moment. Called while the player is still coming in, for example in `"join"`, it begins as soon as the player stands in the world. Until then `rec:time()` is 0, but chat that arrives from the call on is kept. What came before is kept only to build the world: earlier chat, titles, sounds and particles are not in the file. The name follows the rules of [Files](#files), without a folder and without an ending. |
| `rec:time()` | number | Seconds since the start, or the length of what is in the file once it has ended. |
| `rec:size()` | integer | Bytes on the disk so far, including the part before the start. |
| `rec:state()` | string | `"recording"`, `"saving"` for a moment at the end, `"saved"`, or why the recording ended early: `"the disk is too slow"`, `"no space"`, `"too large"` or `"the file could not be written"`. What was written until then can still be used. `"nothing was recorded"` means that the player left before it could begin; there is no file. |
| `rec:stop()` | boolean | Ends the recording, also while another session is in front. `false` when it had already ended. Leaving the server ends it too. |
| `replay.recording()` | recording or nil, name | The recording that is running on the connection in front. After a reload (F3+T) the add-on takes it over with this. `nil` when none is running. An add-on that asked for `again` then also gets the name of the last one that this connection had. |
| `replay.list()` | list | The names of all recordings in sorted order. |
| `replay.rename(from, to)` | boolean, reason | Renames a recording. When it gives `false`, the reason is `"no such recording"`, `"being recorded"`, `"name taken"` or `"the file could not be renamed"`, for example while it is open. |
| `replay.info(name)` | table or nil | What a recording is, without reading all of it. `nil` when there is no such recording or it cannot be read. |

The reasons of `replay.record` are `"not armed"` (this connection was not followed from its beginning), `"not in a world"`, `"already recording"`, `"already recorded"` (one recording for each connection, unless `again` is used), `"name taken"` (also by a recording that has just begun in another session), `"no space"` (less than 64 MB free) and the ones of `rec:state()`. With `again` there is also `"saving"`, see below.

`replay.info` gives a table with

| Field | Meaning |
| --- | --- |
| `length` | Seconds. |
| `version`, `protocol` | The version of the game, such as `"26.3"`, and its protocol number. |
| `playable` | `true` when this version of the game can play it. 26.4 and 26.4.1 play each other's, otherwise only the same version can. |
| `date` | When the player joined, such as `"2027-01-01 20:15:00"`, in local time. |
| `server` | The name of the server in the server list. Empty when that name is the address and the player hides server addresses. |
| `size`, `recording` | Bytes on the disk, and whether it is being written now. |
| `packs` | A list of the server's resource packs, each with `hash` and `present`: whether the client still has the file. `hash` is empty when the server gave none and the player did not use the pack. |

`file.remove("/replays/" .. name .. ".eqr")` deletes a recording that is not being written. Files that end in `.eqr` anywhere else cannot be removed, and `file` cannot write such files. To change what is in a recording, see "Changing a recording" below. Keep markers and titles next to them, as in `file.write("/replays/" .. name .. ".json", text)`.

#### Recording a connection more than once

Normally the file that follows the connection becomes the recording, and when that ends, nothing follows the connection any more. To stop and start again without leaving the server, ask for it when arming:

```lua
replay.arm(true, {again = true})

client.on("key", function(id, pressed)
  if id ~= "record" or not pressed then return end
  local rec = replay.recording()
  if rec then return rec:stop() end
  local ok, why = replay.record(client.date("%Y-%m-%d %H.%M.%S"))
  if not ok then chat.show("Cannot record: " .. why) end
end)
```

Each recording is then a file of its own, and the client goes on following the connection as if nothing were being recorded. So every recording begins with the world as it is at that moment. What was said and heard during an earlier one, or between two, is not in it. A recording can be played, renamed and deleted as soon as it is `"saved"`, and the next one does not need it. One recording runs at a time.

- `again` counts for the recordings that begin after the call.
- Every recording contains what came before it on the connection, because the world is built from that. When one begins, the client copies that part beside the game, so `"no space"` also means that there is no room for the copy. While a recording runs, the connection is written twice.
- The next recording can begin right after `rec:stop()`, unless the earlier one was so short that this copy is not finished yet. Then the reason is `"saving"`, and it works as soon as the earlier one is `"saved"`.
- When the disk fills up during a recording, the client stops following the connection to make room for the recording. After that the reason is `"no space"` until the player joins again.
- `date` of `replay.info` is the same for all recordings of a connection: when the player joined.
- An add-on that did not ask for it still gets `"already recorded"` after the first recording, also when another add-on did.
- `"join"` comes again after a reload (F3+T) and when a proxy moves the player to another of its servers. An add-on that starts recording by itself should look at the second value of `replay.recording()` first, or it will start again what the player has stopped:

```lua
client.on("join", function(returning)
  local running, last = replay.recording()
  if not returning and not running and not last then replay.record(client.date("%Y-%m-%d %H.%M.%S")) end
end)
```

The size depends on how far the player travels more than on the time: about 9 KB for each new chunk. A recording ends at 2 GB. When the game or the computer stops suddenly, the recording can be used up to about the last second. Writing runs beside the game, which never waits for the disk.

A reload (F3+T) does not end a recording. `replay.recording()` gives it to the add-on again.

### Playing a recording

`replay.open(name)` opens a recording in a session of its own, next to the server the player is on or from your button on the title screen. It appears in `sessions.list()` like the others, with `replay = true`, and all functions of [Sessions](#sessions) work on it.

```lua
local s

client.on("key", function(id, pressed)
  if not pressed then return end
  if id == "open" then
    local why
    s, why = replay.open("my recording")
    if not s then chat.show(why) end
  elseif s and id == "pause" then s:speed(s:speed() == 0 and 1 or 0)
  elseif s and id == "back" then s:time(math.max(0, (s:time() or 0) - 10))
  end
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `replay.open(name)` | session or nil, reason | Opens a recording at its start. The functions below work on the session at once, so `s:speed(0)` or `s:time(30)` right after it decide how and where it opens. Time does not run before the world is on the screen. Works only while handling a key or a click. A recording whose beginning is damaged closes again with a message. The reasons are `"no such recording"` (also when it cannot be read), `"made with Minecraft 26.3"`, `"a recording is open already"`, `"no free session"` and `"not available now"`. |
| `replay.playing()` | session or nil | The recording in front, if there is one. Unlike the functions of `sessions`, this does not bring up the bar with the sessions. |
| `session:time()` | number, number or nil | Where it is, in seconds from the start of the recording. The second result is where it is going, while it is on its way after `session:time(seconds)`. |
| `session:time(seconds)` | number, number or nil | Goes there, forwards or backwards. The client does it over the next frames, 50 milliseconds at a time, so the call returns at once and `session:time()` tells when it has arrived. Values past the end stand for the end. |
| `session:speed()` | number | The present speed, at first 1. |
| `session:speed(x)` | number | From 0, which stops everything, to 16. |
| `session:length()` | number | Seconds. It becomes shorter when a part of the file turns out to be damaged; the recording then ends before that part. |

These functions return `nil` for a session with a server and for one that is gone. At the end the picture stands still and the session stays open.

The world, its sounds and its particles run at the speed of the recording. Screens, `"tick"` and a camera placed with `camera.place` always run at the normal 20 ticks per second, so a camera can fly through a world that stands still. Without a placed camera the player looks through the eyes of the one who recorded: hands, inventory, health and chat are theirs. `player` functions tell about them too. `camera.place`, `camera.follow` and add-on screens keep working when they die. Screens they had open are not shown.

Going back starts again from the beginning and runs quickly up to the point asked for. The time that takes depends on how much there is before it.

`"join"` comes once, when the recording opens, and `"leave"` when it closes. Asking for a reconnection there does nothing. Going to another time gives neither, and nor does a change of server inside the recording. As with every session, changing to another one and back gives them too. `"dimension"` comes when the dimension is another one than before, once after going to another time. Lines of chat reach `"chat"` while the recording runs, not while it goes to another time. An add-on that keeps a log of the chat should look at `replay.playing()` first.

#### Making a video

`session:export` draws the recording one picture after the other and writes an `.mp4` file. The video runs evenly, no matter how long a picture takes to draw. Before it takes a picture, the client waits until the terrain is complete, but not longer than ten seconds.

```lua
-- Ten seconds at a quarter of the speed, with the camera on a circle
local x, y, z = camera.pos()
local job, why = s:export{file = "circle", frames = 600, fps = 60, width = 1920, height = 1080,
  frame = function(i)
    local a = i / 600 * 2 * math.pi
    camera.place(x + 8 * math.cos(a), y + 3, z + 8 * math.sin(a), math.deg(a) + 90, 15)
    return 30 + i / 60 / 4  -- this picture shows the recording at this second
  end}
if not job then chat.show(why) end
```

| Option | Meaning |
| --- | --- |
| `file` | The name, without a folder and without `.mp4`. The video is written to `/replays/video/`. |
| `frames` | How many pictures, up to 10,000,000. |
| `fps` | Pictures for each second of the video, 1 to 240. The default is 60. |
| `width`, `height` | Even numbers from 64 up to 7680 and 4320. The default is 1920 by 1080. |
| `bitrate` | Megabits per second, 1 to 400. The default depends on the size and `fps`, 20 for 1080p at 60. |
| `hud` | With `true` the HUD is in the picture, also what add-ons draw on it. Without it there is only the world, as with F1. Screens, toasts and F3 are never in it. |
| `sound` | With `true` the sounds of the game are in the video, as loud as the player has set them and heard from where the camera is. They do not come out of the speakers meanwhile. Each picture gets its share of the sound, so both always fit together. Sounds keep their normal pitch at any speed, and a jump in time cuts them off. Without it the video has no sound. |
| `frame` | Called with the number of the picture, from 1, before it is drawn. Here `camera.place` takes effect at once, without the smoothing between ticks. It may return the second of the recording the picture shows. Going on by less than two seconds plays what lies between, anything else jumps there like `session:time`. Without a result the recording runs at `session:speed()`. An error ends the export. |

| Function | Result | What it does |
| --- | --- | --- |
| `session:export(options)` | job or nil, reason | Starts. Works only while handling a key or a click and for the recording in front. The reasons are `"not playing a recording"`, `"already exporting"` (also while the last video is still being saved), `"name taken"`, `"no space"` (less than 64 MB free) and `"the folder could not be made"`. |
| `job:progress()` | integer, integer | The pictures taken and how many there will be. |
| `job:state()` | string | `"exporting"`, `"saving"` after the last picture, `"saved"`, `"cancelled"`, `"the add-on failed"`, `"not enough graphics memory"`, `"the sound could not be made"` or `"the video could not be written"`. Windows N has no encoder unless the Media Feature Pack is installed, and not every size works on every computer. |
| `job:cancel()` | boolean | Ends it, also while it is saving. Nothing is left on the disk unless the state was `"saved"`. A reload (F3+T) does the same. Closing the recording or changing to another session does it while pictures are still being taken. |

While it runs, the window shows the pictures as they are taken, with screens on top, so an add-on can open one with the progress and a button to cancel. It goes on while the window is minimized. `"tick"` and the clock of cameras, screens, sounds and the other sessions follow the video and not the real time.

**Playing sends nothing.** Chat, commands, `net.send` and movement go nowhere, although functions such as `chat.send` return the same as with a server. The resource packs the player had are used, in the same order, when the client still has them. A line in the chat names each one that is missing or damaged; the others still work. Skins that are not stored show the default skin, and link previews stay off. Messages that were signed are checked as far as the recording allows; the others have the mark for messages that are not secure. The recording and the server list are not changed, and the chat is not written to the log a second time.

**What is in a recording.** Tell players before they give one to somebody else. It holds the chat that arrived while it ran, also private messages, the names and skins of other players, the coordinates, the inventory and every container that was opened. It does not hold the login, the account, messages as they were typed, cookies, transfers to other servers, the addresses of resource packs, dialogs, server links and the reason for a kick. Of the plugin channels it holds only `minecraft:brand` and those that a built-in add-on draws with (`minecraft:gcb` and `gcb:bulk_data` while GCB is on). Data for `net.on` is not in it.

#### Changing a recording

A [worker](#workers) can read a recording piece by piece and write a new one. Cutting, leaving out the chat or hiding names are all done this way. The old recording stays as it is.

`cut.lua`
```lua
-- worker.start("cut.lua", {from = "castle", to = "castle short", first = 60, last = 90}, print)
local job = ...
local old = assert(replay.read(job.from))
local new = assert(replay.write(job.to, old))
local quiet = {}
for _, name in ipairs{"system_chat", "player_chat", "disguised_chat", "set_action_bar_text", "set_title_text", "sound", "sound_entity"} do
  quiet[replay.packet(name)] = true
end
local began = false
for seconds, kind, id, data in old.next, old do
  if seconds > job.last then break end
  if kind == "tick" and seconds >= job.first and not began then
    new:add(seconds, "start")
    began = true
  end
  -- What came before has to stay, because it holds the world. Only what was said and heard is left out
  if kind ~= "start" and (began or kind ~= "play" or not quiet[id]) then new:add(seconds, kind, id, data) end
end
assert(new:close())
```

| Function | Result | What it does |
| --- | --- | --- |
| `replay.read(name)` | reader or nil, reason | Opens a recording. The reasons are `"no such recording"`, `"being recorded"` and that it was made with another version of the game. |
| `reader:next()` | seconds, kind, id, data | The next piece, or `nil` at the end. `seconds` counts from the start of the recording and is negative for what came before it. |
| `reader:close()` | | Closes it. The end of the worker does that too. |
| `replay.write(name, reader)` | writer or nil, reason | Begins a new recording with the version, server and date of the one in `reader`. The reasons are `"name taken"` and `"no space"`. The file appears when it is closed. |
| `writer:add(seconds, kind, id, data)` | | Adds a piece in the form in which `reader:next` gives it. The first one is where the new file begins, and time never goes back. |
| `writer:close()` | boolean, reason | Finishes the file and waits until it is on the disk. Without this nothing is left of it. |
| `replay.packet(name, phase)` | integer or nil | The number of a packet in this version of the game, such as `"system_chat"`, for comparing it with `id`. `phase` is `"play"`, the default, or `"configuration"`. |

`replay.list`, `replay.info` and `replay.rename` work in a worker too. The kinds of pieces:

| `kind` | What it is |
| --- | --- |
| `"play"`, `"configuration"` | A packet of the server. `id` is its number and `data` its bytes, for `bytes.unpack`. |
| `"tick"` | A tick of the game. `data` is `false` while the player's body was not there yet, as after joining. |
| `"start"` | The recording begins here. Everything before is only used to build the world. There is exactly one, and a writer needs it. Put it in front of a tick. |
| `"body"`, `"item"`, `"act"`, `"me"`, `"pack"` | The player's own movements, inventory slots, hands, name and the resource packs in use. They belong to the tick before them. Pass them on unchanged or leave them out. |

Packets differ between versions of the game, so look at `id` and `data` only with that in mind. The part before the start stays in the file, also with everything you do not leave out.

### Before the game acts

The new events below work while in a world. The client asks add-ons in order of id, then their functions in registration order. Every handler gets a turn, even after a veto. One `false` wins. A change to a sound or a line of chat is what the next function receives. An error leaves that handler's decision out. Return nothing to leave things alone.

| Event | Arguments | What can change |
| --- | --- | --- |
| `"control"` | `id, pressed` | A control in play, with no screen open. The id is the one in Controls, for example `"key.attack"`, `"key.use"`, `"key.drop"`, `"key.hotbar.3"` or `"key.togglePerspective"`. Return `false` on a press to keep the press, its repeats and its release from the game. Keys of add-ons on the same button still get their `"key"` event. Escape and unbound buttons are private. Use `"key"` for your own bindings. |
| `"slot"` | `slot, button, action` | A player action in an open inventory or container, before the items change or a packet goes out. Return `false` to cancel. Slots start at 1 as in `screen.slots()`. A click outside gives `nil`. |
| `"turn"` | `yaw, pitch` | The player turns the view with the mouse. The arguments are the degrees to turn, after sensitivity. Return `false` to keep the player's head still. Runs up to once per frame, so keep it short. |
| `"screen"` | `info, s` | A game screen has been laid out, also after a resize or a reload, or when the game builds its buttons again. Add widgets now. On the first layout only, return `false` to refuse opening it. A refused server container is closed with the server too. |
| `"screen_closed"` | `info` | The screen went away. Laying it out again and refusing the first layout do not count as closing it. |
| `"screen_key"`, `"screen_click"`, `"screen_drag"`, `"screen_wheel"` | | Keys and the mouse on a game screen. See "Keys and the mouse on game screens". |
| `"attack"` | `target, item` | Before a hit, swing or start of mining. Return `false` to cancel it. Holding the button on one block asks once. |
| `"use"` | `target, item, hand` | Called in the order the game tries `"main"` and `"off"`. Return `false` to skip this hand and let the game try the next. |
| `"break"` | `block` | After a local break. `block` holds `id, x, y, z` from before the change. This is a notification. |
| `"sound"` | `info` | A sound is starting. `info` holds `id, category, x, y, z, volume, pitch, relative`. Loops get one call. Return `false` to skip the sound and subtitle, or a table such as `{volume = 0.3, pitch = 1, id = "minecraft:block.note_block.pling"}`. Each field is optional. Volume ranges from 0 to 1024 and pitch from 0.5 to 2. |
| `"chat_send"` | `text, command` | The player sends chat. A command has `command == true` and comes without its leading slash. Return `false` to cancel, or a replacement string. The same character filter, length, permissions and signing apply. A command stays a command. |
| `"suggest"` | `text` | The player is typing a command in the chat. `text` runs from the `/` to the cursor. Return `{from = n, items = {...}}` to add completions. See “Completing other commands”. |

The slot actions are `"click"`, `"shift"`, `"clone"`, `"drag"`, `"collect"`, `"drop"` and `"swap"`. Mouse buttons are 1 left, 2 middle and 3 right. Drop uses 0 for one and 1 for the stack. Swap gives the hotbar number 1 to 9, or 0 for the offhand. A drag checks the destinations before it sends anything.

Calls to `input`, `screen.click`, `sound.play`, `chat.send` and `particles.spawn` skip their corresponding filters. A sign-in command skips add-ons altogether. The client checks the first word, ignoring case and any namespace. The reserved names are `login l log register reg changepassword changepass cp unregister unreg auth authme 2fa totp email recovery captcha pin premium password`.

In `"attack"` and `"use"`, `target` is like `player.target()` or `nil` for air. `item` is the stack in that hand or `nil` for an empty hand. These checks run before the action is predicted or sent. Actions from `input` skip all three events.

### Adding to game screens

`info.name` is one of `title`, `inventory`, `creative`, `container`, `chat`, `sign`, `book`, `block` (block editors), `dialog`, `advancements`, `statistics`, `social`, `options`, `pause`, `death`, `disconnect`, `loading`, `confirm`, `message`, `credits`, `conduct`, `demo`, `transfer` or `restrictions`. `info.type` gives the menu id of a container, for example `"minecraft:generic_9x3"`, and the page of the options: `main`, `video`, `sound`, `controls`, `mouse`, `keys`, `chat`, `skin`, `language`, `accessibility`, `online`, `packs`, `font`, `equilient`, `world` or `rules`. `info.title` gives its public heading. Both are empty strings when unavailable. A panel can also give its rectangle in `info.x, info.y, info.w, info.h`.

Use the eight widget methods, `widget:set` and `widget:get` from “Screens” below. Use `s:draw(function(g, mouseX, mouseY) ... end)` for a drawing each frame above the game screen and below your widgets. Click a field to type in it. Escape goes to the game except while the player is choosing a binding. The next layout replaces your widgets and drawing functions. You cannot call `s:close()` or `s:layout()` on a game screen. Use `screen.close()` from a button to close a menu that the player could dismiss.

The pause menu, death, loading, disconnecting, confirmations, required dialogs and other screens needed to leave or keep the connection ignore vetoes. On these screens the left margin is available for drawing and controls, and the game's widgets can only be read. On the pause menu your controls may also lie below the last button of the game, from 4 pixels under it, over the whole width. Screens dealing with addresses, accounts or passwords are private.

`title` is the title screen and the only one that comes outside a world. Its left margin is yours except for the lowest 24 pixels, and a button there may open a screen of your add-on, see “Screens” below. Outside a world there is no `"tick"`, `player` and `world` give `nil` or `false`, and web requests wait for the next server. Files, `setting` and `save` work. The server list, Direct Connection and the accounts stay private.

A complete `main.lua` for a button on the inventory follows.

```lua
client.on("screen", function(info, s)
  if info.name ~= "inventory" then return end
  s:button{x = info.x + info.w + 2, y = info.y, w = 56, text = "Count",
           on = function()
             local n = 0
             for _, item in ipairs(screen.slots()) do
               if item then n = n + item.count end
             end
             chat.show(tostring(n) .. " items")
           end}
end)
```

### The game's own widgets

`s` also finds the buttons, sliders and fields that the game put on the screen, so that you can move them, hide them or put your own in their place.

| Function | Result | What it does |
| --- | --- | --- |
| `s:find(id)` | widget or nil | The first of the game's widgets with this id. |
| `s:widgets()` | list | All of them, in the game's order. |
| `widget:get()` | table | `id`, `kind`, `text`, `x`, `y`, `w`, `h`, `active` and `visible`. `kind` is `"button"`, `"toggle"`, `"choice"`, `"slider"`, `"field"`, `"list"`, `"label"`, `"tabs"` or `"other"`. The contents of a field stay private, so a field has no `text`. |
| `widget:set{...}` | | Changes `x`, `y`, `w`, `h`, `text`, `tooltip`, `active` or `visible`. The game writes its own text and tooltip again when the value changes. |
| `widget:press()` | boolean | Presses a button, toggle or choice as soon as your function has returned. Counts towards the 16 actions per tick of “Input and screens”. `false` when it cannot be pressed now, also during the `"screen"` event. The two full screen options and the button for the folder of resource packs need a key, a click or a command, like `window.mode`, and give `false` otherwise. |
| `widget:room(height)` | boolean | In a list of options: moves this row and the ones below it down, so that something of yours fits above it. `false` outside a list. |

The id of an option is its name in `options.txt`, for example `"fullscreen"` or `"gamma"`. In Controls it is the name of the control, for example `"key.jump"`. Any other widget has the translation key of its text, for example `"gui.done"`, `"options.video"` or `"menu.returnToGame"`. What the game draws without a widget, such as the slots, the recipe book and the creative tabs, is not in the list.

Give your widget `at = widget` to place it on one of the game's. Then `x` and `y` count from that widget's corner, and `w` and `h` start out as its size. It moves along when the player scrolls the list and is cut off where the list ends.

This puts one button in the place of the two full screen options:

```lua
local modes = {"windowed", "borderless", "exclusive"}

client.on("screen", function(info, s)
  if info.name ~= "options" or info.type ~= "video" then return end
  local full, exclusive = s:find("fullscreen"), s:find("exclusiveFullscreen")
  full:set{visible = false}
  exclusive:set{visible = false}
  local now = 1
  for i, mode in ipairs(modes) do if mode == window.mode() then now = i end end
  s:choice{at = full, w = 310, text = "Window", options = {"Window", "Borderless", "Exclusive"}, value = now,
           on = function(i) window.mode(modes[i]) end}
end)
```

### Keys and the mouse on game screens

These run before the game's screen gets the input, and after the widgets of add-ons, which keep what they use. Return `false` to keep it from the game. The last argument is the `info` of the `"screen"` event.

| Event | Arguments | When it runs |
| --- | --- | --- |
| `"screen_key"` | `name, pressed, info` | A key such as `"a"`, `"left.shift"` or `"f5"` was pressed or released. |
| `"screen_click"` | `x, y, button, pressed, info` | A mouse button was pressed or released. Left is 1, middle 2 and right 3. Positions are in GUI pixels. |
| `"screen_drag"` | `x, y, button, dx, dy, info` | The mouse moved with a button held. |
| `"screen_wheel"` | `x, y, amount, info` | The wheel turned, up or down or sideways. |

Refusing a press also takes its repeats and its release away from the game. You hear of a release only when you heard of the press, and refusing the release alone has no effect.

For `"screen_key"` the `info` also has `shift`, `control` and `alt`, which are `true` while that key is held.

Keys typed into a text field are private, and so are Escape and the game's own shortcuts such as F2 and F11. The chat screen is an exception for keys that type nothing: Tab, Page Up, Page Down and F1 to F12 arrive while the player writes, but a press does not arrive together with Ctrl or while a sign-in command is being written. There `info.completing` is `true` when Tab belongs to the game: the list of completions is open, the text starts with `/`, or the word before the cursor can be completed. Screens that ignore vetoes ignore them here too. A press counts as a click or a key of the player for `client.copy` and `window.mode`.

```lua
client.on("screen_key", function(name, pressed, info)
  if name == "r" and pressed and info.name == "container" then
    for slot, item in ipairs(screen.slots()) do
      if item and item.id == "minecraft:rotten_flesh" then screen.click(slot, "left", true) end
    end
    return false
  end
end)
```

This leaves Tab to the completions and uses it for something else the rest of the time:

```lua
client.on("screen_key", function(name, pressed, info)
  if info.name ~= "chat" or name ~= "tab" or not pressed or info.completing then return end
  next_tab(info.shift and -1 or 1)
  return false
end)
```

### Commands

A complete `main.lua` for `/greet` follows.

```lua
client.command("greet", {
  help = "Say hello on this screen",
  usage = "<name>",
  complete = function(words, i)
    if i == 1 then return {"Alex", "Steve"} end
    return {}
  end,
  run = function(words, text)
    chat.show("Hello, " .. (words[1] or "everyone") .. "!")
  end
})
```

| Function or field | What it does |
| --- | --- |
| `client.command(name, options)` | Registers or replaces a local command. Use up to 64 names per add-on, each 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. The sign-in names above are reserved. Pass `nil` for the options to remove a command. |
| `help`, `usage` | Optional styled tooltip and hint after the name, up to 1024 bytes each. |
| `run(words, text)` | Required. Gets the words after the name, starting at 1, and that whole part as one string. An error puts a red line in chat. |
| `complete(words, i)` | Optional. Gets the words up to the cursor and the number of the word being completed. Runs when the text or cursor changes. Return a list of up to 100 strings of up to 64 characters. Tab uses the same popup as server commands. |

With add-on id `hello`, the command is always available as `/hello:greet`. The short name wins over the server. If the client or an earlier registration owns it, the log tells you to use the long name. Typed commands go into history and stay local. `chat.send("/greet")` also runs the command. A server's clickable `run_command` cannot run it.

### Completing other commands

`"suggest"` adds entries to the completions of any command typed in the chat, including those of the server.

```lua
client.on("suggest", function(text)
  local from = text:match("%[()[%w_]*$")
  if from then
    return {from = from, items = {{text = "damage=", tooltip = "Wear"}, "damage_resistant="}}
  end
end)
```

`text` runs from the `/` to the cursor. An entry replaces everything from byte `from` to the cursor. Each item is a string or `{text = ..., tooltip = ...}`, with the same limits as `complete`. Only entries that start with what is already typed there appear, ignoring case. They follow the client's and the server's own, without duplicates. With `first = true` in the table they come before them, in the order of your list, and one that is there already moves up. If the server is asked for completions, the event comes after its answer. It never comes for ordinary chat or for a sign-in command.

### Libraries and shared functions

A library is an ordinary add-on. Here are all three files of one.

`labels/addon.json`
```json
{"api": 1, "id": "labels", "name": "Labels"}
```

`labels/main.lua`
```lua
share.offer("count", function(items) return #items end)
```

`labels/sub/file.lua`
```lua
return function(n) return tostring(n) .. " slots" end
```

A second add-on can use both. Put `{"api":1,"id":"bag","name":"Bag","needs":["labels"]}` in its `addon.json` and this in its `main.lua`.

```lua
local label = require "labels:sub.file"
client.on("screen", function(info)
  if info.name == "inventory" then
    chat.show(label(share.call("labels", "count", screen.slots())))
  end
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `require "id:sub.file"` | module | Loads `sub/file.lua` from an enabled add-on once in the caller's state. Code uses the caller's storage, permissions and limits. An unprefixed `require` in that file looks in the library. |
| `share.offer(name, fn)` | | Makes a function in your state available to other add-ons. Pass `nil` to withdraw it. Up to 64 functions, with names of 1 to 64 letters, digits, underscores, dots or hyphens. |
| `share.call(id, name, ...)` | results or nil | Calls the offered function. A missing add-on or function gives `nil`. Arguments and results are copies. Use nil, booleans, finite numbers, strings and tables as for `json.encode`. Up to 1024 values and 4 MB in each direction. Errors and time count for the caller. Calls in a circle, into a stopping add-on or more than 12 levels deep raise an error. |

### Workers

A worker is a second script of your add-on that runs beside the game on its own thread. It can work for minutes and never costs a frame. Use one for large files, long calculations and for changing recordings.

`main.lua`
```lua
local helper, why = worker.start("count.lua", {file = "big.txt"}, function(message, reason)
  if message then chat.show("Lines so far: " .. message)
  elseif reason ~= "done" then chat.show("It did not work: " .. reason) end
end)
```

`count.lua`
```lua
local job = ...
local n = 0
for _ in file.read(job.file):gmatch("\n") do
  n = n + 1
  if n % 100000 == 0 then worker.send(n) end
end
worker.send(n)
```

| Function | Result | What it does |
| --- | --- | --- |
| `worker.start(file, value, fn)` | worker or nil, reason | Runs a file of the add-on in a new worker, which gets a copy of `value` as `...`. `fn(message)` is called on a later tick for every message of the worker, in order. At the end `fn(nil, reason)` comes once: `"done"`, `"stopped"`, or the error with its line, which is also in the log. Gives `nil, "too many workers"` when four are running. |
| `helper:send(value)` | boolean | Puts a copy of a value into the queue of the worker. `false` when it has ended or when 64 MB are waiting there. |
| `helper:stop()` | boolean | Stops it, also in the middle of a loop. `false` when it has ended or was stopped before. |

These two exist only in the worker:

| Function | Result | What it does |
| --- | --- | --- |
| `worker.receive(seconds)` | value or nil | Takes the next value out of the queue and waits for one if there is none. With `seconds` it waits no longer than that and then gives `nil`. |
| `worker.send(value)` | | Sends a message to the add-on. When 64 MB are waiting, it waits until there is room. |

Values are copied, nothing is shared. They can be booleans, numbers, strings with any bytes, and tables of these, up to about 40 MB each. A message cannot be `nil`; the first value for `worker.start` can.

**A worker cannot touch the game.** It has the functions of Lua, `require` for files of the same add-on, `print`, `json`, `bytes`, `crypto`, `file` and a part of `replay`, and nothing else. Send it what it needs to know, and do what it finds out in `fn`. It has 64 MB of memory of its own and no limit of time. An error ends only the worker. Workers go on when the player leaves a server. A reload (F3+T), switching the add-on off and closing the game stop them.

### client

| Function | Result | What it does |
| --- | --- | --- |
| `client.on(event, fn)` | | See above. |
| `client.translate(key, ...)` | string | Looks up game or resource pack text in the player's language. For example, `client.translate("chat.type.text", "Steve", "Hi")` gives `"<Steve> Hi"` in English. Up to 32 arguments, each a styled text, a number or a boolean. The result is plain text. |
| `client.picture(w, h)` | picture | Makes a transparent picture to draw on the HUD. See "Pictures". |
| `client.picture(data)` | picture or nil | Decodes PNG or JPEG bytes. See “Pictures”. |
| `client.blocks()` | blocks | Makes an empty group of blocks to draw in the world. See "Groups of blocks". |
| `client.time()` | integer | Milliseconds from a steady clock. Only differences between two calls mean something. |
| `client.time(precise)` | number | The same with the fraction when `precise` is `true`, for example to measure frames. |
| `client.now()` | number | Seconds since 1970, with milliseconds after the point. Use it to compare with a time sent by the server. |
| `client.date(format)` | string | The local date and time. `format` uses `%Y %y %m %d %H %I %M %S %p %a %A %b %B %j %U %w %W %%`; default `"%Y-%m-%d %H:%M:%S"`. |
| `client.fps()` | integer | Frames drawn in the last second. |
| `client.language()` | string | The game's language, for example `"en_us"` or `"ko_kr"`. |
| `client.language(code)` | boolean | Chooses a language as the options screen does: it is saved and the packs are read again. `false` for an unknown code. Only while your add-on handles a key, a click or a command. |
| `client.languages()` | list | The languages to choose from, each with `code`, `name` and `region`. |
| `client.pack_screen(on)` | | With `false`, applying resource packs inside a world does not cover the game with the loading screen. The game stops for a moment instead, longer for large packs. Joining a server is unchanged. If any add-on passes `false`, it applies. `true` takes the request back. |
| `client.reload()` | | Reads the resource packs and add-ons again, like F3+T. Only while your add-on handles a key, a click or a command. |
| `client.version()` | string, string | The version of Equilient and of Minecraft, for example `"0.1.0"`, `"26.4.1"`. |
| `client.copy(text)` | | Puts text on the clipboard. Use it inside the add-on's `key` event, a player `click` or `key` in its own screen, or a widget callback triggered by a click or key, including buttons and list rows on game screens. Other calls raise an error. There is no function to read the clipboard. |

### Items and tooltips

An item table has `id`, `name`, `count` and, for items that wear out, `damage` and `max_damage`. Keep the table you received to read its components later. A string such as `"minecraft:apple"` gives the default stack.

| Function | Result | What it does |
| --- | --- | --- |
| `item.component(stack, id)` | value or nil | Reads one component, including defaults, changes and removals. Values are strings, numbers, booleans and tables. Text components give plain text. For example, `item.component("apple", "minecraft:food").nutrition` is 4. |
| `item.components(stack)` | list | Names of the components on this stack. |
| `item.tagged(stack, id)` | boolean | Tests the server's item tags, for example `item.tagged(stack, "minecraft:swords")`. |
| `item.redraw()` | | Drops this add-on's recorded item drawings. Use it when a setting or another value used by the drawing changes. |
| `item.save(stack)` | string or nil | Writes the item id, component changes in SNBT and count. Gives `nil` for an empty stack. |
| `item.load(text)` | table or nil | Reads a saved stack into a table like `player.item`. An unknown item, unknown component or unreadable text gives `nil`. |

The text is the part of `/give` after the player name. A space separates the count, which defaults to 1 on input. For example, `minecraft:stone 3` gives three stones. Square brackets hold the changes to the item's default components. A leading `!` removes a component. The client writes the count even for a single item. `item.load` accepts up to 2 MB of text. A server can still reject an item that the client can read.

```lua
local stack = item.load('minecraft:diamond_sword[minecraft:custom_name={text:"Ruby",color:"red"},!minecraft:damage] 1')
if stack then
  local saved = item.save(stack)
  assert(item.save(item.load(saved)) == saved)
end
```

`client.on("tooltip", function(stack, lines, info) ... end)` runs for an item's tooltip. `info.advanced` follows F3+H. `info.shift` tells whether Shift is down. `info.slot` starts at 1, or is `nil` away from a slot. `info.screen` uses the names of the `"screen"` event. Drawing a picture with `g:item` alone does not open a tooltip.

Read a line as `lines[i].text`. Use `table.insert`, `table.remove` or assignment to change the list. Moving an entry without changing its text keeps the original formatting, including the game's own styles. A later handler sees the edited list. These are the entries you can put in it.

| Entry | What appears |
| --- | --- |
| `"Hello"` or `{{text="Hi", color=0xffcc55}}` | A line of plain or styled text. |
| `{item = stack, count = 3}` | An item table or id. The count is optional. |
| `{items = {"apple", false, {id="stone", count=5}}, columns = 9}` | A grid with counts. Use `false` for an empty place. Columns range from 1 to 16. The default is 9. |
| `{image = "pictures/x.png", w = 16, h = 16}` | A PNG in the package. Width and height are 1 to 256 each. |
| `{bar = 0.4, color = 0x55ff55, w = 60}` | A fraction from 0 to 1. Width is 1 to 512. |

A tooltip has room for 256 lines and 256 item cells. One new line of text can use 4096 bytes. The client keeps the result while the screen, stack, slot, Shift and advanced setting stay the same. Return `true` to refresh while it stays open, at most once per tick.

```lua
client.on("tooltip", function(stack, lines, info)
  if info.shift then table.insert(lines, stack.id) end
  if stack.max_damage then
    table.insert(lines, {bar = 1 - stack.damage / stack.max_damage})
  end
end)
```

`client.on("draw_item", function(g, stack, where) ... end)` draws after the count and durability bar. `where` is `"hotbar"` (including the offhand), `"slot"` or `"cursor"`. The top left of the 16 by 16 icon is (0, 0). Drawing is clipped to four extra pixels on each side. There are 64 drawing calls and 1024 bytes of text per recording. The game replays the result for the same stack and place until it changes, you call `item.redraw()` or the script reloads. It keeps up to 512 recordings per add-on, discarding the oldest first. `g:smooth()` does not request new item drawings.

### player

Outside a world, player queries return `nil`. The actions `player.select` and `player.look` return `false`.

| Function | Result | Meaning |
| --- | --- | --- |
| `player.name()` | string | The player's name. |
| `player.uuid()` | string | The player's UUID with hyphens. |
| `player.team()` | string or nil | The name of the player's team. `server.team` tells more about it. |
| `player.pos()` | x, y, z | Position of the feet. |
| `player.rotation()` | yaw, pitch | `yaw` from -180 to 180: 0 south, 90 west, 180 north, -90 east. `pitch` from -90 (up) to 90 (down). |
| `player.velocity()` | x, y, z | Movement in the last tick, in blocks per tick. |
| `player.health()` | health, max, absorption | 20 is ten hearts. |
| `player.vehicle()` | table or nil | What the player rides, with `number`, `id`, `name`, `health`, `max_health`, `jump` and `can_jump`. The jump charge goes from 0 to 1. A vehicle without hearts has zero health. On foot this gives `nil`. |
| `player.attack_charge()` | charge, ticks | The crosshair attack charge from 0 to 1 and the time in ticks for a full charge at the current server-set attack speed. Gives `nil` outside play, while dead or spectating, or without a usable attack speed. |
| `player.using()` | item, ticks | The item in use, in the same form as `player.item`, and how many ticks it has been in use. Gives `nil` with nothing in use. |
| `player.cooldown(item)` | left, total | The ticks until this item can be used again and the length of the whole wait, for example after throwing an ender pearl. Both are 0 when it is ready. `item` is an item table or an id. `nil` gives `nil`, so you can pass an empty hand. |
| `player.food()` | food, saturation | `food` from 0 to 20. |
| `player.xp()` | level, progress | `progress` from 0 to 1 towards the next level. |
| `player.armor()` | integer | Armor points, 0 to 20. |
| `player.air()` | air, max | In ticks; equal when not under water. |
| `player.gamemode()` | string | `"survival"`, `"creative"`, `"adventure"` or `"spectator"`. |
| `player.sneaking()`, `player.sprinting()`, `player.on_ground()` | boolean | |
| `player.flying()`, `player.can_fly()` | boolean | Flying as in creative mode, and whether double jumping would start it. |
| `player.swimming()`, `player.gliding()` | boolean | Swimming flat in the water, and gliding with an elytra. |
| `player.selected()` | 1..9 | The selected hotbar slot. |
| `player.select(slot)` | boolean | Presses the hotbar key for slot 1 to 9. The game handles the key on its next pass through the controls. |
| `player.swap(slot, hotbar)` | boolean | Exchanges the item in a slot from 1 to 36 with the one in hotbar slot 1 to 9 or in `"offhand"`, like the number keys in the inventory. Works without opening the inventory. `false` when there is nothing to move, while the inventory or a container is open and for spectators. Counts towards the 16 actions per tick of “Input and screens”. |
| `player.look(yaw, pitch)` | boolean | Turns to these angles in degrees, using the same controls as the mouse. Yaw wraps around and must be between -1000000 and 1000000. Pitch must be between -90 and 90. |
| `player.item(slot)` | table or nil | The item in a slot: `{id = "minecraft:diamond_sword", name = "Diamond Sword", count = 1, damage = 5, max_damage = 1561}`. `damage` and `max_damage` exist only for items that wear out; the uses left are `max_damage - damage`. `slot` is `"mainhand"`, `"offhand"`, `"head"`, `"chest"`, `"legs"`, `"feet"` or a number from 1 to 36 (1 to 9 is the hotbar). `nil` for an empty slot. |
| `player.set_slot(slot, stack)` | boolean | With creative placing enabled, changes the slot immediately and sends the creative inventory update to the server. Use 1 to 36 as above, `"offhand"`, `"head"`, `"chest"`, `"legs"` or `"feet"`. Pass `nil` to empty it. Up to 40 changes per tick per add-on. Gives `false` when the change cannot be made. |
| `player.effects()` | list | `{{id = "minecraft:speed", duration = 600, beneficial = true}, ...}`. `duration` in ticks, -1 for no end. |
| `player.last_death()` | x, y, z, dimension | Where the player last died, as a recovery compass shows it. The server tells it on joining and on respawning. `nil` when it has not. |
| `player.target()` | table or nil | A block has `type = "block"`, `id`, `x, y, z` and `side` (`"down"`, `"up"`, `"north"`, `"south"`, `"west"` or `"east"`). An entity has `type = "entity"`, `id`, `name`, `number` and `named` (a custom name). Air gives `nil`. |

### world and server

| Function | Result | Meaning |
| --- | --- | --- |
| `world.time()` | time, day | Time of day from 0 to 23999 (0 is sunrise, 6000 noon, 18000 midnight) and the number of the day. |
| `world.weather()` | string | `"clear"`, `"rain"` or `"thunder"`. |
| `world.dimension()` | string | For example `"minecraft:overworld"`. |
| `world.difficulty()` | string | `"peaceful"`, `"easy"`, `"normal"` or `"hard"`. |
| `world.hardcore()` | boolean | Whether the server is in hardcore mode. |
| `world.border()` | table | The world border. `x` and `z` are its centre and `size` is the length of a side. While it moves, `target` is the size it is going to and `ticks` is the time left. Otherwise `target` equals `size` and `ticks` is 0. |
| `world.spawn()` | x, y, z, dimension | The place a compass points to. |
| `world.biome(x, y, z)` | string | The biome, for example `"minecraft:plains"`. Leave out all three numbers to use the player's position. |
| `world.block(x, y, z)` | string | The block id, for example `"minecraft:oak_log"`. Air in a loaded chunk is a block too. |
| `world.state(x, y, z)` | table | The block's properties as strings, for example `{axis = "y"}` or `{waterlogged = "false", ...}`. A stone has an empty table. |
| `world.data(x, y, z)` | table | What the server has told about a sign, head, banner, campfire, shelf or other block entity. `nil` where there is none. See below the table. |
| `world.top(x, z)` | y, id | The highest block other than air, using the surface heightmap. An empty column gives `nil`. |
| `world.color(x, y, z)` | integer | The colour from above as `0xRRGGBB`. Uses the top texture and terrain biome colours, including water. Air gives `nil`. |
| `world.tint(block, color)` | | Gives a block this colour in every biome. `nil` takes it back. See "Colours of blocks". |
| `world.light(x, y, z)` | block, sky | Block light and sky light, each 0 to 15. |
| `world.scan(x1, y1, z1, x2, y2, z2, ids, limit)` | list | Matching blocks such as `{x = 1, y = 64, z = -3, id = "minecraft:chest"}`. Both corners are included, in either order. Up to 128 blocks along each axis, 1 to 64 full ids and 1 to 4096 results (default 4096). Unloaded sections and unknown ids are skipped. |
| `world.tagged(kind, id, tag)` | boolean | Whether the server has put this in a tag, for example `world.tagged("block", "minecraft:oak_log", "minecraft:logs")`. `kind` is `"block"`, `"item"`, `"entity"`, `"fluid"`, `"biome"` or `"enchantment"`. A tag the server does not have gives `false`, an id it does not have gives `nil`. |
| `world.tags(kind, id)` | list | The names of all tags this is in. |
| `world.entities()` | list | All entities the client knows except this player. Each entry has `number`, `id`, `name`, `x`, `y`, `z`, `yaw`, `pitch`, `invisible`, `sneaking` and, for living entities, `health`. |
| `world.entity(number)` | table or nil | Everything the client knows about one of those entities. The fields are below the table. The number is only good while that entity is present. |
| `world.ray(x, y, z, dx, dy, dz, distance, options)` | target, x, y, z | The first block along a line from a point in a direction, up to 256 blocks away, and the exact point where the line stops. `target` is like `player.target()` or `nil`. `options` can hold `fluids = true` to stop at water and lava, and `collision = true` to test the shape you bump into instead of the one you point at. With `entities = true` an entity nearer than the block is the target, except one that the line starts in. Otherwise entities do not stop it. |
| `server.address()` | string | The address the player connected to, as typed. |
| `server.language(code)` | | Changes the language reported to the server, for example `"ko_kr"`. Use up to 16 ASCII letters, digits, underscores or hyphens. Start with a letter and end with a letter or digit. A change in a world is sent at once, with up to 16 calls per second. The screen language stays the same. Pass `nil` to give it back. |
| `server.brand(text)` | | Sets the brand sent on the next connection. Use 1 to 64 printable characters or `nil` to give it back. F3 shows what was sent on the current connection. |
| `server.ping()` | integer | The player's own latency in milliseconds, as the server reports it. |
| `server.view_distance()` | integer | How many chunks away the server still sends, whatever the player has set. |
| `server.simulation_distance()` | integer | How many chunks away from the player things still move and grow. |
| `server.reduced_debug()` | boolean | `true` when the server hides coordinates in F3 (the game rule `reducedDebugInfo`). An add-on that shows coordinates can keep to it. |

Block coordinates round down. For example, -0.2 is in block -1. Single-block queries give `nil` in an unloaded chunk or outside the dimension's height. Numbers must be finite, with coordinates between -32000000 and 32000000. A scan visits only loaded sections and skips whole palettes with no matching block. The result order does not indicate distance.

`world.entities()` stays small because it is made for many. `world.entity(number)` adds these fields. A field is `nil` where it does not apply or the server has not told it.

| Field | Meaning |
| --- | --- |
| `uuid` | The UUID with hyphens. |
| `vx`, `vy`, `vz` | Movement in the last tick, in blocks per tick. |
| `width`, `height` | The size of the hitbox in blocks. |
| `on_ground`, `glowing` | Booleans. |
| `baby` | A boolean for kinds that have young ones. |
| `team` | The name of its team. A tamed animal is in the team of its owner. |
| `vehicle`, `passengers` | The number of the entity it rides and a list of the numbers riding it. The player has a number too, which `world.entity` does not answer. |
| `name_parts` | Its custom name as styled parts. |
| `text`, `parts` | What a text display says. |
| `item` | The item of a dropped item, an item display, an item frame or something thrown. |
| `block`, `state` | The block of a block display, falling block, lit TNT, or one carried by an enderman or a minecart. They look like the results of `world.block` and `world.state`. |
| `mainhand`, `offhand`, `head`, `chest`, `legs`, `feet` | What it holds and wears, and `body` and `saddle` for animals. |

The table from `world.data` uses the game's own names, for example `front_text.messages` for the four lines of a sign, `profile.name` for a player's head and `SpawnData.entity.id` for a spawner. Texts in it are plain strings, and yes or no is a boolean. Items in it can go to `item.component` and `g:item`. `Slot` counts from 0 there. Servers never tell the contents of chests, furnaces and the like, so those give an empty table. Use `screen.slots()` while such a container is open. More than 32768 values or 32 levels raise an error.

```lua
local target = player.target()
local data = target and target.type == "block" and world.data(target.x, target.y, target.z)
if data and data.front_text then
  chat.show(table.concat(data.front_text.messages, " "))
end
```

The last add-on to set a language or brand wins. Giving it back restores the previous choice or the client's own value. An add-on can set these in `main.lua` before the first connection.

### What the server shows

These read what is on the screen now. Texts come plain and as styled parts.

| Function | Result | What it gives |
| --- | --- | --- |
| `server.scoreboard(place)` | table or nil | The scoreboard in one place: `"sidebar"` at the side of the screen (default), `"list"` in the player list or `"below_name"` under name tags. `nil` when there is none. |
| `server.bossbars()` | list | The bars at the top of the screen in their order. Each has `text`, `parts`, `progress` from 0 to 1, `color` (`"pink"`, `"blue"`, `"red"`, `"green"`, `"yellow"`, `"purple"` or `"white"`) and `notches` (0, 6, 10, 12 or 20). |
| `server.players(options)` | list | The players in the player list (Tab) in the order of the list. Each has `name`, `uuid`, `ping`, `gamemode`, and `team` and `score` when there is one. `server.players{text = true}` adds `text` and `parts`, what the list shows for the player. Leave it out when you only need the names. |
| `server.tab_list()` | table | The texts above and below that list: `header` and `footer`, `header_parts` and `footer_parts`. |
| `server.team(name)` | table or nil | A team by its name: `text` and `parts` for its title, `prefix` and `suffix` with `prefix_parts` and `suffix_parts`, `color`, and `members`, a list of player names and of UUIDs for other entities. |

A scoreboard has a `name`, a `title` with `title_parts`, and `lines` from the highest score down, in the sidebar just as on the screen. The sidebar has at most 15 lines. For the order of the player list use `server.players()`. The other lists of this section end after 4096 entries.

| Field of a line | Meaning |
| --- | --- |
| `text`, `parts` | What stands on the left, with the prefix and suffix of the team. Many servers write their whole text this way. |
| `score` | The number the server keeps, for example 7. |
| `value`, `value_parts` | What stands on the right. This is the number unless the server hides it or writes something else there. |
| `owner` | The name the score belongs to, often a player. |

```lua
local coins
client.on("tick", function()
  local board = server.scoreboard()
  for _, line in ipairs(board and board.lines or {}) do
    coins = line.text:match("Coins: ([%d,]+)") or coins
  end
end)
```

### Changes in the world

Each of these events runs at most once per tick, when there is news. Each list has at most 4096 entries. The rest follow on later ticks. Each pending list holds up to 65536 entries. These events include what is already loaded after joining, changing dimension or reloading the script.

| Event | Arguments | Entries |
| --- | --- | --- |
| `"entities"` | `added, removed` | Additions have the fields of `world.entities()`. Removals have `number, id, name, x, y, z` from the last sighting. The player is excluded. |
| `"block_entities"` | `added, removed` | `{id, x, y, z}` for a chest, sign, spawner or other block entity. The id is the block entity type. |
| `"chunks"` | `loaded, unloaded, changed` | `{x, z}` in chunk coordinates. A loaded chunk appears once in `changed` when the server or the player changes blocks in it. |

A chunk starts at `x * 16, z * 16` in block coordinates. The `minimap` example uses these events to update the parts of the picture in view.

### Colours of blocks

```lua
client.on("join", function()
  world.tint("grass_block", 0x5fb04a)
  world.tint("water", 0x2060ff)
  world.tint("redstone_wire[power=0]", 0x402020)
end)
```

`world.tint(block, color)` sets the colour that the game multiplies with the texture. The parts that the game colours itself change, such as the top of a grass block, leaves, water or redstone wire. A block without such parts, for example `"stone"` or `"lava"`, is coloured as a whole. White (`0xffffff`) shows the texture as it is. Transparency is ignored. Chests, beds, signs and other things that the game does not draw from a block model keep their colours.

Write a block as in a command. `"redstone_wire"` means all its states, `"redstone_wire[power=15]"` only the ones that match. `"water"` means still and flowing water. The water in seagrass, kelp and waterlogged blocks has the colour of `"water[level=0]"`. Tall grass, ferns and the other plants are blocks of their own.

The colour also shows on falling blocks, on blocks moved by a piston, on particles, in `w:block` and `w:blocks`, and in `world.color`. Items and block displays keep the game's colours, and the fog under water has its own (`camera.fog`).

The client builds the parts of the world again that contain the block. That runs in the background, near parts first, and takes a moment. When a script changes colours all the time, the next change waits until the last one is done or for up to three seconds.

Colours need a world, so set them in `"join"`. They end on leaving it, on reload and when the add-on stops. If several add-ons colour the same block, the last call counts, and `nil` brings back the one before.

### How entities look

| Function | Result | What it does |
| --- | --- | --- |
| `entity.look(target, options)` | boolean | Changes how entities are drawn for this player. `nil` takes it back. |

Only the picture changes. An entity you hide is still there. It makes its sounds and particles, and you can hit it or bump into it.

```lua
client.on("join", function()
  entity.look("minecraft:creeper", {outline = 0x55ff55})
  entity.look("minecraft:item", {name_always = true})
  entity.look("Alex", {name = {{text = "Alex", color = 0x99ddff}, " (healer)"}, cape = false})
end)
```

| Target | Which entities |
| --- | --- |
| a number | The entity with this `number` in `world.entities()`, `player.target()` or `player.vehicle()`. Ends when that entity goes away. |
| `"Alex"` | The player with this name. Upper and lower case do not matter. |
| `"minecraft:zombie"` | All entities of this type. Always write the part before the colon. A word without a colon is the name of a player. |
| `"*"` | All entities. |

| Field | What it does |
| --- | --- |
| `hidden` | `true` draws nothing of the entity, also no shadow, flames, name tag or held items. |
| `outline` | A colour draws the glowing outline in that colour. As in the game, it shows through walls. `true` uses the colour the game would use: that of the entity's team, or white. A display keeps the glow colour the server gave it. `false` takes away the glow the server gave it. |
| `name` | Styled text for the name tag, up to 256 bytes. `false` hides the tag and the score below it. `true` is the game's own name. Chat and the player list stay as they are. |
| `name_always` | `true` shows the tag all the time, as far away as the entity itself is drawn, and also when it sneaks, is invisible or is in a team that hides names. Without this the game's rules apply, and the tag of a mob shows only while you look at it. An entity without a name of its own shows its type, and a dropped item the name of the item. With F1 the game's rules apply again. |
| `name_through` | `true` shows the tag through walls, also of a sneaking player. `false` lets walls hide it and draws it a little dimmer, like that of a sneaking player. |
| `name_scale` | The size of the tag, 0.1 to 16. |
| `cape`, `elytra`, `armor`, `held_items`, `arrows`, `shadow`, `fire` | `false` leaves that part out. `armor` is everything worn on the head, body, legs and feet except an elytra, and also the armor of a horse or wolf. `arrows` are the arrows and stingers stuck in a player. |
| `scale` | The size of a living entity, 0.1 to 16. The box you hit keeps its size, and a small one is still drawn as far away as before. |
| `color`, `opacity` | Tints the body and the armor with a colour, or makes them see-through, from 0 to 1. Held items, dropped items and blocks keep their look. |

All fields are optional. Each field comes from the narrowest target that sets it. A number comes before a player, a player before a type, and a type before `"*"`. This leaves only Alex on the screen:

```lua
entity.look("minecraft:player", {hidden = true})
entity.look("Alex", {hidden = false})
```

Calling the function again for the same target replaces its options. `nil` takes them back, also outside a world. The result is `false` when you give options to a number that no other entity has, otherwise `true`. An add-on can have up to 4096 targets.

- Call it from an event such as `"join"`. Giving options raises an error while `main.lua` is loading and outside a world. Everything goes back to the game's look when the player leaves the world and when the add-on stops or is loaded again.
- Types and `"*"` leave your own body alone. Use `player.name()` to change it. You see that from behind, from the front and with `camera.place`. The hand in first person and the picture in the inventory always stay as they are.
- What you ride is an entity like any other.
- Item, block and text displays know only `hidden`, `outline` and `shadow`. As in the game, text displays, paintings and experience orbs have no outline.
- When several add-ons change the same entity, a part hidden by one of them stays hidden and `true` wins for `name_always` and `name_through`. Sizes, colours and opacity multiply, and a size stays between 0.1 and 16. For `outline` and the text of `name` the add-on whose id comes last wins.

This marks the entity you look at:

```lua
local marked
client.on("join", function() marked = nil end)  -- the marks ended when the player left
client.on("tick", function()
  local target = player.target()
  local number = target and target.number
  if number == marked then return end
  if marked then entity.look(marked, nil) end
  marked = number and entity.look(number, {outline = 0xffcc55}) and number or nil
end)
```

### Styled text

Where you write a message, title, item tooltip, label, widget hint or drawing, you can give a string or a list of parts. Editable field contents become plain text. Use plain strings for data such as outgoing chat, command names, ids and file names.

```lua
chat.show({
  "Found ",
  {key = "block.minecraft.stone", color = 0x99ddff},
  {text = "  [copy]", underlined = true, copy = "minecraft:stone",
   hover = {item = "minecraft:stone"}}
})
```

| Part or field | Meaning |
| --- | --- |
| `"Hi"` or `{text = "Hi"}` | Literal text. |
| `{key = "chat.type.text", with = {"Alex", "Hi"}}` | A translation in the player's language. Each argument can be styled text. |
| `{player = "Alex"}` | The face of a player, drawn like a letter. Takes a name or a UUID. If the player is in the player list, the text keeps the skin of that moment, also after the player has left. Otherwise the client asks Minecraft's services for it. `hat = false` leaves out the outer layer. |
| `color`, `font` | RGB as `0xrrggbb` and a font id such as `"minecraft:default"`. |
| `bold`, `italic`, `underlined`, `strikethrough`, `obfuscated` | Optional booleans. |
| `hover` | Styled text, an item table or `{item = "minecraft:apple"}`. |
| `copy`, `suggest`, `run`, `url` | At most one click action. Copy text, put text in the chat field, run a command beginning with `/` or open an HTTP or HTTPS link. |

Click actions work where the game handles clicks on text. Links go through the usual link question. A command goes through the same checks as a click in chat. Writing the text does not run the action. Each list has 1 to 128 parts. A whole text can have 256 parts and lists together, nested up to eight levels. Field strings count towards the byte limit of the place where you use them. The client checks repeated translation arguments before expanding them and rejects a text estimated to use more than 65536 bytes.

### Titles and the action bar

| Function | What it does |
| --- | --- |
| `hud.title(text, options)` | Shows a title in the middle of the screen. `options` can hold `subtitle` and the times `fade_in`, `stay` and `fade_out` in ticks, by default 10, 70 and 20. |
| `hud.actionbar(text)` | Shows text above the hotbar for a moment. |

`client.on("title", function(kind, text, info) ... end)` receives `"title"`, `"subtitle"`, `"actionbar"`, `"times"` or `"clear"` from the server. Return `false` to hide the change, including a clear. For the first three, `text` is plain and `info.parts` has the styled parts. Return styled text to replace it. For the other two `text` is `nil`. On `"times"`, read `info.fade_in`, `info.stay` and `info.fade_out` and return any of them in a table, for example `{stay = 80}`. Each time is 0 to 1200 ticks. Later handlers see replacements. Your own `hud.title` and `hud.actionbar` skip the event.

### Sounds

`sound.play` gives you the sound, so that you can change it and end it later. This alarm repeats while the player has three hearts or less:

```lua
local alarm

client.on("tick", function()
  local health = player.health()
  if health and health > 0 and health <= 6 then
    if not (alarm and alarm:playing()) then
      alarm = sound.play("sounds/alarm.ogg", {loop = true, volume = 0.6})
    end
  elseif alarm then
    alarm:stop{fade = 1}
    alarm = nil
  end
end)
```

This plays two songs in turn, instead of the game's music:

```lua
local songs, song, n = {"sounds/morning.ogg", "sounds/evening.ogg"}, nil, 0

client.on("join", function() sound.volume("music", 0) end)

client.on("tick", function()
  if song and song:playing() then return end
  n = n % #songs + 1
  song = sound.play(songs[n], {category = "music", volume = 0.5, fade = 3})
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `sound.play(name, options)` | sound or nil | Plays a sound of the game or of a resource pack (`"minecraft:block.note_block.pling"`) or a file of the add-on (`"sounds/ding.ogg"`). `nil` when the game and its packs have no such sound, when the PC has no sound device, and above the limits below. A file that is not in the add-on raises an error. |

All options can be left out:

| Option | Meaning |
| --- | --- |
| `volume` | 0 to 1, default 1. |
| `pitch` | 0.5 to 2, default 1. It also changes the speed. |
| `x`, `y`, `z` | Where the sound comes from. Without a position it is equally loud everywhere. |
| `entity` | Instead of a position: the number of an entity from `world.entities()`. The sound moves along and ends when the entity is gone. |
| `distance` | How many blocks away a sound with a position can still be heard, 1 to 1024. Usually 16. |
| `loop` | `true` repeats the sound until you stop it. |
| `category` | The volume setting it follows: `"master"`, `"music"`, `"records"`, `"weather"`, `"blocks"`, `"hostile"`, `"neutral"`, `"players"`, `"ambient"`, `"voice"` or `"ui"`. Default `"ui"`. |
| `fade` | Seconds from silence to full volume, 0 to 60. |
| `subtitle` | What players with subtitles read. The game's sounds have their own. |

In this table `sound` stands for what `sound.play` gave you. Give it another name in your script, like `alarm` above, or you can no longer reach the library `sound`.

| Function | Result | What it does |
| --- | --- | --- |
| `sound:playing()` | boolean | `true` until the sound has ended. |
| `sound:stop(options)` | | Ends the sound. `alarm:stop{fade = 2}` lets it fade out for two seconds first. |
| `sound:volume(v, options)` | | Changes the volume. `alarm:volume(0.2, {fade = 1})` takes a second for it. |
| `sound:volume()` | number | The present volume. |
| `sound:pitch(v)` | | Changes the pitch. |
| `sound:pitch()` | number | The present pitch. |
| `sound:pause(on)` | | `true` holds the sound, `false` lets it go on. |
| `sound:place(x, y, z)` | | Moves a sound that was started with a position or an entity. |
| `sound:follow(number)` | boolean | Makes such a sound follow an entity. `false` when it is not there. With `nil` the sound stays where it is. |

You can still call these functions when the sound has ended. They do nothing then.

- Use a mono file for a sound with a position. The game plays stereo files at full volume from everywhere.
- All sounds of an add-on end when the player leaves the world and when the add-on is loaded again or switched off. A sound with a position also ends when the dimension changes. Your variables keep the ended sound, so ask `sound:playing()` as both examples do.
- Loading the resource packs again, for example those of a server, ends the sounds too. A loop then starts again by itself.
- What you play in `main.lua` or `"join"` begins when the world is there. Until then it counts as playing, even if it turns out that there is no such sound.
- An add-on can have 64 sounds at a time, start 64 per second and use 64 different files. All add-ons together get a third of the sounds the PC can play at once, so that those of the game always find room.
- The server cannot stop these sounds, and the `"sound"` event does not report them.

The next functions are about the sounds of the game and the server. They leave those of add-ons alone.

| Function | Result | What it does |
| --- | --- | --- |
| `sound.list()` | list | The sounds playing now, in tables like the one of the `"sound"` event. |
| `sound.stop(id, category)` | integer | Stops sounds and says how many. Takes an id, a category as in `sound.stop("music")`, or both. Without arguments it stops all of them. |
| `sound.volume(category, factor, options)` | | Turns a category down, 0 to 1, without touching the player's setting. `"master"` is all of them. Takes `fade`. The factors of several add-ons multiply. It ends like the sounds of the add-on. |
| `sound.volume(category)` | number | This add-on's present factor. |
| `sound.names()` | list | The ids of all sounds of the game and the resource packs, in alphabetical order. |

### Particles

| Function | Result | What it does |
| --- | --- | --- |
| `particles.spawn(name, options)` | integer | Shows particles, for example `particles.spawn("heart", {x = 0.5, y = 70, z = 0.5})`. An add-on can show 4096 per tick, and the rest are left out. The result says how many were within that limit, not how many the player can see. |
| `particles.show(id, on)` | | `false` hides new particles of this type. Use a Minecraft id such as `"minecraft:smoke"` or `"*"` for all. Any add-on hiding one wins. |
| `particles.scale(id, factor)` | | Multiply the stored size of new particles by 0.1 to 4. All matching factors multiply, including `"*"`. The combined factor stays between 0.000001 and 1000000. Effects that draw at a fixed size can ignore the stored size. |
| `particles.names()` | list | The ids of all particles of this Minecraft version, in alphabetical order. |

The rules of `particles.show` and `particles.scale` last until you change them or the script ends or reloads, also in the next world. Pass `nil` to withdraw one. Up to 1024 ids per add-on. They do not apply to `particles.spawn`.

Give `particles.spawn` a position or `points`. Everything else can be left out:

| Option | Meaning |
| --- | --- |
| `x`, `y`, `z` | The position. |
| `points` | Many positions, up to 4096, in one flat list: `{x1, y1, z1, x2, y2, z2, ...}`. Together with `x`, `y` and `z` they count from there. |
| `colors` | A list with one colour for each of the points. |
| `count` | How many at each position, 1 to 4096. Default 1. |
| `spread` | How far they scatter around the position in blocks, as in the `/particle` command. A number or `{x, y, z}`. |
| `vx`, `vy`, `vz` | The velocity in blocks per tick. What a particle makes of it depends on its kind. |
| `speed` | Adds a random velocity in all directions. |
| `color` | A colour for any kind of particle. `0x80ff0000` is half transparent. |
| `to_color` | The colour it turns into, for `dust_color_transition` and particles that fade out, such as `end_rod`. |
| `size` | Multiplies the size, 0.01 to 16. |
| `life` | How long it lasts in ticks, 1 to 1200. |
| `sprite` | Another picture for the particle: the name of a file in `textures/particle/` of the game or of a resource pack, also the one in the add-on. `"clock:spark"` is `resources/assets/clock/textures/particle/spark.png`. |
| `block` | The id of a block. Needed for `block`, `block_marker`, `falling_dust`, `dust_pillar` and `block_crumble`. |
| `item` | An item table or an id. Needed for `item`. |
| `target` | `{x, y, z}`, where `trail` and `vibration` fly to. They take `life` ticks for the way, by default 20. |
| `force` | `true` shows them from more than 32 blocks away and whatever the player chose under Particles in the video settings. |

To draw a shape, make the list of points once and use it with a position:

```lua
local ring = {}
for i = 1, 32 do
  local angle = i / 32 * 2 * math.pi
  ring[#ring + 1] = math.cos(angle)
  ring[#ring + 1] = 0.1
  ring[#ring + 1] = math.sin(angle)
end

client.on("tick", function()
  local x, y, z = player.pos()
  if x then particles.spawn("dust", {x = x, y = y, z = z, points = ring, color = 0x55ddff, size = 0.5}) end
end)
```

`dust` is as dark as the place it is in. `end_rod` always shines, for example with `life = 8`.

### Chat

The normal signing rules also apply to messages and commands submitted or changed by an add-on. `chat.sign(false)` stops signing from the next connection on.

The second argument of a `"chat"` handler is a table. Only the fields the client knows are present.

| Field | Meaning |
| --- | --- |
| `kind` | `"player"`, `"system"` or `"disguised"`. |
| `sender`, `uuid` | The sender's name and UUID when available. |
| `trust` | `"secure"`, `"modified"` or `"not_secure"` for player chat. |
| `line` | The line the message becomes. `nil` for action bar text. A hidden message leaves no line. |
| `overlay` | `true` for a message shown above the hotbar. |
| `parts` | The line split into styled parts with displayed text, colors and supported actions. The client omits sign-in commands, file links, insertions, page changes, entity hovers, dialogs and custom server actions. |

Return `false` to hide a message or `{before = "[", after = "]"}` to add text around it. Return `{text = {{text = "Changed", bold = true}}}` to replace it. All three fields take styled text. Each end can use 1024 bytes and a replacement 4096 bytes, with 8192 bytes of edits per message. The next handler sees the replaced body and its parts. The ends are added after the handlers finish. An untouched body keeps the game's hover and click actions. Hiding wins. Edited secure player chat gets the game's modified mark with the original in its tooltip. The log gets the edited line, and a hidden one is not logged. Messages to the server are unchanged.

Return `{insert = {at = 7, text = "*"}}` to put styled text of up to 1024 bytes into the line, before byte 7 of the `text` your handler got. `string.find` gives such a position, and `#text + 1` is the end. Colour codes (`§c`) in the text count like other characters. The rest of the line keeps everything, also the actions that `parts` leaves out. The line stays in the language it arrived in. Every handler counts in the text it was given, without what others insert. `insert` and `text` cannot be used together, and a later handler that replaces the body drops what was inserted before.

```lua
client.on("chat", function(text, info)
  local at = info.sender and text:find(info.sender, 1, true)
  if at then return {insert = {at = at, text = {{player = info.uuid or info.sender}}}} end
end)
```

Return `{opacity = 0.5}` to show a line fainter, from 0 to 1. This covers the text, what add-ons put around it and the coloured bar on the left, but not the background. Pictures that the link previews show under a line keep their own. It is multiplied with the fading of old lines, the player's own setting and the opacity other add-ons chose. It can be combined with the other fields.

| Function | Result | What it does |
| --- | --- | --- |
| `chat.show(text)` | line | Adds a local line and returns it. Accepts plain text, styled text or a list of parts. Only this player sees it. |
| `chat.at(x, y)` | line or nil | Finds the line under the point in GUI pixels while the chat screen is open. Every wrapped row belongs to the same line. |
| `line:get()` | table or nil | Gives `text`, `parts`, `kind` and, when known, `sender` and `uuid`. The kind is `"local"` for add-on lines. Other kinds match the chat event. |
| `line:set(text)` | boolean | Changes the displayed line in place. Takes the same text as `chat.show`. |
| `line:remove()` | boolean | Removes the line from this client's display. |
| `line:opacity(x)` | boolean | Sets how faint this add-on makes the line, from 0 to 1. `nil` takes it back. |
| `chat.scroll()` | rows, highest | How far the open chat is scrolled up, in rows from the newest, and how far it can go. `nil` while the chat is closed. |
| `chat.scroll(rows)` | rows, highest | Scrolls there. Half rows and other fractions are fine, so that you can move a little in every frame. The wheel goes on from the nearest row below. |
| `chat.scroll(line)` | rows, highest | Scrolls just far enough to show this whole line. `nil` when it is gone, hidden by the chat settings or too old to be shown. |
| `chat.rows()` | list or nil | The rows of text on the open chat screen, from top to bottom. See below. |
| `chat.write(text)` | boolean | Puts `text` into the input of the chat screen in place of what is there, and opens the chat if no screen or one of your own screens is open. The player decides whether to send it. Only while handling a key or a click of the player. One line of up to 256 UTF-16 units. `false` over the game's other screens. |
| `chat.send(text)` | boolean | Queues a message or, with a leading `/`, a command. The chat screen's character filter, 256 UTF-16 unit limit, permissions and signing apply. Leaves the draft and history alone. Up to 20 calls per second, 4096 input bytes each. `true` means queued. Chat settings can still prevent sending. |
| `chat.limit(n)` | | Keeps 100 to 16384 chat lines. |
| `chat.sent_limit(n)` | | Remembers 100 to 1000 sent messages for the up and down keys. |
| `chat.sign(on)` | | With `false`, the client does not announce a chat key and sends messages and commands unsigned, from the next connection on. A connection that has announced its key keeps signing. `true` or `nil` gives signing back. One add-on asking for unsigned chat is enough. Servers with `enforce-secure-profile=true` refuse unsigned messages, and signed chat is what lets players report messages, so tell the people who use your add-on. |

The largest request wins, including the player's setting. Pass `nil` to withdraw a request. Raising the limit cannot bring back discarded lines.

A long line takes several rows. Each entry of `chat.rows()` is a table with `line`, `part` (which row of that line it is, from 1), the displayed `text`, and its place in GUI pixels as `x`, `y`, `w` and `h`, which already include the player's chat scale and moves by add-ons. `scale` is the size of the text. Rows after the first of a line begin with a space. A row of a line that changes afterwards is out of date, so ask again in each frame.

| Function | Result | What it does |
| --- | --- | --- |
| `row:at(x)` | integer or nil | Which byte of `row.text` begins the character at this horizontal position. 1 to the left of the text and `#row.text + 1` to the right of it. |
| `row:x_of(i)` | number or nil | Where the character at byte `i` begins. `#row.text + 1` gives the end. |

This marks a word in the open chat:

```lua
client.on("screen", function(info, s)
  if info.name ~= "chat" then return end
  s:draw(function(g)
    for _, row in ipairs(chat.rows() or {}) do
      local from, to = row.text:find("diamond", 1, true)
      if from then
        local x = math.floor(row:x_of(from))
        g:fill(x, math.floor(row.y), math.ceil(row:x_of(to + 1)) - x, math.ceil(row.h), 0x60ffff00)
      end
    end
  end)
end)
```

You can use the line immediately, even while it waits for a screen. `chat.show` gives `nil` when 256 lines are already waiting. A line belongs to the session it appeared in and can be changed while that session is in front. A removed, cleared or discarded line gives `nil` from `get` and `false` from `set`, `remove` and `opacity`. Scrolling past a line keeps it until it falls out of the history. The game's replacement of a signed message keeps the same line. Display changes leave signatures, reports and the original log entry alone.

Inside a chat handler, `info.line:set(text)` changes what will be displayed after the handlers finish. Other handlers still receive the normal chat event. Use `==` to check whether two handles refer to the same message.

### Input and screens

| Function | Result | What it does |
| --- | --- | --- |
| `input.hold(key, on)` | boolean | Holds or releases `"forward"`, `"back"`, `"left"`, `"right"`, `"jump"`, `"sneak"`, `"sprint"`, `"attack"` or `"use"`. Holds end when a screen opens, on reload, on leaving the server and when the add-on stops. Releasing a key leaves the player's own press and other add-ons' holds alone. |
| `input.press(key)` | boolean | Presses one of those keys once. Also accepts `"drop"`, `"swap"`, `"pick"`, `"inventory"` and hotbar numbers `1` to `9`. A movement key lasts for one movement update. |
| `screen.open{...}` | screen or nil | Opens a screen of this add-on. See “Screens”. |
| `screen.is_open()` | boolean | `true` while chat, an inventory or a menu is open. |
| `screen.server_columns(n)` | | The most servers to put side by side in the server list, 1 to 8. The game uses fewer when the window has no room for cards 240 GUI pixels wide. The largest request of all add-ons wins and 1 withdraws it. Call it while your add-on loads: an open list changes when it is next opened or resized. The list itself stays private. |
| `screen.server_sort(order)` | | The order of the server list: `"saved"`, `"recent"`, `"name"`, `"players"` or `"ping"`. Only what is shown changes, not `servers.dat`, and the arrows that move a server are hidden meanwhile. The list is sorted when it is opened or refreshed. For `"players"` and `"ping"` it is sorted once more when the servers have answered, at the latest after five seconds, unless the player has already selected something or scrolled. The add-on that asked last wins and `"saved"` withdraws your request. |
| `screen.server_recent(n)` | | Puts up to `n` servers the player joined last at the top of the list, 0 to 20. Servers that were only joined through Direct Connection are among them. The client remembers joins only while an add-on asks for this or for the order `"recent"`, so the list starts empty. **Add Server** saves a selected one. The largest request wins and 0 withdraws it. Like the list, all of this stays private: your add-on gets no names and no addresses. |
| `screen.server_address(on)` | | `true` shows the address next to the name in the server list, unless the player hides server addresses. One add-on is enough. Your add-on does not get the addresses. |
| `screen.server_preview(on)` | | Shows a server list row below the buttons on Direct Connection, Add Server and Edit Server when there is room. After half a second without an edit, the client asks once for a valid address containing a dot or colon, or a saved address. It cancels the previous lookup when the address changes. One add-on is enough. The field and reply stay private. |
| `screen.confirm_leave(on)` | | `true` makes the client ask once before **Disconnect** in the pause menu leaves the server. The question and its buttons are the client's own, so an add-on cannot keep the player. Closing the window does not ask. One add-on is enough. |
| `screen.title()` | string or nil | The displayed heading of a container or a titled game screen while in a world. Gives `nil` with no screen or no public heading. |
| `screen.close()` | boolean | Tries Escape on the current game menu or container, including its usual packets. Gives `true` if the screen changed or closed. Gives `false` for the pause menu, death screen, private or protected screens, required dialogs, choosing a key, add-on screens and calls during layout, drawing, filtering or closing. |
| `screen.slots()` | list or nil | The open container's slots in menu order, including the player slots it shows. Each is an item like `player.item` or `false` for empty. Gives `nil` outside a container. |
| `screen.hovered()` | slot or nil | The slot under the mouse, numbered as in `screen.slots()`. |
| `screen.position(slot)` | x, y, playerSlot or nil | Top left of a visible slot. The third result is its player inventory number when applicable, 1 to 9 hotbar, 10 to 36 backpack, 37 to 40 boots through helmet, 41 offhand. |
| `screen.cursor()` | item or nil | The stack on the cursor in a container. |
| `screen.click(slot, button, shift)` | boolean | Presses and releases the mouse at the centre of a slot. Slot numbers start at 1, as in `screen.slots()`. Use `"left"` (default) or `"right"`, also accepted as 1 or 3. Set `shift` to `true` for a shift-click. A missing or covered slot gives `false`. |

Movement, hotbar keys and turning work while playing with no screen open. Up to 16 key presses, new holds, slot clicks and `player.swap` together per tick. A return value of `false` means the action could not be taken. Use `key.down` for the add-on's own controls.

### Numbers in a container

These read the open container. Each one gives `nil` while something else is open.

| Function | Result | What it gives |
| --- | --- | --- |
| `screen.progress()` | table or nil | For a furnace, blast furnace, smoker or brewing stand. `done` goes from 0 to 1 and `left` is the ticks until it is ready, or 0 while nothing is cooking. `fuel` is the share of the fuel that is left, from 0 to 1. `fuel_left` is the same in ticks, and for a brewing stand the number of brews. |
| `screen.enchantments()` | list or nil | The three offers of an enchanting table from top to bottom, with `false` for an empty one. `needs` is the level the player must have, `cost` the levels and the lapis lazuli it takes. `id`, `level` and `name` are the one enchantment the game reveals. They are missing when it reveals none. |
| `screen.anvil_cost()` | cost, too_expensive | The levels an anvil asks for, or 0 while there is nothing to pay for. The second value is `true` when the anvil refuses with "Too Expensive!". |
| `screen.trades()` | list or nil | The offers of a villager or a wandering trader. `price` is a list of one or two items with discounts included and `result` is the item for sale. `uses`, `max_uses` and `sold_out` tell how often it can still be used, and `xp` is what the villager learns from it. |

```lua
client.on("draw_hud", function(g)
  local oven = screen.progress()
  if oven and oven.left > 0 then g:text(("%.1f s"):format(oven.left / 20), 4, 4) end
end)
```

### Screens

Use `screen.open{...}` in a world, or from your button on the title screen. It gives you a screen, or `nil` if another screen is in the way. You can replace your own screen. A local command typed in normal chat can replace the chat screen too. So can a button you added to the pause menu or the title screen, while its `on` runs. Closing that screen leads back to the game or the title screen. After Escape closes an add-on screen or inventory, automatic opening and `input.press("inventory")` wait for another key press in play. The game keeps running behind the screen. Changes of screen and requests to lay out again take effect after the callback returns.

Here is a complete `main.lua` for an add-on with a key called `"notes"` in `addon.json`.

```lua
local note = ""
client.on("key", function(id, pressed)
  if id ~= "notes" or not pressed then return end
  screen.open{
    title = "Notes",
    layout = function(s, w, h)
      s:field{x = w//2 - 100, y = 40, w = 200, text = note,
              hint = "Write here", on = function(text) note = text end}
      s:button{x = w//2 - 50, y = h - 30, text = client.translate("gui.done"),
               on = function() s:close() end}
    end
  }
end)
```

| Field of `screen.open` | What it does |
| --- | --- |
| `title`, `background` | Optional heading and the game's menu background. Use `background = false` to leave the world, or the panorama outside a world, visible without the menu background. |
| `keys` | With `true`, your keys from `addon.json` work while this screen is open: `"key"` comes and `key.down` is right. Not while a text field has the focus or a key is being chosen. |
| `layout = function(s, w, h)` | Make widgets here. Called when opening and when window size or GUI scale changes. `w` and `h` are in GUI pixels. Old widgets are gone. Keep the values you need in variables. |
| `draw = function(g, mouseX, mouseY)` | Draws each frame over the background and under the widgets. See "Drawing". |
| `over = function(g, mouseX, mouseY)` | Draws on top of the widgets. |
| `click`, `release` | Functions taking `x, y, button`. Left is 1, middle 2 and right 3. |
| `drag`, `scroll` | Functions taking `x, y, button, dx, dy` and `x, y, amount` respectively. |
| `key = function(name, pressed)` | Handles keys left over by the widgets. The name is a key such as `"a"`. Focused text fields keep their keys. |
| `close = function()` | Runs once when closed, including by Escape, another screen, leaving the world or a script error. Opening from inside `close` returns `nil`. |

| Function | Result | What it does |
| --- | --- | --- |
| `s:close()` | | Closes the screen. |
| `s:layout()` | | Calls `layout` again to make the widgets anew. |
| `s:draw(fn)` | | On a game screen: draws with `fn(g, mouseX, mouseY)` on each frame, above the game and below your widgets. |

The mouse callbacks above receive events left over by the widgets. Use Tab to move between widgets. Text fields accept the game's usual text input, including Korean, and pasting.

Each call below gives you a widget. Use `x`, `y`, `w`, `h` for its rectangle (default 0, 0, 100, 20), `text` for a label or field contents and `tooltip` for a hint on hover. `active` and `visible` default to `true`. The callbacks are optional.

| Widget | Other fields |
| --- | --- |
| `s:button{...}` | `icon`, `on = function()`. `icon` is an item id or an item table as in `g:item`. Without `text` it is in the middle, otherwise on the right. `icon = false` in `widget:set` removes it. |
| `s:field{...}` | `hint`, `max` (1 to 4096, default 256), `on = function(text)` |
| `s:textarea{...}` | Multi-line editor with scrolling, selection, Korean input and the usual clipboard keys. Takes `text`, `hint`, `max` (1 to 16384 UTF-16 units, default 4096), optional `lines` (1 to 1024 wrapped lines) and `on = function(text)`. Default size 100 by 60, minimum 16 by 17. |
| `s:keybind{...}` | `key = "toggle"` names a key from your own `addon.json`. Shows its button and conflicts as in Controls. Click and press a key or mouse button, or use Escape to unbind. The choice is saved in Controls. `on = function(name)` receives a name such as `"k"`, `"mouse.left"` or `"unknown"` for unbound. |
| `s:toggle{...}` | `value` (boolean), `on = function(value)` |
| `s:choice{...}` | `options = {"A", "B"}` (2 to 128 strings), `value` (index starting at 1), `on = function(index)` |
| `s:slider{...}` | `min`, `max`, `step`, `value`, `unit`, `on = function(value)`. The default range is 0 to 100 in steps of 1. With `options = {"0.5x", "1x", "2x"}` it shows these 2 to 128 texts instead, and the value is the number of the text. `min`, `max` or `step` in the same table keep it a slider of numbers. |
| `s:list{...}` | `row` (height in pixels, 4 to 1024), `count` (up to 1000000), `draw = function(g, i, x, y, w, h, hovered)`, `on = function(i, button)`. Only visible rows are drawn. Row numbers start at 1. |

Change a widget with `widget:set{text = "Saved", active = false}`. You can change `x`, `y`, `w`, `h`, `text`, `value`, `tooltip`, `active` and `visible` as applicable. A key button gets its label from Controls. For lists you can also set `count`, `scroll` in pixels and `selected` (0 clears the selection). Updating values this way does not call `on`. `widget:get()` gives the same fields back except the tooltip, with `kind` for the kind of widget and, in a field, what the player has written. A widget is valid until the next layout or close.

Each layout allows 2048 widgets, 64 KB of labels and hints, 32 million square pixels of widget area and 4096 visible list rows in total. Drawing the screen and its visible rows shares one time and drawing allowance per frame. Use a list for a large collection, so that scrolling can skip rows outside the window.

### net

For servers that talk to their own client add-on through plugin channels.

| Function | Result | Meaning |
| --- | --- | --- |
| `net.send(channel, data)` | boolean | Sends `data` (a string of bytes, at most 32767) to the server on `channel`. `false` while not in a world, unless it answers a message from the `"configuration"` phase, or when more than about 256 KB (or 125 small messages) were sent within one second. |
| `net.on(channel, fn)` | | Calls `fn(data, phase)` when the server sends on `channel`. The client announces the channel to the server with `minecraft:register`. `phase` is `"play"`, or `"configuration"` for messages before the player enters the world. A handler can answer those with `net.send`. |
| `net.can_send(channel)` | boolean | Whether the server has said that it listens on `channel`. Some plugins, mostly on proxies, never say so. |
| `net.channels()` | list | All channels the server listens on. |

A channel is `namespace:name` in lower case, for example `"myaddon:hello"`. The `minecraft:` namespace cannot be used. Plugin messages go only to the server the player is already on.

### Web requests

Declare the exact hosts in `addon.json`, for example `"web": ["api.example.com", "images.example.com"]`. Use DNS names with a dot. IP addresses, `localhost`, wildcards, user information in the URL and ports other than 443 are refused. Only HTTPS is available.

Requests start once the player is on a server and go on while the window is minimized. Before the first request to a host, the client waits for other screens to close and asks the player. Requests to that host wait for the same answer. Approval is saved per add-on and host in this instance. A refusal lasts until the client is closed.

| Function | Result | What it does |
| --- | --- | --- |
| `web.get(url, fn)` | | Requests the address and calls `fn(reply)` later on the game thread. |
| `web.get(url, options, fn)` | | The same with optional `headers`, a table of header names and string values. |
| `web.post(url, options, fn)` | | Sends `{json = value}` as JSON, `{body = "hello", type = "text/plain"}` as bytes or `{file = {...}}` from the disk, see below. Every form accepts `headers` and `method`, which is `"POST"`, `"PUT"`, `"PATCH"` or `"DELETE"`. `"DELETE"` needs no body. |

`reply.status` is the HTTP status number, `reply.body` a string of bytes, `reply.type` the Content-Type or `""` and `reply.headers` a table of all headers with names in lower case. HTTP 308 without a new address is an ordinary reply. HTTP errors such as 404 still give a reply. Refusal, an unlisted host, a connection failure or exceeding a limit calls `fn(nil, reason)`. Switching off or reloading the add-on discards pending callbacks.

```lua
local line = chat.show("Loading news...")
web.get("https://api.example.com/news", function(reply, reason)
  if not reply then line:set(reason)
  elseif reply.status == 200 then line:set("News received")
  else line:set("HTTP " .. reply.status) end
end)
```

Each add-on may have four outstanding requests and make 60 requests in a minute. Waiting for consent takes no network time. A request has 15 seconds, up to 1 MB of body to send and 4 MB to receive. Up to ten redirects count against the same time and rate limits. Each destination must already be listed and allowed. The client drops custom headers when changing hosts and refuses to forward a POST body to another host.

A large file goes out in parts without passing through Lua. `file = {path = "/videos/clip.mp4", from = 0, size = 8388608}` sends this part of the file. `path` is a path as in `file.read`, `from` counts from 0 and is 0 by default, and without `size` it is the rest of the file. One part has at most 64 MB and ten minutes. `type` sets the Content-Type. `file.size(path)` tells how long the whole file is.

```lua
local path, part = "/videos/clip.mp4", 8 * 1024 * 1024
local total = file.size(path)

local function send(url, from)
  local size = math.min(part, total - from)
  web.post(url, {method = "PUT", file = {path = path, from = from, size = size},
                 headers = {["Content-Range"] = ("bytes %d-%d/%d"):format(from, from + size - 1, total)}},
    function(reply, reason)
      if not reply then return chat.show(reason) end
      if reply.status == 200 or reply.status == 201 then return chat.show("Done") end
      local last = reply.status == 308 and tonumber((reply.headers.range or ""):match("%-(%d+)$"))  -- what the server has so far
      if last and last + 1 > from then send(url, last + 1) else chat.show("HTTP " .. reply.status) end
    end)
end

send("https://upload.example.com/session/1", 0)
```

The file is opened when the request starts, not while it waits for consent. A part that reaches past the end gives `"file is shorter"`. HTTP 301 and 302 repeat the same method at the new address, and only a plain `"POST"` becomes a GET there, as in a browser.

WinHTTP checks the certificate. The client supplies its name and version as User-Agent and sends no cookies, Windows sign-in or game account information. Use printable ASCII header values, up to 16 KB of headers in total. The client reserves `Host`, `Cookie`, `User-Agent`, `Content-Length`, `Connection`, `Transfer-Encoding` and proxy authentication and connection headers.

### Bytes

Plugin messages are strings of bytes. These functions read and write them the way Minecraft and Java do.

| Function | Result | Meaning |
| --- | --- | --- |
| `bytes.pack(types, ...)` | string | Writes values one after another. `types` is a list of words separated by spaces. |
| `bytes.unpack(types, data, start)` | values, next | Reads them back. Positions count from 1, as in `string.sub`. The last result is the position after what was read, which can be the next `start`. Raises an error when the data ends too early. |
| `bytes.compress(data, kind)` | string | Compresses with `"zlib"` (default), `"gzip"` or `"raw"` deflate. |
| `bytes.decompress(data, kind, limit)` | string or nil | The reverse, for up to 16 MB of `data`. `nil` when the data is damaged or larger than `limit` bytes, by default 1 MB and at most 16 MB. |
| `bytes.base64(data, url)` | string | Base64. With `url = true` it uses `-` and `_` and no `=`. |
| `bytes.unbase64(text)` | string or nil | Reads both kinds. |
| `bytes.hex(data)`, `bytes.unhex(text)` | string, string or nil | Two hexadecimal digits for each byte. |

| Type | Value |
| --- | --- |
| `bool` | `true` or `false` |
| `byte`, `ubyte`, `short`, `ushort`, `int`, `long` | Whole numbers of 1, 1, 2, 2, 4 and 8 bytes, highest byte first |
| `float`, `double` | Numbers of 4 and 8 bytes |
| `varint`, `varlong` | Whole numbers in Minecraft's variable length |
| `text` | A string with its length in front (`FriendlyByteBuf.writeUtf`) |
| `bytes` | Bytes with their length in front (`writeByteArray`) |
| `rest` | Everything that is left |
| `uuid` | A UUID as text |
| `pos` | A block position: three values `x, y, z` |
| `nbt` | A compound or other tag as a table. Only for `bytes.unpack` |

```lua
net.on("myserver:quest", function(data)
  local id, title, x, y, z = bytes.unpack("varint text pos", data)
  chat.show(title .. " at " .. x .. " " .. y .. " " .. z)
  net.send("myserver:quest", bytes.pack("varint bool", id, true))
end)
```

`bytes.unpack` takes up to 16 MB. Files such as `.nbt` and `.dat` give their outermost tag a name, which packets leave out. Skip it like this:

```lua
local data = bytes.decompress(file.read("house.nbt"), "gzip", 16 * 1024 * 1024)
local name = bytes.unpack("ushort", data, 2)  -- the length of the name
local house = bytes.unpack("nbt", "\10" .. data:sub(4 + name))
```

Everything has to fit into the 100 ms of one call from the client. Arrays are quick, a few hundred thousand numbers are fine. A list of compounds takes longer, so expect about 20000 of them to be the most.

### Encryption

For servers that encrypt what they send to their own add-on. Keys and results are strings of bytes. One call takes up to 1 MB.

| Function | Result | Meaning |
| --- | --- | --- |
| `crypto.random(n)` | string | 1 to 65536 random bytes that are safe to use as a key. Do not use `math.random` for that. |
| `crypto.hash(kind, data)` | string | `kind` is `"md5"`, `"sha1"`, `"sha256"`, `"sha384"` or `"sha512"`. |
| `crypto.hmac(kind, key, data)` | string | The same with a key. |
| `crypto.keypair()` | private, public | A new X25519 key pair, 32 bytes each. |
| `crypto.agree(private, public)` | string or nil | The 32 bytes both sides get from their own private and the other's public key. `nil` for an unusable public key. Hash the result before using it as a key. |
| `crypto.seal(key, nonce, data, extra)` | string | AES-GCM. `key` is 16, 24 or 32 bytes and `nonce` 12 bytes. The result ends with the 16 byte tag. `extra` is optional and is protected against changes without being sent along. Never use a nonce twice with one key. |
| `crypto.open(key, nonce, data, extra)` | string or nil | The reverse. `nil` when the key is wrong or something was changed. |
| `crypto.encrypt(key, iv, data)`, `crypto.decrypt(key, iv, data)` | string, string or nil | AES-CBC with padding, Java's `AES/CBC/PKCS5Padding`. `iv` is 16 bytes. Prefer `seal` for something new. |
| `crypto.rsa(public, data)` | string | Encrypts a short message for the owner of an RSA key, Java's `RSA/ECB/PKCS1Padding`. |
| `crypto.verify(public, data, signature)` | boolean | Whether the owner of that RSA key signed `data`, Java's `SHA256withRSA`. |

An RSA public key is what Java's `PublicKey.getEncoded()` returns. For an X25519 key, take the last 32 bytes of that, and put `bytes.unhex("302a300506032b656e032100")` in front of yours to send it the same way. These functions only calculate. They cannot reach the player's account or signing keys.

### Other functions

| Function | Result | Meaning |
| --- | --- | --- |
| `key.down(id)` | boolean | For an add-on key, follows the same rules as the `key` event. For a game control such as `"key.forward"`, gives `true` only for a player's own press while playing with no screen open. Holds from `input` and latched toggles do not count. |
| `key.reset(id)` | | Restores the default binding of a key declared by this add-on and saves it in Controls. Game controls and other add-ons' keys cannot be changed. |
| `key.name(id)` | string | The button name from Controls for a key of this add-on or a game key such as `"key.jump"`. |
| `setting(id)` | boolean or number or string | Gives a boolean for a toggle, a number for a slider, the option number starting at 1 for a choice, or a string for a text field. |
| `save.get()` | table | What was stored with `save.set`; an empty table at first. |
| `save.set(table)` | | Stores a table for the next sessions, in `addons-data/<id>.json` of the instance. At most 1 MB. The table must be something `json.encode` accepts. The file is written at most once per second; a later call within that second is remembered and written a moment later or when the script stops. |
| `json.encode(value)` | string | Turns a value into JSON text. A table whose keys are exactly 1..n becomes a list, any other table must have only string keys. Functions, tables that contain themselves, `nan` and `inf` raise an error. |
| `json.decode(text)` | value | The reverse. `null` becomes `nil`. Raises an error if the text is not JSON. |

### Camera

| Function | Result | Meaning |
| --- | --- | --- |
| `camera.view()` | 1, 2 or 3 | 1 first person, 2 from behind, 3 from the front. |
| `camera.view(n)` | | Switches the view, like F5. |
| `camera.zoom(factor, options)` | | Zooms from the present value to `factor` (1 to 100). Defaults to `{time = 0.25, ease = "smooth", sensitivity = true}`. Use `1` to return. |
| `camera.zoom()` | number | This add-on's present zoom, including any transition in progress. |
| `camera.fov(factor, options)` | | Multiplies the field of view by 0.1 to 2 in projection space. Values above 1 widen the view. Takes `time` and `ease`, defaults to immediate and leaves the mouse alone. |
| `camera.fov()` | number | This add-on's present field of view factor. |
| `camera.light(amount, options)` | | Lights up dark places. `0` leaves the game alone and `1` is full brightness everywhere. The brightness setting does not change. The Darkness effect still makes it dark. |
| `camera.light()` | number | This add-on's present amount. |
| `camera.fog(factor, options)` | | Multiplies the distance to the fog by 0.01 to 1000, also in water, lava and powder snow. `1` is normal. `options` can also hold `color = 0xRRGGBB`. Fog from Blindness and Darkness stays as it is. |
| `camera.fog()` | number | This add-on's present factor. |
| `camera.time(ticks)` | | The time that the sky shows: 0 is sunrise, 6000 noon, 12000 sunset and 18000 midnight. It stands still there. The sun, the moon, the stars, the light, the fog and shader packs follow. Add 24000 for every later day to choose the phase of the moon: 0 is a full moon, 96000 a new one. `camera.time(nil)` goes back to the real time. |
| `camera.time()` | integer or nil | What this add-on has set. |
| `camera.weather(name)` | | The weather that shows, `"clear"`, `"rain"` or `"thunder"`. The sky, the light, the fog, falling rain and snow, its splashes and its sound follow. Places where it never rains stay dry. `camera.weather(nil)` goes back to the real weather. |
| `camera.weather()` | string or nil | What this add-on has set. |
| `camera.hand{...}` | | Moves, turns and scales the hands and what they hold in first person. See below. `camera.hand(nil)` puts them back. |
| `camera.place(x, y, z, yaw, pitch, roll)` | | Takes the camera off the player and puts it there. Without `yaw` and `pitch` it keeps looking the same way. `roll` is optional, from -180 to 180. `camera.place(nil)` puts it back. |
| `camera.turn(yaw, pitch)` | | Turns a placed camera by these degrees at once. Made for the `"turn"` event. |
| `camera.follow(number)` | boolean | Looks through the eyes of an entity from `world.entities()`. `false` when it is not there. `camera.follow(nil)` puts the camera back. |
| `camera.placed()` | boolean | `true` while this add-on has the camera off the player. Death, a change of dimension and the loss of a followed entity end that. |
| `camera.pos()` | x, y, z, yaw, pitch | Where the camera is now, in every view. |
| `camera.show(part, on)` | | Hides or shows `"hand"`, `"outline"` (the lines around the block you point at), `"clouds"`, `"weather"` (falling rain and snow), `"sky"`, `"fire"` (the flames in front of your eyes while you burn) or `"world"`. Without `"world"` nothing of the world is drawn and no terrain is built, which leaves very little for the graphics card. Its memory stays in use. The background is black, and the HUD, the chat, all screens and the connection go on as usual. Together with `hud.show` and `options.set` this makes a window for the chat alone. |
| `camera.outline(color, width)` | | The colour of those lines, `0xRRGGBB` or `0xAARRGGBB`, and a factor for their width from 0.1 to 16. `camera.outline(nil)` gives them back. |

`camera.zoom`, `camera.fov`, `camera.light` and `camera.fog` take `time` in seconds from 0 to 60 and `ease`, `"smooth"` or `"linear"`, in `options`. The client handles each frame. With `sensitivity = true`, zooming in divides mouse movement by the zoom. Use `false` for no change or a number from 0.001 to 10 as a multiplier.

While the camera is away, the player's body is visible, and the hand and the crosshair are not. The server is told nothing: the player stands where they stood, still walks with the movement keys, and `player.target()` is what the player points at. Place the camera on every `"tick"` for a smooth flight; the client fills in the frames between. From a `"draw_hud"` or `"draw_world"` handler it goes there at once. Death and a change of dimension put it back.

`camera.time` and `camera.weather` change the picture only. The server and the rules of the game keep the real ones, and so do `world.time()` and `world.weather()`. A clock shows what the sky shows. Lightning comes from the server and still strikes. Call `camera.time` on every `"tick"` for a day that runs faster or slower; the client fills in the frames between.

```lua
camera.hand{scale = 0.8, y = -0.05}                  -- both hands
camera.hand{off = {y = -0.3}}                        -- a lower shield
camera.hand{swing = 0.5, main = {x = 0.1, roll = 10}, off = {scale = 0.7}}
```

| Field of `camera.hand` | Meaning |
| --- | --- |
| `x`, `y`, `z` | How far the hand moves outwards, up and towards you, in blocks from -8 to 8. |
| `pitch`, `yaw`, `roll` | Degrees that the item turns in the hand. `pitch` lifts its far end, `yaw` turns that end outwards and `roll` leans the top outwards. |
| `scale` | Size from 0.01 to 16. |
| `swing` | How far the hand swings when you hit or mine, from 0 to 4. |
| `dip` | How far the hand drops while the item changes or an attack recharges, from 0 (not at all) to 1. |
| `main`, `off` | A table with the same fields for one hand. It starts from the fields outside of it. |

Each call replaces the last one, so a field that is missing goes back to normal. The two hands mirror each other, also for left-handed players.

All of this ends on leaving the world or stopping the add-on. Between add-ons, the zooms, fields of view and fog factors multiply, the brightest light wins, one add-on is enough to hide a part, and the camera is where the last call put it. Zoom also combines with the built-in zoom and a spyglass. The last call also decides the time and the weather. Hands add up their movements and turns and multiply the rest.

This add-on flies the camera around while the player stands still. It needs a key with the id `fly`.

```lua
local flying = false
local moves = {["key.forward"] = true, ["key.back"] = true, ["key.left"] = true, ["key.right"] = true, ["key.jump"] = true, ["key.sneak"] = true}

client.on("key", function(id, pressed)
  if id ~= "fly" or not pressed then return end
  flying = not flying
  if flying then camera.place(camera.pos()) else camera.place(nil) end
end)

client.on("control", function(id) if flying and moves[id] then return false end end)
client.on("turn", function(yaw, pitch)
  if not flying then return end
  camera.turn(yaw, pitch)
  return false
end)

client.on("tick", function()
  flying = flying and camera.placed()  -- death or a new dimension ended it
  if not flying then return end
  local function axis(plus, minus) return (key.down(plus) and 0.6 or 0) - (key.down(minus) and 0.6 or 0) end
  local x, y, z, yaw = camera.pos()
  local ahead, left, a = axis("key.forward", "key.back"), axis("key.left", "key.right"), math.rad(yaw)
  camera.place(x + left * math.cos(a) - ahead * math.sin(a), y + axis("key.jump", "key.sneak"), z + left * math.sin(a) + ahead * math.cos(a))
end)

client.on("leave", function() flying = false end)
```

### The game window

| Function | Result | Meaning |
| --- | --- | --- |
| `window.mode()` | string | `"windowed"`, `"borderless"` or `"exclusive"`. The last two are full screen. |
| `window.mode(name)` | | Changes it, as F11 or the video settings would. The choice is saved. |
| `window.start(name, options)` | | The mode the game opens in from now on, whatever it was closed in. With `{join = true}` it is instead the mode the game changes to, once, each time the player enters a world from the title screen or the server list. The two are kept apart. They count while this add-on is switched on, and `nil` takes one back. |
| `window.monitors()` | list | The monitors, each with `id`, `name`, `width`, `height`, `rate` and `x`, `y`, the place of its top left corner among all monitors. `current` is `true` for the one the window is on. |
| `window.monitor(id)` | boolean | The monitor to use for full screen. The choice is saved. `false` when there is no such monitor. `nil` goes back to the one the window is on, which is also used while the chosen one is unplugged. |
| `window.monitor()` | string or nil | The id chosen before. |
| `window.grab(on)` | | Keeps the mouse on this monitor in borderless full screen too. Exclusive full screen always does. |
| `window.minimize(on)` | | Whether exclusive full screen is minimized when the player switches to another window. `nil` leaves it to the game. |
| `window.title(text)` | | The title of the window. `nil` gives it back. |
| `window.size()` | width, height | The inside of the window in pixels. |
| `window.flash()` | | Flashes the game in the taskbar until the player comes back. Does nothing while the window is in front. |
| `window.background_fps(n)` | | The most frames per second while another window is in front, 5 to 260. The smallest request of all add-ons wins, and it never raises the player's own limit. `nil` withdraws it. |
| `window.focused()` | boolean | `true` while the game window is in front. The event `"focus"` tells when that changes. |

`window.mode(name)` and `window.monitor(id)` need the player to have asked for it: call them while handling a key, a click on one of your widgets, also on a game screen, or your own command. The window changes with the next frame. `grab`, `minimize` and `title` last until the add-on stops or is loaded again. When add-ons disagree, `true` wins.

`window.start(name, {join = true})` leaves the window alone while the player is in the world: another dimension, another server behind the same proxy, a transfer to another server and a session that connects behind do not count as entering, and what the player changes with F11 stays until the next time.

```lua
client.command("borderless", {run = function()
  window.mode(window.mode() == "borderless" and "windowed" or "borderless")
end})
```

### Game settings

| Function | Result | Meaning |
| --- | --- | --- |
| `options.get(name)` | boolean, number or string | A setting of the game. |
| `options.set(name, value)` | | Changes it, as the options screen would. Takes effect with the next frame and is saved. Raises an error for a value the game does not accept. |
| `options.range(name)` | least, most | The limits of a number. For a setting with a fixed set of words, the list of them instead. `nil` for one that is only on or off. |
| `options.names()` | list | The names of all settings a script can use. |

Names and values are those of `options.txt`, for example `gamma` (brightness, 0 to 1), `fov` (-1 to 1, where 0 is 70 degrees), `renderDistance`, `guiScale`, `maxFps`, `renderClouds` (`"false"`, `"fast"` or `"true"`) and `soundCategory_music`. Keys, resource packs, the language and full screen have their own functions and are not in the list. The player's choice is gone once you change it, so keep the old value if you want to put it back.

### Files

Each add-on has its own folder `addons-data/<id>/` inside the instance. A path such as `"notes/today.txt"` starts there. A path that begins with `/` starts at the instance's `.minecraft` folder instead, so an add-on can use the folders that players know:

```lua
for _, name in ipairs(file.list("/schematics") or {}) do
  local ok, data = pcall(file.read, "/schematics/" .. name)  -- an error for a folder and above 16 MB
  if ok and data then print(name, #data) end
end
```

Names can be anything Windows allows, with capital letters, spaces and other alphabets, and `/` between them. Windows does not tell `A.txt` from `a.txt`. Not allowed are `.`, `..`, a final dot or space, device names such as `nul.txt`, a `~` before a digit, `.{` and links. `file.list` leaves such names out. Use up to eight names and 1024 bytes for the whole path.

Some places in the instance stay closed. Files directly in `.minecraft`, such as `options.txt` and the command history, belong to the client. The folder `profilekeys` and those that begin with `webcache` hold signing keys and accounts. They are private, and `file.list("/")` leaves them out. `addons` and `addons-data` can be read but not changed with such a path. Nothing outside the instance can be reached.

The client also keeps secret settings files in `addons-data` private from `file.*`, including from the add-on that owns them. Read your own with `setting(id)`.

| Function | Result | What it does |
| --- | --- | --- |
| `file.read(path)` | string or nil | Reads up to 16 MB in one call. Missing files give `nil`. Strings can contain zero bytes. |
| `file.write(path, text)` | true | Replaces a file. Creates missing folders. |
| `file.append(path, text)` | true | Adds to the end, creating the file if needed. |
| `file.list()`, `file.list(path)` | list or nil | Lists the names immediately inside a folder in sorted order. Folder names end in `/`. Use `file.list("")` for the top folder and `file.list("/")` for the folders of the instance. A missing subfolder gives `nil`. A folder of the instance can have up to 65536 entries. |
| `file.size(path)` | integer or nil | How many bytes the file has, also when it is too large to read. `nil` if it is missing. |
| `file.remove(path)` | boolean | Removes one file or empty folder. Returns `false` if it was missing. With `/` in front only the kinds of files that can be written, and no folder directly in `.minecraft`. |
| `file.show_folder()`, `file.show_folder(path)` | boolean | Shows this add-on's storage folder or a folder in it in Explorer, or one of the instance as in `file.show_folder("/schematics")`. Only from a `"key"` handler or a mouse click in this add-on's own screen. `false` when the folder is missing and for a second request within a second. |

Names given to `file.write` and `file.append` end in `.txt`, `.log`, `.csv`, `.tsv`, `.json`, `.jsonl`, `.md`, `.yml`, `.yaml`, `.toml`, `.cfg`, `.conf`, `.properties`, `.dat`, `.bin`, `.nbt`, `.litematic`, `.schem` or `.schematic`, or have no ending. Programs, shortcuts and the like cannot be written. Files the player puts there can be read whatever their ending is.

The add-on's own folder holds up to 64 MB and 1024 entries, including subfolders. Elsewhere in the instance only the size of a single file is limited, to 64 MB. Together, writes and appends can add or replace up to 1 MB per second. At most 16 changes per second including removals. Invalid paths, access errors and exceeding a limit raise errors. Use `pcall` to handle them. The `save` table is separate.

### Parts of the HUD

| Function | Result | What it does |
| --- | --- | --- |
| `hud.move(name, dx, dy)` | | Sets this add-on's offset from the usual position, in whole GUI pixels from -100000 to 100000. Right and down are positive. |
| `hud.scale(name, factor)` | | Scales from the top left of the part. Use 0.05 to 16, or 1 to restore the size. |
| `hud.opacity(name, amount)` | | Makes a part see-through, from 0 for invisible to 1 for normal. This includes whatever add-ons draw before, after or instead of it. |
| `hud.show(name, on)` | | `false` hides a part. `true` lets it appear and can keep food or experience visible while riding. The game still needs something to draw. `nil` takes back what this add-on asked for. |
| `hud.box(name)` | x, y, w, h or nil | The last drawn rectangle after moving and scaling. Gives `nil` while hidden or before the client has measured it. Ask once to start tracking. |
| `hud.replace(name, fn)` | | Uses `fn(g, x, y, w, h)` at that place in the drawing order. The rectangle includes moves and scaling. Draw in screen coordinates. Pass `nil` to give the part back. |
| `hud.before(name, fn)`, `hud.after(name, fn)` | | Uses `fn(g, x, y, w, h)` right before or right after the game draws that part, in the same layer. The rectangle is the one `hud.replace` gets. One function each per add-on and part. Pass `nil` to withdraw it. |

| Area | Names |
| --- | --- |
| Everything | `hud` |
| Items and aiming | `hotbar`, `offhand`, `held_item`, `crosshair`, `attack` |
| Health and bars | `health`, `armor`, `food`, `air`, `mount`, `experience`, `level`, `jump`, `locator` |
| Information | `effects`, `bosses`, `scoreboard`, `chat`, `title`, `actionbar`, `tab_list`, `subtitles` |
| Camera and spectator | `vignette`, `scope`, `equipment`, `frozen`, `portal`, `nausea`, `sleep`, `spectator`, `spectator_label` |

The name `hud` stands for the whole HUD. `hud.before("hud", fn)` draws below all of it, which is the place for a tint over the world, and `hud.after("hud", fn)` on top of it. `hud.show("hud", false)` hides all of it, including the darkness while sleeping, subtitles, the lines of the open chat and what add-ons draw in `"draw_hud"`. Toasts, F3 and the player's hand stay. The game draws subtitles and the open chat later than the rest, above `hud.after("hud", fn)`. Move and scale the parts one by one.

From the bottom to the top the game draws `vignette`, `scope`, `equipment`, `frozen`, `portal`, `nausea`, `crosshair`, `hotbar`, `offhand`, `armor`, `health`, `food`, `air`, `mount`, `jump`, `locator`, `experience`, `level`, `held_item`, `effects`, `bosses`, `sleep`, `scoreboard`, `actionbar`, `title`, `chat`, `tab_list` and `subtitles`. `attack` goes with the crosshair or the hotbar, depending on the player's setting. Since 26.4 `hotbar` and `offhand` come after `level`. Two steps are split. The items of `hotbar` and `offhand` come after the backgrounds of both, and the marks of `locator` after `level`. `hud.before` draws below the first half of such a part and `hud.after` above the second. Drawings from `"draw_hud"` lie between `chat` and `tab_list`.

F3 can show axes in place of the crosshair. `hud.before` and `hud.after` of `crosshair` rest then. Hiding or replacing `crosshair` takes the axes away too, and the replacement runs with F3 open.

Each change lasts until you change it again or the script ends or reloads. Offsets from different add-ons add up, scales and opacities multiply. The product of the scales stays between 0.05 and 16. A hide by any add-on wins. The latest replacement wins until withdrawn. What several add-ons draw before or after a part all appears, in order of id. It comes and goes with the part, also when an add-on hides it. Chat clicks follow the moved and scaled chat. Hiding or replacing it also turns off its original click areas. Replacements, bars and drawings before or after a part use the same tick and `g:smooth()` rules as `"draw_hud"`. They also run again when their rectangle changes. What a script changes here while the HUD is being drawn starts with the next frame.

This adds a red edge below the HUD while the player is almost dead, and a number to the hearts:

```lua
hud.before("hud", function(g, x, y, w, h)
  if player.health() <= 4 then g:gradient(x, y + h - 60, w, 60, 0x01ff0000, 0x80ff0000) end
end)

hud.after("health", function(g, x, y, w, h)
  local n = tostring(math.ceil(player.health()))
  g:text(n, x - g:width(n) - 2, y, 0xff5555)
end)
```

### Bars, F3 and toasts

```lua
local mana = 100

local bar = hud.bar("right", 5, function(g, x, y, w, h)
  g:fill(x, y, w, h, 0x90000000)
  g:fill(x, y, w * mana // 100, h, 0x3f76e4)
end)

net.on("myserver:mana", function(data)
  mana = bytes.unpack("ubyte", data)
  bar:show(mana < 100)
  if mana == 0 then hud.toast{title = "Out of mana", text = "Rest for a moment", icon = "minecraft:lapis_lazuli"} end
end)

hud.debug(function() return {"Mana: " .. mana} end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `hud.bar(side, height, fn)` | bar | Stacks a row above the hearts (`"left"`) or above the hunger (`"right"`) and draws it with `fn(g, x, y, w, h)`. The height is 1 to 64 pixels. The game's own rows have 9. |
| `bar:show(on)` | | `false` hides the row. The rows above it come down. |
| `bar:height(n)` | | Gives it another height. |
| `bar:remove()` | | Takes it away for good. |
| `hud.debug(fn)` | | Adds lines to F3. `fn` returns a list of lines for the left side and one for the right side, or `nil` for a side without any. It runs when F3 is drawn, at most once per tick. The name of the add-on stands above its lines. Pass `nil` to withdraw it. |
| `hud.toast{title = , text = , icon = , time = }` | boolean | Shows a toast in the corner, like the one for an advancement. Give it a `title`, a `text` or both. `icon` is an item as in `g:item` or a picture as in `g:image`. `time` is 1 to 60 seconds, by default 5, and follows the player's notification time setting. `false` while eight toasts of this add-on are waiting for a free place. |
| `hud.is_hidden()` | boolean | `true` while the player hides the HUD with F1. Drawings in the world stay visible then unless you check this. |
| `hud.is_debug_open()` | boolean | `true` while F3 is open, for an add-on that wants to get out of its way. |

A bar is 81 pixels wide, like a row of hearts. Bars stand above the rows of the game, with one pixel between them. They move up when armor, air, more hearts or the health of a mount appear, and come down again. The bars of all add-ons share the two stacks, the first one made at the bottom. The name of the held item and the action bar make room when a stack reaches them. Bars show when hearts do, so not in creative or spectator mode. An add-on can have 16 of them, and they last like the changes to the parts above.

F3 takes 32 lines a side from each add-on, up to 256 bytes each. They can contain `§` codes.

The title of a toast can have 256 bytes and the text 1024. Both can be styled. Long text is broken into lines, up to ten in a toast. Toasts lie on top of every screen, also the title screen, and can be shown before joining a server. They go away when the add-on is reloaded or switched off.

`client.on("toast", function(kind, title, text) ... end)` runs before the game shows a new toast of its own. `kind` is `"advancement"`, `"recipe"`, `"tutorial"` or `"system"`. `title` and `text` are plain, and `text` can be `nil`. Return `false` to keep the toast away, together with its sound. The event also runs while the player is joining, before `"join"`. Recipes that arrive together ask once, and so does a download with all its progress. Your own `hud.toast` skips it. This one leaves out the warning about chat that cannot be verified, and the recipes:

```lua
client.on("toast", function(kind, title)
  if kind == "recipe" or title == client.translate("multiplayer.unsecureserver.toast.title") then return false end
end)
```

### Drawing

A `draw_hud` handler receives `g` and draws with it. It runs together with the chat layer, so what it draws is on top of the hotbar and below open screens. It does not run while the HUD is hidden with F1. HUD replacements, screens and list rows also get `g`. Use it only during the drawing callback.

The handler runs once per tick (20 times per second), not once per frame; between ticks the client repeats what was drawn. Call `g:smooth()` inside the handler if the drawing must change every frame (an animation); the next frames then call the handler each time, which costs more.

| Function | Result | What it draws |
| --- | --- | --- |
| `g:size()` | w, h | The size of the screen in GUI pixels. |
| `g:text(text, x, y, color, shadow)` | width | Text with its top left corner at `x`, `y`. `color` defaults to white, `shadow` to `true`. A line is 9 pixels high. |
| `g:width(text)` | integer | The width the text would have. |
| `g:face(who, x, y, size)` | | Draws a square face with the hat layer. Use a player name or UUID. Shows a default skin while the skin is unavailable. |
| `g:fill(x, y, w, h, color)` | | A filled rectangle. |
| `g:gradient(x, y, w, h, top, bottom)` | | A rectangle fading from the colour `top` to `bottom`. |
| `g:outline(x, y, w, h, color)` | | A one pixel frame. |
| `g:image(file, x, y, w, h, u0, v0, u1, v1)` | | A picture stretched into the rectangle. Use a picture from `client.picture`, a PNG of the add-on (`"textures/a.png"`) or a texture of the game or resource pack (`"minecraft:textures/gui/title/minecraft.png"`). `u0, v0, u1, v1` select a part of the picture as fractions from 0 to 1. The default is the whole picture. |
| `g:sprite(name, x, y, w, h)` | | A GUI sprite of the game, for example `"hud/heart/full"`. |
| `g:item(item, x, y, decorations)` | | An item, 16 x 16 pixels. `item` is a table from `player.item` or an id such as `"minecraft:diamond"`. With `decorations` `true` the count and the durability bar are drawn too. |
| `g:push()`, `g:pop()` | | Remember and restore what the next five set. |
| `g:move(x, y)` | | Shifts everything drawn afterwards. |
| `g:scale(x, y)` | | Scales everything drawn afterwards; `y` defaults to `x`. |
| `g:rotate(degrees)` | | Rotates everything drawn afterwards around the current origin. |
| `g:opacity(amount)` | | Makes everything drawn afterwards see-through, from 0 to 1. Works on items, pictures, sprites and faces too. Several multiply. |
| `g:invert(on)` | | With `true`, `g:fill`, `g:gradient`, `g:outline`, `g:image` and `g:sprite` invert the colours behind them, like the game's crosshair. White inverts fully, darker and see-through colours less. Where two of them overlap, the second undoes the first. Text, items and faces stay as they are. |
| `g:clip(x, y, w, h)`, `g:unclip()` | | Draw only inside a rectangle, and end that. |
| `g:smooth()` | | Redraw every frame instead of every tick. |

`g:push` and `g:clip` that are still open when the handler returns are closed for you, and moving or scaling never affects other add-ons or the game. At most 4096 drawing calls per frame, 65536 characters of text per frame, `g:push` 8 deep, and 32 million pixels of `g:sprite` area per frame.

For lines thinner than a GUI pixel, draw in pixels of the window. This makes one unit one pixel for everything after it:

```lua
g:scale(1 / math.floor(window.size() / g:size() + 0.5))
```

### Pictures

Make the picture once with `local p = client.picture(128, 128)`. Change pixels in a `tick` handler and draw it with `g:image(p, 4, 4, 128, 128)` in a `draw_hud` handler. The client uploads the picture on first use in a scene and then only when it has changed, at most once per tick.

| Function | Result | What it does |
| --- | --- | --- |
| `client.picture(w, h)` | picture | Each side is 1 to 512 pixels. Up to eight pictures per add-on until reload. Each pixel uses four bytes of the script's memory. |
| `client.picture(data)` | picture or nil | Takes a PNG or JPEG string up to 16 MB and preserves its proportions within 512 × 512. Web images are decoded before the callback. For other data, retry with the same bytes on a later tick while the worker decodes. Invalid data gives `nil`. |
| `p:set(x, y, color)` | | Changes one pixel. The top left is (0, 0). |
| `p:fill(x, y, w, h, color)` | | Fills a rectangle. The whole rectangle must fit inside the picture. |
| `p:get(x, y)` | integer | Reads a pixel as `0xAARRGGBB`. A fresh pixel is 0. Setting a pixel to `0x000000` makes it solid black. |

### Screenshots

Only the player's screenshot key triggers the two screenshot events. A script cannot initiate a capture. A `shot` is valid only inside the handler receiving it. A picture made from it stays usable and counts toward the same eight pictures.

| Function | Result | What it does |
| --- | --- | --- |
| `shot:copy()` | boolean | Copies the full screenshot to the clipboard. Gives `false` on failure or after the handler returns. |
| `shot:bytes(options, fn)` | boolean | Makes a picture file in the background, without writing it anywhere, and calls `fn(data)` on a later tick, for example for `web.post`. `options` may hold `kind` (`"jpg"`, the default, or `"png"`), `quality` (1 to 100 for `"jpg"`, default 85) and `width` to make a larger screenshot smaller. `fn(nil, reason)` when it fails or has more than 16 MB. `false` after the handler returns or while two are being made. |
| `shot:picture(width)` | picture or nil | Makes a picture for `g:image` up to the given width from 1 to 512, preserving proportions and limiting height to 512. Gives `nil` after the handler returns or when the picture allowance is used up. |

```lua
client.on("screenshot", function(shot)
  if shot:copy() then return false end
end)
```

This saves a file as usual if the copy fails. A cancelled or failed save never triggers `"screenshot_saved"`.

### Drawing in the world

Register `client.on("draw_world", function(w) ... end)` to draw at world positions. The client keeps the drawing until the next tick and moves the camera each frame. Use `w:smooth()` for a moving target. Inside the handler, `player.pos()`, `player.rotation()` and entity positions and rotations use the frame's interpolation.

| Function | What it draws |
| --- | --- |
| `w:line(x1, y1, z1, x2, y2, z2, color, width)` | A line between two points. Default width 3. |
| `w:box(x1, y1, z1, x2, y2, z2, color, fill)` | An outline between opposite corners. Give a second colour to fill the box. To mark one block, use its position and add 1 to each coordinate for the other corner. |
| `w:text(text, x, y, z, color, scale)` | A label centred at that position and facing the camera. Default scale 1. |
| `w:image(file, x, y, z, facing, width, height, u0, v0, u1, v1)` | A picture with its centre at that position, `width` x `height` blocks (0.01 to 256). `file` is the same as in `g:image`. `facing` is the side it looks at: `"north"`, `"south"`, `"west"`, `"east"`, `"up"` or `"down"`. Without it the picture always faces the camera. A picture that faces up or down has its top to the north. It is visible from the front only and is always bright. Keep it 0.01 blocks away from a wall. |
| `w:block(block, x, y, z, options)` | A block with its corner at that position, as in `world.block`. `block` is an id or an id with states as in a command, for example `"oak_stairs[facing=east,half=top]"`. States you leave out are the usual ones. `options` can hold `alpha` from 0 to 1 (below 0.1 nothing shows), a `color` to multiply with the texture, `scale` around the middle of the block, and `light` from 0 to 15 instead of the light at that place. |
| `w:blocks(blocks, x, y, z, options)` | A whole group from `client.blocks`, with its position (0, 0, 0) there. See "Groups of blocks". |
| `w:item(item, x, y, z, options)` | An item with its centre at that position, lit like an item in the world. `item` is the same as in `g:item`. It shows its inventory picture, faces the camera and is one block wide. `options` can hold `scale`, `light`, and `yaw`, `pitch` and `roll` to make it look in a fixed direction instead, as an item display does. Clocks and compasses show what they would show at that place. |
| `w:through(on)` | With `true`, the following drawings show through walls. Each handler starts with `false`. |
| `w:smooth()` | Calls the handler again on the next frame. |

Use `w` only during the handler. Up to 8192 blocks from `w:block` and 1024 other drawings per add-on, and 8192 bytes of text with at most 1024 bytes per label. Of blocks with very detailed models fewer fit, as only 262144 faces are shown. Width and scale range from 0.01 to 32. Colours default to white.

Blocks at whole coordinates that touch each other hide the faces between them, and of several faces behind each other only the nearest one shows through. A block that covers a real one is drawn over it. Air draws nothing, water and lava are drawn standing still, and chests, beds and signs look as they do when they are new. Shader packs light items, but not these blocks.

As long as a handler places the same blocks as in the last tick, the client keeps them on the graphics card. The calls themselves take about a millisecond for every 3000 blocks and tick. For more blocks, or for blocks that seldom change, make a group.

### Groups of blocks

Make a group once, change it only where something changes and draw it with one call. That suits the plan of a whole building.

```lua
local plan = client.blocks()

client.on("join", function()
  for x = 0, 9 do
    for z = 0, 9 do plan:set(x, 0, z, "oak_planks") end
  end
  plan:set(4, 1, 4, "oak_stairs[facing=west]")
end)

client.on("draw_world", function(w)
  w:blocks(plan, 100, 64, 200, {alpha = 0.5})
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `client.blocks()` | blocks | Makes an empty group. Up to 64 per add-on. |
| `b:set(x, y, z, block)` | | Puts a block at a position of the group. Positions are whole numbers from -4096 to 4095. `block` is the same as in `w:block`; `nil` takes the block away. Needs a world, so fill the group in `"join"` or later. |
| `b:clear()` | | Takes all blocks away. |

The options of `w:blocks` are `alpha` and `color` as in `w:block`, and `bottom` and `top`, the lowest and the highest layer (`y` in the group) to show. The options, the position and `w:through` can change all the time at next to no cost, and one group can be drawn at several places. Blocks in a group are always at full brightness, so that a plan can be read at night. Grass, leaves and water have the colour of the biome at the first place where the group is drawn.

The client builds a group in pieces of 16 x 16 x 16 blocks between the frames, near ones first, and shows each piece as soon as it is ready. A change builds only the piece around it again. Afterwards the script has nothing to do, and drawing costs about as much as real blocks do.

All groups of an add-on together hold up to 1048576 blocks in up to 4096 of these pieces. An error names the limit that was reached. They do not count towards the 64 MB of the script. On the graphics card every face that no other block hides takes 112 bytes, so a building of 200000 blocks with rooms takes about 56 MB. Two million faces fit for all add-ons together, and what is beyond that is not shown. One call of the client may run for 100 ms, which is enough for about 200000 blocks, so fill a larger group over several ticks. A group that has not been drawn for ten seconds leaves the graphics card and is built again when needed. A group ends when the script no longer holds it, on reload and when the add-on stops.

### Videos

A YouTube video runs in YouTube's own embedded player. The player lies on top of the game window, or it becomes a picture that you draw in the world.

| Function | Result | What it does |
| --- | --- | --- |
| `video.play{id = , start = , volume = , captions = , picture = }` | video or nil | Starts a video. `id` is the 11 characters after `v=` in a YouTube link. `start` is in seconds. `volume` is 0 to 100, default 100, and is multiplied by the game's master volume. `captions` turns captions on in a language such as `"ko"`. `picture` makes the video a picture instead of a player on the window. It is the height in pixels, 200 to 1080, and the width is 16/9 of it. One video plays at a time, and a new one ends the old one. `nil` outside a world and when the player has refused videos. |
| `v:place(x, y, w, h)` | | Where the player lies on the window, in GUI pixels as in `g:fill`. The video loads after the first call. It takes at least 200 x 200 pixels of the window. |
| `w:image(v, ...)`, `g:image(v, ...)` | | Draws a video made with `picture`, like any other picture. The video loads after the first call and pauses when nothing has drawn it for half a second. Until the first frame arrives nothing appears, so draw a black picture behind it. |
| `v:seek(seconds)`, `v:volume(n)`, `v:stop()` | | Jumps, sets the volume, ends the video. |
| `v:time()` | number or nil | The position in seconds. `nil` until the video has loaded. |
| `v:state()` | string, integer | `"asking"`, `"loading"`, `"playing"`, `"paused"`, `"ended"`, `"failed"` or `"stopped"`. After `"failed"` the second value is the error number of YouTube's player, if there is one. 101 and 150 mean that the video may not be embedded. |
| `video.thumbnail(id)` | string or nil | The small picture of a video (320 x 180), for `g:image` and `w:image`. `nil` while it loads and when there is none. Call it each time you draw. |

- The first `video.play` of an add-on asks the player. The answer "yes" is kept for that instance, "no" until the game is closed.
- A player on the window is visible while playing, in chat, in containers and in add-on screens. Behind other menus and with F1 it is hidden and pauses. Any video pauses in a minimized window. Afterwards it goes on where it stopped, so a video that is watched together needs a `v:seek`.
- A picture of 720 is enough for most screens. Larger ones cost more on every frame of the video. Pictures need Windows 10 version 1903 or later, otherwise the state is `"failed"`.
- It ends when the player leaves the server or goes to another session, and when the add-on is reloaded.

A server sends the id and the time at which the video began:

```lua
local v, began
net.on("mycinema:play", function(data)
  local id
  id, began = string.unpack(">s2d", data)
  v = video.play{id = id, start = math.max(0, client.now() - began)}
  if v then v:place(8, 8, 240, 135) end
end)
client.on("tick", function()
  if not v or v:state() ~= "playing" then return end
  local now = client.now() - began
  if math.abs(v:time() - now) > 2 then v:seek(now) end
end)
```

To show it on a screen in the world, add `picture = 720` to `video.play`, leave out `v:place` and draw it:

```lua
client.on("draw_world", function(w)
  if v then w:image(v, 0.5, 70, 0.01, "south", 16, 9) end
end)
```

## Coming from Fabric

Java mods do not run in Equilient. Write the client part of the mod in Lua. These are the closest places to start.

| Fabric API | Equilient |
| --- | --- |
| ClientTickEvents | `"tick"` |
| ClientPlayConnectionEvents | `"join"`, `"leave"`, `"session"` |
| ClientPlayNetworking | `net.on`, `net.send` |
| ClientReceiveMessageEvents | `"chat"`, `info.parts`, `before`, `text`, `after` |
| ClientSendMessageEvents | `"chat_send"` |
| ClientCommands | `client.command` |
| KeyMappingHelper | `keys` in `addon.json`, `"key"`, `key.down`, `s:keybind` |
| ScreenEvents | `"screen"`, `"screen_closed"`, `screen.open` |
| Screens.getWidgets | `s:find`, `s:widgets` |
| ScreenKeyboardEvents, ScreenMouseEvents | `"screen_key"`, `"screen_click"`, `"screen_drag"`, `"screen_wheel"` |
| HudElementRegistry | `"draw_hud"`, `hud.before`, `hud.after`, `hud.replace`, `hud.show` |
| HudStatusBarHeightRegistry | `hud.bar` |
| DebugScreenEntries | `hud.debug` |
| ToastManager | `hud.toast`, `"toast"` |
| RenderPipelines.CROSSHAIR | `g:invert` |
| LevelRenderEvents | `"draw_world"` |
| SoundManager.play, SoundInstance, FabricSoundInstance | `sound.play` with a sound of the game or your own `.ogg` |
| SoundManager.stop, updateCategoryVolume | `sound.stop`, `sound.volume` |
| ClientLevel.addParticle, ParticleEngine.createParticle | `particles.spawn` |
| ItemTooltipCallback | `"tooltip"` |
| ExtractItemDecorationsCallback | `"draw_item"`, `item.redraw` |
| AttackEntityCallback, AttackBlockCallback | `"attack"` with `target.type` |
| UseEntityCallback, UseBlockCallback, UseItemCallback | `"use"` with `target` and `hand` |
| ClientPlayerBlockBreakEvents | `"break"` after a local break |
| ClientEntityEvents | `"entities"` |
| ClientChunkEvents | `"chunks"` |
| ClientBlockEntityEvents | `"block_entities"` |
| ClientTags | `world.tagged`, `world.tags`, `item.tagged` |
| Level.getScoreboard, BossHealthOverlay, PlayerTabOverlay | `server.scoreboard`, `server.bossbars`, `server.players`, `server.tab_list` |
| Level.getBlockEntity | `world.data` |
| AbstractContainerMenu | `screen.slots`, `screen.progress`, `screen.enchantments`, `screen.trades` |
| LivingEntityFeatureRenderEvents | `entity.look` with `cape = false` |
| Mixins on EntityRenderer and Minecraft.shouldEntityAppearGlowing | `entity.look` |
| ResourceLoader | `resources/` and F3+T |
| ClientPlayNetworking.canSend, getSendable | `net.can_send`, `net.channels` |
| ClientConfigurationNetworking | `net.on` with `phase == "configuration"` |
| FriendlyByteBuf | `bytes.pack`, `bytes.unpack` |
| javax.crypto, MessageDigest, Base64, Inflater | `crypto`, `bytes` |
| LevelRenderEvents.BEFORE_BLOCK_OUTLINE | `camera.outline`, `camera.show("outline", false)` |
| BlockColorRegistry | `world.tint` |
| LevelRenderEvents with block or item models | `w:block`, `w:item`, `client.blocks` |
| Mixins on ItemInHandRenderer | `camera.hand` |
| Mixins that change the time or weather of the client level | `camera.time`, `camera.weather` |
| Minecraft.options | `options` |
| Window | `window` |
| Mixins on Camera, LightTexture and FogRenderer | `camera.place`, `camera.light`, `camera.fog` |

There is no counterpart to mixins, registering new blocks or items, or installing a custom renderer. Use the events to change a supported decision, a resource pack to change existing models and textures, and `"draw_world"`, `"draw_hud"` and `"draw_item"` to draw extra information.

## What is not possible

- Scripts can edit the local appearance of chat and titles, cancel a hit or skip a hand. They cannot undo a completed break, change the server's world or forge another player's chat. A bundled pack can change the look and sound of existing content while the add-on is enabled.

- A script can use its package, modules of enabled add-ons, its own `save` table and the allowed folders of the instance. It cannot reach files outside the instance, run another program, read the environment, load native code, choose an account or read the clipboard. It can request a reconnect to the servers named in [Leaving and reconnecting](#leaving-and-reconnecting).
- Web requests can go only to HTTPS hosts listed in the add-on and approved by the player. A script can send anything it can read to those hosts. `video.thumbnail` still loads small pictures from YouTube without asking. A script cannot trigger a screenshot.
- It has no access to the sign-in token, account list, signing keys, server passwords or typed sign-in text. Screen headings do not include the contents of input fields.
- `tostring` of a table or function does not show its memory address. A script can add its own controls to some game screens and refuse some of them. It can close a dismissible game menu. It cannot read what is written in the game's fields, or prevent pausing, disconnecting or quitting. Only the built-in key picker uses Escape to clear a binding. The `chat_send` event gets submitted messages and commands except the sign-in commands above. A player can paste into a field on an add-on screen or a multi-line field over a game screen. A single-line field over a game screen still blocks paste.

Servers have their own rules about what a client may show or do. Keeping to them is up to the author of an add-on and the player who installs it.

Install only add-ons you trust. An add-on can read incoming chat, server addresses, the player list, your surroundings, logs and screenshots. It can send these to the game server and to any web host you allow for that add-on. It can also move, click, drop items, change creative slots and send chat or commands as you. Scripts can draw on the HUD and write lines into your chat. Never type a sign-in password in response to an add-on.

## Changes

**2 January 2027, fourth update.** `"leave"` now also comes with `kind == "failed"` when a transfer could not reach the world of the next server, with an `attempt` of 0. `origin` and `previous` lead away from a server that has banned the player or does not have them on its whitelist. `session:reconnect` also works for the session in front, a session has `origin` and `previous`, and on the pause menu controls may lie below **Disconnect**.

**2 January 2027, third update.** Nothing has to be changed in an add-on. `"leave"` takes `previous` and a `reconnect` of 0, which goes back to another server at once after a transfer. `session:reconnect` takes `previous`.

**2 January 2027, second update.** Nothing has to be changed in an add-on. With `replay.arm(true, {again = true})` a connection can be recorded more than once. `replay.recording()` then also tells the name of the last recording of the connection.

**2 January 2027.** Nothing has to be changed in an add-on. New are `session:detach{view = true}` and `session:attach()`, which show a session in a second window to look at, and the places of the monitors in `window.monitors()`.

**1 January 2027.** Add-ons can record a connection and play it back, hear their keys on their own screens, open a screen from the pause menu, complete any command, keep the game visible while packs load, edit chat lines, handle player screenshots, save and load whole items, set creative slots, request a server preview, declare text settings and ask to use HTTPS.

**1 January 2027, fourth update.** Nothing has to be changed in an add-on. `sessions.open` takes settings and resource packs for one session. `"transfer"` takes `escape` and `back`. Waiting for the disk no longer counts towards the 100 ms. New are workers, which run beside the game, `replay.read` and `replay.write` for changing recordings, and `sound` for `session:export`.

**1 January 2027, third update.** Nothing has to be changed in an add-on. New is `session:export`, which makes a video of a recording.

**1 January 2027, second update.** Nothing has to be changed in an add-on. New are the `"setting"` event, `origin` for reconnecting after a transfer, `insert` and `opacity` for lines of chat, `chat.write`, `first` for completions, `shot:bytes`, `icon` for buttons, Tab and a few other keys in the chat for `"screen_key"`, `info.line` in `"session_chat"`, the title screen for `"screen"` and `screen.open`, `chat.scroll` and `chat.rows`, `screen.server_sort` and `screen.server_recent`, `"world"` for `camera.show`, `method`, `file` and `reply.headers` for web requests with `file.size`, and `transfer.stay`. `"screen"` now also comes with `info.name == "title"`, so check the name if you do not already.

**31 December 2026, second update.** Nothing has to be changed in an add-on. `file` takes names as the player wrote them, the endings of schematics and paths into the instance that begin with `/`. `player.swap` is new. An add-on that returns `false` from `"control"` now still gets the `"key"` event of its own key on that button.

**31 December 2026, third update.** `"session_menu"` is new, and `sessions.open` also works from clicks on game screens.

**31 December 2026.** Many names have changed so that each function sits where you would look for it. The old names are gone, and an add-on made before that day has to be updated. Set `"api"` to `1`.

| Before | Now |
| --- | --- |
| `client.message(text)` | `chat.show(text)` |
| `client.chat(text)` | `chat.send(text)` |
| `client.title(title, subtitle, fadeIn, stay, fadeOut)` | `hud.title(text, {subtitle =, fade_in =, stay =, fade_out =})` |
| `client.actionbar(text)` | `hud.actionbar(text)` |
| `client.sound(name, volume, pitch)` | `sound.play(name, {volume =, pitch =})` |
| `client.open{...}`, `client.screen()` | `screen.open{...}`, `screen.is_open()` |
| `client.text(key, ...)` | `client.translate(key, ...)` |
| `client.focused()` | `window.focused()` |
| `client.log(...)` | `print(...)` |
| `particle(name, x, y, z, vx, vy, vz)` | `particles.spawn(name, {x =, y =, z =, vx =, vy =, vz =})` |
| `particles.hide(id, true)` | `particles.show(id, false)` |
| `player.attack()`, `player.grounded()` | `player.attack_charge()`, `player.on_ground()` |
| `file.open()` | `file.show_folder()` |
| `s:text{...}`, `s:key{...}` | `s:textarea{...}`, `s:keybind{...}` |
| `tabs.open`, `list`, `show`, `close` | `sessions.open`, `list`, `show`, `close`. `sessions.open` gives a session instead of a number |
| Events `hud`, `world`, `item` | `draw_hud`, `draw_world`, `draw_item` |
| Events `send`, `press`, `closed` | `chat_send`, `control`, `screen_closed` |
| Events `tab`, `tab_chat` | `session`, `session_chat`. The first argument is a session |
| `info.kind == "tab"` in `leave` | `info.kind == "session"` |
| Fields `maxDamage`, `maxHealth`, `canJump`, `fadeIn`, `fadeOut` | `max_damage`, `max_health`, `can_jump`, `fade_in`, `fade_out` |

## Sharing

Zip the contents of the add-on's folder, so that `addon.json` is at the top of the zip and not inside another folder, and rename the file to `name.eqa`. Others choose it with `Add add-on...` on the launcher's `Edit` screen, drag it onto that screen, or put it into their instance's `addons` folder. A `.eqa` file and a folder work the same way; a folder is easier to edit.

Twenty-one complete add-ons are in [`examples/addons`](../examples/addons).

<table>
  <tr>
    <td width="50%"><img src="../assets/addon_hud.jpg" alt="Coordinates, worn items and a map on the screen"><br><code>coords</code>, <code>armor</code>, <code>minimap</code></td>
    <td width="50%"><img src="../assets/addon_chest.jpg" alt="A chest with a sort button, a longer tooltip and marks on worn items"><br><code>sorter</code>, <code>tooltips</code>, <code>durability</code></td>
  </tr>
</table>

`coords` shows position, facing and biome. `armor` shows worn and held items with their remaining durability. `minimap` updates changed chunks and newly visible edges and shows entities as dots (M). `mount_hud` moves the mount's health and keeps food and experience visible. `zoom` uses C and the wheel. `chat_log` saves daily files and opens a searchable list with H. `sorter` sorts with R, a button or `/sort name`, `/sort count` or `/sort type`. `locks` uses K over a slot and shares its locks with `sorter`. It groups storage locks by container type. It blocks picking items while backpack or hotbar slots are locked, and loading a saved toolbar while hotbar slots are locked. `quiet` lists recent sounds and particle filters with `/quiet`. `reconnect` increases the wait after each failure. Adjust the first wait, extra wait and attempt limit in its settings. Use `/reconnect` to edit words that stop retries, one per line.

`tooltips` adds food values, durability, contents and ids. `durability` marks worn items with a number or color. `gentle` protects villagers, named pets, item frames, paintings and armor stands until you sneak. `crosshair` is a resource pack alone.

`sessions` shows the servers behind the screen in a corner, live and with their last chat. `sidebar` puts the scoreboard on the side you choose and hides the red numbers. `vitals` shows saturation under the hunger and the wear of an elytra above the hearts, and warns with a toast before something breaks. `aim` replaces the crosshair with a cross, a dot, a circle or your own drawing from its editor (U). It can invert what is behind it, spread until the next blow or shot is ready, change colour with the target and mark a hit. `death_mark` marks the place where you died with a ring of particles and a hum until you are back there. N removes the mark. `friends` outlines the players you add with `/friend` and always shows their names. J hides everyone else. `blueprint` copies the building between two corners you point at (`/blueprint a`, `/blueprint b`), up to 64 blocks along each side, and shows it as a see-through plan on another spot (`/blueprint place`). Blocks you have built disappear from the plan and wrong ones turn red. `/blueprint clear` hides it. A plan of up to 5000 blocks is kept for the next time.
