#include "script.h"

#include "../../chat_link.h"
#include "../../chat_screen.h"
#include "../../screen.h"
#include "../../sound.h"
#include "../../widgets.h"

#include <cmath>

namespace mc::addons::lua {
void openShare(lua_State*);

bool attached(const Running& r) {
    return !r.stale && r.view() && r.script && !r.script->off && !r.script->stopping;
}
bool active(const Running& r) { return r.joined && attached(r); }

namespace {
bool no(lua_State* l) { return lua_isboolean(l, -1) && !lua_toboolean(l, -1); }

template<class Fn> bool ask(Script::Event e, Fn handle, bool player = false, bool (*ready)(const Running&) = active) {  // player: 플레이어가 방금 누른 것이다
    bool allow = true;
    for (auto* r = runningHead; r; r = r->next) {
        if (!ready(*r) || !r->script->wants(e)) continue;
        auto& s = *r->script;
        const auto start = Script::now();
        const auto& list = s.handlers[e];
        for (std::size_t i = 0, n = list.size(); i < n && !s.off; ++i) {
            bool cancel = false;
            const bool prior = std::exchange(s.gesture, player || s.gesture);
            if (s.call([&](lua_State* l) {
                lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]);
                handle(l);
                cancel = no(l);
            }, Script::left(start))) allow &= !cancel;
            s.gesture = prior;
        }
    }
    return allow;
}

bool attack(const HitResult& hit, const ItemStack& stack) {
    ScreenLock lock;
    return ask(Script::Attack,[&](lua_State* l) {
        pushTarget(l,hit);
        if (!pushItem(l,stack,script(l).owner.view()->at.ui.language)) lua_pushnil(l);
        lua_call(l,2,1);
    });
}
bool use(const HitResult& hit, const ItemStack& stack, int hand) {
    ScreenLock lock;
    return ask(Script::Use,[&](lua_State* l) {
        pushTarget(l,hit);
        if (!pushItem(l,stack,script(l).owner.view()->at.ui.language)) lua_pushnil(l);
        lua_pushstring(l,hand ? "off" : "main");
        lua_call(l,3,1);
    });
}
void broken(const BlockPos& pos, int state) {
    ScreenLock lock;
    for (auto* r = runningHead; r; r = r->next) if (active(*r) && r->script->wants(Script::Break)) {
        const auto& id = r->view()->at.ui.game.blocks.type(state).name;
        r->script->fire(Script::Break,[&](lua_State* l) {
            lua_createtable(l,0,4);
            lua_pushstring(l,id.c_str()), lua_setfield(l,-2,"id");
            lua_pushinteger(l,pos.x), lua_setfield(l,-2,"x");
            lua_pushinteger(l,pos.y), lua_setfield(l,-2,"y");
            lua_pushinteger(l,pos.z), lua_setfield(l,-2,"z");
            return 1;
        });
    }
}
bool press(const std::string& id, bool pressed) {
    return ask(Script::Press, [&](lua_State* l) {
        lua_pushstring(l, id.c_str()), lua_pushboolean(l, pressed), lua_call(l, 2, 1);
    });
}
// 게임 화면에 온 키와 마우스. 잠그지 않으므로 듣는 쪽이 화면을 닫거나 단추를 누를 수 있다
bool input(ScreenHost& host, const Screen& screen, const Panel& info, const ScreenInput& in) {
    static constexpr Script::Event kinds[] = {Script::ScreenKey, Script::ScreenClick, Script::ScreenDrag, Script::ScreenWheel};
    const std::string title = screen.screenTitle() ? plain(*screen.screenTitle(), host.language) : std::string();
    const auto serial = screen.serial;
    return ask(kinds[in.kind], [&](lua_State* l) {
        const Screen* now = host.now ? host.now() : &screen;
        if (&script(l).owner.view()->at.ui != &host || !now || now->serial != serial) return;  // 앞의 애드온이 화면을 바꿨다
        if (titled(info)) script(l).stopped = false;  // 여기서 바꾼 것도 "stop" 에서 저장할 수 있게
        int n = 1;
        const auto number = [&](double v) { lua_pushnumber(l, v), ++n; };
        if (in.kind == ScreenInput::Key) lua_pushstring(l, keyName(in.code).c_str()), ++n;
        else number(in.x), number(in.y);
        if (in.kind == ScreenInput::Button || in.kind == ScreenInput::Drag) lua_pushinteger(l, in.code), ++n;
        if (in.kind == ScreenInput::Drag) number(in.dx);
        if (in.kind == ScreenInput::Drag) number(in.dy);
        else if (in.kind == ScreenInput::Wheel) number(in.dy ? in.dy : -in.dx);  // 옆으로 굴린 것도 게임처럼
        else lua_pushboolean(l, in.down), ++n;
        pushPanel(l, info, title);
        if (in.kind == ScreenInput::Key) {
            const InputMods mods{in.mods};
            lua_pushboolean(l, mods.shift()), lua_setfield(l, -2, "shift");
            lua_pushboolean(l, mods.control()), lua_setfield(l, -2, "control");
            lua_pushboolean(l, mods.alt()), lua_setfield(l, -2, "alt");
            if (const auto* chat = dynamic_cast<const ChatScreen*>(&screen)) lua_pushboolean(l, chat->completes()), lua_setfield(l, -2, "completing");
        }
        lua_call(l, n, 1);
    }, in.down && in.kind <= ScreenInput::Button, titled(info) ? attached : active);
}
bool slot(int i, int button, int action) {
    ScreenLock lock;
    static const char* const actions[] = {"click","shift","swap","clone","drop","drag","collect"};
    if (unsigned(action) >= std::size(actions)) return true;
    if (action == Inventory::Swap) button = button == 40 ? 0 : button + 1;
    else if (action == Inventory::Clone) button = 2;
    else if (action != Inventory::Throw) button = button == 1 ? 3 : button == 2 ? 2 : 1;
    return ask(Script::Slot, [&](lua_State* l) {
        if (i < 0) lua_pushnil(l);
        else lua_pushinteger(l, i + 1);
        lua_pushinteger(l, button), lua_pushstring(l, actions[action]), lua_call(l, 3, 1);
    });
}
bool send(std::string& text, bool command) {
    ScreenLock lock;
    bool secret = false;
    return ask(Script::Send, [&](lua_State* l) {
        if (secret) return;
        lua_pushlstring(l, text.data(), text.size()), lua_pushboolean(l, command), lua_call(l, 2, 1);
        if (lua_type(l, -1) == LUA_TSTRING) {
            text = str(l, -1, 4096);
            secret = command && ChatSession::signIn(ChatSession::normalize(text));
        }
    });
}
bool toast(const char* kind, const Component& title, const Component* text) {
    ScreenLock lock;
    std::optional<std::string> name, body;
    return ask(Script::Toast, [&](lua_State* l) {
        const auto* lang = script(l).owner.view()->at.ui.language;
        if (!name) name = plain(title, lang), body = text ? plain(*text, lang) : std::string();
        lua_pushstring(l, kind), lua_pushstring(l, name->c_str());
        if (text) lua_pushstring(l, body->c_str());
        lua_call(l, text ? 3 : 2, 1);
    }, false, attached);  // 서버에 들어서면서 뜨는 것도 있어서 아직 월드에 없어도 묻는다
}
int transfer(const std::string& address, const std::string& target) {
    ScreenLock lock;
    bool wanted = false, stay = false, back = false;
    ask(Script::Transfer, [&](lua_State* l) {
        lua_createtable(l, 0, 2);
        lua_pushlstring(l, address.data(), address.size()), lua_setfield(l, -2, "address");
        lua_pushlstring(l, target.data(), target.size()), lua_setfield(l, -2, "target");
        lua_call(l, 1, 1);
        if (!lua_istable(l, -1)) return;
        if (option(l, -1, "ask")) wanted |= lua_toboolean(l, -1) != 0, lua_pop(l, 1);  // 먼저 읽는다. escape 를 잘못 적었다고 물음까지 없애지 않는다
        if (option(l, -1, "back")) back |= lua_toboolean(l, -1) != 0, lua_pop(l, 1);
        if (option(l, -1, "escape") && lua_toboolean(l, -1)) {  // escape = 켰나 and "stay" 처럼 적기도 한다
            if (lua_type(l, -1) != LUA_TSTRING || str(l, lua_gettop(l), 16) != "stay") luaL_error(l, "\"transfer\": escape can only be \"stay\"");
            stay = true;
        }
    });
    return (!wanted ? Controls::Follow : stay ? Controls::AskOrStay : Controls::AskFirst) | (back ? Controls::Back : 0);
}
std::string resource(lua_State* l, int index) {
    luaL_checktype(l, index, LUA_TSTRING);
    auto id = str(l, index, 256);
    const auto colon = id.find(':');
    if (id.empty() || colon == 0 || colon + 1 == id.size() || id.find("..") != id.npos ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./-:") != id.npos ||
        (colon != id.npos && (id.find(':', colon + 1) != id.npos || id.find('/') < colon)))
        luaL_argerror(l, index, "invalid resource id");
    return fullId(id);
}

bool sound(SoundRequest& request) {
    ScreenLock lock;
    auto& r = request;
    return ask(Script::Sound, [&](lua_State* l) {
        pushSound(l, r);
        lua_call(l, 1, 1);
        if (!lua_istable(l, -1)) return;
        std::optional<std::string> id;
        std::optional<float> volume, pitch;
        if (option(l, -1, "id")) id = resource(l, -1), lua_pop(l, 1);
        if (option(l, -1, "volume")) volume = float(range(l, -1, 0, 1024)), lua_pop(l, 1);
        if (option(l, -1, "pitch")) pitch = float(range(l, -1, .5, 2)), lua_pop(l, 1);
        if (id) r.id = *id;
        if (volume) r.volume = *volume, r.volumeSampler = {};
        if (pitch) r.pitch = *pitch, r.pitchSampler = {};
    });
}

void leaving(const Departure& info, Reconnect& plan) {
    ScreenLock lock;
    static const char* const names[] = {"left", "kicked", "lost", "transfer", "failed", "session"};
    for (auto* r = runningHead; r; r = r->next) {
        auto* s = r->script.get();
        if (!s || !r->view() || r->stale || s->stopping || !s->wants(Script::Leave)) continue;
        if (!r->joined && info.kind != Departure::Failed && !info.attempt) continue;
        const auto& list = s->handlers[Script::Leave];
        const auto start = Script::now();
        const auto& address = info.address.empty() ? r->view()->at.ui.address : info.address;
        double wait = -1;  // 부탁하지 않았다
        bool home = false, back = false;
        s->retry.reset();
        s->stopped = false;
        for (std::size_t i = 0, n = list.size(); i < n && !s->off; ++i) {
            double seconds = -1;
            bool origin = false, previous = false;
            if (s->call([&](lua_State* l) {
                lua_rawgeti(l, LUA_REGISTRYINDEX, list[i]);
                lua_createtable(l, 0, 5);
                auto field = [&](const char* key, const std::string& value) {
                    lua_pushlstring(l, value.data(), value.size()), lua_setfield(l, -2, key);
                };
                lua_pushstring(l, names[info.kind]), lua_setfield(l, -2, "kind");
                field("address", address), field("target", info.target), field("reason", info.reason);
                lua_pushinteger(l, info.attempt), lua_setfield(l, -2, "attempt");
                lua_call(l, 1, 1);
                if (!lua_istable(l, -1) || !option(l, -1, "reconnect")) return;
                seconds = lua_type(l, -1) == LUA_TNUMBER && lua_tonumber(l, -1) == 0 ? 0 : range(l, -1, 3, 600), lua_pop(l, 1);
                if (option(l, -1, "origin")) origin = lua_toboolean(l, -1), lua_pop(l, 1);
                previous = option(l, -1, "previous") && lua_toboolean(l, -1);
            }, Script::left(start))) wait = std::max(wait, seconds), home |= origin, back |= previous;
        }
        if (!r->joined && !s->off) s->stop(false);
        if (wait >= 0 && !s->off) {
            s->retry = std::make_shared<const double>(wait);
            plan.waits.push_back(s->retry);
            if (home) plan.homes.push_back(s->retry);
            if (back) plan.backs.push_back(s->retry);
        }
    }
}

float factor(const std::string& name) {
    static const std::string all = "*";
    double scale = 1;
    for (auto* r = runningHead; r; r = r->next) if (active(*r) && !r->particles.empty()) {
        for (const auto* key : {&all, &name}) {
            const auto it = r->particles.find(*key);
            if (it == r->particles.end()) continue;
            if (it->second.hide) return 0;
            scale *= it->second.scale;
        }
    }
    return float(std::clamp(scale, 1e-6, 1e6));
}
template<bool showing> int rule(lua_State* l) {
    auto& r = script(l).owner;
    luaL_checktype(l, 1, LUA_TSTRING);
    luaL_checkany(l, 2);
    auto id = str(l, 1, 256);
    if (id != "*") {
        auto parts = splitId(resource(l, 1));
        if (parts.first != "minecraft") return luaL_argerror(l, 1, "unknown particle namespace");
        id = parts.second;
    }
    if (r.particles.size() >= 1024 && !r.particles.count(id) && !lua_isnil(l, 2)) return luaL_error(l, "too many particle rules");
    if constexpr (showing) {
        if (!lua_isnil(l, 2)) luaL_checktype(l, 2, LUA_TBOOLEAN);
        r.particles[id].hide = lua_isboolean(l, 2) && !lua_toboolean(l, 2);
    } else r.particles[id].scale = lua_isnil(l, 2) ? 1 : range(l, 2, .1, 4);
    if (!r.particles[id].hide && r.particles[id].scale == 1) r.particles.erase(id);
    return r.hooks(), 0;
}

std::shared_ptr<const Component> label(lua_State* l, const char* key) {
    if (!option(l, 2, key)) return {};
    std::size_t size;
    auto value = styled(l, -1, 1024, &size);
    auto text = plain(value, script(l).owner.view()->at.ui.language);
    if (text.find_first_of("\r\n\0", 0, 3) != text.npos) luaL_error(l, "command: invalid text");
    lua_pop(l, 1);
    return size ? std::make_shared<Component>(std::move(value)) : nullptr;
}
int command(lua_State* l) {
    static std::uint64_t order = 0;
    luaL_checktype(l, 1, LUA_TSTRING);
    const auto name = str(l, 1, 32);
    if (!validId(name) || ChatSession::signIn(name)) return luaL_argerror(l, 1, "invalid or reserved command name");
    auto& s = script(l);
    auto& all = s.commands;
    auto it = all.find(name);
    Script::Local next;
    if (!lua_isnil(l, 2)) {
        luaL_checktype(l, 2, LUA_TTABLE);
        if (it == all.end() && all.size() >= 64) return luaL_error(l, "at most 64 commands");
        next.help = label(l, "help"), next.usage = label(l, "usage");
        if (!option(l, 2, "run")) return luaL_error(l, "command: missing run");
        luaL_checktype(l, -1, LUA_TFUNCTION);
        if (option(l, 2, "complete")) {
            luaL_checktype(l, -1, LUA_TFUNCTION);
            next.complete = luaL_ref(l, LUA_REGISTRYINDEX);
        }
        next.run = luaL_ref(l, LUA_REGISTRYINDEX);
        next.order = it == all.end() ? ++order : it->second.order;
    }
    if (it != all.end()) s.forget(it->second.run), s.forget(it->second.complete), all.erase(it);
    if (next.run >= 0) all.emplace(name, std::move(next));
    if (s.owner.script.get() == &s) s.owner.commands();
    return 0;
}
int words(lua_State* l, const std::string& text) {
    lua_newtable(l);
    int n = 0;
    for (std::size_t at = 0;;) {
        at = text.find_first_not_of(" \t", at);
        if (at == text.npos) break;
        const auto end = text.find_first_of(" \t", at);
        lua_pushlstring(l, text.data() + at, std::min(end, text.size()) - at), lua_rawseti(l, -2, ++n);
        at = end;
    }
    return n;
}
bool completion(lua_State* l, std::string& value) {  // 맨 위의 글이 목록에 넣을 만한가
    luaL_checktype(l, -1, LUA_TSTRING);
    if (const auto size = lua_rawlen(l, -1); !size || size > 256) return false;
    value = str(l, -1, 256);
    return utf32(value).size() <= 64 && value.find_first_of("\n\r\0", 0, 3) == value.npos && widgets::utf8(utf16(value)) == value;
}
Command makeCommand(Running& r, const std::string& name, const Script::Local& spec) {
    Command cmd;
    cmd.help = spec.help, cmd.usage = spec.usage;
    cmd.run = [&r, name](const std::string& text) {
        if (!active(r) || !r.script->commands.count(name)) return;
        Script& s = *r.script;
        s.runningCommand = true;
        s.call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, s.commands.at(name).run);
            words(l, text), lua_pushlstring(l, text.data(), text.size()), lua_call(l, 2, 0);
        });
        s.runningCommand = false;
    };
    if (spec.complete >= 0) cmd.complete = [&r, name](const std::string& text) {
        ScreenLock lock;
        std::vector<std::string> out;
        if (!active(r) || !r.script->commands.count(name)) return out;
        Script& s = *r.script;
        if (!s.call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, s.commands.at(name).complete);
            const int n = words(l, text);
            lua_pushinteger(l, n + (text.empty() || text.back() == ' ' || text.back() == '\t'));
            lua_call(l, 2, 1);
            luaL_checktype(l, -1, LUA_TTABLE);
            const auto count = std::min<std::size_t>(100, lua_rawlen(l, -1));
            for (std::size_t i = 1; i <= count; ++i) {
                lua_rawgeti(l, -1, lua_Integer(i));
                if (std::string value; completion(l, value)) out.push_back(std::move(value));
                lua_pop(l, 1);
            }
        })) out.clear();
        return out;
    };
    return cmd;
}
}

static std::vector<Suggestion> suggest(const std::string& typed) {
    ScreenLock lock;
    std::vector<Suggestion> out;
    ask(Script::Suggest, [&](lua_State* l) {
        lua_pushlstring(l, typed.data(), typed.size()), lua_call(l, 1, 1);
        if (!lua_istable(l, -1)) return;
        const int answer = lua_gettop(l);
        if (!option(l, answer, "from")) luaL_error(l, "suggest: missing from");
        const auto from = std::size_t(integer(l, -1, 1, int(typed.size()) + 1)) - 1;
        if (from < typed.size() && (typed[from] & 0xC0) == 0x80) luaL_error(l, "suggest: from is inside a character");
        const bool first = option(l, answer, "first") && lua_toboolean(l, -1);
        if (!option(l, answer, "items")) return;
        luaL_checktype(l, -1, LUA_TTABLE);
        const int items = lua_gettop(l);
        const auto count = std::min<std::size_t>(100, lua_rawlen(l, items));
        std::vector<Suggestion> mine;  // 도중에 틀리면 하나도 넣지 않는다
        for (std::size_t i = 1; i <= count; ++i, lua_settop(l, items)) {
            Suggestion one{from};
            one.first = first;
            lua_rawgeti(l, items, lua_Integer(i));
            if (lua_istable(l, -1)) {
                const int entry = lua_gettop(l);
                if (option(l, entry, "tooltip")) one.tooltip = std::make_shared<Component>(styled(l, -1, 1024));
                lua_settop(l, entry);
                if (!option(l, entry, "text")) luaL_error(l, "suggest: missing text");
            }
            if (completion(l, one.text)) mine.push_back(std::move(one));
        }
        std::move(mine.begin(), mine.end(), std::back_inserter(out));
    });
    return out;
}

void Running::hooks() {
    watchWorld(nullptr);
    Controls::screenshot = nullptr, Controls::screenshotSaved = nullptr;
    Controls::title = nullptr, Controls::item = nullptr, Controls::tooltip = nullptr;
    Controls::attack = nullptr, Controls::use = nullptr, Controls::broken = nullptr;
    Controls::leaving = nullptr, Controls::transfer = nullptr;
    Controls::press = nullptr, Controls::slot = nullptr, Controls::sound = nullptr, Controls::input = nullptr;
    Controls::screen = nullptr, Controls::screens = false, Controls::send = nullptr, Controls::suggest = nullptr, Controls::particle = nullptr, Controls::turn = nullptr, Controls::debug = nullptr;
    TabHost::event = nullptr, TabHost::chat = nullptr, TabHost::title = nullptr, TabHost::menu = nullptr, Controls::toast = nullptr;
    for (auto* r = runningHead; r; r = r->next) {
        if (attached(*r) && r->script->wants(Script::Screenshot)) Controls::screenshot = screenshot;
        if (attached(*r) && r->script->wants(Script::ScreenshotSaved)) Controls::screenshotSaved = screenshotSaved;
        if (!r->stale && r->view() && r->script && r->script->wants(Script::Leave)) Controls::leaving = leaving;
        if (!r->stale && r->view() && r->script && r->script->wants(Script::Toast)) Controls::toast = toast;
        if (r->script && r->script->wants(Script::Session)) TabHost::event = sessionEvent;  // 세션이 바뀌는 동안에는 월드에 없다
        if (r->script && r->script->wants(Script::SessionChat)) TabHost::chat = sessionChat;
        if (r->script && r->script->wants(Script::SessionTitle)) TabHost::title = sessionTitle;
        if (r->script && r->script->wants(Script::SessionMenu)) TabHost::menu = sessionMenu;
        if (!attached(*r)) continue;
        auto& s = *r->script;
        if (s.wants(Script::ScreenEvent) || s.wants(Script::Closed)) Controls::screen = decorate;  // 타이틀 화면에서도
        if (s.wants(Script::ScreenKey) || s.wants(Script::ScreenClick) || s.wants(Script::ScreenDrag) || s.wants(Script::ScreenWheel)) Controls::input = input;
        if (!r->joined) continue;
        Controls::screens |= s.wants(Script::ScreenEvent) || s.wants(Script::Closed);
        watchWorld(&s);
        if (s.wants(Script::Title)) Controls::title = titleEvent;
        if (s.wants(Script::Item)) Controls::item = decorateItem;
        if (s.wants(Script::Tooltip)) Controls::tooltip = tooltip;
        if (s.wants(Script::Attack)) Controls::attack = attack;
        if (s.wants(Script::Use)) Controls::use = use;
        if (s.wants(Script::Break)) Controls::broken = broken;
        if (s.wants(Script::Press)) Controls::press = press;
        if (s.wants(Script::Transfer)) Controls::transfer = transfer;
        if (s.wants(Script::Slot)) Controls::slot = slot;
        if (s.wants(Script::Sound)) Controls::sound = sound;
        if (s.wants(Script::Send)) Controls::send = send;
        if (s.wants(Script::Suggest)) Controls::suggest = suggest;
        if (s.wants(Script::Turn)) Controls::turn = turned;
        if (!r->particles.empty()) Controls::particle = factor;
        if (r->changes.debug.fn >= 0) Controls::debug = debugLines;
    }
    Controls::watchHands = Controls::attack || Controls::use || Controls::broken;
    lookHooks();
}

void clearCommands(ScreenHost& ui) {
    ui.extraCommands.clear(), ++ui.commandRevision;
    std::map<std::string, std::uint64_t> first;
    for (auto* r = runningHead; r; r = r->next) if (active(*r) && &r->view()->at.ui == &ui) {
        for (const auto& [name, cmd] : r->script->commands)
            if (!first.count(name) || first[name] > cmd.order) first[name] = cmd.order;
    }
    for (auto* r = runningHead; r; r = r->next) if (active(*r) && &r->view()->at.ui == &ui) {
        for (auto& [name, cmd] : r->script->commands) {
            const auto full = std::string(r->package.addon.id) + ":" + name;
            auto& entry = ui.extraCommands[full] = makeCommand(*r, name, cmd);
            if (!ui.clientCommands.count(name) && first[name] == cmd.order) ui.extraCommands[name] = entry;
            else if (!std::exchange(cmd.warned, true)) r->log("Already in use: /" + name + "  Use /" + full);
        }
    }
}
void Running::commands() {
    if (view()) clearCommands(view()->at.ui);
}
void openHooks(lua_State* l) {
    library(l, "client", {{"command", safe<command>}});
    library(l, "particles", {{"show", safe<rule<true>>}, {"scale", safe<rule<false>>}});
    openShare(l);
}
}  // namespace mc::addons::lua
