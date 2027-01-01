#include "script.h"
#include "../../log.h"

#include "../../../third_party/lua/lualib.h"
#include "../../bytes.h"
#include "../../hud.h"
#include "../../key_binds.h"
#include "../../screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <sstream>

namespace mc::addons::lua {
Running* runningHead = nullptr;
namespace {

thread_local Script* current = nullptr;  // 이 스레드에서 지금 도는 것. 일꾼(script_worker.cpp) 말고는 모두 게임 스레드에서 돈다
Running& running(Loaded& p) {
    if (!p.running) p.running = std::make_shared<Running>(p);
    return *p.running;
}

int traced(lua_State* l) {  // 오류가 난 자리에서: 글에 지나온 길을 붙인다
    const char* message = lua_tostring(l, 1);
    luaL_traceback(l, l, message ? message : luaL_tolstring(l, 1, nullptr), 1);
    return 1;
}

int print(lua_State* l) {  // 로그에 적는다
    std::string line;
    for (int i = 1, n = lua_gettop(l); i <= n && line.size() < 4000; i++) {  // 적는 것은 4,000자까지다 (Running::log)
        std::size_t size = 0;
        const char* text = luaL_tolstring(l, i, &size);
        line.append(i > 1, '\t').append(text, std::min<std::size_t>(size, 4000));
        lua_pop(l, 1);
    }
    return script(l).owner.log(line), 0;
}

int loadText(lua_State* l) {  // load: 글만 받는다. 미리 컴파일한 코드는 검사를 거치지 않은 명령이라 읽지 않는다
    const bool env = !lua_isnone(l, 4);
    lua_settop(l, 4);
    lua_pushliteral(l, "t"), lua_replace(l, 3);
    lua_pushvalue(l, lua_upvalueindex(1)), lua_insert(l, 1);
    lua_settop(l, env ? 5 : 4);
    lua_call(l, env ? 4 : 3, LUA_MULTRET);
    return lua_gettop(l);
}

int repeat(lua_State* l) {  // string.rep: 빈 글을 2^62 번 잇는 일은 Lua 안에서 끝나지 않는다
    std::size_t text = 0, between = 0;
    luaL_checklstring(l, 1, &text), luaL_checkinteger(l, 2), luaL_optlstring(l, 3, "", &between);
    if (!text && !between) return lua_pushliteral(l, ""), 1;
    lua_pushvalue(l, lua_upvalueindex(1)), lua_insert(l, 1);
    return lua_call(l, lua_gettop(l) - 1, 1), 1;
}

int reseed(lua_State* l) {  // math.randomseed: Lua 의 것은 씨앗에 상태의 주소를 섞고 그 씨앗을 돌려준다. 주소가 새지 않게 우리가 고르고 돌려주지 않는다
    lua_settop(l, 2);
    if (lua_isnil(l, 1)) lua_pushinteger(l, lua_Integer(lua_Unsigned(std::random_device()()) << 32 | std::random_device()())), lua_replace(l, 1), lua_pushinteger(l, lua_Integer(Clock::now().time_since_epoch().count())), lua_replace(l, 2);
    lua_pushvalue(l, lua_upvalueindex(1)), lua_insert(l, 1);
    return lua_call(l, 2, 0), 0;
}

struct Link final : Session {  // 서버 하나와 이어진 동안. Host 는 본체가 이것을 부른 동안에만 쓸 수 있어서, Lua 가 시킨 일은 쌓아 두었다가 여기서 한다
    Running& on;
    const Host& host;
    Link(Running& r, const Host& h) : on(r), host(h) {}
    std::set<std::string> audience;                    // 이 서버가 듣는 채널 (minecraft:register)
    bool inside = false, asleep = false, met = false;  // 월드에 있다 · 다른 탭이 앞에 있다 · 이 접속의 join 을 이미 알렸다
    bool waiting = false;                              // 들어왔지만 아직 알리지 못했다
    ~Link() override {
        if (!asleep) on.leave();
        if (on.audience == &audience) on.audience = nullptr;
    }
    void away(bool yes) override {
        if (yes && inside) on.leave();  // 뒤에서 새로 이은 것이면 on 은 앞에 있는 접속의 것이다
        asleep = yes, waiting = false;
        if (!yes && inside) join();
    }
    void arrive(bool now = false) {  // 로그인 패킷 때에는 화면과 월드가 아직 로비의 것이다. 제 월드에 내가 서거나 첫 틱이 돌면 알린다
        const View* v = on.view();
        if (waiting && (now || (v && v->at.ui.game.entities.find(v->at.ui.game.playerId)))) waiting = false, join();
    }
    void join() {
        sync();
        on.joined = on.arriving = true, on.greet = false, on.announce();
        if (on.script) on.script->stopped = false, on.script->retry.reset();
        on.refresh(false), on.commands();
        const bool returning = std::exchange(met, true);
        if (Script* s = on.script.get()) s->fire(Script::Join, [&](lua_State* l) { return lua_pushboolean(l, returning), 1; });
        flush();
    }
    void sync() {
        on.screen = host.screen() != 0, on.camera = host.camera(), on.audience = &audience;
        if (on.screen) on.release();
    }
    void flush() {
        for (const auto& [channel, data] : std::exchange(on.sends, {})) if (on.joined || on.setup) host.send(channel.c_str(), data.data(), data.size());
        if (const auto to = std::exchange(on.look, std::nullopt)) host.look(*to);
        for (const std::string& text : std::exchange(on.says, {}))
            if (const View* v = on.view(); v && on.joined && v->at.ui.say) v->at.ui.say(text);
        for (const auto& puff : std::exchange(on.puffs, {})) if (ParticleEngine* engine = host.particles()) puff(*engine);
    }
    void event(Event what) override {
        if (what == addons::Skip) return;
        if (what == addons::Rewind) {  // 나갔다 온 것이 아니다. 세계가 바뀐 것을 세던 것만 처음부터
            if (Script* s = on.script.get(); s && !asleep) s->changes.reset(), watchWorld(s);
            return;
        }
        if (what != addons::Dimension) inside = what == addons::Join, met = false, waiting = inside && !asleep;
        if (asleep) return;
        arrive();
        if (what == addons::Join) return;
        sync();
        if (Script* s = on.script.get(); s && what == addons::Dimension) {
            s->changes.reset(), s->art.reset(), watchWorld(s);
            on.changes.camera.view.attach(), on.silence(true);
            const std::string name = on.view() ? on.view()->at.ui.game.world.dimension().name : std::string();
            s->fire(Script::Dimension, [&](lua_State* l) { return lua_pushlstring(l, name.data(), name.size()), 1; });
        }
        flush();
        if (what == addons::Leave) on.leave();
    }
    void payload(const std::string& channel, const std::uint8_t* data, std::size_t size) override {
        if (const bool gone = channel == "minecraft:unregister"; gone || channel == "minecraft:register") {
            std::istringstream names(std::string(data, data + size));
            for (std::string name; std::getline(names, name, '\0');) if (gone) audience.erase(name); else if (audience.size() < 1024) audience.insert(name);
            if (!asleep) sync();
            return;
        }
        arrive();
        Script* s = on.script.get();
        if (!s || asleep) return;
        const auto heard = s->listeners.find(channel);
        if (heard == s->listeners.end()) return;
        sync(), on.setup = !inside;
        const auto since = Script::now();
        for (std::size_t i = 0; i < heard->second.size() && !s->off; i++) s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, heard->second[i]), lua_pushlstring(l, reinterpret_cast<const char*>(data), size), lua_pushstring(l, on.setup ? "configuration" : "play"), lua_call(l, 2, 0);
        }, Script::left(since));
        flush(), on.setup = false;
    }
    void tick() override {
        if (asleep) return;
        arrive(true);
        sync(), on.due = true, on.ticks++, on.actions = on.placements = 0, on.arriving = false, on.carryCamera(), on.tuneSounds();
        on.dropLooks();
        if (Script* s = on.script.get()) {
            on.watchSettings(), s->pollShots();
            if (std::exchange(on.greet, false)) on.announce(), s->fire(Script::Join, [](lua_State* l) { return lua_pushboolean(l, 0), 1; });
            if (std::exchange(s->redrawNext, false)) ++s->redraw;
            if (std::exchange(s->refreshTooltip, false)) if (auto* v = on.view()) v->invalidated = true;
            if (s->changes && on.joined && !s->off) batches(*s);
            if (!s->groups.empty()) tidy(*s);
            if (s->wants(Script::Focus))
                if (const bool now = focused(on.view() ? on.view()->at.window : nullptr); std::exchange(on.front, now) != now) s->fire(Script::Focus, [now](lua_State* l) { return lua_pushboolean(l, now), 1; });
            if (s->web && attached(on)) pollWeb(*s, on.view()->at.ui);  // 창을 내려 그리지 않는 동안에도
            s->fire(Script::Tick);
        }
        flush(), on.spawned = 0;  // 틱 사이에 뿌린 것도 다음 틱의 몫에 든다
    }
};

}  // namespace

bool late(bool look) { return current && current->overdue(look); }  // lua_library.cpp 의 긴 일(패턴, 표, 글)이 하는 동안 묻는다
void enter(lua_State* l) { if (current) current->thread = l, current->overdue(); }  // 코루틴으로 들어가고 나올 때. 훅이 세는 수는 스레드마다 따로라서
void hooked(lua_State* l);  // lua_library.cpp
void again() {
    for (Running* r = runningHead; r; r = r->next) {
        r->stale = true;
        if (auto* s = r->script.get()) {
            s->stop(true);
            for (auto& list : s->handlers) list.clear();
            s->listeners.clear();
        }
        r->release();
    }
}
std::unique_ptr<Session> connect(Loaded& package, const Host& host) { return std::make_unique<Link>(running(package), host); }
std::unique_ptr<ChatGuest> attach(Loaded& package, const ChatPlace& at) { return std::make_unique<View>(running(package), at); }

void library(lua_State* l, const char* name, std::initializer_list<Entry> entries) {
    if (!name) lua_pushglobaltable(l);
    else if (lua_getglobal(l, name) != LUA_TTABLE) lua_pop(l, 1), lua_createtable(l, 0, int(entries.size()));  // 이미 있는 표면 거기에 보탠다
    for (const Entry& e : entries) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    if (name) lua_setglobal(l, name);
    else lua_pop(l, 1);
}
std::string str(lua_State* l, int index, std::size_t most) {
    std::size_t size = 0;
    const char* text = luaL_checklstring(l, index, &size);
    if (size > most) luaL_argerror(l, index, "text too long");
    return {text, size};
}
int whole(lua_State* l, int index, int least, int most) {
    const double v = luaL_checknumber(l, index);
    if (!(v >= least && v <= most)) luaL_argerror(l, index, "number out of range");
    return int(std::lround(v));
}

// ---- 도는 패키지 ----
Running::Running(Loaded& p, bool alone) : package(p), worker(alone) {
    if (worker) return;
    Running** at = &runningHead;
    while (*at && std::string_view((*at)->package.addon.id) < p.addon.id) at = &(*at)->next;
    next = *at, *at = this;
}
Running::~Running() {
    if (worker) return;
    Running** link = &runningHead;
    while (*link != this) link = &(*link)->next;
    *link = next;
    refresh(false);
}

void Running::lift(int key) {
    holds.erase(key), taps.erase(key);
    for (const Running* r = runningHead; r; r = r->next)
        if (r->keys == keys && (r->holds.count(key) || r->taps.count(key))) return;
    if (keys) keys->hold(key, false);
}
void Running::release() {
    if (keys) keys->cancel(this);
    while (!holds.empty()) lift(*holds.begin());
    while (!taps.empty()) lift(*taps.begin());
}

void Running::leave() {
    const bool was = std::exchange(joined, false);
    if (was && script) script->stop(false);
    changes.camera = {};
    silence(), arriving = false, film.reset(), release(), says.clear(), sends.clear(), puffs.clear(), look.reset(), refresh(false);
}

void Running::start() {
    if (script) script->stop(true);
    release(), says.clear(), particles.clear(), actions = placements = 0;
    looks.clear();
    changes = {}, sends.clear(), puffs.clear(), look.reset();
    script.reset();  // 옛 상태를 먼저 닫는다
    for (const std::string& file : std::exchange(sounds, {})) if (view() && view()->at.offer) view()->at.offer(file, {});
    stale = false, due = true, generation++, lines = 0, channels.clear();
    try {
        script = std::make_unique<Script>(*this, package.open());
    } catch (const std::exception& e) {  // 그사이에 지웠거나 깨졌다
        logWarn("Add-on %s could not be read: %s", package.addon.id, e.what());
        say(phrase("Could not be read: ", "읽지 못했습니다: ") + std::string(e.what()));
    }
    greet = joined;
    refresh(false);
    if (script && script->pending) script->settle();
}
std::vector<std::string> Running::settings() const {
    std::vector<std::string> out;
    if (!view()) return out;
    const Options& options = view()->at.ui.options;
    for (const auto& o : package.options) {
        const auto text = o.kind == addons::Setting::TextRow ? options.extraText.find(o.saved) : options.extraText.end();
        out.push_back(text != options.extraText.end() ? text->second : std::to_string(options.extra(o.saved)));
    }
    return out;
}
void Running::watchSettings() {
    if (!view() || !script || stale || !script->wants(Script::Setting)) return;
    const auto was = std::exchange(chosen, settings());
    if (!joined && was != chosen) script->stopped = false;  // 월드 밖에서 바꾼 것도 "stop" 에서 저장할 수 있게
    for (std::size_t i = 0; i < chosen.size() && i < was.size(); i++) if (was[i] != chosen[i])
        script->fire(Script::Setting, [&, id = package.options[i].id](lua_State* l) { return lua_pushlstring(l, id.data(), id.size()), 1; });
}
std::uint64_t Running::tell(Component line) {
    if (shows.size() >= 256) return 0;  // 볼 화면이 없는 동안 끝없이 쌓이지 않게
    const auto serial = Hud::chatSerial();
    shows.emplace_back(Hud::ChatLine{std::move(line), serial, "local"});
    return serial;
}
void Running::say(const std::string& text) {
    Component line = Component::literal("[" + std::string(package.addon.name.now()) + "] " + text);
    line.style.color = 0xff5555;
    tell(std::move(line));
}
void Running::log(const std::string& text) {
    if (lines == kLogLines) logWarn("Add-on %s wrote %zu lines. The rest are not logged", package.addon.id, kLogLines);
    if (lines++ < kLogLines) logInfo("[%s] %.*s", package.addon.id, int(std::min<std::size_t>(text.size(), 4000)), text.data());
}
void Running::announce(const std::string& channel) {
    std::string list = channel;
    if (channel.empty()) for (const std::string& c : channels) list += (list.empty() ? "" : std::string(1, '\0')) + c;
    if (joined && !list.empty()) sends.emplace_back("minecraft:register", std::move(list));
}

// ---- Lua 상태 ----
void* Script::allot(void* self, void* block, std::size_t before, std::size_t after) {
    Script& s = *static_cast<Script*>(self);
    if (!block) before = 0;  // 새로 만들 때는 크기 대신 종류가 온다
    if (!after) return s.used -= before, std::free(block), nullptr;
    const bool mine = &s == current;
    if (after > before && s.used + (after - before) > kMemory) return mine && s.overdue(), nullptr;  // Lua 가 "not enough memory" 오류로 바꾼다
    void* made = std::realloc(block, after);
    if (made) s.used += after - before;
    if (mine && after >= kBlock) s.overdue();  // 큰 글을 만들고 잇는 일은 명령 하나가 오래 걸린다
    return made;
}

void Script::hook(lua_State* l, lua_Debug*) {
    Script& s = script(l);
    if (!s.late()) return;
    lua_sethook(l, hook, LUA_MASKCOUNT, 1);  // 이제부터 명령마다 온다. pcall 로 삼켜도 다음 명령에서 또 난다
    s.spent = true;
    if (s.hire) hooked(l), luaL_error(l, "stopped");
    hooked(l);  // 훅에서 난 오류 뒤에도 훅이 온다. 아니면 xpcall 의 처리기와 죽은 코루틴의 __close 가 한도 없이 돈다
    luaL_error(l,"took too long (more than %d ms)", s.limit);
}

std::filesystem::path Script::home() const { return hire ? hire->home : owner.view() ? owner.view()->at.home : std::filesystem::path(); }

void Script::birth() {
    L = lua_newstate(allot, this);
    if (!L) throw std::runtime_error("Lua");
    *static_cast<Script**>(lua_getextraspace(L)) = this;  // 코루틴은 만들어질 때 이것과 훅을 물려받는다
    lua_atpanic(L, [](lua_State* l) -> int { throw std::runtime_error(lua_type(l, -1) == LUA_TSTRING ? lua_tostring(l, -1) : "Lua"); });  // 보호 밖의 오류가 프로그램을 끝내지 않게. 그런 길은 없어야 한다
    lua_sethook(L, hook, LUA_MASKCOUNT, kEvery);
}
Script::Script(Running& o, std::shared_ptr<Pack> f, Hire& h) : owner(o), files(std::move(f)), hire(&h) { birth(), call([this](lua_State* l) { open(l); }); }
Script::Script(Running& o, std::shared_ptr<Pack> f) : owner(o), files(std::move(f)) {
    birth();
    call([this](lua_State* l) {
        open(l);
        const std::string main = file("main.lua", kScriptBytes);
        if (luaL_loadbufferx(l, main.data(), main.size(), "@main.lua", "t") != LUA_OK) lua_error(l);
        lua_call(l, 0, 0);
    }, kLoadMs);
}

Script::~Script() {
    flush(*this, true);  // 미뤄 둔 save 를 적는다
    cutFilms(true), hires.clear();
    lua_close(L);        // __gc 가 없으니(lua_library.cpp) 닫는 동안 도는 Lua 코드는 없다
}

void Script::stop(bool end) {
    if (stopping) return;
    stopping = true;
    const bool disabled = std::exchange(off, false), language = !owner.changes.language.empty();
    inKey = inClick = gesture = false;
    detachLayer(), closeScreen(), later.clear();
    if (!std::exchange(stopped, true)) fire(Stop);
    flush(*this, true);
    cutFilms(false);
    off |= disabled;
    owner.release();
    if (end || off) {
        owner.film.reset(), owner.silence();
        web.reset();
        for (const auto& one : std::exchange(encoding, {})) forget(one.fn);
        for (const auto& one : hires) one.second->quit();  // 모두에게 먼저 말하고 기다린다
        for (const auto& one : std::exchange(hires, {})) forget(one.second->fn);
        cutFilms(true);
        alive.reset();
        const bool restore = language || !owner.changes.language.empty();
        owner.changes = {};
        owner.says.clear(), owner.sends.clear(), owner.puffs.clear(), owner.look.reset();
        owner.refresh(restore);
    }
    changes.reset(), art.reset(), redrawNext = refreshTooltip = false;
    owner.looks.clear();
    if (end || off) commands.clear(), offers.clear(), retry.reset(), owner.particles.clear(), groups.clear();  // 입자의 규칙은 hud 처럼 다음 월드까지 이어진다. 묶음은 stop 도 쓸 수 있어 그 뒤에 놓는다
    owner.hooks(), owner.commands();
    stopping = false;
}

void Script::open(lua_State* l) {
    static const luaL_Reg kLibraries[] = {{LUA_GNAME, luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}, {LUA_COLIBNAME, luaopen_coroutine}};
    for (const luaL_Reg& lib : kLibraries) luaL_requiref(l, lib.name, lib.func, 1), lua_pop(l, 1);
    for (const char* gone : {"dofile", "loadfile", "collectgarbage"}) lua_pushnil(l), lua_setglobal(l, gone);
    lua_getglobal(l, LUA_STRLIBNAME), lua_pushnil(l), lua_setfield(l, -2, "dump"), lua_getfield(l, -1, "rep"), lua_pushcclosure(l, safe<repeat>, 1), lua_setfield(l, -2, "rep"), lua_pop(l, 1);
    lua_getglobal(l, LUA_MATHLIBNAME), lua_getfield(l, -1, "randomseed"), lua_pushcclosure(l, safe<reseed>, 1), lua_pushvalue(l, -1), lua_setfield(l, -3, "randomseed"), lua_call(l, 0, 0), lua_pop(l, 1);
    lua_getglobal(l, "load"), lua_pushcclosure(l, safe<loadText>, 1), lua_setglobal(l, "load");
    lua_newtable(l), lua_pushstring(l, owner.package.addon.id), lua_pushcclosure(l, safe<module>, 2), lua_setglobal(l, "require");
    library(l, nullptr, {{"print", safe<print>}});
    openWorker(l);
    if (hire) return openJson(l), openFiles(l), openCrypto(l), openBytes(l), openReplay(l);
    openWeb(l);
    openClient(l), openWorld(l), openEntity(l), openHud(l), openShapes(l), openAct(l), openFiles(l), openControls(l), openOverlay(l), openScreens(l), openHooks(l), openItems(l), openSessions(l), openVideo(l), openSound(l), openCamera(l), openBlocks(l), openWindow(l), openOptions(l), openCrypto(l), openBytes(l), openReplay(l);
}

std::string Script::file(const std::string& path, std::uint64_t most) const {
    if (path.empty() || path.front() == '/' || path.find("..") != path.npos || path.find_first_of("\\:") != path.npos || !files->has(path)) throw std::runtime_error("this add-on has no file '" + path + "'");
    if (files->size(path) > most) throw std::runtime_error("the file '" + path + "' is too large");
    auto out = files->read(path);
    if (!out) throw std::runtime_error("the file '" + path + "' could not be read");  // 그사이 지웠다
    return std::move(*out);
}

bool Script::guarded(lua_CFunction body, void* arg, int ms) {
    if (off || busy) return false;
    if (hire) {  // 일꾼: 시간은 재지 않고, 오류는 일을 시킨 쪽이 알린다
        Script* const outer = std::exchange(current, this);
        lua_settop(L, 0), thread = L;
        lua_pushcfunction(L, traced), lua_pushcfunction(L, body), lua_pushlightuserdata(L, arg);
        const int status = lua_pcall(L, 1, 0, 1);
        if (status != LUA_OK) {
            std::size_t size = 0;
            const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : nullptr;
            const std::lock_guard guard(hire->lock);
            hire->why = status == LUA_ERRMEM ? "not enough memory" : text ? std::string(text, std::min<std::size_t>(size, 4000)) : "failed";
        }
        return off = status != LUA_OK, current = outer, lua_settop(L, 0), status == LUA_OK;
    }
    busy = true;
    Script* const before = std::exchange(current, this);
    const auto began = Clock::now();
    limit = ms, deadline = began + std::chrono::milliseconds(ms), spent = false, thread = L, slack = kSlack;
    if (borrowed && before) deadline = before->until(), slack = before->slack;
    const auto spare = slack;
    const std::size_t jobs = later.size();
    lua_settop(L, 0);
    lua_pushcfunction(L, traced), lua_pushcfunction(L, body), lua_pushlightuserdata(L, arg);  // 여기까지는 메모리를 쓰지 않는다. 나머지는 모두 보호된 안에서 한다
    const int status = lua_pcall(L, 1, 0, 1);
    if (late()) spent = true;
    if (spent) ran = Clock::now() - began - (spare - slack);
    current = before, busy = false;
    if (borrowed && before) before->deadline = deadline, before->slack = slack;  // 불린 쪽이 디스크를 기다린 만큼 부른 쪽도
    if (borrowed) {
        if (spent) lua_sethook(L, hook, LUA_MASKCOUNT, kEvery);
        if (status != LUA_OK || spent) {
            std::size_t size = 0;
            const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : nullptr;
            *borrowed = text ? std::string(text, std::min<std::size_t>(size, 4000)) : "share.call: took too long";
        }
        lua_settop(L, 0);
        return status == LUA_OK && !spent;
    }
    if (status != LUA_OK || spent) later.resize(std::min(later.size(), jobs)), failed(status);  // 그 안에서 시킨 일도 하지 않는다
    lua_settop(L, 0);
    if (afterClose) {
        const bool key = std::exchange(inKey, false), click = std::exchange(inClick, false), user = std::exchange(gesture, false);
        auto notify = std::exchange(afterClose, {});
        if (!off) notify();
        inKey = key, inClick = click, gesture = user;
    }
    finish();
    if (!stopping && !closing) {
        if (off && !processing) stop(true);
        else if (status != LUA_OK && (page || pending)) closeScreen();
        else if ((page || pending) && owner.script.get() == this) settle();
    }
    return status == LUA_OK && !off;
}

void Script::finish() {
    if (later.empty() || busy || processing || stopping || closing) return;
    const bool key = std::exchange(inKey, false), click = std::exchange(inClick, false), user = std::exchange(gesture, false);
    for (const auto& job : std::exchange(later, {})) if (!off) job();
    inKey = key, inClick = click, gesture = user;
}

void Script::failed(int status) {
    std::size_t size = 0;
    const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &size) : nullptr;
    const std::string whole = text ? std::string(text, std::min<std::size_t>(size, 4000)) : "took too long (" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(ran).count()) + " ms, the limit is " + std::to_string(limit) + "). It ended before the line could be found";  // 오류의 글은 애드온이 짓는다. 로그와 대화창을 채우지 못하게 자른다
    report(whole);
    const char* why = status == LUA_ERRMEM ? phrase("it ran out of memory (64 MB)", "메모리를 다 썼습니다 (64 MB)")
                      : spent ? phrase("it took too long", "너무 오래 걸렸습니다") : ++errors >= kErrors ? phrase("too many errors", "오류가 너무 많습니다") : nullptr;
    if (!why) return;
    off = true, owner.release(), owner.says.clear();
    logError("Add-on %s is off until the next reload: %s", owner.package.addon.id, why);
    owner.say(phrase("Switched off until the next reload (F3+T): ", "다시 읽을 때(F3+T)까지 껐습니다: ") + std::string(why));
}

void Script::report(const std::string& whole) {
    std::size_t cut = std::min<std::size_t>(whole.find('\n'), 300);
    while (cut && cut < whole.size() && (whole[cut] & 0xc0) == 0x80) cut--;  // 글자의 가운데에서 자르지 않는다
    const std::string first = whole.substr(0, cut);
    logError("Error in add-on %s: %s", owner.package.addon.id, whole.c_str());
    if (runningCommand || (told.size() < 64 && told.insert(first).second)) owner.say(first);  // 같은 말은 한 번만 알린다
}

}  // namespace mc::addons::lua
