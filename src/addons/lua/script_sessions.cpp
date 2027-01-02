// Lua 의 sessions: 한 창에서 서버 여럿 (docs/ADDONS.md 의 Sessions). 접속과 화면은 본체(src/tabs.cpp)가 맡고 여기서는 시키고 듣기만 한다
#include "script.h"
#include "../../options.h"
#include "../../screen.h"
#include "../addons.h"

#include <climits>
#include <cmath>

namespace mc::addons::lua {
namespace {

constexpr const char* kSession = "equilient.session";

// 세션 하나: 지금의 모습을 적은 표. 함수는 sessions.show(s) 로도 s:show() 로도 부른다
int push(lua_State* l, const Tab& t) {
    const auto text = [&](const char* key, const std::string& value) { lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key); };
    lua_createtable(l, 0, 9);
    lua_pushinteger(l, t.id), lua_setfield(l, -2, "id");
    text("name", t.name), text("address", t.address), text("state", t.state);
    lua_pushboolean(l, t.front), lua_setfield(l, -2, "front");
    if (t.replay) lua_pushboolean(l, 1), lua_setfield(l, -2, "replay");
    if (t.window) lua_pushboolean(l, 1), lua_setfield(l, -2, "window");
    lua_pushinteger(l, t.unread), lua_setfield(l, -2, "unread");
    if (!t.reason.empty()) text("reason", t.reason);
    if (!t.previous.empty()) text("previous", t.previous);
    if (!t.origin.empty()) text("origin", t.origin);
    luaL_setmetatable(l, kSession);
    return 1;
}
int which(lua_State* l) {  // 번호나 세션
    if (lua_istable(l, 1)) {
        if (!option(l, 1, "id")) luaL_argerror(l, 1, "expected a session");
        lua_replace(l, 1);
    }
    return int(std::clamp<lua_Integer>(luaL_checkinteger(l, 1), 0, INT_MAX));  // 없는 번호는 없는 세션일 뿐이다
}
template <class Test> int found(lua_State* l, Test test) {
    if (TabHost::now) for (const Tab& t : TabHost::now->list()) if (test(t)) return push(l, t);
    return lua_pushnil(l), 1;
}
std::optional<Tab> find(int id) {
    if (TabHost::now) for (Tab& t : TabHost::now->list()) if (t.id == id) return std::move(t);
    return std::nullopt;
}
int answer(lua_State* l, bool ok) { return lua_pushboolean(l, ok), 1; }

// sessions.open 의 둘째 인자 {options = {...}, packs = {...}, shaders = false}: 그 세션이 앞에 있는 동안만의 것
TabHost::Own ownOf(lua_State* l, int at, const std::filesystem::path& home) {
    TabHost::Own out;
    if (lua_isnoneornil(l, at) || lua_type(l, at) == LUA_TNUMBER) return out;  // open(address:gsub(" ", "")) 는 바꾼 수까지 넘긴다
    luaL_checktype(l, at, LUA_TTABLE);
    if (option(l, at, "options")) {
        luaL_argcheck(l, lua_istable(l, -1), at, "'options' must be a table of settings");
        const int table = lua_gettop(l);
        for (lua_pushnil(l); lua_next(l, table); lua_pop(l, 1)) {
            const int value = lua_gettop(l);
            const std::string name = optionName(l, value - 1, at);
            if (name == "graphicsPreset") luaL_argerror(l, at, "'graphicsPreset' stands for many settings. Name those you want");
            out.emplace_back(name, optionValue(l, value, name, at));
        }
        lua_pop(l, 1);
    }
    if (option(l, at, "packs")) {
        luaL_argcheck(l, lua_istable(l, -1) && lua_rawlen(l, -1) <= 64, at, "'packs' must be a list of up to 64 names");
        std::vector<std::string> ids;
        const int table = lua_gettop(l);
        lua_Integer keys = 0;
        for (lua_pushnil(l); lua_next(l, table); lua_pop(l, 1)) keys++;
        luaL_argcheck(l, keys == lua_Integer(lua_rawlen(l, table)), at, "'packs' must be a list of names");
        for (lua_Integer i = 1, n = lua_Integer(lua_rawlen(l, table)); i <= n; i++, lua_pop(l, 1)) {
            lua_rawgeti(l, table, i);
            luaL_argcheck(l, lua_type(l, -1) == LUA_TSTRING, at, "'packs' must be a list of names");
            std::string name = str(l, lua_gettop(l), 255);
            if (name == "programmer_art" || name == "high_contrast") { ids.push_back(name); continue; }
            if (name.compare(0, 5, "file/") == 0) name.erase(0, 5);   // options.txt 에 적히는 모양
            if (!name.empty() && name.back() == '/') name.pop_back();  // file.list 가 주는 폴더의 모양
            std::error_code none;
            const bool plain = !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == name.npos;
            if (!plain || !std::filesystem::exists(home / "resourcepacks" / std::filesystem::u8path(name), none)) luaL_argerror(l, at, ("no resource pack named '" + name + "'").c_str());
            ids.push_back("file/" + name);
        }
        lua_pop(l, 1);
        // 만든 버전이 달라도 쓰겠다고 한 것으로 친다. 팩 화면에서 물음에 답한 것과 같다
        out.emplace_back("resourcePacks", Options::packList(ids)), out.emplace_back("incompatibleResourcePacks", Options::packList(ids));
    }
    if (option(l, at, "shaders")) {
        luaL_argcheck(l, lua_isboolean(l, -1), at, "'shaders' must be true or false");
        const bool on = lua_toboolean(l, -1) != 0;
        if (addons::on("shaders")) out.emplace_back("equilient.shaders", on ? "true" : "false");
        else if (on) luaL_argerror(l, at, "the add-on Shaders is switched off");
        lua_pop(l, 1);
    }
    return out;
}
int open(lua_State* l) {
    Script& s = script(l);
    const std::string address = lua_isnoneornil(l, 1) ? std::string() : str(l, 1, 255);
    if (!lua_isnoneornil(l, 1) && address.find_first_not_of(" \t") == address.npos) return luaL_argerror(l, 1, "an address is expected");
    if (!s.inKey && !s.inClick && !s.gesture) return luaL_error(l, "sessions.open requires a key or click");
    const View* v = s.owner.view();
    TabHost::Own own = ownOf(l, 2, v ? v->at.home : std::filesystem::path());
    Tab t;
    t.id = TabHost::now ? TabHost::now->open(address, std::move(own)) : 0;
    t.name = t.address = address, t.state = "connecting";
    return t.id ? push(l, t) : (lua_pushnil(l), 1);
}
int list(lua_State* l) {
    lua_newtable(l);
    if (!TabHost::now) return 1;
    int n = 0;
    for (const Tab& t : TabHost::now->list()) push(l, t), lua_rawseti(l, -2, ++n);
    return 1;
}
int get(lua_State* l) { return found(l, [id = which(l)](const Tab& t) { return t.id == id; }); }
int current(lua_State* l) { return found(l, [](const Tab& t) { return t.front; }); }
int show(lua_State* l) { const int id = which(l); return answer(l, TabHost::now && TabHost::now->show(id)); }
int close(lua_State* l) { const int id = which(l); return answer(l, TabHost::now && TabHost::now->close(id)); }
int reconnect(lua_State* l) {
    const int id = which(l);
    if (!lua_isnoneornil(l, 2)) luaL_checktype(l, 2, LUA_TTABLE);
    const auto wants = [&](const char* name) { return lua_istable(l, 2) && option(l, 2, name) && lua_toboolean(l, -1); };
    const bool origin = wants("origin"), previous = wants("previous");
    const Script& s = script(l);
    if ((origin || previous) && !s.inKey && !s.inClick && !s.gesture) if (const auto t = find(id); t && t->front) return answer(l, false);  // 놀던 서버를 떠나는 것은 플레이어가 누른 때에만
    return answer(l, TabHost::now && TabHost::now->reconnect(id, origin, previous));
}

int chat(lua_State* l) {  // 앞에 있는 것이면 chat.send 와 같다. 세는 것도 함께 센다
    Running& on = script(l).owner;
    const auto t = find(which(l));
    std::string text = str(l, 2, 4096);
    if (!t || text.empty() || on.says.size() >= kSaid) return answer(l, false);
    if (const auto now = Clock::now(); now - on.saidAt >= std::chrono::seconds(1)) on.saidAt = now, on.said = 0;
    if (on.said >= kSaid) return answer(l, false);
    if (!t->front) return answer(l, TabHost::now->say(t->id, text) && ++on.said);
    if (!on.joined) return answer(l, false);
    return on.said++, on.says.push_back(std::move(text)), answer(l, true);
}
int volume(lua_State* l) {
    const auto t = find(which(l));
    if (lua_isnoneornil(l, 2)) return t ? lua_pushnumber(l, t->volume) : lua_pushnil(l), 1;
    const double value = range(l, 2, 0, 1);
    return answer(l, t && TabHost::now->volume(t->id, value));
}
int rename(lua_State* l) {
    const int id = which(l);
    const std::string name = lua_isnoneornil(l, 2) ? std::string() : str(l, 2, 64);
    return answer(l, TabHost::now && TabHost::now->rename(id, name));
}
int move(lua_State* l) {
    const int id = which(l), place = integer(l, 2, 1, 64);
    return answer(l, TabHost::now && TabHost::now->move(id, place - 1));
}
// ---- 다시 보기의 시계. 서버와 이어진 세션이면 nil ----
Reel* reel(lua_State* l) { const int id = which(l); return TabHost::now ? TabHost::now->reel(id) : nullptr; }
int time(lua_State* l) {  // 자리와, 옮겨 가는 중이면 가는 곳. 옮기는 일은 본체가 이 함수 밖에서 나눠 한다
    Reel* r = reel(l);
    if (!r) return lua_pushnil(l), 1;
    if (!lua_isnoneornil(l, 2)) r->goal = std::min(range(l, 2, 0, 1e6), r->length);
    lua_pushnumber(l, r->time);
    return r->goal ? lua_pushnumber(l, *r->goal) : lua_pushnil(l), 2;
}
int speed(lua_State* l) {
    Reel* r = reel(l);
    if (!r) return lua_pushnil(l), 1;
    if (!lua_isnoneornil(l, 2)) r->speed = range(l, 2, 0, 16);
    return lua_pushnumber(l, r->speed), 1;
}
int length(lua_State* l) {
    const Reel* r = reel(l);
    return r ? lua_pushnumber(l, r->length) : lua_pushnil(l), 1;
}

// ---- 영상으로. 한 장씩 그려 적는 일은 본체가 한다 (film.h) ----
constexpr const char* kFilm = "equilient.film";
int film(lua_State* l) {
    Script& s = script(l);
    const auto t = find(which(l));
    luaL_checktype(l, 2, LUA_TTABLE);
    if (!s.inKey && !s.inClick && !s.gesture) return luaL_error(l, "session:export requires a key or click");
    auto order = std::make_shared<FilmOrder>();
    const auto number = [&](const char* key, int& value, int least, int most) { value = int(std::lround(numberField(l, 2, key, least, most, value))); };
    if (!option(l, 2, "file") || lua_type(l, -1) != LUA_TSTRING) return luaL_error(l, "file: a name is expected");
    const std::string name = str(l, -1, 1024);
    if (!dataName(name) || !dataName(name + ".mp4")) return luaL_error(l, "file: invalid name");
    if (!option(l, 2, "frames")) return luaL_error(l, "frames: a number is expected");
    number("frames", order->frames, 1, 10000000), number("fps", order->fps, 1, 240), number("width", order->width, 64, 7680), number("height", order->height, 64, 4320);
    if (order->width % 2 || order->height % 2) return luaL_error(l, "width and height have to be even");
    order->bitrate = std::clamp(int(std::lround(order->width * double(order->height) * order->fps * .16 / 1e6)), 2, 200);
    number("bitrate", order->bitrate, 1, 400);
    if (option(l, 2, "hud")) order->hud = lua_toboolean(l, -1) != 0;
    if (option(l, 2, "sound")) order->sound = lua_toboolean(l, -1) != 0;
    int fn = LUA_NOREF;
    if (option(l, 2, "frame")) luaL_checktype(l, -1, LUA_TFUNCTION), fn = luaL_ref(l, LUA_REGISTRYINDEX);
    const auto refuse = [&](const char* why) { return luaL_unref(l, LUA_REGISTRYINDEX, fn), lua_pushnil(l), lua_pushstring(l, why), 2; };
    Reel* r = t && t->front && s.owner.joined ? TabHost::now->reel(t->id) : nullptr;
    if (!r) return refuse("not playing a recording");
    if ((r->film && !r->film->cancel) || std::any_of(s.films.begin(), s.films.end(), [](const auto& f) { return f.second->state == FilmOrder::kSaving; })) return refuse("already exporting");  // 앞의 것을 다 적기 전에는 그림을 더 쌓지 않는다
    const auto folder = s.owner.view()->at.home / "replays" / "video";
    std::error_code none;
    std::filesystem::create_directories(folder, none);
    order->file = folder / std::filesystem::u8path(name + ".mp4");
    if (!std::filesystem::is_directory(folder, none)) return refuse("the folder could not be made");
    if (std::filesystem::exists(std::filesystem::symlink_status(order->file, none))) return refuse("name taken");
    if (const auto space = std::filesystem::space(folder, none); !none && space.available < 64u << 20) return refuse("no space");
    if (Script* const on = &s; fn != LUA_NOREF) {
        const std::shared_ptr<void> hold(nullptr, [on, fn](void*) { on->forget(fn); });  // 다 찍으면 함수를 놓는다
        order->frame = [on, hold, fn](int i, std::optional<double>& at) {
            const bool ok = on->call([&](lua_State* l) {
                lua_rawgeti(l, LUA_REGISTRYINDEX, fn), lua_pushinteger(l, i);
                on->shooting = true, lua_call(l, 1, 1), on->shooting = false;
                if (!lua_isnil(l, -1)) at = range(l, -1, 0, 1e6);
            });
            on->shooting = false;
            return ok && !on->off;
        };
    }
    static int made = 0;
    const int id = *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = ++made;
    luaL_setmetatable(l, kFilm);
    s.films[id] = r->film = std::move(order);  // 손잡이가 언제 결과를 물을지 모르니 지우지 않는다. 키를 눌러 켜는 것이라 몇 되지 않는다
    return 1;
}
std::shared_ptr<FilmOrder> mine(lua_State* l) {  // 다른 표의 것이면 오류다
    const auto& films = script(l).films;
    const auto it = films.find(*static_cast<int*>(luaL_checkudata(l, 1, kFilm)));
    return it == films.end() ? nullptr : it->second;
}
int filmProgress(lua_State* l) { const auto f = mine(l); return f ? (lua_pushinteger(l, f->done), lua_pushinteger(l, f->frames), 2) : (lua_pushnil(l), 1); }
int filmState(lua_State* l) { const auto f = mine(l); return f ? (void)lua_pushlstring(l, f->state.data(), f->state.size()) : lua_pushnil(l), 1; }
int filmCancel(lua_State* l) {
    const auto f = mine(l);
    if (!f || (f->state != FilmOrder::kExporting && f->state != FilmOrder::kSaving)) return answer(l, false);
    return f->fail("cancelled"), answer(l, true);
}

int bar(lua_State* l) {
    luaL_checktype(l, 1, LUA_TBOOLEAN);
    script(l).owner.changes.bar = lua_toboolean(l, 1) != 0;
    return script(l).owner.refresh(false), 0;
}
int picture(lua_State* l) {
    const int id = which(l);
    TabPicture how;
    if (!lua_isnoneornil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        const auto number = [&](const char* key, int& value, int least, int most) { if (option(l, 2, key)) value = whole(l, -1, least, most), lua_pop(l, 1); };
        if (option(l, 2, "live")) how.live = lua_toboolean(l, -1), lua_pop(l, 1);
        number("width", how.width, 16, 1280), number("height", how.height, 16, 720), number("distance", how.distance, 2, 16), number("fps", how.fps, 1, 60);
    }
    const std::string name = TabHost::now ? TabHost::now->picture(id, how) : std::string();
    return name.empty() ? lua_pushnil(l) : (void)lua_pushlstring(l, name.data(), name.size()), 1;
}

int detach(lua_State* l) {  // 보기만 하는 창. 그 안에서 노는 창은 없다
    const int id = which(l);
    luaL_checktype(l, 2, LUA_TTABLE);
    TabWindow how;
    const bool view = option(l, 2, "view") && lua_isboolean(l, -1) && lua_toboolean(l, -1);
    lua_settop(l, 2);
    luaL_argcheck(l, view, 2, "only windows to look at can be opened. Say {view = true}");
    const auto number = [&](const char* key, int& value, int least, int most) { return option(l, 2, key) && (value = whole(l, -1, least, most), lua_pop(l, 1), true); };
    std::pair<int, int> at;
    const bool x = number("x", at.first, -32768, 32767), y = number("y", at.second, -32768, 32767);
    luaL_argcheck(l, x == y, 2, "'x' and 'y' belong together");
    if (x) how.at = at;
    number("width", how.width, 160, 7680), number("height", how.height, 90, 4320), number("distance", how.distance, 2, 32), number("fps", how.fps, 1, 240);
    if (option(l, 2, "hud")) how.hud = lua_toboolean(l, -1), lua_pop(l, 1);
    const std::string why = TabHost::now ? TabHost::now->detach(id, how) : "closed";
    if (why.empty()) return answer(l, true);
    return lua_pushboolean(l, 0), lua_pushlstring(l, why.data(), why.size()), 2;
}
int attach(lua_State* l) {
    const int id = which(l);
    return answer(l, TabHost::now && TabHost::now->attach(id));
}

template <class Push> void tell(Script::Event what, Push&& arguments) {
    for (Running* r = runningHead; r; r = r->next)
        if (Script* s = r->script.get(); s && !r->stale && r->view() && s->wants(what)) s->fire(what, arguments);
}

}  // namespace

int pushSession(lua_State* l, const Tab& tab) { return push(l, tab); }
void sessionEvent(const char* kind, const Tab& tab) {
    tell(Script::Session, [&](lua_State* l) { return push(l, tab), lua_pushstring(l, kind), lua_setfield(l, -2, "kind"), 1; });
}
void sessionChat(const Tab& tab, const Component& text, const ChatInfo& info, const std::string& sender, const Language* language) {
    tell(Script::SessionChat, [&](lua_State* l) { return push(l, tab), pushChat(l, text, info, sender, language), 3; });
}
void sessionTitle(const Tab& tab, const char* kind, const Component& text, const Language* language) {
    tell(Script::SessionTitle, [&](lua_State* l) {
        const std::string shown = plain(text, language);
        return push(l, tab), lua_pushstring(l, kind), lua_pushlstring(l, shown.data(), shown.size()), 3;
    });
}

// 묻는 것마다 표의 목록을 돌려준다: {{text = , checked = , on = }, ...}
std::vector<TabItem> sessionMenu(const Tab& tab) {
    static int number = 0;
    ScreenLock lock;
    std::vector<TabItem> all;
    ++number;
    for (Running* r = runningHead; r; r = r->next) {
        Script* s = r->script.get();
        if (!s || r->stale || !r->view() || !s->wants(Script::SessionMenu)) continue;
        s->asked = number;
        const auto since = Script::now();
        for (std::size_t i = 0; i < s->handlers[Script::SessionMenu].size() && !s->off; i++) if (const auto had = all.size(); !s->call([&](lua_State* l) {
            if (!i) for (const int fn : std::exchange(s->choices, {})) luaL_unref(l, LUA_REGISTRYINDEX, fn);
            lua_rawgeti(l, LUA_REGISTRYINDEX, s->handlers[Script::SessionMenu][i]), push(l, tab), lua_call(l, 1, 1);
            if (lua_isnil(l, -1)) return;
            if (!lua_istable(l, -1)) luaL_error(l, "\"session_menu\" expects a list of items or nothing");
            const int list = lua_gettop(l), n = int(luaL_len(l, list));
            if (int(s->choices.size()) + n > 16) luaL_error(l, "a session menu can have 16 items of an add-on");
            for (int k = 1; k <= n; k++) {
                if (lua_rawgeti(l, list, k) != LUA_TTABLE) luaL_error(l, "\"session_menu\": item %d is not a table", k);
                const int item = lua_gettop(l);
                TabItem one;
                if (!option(l, item, "text")) luaL_error(l, "\"session_menu\": item %d has no text", k);
                one.text = styled(l, -1, 256);
                if (option(l, item, "checked")) one.checked = lua_toboolean(l, -1) != 0;
                if (!option(l, item, "on") || !lua_isfunction(l, -1)) luaL_error(l, "\"session_menu\": item %d has no function \"on\"", k);
                const std::size_t at = s->choices.size();
                s->choices.push_back(luaL_ref(l, LUA_REGISTRYINDEX));
                one.run = [r, at, turn = number] {
                    for (Running* x = runningHead; x; x = x->next) if (Script* now = x == r ? x->script.get() : nullptr; now && !now->off && x->view() && now->asked == turn) {
                        const bool prior = std::exchange(now->gesture, true);  // 플레이어가 누른 것이다
                        now->call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, now->choices[at]), lua_call(l, 0, 0); });
                        return void(now->gesture = prior);
                    }
                };
                all.push_back(std::move(one)), lua_settop(l, list);
            }
        }, Script::left(since))) all.resize(had);  // 도중에 오류가 난 것의 줄은 넣지 않는다
    }
    return all;
}

// ---- transfer: 이 세션의 앞에 넘어갈지 묻는 화면이 떠 있는 동안 ----
TransferAsk* question(lua_State* l) {
    auto& r = script(l).owner;
    const auto* v = r.joined ? r.view() : nullptr;
    return v && v->at.ui.now ? dynamic_cast<TransferAsk*>(v->at.ui.now()) : nullptr;
}
int target(lua_State* l) {
    if (const auto* q = question(l)) lua_pushstring(l, q->target.c_str());
    else lua_pushnil(l);
    return 1;
}
int go(lua_State* l) {
    if (!lua_isnoneornil(l, 1)) luaL_checktype(l, 1, LUA_TTABLE);
    const bool quiet = lua_istable(l, 1) && option(l, 1, "quiet") && lua_toboolean(l, -1);
    auto* q = question(l);
    return lua_pushboolean(l, q && q->choose(quiet)), 1;
}
int stay(lua_State* l) {
    auto* q = question(l);
    return lua_pushboolean(l, q && q->choose(3)), 1;
}
int cancel(lua_State* l) {
    auto* q = question(l);
    return lua_pushboolean(l, q && q->choose(2)), 1;
}
int status(lua_State* l) {
    auto* q = question(l);
    const auto s = q ? q->status() : TransferAsk::Status{};
    if (!s.known) return lua_pushnil(l), 1;
    lua_createtable(l, 0, 6);
    lua_pushboolean(l, s.online), lua_setfield(l, -2, "online");
    const std::pair<const char*, int> numbers[] = {{"players", s.players}, {"max", s.most}, {"ping", s.ping}};
    for (const auto& [name, v] : numbers) if (v >= 0) lua_pushinteger(l, v), lua_setfield(l, -2, name);
    if (s.online) lua_pushlstring(l, s.version.data(), s.version.size()), lua_setfield(l, -2, "version"), lua_pushlstring(l, s.text.data(), s.text.size()), lua_setfield(l, -2, "text");
    return 1;
}

void openSessions(lua_State* l) {
    library(l, "transfer", {{"target", safe<target>}, {"go", safe<go>}, {"cancel", safe<cancel>}, {"stay", safe<stay>}, {"status", safe<status>}});
    library(l, "sessions", {{"open", safe<open>}, {"list", safe<list>}, {"get", safe<get>}, {"current", safe<current>}, {"show", safe<show>}, {"close", safe<close>}, {"chat", safe<chat>},
                            {"volume", safe<volume>}, {"picture", safe<picture>}, {"detach", safe<detach>}, {"attach", safe<attach>}, {"rename", safe<rename>}, {"move", safe<move>}, {"reconnect", safe<reconnect>}, {"bar", safe<bar>}, {"time", safe<time>}, {"speed", safe<speed>}, {"length", safe<length>}, {"export", safe<film>}});
    luaL_newmetatable(l, kFilm);
    lua_createtable(l, 0, 3);
    for (const Entry& e : {Entry{"progress", safe<filmProgress>}, Entry{"state", safe<filmState>}, Entry{"cancel", safe<filmCancel>}}) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
    luaL_newmetatable(l, kSession);
    lua_getglobal(l, "sessions"), lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

}  // namespace mc::addons::lua
