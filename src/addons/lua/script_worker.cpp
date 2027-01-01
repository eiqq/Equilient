// 애드온의 일꾼: 제 스레드와 제 Lua 상태에서 도는 스크립트 (docs/ADDONS.md 의 Workers). 게임은 만지지 못하고 값만 주고받는다
#include "script.h"
#include "values.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace mc::addons::lua {
namespace {

constexpr const char* kWorker = "equilient.worker";
constexpr std::size_t kHires = 4;

std::string wrap(lua_State* l, int index) {
    if (lua_isnoneornil(l, index)) luaL_argerror(l, index, "a value is expected");  // nil 은 끝났다는 뜻이다
    ValuesCopy v;
    return v.write(l, index), std::move(v.bytes);
}
void unwrap(lua_State* l, std::string bytes) {
    ValuesCopy v;
    v.bytes = std::move(bytes), v.read(l);
}

void toil(Hire& hire, Loaded& package, std::shared_ptr<Pack> files, const std::string& name, const std::string& code, const std::string& first) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    std::string broken;
    try {
        Running own(package, true);
        Script s(own, std::move(files), hire);
        s.call([&](lua_State* l) {
            if (luaL_loadbufferx(l, code.data(), code.size(), ("@" + name).c_str(), "t") != LUA_OK) lua_error(l);
            unwrap(l, first), lua_call(l, 1, 0);
        });
    } catch (const std::exception& e) { broken = e.what(); }
    const std::lock_guard guard(hire.lock);
    if (hire.stop) hire.why = "stopped";
    else if (!broken.empty()) hire.why = broken;
    else if (hire.why.empty()) hire.why = "done";
    hire.ended = true, hire.in = {};
}

int start(lua_State* l) {
    const std::string name = str(l, 1, 256);
    Script& s = script(l);
    luaL_checktype(l, 3, LUA_TFUNCTION);
    if (s.hires.size() >= kHires) return lua_pushnil(l), lua_pushliteral(l, "too many workers"), 2;
    std::string code = s.file(name, kScriptBytes), first;
    ValuesCopy v;
    v.write(l, 2), first = std::move(v.bytes);
    static int made = 0;
    const int id = ++made;
    auto files = s.owner.package.open();
    auto hire = std::make_shared<Hire>();
    hire->home = s.home();
    *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = id;
    luaL_setmetatable(l, kWorker);
    lua_pushvalue(l, 3), hire->fn = luaL_ref(l, LUA_REGISTRYINDEX);
    hire->thread = std::thread(toil, std::ref(*hire), std::ref(s.owner.package), std::move(files), name, std::move(code), std::move(first));
    return s.hires[id] = std::move(hire), 1;
}
std::shared_ptr<Hire> mine(lua_State* l) {  // 끝났다고 알린 다음이면 없다
    const auto& all = script(l).hires;
    const auto it = all.find(*static_cast<int*>(luaL_checkudata(l, 1, kWorker)));
    return it == all.end() ? nullptr : it->second;
}
int give(lua_State* l) {
    const auto hire = mine(l);
    std::string one = wrap(l, 2);
    bool ok = hire != nullptr;
    if (hire) {
        const std::lock_guard guard(hire->lock);
        if (ok = !hire->ended && !hire->stop && hire->in.room(one.size()); ok) hire->in.put(std::move(one));
    }
    if (ok) hire->wake.notify_all();
    return lua_pushboolean(l, ok), 1;
}
int stop(lua_State* l) {
    const auto hire = mine(l);
    bool working = false;
    if (hire) {
        const std::lock_guard guard(hire->lock);
        if (working = !hire->ended && !hire->stop; working) hire->stop = true;
    }
    if (working) hire->wake.notify_all();
    return lua_pushboolean(l, working), 1;
}

// ---- 일꾼 쪽 ----
int reply(lua_State* l) {  // 받는 쪽이 밀렸으면 기다린다
    Hire& h = *script(l).hire;
    std::string one = wrap(l, 1);
    {
        std::unique_lock guard(h.lock);
        h.wake.wait(guard, [&] { return h.stop || h.out.room(one.size()); });
        if (!h.stop) h.out.put(std::move(one));
    }
    return script(l).check(l), 0;
}
int receive(lua_State* l) {
    Hire& h = *script(l).hire;
    const double most = lua_isnoneornil(l, 1) ? 1e6 : range(l, 1, 0, 1e6);
    std::optional<std::string> one;
    {
        std::unique_lock guard(h.lock);
        h.wake.wait_for(guard, std::chrono::duration<double>(most), [&] { return h.stop || !h.in.items.empty(); });
        if (!h.stop && !h.in.items.empty()) one = h.in.take();
    }
    script(l).check(l);
    return one ? unwrap(l, std::move(*one)) : lua_pushnil(l), 1;
}

}  // namespace

void Script::hear() {
    if (hires.empty() || off || busy || stopping || owner.stale) return;
    const auto since = now();
    const int newest = hires.empty() ? 0 : hires.rbegin()->first;  // 듣는 도중에 쓴 일꾼의 것은 다음 틱부터다
    for (std::size_t quiet = 0; !hires.empty() && quiet < hires.size() && !off && now() - since < std::chrono::milliseconds(20);) {  // 나머지는 다음 틱에. 일꾼이 쏟아 내도 게임은 제때 간다
        auto it = hires.upper_bound(heard);  // 지난번에 들은 것의 다음부터 하나씩 돌아가며. 바쁜 하나가 다른 것을 막지 못한다
        if (it == hires.end()) it = hires.begin();
        heard = it->first;
        if (heard > newest) { quiet++; continue; }
        const std::shared_ptr<Hire> h = it->second;
        std::optional<std::string> one;
        {
            const std::lock_guard guard(h->lock);
            if (!h->out.items.empty()) one = h->out.take();
            else if (!h->ended) { quiet++; continue; }
        }
        quiet = 0;
        if (!owner.joined) stopped = false;  // 월드 밖에서 받은 것도 "stop" 에서 저장할 수 있게
        if (one) {
            h->wake.notify_all();
            call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, h->fn), unwrap(l, std::move(*one)), lua_call(l, 1, 0); }, left(since));
            continue;
        }
        h->thread.join(), hires.erase(it);
        if (h->why != "done" && h->why != "stopped") report(h->why);
        call([&](lua_State* l) { lua_rawgeti(l, LUA_REGISTRYINDEX, h->fn), forget(h->fn), lua_pushnil(l), lua_pushlstring(l, h->why.data(), h->why.size()), lua_call(l, 2, 0); }, left(since));
    }
}

void openWorker(lua_State* l) {
    if (script(l).hire) return library(l, "worker", {{"send", safe<reply>}, {"receive", safe<receive>}});
    library(l, "worker", {{"start", safe<start>}});
    luaL_newmetatable(l, kWorker);
    lua_newtable(l);
    lua_pushcfunction(l, safe<give>), lua_setfield(l, -2, "send");
    lua_pushcfunction(l, safe<stop>), lua_setfield(l, -2, "stop");
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
    lua_pop(l, 1);
}

}  // namespace mc::addons::lua
