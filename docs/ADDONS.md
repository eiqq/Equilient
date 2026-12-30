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

client.on("hud", function(g)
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

To remove an add-on, delete its folder or `.eqa` file. To remove its saved data too, delete `addons-data/<id>.json` and the folder `addons-data/<id>/`.

## The package

```
clock/                (or clock.eqa, a zip of the folder's contents)
  addon.json          required
  main.lua            runs first, optional in a resource pack
  other.lua           more scripts, also in subfolders; loaded with require
  pictures/*.png      pictures for tooltips and g:image
  textures/*.png      pictures for g:image
  resources/assets/   optional resource pack
  sounds/*.ogg        sounds for client.sound
```

Use lower-case file names without spaces. Limits: 256 add-ons per instance, 64 MB and 4096 files per add-on (unpacked), 256 KB for `addon.json`, 1 MB per `.lua` file, 16 MB and 2048 x 2048 pixels per picture, 4 MB, 10 minutes and 192 kHz per sound. Nothing from a package is ever written to disk.

### addon.json

| Field | Required | Meaning |
| --- | --- | --- |
| `api` | yes | A number from `1` to `10`. Use `10` for `window`, `options`, `crypto`, `bytes`, `world.ray`, `net.can_send`, `net.channels`, the event `turn` and every camera function other than `view`, `zoom` and `fov`. Use `9` for `picture` in `video.play`. Use `8` for `video`. Use `7` for `w:image`, `client.now`, `client.focused` and the event `focus`. Use `6` for faces in styled text (`player`). Use `5` for `tabs`, the events `tab` and `tab_chat`, and the argument of `join`. Use `4` for `resources`, styled text, `info.parts`, replacing whole chat lines, `item.*`, target numbers and sides, and the events `tooltip`, `item`, `attack`, `use`, `break`, `entities`, `block_entities`, `chunks` and `title`. Use `3` for `needs`, libraries in other add-ons, `share`, `client.command`, `particles`, `screen.hovered`, `screen.position`, `screen.cursor`, `screen.close`, `player.attack`, `key.reset`, game controls in `key.down`, `s:text`, `s:key`, copying in screen callbacks, the `leave` table and reconnect requests, and the events `press`, `slot`, `screen`, `closed`, `sound`, `send`. Each version can use the whole interface in this client. Use `2` for the second version's additions, including `client.open`, `client.text`, everything in `hud`, `chat` and `camera.zoom` or `camera.fov`, `player.vehicle`, `player.using`, `server.language`, `server.brand`, `key.name`, `g:face`, `file.open`, the events `"wheel"` and `"stop"`, and the second argument and the return value of `"chat"`. |
| `id` | yes | 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. Must differ from every other add-on of the instance and from the built-in ones. It names the saved settings and the saved data, so do not change it later. |
| `name` | yes | Shown in the launcher, in Controls, in the options and in front of error messages. |
| `description` | no | One sentence for the launcher's list. |
| `version`, `author` | no | Short texts shown in grey in the launcher's list. |
| `minecraft` | no | List of game versions the add-on is made for, for example `["26.4", "26.4.1"]`. In an instance of another version the add-on is refused. Without this field it runs on every version. |
| `needs` | no | Up to 16 different ids of add-ons to start before this one. A missing, invalid or switched-off dependency or a circle prevents loading. The launcher updates the reason as you switch add-ons on and off. |
| `resources` | no | `"top"` places this add-on's resources above packs chosen by the player. Leave out the field for the normal order. |
| `keys` | no | List of keys, at most 32. See below. |
| `settings` | no | List of settings, at most 64. See below. |

Every text (`name`, `description`, names of keys and settings, `help`, `unit`, `options`) is either a string or `{"en": "...", "ko": "..."}`. Korean instances and a Korean launcher show `ko`, everyone else `en`. If only one of the two is given, it is used for both.

A key:

```json
{"id": "toggle", "name": "Show or hide", "default": "h"}
```

`id` is what the script receives and passes to `key.down` (letters, digits, `_`). `default` is the name of a key as in the game's `key.keyboard.<name>`: `a` to `z`, `0` to `9`, `f1` to `f12`, `space`, `tab`, `left.shift`, `keypad.1`, `up`, and so on. Without `default` the key starts unbound. The player can change it in Controls.

Settings:

```json
{"type": "toggle", "id": "shadow", "name": "Shadow", "default": true, "help": "Draws the text with a shadow."}
{"type": "slider", "id": "size", "name": "Size", "min": 1, "max": 4, "step": 1, "default": 2, "unit": "x"}
{"type": "choice", "id": "corner", "name": "Corner", "options": ["Top left", "Top right"], "default": 1}
```

- `toggle`: `setting(id)` gives `true` or `false`.
- `slider`: whole numbers from `min` to `max` in steps of `step` (default 1), at most 1000 steps. `unit` is shown after the number. `setting(id)` gives the number.
- `choice`: 2 to 16 `options`. `setting(id)` and `default` are the number of the option, counted from 1.
- `help` (any type) is the tooltip.

Settings are saved in the instance's `options.txt` as `equilient.<addon id>.<setting id>`.

### A resource pack in the package

Put the root of the pack in `resources/`. For example, `crosshair` contains just `addon.json` and `resources/assets/minecraft/textures/gui/sprites/hud/crosshair.png`. A pack can also come with `main.lua`. Use the usual pack layout for models, item definitions, textures, sounds, languages, fonts, core shaders and post effects. `resources/pack.mcmeta` is optional. Pack filters and overlays work as in a pack the player chose.

From bottom to top the client reads the game's files, ordinary add-on packs, the player's packs, add-ons with `"resources": "top"`, then server packs. In each group of add-ons, later ids win for files that replace one another. Switching off the add-on in the launcher also takes its pack away. These packs have no separate switch in the resource pack screen. Press `F3+T` to read the files again, including files inside a `.eqa`. The size and file limits above include `resources/`. Use the launcher's red message to find a bad package, path or metadata file.

## The script

Scripts are Lua 5.4. `main.lua` runs once when the game has loaded (and again after `F3+T`). It registers functions with `client.on`; the client calls them later. Variables keep their values between calls until the next reload or until the game is closed.

Available from Lua itself: the basic functions (`pairs`, `ipairs`, `pcall`, `error`, `tostring`, `tonumber`, `type`, `select`, `setmetatable`, ...), `table`, `string`, `math`, `utf8`, `coroutine`. `print(...)` writes to the log. `require "sub.file"` runs `sub/file.lua` of the same add-on once and returns what it returned. `load(text)` compiles Lua source given as text.

Not available: `io`, `os`, `debug`, `package`, `dofile`, `loadfile`, `collectgarbage`, `string.dump`, and loading compiled (binary) Lua. `__gc` metamethods are never called (`__close` works).

Limits:

- One call from the client (one event) may run for 100 ms; loading `main.lua` may take 2 s. A script that runs longer is stopped, also in the middle of a long `string`, `table` or `coroutine` function.
- 64 MB of memory per add-on.
- An add-on that runs out of time or memory, or raises 10 errors, is switched off until the next reload (`F3+T`) or restart. A chat line says so. Errors you catch yourself with `pcall` do not count.

General rules of the functions below:

- A function returns `nil` where the answer is unknown: not in a world, empty slot, nothing targeted. Check before using the value.
- Texts may contain the game's `§` formatting codes (`§a` green, `§l` bold, `§r` reset, ...).
- Colours are numbers: `0xRRGGBB`, or `0xAARRGGBB` with transparency (`AA` from `01` almost invisible to `ff` solid). Values up to `0xffffff` are solid.
- World positions are block coordinates. HUD positions are GUI pixels from the top left corner; the size of the screen in these pixels is `g:size()`.
- Wrong arguments raise an error that names the argument.

### Events

`client.on(event, fn)` registers `fn` for an event. Several functions may be registered for the same event (at most 64).

| Event | Arguments | When |
| --- | --- | --- |
| `"join"` | `returning` | The player entered a world or server. Also once after a reload inside a world. `returning` is `true` when the player only came back to an open tab. See “Tabs” below. |
| `"leave"` | `info` | The player left, lost the connection or could not reconnect. Runs before `"stop"`. See “Leaving and reconnecting” below. |
| `"dimension"` | `name` | The dimension changed, for example to `"minecraft:the_nether"`. |
| `"tick"` | | 20 times per second while in a world. |
| `"hud"` | `g` | The HUD is drawn. See "Drawing". |
| `"world"` | `w` | The world is drawn. See "Drawing in the world". |
| `"chat"` | `text`, `info` | A chat or system message arrived. Handlers receive plain text and its styled parts. Lines written by add-ons are skipped. See "Chat" below for the return value. |
| `"title"` | `kind, text, info` | A title, subtitle, action bar, time change or clear. |
| `"tooltip"` | `stack, lines, info` | Change an item tooltip in place. |
| `"item"` | `g, stack, where` | Draw over an item icon. The result is recorded. |
| `"entities"`, `"block_entities"`, `"chunks"` | lists | Batched changes before `"tick"`. See "Changes in the world". |
| `"wheel"` | `amount` | The wheel turned while playing with no screen open. The amount can be fractional. Return `true` to use it and keep the hotbar still. |
| `"stop"` | | Save any remaining data here. Called on leaving a world, switching off, reloading or quitting. The usual time, memory and file limits apply. Joining again starts another session with the same script variables. |
| `"focus"` | `focused` | The player switched to another window (`false`) or came back (`true`). Only while in a world. Needs `"api": 7`. |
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
| `kind` | `"left"` for leaving on purpose, `"kicked"` for a disconnect sent by the server, `"lost"` for a broken connection, `"transfer"` for a move to another server, `"failed"` for an unsuccessful reconnect, `"tab"` when another tab came to the front and this one stays connected. |
| `reason` | The text shown to the player, in plain text. Empty when there is no message. |
| `address` | The server the player left. |
| `target` | Where a transfer goes, otherwise an empty string. |
| `attempt` | Zero when leaving a world. A failed reconnect gives 1, then 2 and so on until the player joins again. |

Return `{reconnect = seconds}` to offer another try after a kick, loss or failed attempt. Use 3 to 600 seconds. The longest wait requested by an enabled add-on wins. Return nothing to sit this one out. Each handler gets its own table. The client ignores requests after a voluntary exit, a transfer, a failed login, and the game's own messages for a ban, the whitelist, a name in use or a login elsewhere. Many servers write their own messages. Check `info.reason` for those, as the `reconnect` example does.

The disconnect screen counts down. The player can choose **Reconnect now** or **Cancel**. Escape, leaving the screen or using another menu action ends the countdown. Switching off removes that add-on's request. Reloading clears all requests. Only the same server and account can be used. There is no address argument. A failed attempt calls `"leave"` again before `"stop"` even without a world. The script keeps its variables between attempts.

### Tabs

The client can stay connected to several servers in one window, up to eight. One tab is in front. The others keep their connection, their world and their chat, without a picture or sound. An open chest, a death screen or a question from the server waits in its tab until the player comes back.

```lua
client.on("key", function(id, pressed)
  if id ~= "next" or not pressed then return end
  local all = tabs.list()
  for i, tab in ipairs(all) do
    if tab.front then return tabs.show(all[i % #all + 1].id) end
  end
end)

client.on("tab_chat", function(id, text, info)
  if info.sender and text:find(player.name(), 1, true) then client.sound("minecraft:entity.experience_orb.pickup") end
end)
```

| Function | What it does |
| --- | --- |
| `tabs.open(address)` | Connects to a server in a new tab and returns the number of the tab. Without an address the player picks one from the server list. Works only while handling a key or a click, like `file.open()`. The client shows an address to the player and asks before it is used for the first time. Players with more than one account choose which one to use. Returns `nil` when a tab cannot be opened now. |
| `tabs.list()` | The open tabs from left to right. Each has `id`, `name`, `address`, `state` (`"connecting"`, `"playing"` or `"lost"`), `front`, `unread` and, after a lost connection, `reason`. |
| `tabs.show(id)` | Brings a tab to the front. Returns `false` when there is no such tab. |
| `tabs.close(id)` | Leaves that server and removes the tab. Closing the front tab shows the one seen last. |

| Event | Arguments | When it runs |
| --- | --- | --- |
| `"tab"` | `tab` | A tab changed. `tab` has the fields of `tabs.list()` and `kind`: `"opened"`, `"playing"`, `"shown"`, `"lost"` or `"closed"`. A tab that loses its connection behind the screen stays in the list. One in front makes way for the disconnect screen. |
| `"tab_chat"` | `id`, `text`, `info` | A line of chat arrived in a tab behind the screen. `text` and `info` are the same as in `"chat"`. |

Everything else, such as `player`, `world`, `server`, `input`, `client.chat` and all other events, is about the tab in front. When the player changes tabs, a script gets `"leave"` with `kind == "tab"` and `"stop"` for the old one, then `"join"` for the new one. Check the argument before sending a command on joining, or it will be sent again on every change:

```lua
client.on("join", function(returning)
  if not returning then client.chat("/lobby") end
end)
```

The first call of any of these functions turns on the tab bar at the top of the window. It shows in play when there are two or more tabs, and also over chat, containers, the pause menu, the death screen, the disconnect screen and the server list. Click a tab to show it. Click its cross or press the wheel to close it. The plus opens the server list in a new tab.

### Before the game acts

The new events below work while in a world. The client asks add-ons in order of id, then their functions in registration order. Every handler gets a turn, even after a veto. One `false` wins. A change to a sound or a line of chat is what the next function receives. An error leaves that handler's decision out. Return nothing to leave things alone.

| Event | Arguments | What can change |
| --- | --- | --- |
| `"press"` | `id, pressed` | A control in play, with no screen open. The id is the one in Controls, for example `"key.attack"`, `"key.use"`, `"key.drop"`, `"key.hotbar.3"` or `"key.togglePerspective"`. Return `false` on a press to swallow the press, its repeats and its release. Escape and unbound buttons are private. Use `"key"` for your own bindings. |
| `"slot"` | `slot, button, action` | A player action in an open inventory or container, before the items change or a packet goes out. Return `false` to cancel. Slots start at 1 as in `screen.slots()`. A click outside gives `nil`. |
| `"turn"` | `yaw, pitch` | The player turns the view with the mouse. The arguments are the degrees to turn, after sensitivity. Return `false` to keep the player's head still. Runs up to once per frame, so keep it short. |
| `"screen"` | `info, s` | A game screen has been laid out, including a resize or reload. Add widgets now. On the first layout only, return `false` to refuse opening it. A refused server container is closed with the server too. |
| `"closed"` | `info` | The screen went away. Laying it out again and refusing the first layout do not count as closing it. |
| `"attack"` | `target, item` | Before a hit, swing or start of mining. Return `false` to cancel it. Holding the button on one block asks once. |
| `"use"` | `target, item, hand` | Called in the order the game tries `"main"` and `"off"`. Return `false` to skip this hand and let the game try the next. |
| `"break"` | `block` | After a local break. `block` holds `id, x, y, z` from before the change. This is a notification. |
| `"sound"` | `info` | A sound is starting. `info` holds `id, category, x, y, z, volume, pitch, relative`. Loops get one call. Return `false` to skip the sound and subtitle, or a table such as `{volume = 0.3, pitch = 1, id = "minecraft:block.note_block.pling"}`. Each field is optional. Volume ranges from 0 to 1024 and pitch from 0.5 to 2. |
| `"send"` | `text, command` | The player sends chat. A command has `command == true` and comes without its leading slash. Return `false` to cancel, or a replacement string. The same character filter, length, permissions and signing apply. A command stays a command. |

The slot actions are `"click"`, `"shift"`, `"clone"`, `"drag"`, `"collect"`, `"drop"` and `"swap"`. Mouse buttons are 1 left, 2 middle and 3 right. Drop uses 0 for one and 1 for the stack. Swap gives the hotbar number 1 to 9, or 0 for the offhand. A drag checks the destinations before it sends anything.

Calls to `input`, `screen.click`, `client.sound`, `client.chat` and `particle` skip their corresponding filters. A sign-in command skips add-ons altogether. The client checks the first word, ignoring case and any namespace. The reserved names are `login l log register reg changepassword changepass cp unregister unreg auth authme 2fa totp email recovery captcha pin premium password`.

In `"attack"` and `"use"`, `target` is like `player.target()` or `nil` for air. `item` is the stack in that hand or `nil` for an empty hand. These checks run before the action is predicted or sent. Actions from `input` skip all three events.

### Adding to game screens

`info.name` is one of `inventory`, `creative`, `container`, `chat`, `sign`, `book`, `block` (block editors), `dialog`, `advancements`, `statistics`, `social`, `options`, `pause`, `death`, `disconnect`, `loading`, `confirm`, `message`, `credits`, `conduct`, `demo` or `restrictions`. `info.type` gives the menu id, for example `"minecraft:generic_9x3"`. `info.title` gives its public heading. Both are empty strings when unavailable. A panel can also give its rectangle in `info.x, info.y, info.w, info.h`.

Use the eight widget methods and `widget:set` from “Screens” below. Use `s:draw(function(g, mouseX, mouseY) ... end)` for a drawing each frame above the game screen and below your widgets. Only your widgets take clicks. Click a field to type in it. Escape goes to the game except while the player is choosing a binding. The contents of game fields stay private. The next layout replaces your widgets and drawing functions. You cannot call `s:close()` or `s:layout()` on a game screen. Use `screen.close()` from a button to close a menu that the player could dismiss.

The pause menu, death, loading, disconnecting, confirmations, required dialogs and other screens needed to leave or keep the connection ignore vetoes. On these screens the left margin is available for drawing and controls. Screens dealing with addresses, accounts or passwords are private.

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
             client.message(tostring(n) .. " items")
           end}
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
    client.message("Hello, " .. (words[1] or "everyone") .. "!")
  end
})
```

| Function or field | What it does |
| --- | --- |
| `client.command(name, options)` | Registers or replaces a local command. Use up to 64 names per add-on, each 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. The sign-in names above are reserved. Pass `nil` for the options to remove a command. |
| `help`, `usage` | Optional styled tooltip and hint after the name, up to 1024 bytes each. |
| `run(words, text)` | Required. Gets the words after the name, starting at 1, and that whole part as one string. An error puts a red line in chat. |
| `complete(words, i)` | Optional. Gets the words up to the cursor and the number of the word being completed. Runs when the text or cursor changes. Return a list of up to 100 strings of up to 64 characters. Tab uses the same popup as server commands. |

With add-on id `hello`, the command is always available as `/hello:greet`. The short name wins over the server. If the client or an earlier registration owns it, the log tells you to use the long name. Typed commands go into history and stay local. `client.chat("/greet")` also runs the command. A server's clickable `run_command` cannot run it.

### Libraries and shared functions

A library is an ordinary add-on. Here are all three files of one.

`labels/addon.json`
```json
{"api": 3, "id": "labels", "name": "Labels"}
```

`labels/main.lua`
```lua
share.offer("count", function(items) return #items end)
```

`labels/sub/file.lua`
```lua
return function(n) return tostring(n) .. " slots" end
```

A second add-on can use both. Put `{"api":3,"id":"bag","name":"Bag","needs":["labels"]}` in its `addon.json` and this in its `main.lua`.

```lua
local label = require "labels:sub.file"
client.on("screen", function(info)
  if info.name == "inventory" then
    client.message(label(share.call("labels", "count", screen.slots())))
  end
end)
```

| Function | Result | What it does |
| --- | --- | --- |
| `require "id:sub.file"` | module | Loads `sub/file.lua` from an enabled add-on once in the caller's state. Code uses the caller's storage, permissions and limits. An unprefixed `require` in that file looks in the library. |
| `share.offer(name, fn)` | | Makes a function in your state available to other add-ons. Pass `nil` to withdraw it. Up to 64 functions, with names of 1 to 64 letters, digits, underscores, dots or hyphens. |
| `share.call(id, name, ...)` | results or nil | Calls the offered function. A missing add-on or function gives `nil`. Arguments and results are copies. Use nil, booleans, finite numbers, strings and tables as for `json.encode`. Up to 1024 values and 4 MB in each direction. Errors and time count for the caller. Calls in a circle, into a stopping add-on or more than 12 levels deep raise an error. |

### client

| Function | Result | What it does |
| --- | --- | --- |
| `client.on(event, fn)` | | See above. |
| `client.open{...}` | screen or nil | Opens a screen of this add-on. See "Screens". |
| `client.text(key, ...)` | string | Looks up game or resource pack text in the player's language. For example, `client.text("chat.type.text", "Steve", "Hi")` gives `"<Steve> Hi"` in English. Up to 32 arguments, each a styled text, a number or a boolean. The result is plain text. |
| `client.message(text)` | | Adds a line to the chat that only this player sees. It is not sent to the server. |
| `client.chat(text)` | boolean | Queues a message or, with a leading `/`, a command. The chat screen's character filter, 256 UTF-16 unit limit, permissions and signing apply. Leaves the draft and history alone. Up to 20 calls per second, 4096 input bytes each. `true` means queued. Chat settings can still prevent sending. |
| `client.picture(w, h)` | picture | Makes a transparent picture to draw on the HUD. See "Pictures". |
| `client.actionbar(text)` | | Shows text above the hotbar for a moment. |
| `client.title(title, subtitle, fadeIn, stay, fadeOut)` | | Shows a title in the middle of the screen. `subtitle` is optional. Times are in ticks, default 10, 70, 20. |
| `client.sound(name, volume, pitch)` | | Plays a sound of the game (`"minecraft:block.note_block.pling"`) or of the add-on (`"sounds/ding.ogg"`). `volume` 0 to 1, `pitch` 0.5 to 2, both default 1. At most 16 sounds per second. |
| `client.screen()` | boolean | `true` while chat, an inventory or a menu is open. |
| `client.time()` | integer | Milliseconds from a steady clock. Only differences between two calls mean something. |
| `client.now()` | number | Seconds since 1970, with milliseconds after the point. Use it to compare with a time sent by the server. Needs `"api": 7`. |
| `client.focused()` | boolean | `true` while the game window is in front. Needs `"api": 7`. |
| `client.date(format)` | string | The local date and time. `format` uses `%Y %y %m %d %H %I %M %S %p %a %A %b %B %j %U %w %W %%`; default `"%Y-%m-%d %H:%M:%S"`. |
| `client.fps()` | integer | Frames drawn in the last second. |
| `client.language()` | string | The game's language, for example `"en_us"` or `"ko_kr"`. |
| `client.version()` | string, string | The version of Equilient and of Minecraft, for example `"0.1.0"`, `"26.4.1"`. |
| `client.copy(text)` | | Puts text on the clipboard. Use it inside the add-on's `key` event, a player `click` or `key` in its own screen, or a widget callback triggered by a click or key, including buttons and list rows on game screens. Other calls raise an error. There is no function to read the clipboard. |
| `client.log(...)` | | Same as `print`. |

### Items and tooltips

An item table has `id`, `name`, `count` and, for items that wear out, `damage` and `maxDamage`. Keep the table you received to read its components later. A string such as `"minecraft:apple"` gives the default stack.

| Function | Result | What it does |
| --- | --- | --- |
| `item.component(stack, id)` | value or nil | Reads one component, including defaults, changes and removals. Values are strings, numbers, booleans and tables. Text components give plain text. For example, `item.component("apple", "minecraft:food").nutrition` is 4. |
| `item.components(stack)` | list | Names of the components on this stack. |
| `item.tagged(stack, id)` | boolean | Tests the server's item tags, for example `item.tagged(stack, "minecraft:swords")`. |
| `item.redraw()` | | Drops this add-on's recorded item drawings. Use it when a setting or another value used by the drawing changes. |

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
  if stack.maxDamage then
    table.insert(lines, {bar = 1 - stack.damage / stack.maxDamage})
  end
end)
```

`client.on("item", function(g, stack, where) ... end)` draws after the count and durability bar. `where` is `"hotbar"` (including the offhand), `"slot"` or `"cursor"`. The top left of the 16 by 16 icon is (0, 0). Drawing is clipped to four extra pixels on each side. There are 64 drawing calls and 1024 bytes of text per recording. The game replays the result for the same stack and place until it changes, you call `item.redraw()` or the script reloads. It keeps up to 512 recordings per add-on, discarding the oldest first. `g:smooth()` does not request new item drawings.

### player

Outside a world, player queries return `nil`. The actions `player.select` and `player.look` return `false`.

| Function | Result | Meaning |
| --- | --- | --- |
| `player.name()` | string | The player's name. |
| `player.pos()` | x, y, z | Position of the feet. |
| `player.rotation()` | yaw, pitch | `yaw` from -180 to 180: 0 south, 90 west, 180 north, -90 east. `pitch` from -90 (up) to 90 (down). |
| `player.velocity()` | x, y, z | Movement in the last tick, in blocks per tick. |
| `player.health()` | health, max, absorption | 20 is ten hearts. |
| `player.vehicle()` | table or nil | What the player rides, with `number`, `id`, `name`, `health`, `maxHealth`, `jump` and `canJump`. The jump charge goes from 0 to 1. A vehicle without hearts has zero health. On foot this gives `nil`. |
| `player.attack()` | charge, ticks | The crosshair attack charge from 0 to 1 and the time in ticks for a full charge at the current server-set attack speed. Gives `nil` outside play, while dead or spectating, or without a usable attack speed. |
| `player.using()` | item, ticks | The item in use, in the same form as `player.item`, and how many ticks it has been in use. Gives `nil` with nothing in use. |
| `player.food()` | food, saturation | `food` from 0 to 20. |
| `player.xp()` | level, progress | `progress` from 0 to 1 towards the next level. |
| `player.armor()` | integer | Armor points, 0 to 20. |
| `player.air()` | air, max | In ticks; equal when not under water. |
| `player.gamemode()` | string | `"survival"`, `"creative"`, `"adventure"` or `"spectator"`. |
| `player.sneaking()`, `player.sprinting()`, `player.grounded()` | boolean | |
| `player.selected()` | 1..9 | The selected hotbar slot. |
| `player.select(slot)` | boolean | Presses the hotbar key for slot 1 to 9. The game handles the key on its next pass through the controls. |
| `player.look(yaw, pitch)` | boolean | Turns to these angles in degrees, using the same controls as the mouse. Yaw wraps around and must be between -1000000 and 1000000. Pitch must be between -90 and 90. |
| `player.item(slot)` | table or nil | The item in a slot: `{id = "minecraft:diamond_sword", name = "Diamond Sword", count = 1, damage = 5, maxDamage = 1561}`. `damage` and `maxDamage` exist only for items that wear out; the uses left are `maxDamage - damage`. `slot` is `"mainhand"`, `"offhand"`, `"head"`, `"chest"`, `"legs"`, `"feet"` or a number from 1 to 36 (1 to 9 is the hotbar). `nil` for an empty slot. |
| `player.effects()` | list | `{{id = "minecraft:speed", duration = 600, beneficial = true}, ...}`. `duration` in ticks, -1 for no end. |
| `player.target()` | table or nil | A block has `type = "block"`, `id`, `x, y, z` and `side` (`"down"`, `"up"`, `"north"`, `"south"`, `"west"` or `"east"`). An entity has `type = "entity"`, `id`, `name`, `number` and `named` (a custom name). Air gives `nil`. |

### world and server

| Function | Result | Meaning |
| --- | --- | --- |
| `world.time()` | time, day | Time of day from 0 to 23999 (0 is sunrise, 6000 noon, 18000 midnight) and the number of the day. |
| `world.weather()` | string | `"clear"`, `"rain"` or `"thunder"`. |
| `world.dimension()` | string | For example `"minecraft:overworld"`. |
| `world.biome(x, y, z)` | string | The biome, for example `"minecraft:plains"`. Leave out all three numbers to use the player's position. |
| `world.block(x, y, z)` | string | The block id, for example `"minecraft:oak_log"`. Air in a loaded chunk is a block too. |
| `world.state(x, y, z)` | table | The block's properties as strings, for example `{axis = "y"}` or `{waterlogged = "false", ...}`. A stone has an empty table. |
| `world.top(x, z)` | y, id | The highest block other than air, using the surface heightmap. An empty column gives `nil`. |
| `world.color(x, y, z)` | integer | The colour from above as `0xRRGGBB`. Uses the top texture and terrain biome colours, including water. Air gives `nil`. |
| `world.light(x, y, z)` | block, sky | Block light and sky light, each 0 to 15. |
| `world.scan(x1, y1, z1, x2, y2, z2, ids, limit)` | list | Matching blocks such as `{x = 1, y = 64, z = -3, id = "minecraft:chest"}`. Both corners are included, in either order. Up to 128 blocks along each axis, 1 to 64 full ids and 1 to 4096 results (default 4096). Unloaded sections and unknown ids are skipped. |
| `world.entities()` | list | All entities the client knows except this player. Each entry has `number`, `id`, `name`, `x`, `y`, `z`, `yaw`, `pitch`, `invisible`, `sneaking` and, for living entities, `health`. |
| `world.entity(number)` | table or nil | One of those entities, with `maxHealth` when known and `mainhand`, `offhand`, `head`, `chest`, `legs`, `feet` and other equipment slots when occupied. Each item has the same fields as `player.item`. The number is only good while that entity is present. |
| `world.ray(x, y, z, dx, dy, dz, distance, options)` | target, x, y, z | The first block along a line from a point in a direction, up to 256 blocks away, and the exact point where the line stops. `target` is like `player.target()` or `nil`. `options` can hold `fluids = true` to stop at water and lava, and `collision = true` to test the shape you bump into instead of the one you point at. Entities do not stop it. |
| `server.address()` | string | The address the player connected to, as typed. |
| `server.language(code)` | | Changes the language reported to the server, for example `"ko_kr"`. Use up to 16 ASCII letters, digits, underscores or hyphens. Start with a letter and end with a letter or digit. A change in a world is sent at once, with up to 16 calls per second. The screen language stays the same. Pass `nil` to give it back. |
| `server.brand(text)` | | Sets the brand sent on the next connection. Use 1 to 64 printable characters or `nil` to give it back. F3 shows what was sent on the current connection. |
| `server.ping()` | integer | The player's own latency in milliseconds, as the server reports it. |
| `server.players()` | list | The players in the tab list: `{{name = "Steve", ping = 42}, ...}`. |

Block coordinates round down. For example, -0.2 is in block -1. Single-block queries give `nil` in an unloaded chunk or outside the dimension's height. Numbers must be finite, with coordinates between -32000000 and 32000000. A scan visits only loaded sections and skips whole palettes with no matching block. The result order does not indicate distance.

The last add-on to set a language or brand wins. Giving it back restores the previous choice or the client's own value. An add-on can set these in `main.lua` before the first connection.

### Changes in the world

Each of these events runs at most once per tick, when there is news. Each list has at most 4096 entries. The rest follow on later ticks. Each pending list holds up to 65536 entries. These events include what is already loaded after joining, changing dimension or reloading the script.

| Event | Arguments | Entries |
| --- | --- | --- |
| `"entities"` | `added, removed` | Additions have the fields of `world.entities()`. Removals have `number, id, name, x, y, z` from the last sighting. The player is excluded. |
| `"block_entities"` | `added, removed` | `{id, x, y, z}` for a chest, sign, spawner or other block entity. The id is the block entity type. |
| `"chunks"` | `loaded, unloaded, changed` | `{x, z}` in chunk coordinates. A loaded chunk appears once in `changed` when the server or the player changes blocks in it. |

A chunk starts at `x * 16, z * 16` in block coordinates. The `minimap` example uses these events to update the parts of the picture in view.

### Styled text

Where you write a message, title, item tooltip, label, widget hint or drawing, you can give a string or a list of parts. Editable field contents become plain text. Use plain strings for data such as outgoing chat, command names, ids and file names.

```lua
client.message({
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

`client.on("title", function(kind, text, info) ... end)` receives `"title"`, `"subtitle"`, `"actionbar"`, `"times"` or `"clear"`. Return `false` to hide the change, including a clear. For the first three, `text` is plain and `info.parts` has the styled parts. Return styled text to replace it. For the other two `text` is `nil`. On `"times"`, read `info.fadeIn`, `info.stay` and `info.fadeOut` and return any of them in a table, for example `{stay = 80}`. Each time is 0 to 1200 ticks. Later handlers see replacements. Titles sent with `client.title` and `client.actionbar` skip the event.

### Chat

The normal signing rules also apply to messages and commands submitted or changed by an add-on. `chat.sign(false)` stops signing from the next connection on.

The second argument of a `"chat"` handler is a table. Only the fields the client knows are present.

| Field | Meaning |
| --- | --- |
| `kind` | `"player"`, `"system"` or `"disguised"`. |
| `sender`, `uuid` | The sender's name and UUID when available. |
| `trust` | `"secure"`, `"modified"` or `"not_secure"` for player chat. |
| `overlay` | `true` for a message shown above the hotbar. |
| `parts` | The line split into styled parts with displayed text, colors and supported actions. The client omits sign-in commands, file links, insertions, page changes, entity hovers, dialogs and custom server actions. |

Return `false` to hide a message or `{before = "[", after = "]"}` to add text around it. Return `{text = {{text = "Changed", bold = true}}}` to replace it. All three fields take styled text. Each end can use 1024 bytes and a replacement 4096 bytes, with 8192 bytes of edits per message. The next handler sees the replaced body and its parts. The ends are added after the handlers finish. An untouched body keeps the game's hover and click actions. Hiding wins. Edited secure player chat gets the game's modified mark with the original in its tooltip. Logging and messages to the server are unchanged.

| Function | Result | What it does |
| --- | --- | --- |
| `chat.limit(n)` | | Keeps 100 to 16384 chat lines. |
| `chat.sent_limit(n)` | | Remembers 100 to 1000 sent messages for the up and down keys. |
| `chat.sign(on)` | | With `false`, the client does not announce a chat key and sends messages and commands unsigned, from the next connection on. A connection that has announced its key keeps signing. `true` or `nil` gives signing back. One add-on asking for unsigned chat is enough. Servers with `enforce-secure-profile=true` refuse unsigned messages, and signed chat is what lets players report messages, so tell the people who use your add-on. |

The largest request wins, including the player's setting. Pass `nil` to withdraw a request. Raising the limit cannot bring back discarded lines.

### Input and screens

| Function | Result | What it does |
| --- | --- | --- |
| `input.hold(key, on)` | boolean | Holds or releases `"forward"`, `"back"`, `"left"`, `"right"`, `"jump"`, `"sneak"`, `"sprint"`, `"attack"` or `"use"`. Holds end when a screen opens, on reload, on leaving the server and when the add-on stops. Releasing a key leaves the player's own press and other add-ons' holds alone. |
| `input.press(key)` | boolean | Presses one of those keys once. Also accepts `"drop"`, `"swap"`, `"pick"`, `"inventory"` and hotbar numbers `1` to `9`. A movement key lasts for one movement update. |
| `screen.title()` | string or nil | The displayed heading of a container or a titled game screen while in a world. Gives `nil` with no screen or no public heading. |
| `screen.close()` | boolean | Tries Escape on the current game menu or container, including its usual packets. Gives `true` if the screen changed or closed. Gives `false` for the pause menu, death screen, private or protected screens, required dialogs, choosing a key, add-on screens and calls during layout, drawing, filtering or closing. |
| `screen.slots()` | list or nil | The open container's slots in menu order, including the player slots it shows. Each is an item like `player.item` or `false` for empty. Gives `nil` outside a container. |
| `screen.hovered()` | slot or nil | The slot under the mouse, numbered as in `screen.slots()`. |
| `screen.position(slot)` | x, y, playerSlot or nil | Top left of a visible slot. The third result is its player inventory number when applicable, 1 to 9 hotbar, 10 to 36 backpack, 37 to 40 boots through helmet, 41 offhand. |
| `screen.cursor()` | item or nil | The stack on the cursor in a container. |
| `screen.click(slot, button, shift)` | boolean | Presses and releases the mouse at the centre of a slot. Slot numbers start at 1, as in `screen.slots()`. Use `"left"` (default) or `"right"`, also accepted as 1 or 3. Set `shift` to `true` for a shift-click. A missing or covered slot gives `false`. |

Movement, hotbar keys and turning work while playing with no screen open. Up to 16 key presses, new holds and slot clicks together per tick. A return value of `false` means the action could not be taken. Use `key.down` for the add-on's own controls.

### Screens

Use `client.open{...}` in a world. It gives you a screen, or `nil` if another screen is in the way. You can replace your own screen. A local command typed in normal chat can replace the chat screen too. After Escape closes an add-on screen or inventory, automatic opening and `input.press("inventory")` wait for another key press in play. The game keeps running behind the screen. Changes of screen and requests to lay out again take effect after the callback returns.

Here is a complete `main.lua` for an add-on with a key called `"notes"` in `addon.json`.

```lua
local note = ""
client.on("key", function(id, pressed)
  if id ~= "notes" or not pressed then return end
  client.open{
    title = "Notes",
    layout = function(s, w, h)
      s:field{x = w//2 - 100, y = 40, w = 200, text = note,
              hint = "Write here", on = function(text) note = text end}
      s:button{x = w//2 - 50, y = h - 30, text = client.text("gui.done"),
               on = function() s:close() end}
    end
  }
end)
```

| Field of `client.open` | What it does |
| --- | --- |
| `title`, `background` | Optional heading and the game's menu background. Use `background = false` to leave the world visible without the menu background. |
| `layout = function(s, w, h)` | Make widgets here. Called when opening and when window size or GUI scale changes. `w` and `h` are in GUI pixels. Old widgets are gone. Keep the values you need in variables. |
| `draw = function(g, mouseX, mouseY)` | Draws each frame over the background and under the widgets. See "Drawing". |
| `over = function(g, mouseX, mouseY)` | Draws on top of the widgets. |
| `click`, `release` | Functions taking `x, y, button`. Left is 1, middle 2 and right 3. |
| `drag`, `scroll` | Functions taking `x, y, button, dx, dy` and `x, y, amount` respectively. |
| `key = function(name, pressed)` | Handles keys left over by the widgets. The name is a key such as `"a"`. Focused text fields keep their keys. |
| `close = function()` | Runs once when closed, including by Escape, another screen, leaving the world or a script error. Opening from inside `close` returns `nil`. |

Call `s:close()` to close or `s:layout()` to rebuild the widgets. The mouse callbacks above receive events left over by the widgets. Use Tab to move between widgets. Text fields accept the game's usual text input, including Korean, and pasting.

Each call below gives you a widget. Use `x`, `y`, `w`, `h` for its rectangle (default 0, 0, 100, 20), `text` for a label or field contents and `tooltip` for a hint on hover. `active` and `visible` default to `true`. The callbacks are optional.

| Widget | Other fields |
| --- | --- |
| `s:button{...}` | `on = function()` |
| `s:field{...}` | `hint`, `max` (1 to 4096, default 256), `on = function(text)` |
| `s:text{...}` | Multi-line editor with scrolling, selection, Korean input and the usual clipboard keys. Takes `text`, `hint`, `max` (1 to 16384 UTF-16 units, default 4096), optional `lines` (1 to 1024 wrapped lines) and `on = function(text)`. Default size 100 by 60, minimum 16 by 17. |
| `s:key{...}` | `key = "toggle"` names a key from your own `addon.json`. Shows its button and conflicts as in Controls. Click and press a key or mouse button, or use Escape to unbind. The choice is saved in Controls. `on = function(name)` receives a name such as `"k"`, `"mouse.left"` or `"unknown"` for unbound. |
| `s:toggle{...}` | `value` (boolean), `on = function(value)` |
| `s:choice{...}` | `options = {"A", "B"}` (2 to 128 strings), `value` (index starting at 1), `on = function(index)` |
| `s:slider{...}` | `min`, `max`, `step`, `value`, `unit`, `on = function(value)`. The default range is 0 to 100 in steps of 1. |
| `s:list{...}` | `row` (height in pixels, 4 to 1024), `count` (up to 1000000), `draw = function(g, i, x, y, w, h, hovered)`, `on = function(i, button)`. Only visible rows are drawn. Row numbers start at 1. |

Change a widget with `widget:set{text = "Saved", active = false}`. You can change `text`, `value`, `tooltip`, `active` and `visible` as applicable. A key button gets its label from Controls. For lists you can also set `count`, `scroll` in pixels and `selected` (0 clears the selection). Updating values this way does not call `on`. A widget is valid until the next layout or close.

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

### Bytes

Plugin messages are strings of bytes. These functions read and write them the way Minecraft and Java do.

| Function | Result | Meaning |
| --- | --- | --- |
| `bytes.pack(types, ...)` | string | Writes values one after another. `types` is a list of words separated by spaces. |
| `bytes.unpack(types, data, start)` | values, next | Reads them back. Positions count from 1, as in `string.sub`. The last result is the position after what was read, which can be the next `start`. Raises an error when the data ends too early. |
| `bytes.compress(data, kind)` | string | Compresses with `"zlib"` (default), `"gzip"` or `"raw"` deflate. |
| `bytes.decompress(data, kind, limit)` | string or nil | The reverse. `nil` when the data is damaged or larger than `limit` bytes, by default 1 MB and at most 16 MB. |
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
  client.message(title .. " at " .. x .. " " .. y .. " " .. z)
  net.send("myserver:quest", bytes.pack("varint bool", id, true))
end)
```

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
| `particles.hide(id, on)` | | Hide new particles of this type. Use a Minecraft id such as `"minecraft:smoke"` or `"*"` for all. Any add-on hiding one wins. |
| `particles.scale(id, factor)` | | Multiply the stored size of new particles by 0.1 to 4. All matching factors multiply, including `"*"`. The combined factor stays between 0.000001 and 1000000. Effects that draw at a fixed size can ignore the stored size. Both kinds of rule last until changed, stopped or reloaded. Pass `nil` to withdraw one. Up to 1024 ids per add-on. |
| `particle(name, x, y, z, vx, vy, vz)` | | Shows one particle at a position with a velocity (default 0). Only simple particles work, for example `"minecraft:flame"`, `"minecraft:heart"`, `"minecraft:happy_villager"`; ones that need extra data (dust colours, block particles) do nothing. At most 256 per tick. |
| `setting(id)` | boolean or number | The value of one of the add-on's settings: boolean for a toggle, number for a slider, number of the option (from 1) for a choice. |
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
| `camera.place(x, y, z, yaw, pitch, roll)` | | Takes the camera off the player and puts it there. Without `yaw` and `pitch` it keeps looking the same way. `roll` is optional, from -180 to 180. `camera.place(nil)` puts it back. |
| `camera.turn(yaw, pitch)` | | Turns a placed camera by these degrees at once. Made for the `"turn"` event. |
| `camera.follow(number)` | boolean | Looks through the eyes of an entity from `world.entities()`. `false` when it is not there. `camera.follow(nil)` puts the camera back. |
| `camera.placed()` | boolean | `true` while this add-on has the camera off the player. Death, a change of dimension and the loss of a followed entity end that. |
| `camera.pos()` | x, y, z, yaw, pitch | Where the camera is now, in every view. |
| `camera.show(part, on)` | | Hides or shows `"hand"`, `"outline"` (the lines around the block you point at), `"clouds"`, `"weather"` (falling rain and snow) or `"sky"`. |
| `camera.outline(color, width)` | | The colour of those lines, `0xRRGGBB` or `0xAARRGGBB`, and a factor for their width from 0.1 to 16. `camera.outline(nil)` gives them back. |

`camera.zoom`, `camera.fov`, `camera.light` and `camera.fog` take `time` in seconds from 0 to 60 and `ease`, `"smooth"` or `"linear"`, in `options`. The client handles each frame. With `sensitivity = true`, zooming in divides mouse movement by the zoom. Use `false` for no change or a number from 0.001 to 10 as a multiplier.

While the camera is away, the player's body is visible, and the hand and the crosshair are not. The server is told nothing: the player stands where they stood, still walks with the movement keys, and `player.target()` is what the player points at. Place the camera on every `"tick"` for a smooth flight; the client fills in the frames between. From a `"hud"` or `"world"` handler it goes there at once. Death and a change of dimension put it back.

All of this ends on leaving the world or stopping the add-on. Between add-ons, the zooms, fields of view and fog factors multiply, the brightest light wins, one add-on is enough to hide a part, and the camera is where the last call put it. Zoom also combines with the built-in zoom and a spyglass.

This add-on flies the camera around while the player stands still. It needs a key with the id `fly`.

```lua
local flying = false
local moves = {["key.forward"] = true, ["key.back"] = true, ["key.left"] = true, ["key.right"] = true, ["key.jump"] = true, ["key.sneak"] = true}

client.on("key", function(id, pressed)
  if id ~= "fly" or not pressed then return end
  flying = not flying
  if flying then camera.place(camera.pos()) else camera.place(nil) end
end)

client.on("press", function(id) if flying and moves[id] then return false end end)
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
| `window.start(name)` | | The mode the game opens in from now on, whatever it was closed in. It counts while this add-on is switched on. `nil` takes it back. |
| `window.monitors()` | list | The monitors, each with `id`, `name`, `width`, `height` and `rate`. `current` is `true` for the one the window is on. |
| `window.monitor(id)` | boolean | The monitor to use for full screen. The choice is saved. `false` when there is no such monitor. `nil` goes back to the one the window is on, which is also used while the chosen one is unplugged. |
| `window.monitor()` | string or nil | The id chosen before. |
| `window.grab(on)` | | Keeps the mouse on this monitor in borderless full screen too. Exclusive full screen always does. |
| `window.minimize(on)` | | Whether exclusive full screen is minimized when the player switches to another window. `nil` leaves it to the game. |
| `window.title(text)` | | The title of the window. `nil` gives it back. |
| `window.size()` | width, height | The inside of the window in pixels. |
| `window.flash()` | | Flashes the game in the taskbar until the player comes back. Does nothing while the window is in front. |

`window.mode(name)` and `window.monitor(id)` need the player to have asked for it: call them while handling a key, a click in your own screen or your own command. The window changes with the next frame. `grab`, `minimize` and `title` last until the add-on stops or is loaded again. When add-ons disagree, `true` wins.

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

Each add-on has its own folder `addons-data/<id>/` inside the instance. Paths are relative to that folder. Use lower-case letters, digits, underscores, hyphens and dots, with `/` between names. No empty names, `.`, `..`, consecutive dots, final dots, device names such as `nul.txt`, or links. Use up to eight names of 64 characters each and 200 characters for the whole path.

| Function | Result | What it does |
| --- | --- | --- |
| `file.read(path)` | string or nil | Reads up to 16 MB in one call. Missing files give `nil`. Strings can contain zero bytes. |
| `file.write(path, text)` | true | Replaces a file. Creates missing folders. |
| `file.append(path, text)` | true | Adds to the end, creating the file if needed. |
| `file.list(path)` | list or nil | Lists the names immediately inside a folder in sorted order. Folder names end in `/`. Use `file.list("")` for the top folder. A missing subfolder gives `nil`. |
| `file.remove(path)` | boolean | Removes one file or empty folder. Returns `false` if it was missing. |
| `file.open()` | boolean | Opens this add-on's storage folder in Explorer. Only from a `"key"` handler or a mouse click in this add-on's own screen. A second request within a second returns `false`. Takes no path. |

Names given to `file.write` and `file.append` end in `.txt`, `.log`, `.csv`, `.tsv`, `.json`, `.jsonl`, `.md`, `.yml`, `.yaml`, `.toml`, `.cfg`, `.conf`, `.properties`, `.dat`, `.bin` or `.nbt`, or have no ending. Programs, shortcuts and the like cannot be written. Files the player puts into the folder can be read whatever they are called.

The folder holds up to 64 MB and 1024 entries, including subfolders. Together, writes and appends can add or replace up to 1 MB per second. At most 16 changes per second including removals. Invalid paths, access errors and exceeding a limit raise errors. Use `pcall` to handle them. The `save` table is separate.

### Parts of the HUD

| Function | Result | What it does |
| --- | --- | --- |
| `hud.move(name, dx, dy)` | | Sets this add-on's offset from the usual position, in whole GUI pixels from -100000 to 100000. Right and down are positive. |
| `hud.scale(name, factor)` | | Scales from the top left of the part. Use 0.05 to 16, or 1 to restore the size. |
| `hud.show(name, on)` | | `false` hides a part. `true` lets it appear and can keep food or experience visible while riding. The game still needs something to draw. |
| `hud.box(name)` | x, y, w, h or nil | The last drawn rectangle after moving and scaling. Gives `nil` while hidden or before the client has measured it. Ask once to start tracking. |
| `hud.replace(name, fn)` | | Uses `fn(g, x, y, w, h)` at that place in the drawing order. The rectangle includes moves and scaling. Draw in screen coordinates. Pass `nil` to give the part back. |

| Area | Names |
| --- | --- |
| Items and aiming | `hotbar`, `offhand`, `held_item`, `crosshair`, `attack` |
| Health and bars | `health`, `armor`, `food`, `air`, `mount`, `experience`, `level`, `jump`, `locator` |
| Information | `effects`, `bosses`, `scoreboard`, `chat`, `title`, `actionbar`, `tab_list`, `subtitles` |
| Camera and spectator | `vignette`, `scope`, `equipment`, `frozen`, `portal`, `nausea`, `sleep`, `spectator`, `spectator_label` |

Each change lasts until you change it again or the script ends or reloads. Offsets from different add-ons add up and scales multiply. A hide by any add-on wins. The latest replacement wins until withdrawn. Chat clicks follow the moved and scaled chat. Hiding or replacing it also turns off its original click areas. Replacements use the same tick and `g:smooth()` rules as `"hud"`.

### Drawing

A `hud` handler receives `g` and draws with it. It runs together with the chat layer, so what it draws is on top of the hotbar and below open screens. It does not run while the HUD is hidden with F1. HUD replacements, screens and list rows also get `g`. Use it only during the drawing callback.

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
| `g:push()`, `g:pop()` | | Remember and restore the transformation set by the next three. |
| `g:move(x, y)` | | Shifts everything drawn afterwards. |
| `g:scale(x, y)` | | Scales everything drawn afterwards; `y` defaults to `x`. |
| `g:rotate(degrees)` | | Rotates everything drawn afterwards around the current origin. |
| `g:clip(x, y, w, h)`, `g:unclip()` | | Draw only inside a rectangle, and end that. |
| `g:smooth()` | | Redraw every frame instead of every tick. |

`g:push` and `g:clip` that are still open when the handler returns are closed for you, and moving or scaling never affects other add-ons or the game. At most 4096 drawing calls per frame, 65536 characters of text per frame, `g:push` 8 deep, and 32 million pixels of `g:sprite` area per frame.

### Pictures

Make the picture once with `local p = client.picture(128, 128)`. Change pixels in a `tick` handler and draw it with `g:image(p, 4, 4, 128, 128)` in a `hud` handler. The client uploads the picture on first use in a scene and then only when it has changed, at most once per tick.

| Function | Result | What it does |
| --- | --- | --- |
| `client.picture(w, h)` | picture | Each side is 1 to 512 pixels. Up to eight pictures per add-on until reload. Each pixel uses four bytes of the script's memory. |
| `p:set(x, y, color)` | | Changes one pixel. The top left is (0, 0). |
| `p:fill(x, y, w, h, color)` | | Fills a rectangle. The whole rectangle must fit inside the picture. |
| `p:get(x, y)` | integer | Reads a pixel as `0xAARRGGBB`. A fresh pixel is 0. Setting a pixel to `0x000000` makes it solid black. |

### Drawing in the world

Register `client.on("world", function(w) ... end)` to draw at world positions. The client keeps the drawing until the next tick and moves the camera each frame. Use `w:smooth()` for a moving target. Inside the handler, `player.pos()`, `player.rotation()` and entity positions and rotations use the frame's interpolation.

| Function | What it draws |
| --- | --- |
| `w:line(x1, y1, z1, x2, y2, z2, color, width)` | A line between two points. Default width 3. |
| `w:box(x1, y1, z1, x2, y2, z2, color, fill)` | An outline between opposite corners. Give a second colour to fill the box. To mark one block, use its position and add 1 to each coordinate for the other corner. |
| `w:text(text, x, y, z, color, scale)` | A label centred at that position and facing the camera. Default scale 1. |
| `w:image(file, x, y, z, facing, width, height, u0, v0, u1, v1)` | A picture with its centre at that position, `width` x `height` blocks (0.01 to 256). `file` is the same as in `g:image`. `facing` is the side it looks at: `"north"`, `"south"`, `"west"`, `"east"`, `"up"` or `"down"`. Without it the picture always faces the camera. A picture that faces up or down has its top to the north. It is visible from the front only and is always bright. Keep it 0.01 blocks away from a wall. Needs `"api": 7`. |
| `w:through(on)` | With `true`, the following drawings show through walls. Each handler starts with `false`. |
| `w:smooth()` | Calls the handler again on the next frame. |

Use `w` only during the handler. Up to 1024 shapes and labels together and 8192 bytes of text per drawing, with at most 1024 bytes per label. Width and scale range from 0.01 to 32. Colours default to white.

### Videos

Needs `"api": 8`. A YouTube video runs in YouTube's own embedded player. The player lies on top of the game window, or it becomes a picture that you draw in the world (`"api": 9`).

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
- It ends when the player leaves the server or goes to another tab, and when the add-on is reloaded.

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
client.on("world", function(w)
  if v then w:image(v, 0.5, 70, 0.01, "south", 16, 9) end
end)
```

## Coming from Fabric

Java mods do not run in Equilient. Write the client part of the mod in Lua. These are the closest places to start.

| Fabric API | Equilient |
| --- | --- |
| ClientTickEvents | `"tick"` |
| ClientPlayConnectionEvents | `"join"`, `"leave"`, `"tab"` |
| ClientPlayNetworking | `net.on`, `net.send` |
| ClientReceiveMessageEvents | `"chat"`, `info.parts`, `before`, `text`, `after` |
| ClientSendMessageEvents | `"send"` |
| ClientCommands | `client.command` |
| KeyMappingHelper | `keys` in `addon.json`, `"key"`, `key.down`, `s:key` |
| ScreenEvents | `"screen"`, `"closed"`, `client.open` |
| HudElementRegistry | `"hud"`, `hud.replace` |
| LevelRenderEvents | `"world"` |
| ItemTooltipCallback | `"tooltip"` |
| ExtractItemDecorationsCallback | `"item"`, `item.redraw` |
| AttackEntityCallback, AttackBlockCallback | `"attack"` with `target.type` |
| UseEntityCallback, UseBlockCallback, UseItemCallback | `"use"` with `target` and `hand` |
| ClientPlayerBlockBreakEvents | `"break"` after a local break |
| ClientEntityEvents | `"entities"` |
| ClientChunkEvents | `"chunks"` |
| ClientBlockEntityEvents | `"block_entities"` |
| ResourceLoader | `resources/` and F3+T |
| ClientPlayNetworking.canSend, getSendable | `net.can_send`, `net.channels` |
| ClientConfigurationNetworking | `net.on` with `phase == "configuration"` |
| FriendlyByteBuf | `bytes.pack`, `bytes.unpack` |
| javax.crypto, MessageDigest, Base64, Inflater | `crypto`, `bytes` |
| LevelRenderEvents.BEFORE_BLOCK_OUTLINE | `camera.outline`, `camera.show("outline", false)` |
| Minecraft.options | `options` |
| Window | `window` |
| Mixins on Camera, LightTexture and FogRenderer | `camera.place`, `camera.light`, `camera.fog` |

There is no counterpart to mixins, registering new blocks or items, or installing a custom renderer. Use the events to change a supported decision, a resource pack to change existing models and textures, and `"world"`, `"hud"` and `"item"` to draw extra information.

## What is not possible

- Scripts can edit the local appearance of chat and titles, cancel a hit or skip a hand. They cannot undo a completed break, change the server's world or forge another player's chat. A bundled pack can change the look and sound of existing content while the add-on is enabled.

- A script can read its package, require modules of enabled add-ons and use its own `save` table and storage folder. The only folder it can show in Explorer is its own, through `file.open()`. It cannot open arbitrary files, run a program of its choice, read the environment, load native code, connect to an address without the player's consent (only `video.thumbnail` loads small pictures from YouTube without asking), choose an account or read the clipboard. It can request a reconnect to the same server and account through the disconnect screen.
- It has no access to the sign-in token, account list, signing keys, server passwords or typed sign-in text. Screen headings do not include the contents of input fields.
- `tostring` of a table or function does not show its memory address. A script can add its own controls to some game screens and refuse some of them. It can close a dismissible game menu. It cannot inspect game widgets or drafts, prevent pausing, disconnecting or quitting. Only the built-in key picker uses Escape to clear a binding. The `send` event gets submitted messages and commands except the sign-in commands above. A player can paste into a field on an add-on screen or a multi-line field over a game screen. A single-line field over a game screen still blocks paste.

Servers have their own rules about what a client may show or do. Keeping to them is up to the author of an add-on and the player who installs it.

Install only add-ons you trust. An add-on can read incoming chat, the address of the server, the tab list and your surroundings. It can store that information and send it to the server you are on. It can also move, click, drop items, and send chat or commands as you. Remember that scripts can draw on the HUD and write lines into your chat. Never type a sign-in password in response to an add-on.

## Sharing

Zip the contents of the add-on's folder, so that `addon.json` is at the top of the zip and not inside another folder, and rename the file to `name.eqa`. Others choose it with `Add add-on...` on the launcher's `Edit` screen, drag it onto that screen, or put it into their instance's `addons` folder. A `.eqa` file and a folder work the same way; a folder is easier to edit.

Fourteen complete add-ons are in [`examples/addons`](../examples/addons).

<table>
  <tr>
    <td width="50%"><img src="../assets/addon_hud.jpg" alt="Coordinates, worn items and a map on the screen"><br><code>coords</code>, <code>armor</code>, <code>minimap</code></td>
    <td width="50%"><img src="../assets/addon_chest.jpg" alt="A chest with a sort button, a longer tooltip and marks on worn items"><br><code>sorter</code>, <code>tooltips</code>, <code>durability</code></td>
  </tr>
</table>

`coords` shows position, facing and biome. `armor` shows worn and held items with their remaining durability. `minimap` updates changed chunks and newly visible edges and shows entities as dots (M). `mount_hud` moves the mount's health and keeps food and experience visible. `zoom` uses C and the wheel. `chat_log` saves daily files and opens a searchable list with H. `sorter` sorts with R, a button or `/sort name`, `/sort count` or `/sort type`. `locks` uses K over a slot and shares its locks with `sorter`. It groups storage locks by container type. It blocks picking items while backpack or hotbar slots are locked, and loading a saved toolbar while hotbar slots are locked. `quiet` lists recent sounds and particle filters with `/quiet`. `reconnect` increases the wait after each failure. Adjust the first wait, extra wait and attempt limit in its settings. Use `/reconnect` to edit words that stop retries, one per line.

`tooltips` adds food values, durability, contents and ids. `durability` marks worn items with a number or color. `gentle` protects villagers, named pets, item frames, paintings and armor stands until you sneak. `crosshair` is a resource pack alone.
