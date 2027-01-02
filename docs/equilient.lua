---@meta
-- Autocompletion for Equilient add-ons, made from docs/ADDONS.md. Put this file next to the folder of your add-on and open both in VS Code with the extension "Lua".
-- The game does not read it.

---@alias Styled string|table

---@class Session
---@field id integer
---@field name string
---@field address string
---@field state "connecting"|"playing"|"lost"
---@field front boolean
---@field replay boolean|nil
---@field unread integer
---@field reason string|nil
---@field previous string|nil
---@field origin string|nil
---@field window boolean|nil
---@field kind string|nil
local Session = {}

---@class Recording
local Recording = {}

---@class VideoJob
local VideoJob = {}

---@class RecordingReader
local RecordingReader = {}

---@class RecordingWriter
local RecordingWriter = {}

---@class ScreenPage
local ScreenPage = {}

---@class Widget
local Widget = {}

---@class Worker
local Worker = {}

---@class Sound
local Sound = {}

---@class ChatLine
local ChatLine = {}

---@class ChatRow
local ChatRow = {}

---@class Bar
local Bar = {}

---@class Canvas
local Canvas = {}

---@class Picture
local Picture = {}

---@class Screenshot
local Screenshot = {}

---@class WorldCanvas
local WorldCanvas = {}

---@class BlockGroup
local BlockGroup = {}

---@class Video
local Video = {}

---@class transfer
transfer = {}

---@class sessions
sessions = {}

---@class replay
replay = {}

---@class client
client = {}

---@class share
share = {}

---@class worker
worker = {}

---@class item
item = {}

---@class player
player = {}

---@class world
world = {}

---@class server
server = {}

---@class entity
entity = {}

---@class hud
hud = {}

---@class sound
sound = {}

---@class particles
particles = {}

---@class chat
chat = {}

---@class input
input = {}

---@class screen
screen = {}

---@class net
net = {}

---@class web
web = {}

---@class bytes
bytes = {}

---@class crypto
crypto = {}

---@class key
key = {}

---@class save
save = {}

---@class json
json = {}

---@class camera
camera = {}

---@class window
window = {}

---@class options
options = {}

---@class file
file = {}

---@class video
video = {}

---The address the server wants to send the player to.
---@return string|nil
function transfer.target() end

---What that server last answered: `online` and, when it is, `ping`, `version`, `text` and, if the server tells them, `players` and `max`. Asks again when the last answer is a second old, so call it as often as you like. `nil` until the first answer.
---@return table|nil
function transfer.status() end

---The same, but the server sees an ordinary connection and gets no cookies from the old server.
---@param fields? table
---@return boolean
function transfer.go(fields) end

---Leaves this server for the server list.
---@return boolean
function transfer.cancel() end

---Drops the request, closes the question and goes on playing here. If the server asks again, `"transfer"` comes again. The screen has no button for this, so add your own in its left margin. Some servers close the connection themselves after they have sent a player on.
---@return boolean
function transfer.stay() end

---Connects to a server in a new session. Without an address the player picks one from the server list. Works only while handling a key or a click, also one on a game screen or in a session menu. The client shows an address to the player and asks before it is used for the first time. Players with more than one account choose there which one to use. The other functions work on the session from its `"opened"` event on. If the player says no, `"closed"` comes instead. `nil` when a session cannot be opened now.
---@param address string
---@param options? any
---@return Session|nil
function sessions.open(address, options) end

---The open sessions from left to right.
---@return table[]
function sessions.list() end

---The one in front.
---@return Session|nil
function sessions.current() end

---The one with this number.
---@param id string
---@return Session|nil
function sessions.get(id) end

---`false` hides the bar at the top of the window, for an add-on that draws its own. One add-on is enough to hide it.
---@param on boolean
function sessions.bar(on) end

---Brings it to the front. `false` when it is gone.
---@return boolean
function Session:show() end

---The same as `session:show`.
---@param session integer|Session
function sessions.show(session) end

---Leaves that server. Closing the one in front shows the one seen last.
---@return boolean
function Session:close() end

---The same as `session:close`.
---@param session integer|Session
function sessions.close(session) end

---Sends chat or, with a leading `/`, a command to that server without changing sessions. The rules and limits of `chat.send` apply. `false` while it is not in a world.
---@param text string
---@return boolean
function Session:chat(text) end

---The same as `session:chat`.
---@param session integer|Session
function sessions.chat(session, text) end

---How loud the sounds sent by that server are while the session is behind the screen, from 0 to 1. They come from the direction they have around the player there and use that server's resource pack. Steps and other sounds the client makes on its own stay silent. The default is 0.
---@param v? any
---@overload fun(self): number
---@return boolean
function Session:volume(v) end

---The same as `session:volume`.
---@param session integer|Session
function sessions.volume(session, v) end

---What the session looks like, for `g:image` and `w:image`. Call it each time you draw. Without options it is the last screen before the session went behind, up to 512 pixels wide. With `{live = true}` it is the world there as it is now. `nil` for the session in front and while there is nothing to show.
---@param options any
---@return string|nil
function Session:picture(options) end

---The same as `session:picture`.
---@param session integer|Session
function sessions.picture(session, options) end

---Shows the session in a window of its own, to look at. See below. `false` and the reason when it cannot.
---@param options any
---@return boolean
---@return string|nil
function Session:detach(options) end

---The same as `session:detach`.
---@param session integer|Session
function sessions.detach(session, options) end

---Closes that window. `false` when there was none.
---@return boolean
function Session:attach() end

---The same as `session:attach`.
---@param session integer|Session
function sessions.attach(session) end

---Another name for the bar and for `name`, up to 64 bytes. Leave it out to go back to the server's.
---@param name string
---@return boolean
function Session:rename(name) end

---The same as `session:rename`.
---@param session integer|Session
function sessions.rename(session, name) end

---Moves it to this place in the list, counted from 1.
---@param place integer
---@return boolean
function Session:move(place) end

---The same as `session:move`.
---@param session integer|Session
function sessions.move(session, place) end

---Joins the same server again with the same account, for a session behind the screen whose `state` is `"lost"`. With `{origin = true}` it goes to the server the player chose in the beginning, if that one had sent the player on, and with `{previous = true}` to the one before the last transfer. With one of these two the session in front can also go there. It leaves the server it is on, and this works only while handling a key or a click. `false` when there is no such server.
---@param options table|nil
---@return boolean
function Session:reconnect(options) end

---The same as `session:reconnect`.
---@param session integer|Session
function sessions.reconnect(session, options) end

---With `true` every connection from the next one on is written to a temporary file from its beginning. With `{again = true}` a connection can be recorded more than once, see below. Without `replay.record` that file is gone when the player leaves, also after a crash. One add-on is enough to switch it on. It is off again when the add-on is switched off or reloaded without calling it.
---@param on boolean
---@param options? any
function replay.arm(on, options) end

---Starts the recording now. It begins with the world, the player and the inventory as they are at this moment. Called while the player is still coming in, for example in `"join"`, it begins as soon as the player stands in the world. Until then `rec:time()` is 0, but chat that arrives from the call on is kept. What came before is kept only to build the world: earlier chat, titles, sounds and particles are not in the file. The name follows the rules of Files, without a folder and without an ending.
---@param name string
---@return Recording|nil
---@return string|nil
function replay.record(name) end

---Seconds since the start, or the length of what is in the file once it has ended.
---@return number
function Recording:time() end

---Bytes on the disk so far, including the part before the start.
---@return integer
function Recording:size() end

---`"recording"`, `"saving"` for a moment at the end, `"saved"`, or why the recording ended early: `"the disk is too slow"`, `"no space"`, `"too large"` or `"the file could not be written"`. What was written until then can still be used. `"nothing was recorded"` means that the player left before it could begin; there is no file.
---@return string
function Recording:state() end

---Ends the recording, also while another session is in front. `false` when it had already ended. Leaving the server ends it too.
---@return boolean
function Recording:stop() end

---The recording that is running on the connection in front. After a reload (F3+T) the add-on takes it over with this. `nil` when none is running. An add-on that asked for `again` then also gets the name of the last one that this connection had.
---@return Recording|nil
---@return any
function replay.recording() end

---The names of all recordings in sorted order.
---@return table[]
function replay.list() end

---Renames a recording. When it gives `false`, the reason is `"no such recording"`, `"being recorded"`, `"name taken"` or `"the file could not be renamed"`, for example while it is open.
---@param from any
---@param to? any
---@return boolean
---@return string|nil
function replay.rename(from, to) end

---What a recording is, without reading all of it. `nil` when there is no such recording or it cannot be read.
---@param name string
---@return table|nil
function replay.info(name) end

---Opens a recording at its start. The functions below work on the session at once, so `s:speed(0)` or `s:time(30)` right after it decide how and where it opens. Time does not run before the world is on the screen. Works only while handling a key or a click. A recording whose beginning is damaged closes again with a message. The reasons are `"no such recording"` (also when it cannot be read), `"made with Minecraft 26.3"`, `"a recording is open already"`, `"no free session"` and `"not available now"`.
---@param name string
---@return Session|nil
---@return string|nil
function replay.open(name) end

---The recording in front, if there is one. Unlike the functions of `sessions`, this does not bring up the bar with the sessions.
---@return Session|nil
function replay.playing() end

---Goes there, forwards or backwards. The client does it over the next frames, 50 milliseconds at a time, so the call returns at once and `session:time()` tells when it has arrived. Values past the end stand for the end.
---@param seconds? number
---@return number
---@return number|nil
function Session:time(seconds) end

---The same as `session:time`.
---@param session integer|Session
function sessions.time(session, seconds) end

---From 0, which stops everything, to 16.
---@param x? number
---@return number
function Session:speed(x) end

---The same as `session:speed`.
---@param session integer|Session
function sessions.speed(session, x) end

---Seconds. It becomes shorter when a part of the file turns out to be damaged; the recording then ends before that part.
---@return number
function Session:length() end

---The same as `session:length`.
---@param session integer|Session
function sessions.length(session) end

---Starts. Works only while handling a key or a click and for the recording in front. The reasons are `"not playing a recording"`, `"already exporting"` (also while the last video is still being saved), `"name taken"`, `"no space"` (less than 64 MB free) and `"the folder could not be made"`.
---@param options any
---@return VideoJob|nil
---@return string|nil
function Session:export(options) end

---The same as `session:export`.
---@param session integer|Session
function sessions.export(session, options) end

---The pictures taken and how many there will be.
---@return integer
---@return integer
function VideoJob:progress() end

---`"exporting"`, `"saving"` after the last picture, `"saved"`, `"cancelled"`, `"the add-on failed"`, `"not enough graphics memory"`, `"the sound could not be made"` or `"the video could not be written"`. Windows N has no encoder unless the Media Feature Pack is installed, and not every size works on every computer.
---@return string
function VideoJob:state() end

---Ends it, also while it is saving. Nothing is left on the disk unless the state was `"saved"`. A reload (F3+T) does the same. Closing the recording or changing to another session does it while pictures are still being taken.
---@return boolean
function VideoJob:cancel() end

---Opens a recording. The reasons are `"no such recording"`, `"being recorded"` and that it was made with another version of the game.
---@param name string
---@return RecordingReader|nil
---@return string|nil
function replay.read(name) end

---The next piece, or `nil` at the end. `seconds` counts from the start of the recording and is negative for what came before it.
---@return number|nil
---@return string|nil
---@return any
---@return any
function RecordingReader:next() end

---Closes it. The end of the worker does that too.
function RecordingReader:close() end

---Begins a new recording with the version, server and date of the one in `reader`. The reasons are `"name taken"` and `"no space"`. The file appears when it is closed.
---@param name string
---@param reader RecordingReader
---@return RecordingWriter|nil
---@return string|nil
function replay.write(name, reader) end

---Adds a piece in the form in which `reader:next` gives it. The first one is where the new file begins, and time never goes back.
---@param seconds number
---@param kind string
---@param id integer|nil
---@param data string|boolean|nil
function RecordingWriter:add(seconds, kind, id, data) end

---Finishes the file and waits until it is on the disk. Without this nothing is left of it.
---@return boolean
---@return string|nil
function RecordingWriter:close() end

---The number of a packet in this version of the game, such as `"system_chat"`, for comparing it with `id`. `phase` is `"play"`, the default, or `"configuration"`.
---@param name string
---@param phase? "play"|"configuration"|nil
---@return integer|nil
function replay.packet(name, phase) end

---The first of the game's widgets with this id.
---@param id string
---@return Widget|nil
function ScreenPage:find(id) end

---All of them, in the game's order.
---@return table[]
function ScreenPage:widgets() end

---`id`, `kind`, `text`, `x`, `y`, `w`, `h`, `active` and `visible`. `kind` is `"button"`, `"toggle"`, `"choice"`, `"slider"`, `"field"`, `"list"`, `"label"`, `"tabs"` or `"other"`. The contents of a field stay private, so a field has no `text`.
---@return table
function Widget:get() end

---Changes `x`, `y`, `w`, `h`, `text`, `tooltip`, `active` or `visible`. The game writes its own text and tooltip again when the value changes.
---@param fields table
function Widget:set(fields) end

---Presses a button, toggle or choice as soon as your function has returned. Counts towards the 16 actions per tick of “Input and screens”. `false` when it cannot be pressed now, also during the `"screen"` event. The two full screen options and the button for the folder of resource packs need a key, a click or a command, like `window.mode`, and give `false` otherwise.
---@return boolean
function Widget:press() end

---In a list of options: moves this row and the ones below it down, so that something of yours fits above it. `false` outside a list.
---@param height number
---@return boolean
function Widget:room(height) end

---Registers or replaces a local command. Use up to 64 names per add-on, each 1 to 32 characters of `a-z`, `0-9`, `_`, `-`. The sign-in names above are reserved. Pass `nil` for the options to remove a command.
---@param name string
---@param options? any
function client.command(name, options) end

---Makes a function in your state available to other add-ons. Pass `nil` to withdraw it. Up to 64 functions, with names of 1 to 64 letters, digits, underscores, dots or hyphens.
---@param name string
---@param fn? function
function share.offer(name, fn) end

---Calls the offered function. A missing add-on or function gives `nil`. Arguments and results are copies. Use nil, booleans, finite numbers, strings and tables as for `json.encode`. Up to 1024 values and 4 MB in each direction. Errors and time count for the caller. Calls in a circle, into a stopping add-on or more than 12 levels deep raise an error.
---@param id string
---@param name? string
---@param ... any
---@return any
function share.call(id, name, ...) end

---Runs a file of the add-on in a new worker, which gets a copy of `value` as `...`. `fn(message)` is called on a later tick for every message of the worker, in order. At the end `fn(nil, reason)` comes once: `"done"`, `"stopped"`, or the error with its line, which is also in the log. Gives `nil, "too many workers"` when four are running.
---@param file string
---@param value any
---@param fn fun(message: any, reason: string|nil)
---@return Worker|nil
---@return string|nil
function worker.start(file, value, fn) end

---Puts a copy of a value into the queue of the worker. `false` when it has ended or when 64 MB are waiting there.
---@param value any
---@return boolean
function Worker:send(value) end

---Stops it, also in the middle of a loop. `false` when it has ended or was stopped before.
---@return boolean
function Worker:stop() end

---Takes the next value out of the queue and waits for one if there is none. With `seconds` it waits no longer than that and then gives `nil`.
---@param seconds number|nil
---@return any|nil
function worker.receive(seconds) end

---Sends a message to the add-on. When 64 MB are waiting, it waits until there is room.
---@param value any
function worker.send(value) end

---@overload fun(event: "join", fn: fun(returning: boolean))
---@overload fun(event: "leave", fn: fun(info: table))
---@overload fun(event: "dimension", fn: fun(name: string))
---@overload fun(event: "screenshot", fn: fun(shot: Screenshot): boolean|nil)
---@overload fun(event: "screenshot_saved", fn: fun(path: string))
---@overload fun(event: "tick", fn: fun())
---@overload fun(event: "draw_hud", fn: fun(g: Canvas))
---@overload fun(event: "draw_world", fn: fun(w: WorldCanvas))
---@overload fun(event: "chat", fn: fun(text: string, info: table))
---@overload fun(event: "title", fn: fun(kind: string, text: string, info: table))
---@overload fun(event: "transfer", fn: fun(info: table))
---@overload fun(event: "toast", fn: fun(kind: string, title: string, text: string))
---@overload fun(event: "tooltip", fn: fun(stack: table, lines: table, info: table))
---@overload fun(event: "draw_item", fn: fun(g: Canvas, stack: table, where: any))
---@overload fun(event: "entities", fn: fun(added: table[], removed: table[]))
---@overload fun(event: "block_entities", fn: fun(added: table[], removed: table[]))
---@overload fun(event: "chunks", fn: fun(loaded: table[], unloaded: table[], changed: table[]))
---@overload fun(event: "wheel", fn: fun(amount: number))
---@overload fun(event: "stop", fn: fun())
---@overload fun(event: "setting", fn: fun(id: string))
---@overload fun(event: "focus", fn: fun(focused: boolean))
---@overload fun(event: "key", fn: fun(id: string, pressed: boolean))
---@overload fun(event: "session", fn: fun(session: Session))
---@overload fun(event: "session_chat", fn: fun(session: Session, text: string, info: table))
---@overload fun(event: "session_menu", fn: fun(session: Session))
---@overload fun(event: "session_title", fn: fun(session: Session, kind: string, text: string))
---@overload fun(event: "control", fn: fun(id: string, pressed: boolean))
---@overload fun(event: "slot", fn: fun(slot: integer, button: integer, action: any))
---@overload fun(event: "turn", fn: fun(yaw: number, pitch: number))
---@overload fun(event: "screen", fn: fun(info: table, s: ScreenPage))
---@overload fun(event: "screen_closed", fn: fun(info: table))
---@overload fun(event: "screen_key", fn: fun(name: string, pressed: boolean, info: table))
---@overload fun(event: "screen_click", fn: fun(x: number, y: number, button: integer, pressed: boolean, info: table))
---@overload fun(event: "screen_drag", fn: fun(x: number, y: number, button: integer, dx: number, dy: number, info: table))
---@overload fun(event: "screen_wheel", fn: fun(x: number, y: number, amount: number, info: table))
---@overload fun(event: "attack", fn: fun(target: table, item: table))
---@overload fun(event: "use", fn: fun(target: table, item: table, hand: any))
---@overload fun(event: "break", fn: fun(block: table))
---@overload fun(event: "sound", fn: fun(info: table))
---@overload fun(event: "chat_send", fn: fun(text: string, command: boolean))
---@overload fun(event: "suggest", fn: fun(text: string): table|nil)
---Registers a function for an event.
---@param event string
---@param fn function
function client.on(event, fn) end

---Looks up game or resource pack text in the player's language. For example, `client.translate("chat.type.text", "Steve", "Hi")` gives `"<Steve> Hi"` in English. Up to 32 arguments, each a styled text, a number or a boolean. The result is plain text.
---@param key string
---@param ... any
---@return string
function client.translate(key, ...) end

---Makes a transparent picture to draw on the HUD. See "Pictures".
---@overload fun(data: string): Picture|nil
---@param w number
---@param h number
---@return Picture
function client.picture(w, h) end

---Makes an empty group of blocks to draw in the world. See "Groups of blocks".
---@return BlockGroup
function client.blocks() end

---The same with the fraction when `precise` is `true`, for example to measure frames.
---@param precise? any
---@overload fun(precise): number
---@return integer
function client.time(precise) end

---Seconds since 1970, with milliseconds after the point. Use it to compare with a time sent by the server.
---@return number
function client.now() end

---The local date and time. `format` uses `%Y %y %m %d %H %I %M %S %p %a %A %b %B %j %U %w %W %%`; default `"%Y-%m-%d %H:%M:%S"`.
---@param format string
---@return string
function client.date(format) end

---Frames drawn in the last second.
---@return integer
function client.fps() end

---Chooses a language as the options screen does: it is saved and the packs are read again. `false` for an unknown code. Only while your add-on handles a key, a click or a command.
---@param code? string
---@overload fun(code): boolean
---@return string
function client.language(code) end

---The languages to choose from, each with `code`, `name` and `region`.
---@return table[]
function client.languages() end

---With `false`, applying resource packs inside a world does not cover the game with the loading screen. The game stops for a moment instead, longer for large packs. Joining a server is unchanged. If any add-on passes `false`, it applies. `true` takes the request back.
---@param on boolean
function client.pack_screen(on) end

---Reads the resource packs and add-ons again, like F3+T. Only while your add-on handles a key, a click or a command.
function client.reload() end

---The version of Equilient and of Minecraft, for example `"0.1.0"`, `"26.4.1"`.
---@return string
---@return string
function client.version() end

---Puts text on the clipboard. Use it inside the add-on's `key` event, a player `click` or `key` in its own screen, or a widget callback triggered by a click or key, including buttons and list rows on game screens. Other calls raise an error. There is no function to read the clipboard.
---@param text string
function client.copy(text) end

---Reads one component, including defaults, changes and removals. Values are strings, numbers, booleans and tables. Text components give plain text. For example, `item.component("apple", "minecraft:food").nutrition` is 4.
---@param stack any
---@param id? string
---@return any|nil
function item.component(stack, id) end

---Names of the components on this stack.
---@param stack any
---@return table[]
function item.components(stack) end

---Tests the server's item tags, for example `item.tagged(stack, "minecraft:swords")`.
---@param stack any
---@param id? string
---@return boolean
function item.tagged(stack, id) end

---Drops this add-on's recorded item drawings. Use it when a setting or another value used by the drawing changes.
function item.redraw() end

---Writes the item id, component changes in SNBT and count. Gives `nil` for an empty stack.
---@param stack table|string|nil
---@return string|nil
function item.save(stack) end

---Reads a saved stack into a table like `player.item`. An unknown item, unknown component or unreadable text gives `nil`.
---@param text string
---@return table|nil
function item.load(text) end

---The player's name.
---@return string
function player.name() end

---The player's UUID with hyphens.
---@return string
function player.uuid() end

---The name of the player's team. `server.team` tells more about it.
---@return string|nil
function player.team() end

---Position of the feet.
---@return number
---@return number
---@return number
function player.pos() end

---`yaw` from -180 to 180: 0 south, 90 west, 180 north, -90 east. `pitch` from -90 (up) to 90 (down).
---@return number
---@return number
function player.rotation() end

---Movement in the last tick, in blocks per tick.
---@return number
---@return number
---@return number
function player.velocity() end

---20 is ten hearts.
---@return number
---@return number
---@return number
function player.health() end

---What the player rides, with `number`, `id`, `name`, `health`, `max_health`, `jump` and `can_jump`. The jump charge goes from 0 to 1. A vehicle without hearts has zero health. On foot this gives `nil`.
---@return table|nil
function player.vehicle() end

---The crosshair attack charge from 0 to 1 and the time in ticks for a full charge at the current server-set attack speed. Gives `nil` outside play, while dead or spectating, or without a usable attack speed.
---@return number
---@return number
function player.attack_charge() end

---The item in use, in the same form as `player.item`, and how many ticks it has been in use. Gives `nil` with nothing in use.
---@return any
---@return number
function player.using() end

---The ticks until this item can be used again and the length of the whole wait, for example after throwing an ender pearl. Both are 0 when it is ready. `item` is an item table or an id. `nil` gives `nil`, so you can pass an empty hand.
---@param item any
---@return any
---@return any
function player.cooldown(item) end

---`food` from 0 to 20.
---@return number
---@return number
function player.food() end

---`progress` from 0 to 1 towards the next level.
---@return number
---@return number
function player.xp() end

---Armor points, 0 to 20.
---@return integer
function player.armor() end

---In ticks; equal when not under water.
---@return number
---@return number
function player.air() end

---`"survival"`, `"creative"`, `"adventure"` or `"spectator"`.
---@return string
function player.gamemode() end

---
---@return boolean
function player.sneaking() end

---
---@return boolean
function player.sprinting() end

---
---@return boolean
function player.on_ground() end

---Flying as in creative mode, and whether double jumping would start it.
---@return boolean
function player.flying() end

---Flying as in creative mode, and whether double jumping would start it.
---@return boolean
function player.can_fly() end

---Swimming flat in the water, and gliding with an elytra.
---@return boolean
function player.swimming() end

---Swimming flat in the water, and gliding with an elytra.
---@return boolean
function player.gliding() end

---The selected hotbar slot.
---@return integer
function player.selected() end

---Presses the hotbar key for slot 1 to 9. The game handles the key on its next pass through the controls.
---@param slot integer
---@return boolean
function player.select(slot) end

---Exchanges the item in a slot from 1 to 36 with the one in hotbar slot 1 to 9 or in `"offhand"`, like the number keys in the inventory. Works without opening the inventory. `false` when there is nothing to move, while the inventory or a container is open and for spectators. Counts towards the 16 actions per tick of “Input and screens”.
---@param slot integer
---@param hotbar? integer|"offhand"
---@return boolean
function player.swap(slot, hotbar) end

---Turns to these angles in degrees, using the same controls as the mouse. Yaw wraps around and must be between -1000000 and 1000000. Pitch must be between -90 and 90.
---@param yaw number
---@param pitch? number
---@return boolean
function player.look(yaw, pitch) end

---The item in a slot: `{id = "minecraft:diamond_sword", name = "Diamond Sword", count = 1, damage = 5, max_damage = 1561}`. `damage` and `max_damage` exist only for items that wear out; the uses left are `max_damage - damage`. `slot` is `"mainhand"`, `"offhand"`, `"head"`, `"chest"`, `"legs"`, `"feet"` or a number from 1 to 36 (1 to 9 is the hotbar). `nil` for an empty slot.
---@param slot integer|string
---@return table|nil
function player.item(slot) end

---With creative placing enabled, changes the slot immediately and sends the creative inventory update to the server. Use 1 to 36 as above, `"offhand"`, `"head"`, `"chest"`, `"legs"` or `"feet"`. Pass `nil` to empty it. Up to 40 changes per tick per add-on. Gives `false` when the change cannot be made.
---@param slot integer|string
---@param stack table|string|nil
---@return boolean
function player.set_slot(slot, stack) end

---`{{id = "minecraft:speed", duration = 600, beneficial = true}, ...}`. `duration` in ticks, -1 for no end.
---@return table[]
function player.effects() end

---Where the player last died, as a recovery compass shows it. The server tells it on joining and on respawning. `nil` when it has not.
---@return number
---@return number
---@return number
---@return any
function player.last_death() end

---A block has `type = "block"`, `id`, `x, y, z` and `side` (`"down"`, `"up"`, `"north"`, `"south"`, `"west"` or `"east"`). An entity has `type = "entity"`, `id`, `name`, `number` and `named` (a custom name). Air gives `nil`.
---@return table|nil
function player.target() end

---Time of day from 0 to 23999 (0 is sunrise, 6000 noon, 18000 midnight) and the number of the day.
---@return number
---@return number
function world.time() end

---`"clear"`, `"rain"` or `"thunder"`.
---@return string
function world.weather() end

---For example `"minecraft:overworld"`.
---@return string
function world.dimension() end

---`"peaceful"`, `"easy"`, `"normal"` or `"hard"`.
---@return string
function world.difficulty() end

---Whether the server is in hardcore mode.
---@return boolean
function world.hardcore() end

---The world border. `x` and `z` are its centre and `size` is the length of a side. While it moves, `target` is the size it is going to and `ticks` is the time left. Otherwise `target` equals `size` and `ticks` is 0.
---@return table
function world.border() end

---The place a compass points to.
---@return number
---@return number
---@return number
---@return any
function world.spawn() end

---The biome, for example `"minecraft:plains"`. Leave out all three numbers to use the player's position.
---@param x number
---@param y? number
---@param z? number
---@return string
function world.biome(x, y, z) end

---The block id, for example `"minecraft:oak_log"`. Air in a loaded chunk is a block too.
---@param x number
---@param y? number
---@param z? number
---@return string
function world.block(x, y, z) end

---The block's properties as strings, for example `{axis = "y"}` or `{waterlogged = "false", ...}`. A stone has an empty table.
---@param x number
---@param y? number
---@param z? number
---@return table
function world.state(x, y, z) end

---What the server has told about a sign, head, banner, campfire, shelf or other block entity. `nil` where there is none. See below the table.
---@param x number
---@param y? number
---@param z? number
---@return table
function world.data(x, y, z) end

---The highest block other than air, using the surface heightmap. An empty column gives `nil`.
---@param x number
---@param z? number
---@return number
---@return any
function world.top(x, z) end

---The colour from above as `0xRRGGBB`. Uses the top texture and terrain biome colours, including water. Air gives `nil`.
---@param x number
---@param y? number
---@param z? number
---@return integer
function world.color(x, y, z) end

---Gives a block this colour in every biome. `nil` takes it back. See "Colours of blocks".
---@param block string
---@param color? integer
function world.tint(block, color) end

---Block light and sky light, each 0 to 15.
---@param x number
---@param y? number
---@param z? number
---@return number
---@return number
function world.light(x, y, z) end

---Matching blocks such as `{x = 1, y = 64, z = -3, id = "minecraft:chest"}`. Both corners are included, in either order. Up to 128 blocks along each axis, 1 to 64 full ids and 1 to 4096 results (default 4096). Unloaded sections and unknown ids are skipped.
---@param x1 number
---@param y1? number
---@param z1? number
---@param x2? number
---@param y2? number
---@param z2? number
---@param ids? any
---@param limit? integer
---@return table[]
function world.scan(x1, y1, z1, x2, y2, z2, ids, limit) end

---Whether the server has put this in a tag, for example `world.tagged("block", "minecraft:oak_log", "minecraft:logs")`. `kind` is `"block"`, `"item"`, `"entity"`, `"fluid"`, `"biome"` or `"enchantment"`. A tag the server does not have gives `false`, an id it does not have gives `nil`.
---@param kind string
---@param id? string
---@param tag? string
---@return boolean
function world.tagged(kind, id, tag) end

---The names of all tags this is in.
---@param kind string
---@param id? string
---@return table[]
function world.tags(kind, id) end

---All entities the client knows except this player. Each entry has `number`, `id`, `name`, `x`, `y`, `z`, `yaw`, `pitch`, `invisible`, `sneaking` and, for living entities, `health`.
---@return table[]
function world.entities() end

---Everything the client knows about one of those entities. The fields are below the table. The number is only good while that entity is present.
---@param number integer
---@return table|nil
function world.entity(number) end

---The first block along a line from a point in a direction, up to 256 blocks away, and the exact point where the line stops. `target` is like `player.target()` or `nil`. `options` can hold `fluids = true` to stop at water and lava, and `collision = true` to test the shape you bump into instead of the one you point at. With `entities = true` an entity nearer than the block is the target, except one that the line starts in. Otherwise entities do not stop it.
---@param x number
---@param y? number
---@param z? number
---@param dx? number
---@param dy? number
---@param dz? number
---@param distance? number
---@param options? any
---@return any
---@return number
---@return number
---@return number
function world.ray(x, y, z, dx, dy, dz, distance, options) end

---The address the player connected to, as typed.
---@return string
function server.address() end

---Changes the language reported to the server, for example `"ko_kr"`. Use up to 16 ASCII letters, digits, underscores or hyphens. Start with a letter and end with a letter or digit. A change in a world is sent at once, with up to 16 calls per second. The screen language stays the same. Pass `nil` to give it back.
---@param code string
function server.language(code) end

---Sets the brand sent on the next connection. Use 1 to 64 printable characters or `nil` to give it back. F3 shows what was sent on the current connection.
---@param text string
function server.brand(text) end

---The player's own latency in milliseconds, as the server reports it.
---@return integer
function server.ping() end

---How many chunks away the server still sends, whatever the player has set.
---@return integer
function server.view_distance() end

---How many chunks away from the player things still move and grow.
---@return integer
function server.simulation_distance() end

---`true` when the server hides coordinates in F3 (the game rule `reducedDebugInfo`). An add-on that shows coordinates can keep to it.
---@return boolean
function server.reduced_debug() end

---The scoreboard in one place: `"sidebar"` at the side of the screen (default), `"list"` in the player list or `"below_name"` under name tags. `nil` when there is none.
---@param place integer
---@return table|nil
function server.scoreboard(place) end

---The bars at the top of the screen in their order. Each has `text`, `parts`, `progress` from 0 to 1, `color` (`"pink"`, `"blue"`, `"red"`, `"green"`, `"yellow"`, `"purple"` or `"white"`) and `notches` (0, 6, 10, 12 or 20).
---@return table[]
function server.bossbars() end

---The players in the player list (Tab) in the order of the list. Each has `name`, `uuid`, `ping`, `gamemode`, and `team` and `score` when there is one. `server.players{text = true}` adds `text` and `parts`, what the list shows for the player. Leave it out when you only need the names.
---@param options any
---@return table[]
function server.players(options) end

---The texts above and below that list: `header` and `footer`, `header_parts` and `footer_parts`.
---@return table
function server.tab_list() end

---A team by its name: `text` and `parts` for its title, `prefix` and `suffix` with `prefix_parts` and `suffix_parts`, `color`, and `members`, a list of player names and of UUIDs for other entities.
---@param name string
---@return table|nil
function server.team(name) end

---Changes how entities are drawn for this player. `nil` takes it back.
---@param target any
---@param options? any
---@return boolean
function entity.look(target, options) end

---Shows a title in the middle of the screen. `options` can hold `subtitle` and the times `fade_in`, `stay` and `fade_out` in ticks, by default 10, 70 and 20.
---@param text Styled
---@param options? any
function hud.title(text, options) end

---Shows text above the hotbar for a moment.
---@param text Styled
function hud.actionbar(text) end

---Plays a sound of the game or of a resource pack (`"minecraft:block.note_block.pling"`) or a file of the add-on (`"sounds/ding.ogg"`). `nil` when the game and its packs have no such sound, when the PC has no sound device, and above the limits below. A file that is not in the add-on raises an error.
---@param name string
---@param options? any
---@return Sound|nil
function sound.play(name, options) end

---`true` until the sound has ended.
---@return boolean
function Sound:playing() end

---Ends the sound. `alarm:stop{fade = 2}` lets it fade out for two seconds first.
---@param options any
function Sound:stop(options) end

---Changes the volume. `alarm:volume(0.2, {fade = 1})` takes a second for it.
---@param v? any
---@param options? any
---@overload fun(self, v, options)
---@return number
function Sound:volume(v, options) end

---Changes the pitch.
---@param v? any
---@overload fun(self, v)
---@return number
function Sound:pitch(v) end

---`true` holds the sound, `false` lets it go on.
---@param on boolean
function Sound:pause(on) end

---Moves a sound that was started with a position or an entity.
---@param x number
---@param y? number
---@param z? number
function Sound:place(x, y, z) end

---Makes such a sound follow an entity. `false` when it is not there. With `nil` the sound stays where it is.
---@param number integer
---@return boolean
function Sound:follow(number) end

---The sounds playing now, in tables like the one of the `"sound"` event.
---@return table[]
function sound.list() end

---Stops sounds and says how many. Takes an id, a category as in `sound.stop("music")`, or both. Without arguments it stops all of them.
---@param id string
---@param category? string
---@return integer
function sound.stop(id, category) end

---Turns a category down, 0 to 1, without touching the player's setting. `"master"` is all of them. Takes `fade`. The factors of several add-ons multiply. It ends like the sounds of the add-on.
---@param category string
---@param factor? number
---@param options? any
---@overload fun(category, factor, options)
---@return number
function sound.volume(category, factor, options) end

---The ids of all sounds of the game and the resource packs, in alphabetical order.
---@return table[]
function sound.names() end

---Shows particles, for example `particles.spawn("heart", {x = 0.5, y = 70, z = 0.5})`. An add-on can show 4096 per tick, and the rest are left out. The result says how many were within that limit, not how many the player can see.
---@param name string
---@param options? any
---@return integer
function particles.spawn(name, options) end

---`false` hides new particles of this type. Use a Minecraft id such as `"minecraft:smoke"` or `"*"` for all. Any add-on hiding one wins.
---@param id string
---@param on? boolean
function particles.show(id, on) end

---Multiply the stored size of new particles by 0.1 to 4. All matching factors multiply, including `"*"`. The combined factor stays between 0.000001 and 1000000. Effects that draw at a fixed size can ignore the stored size.
---@param id string
---@param factor? number
function particles.scale(id, factor) end

---The ids of all particles of this Minecraft version, in alphabetical order.
---@return table[]
function particles.names() end

---Adds a local line and returns it. Accepts plain text, styled text or a list of parts. Only this player sees it.
---@param text Styled
---@return ChatLine
function chat.show(text) end

---Finds the line under the point in GUI pixels while the chat screen is open. Every wrapped row belongs to the same line.
---@param x number
---@param y number
---@return ChatLine|nil
function chat.at(x, y) end

---Gives `text`, `parts`, `kind` and, when known, `sender` and `uuid`. The kind is `"local"` for add-on lines. Other kinds match the chat event.
---@return table|nil
function ChatLine:get() end

---Changes the displayed line in place. Takes the same text as `chat.show`.
---@param text Styled
---@return boolean
function ChatLine:set(text) end

---Removes the line from this client's display.
---@return boolean
function ChatLine:remove() end

---Sets how faint this add-on makes the line, from 0 to 1. `nil` takes it back.
---@param x number|nil
---@return boolean
function ChatLine:opacity(x) end

---Scrolls there. Half rows and other fractions are fine, so that you can move a little in every frame. The wheel goes on from the nearest row below.
---@param rows? any
---@return any
---@return any
function chat.scroll(rows) end

---The rows of text on the open chat screen, from top to bottom. See below.
---@return table[]|nil
function chat.rows() end

---Puts `text` into the input of the chat screen in place of what is there, and opens the chat if no screen or one of your own screens is open. The player decides whether to send it. Only while handling a key or a click of the player. One line of up to 256 UTF-16 units. `false` over the game's other screens.
---@param text string
---@return boolean
function chat.write(text) end

---Queues a message or, with a leading `/`, a command. The chat screen's character filter, 256 UTF-16 unit limit, permissions and signing apply. Leaves the draft and history alone. Up to 20 calls per second, 4096 input bytes each. `true` means queued. Chat settings can still prevent sending.
---@param text string
---@return boolean
function chat.send(text) end

---Keeps 100 to 16384 chat lines.
---@param n integer
function chat.limit(n) end

---Remembers 100 to 1000 sent messages for the up and down keys.
---@param n integer
function chat.sent_limit(n) end

---With `false`, the client does not announce a chat key and sends messages and commands unsigned, from the next connection on. A connection that has announced its key keeps signing. `true` or `nil` gives signing back. One add-on asking for unsigned chat is enough. Servers with `enforce-secure-profile=true` refuse unsigned messages, and signed chat is what lets players report messages, so tell the people who use your add-on.
---@param on boolean
function chat.sign(on) end

---Which byte of `row.text` begins the character at this horizontal position. 1 to the left of the text and `#row.text + 1` to the right of it.
---@param x number
---@return integer|nil
function ChatRow:at(x) end

---Where the character at byte `i` begins. `#row.text + 1` gives the end.
---@param i any
---@return number|nil
function ChatRow:x_of(i) end

---Holds or releases `"forward"`, `"back"`, `"left"`, `"right"`, `"jump"`, `"sneak"`, `"sprint"`, `"attack"` or `"use"`. Holds end when a screen opens, on reload, on leaving the server and when the add-on stops. Releasing a key leaves the player's own press and other add-ons' holds alone.
---@param key string
---@param on? boolean
---@return boolean
function input.hold(key, on) end

---Presses one of those keys once. Also accepts `"drop"`, `"swap"`, `"pick"`, `"inventory"` and hotbar numbers `1` to `9`. A movement key lasts for one movement update.
---@param key string
---@return boolean
function input.press(key) end

---Opens a screen of this add-on. See “Screens”.
---@param fields table
---@return ScreenPage|nil
function screen.open(fields) end

---`true` while chat, an inventory or a menu is open.
---@return boolean
function screen.is_open() end

---The most servers to put side by side in the server list, 1 to 8. The game uses fewer when the window has no room for cards 240 GUI pixels wide. The largest request of all add-ons wins and 1 withdraws it. Call it while your add-on loads: an open list changes when it is next opened or resized. The list itself stays private.
---@param n integer
function screen.server_columns(n) end

---The order of the server list: `"saved"`, `"recent"`, `"name"`, `"players"` or `"ping"`. Only what is shown changes, not `servers.dat`, and the arrows that move a server are hidden meanwhile. The list is sorted when it is opened or refreshed. For `"players"` and `"ping"` it is sorted once more when the servers have answered, at the latest after five seconds, unless the player has already selected something or scrolled. The add-on that asked last wins and `"saved"` withdraws your request.
---@param order any
function screen.server_sort(order) end

---Puts up to `n` servers the player joined last at the top of the list, 0 to 20. Servers that were only joined through Direct Connection are among them. The client remembers joins only while an add-on asks for this or for the order `"recent"`, so the list starts empty. **Add Server** saves a selected one. The largest request wins and 0 withdraws it. Like the list, all of this stays private: your add-on gets no names and no addresses.
---@param n integer
function screen.server_recent(n) end

---`true` shows the address next to the name in the server list, unless the player hides server addresses. One add-on is enough. Your add-on does not get the addresses.
---@param on boolean
function screen.server_address(on) end

---Shows a server list row below the buttons on Direct Connection, Add Server and Edit Server when there is room. After half a second without an edit, the client asks once for a valid address containing a dot or colon, or a saved address. It cancels the previous lookup when the address changes. One add-on is enough. The field and reply stay private.
---@param on boolean
function screen.server_preview(on) end

---`true` makes the client ask once before **Disconnect** in the pause menu leaves the server. The question and its buttons are the client's own, so an add-on cannot keep the player. Closing the window does not ask. One add-on is enough.
---@param on boolean
function screen.confirm_leave(on) end

---The displayed heading of a container or a titled game screen while in a world. Gives `nil` with no screen or no public heading.
---@return string|nil
function screen.title() end

---Tries Escape on the current game menu or container, including its usual packets. Gives `true` if the screen changed or closed. Gives `false` for the pause menu, death screen, private or protected screens, required dialogs, choosing a key, add-on screens and calls during layout, drawing, filtering or closing.
---@return boolean
function screen.close() end

---The open container's slots in menu order, including the player slots it shows. Each is an item like `player.item` or `false` for empty. Gives `nil` outside a container.
---@return table[]|nil
function screen.slots() end

---The slot under the mouse, numbered as in `screen.slots()`.
---@return any
function screen.hovered() end

---Top left of a visible slot. The third result is its player inventory number when applicable, 1 to 9 hotbar, 10 to 36 backpack, 37 to 40 boots through helmet, 41 offhand.
---@param slot integer
---@return number
---@return number
---@return any
function screen.position(slot) end

---The stack on the cursor in a container.
---@return any
function screen.cursor() end

---Presses and releases the mouse at the centre of a slot. Slot numbers start at 1, as in `screen.slots()`. Use `"left"` (default) or `"right"`, also accepted as 1 or 3. Set `shift` to `true` for a shift-click. A missing or covered slot gives `false`.
---@param slot integer
---@param button? integer
---@param shift? boolean
---@return boolean
function screen.click(slot, button, shift) end

---For a furnace, blast furnace, smoker or brewing stand. `done` goes from 0 to 1 and `left` is the ticks until it is ready, or 0 while nothing is cooking. `fuel` is the share of the fuel that is left, from 0 to 1. `fuel_left` is the same in ticks, and for a brewing stand the number of brews.
---@return table|nil
function screen.progress() end

---The three offers of an enchanting table from top to bottom, with `false` for an empty one. `needs` is the level the player must have, `cost` the levels and the lapis lazuli it takes. `id`, `level` and `name` are the one enchantment the game reveals. They are missing when it reveals none.
---@return table[]|nil
function screen.enchantments() end

---The levels an anvil asks for, or 0 while there is nothing to pay for. The second value is `true` when the anvil refuses with "Too Expensive!".
---@return any
---@return any
function screen.anvil_cost() end

---The offers of a villager or a wandering trader. `price` is a list of one or two items with discounts included and `result` is the item for sale. `uses`, `max_uses` and `sold_out` tell how often it can still be used, and `xp` is what the villager learns from it.
---@return table[]|nil
function screen.trades() end

---Closes the screen.
function ScreenPage:close() end

---Calls `layout` again to make the widgets anew.
function ScreenPage:layout() end

---On a game screen: draws with `fn(g, mouseX, mouseY)` on each frame, above the game and below your widgets.
---@param fn function
function ScreenPage:draw(fn) end

---`icon`, `on = function()`. `icon` is an item id or an item table as in `g:item`. Without `text` it is in the middle, otherwise on the right. `icon = false` in `widget:set` removes it.
---@param fields table
function ScreenPage:button(fields) end

---`hint`, `max` (1 to 4096, default 256), `on = function(text)`
---@param fields table
function ScreenPage:field(fields) end

---Multi-line editor with scrolling, selection, Korean input and the usual clipboard keys. Takes `text`, `hint`, `max` (1 to 16384 UTF-16 units, default 4096), optional `lines` (1 to 1024 wrapped lines) and `on = function(text)`. Default size 100 by 60, minimum 16 by 17.
---@param fields table
function ScreenPage:textarea(fields) end

---`key = "toggle"` names a key from your own `addon.json`. Shows its button and conflicts as in Controls. Click and press a key or mouse button, or use Escape to unbind. The choice is saved in Controls. `on = function(name)` receives a name such as `"k"`, `"mouse.left"` or `"unknown"` for unbound.
---@param fields table
function ScreenPage:keybind(fields) end

---`value` (boolean), `on = function(value)`
---@param fields table
function ScreenPage:toggle(fields) end

---`options = {"A", "B"}` (2 to 128 strings), `value` (index starting at 1), `on = function(index)`
---@param fields table
function ScreenPage:choice(fields) end

---`min`, `max`, `step`, `value`, `unit`, `on = function(value)`. The default range is 0 to 100 in steps of 1. With `options = {"0.5x", "1x", "2x"}` it shows these 2 to 128 texts instead, and the value is the number of the text. `min`, `max` or `step` in the same table keep it a slider of numbers.
---@param fields table
function ScreenPage:slider(fields) end

---`row` (height in pixels, 4 to 1024), `count` (up to 1000000), `draw = function(g, i, x, y, w, h, hovered)`, `on = function(i, button)`. Only visible rows are drawn. Row numbers start at 1.
---@param fields table
function ScreenPage:list(fields) end

---Sends `data` (a string of bytes, at most 32767) to the server on `channel`. `false` while not in a world, unless it answers a message from the `"configuration"` phase, or when more than about 256 KB (or 125 small messages) were sent within one second.
---@param channel string
---@param data? string
---@return boolean
function net.send(channel, data) end

---Calls `fn(data, phase)` when the server sends on `channel`. The client announces the channel to the server with `minecraft:register`. `phase` is `"play"`, or `"configuration"` for messages before the player enters the world. A handler can answer those with `net.send`.
---@param channel string
---@param fn? fun(data: string, phase: string)
function net.on(channel, fn) end

---Whether the server has said that it listens on `channel`. Some plugins, mostly on proxies, never say so.
---@param channel string
---@return boolean
function net.can_send(channel) end

---All channels the server listens on.
---@return table[]
function net.channels() end

---The same with optional `headers`, a table of header names and string values.
---@overload fun(url: string, fn: fun(reply: table|nil, reason: string|nil))
---@param url string
---@param options table
---@param fn fun(reply: table|nil, reason: string|nil)
function web.get(url, options, fn) end

---Sends `{json = value}` as JSON, `{body = "hello", type = "text/plain"}` as bytes or `{file = {...}}` from the disk, see below. Every form accepts `headers` and `method`, which is `"POST"`, `"PUT"`, `"PATCH"` or `"DELETE"`. `"DELETE"` needs no body.
---@param url string
---@param options table
---@param fn fun(reply: table|nil, reason: string|nil)
function web.post(url, options, fn) end

---Writes values one after another. `types` is a list of words separated by spaces.
---@param types string
---@param ... any
---@return string
function bytes.pack(types, ...) end

---Reads them back. Positions count from 1, as in `string.sub`. The last result is the position after what was read, which can be the next `start`. Raises an error when the data ends too early.
---@param types string
---@param data? string
---@param start? integer
---@return any
---@return number
function bytes.unpack(types, data, start) end

---Compresses with `"zlib"` (default), `"gzip"` or `"raw"` deflate.
---@param data string
---@param kind? string
---@return string
function bytes.compress(data, kind) end

---The reverse, for up to 16 MB of `data`. `nil` when the data is damaged or larger than `limit` bytes, by default 1 MB and at most 16 MB.
---@param data string
---@param kind? string
---@param limit? integer
---@return string|nil
function bytes.decompress(data, kind, limit) end

---Base64. With `url = true` it uses `-` and `_` and no `=`.
---@param data string
---@param url? boolean
---@return string
function bytes.base64(data, url) end

---Reads both kinds.
---@param text string
---@return string|nil
function bytes.unbase64(text) end

---Two hexadecimal digits for each byte.
---@param data string
---@return string
---@return string|nil
function bytes.hex(data) end

---Two hexadecimal digits for each byte.
---@param text string
---@return string
---@return string|nil
function bytes.unhex(text) end

---1 to 65536 random bytes that are safe to use as a key. Do not use `math.random` for that.
---@param n integer
---@return string
function crypto.random(n) end

---`kind` is `"md5"`, `"sha1"`, `"sha256"`, `"sha384"` or `"sha512"`.
---@param kind string
---@param data? string
---@return string
function crypto.hash(kind, data) end

---The same with a key.
---@param kind string
---@param key? string
---@param data? string
---@return string
function crypto.hmac(kind, key, data) end

---A new X25519 key pair, 32 bytes each.
---@return any
---@return any
function crypto.keypair() end

---The 32 bytes both sides get from their own private and the other's public key. `nil` for an unusable public key. Hash the result before using it as a key.
---@param private string
---@param public? string
---@return string|nil
function crypto.agree(private, public) end

---AES-GCM. `key` is 16, 24 or 32 bytes and `nonce` 12 bytes. The result ends with the 16 byte tag. `extra` is optional and is protected against changes without being sent along. Never use a nonce twice with one key.
---@param key string
---@param nonce? string
---@param data? string
---@param extra? string
---@return string
function crypto.seal(key, nonce, data, extra) end

---The reverse. `nil` when the key is wrong or something was changed.
---@param key string
---@param nonce? string
---@param data? string
---@param extra? string
---@return string|nil
function crypto.open(key, nonce, data, extra) end

---AES-CBC with padding, Java's `AES/CBC/PKCS5Padding`. `iv` is 16 bytes. Prefer `seal` for something new.
---@param key string
---@param iv? string
---@param data? string
---@return string
---@return string|nil
function crypto.encrypt(key, iv, data) end

---AES-CBC with padding, Java's `AES/CBC/PKCS5Padding`. `iv` is 16 bytes. Prefer `seal` for something new.
---@param key string
---@param iv? string
---@param data? string
---@return string
---@return string|nil
function crypto.decrypt(key, iv, data) end

---Encrypts a short message for the owner of an RSA key, Java's `RSA/ECB/PKCS1Padding`.
---@param public string
---@param data? string
---@return string
function crypto.rsa(public, data) end

---Whether the owner of that RSA key signed `data`, Java's `SHA256withRSA`.
---@param public string
---@param data? string
---@param signature? string
---@return boolean
function crypto.verify(public, data, signature) end

---For an add-on key, follows the same rules as the `key` event. For a game control such as `"key.forward"`, gives `true` only for a player's own press while playing with no screen open. Holds from `input` and latched toggles do not count.
---@param id string
---@return boolean
function key.down(id) end

---Restores the default binding of a key declared by this add-on and saves it in Controls. Game controls and other add-ons' keys cannot be changed.
---@param id string
function key.reset(id) end

---The button name from Controls for a key of this add-on or a game key such as `"key.jump"`.
---@param id string
---@return string
function key.name(id) end

---Gives a boolean for a toggle, a number for a slider, the option number starting at 1 for a choice, or a string for a text field.
---@param id string
---@return boolean|number|string
function setting(id) end

---What was stored with `save.set`; an empty table at first.
---@return table
function save.get() end

---Stores a table for the next sessions, in `addons-data/<id>.json` of the instance. At most 1 MB. The table must be something `json.encode` accepts. The file is written at most once per second; a later call within that second is remembered and written a moment later or when the script stops.
---@param table table
function save.set(table) end

---Turns a value into JSON text. A table whose keys are exactly 1..n becomes a list, any other table must have only string keys. Functions, tables that contain themselves, `nan` and `inf` raise an error.
---@param value any
---@return string
function json.encode(value) end

---The reverse. `null` becomes `nil`. Raises an error if the text is not JSON.
---@param text string
---@return any
function json.decode(text) end

---Switches the view, like F5.
---@param n? integer
---@overload fun(n)
---@return integer
---@return any
function camera.view(n) end

---Zooms from the present value to `factor` (1 to 100). Defaults to `{time = 0.25, ease = "smooth", sensitivity = true}`. Use `1` to return.
---@param factor? number
---@param options? any
---@overload fun(factor, options)
---@return number
function camera.zoom(factor, options) end

---Multiplies the field of view by 0.1 to 2 in projection space. Values above 1 widen the view. Takes `time` and `ease`, defaults to immediate and leaves the mouse alone.
---@param factor? number
---@param options? any
---@overload fun(factor, options)
---@return number
function camera.fov(factor, options) end

---Lights up dark places. `0` leaves the game alone and `1` is full brightness everywhere. The brightness setting does not change. The Darkness effect still makes it dark.
---@param amount? number
---@param options? any
---@overload fun(amount, options)
---@return number
function camera.light(amount, options) end

---Multiplies the distance to the fog by 0.01 to 1000, also in water, lava and powder snow. `1` is normal. `options` can also hold `color = 0xRRGGBB`. Fog from Blindness and Darkness stays as it is.
---@param factor? number
---@param options? any
---@overload fun(factor, options)
---@return number
function camera.fog(factor, options) end

---The time that the sky shows: 0 is sunrise, 6000 noon, 12000 sunset and 18000 midnight. It stands still there. The sun, the moon, the stars, the light, the fog and shader packs follow. Add 24000 for every later day to choose the phase of the moon: 0 is a full moon, 96000 a new one. `camera.time(nil)` goes back to the real time.
---@param ticks? integer
---@overload fun(ticks)
---@return integer|nil
function camera.time(ticks) end

---The weather that shows, `"clear"`, `"rain"` or `"thunder"`. The sky, the light, the fog, falling rain and snow, its splashes and its sound follow. Places where it never rains stay dry. `camera.weather(nil)` goes back to the real weather.
---@param name? string
---@overload fun(name)
---@return string|nil
function camera.weather(name) end

---Moves, turns and scales the hands and what they hold in first person. See below. `camera.hand(nil)` puts them back.
---@param fields table
function camera.hand(fields) end

---Takes the camera off the player and puts it there. Without `yaw` and `pitch` it keeps looking the same way. `roll` is optional, from -180 to 180. `camera.place(nil)` puts it back.
---@param x number
---@param y? number
---@param z? number
---@param yaw? number
---@param pitch? number
---@param roll? number
function camera.place(x, y, z, yaw, pitch, roll) end

---Turns a placed camera by these degrees at once. Made for the `"turn"` event.
---@param yaw number
---@param pitch? number
function camera.turn(yaw, pitch) end

---Looks through the eyes of an entity from `world.entities()`. `false` when it is not there. `camera.follow(nil)` puts the camera back.
---@param number integer
---@return boolean
function camera.follow(number) end

---`true` while this add-on has the camera off the player. Death, a change of dimension and the loss of a followed entity end that.
---@return boolean
function camera.placed() end

---Where the camera is now, in every view.
---@return number
---@return number
---@return number
---@return number
---@return number
function camera.pos() end

---Hides or shows `"hand"`, `"outline"` (the lines around the block you point at), `"clouds"`, `"weather"` (falling rain and snow), `"sky"`, `"fire"` (the flames in front of your eyes while you burn) or `"world"`. Without `"world"` nothing of the world is drawn and no terrain is built, which leaves very little for the graphics card. Its memory stays in use. The background is black, and the HUD, the chat, all screens and the connection go on as usual. Together with `hud.show` and `options.set` this makes a window for the chat alone.
---@param part string
---@param on? boolean
function camera.show(part, on) end

---The colour of those lines, `0xRRGGBB` or `0xAARRGGBB`, and a factor for their width from 0.1 to 16. `camera.outline(nil)` gives them back.
---@param color integer
---@param width? number
function camera.outline(color, width) end

---Changes it, as F11 or the video settings would. The choice is saved.
---@param name? string
---@overload fun(name)
---@return string
function window.mode(name) end

---The mode the game opens in from now on, whatever it was closed in. With `{join = true}` it is instead the mode the game changes to, once, each time the player enters a world from the title screen or the server list. The two are kept apart. They count while this add-on is switched on, and `nil` takes one back.
---@param name string
---@param options? any
function window.start(name, options) end

---The monitors, each with `id`, `name`, `width`, `height`, `rate` and `x`, `y`, the place of its top left corner among all monitors. `current` is `true` for the one the window is on.
---@return table[]
function window.monitors() end

---The monitor to use for full screen. The choice is saved. `false` when there is no such monitor. `nil` goes back to the one the window is on, which is also used while the chosen one is unplugged.
---@param id? string
---@overload fun(): string|nil
---@return boolean
function window.monitor(id) end

---Keeps the mouse on this monitor in borderless full screen too. Exclusive full screen always does.
---@param on boolean
function window.grab(on) end

---Whether exclusive full screen is minimized when the player switches to another window. `nil` leaves it to the game.
---@param on boolean
function window.minimize(on) end

---The title of the window. `nil` gives it back.
---@param text string
function window.title(text) end

---The inside of the window in pixels.
---@return number
---@return number
function window.size() end

---Flashes the game in the taskbar until the player comes back. Does nothing while the window is in front.
function window.flash() end

---The most frames per second while another window is in front, 5 to 260. The smallest request of all add-ons wins, and it never raises the player's own limit. `nil` withdraws it.
---@param n integer
function window.background_fps(n) end

---`true` while the game window is in front. The event `"focus"` tells when that changes.
---@return boolean
function window.focused() end

---A setting of the game.
---@param name string
---@return boolean
---@return number|string
function options.get(name) end

---Changes it, as the options screen would. Takes effect with the next frame and is saved. Raises an error for a value the game does not accept.
---@param name string
---@param value? any
function options.set(name, value) end

---The limits of a number. For a setting with a fixed set of words, the list of them instead. `nil` for one that is only on or off.
---@param name string
---@return number
---@return number
function options.range(name) end

---The names of all settings a script can use.
---@return table[]
function options.names() end

---Reads up to 16 MB in one call. Missing files give `nil`. Strings can contain zero bytes.
---@param path string
---@return string|nil
function file.read(path) end

---Replaces a file. Creates missing folders.
---@param path string
---@param text? string
---@return boolean
function file.write(path, text) end

---Adds to the end, creating the file if needed.
---@param path string
---@param text? string
---@return boolean
function file.append(path, text) end

---Lists the names immediately inside a folder in sorted order. Folder names end in `/`. Use `file.list("")` for the top folder and `file.list("/")` for the folders of the instance. A missing subfolder gives `nil`. A folder of the instance can have up to 65536 entries.
---@param path? string
---@return table[]|nil
function file.list(path) end

---How many bytes the file has, also when it is too large to read. `nil` if it is missing.
---@param path string
---@return integer|nil
function file.size(path) end

---Removes one file or empty folder. Returns `false` if it was missing. With `/` in front only the kinds of files that can be written, and no folder directly in `.minecraft`.
---@param path string
---@return boolean
function file.remove(path) end

---Shows this add-on's storage folder or a folder in it in Explorer, or one of the instance as in `file.show_folder("/schematics")`. Only from a `"key"` handler or a mouse click in this add-on's own screen. `false` when the folder is missing and for a second request within a second.
---@param path? string
---@return boolean
function file.show_folder(path) end

---Sets this add-on's offset from the usual position, in whole GUI pixels from -100000 to 100000. Right and down are positive.
---@param name string
---@param dx? number
---@param dy? number
function hud.move(name, dx, dy) end

---Scales from the top left of the part. Use 0.05 to 16, or 1 to restore the size.
---@param name string
---@param factor? number
function hud.scale(name, factor) end

---Makes a part see-through, from 0 for invisible to 1 for normal. This includes whatever add-ons draw before, after or instead of it.
---@param name string
---@param amount? number
function hud.opacity(name, amount) end

---`false` hides a part. `true` lets it appear and can keep food or experience visible while riding. The game still needs something to draw. `nil` takes back what this add-on asked for.
---@param name string
---@param on? boolean
function hud.show(name, on) end

---The last drawn rectangle after moving and scaling. Gives `nil` while hidden or before the client has measured it. Ask once to start tracking.
---@param name string
---@return number
---@return number
---@return number
---@return any
function hud.box(name) end

---Uses `fn(g, x, y, w, h)` at that place in the drawing order. The rectangle includes moves and scaling. Draw in screen coordinates. Pass `nil` to give the part back.
---@param name string
---@param fn? function
function hud.replace(name, fn) end

---Uses `fn(g, x, y, w, h)` right before or right after the game draws that part, in the same layer. The rectangle is the one `hud.replace` gets. One function each per add-on and part. Pass `nil` to withdraw it.
---@param name string
---@param fn? function
function hud.before(name, fn) end

---Uses `fn(g, x, y, w, h)` right before or right after the game draws that part, in the same layer. The rectangle is the one `hud.replace` gets. One function each per add-on and part. Pass `nil` to withdraw it.
---@param name string
---@param fn? function
function hud.after(name, fn) end

---Stacks a row above the hearts (`"left"`) or above the hunger (`"right"`) and draws it with `fn(g, x, y, w, h)`. The height is 1 to 64 pixels. The game's own rows have 9.
---@param side string
---@param height? number
---@param fn? function
---@return Bar
function hud.bar(side, height, fn) end

---`false` hides the row. The rows above it come down.
---@param on boolean
function Bar:show(on) end

---Gives it another height.
---@param n integer
function Bar:height(n) end

---Takes it away for good.
function Bar:remove() end

---Adds lines to F3. `fn` returns a list of lines for the left side and one for the right side, or `nil` for a side without any. It runs when F3 is drawn, at most once per tick. The name of the add-on stands above its lines. Pass `nil` to withdraw it.
---@param fn function
function hud.debug(fn) end

---Shows a toast in the corner, like the one for an advancement. Give it a `title`, a `text` or both. `icon` is an item as in `g:item` or a picture as in `g:image`. `time` is 1 to 60 seconds, by default 5, and follows the player's notification time setting. `false` while eight toasts of this add-on are waiting for a free place.
---@param fields table
---@return boolean
function hud.toast(fields) end

---`true` while the player hides the HUD with F1. Drawings in the world stay visible then unless you check this.
---@return boolean
function hud.is_hidden() end

---`true` while F3 is open, for an add-on that wants to get out of its way.
---@return boolean
function hud.is_debug_open() end

---The size of the screen in GUI pixels.
---@return number
---@return number
function Canvas:size() end

---Text with its top left corner at `x`, `y`. `color` defaults to white, `shadow` to `true`. A line is 9 pixels high.
---@param text Styled
---@param x? number
---@param y? number
---@param color? integer
---@param shadow? boolean
---@return number
function Canvas:text(text, x, y, color, shadow) end

---The width the text would have.
---@param text Styled
---@return integer
function Canvas:width(text) end

---Draws a square face with the hat layer. Use a player name or UUID. Shows a default skin while the skin is unavailable.
---@param who string
---@param x? number
---@param y? number
---@param size? number
function Canvas:face(who, x, y, size) end

---A filled rectangle.
---@param x number
---@param y? number
---@param w? number
---@param h? number
---@param color? integer
function Canvas:fill(x, y, w, h, color) end

---A rectangle fading from the colour `top` to `bottom`.
---@param x number
---@param y? number
---@param w? number
---@param h? number
---@param top? integer
---@param bottom? integer
function Canvas:gradient(x, y, w, h, top, bottom) end

---A one pixel frame.
---@param x number
---@param y? number
---@param w? number
---@param h? number
---@param color? integer
function Canvas:outline(x, y, w, h, color) end

---A picture stretched into the rectangle. Use a picture from `client.picture`, a PNG of the add-on (`"textures/a.png"`) or a texture of the game or resource pack (`"minecraft:textures/gui/title/minecraft.png"`). `u0, v0, u1, v1` select a part of the picture as fractions from 0 to 1. The default is the whole picture.
---@param file string|Picture|Video
---@param x? number
---@param y? number
---@param w? number
---@param h? number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
function Canvas:image(file, x, y, w, h, u0, v0, u1, v1) end

---A GUI sprite of the game, for example `"hud/heart/full"`.
---@param name string
---@param x? number
---@param y? number
---@param w? number
---@param h? number
function Canvas:sprite(name, x, y, w, h) end

---An item, 16 x 16 pixels. `item` is a table from `player.item` or an id such as `"minecraft:diamond"`. With `decorations` `true` the count and the durability bar are drawn too.
---@param item table|string
---@param x? number
---@param y? number
---@param decorations? boolean
function Canvas:item(item, x, y, decorations) end

---Remember and restore what the next five set.
function Canvas:push() end

---Remember and restore what the next five set.
function Canvas:pop() end

---Shifts everything drawn afterwards.
---@param x number
---@param y? number
function Canvas:move(x, y) end

---Scales everything drawn afterwards; `y` defaults to `x`.
---@param x number
---@param y? number
function Canvas:scale(x, y) end

---Rotates everything drawn afterwards around the current origin.
---@param degrees number
function Canvas:rotate(degrees) end

---Makes everything drawn afterwards see-through, from 0 to 1. Works on items, pictures, sprites and faces too. Several multiply.
---@param amount number
function Canvas:opacity(amount) end

---With `true`, `g:fill`, `g:gradient`, `g:outline`, `g:image` and `g:sprite` invert the colours behind them, like the game's crosshair. White inverts fully, darker and see-through colours less. Where two of them overlap, the second undoes the first. Text, items and faces stay as they are.
---@param on boolean
function Canvas:invert(on) end

---Draw only inside a rectangle, and end that.
---@param x number
---@param y? number
---@param w? number
---@param h? number
function Canvas:clip(x, y, w, h) end

---Draw only inside a rectangle, and end that.
function Canvas:unclip() end

---Redraw every frame instead of every tick.
function Canvas:smooth() end

---Changes one pixel. The top left is (0, 0).
---@param x number
---@param y? number
---@param color? integer
function Picture:set(x, y, color) end

---Fills a rectangle. The whole rectangle must fit inside the picture.
---@param x number
---@param y? number
---@param w? number
---@param h? number
---@param color? integer
function Picture:fill(x, y, w, h, color) end

---Reads a pixel as `0xAARRGGBB`. A fresh pixel is 0. Setting a pixel to `0x000000` makes it solid black.
---@param x number
---@param y? number
---@return integer
function Picture:get(x, y) end

---Copies the full screenshot to the clipboard. Gives `false` on failure or after the handler returns.
---@return boolean
function Screenshot:copy() end

---Makes a picture file in the background, without writing it anywhere, and calls `fn(data)` on a later tick, for example for `web.post`. `options` may hold `kind` (`"jpg"`, the default, or `"png"`), `quality` (1 to 100 for `"jpg"`, default 85) and `width` to make a larger screenshot smaller. `fn(nil, reason)` when it fails or has more than 16 MB. `false` after the handler returns or while two are being made.
---@param options table
---@param fn? fun(data: string|nil, reason: string|nil)
---@return boolean
function Screenshot:bytes(options, fn) end

---Makes a picture for `g:image` up to the given width from 1 to 512, preserving proportions and limiting height to 512. Gives `nil` after the handler returns or when the picture allowance is used up.
---@param width integer
---@return Picture|nil
function Screenshot:picture(width) end

---A line between two points. Default width 3.
---@param x1 number
---@param y1? number
---@param z1? number
---@param x2? number
---@param y2? number
---@param z2? number
---@param color? integer
---@param width? number
function WorldCanvas:line(x1, y1, z1, x2, y2, z2, color, width) end

---An outline between opposite corners. Give a second colour to fill the box. To mark one block, use its position and add 1 to each coordinate for the other corner.
---@param x1 number
---@param y1? number
---@param z1? number
---@param x2? number
---@param y2? number
---@param z2? number
---@param color? integer
---@param fill? integer
function WorldCanvas:box(x1, y1, z1, x2, y2, z2, color, fill) end

---A label centred at that position and facing the camera. Default scale 1.
---@param text Styled
---@param x? number
---@param y? number
---@param z? number
---@param color? integer
---@param scale? number
function WorldCanvas:text(text, x, y, z, color, scale) end

---A picture with its centre at that position, `width` x `height` blocks (0.01 to 256). `file` is the same as in `g:image`. `facing` is the side it looks at: `"north"`, `"south"`, `"west"`, `"east"`, `"up"` or `"down"`. Without it the picture always faces the camera. A picture that faces up or down has its top to the north. It is visible from the front only and is always bright. Keep it 0.01 blocks away from a wall.
---@param file string|Picture|Video
---@param x? number
---@param y? number
---@param z? number
---@param facing? string
---@param width? number
---@param height? number
---@param u0? number
---@param v0? number
---@param u1? number
---@param v1? number
function WorldCanvas:image(file, x, y, z, facing, width, height, u0, v0, u1, v1) end

---A block with its corner at that position, as in `world.block`. `block` is an id or an id with states as in a command, for example `"oak_stairs[facing=east,half=top]"`. States you leave out are the usual ones. `options` can hold `alpha` from 0 to 1 (below 0.1 nothing shows), a `color` to multiply with the texture, `scale` around the middle of the block, and `light` from 0 to 15 instead of the light at that place.
---@param block string
---@param x? number
---@param y? number
---@param z? number
---@param options? any
function WorldCanvas:block(block, x, y, z, options) end

---A whole group from `client.blocks`, with its position (0, 0, 0) there. See "Groups of blocks".
---@param blocks BlockGroup
---@param x? number
---@param y? number
---@param z? number
---@param options? any
function WorldCanvas:blocks(blocks, x, y, z, options) end

---An item with its centre at that position, lit like an item in the world. `item` is the same as in `g:item`. It shows its inventory picture, faces the camera and is one block wide. `options` can hold `scale`, `light`, and `yaw`, `pitch` and `roll` to make it look in a fixed direction instead, as an item display does. Clocks and compasses show what they would show at that place.
---@param item table|string
---@param x? number
---@param y? number
---@param z? number
---@param options? any
function WorldCanvas:item(item, x, y, z, options) end

---With `true`, the following drawings show through walls. Each handler starts with `false`.
---@param on boolean
function WorldCanvas:through(on) end

---Calls the handler again on the next frame.
function WorldCanvas:smooth() end

---Puts a block at a position of the group. Positions are whole numbers from -4096 to 4095. `block` is the same as in `w:block`; `nil` takes the block away. Needs a world, so fill the group in `"join"` or later.
---@param x number
---@param y? number
---@param z? number
---@param block? string
function BlockGroup:set(x, y, z, block) end

---Takes all blocks away.
function BlockGroup:clear() end

---Starts a video. `id` is the 11 characters after `v=` in a YouTube link. `start` is in seconds. `volume` is 0 to 100, default 100, and is multiplied by the game's master volume. `captions` turns captions on in a language such as `"ko"`. `picture` makes the video a picture instead of a player on the window. It is the height in pixels, 200 to 1080, and the width is 16/9 of it. One video plays at a time, and a new one ends the old one. `nil` outside a world and when the player has refused videos.
---@param fields table
---@return Video|nil
function video.play(fields) end

---Where the player lies on the window, in GUI pixels as in `g:fill`. The video loads after the first call. It takes at least 200 x 200 pixels of the window.
---@param x number
---@param y? number
---@param w? number
---@param h? number
function Video:place(x, y, w, h) end

---Jumps, sets the volume, ends the video.
---@param seconds number
function Video:seek(seconds) end

---Jumps, sets the volume, ends the video.
---@param n integer
function Video:volume(n) end

---Jumps, sets the volume, ends the video.
function Video:stop() end

---The position in seconds. `nil` until the video has loaded.
---@return number|nil
function Video:time() end

---`"asking"`, `"loading"`, `"playing"`, `"paused"`, `"ended"`, `"failed"` or `"stopped"`. After `"failed"` the second value is the error number of YouTube's player, if there is one. 101 and 150 mean that the video may not be embedded.
---@return string
---@return integer
function Video:state() end

---The small picture of a video (320 x 180), for `g:image` and `w:image`. `nil` while it loads and when there is none. Call it each time you draw.
---@param id string
---@return string|nil
function video.thumbnail(id) end
