// Lua 에 내주는 것 가운데 게임 세계가 아닌 것: client, net, key, camera, setting, save, json
#include "script.h"
#include "../../log.h"

#include "../../app_name.h"
#include "../../chat_screen.h"
#include "../../hud_feed.h"
#include "../../hud.h"
#include "../../json.h"
#include "../../screen.h"
#include "../../version.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

namespace mc::addons::lua {
namespace {

Running& self(lua_State* l) { return script(l).owner; }
bool among(const char* set, char c) { return c && std::strchr(set, c); }
View& view(lua_State* l) {  // 붙어 있는 화면. Lua 는 화면이 있는 동안에만 돈다
    if (View* v = self(l).view()) return *v;
    throw std::runtime_error("not available now");
}

// ---- client ----
int listen(lua_State* l) {
    const auto event = std::size_t(luaL_checkoption(l, 1, nullptr, kEvents));
    if (str(l, 1, 32) != kEvents[event]) return luaL_argerror(l, 1, "unknown event");
    auto& list = script(l).handlers[event];
    luaL_checktype(l, 2, LUA_TFUNCTION);
    if (list.size() >= kHandlers) return luaL_error(l, "too many handlers for one event");
    lua_settop(l, 2);
    if (event == Script::World && list.empty() && view(l).at.watch) view(l).at.watch(true);
    list.push_back(luaL_ref(l, LUA_REGISTRYINDEX));
    if (event == Script::Setting && list.size() == 1) self(l).chosen = self(l).settings();  // 여기서부터 바뀐 것만 알린다
    if (event == Script::Item || event == Script::Tooltip) script(l).art.reset();
    if (event >= Script::Press || event == Script::Leave) self(l).hooks();
    if (event == Script::Wheel || event == Script::Chat) {
        (event == Script::Wheel ? self(l).changes.wheel : self(l).changes.filter) = true;
        self(l).refresh(false);
    }
    return 0;
}
constexpr const char* kLine = "equilient.line";
int message(lua_State* l) {
    return pushLine(l, self(l).tell(styled(l, 1, 4096))), 1;
}
int writeChat(lua_State* l) {  // 입력칸을 채우기만 한다. 보내는 것은 플레이어가 한다
    luaL_checktype(l, 1, LUA_TSTRING);
    const std::string text = str(l, 1, 1024);
    const auto units = utf16(text);
    if (units.size() > 256 || std::any_of(units.begin(), units.end(), [](char16_t c) { return c < 32 || c == 127 || c == 0xa7; })) return luaL_argerror(l, 1, "expected one line of up to 256 characters");
    Script& s = script(l);
    if (!s.inKey && !s.inClick && !s.gesture) return luaL_error(l, "chat.write requires a player click or key");
    auto& ui = view(l).at.ui;
    const auto open = [&s, &ui] {  // 게임의 다른 화면 위로는 끼어들지 않는다
        const Screen* now = ui.now ? ui.now() : nullptr;
        return !now || dynamic_cast<const ChatScreen*>(now) || mine(&s, now);
    };
    if (!s.owner.joined || !ui.chat || !ui.now || ui.game.dead() || s.stopping || s.closing || s.borrowed || !open()) return lua_pushboolean(l, 0), 1;
    s.later.push_back([&s, text, open] {  // 부른 것이 끝난 다음에. 그사이에 화면이 바뀌었을 수 있다
        const View* v = s.owner.view();
        if (!v || !s.owner.joined || !open()) return;
        if (!dynamic_cast<ChatScreen*>(v->at.ui.now()) && v->at.ui.chat) v->at.ui.chat(text);
        if (auto* chat = dynamic_cast<ChatScreen*>(v->at.ui.now())) chat->insertText(text, true);  // 방금 열었어도. 쓰다 만 글이 대신 들어 있기도 하다
    });
    return lua_pushboolean(l, 1), 1;
}
int atPoint(lua_State* l) {
    if (lua_gettop(l) != 2) return luaL_error(l, "chat.at expects x, y");
    const int x = int(range(l, 1, -1000000, 1000000)), y = int(range(l, 2, -1000000, 1000000));
    const auto& ui = view(l).at.ui;
    const auto* chat = ui.now ? dynamic_cast<const ChatScreen*>(ui.now()) : nullptr;
    return pushLine(l, chat ? chat->lineAt(x, y) : 0), 1;
}
int lineOpacity(lua_State* l) {
    const auto serial = *static_cast<std::uint64_t*>(luaL_checkudata(l, 1, kLine));
    if (lua_gettop(l) != 2) return luaL_error(l, "line:opacity: wrong argument count");
    std::optional<float> value;
    if (!lua_isnil(l, 2)) value = float(range(l, 2, 0, 1));
    auto& on = self(l);
    const auto done = [&](bool ok) { return lua_pushboolean(l, ok), 1; };
    if (auto* m = script(l).incoming; m && m->info.serial == serial && !m->edit.hide && !m->edit.removed) return shade(m->edit.shades, &on, value), done(true);
    for (auto& one : on.shows) if (auto* m = std::get_if<Hud::ChatLine>(&one); m && m->serial == serial) return shade(m->shades, &on, value), done(true);
    auto* v = on.view();
    const bool changed = v && v->at.feed && v->at.feed->hud.shadeChat(serial, &on, value);
    if (changed) v->invalidated = true;
    return done(changed);
}
// ---- 채팅의 스크롤과 보이는 줄. 채팅이 열려 있는 동안에만 ----
constexpr const char* kRow = "equilient.row";
const ChatScreen* chatOpen(lua_State* l) {
    const auto& ui = view(l).at.ui;
    return ui.now ? dynamic_cast<const ChatScreen*>(ui.now()) : nullptr;
}
int scroll(lua_State* l) {
    View& v = view(l);
    const auto* chat = chatOpen(l);
    if (!chat || !v.at.feed) return lua_pushnil(l), 1;
    Hud& hud = v.at.feed->hud;
    if (!lua_isnoneornil(l, 1)) {
        if (const auto* serial = static_cast<const std::uint64_t*>(luaL_testudata(l, 1, kLine))) {
            if (!hud.revealChat(*serial, chat->page())) return lua_pushnil(l), 1;
        } else hud.placeChat(range(l, 1, 0, 1e6), chat->page());
        v.invalidated = true;
    }
    const auto [at, most] = hud.chatPlace(chat->page());
    return lua_pushnumber(l, at), lua_pushinteger(l, most), 2;
}
std::string utf8Of(char32_t c) {
    std::u16string units;
    if (c > 0xffff) units += char16_t(0xd800 + ((c - 0x10000) >> 10)), units += char16_t(0xdc00 + (c & 1023));
    else units += char16_t(c);
    return widgets::utf8(units);
}
int rows(lua_State* l) {
    const auto* chat = chatOpen(l);
    if (!chat) return lua_pushnil(l), 1;
    lua_newtable(l);
    int n = 0;
    for (const auto& r : chat->rows()) {
        std::string text;
        for (const auto& run : *r.text) for (const char32_t c : run.text) text += utf8Of(c);
        lua_createtable(l, 0, 8);
        pushLine(l, r.serial), lua_setfield(l, -2, "line");
        lua_pushinteger(l, r.part + 1), lua_setfield(l, -2, "part");
        lua_pushlstring(l, text.data(), text.size()), lua_setfield(l, -2, "text");
        for (const auto& [key, value] : {std::pair{"x", r.x}, {"y", r.y}, {"w", r.w}, {"h", r.h}, {"scale", r.scale}}) lua_pushnumber(l, value), lua_setfield(l, -2, key);
        luaL_setmetatable(l, kRow);
        lua_rawseti(l, -2, ++n);
    }
    return 1;
}
template <bool where> int rowPlace(lua_State* l) {  // row:x_of(i), row:at(x). 줄의 글은 지금 것을 다시 찾는다
    luaL_checktype(l, 1, LUA_TTABLE);
    const double given = range(l, 2, -1e6, 1e6);
    const auto field = [&](const char* key) { lua_getfield(l, 1, key); const double v = lua_tonumber(l, -1); return lua_pop(l, 1), v; };
    const double left = field("x"), scale = field("scale");
    const int part = int(field("part")) - 1;
    lua_getfield(l, 1, "line");
    const auto* serial = static_cast<const std::uint64_t*>(luaL_testudata(l, -1, kLine));
    const View& v = view(l);
    const StyledText* text = serial && v.at.feed ? v.at.feed->hud.chatPart(*serial, part) : nullptr;
    if (!text || !v.at.ui.font || !(scale > 0)) return lua_pushnil(l), 1;
    StyledText before;
    lua_Integer byte = 1;
    double x = left;
    for (const auto& run : *text) {
        before.push_back({run.style, {}, run.back});
        for (const char32_t c : run.text) {
            const auto size = lua_Integer(utf8Of(c).size());
            before.back().text += c;
            const double next = left + v.at.ui.font->width(before) * scale;
            if constexpr (where) { if (double(byte + size) > given) return lua_pushnumber(l, x), 1; }
            else if (given < next) return lua_pushinteger(l, byte), 1;
            byte += size, x = next;
        }
    }
    if constexpr (where) lua_pushnumber(l, x);
    else lua_pushinteger(l, byte);
    return 1;
}
enum class LineOp { Get, Set, Remove };
template<LineOp op> int lineMethod(lua_State* l) {
    const auto serial = *static_cast<std::uint64_t*>(luaL_checkudata(l, 1, kLine));
    if (lua_gettop(l) != (op == LineOp::Set ? 2 : 1)) return luaL_error(l, "line:%s: wrong argument count", op == LineOp::Set ? "set" : op == LineOp::Get ? "get" : "remove");
    std::optional<Component> next;
    if constexpr (op == LineOp::Set) next = styled(l, 2, 4096);
    auto& s = script(l);
    auto* v = s.owner.view();
    const auto read = [&](const Component& text, const ChatInfo& info, const std::string& sender) {
        pushChat(l, text, info, sender, v ? v->at.ui.language : nullptr, true);
        lua_insert(l, -2), lua_setfield(l, -2, "text");
        return 1;
    };
    // 도착한 말은 마지막 처리기가 끝나야 HUD에 들어간다.
    if (auto* m = s.incoming; m && m->info.serial == serial && !m->edit.hide && !m->edit.removed) {
        if constexpr (op == LineOp::Get) {
            const auto& text = m->edit.replacement ? *m->edit.replacement : m->body;
            return read(m->edit.display ? *m->edit.display : text, m->info, m->sender);
        }
        if (next) m->edit.display = std::move(next);
        else m->edit.removed = true;
        return lua_pushboolean(l, 1), 1;
    }
    auto& queue = s.owner.shows;
    for (auto it = queue.begin(); it != queue.end(); ++it) {
        auto* m = std::get_if<Hud::ChatLine>(&*it);
        if (!m || m->serial != serial) continue;
        if constexpr (op == LineOp::Get) return read(m->text, ChatInfo{"local"}, {});
        if (next) m->text = std::move(*next);
        else queue.erase(it);
        return lua_pushboolean(l, 1), 1;
    }
    Hud* hud = v && v->at.feed ? &v->at.feed->hud : nullptr;
    if constexpr (op == LineOp::Get) {
        const auto* m = hud ? hud->chatLine(serial) : nullptr;
        if (!m) return lua_pushnil(l), 1;
        ChatInfo info{m->kind.c_str(), nullptr, m->uuid ? &*m->uuid : nullptr};
        if (info.uuid) {
            auto& players = v->at.ui.game.players;
            if (const auto it = players.find(*info.uuid); it != players.end()) return read(m->text, info, it->second.profile.string("name"));
        }
        return read(m->text, info, m->sender);
    }
    const bool changed = hud && hud->editChat(serial, std::move(next));
    if (changed) v->invalidated = true;
    return lua_pushboolean(l, changed), 1;
}
void show(lua_State* l, std::function<void(Hud&)> what) {
    if (self(l).shows.size() < 256) self(l).shows.push_back(std::move(what));  // 볼 화면이 없는 동안 끝없이 쌓이지 않게
}
int actionbar(lua_State* l) { return show(l, [c = styled(l, 1, 1024)](Hud& hud) { hud.setOverlayMessage(c); }), 0; }
int title(lua_State* l) {
    const Component main = styled(l, 1, 1024);
    Component sub;
    std::array<int, 3> times{10, 70, 20};
    if (!lua_isnoneornil(l, 2)) {
        static const char* const names[] = {"fade_in", "stay", "fade_out"};
        luaL_checktype(l, 2, LUA_TTABLE);
        if (option(l, 2, "subtitle")) sub = styled(l, -1, 1024), lua_pop(l, 1);
        for (std::size_t i = 0; i < 3; i++) if (option(l, 2, names[i])) times[i] = whole(l, -1, 0, 1200), lua_pop(l, 1);
    }
    return show(l, [=](Hud& hud) { hud.setTimes(times[0], times[1], times[2]), hud.setSubtitle(sub), hud.setTitle(main); }), 0;
}
int screen(lua_State* l) {
    const auto& now = view(l).at.ui.now;
    return lua_pushboolean(l, now ? now() != nullptr : self(l).screen), 1;
}
int time(lua_State* l) {  // true 를 주면 소수점까지
    const std::chrono::duration<double, std::milli> now = Clock::now().time_since_epoch();
    if (lua_isboolean(l, 1) && lua_toboolean(l, 1)) lua_pushnumber(l, now.count());
    else lua_pushinteger(l, lua_Integer(now.count()));
    return 1;
}
int now(lua_State* l) { return lua_pushnumber(l, double(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()) / 1000), 1; }
int front(lua_State* l) { return lua_pushboolean(l, focused(view(l).at.window)), 1; }
int date(lua_State* l) {
    const std::string format = lua_isnoneornil(l, 1) ? "%Y-%m-%d %H:%M:%S" : str(l, 1, 64);
    for (std::size_t i = 0; i < format.size(); i++)  // 모르는 글자를 주면 C 라이브러리가 프로그램을 끝낸다. 시간대 이름(%Z)은 UTF-8 이 아닐 수 있다
        if (format[i] == '%' && (++i == format.size() || !among("aAbBdHIjmMpSUwWyY%", format[i]))) return luaL_argerror(l, 1, "unknown % code");
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char text[512];
    return lua_pushlstring(l, text, std::strftime(text, sizeof text, format.c_str(), &local)), 1;
}
int fps(lua_State* l) { return lua_pushinteger(l, self(l).view() ? self(l).view()->fps : 0), 1; }
int version(lua_State* l) { return lua_pushliteral(l, APP_VERSION), lua_pushliteral(l, MC_NAME), 2; }
int copy(lua_State* l) {  // 직접 누른 키와 클릭에 답할 때만
    luaL_checktype(l, 1, LUA_TSTRING);
    const std::string text = str(l, 1, 65536);
    if (!script(l).inKey && !script(l).gesture) return luaL_error(l, "client.copy requires a player click or key");
    if (const ScreenHost& ui = view(l).at.ui; ui.copy) ui.copy(text);
    return 0;
}

// ---- net ----
std::string channel(lua_State* l) {  // 플러그인 채널의 이름. 바닐라의 것(minecraft:register, brand ...)은 쓸 수 없다
    const std::string name = str(l, 1, 255);
    const std::size_t colon = name.find(':');
    bool fine = colon != name.npos && colon > 0 && colon + 1 < name.size() && name.rfind("minecraft:", 0) != 0;
    for (std::size_t i = 0; i < name.size(); i++) fine &= i == colon || (name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') || among(i < colon ? "_.-" : "_.-/", name[i]);
    if (!fine) luaL_argerror(l, 1, "not a channel name (use \"myaddon:something\")");
    return name;
}
int send(lua_State* l) {
    Running& on = self(l);
    std::string name = channel(l), data = str(l, 2, 32767);
    if (const auto now = Clock::now(); now - on.sentAt >= std::chrono::seconds(1)) on.sentAt = now, on.sent = 0;
    const std::size_t cost = data.size() + 2048;  // 작은 것도 패킷 하나다. 틱마다 64개씩 큰 것을 보내면 1초에 40 MB 가 나간다
    const bool can = (on.joined || on.setup) && on.sends.size() < 64 && on.sent + cost <= kSendBytes;
    if (can) on.sent += cost, on.sends.emplace_back(std::move(name), std::move(data));
    return lua_pushboolean(l, can), 1;
}
int canSend(lua_State* l) {
    const std::string name = channel(l);
    const auto* heard = self(l).audience;
    return lua_pushboolean(l, heard && heard->count(name)), 1;
}
int channels(lua_State* l) {
    lua_newtable(l);
    lua_Integer n = 0;
    if (const auto* heard = self(l).audience) for (const std::string& name : *heard) lua_pushlstring(l, name.data(), name.size()), lua_rawseti(l, -2, ++n);
    return 1;
}
int hear(lua_State* l) {
    Script& s = script(l);
    const std::string name = channel(l);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    if (!s.listeners.count(name) && s.listeners.size() >= kHandlers) return luaL_error(l, "too many channels");
    auto& list = s.listeners[name];
    if (list.size() >= kHandlers) return luaL_error(l, "too many handlers for one channel");
    lua_settop(l, 2);
    list.push_back(luaL_ref(l, LUA_REGISTRYINDEX));
    if (s.owner.channels.insert(name).second) s.owner.announce(name);
    return 0;
}

// ---- key, setting ----
int resetKey(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    if (lua_gettop(l) != 1) return luaL_error(l, "key.reset expects one key");
    auto& v = view(l);
    const int i = v.binding(str(l, 1, 64));
    if (i < 0) return luaL_argerror(l, 1, "expected one of this add-on's keys");
    v.rebind(i, v.at.ui.options.keys[i].defaultKey);
    return 0;
}
int down(lua_State* l) {
    luaL_checktype(l, 1, LUA_TSTRING);
    if (lua_gettop(l) != 1) return luaL_error(l, "key.down expects one key");
    const std::string id = str(l, 1, 128);
    if (id.rfind("key.", 0) == 0 && id.rfind("key.addon.", 0) != 0) {
        const auto& ui = view(l).at.ui;
        const auto& keys = ui.options.keys;
        const int i = keys.find(id);
        if (i < 0) return luaL_argerror(l, 1, "unknown control");
        const auto& k = keys[i];
        const auto& r = self(l);
        const Screen* over = ui.now ? ui.now() : nullptr;
        const bool playing = r.joined && (ui.now ? !over || (over->ownKeys() && !over->textArea() && mine(&script(l), over)) : !r.screen);
        return lua_pushboolean(l, playing && k.key && (ui.playerDown ? ui.playerDown(k.key) : !k.toggle && k.down)), 1;
    }
    bool known = false;
    const bool held = view(l).down(id, known);
    return known ? (lua_pushboolean(l, held), 1) : luaL_argerror(l, 1, "this add-on has no such key (addon.json)");
}
int setting(lua_State* l) {
    const std::string id = str(l, 1, 64);
    const Options& options = view(l).at.ui.options;
    for (const Loaded::Option& o : self(l).package.options) {
        if (o.id != id) continue;
        if (o.kind == Setting::TextRow) {
            const auto& text = options.extraText.at(o.saved);
            if (o.secret) hideFromLog(o.saved, text);
            lua_pushlstring(l, text.data(), text.size());
        } else if (o.kind == Setting::Toggle) lua_pushboolean(l, options.extra(o.saved) != 0);
        else lua_pushinteger(l, options.extra(o.saved));
        return 1;
    }
    return luaL_argerror(l, 1, "this add-on has no such setting (addon.json)");
}

// ---- json ----
void quote(lua_State* l, std::string& out, const char* text, std::size_t size) {
    if (out.size() + size > 4 * kSaved) luaL_error(l, "json: too large");  // 글자 하나가 여섯으로 는다. 이 글은 Lua 의 메모리 한도 밖에 있다
    out += '"';
    for (std::size_t i = 0; i < size; i++) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        char code[8];
        if (c == '"' || c == '\\') out += '\\', out += char(c);
        else if (c < 0x20 || c == 0x7f) std::snprintf(code, sizeof code, "\\u%04x", c), out += code;
        else out += char(c);
    }
    out += '"';
}
// seen: 지금 풀고 있는 표들 (스택의 자리). 자기를 담은 표는 끝나지 않는다. 메타메서드를 부르지 않아 Lua 의 코드가 끼어들지 않는다
void encode(lua_State* l, int index, int seen, std::string& out, int depth) {
    if (out.size() > 4 * kSaved) luaL_error(l, "json: too large");
    luaL_checkstack(l, 8, "json");
    index = lua_absindex(l, index);
    switch (lua_type(l, index)) {
    case LUA_TNIL: out += "null"; return;
    case LUA_TBOOLEAN: out += lua_toboolean(l, index) ? "true" : "false"; return;
    case LUA_TNUMBER: {
        char text[40] = "";
        if (lua_isinteger(l, index)) std::snprintf(text, sizeof text, "%lld", static_cast<long long>(lua_tointeger(l, index)));
        else if (const double v = lua_tonumber(l, index); std::isfinite(v)) std::snprintf(text, sizeof text, "%.17g", v);
        else luaL_error(l, "json: cannot write nan or inf");
        out += text;
        return;
    }
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(l, index, &size);
        return quote(l, out, text, size);
    }
    case LUA_TTABLE: break;
    default: luaL_error(l, "json: cannot write a %s", luaL_typename(l, index));
    }
    lua_pushvalue(l, index);
    if (lua_rawget(l, seen) != LUA_TNIL || depth > 64) luaL_error(l, "json: a table contains itself or is nested too deep");
    lua_pop(l, 1);
    lua_pushvalue(l, index), lua_pushboolean(l, 1), lua_rawset(l, seen);
    lua_Integer count = 0, last = 0;
    bool list = true;
    for (lua_pushnil(l); lua_next(l, index); lua_pop(l, 1)) count++, list = list && lua_isinteger(l, -2) && lua_tointeger(l, -2) >= 1, last = list ? std::max(last, lua_tointeger(l, -2)) : 0;
    if (count && list && last == count) {  // 열쇠가 꼭 1..n 이면 배열
        out += '[';
        for (lua_Integer i = 1; i <= count; i++) out.append(i > 1, ','), lua_rawgeti(l, index, i), encode(l, -1, seen, out, depth + 1), lua_pop(l, 1);
        out += ']';
    } else {
        out += '{';
        bool first = true;
        for (lua_pushnil(l); lua_next(l, index); lua_pop(l, 1)) {
            if (lua_type(l, -2) != LUA_TSTRING) luaL_error(l, "json: a table must be a list (1..n) or have only text keys");
            std::size_t size = 0;
            const char* key = lua_tolstring(l, -2, &size);
            out.append(!std::exchange(first, false), ','), quote(l, out, key, size), out += ':', encode(l, -1, seen, out, depth + 1);
        }
        out += '}';
    }
    lua_pushvalue(l, index), lua_pushnil(l), lua_rawset(l, seen);
}
void decode(lua_State* l, const Json& j) {  // 깊이는 Json::parse 가 막는다
    luaL_checkstack(l, 4, "json");
    switch (j.type) {
    case Json::Type::Null: return lua_pushnil(l);
    case Json::Type::Bool: return lua_pushboolean(l, j.boolean());
    case Json::Type::String: return void(lua_pushlstring(l, j.string().data(), j.string().size()));
    case Json::Type::Number:
        if (const double v = j.number(); v == std::floor(v) && std::abs(v) < 9e15) return lua_pushinteger(l, lua_Integer(v));
        else return lua_pushnumber(l, v);
    case Json::Type::Array:
        lua_createtable(l, int(std::min<std::size_t>(j.items().size(), 1024)), 0);
        for (std::size_t i = 0; i < j.items().size(); i++) decode(l, j.items()[i]), lua_rawseti(l, -2, lua_Integer(i + 1));
        return;
    case Json::Type::Object:
        lua_createtable(l, 0, int(std::min<std::size_t>(j.fields().size(), 1024)));
        for (const auto& [key, value] : j.fields()) lua_pushlstring(l, key.data(), key.size()), decode(l, value), lua_rawset(l, -3);
        return;
    }
}
int jsonEncode(lua_State* l) {
    luaL_checkany(l, 1);
    std::string out;
    return json(l, 1, out), lua_pushlstring(l, out.data(), out.size()), 1;
}
int jsonDecode(lua_State* l) { return unjson(l, str(l, 1, 4 * kSaved)), 1; }

// ---- save ----
std::filesystem::path saved(lua_State* l) {
    const std::filesystem::path& home = view(l).at.home;
    if (home.empty()) throw std::runtime_error("save: no instance folder");
    return home / "addons-data" / (std::string(self(l).package.addon.id) + ".json");
}
int saveGet(lua_State* l) {
    Script& s = script(l);
    if (!s.kept) {
        s.store = saved(l), s.kept.emplace();
        if (!readSaved(s, *s.kept)) s.kept->clear();
    }
    try {
        if (!s.kept->empty()) return unjson(l, *s.kept), 1;
    } catch (const JsonError&) {}  // 손으로 고치다 깨진 파일: 빈 것으로 본다
    return lua_newtable(l), 1;
}
int saveSet(lua_State* l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    Script& s = script(l);
    std::string text;
    json(l, 1, text);
    if (text.size() > kSaved) return luaL_error(l, "save: more than 1 MB");
    if (s.kept && *s.kept == text) return 0;  // 같은 것은 다시 적지 않는다
    s.store = saved(l), s.kept = std::move(text), s.unsaved = true;
    if (flush(s, false)) return 0;
    s.kept.reset();  // 적지 못했다. 같은 표를 다시 주면 다시 적어 보게 디스크의 것으로 돌아간다
    return luaL_error(l, "save: could not write");
}

}  // namespace

// 부를 때마다 적으면 한 번의 부름이 디스크를 수십 번 쓴다. 1초에 한 번만 적고, 미룬 것은 View::frame 과 ~Script 가 적는다.
// 예외 없이 한다: 예외의 글에는 파일의 온전한 길(윈도우 사용자 이름)이 있고 그 글은 애드온이 읽는다
bool flush(Script& s, bool now) {
    if (!s.unsaved || (!now && Clock::now() - s.wrote < std::chrono::seconds(1))) return true;
    s.unsaved = false, s.wrote = Clock::now();
    const bool fine = writeSaved(s);
    if (!fine) s.kept.reset(), logWarn("Add-on %s: save could not be written", s.owner.package.addon.id);
    return fine;
}

void json(lua_State* l, int index, std::string& out) {
    index = lua_absindex(l, index);
    lua_newtable(l);
    encode(l, index, lua_gettop(l), out, 0);
    lua_pop(l, 1);
}
void unjson(lua_State* l, const std::string& text) { decode(l, Json::parse(text)); }

void pushLine(lua_State* l, std::uint64_t serial) {
    if (!serial) return lua_pushnil(l);
    *static_cast<std::uint64_t*>(lua_newuserdatauv(l, sizeof serial, 0)) = serial;
    luaL_setmetatable(l, kLine);
}
void openJson(lua_State* l) { library(l, "json", {{"encode", safe<jsonEncode>}, {"decode", safe<jsonDecode>}}); }
void openClient(lua_State* l) {
    library(l, "client", {{"on", safe<listen>}, {"time", safe<time>}, {"now", safe<now>}, {"date", safe<date>}, {"fps", safe<fps>}, {"version", safe<version>}, {"copy", safe<copy>}});
    luaL_newmetatable(l, kLine);
    lua_pushcfunction(l, [](lua_State* state) -> int {
        const auto* a = static_cast<const std::uint64_t*>(luaL_testudata(state, 1, kLine));
        const auto* b = static_cast<const std::uint64_t*>(luaL_testudata(state, 2, kLine));
        lua_pushboolean(state, a && b && *a == *b);
        return 1;
    });
    lua_setfield(l, -2, "__eq");
    lua_createtable(l, 0, 4);
    lua_pushcfunction(l, safe<lineOpacity>), lua_setfield(l, -2, "opacity");
    lua_pushcfunction(l, safe<lineMethod<LineOp::Get>>), lua_setfield(l, -2, "get");
    lua_pushcfunction(l, safe<lineMethod<LineOp::Set>>), lua_setfield(l, -2, "set");
    lua_pushcfunction(l, safe<lineMethod<LineOp::Remove>>), lua_setfield(l, -2, "remove");
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable"), lua_pop(l, 1);
    library(l, "chat", {{"show", safe<message>}, {"at", safe<atPoint>}, {"write", safe<writeChat>}, {"scroll", safe<scroll>}, {"rows", safe<rows>}});
    luaL_newmetatable(l, kRow);
    lua_createtable(l, 0, 2);
    lua_pushcfunction(l, safe<rowPlace<false>>), lua_setfield(l, -2, "at");
    lua_pushcfunction(l, safe<rowPlace<true>>), lua_setfield(l, -2, "x_of");
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable"), lua_pop(l, 1);
    library(l, "hud", {{"title", safe<title>}, {"actionbar", safe<actionbar>}});
    library(l, "screen", {{"is_open", safe<screen>}});
    library(l, "window", {{"focused", safe<front>}});
    library(l, "net", {{"send", safe<send>}, {"on", safe<hear>}, {"can_send", safe<canSend>}, {"channels", safe<channels>}});
    library(l, "key", {{"down", safe<down>}, {"reset", safe<resetKey>}});
    library(l, "save", {{"get", safe<saveGet>}, {"set", safe<saveSet>}});
    openJson(l);
    library(l, nullptr, {{"setting", safe<setting>}});
}

}  // namespace mc::addons::lua
