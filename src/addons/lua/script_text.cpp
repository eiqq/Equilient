#include "script.h"
#include "../../chat_link.h"
#include "../../item_codec.h"
#include "../../screen.h"
#include "../../skins.h"
#include "../../widgets.h"

namespace mc::addons::lua {
namespace {
Nbt compound() { Nbt v; v.type = Nbt::Compound; return v; }
Nbt stringTag(std::string text) { Nbt v; v.type = Nbt::String; v.text = std::move(text); return v; }
Nbt numberTag(int n, Nbt::Type type = Nbt::Int) { Nbt v; v.type = type; v.integer = n; return v; }

constexpr std::pair<const char*,std::optional<bool> Style::*> flags[] = {
    {"bold",&Style::bold}, {"italic",&Style::italic}, {"underlined",&Style::underlined},
    {"strikethrough",&Style::strikethrough}, {"obfuscated",&Style::obfuscated}
};
struct Click { const char *field, *action, *key; };
constexpr Click clicks[] = {
    {"copy","copy_to_clipboard","value"}, {"suggest","suggest_command","command"},
    {"run","run_command","command"}, {"url","open_url","url"}
};
bool link(const std::string& to) {
    auto start=to.find("://");
    return (start==4 || start==5) && to.size()>start+3 && to[start+3]!='/' &&
        (!to.compare(0,7,"http://") || !to.compare(0,8,"https://")) &&
        std::none_of(to.begin(),to.end(),[](unsigned char c) { return c<=32 || c==127 || c=='\\'; });
}
struct TextReader {
    lua_State* l;
    std::size_t limit, bytes = 0;
    int nodes = 0;
    std::size_t multiplier = 1, expanded = 0;
    void charge(std::size_t n) {
        if (n > (65536-expanded)/multiplier) luaL_error(l,"expanded text too large");
        expanded += multiplier*n;
    }

    std::string word(int i) {
        luaL_checktype(l,i,LUA_TSTRING);
        auto s = str(l,i,limit-bytes);
        bytes += s.size();
        charge(s.size());
        return s;
    }
    Nbt read(int index, int depth, bool part = false) {
        if (++nodes > 256 || depth > 8 || !lua_checkstack(l,16)) luaL_error(l,"styled text too complex");
        charge(1);
        int i = lua_absindex(l,index);
        if (lua_type(l,i)==LUA_TSTRING) return stringTag(word(i));
        luaL_checktype(l,i,LUA_TTABLE);
        Nbt out = compound();
        auto put = [&](const char* key, Nbt v) { out.fields.emplace_back(key,std::move(v)); };
        auto list = [&](int t, bool parts) {
            t = lua_absindex(l,t);
            luaL_checktype(l,t,LUA_TTABLE);
            auto n = lua_rawlen(l,t);
            if (n > 128) luaL_error(l,"too many text parts");
            Nbt values;
            values.type = Nbt::List;
            for (std::size_t j=1; j<=n; ++j) {
                lua_rawgeti(l,t,j);
                bool direct = !parts && lua_istable(l,-1) && (option(l,-1,"key") || option(l,-1,"text") || option(l,-1,"player"));
                if (direct) lua_pop(l,1);
                values.list.push_back(read(-1,depth+1,parts || direct));
                lua_pop(l,1);
            }
            return values;
        };
        if (!part) {
            put("text",stringTag(""));
            if (!lua_rawlen(l,i)) luaL_error(l,"expected a nonempty list of text parts");
            put("extra",list(i,true));
            return out;
        }
        if (option(l,i,"player")) {  // 그 사람의 얼굴. 접속자 목록에 있으면 지금의 프로필(스킨)을 글에 담아, 나간 뒤에도 그대로 남긴다
            const auto who = word(-1);
            lua_pop(l,1);
            if (who.empty() || who.size()>36) luaL_error(l,"expected a player name or uuid");
            const auto* one = listed(script(l).owner.view()->at.ui.game,who);
            const auto id = uuidFrom(who);
            Nbt profile = compound();
            if (one && one->second.profile.type==Nbt::Compound) profile = one->second.profile;
            else if (id) profile = Component::head(*id).object->profile;
            else profile.fields.emplace_back("name",stringTag(who));
            put("object",stringTag("player")), put("player",std::move(profile));
            if (option(l,i,"hat")) {
                luaL_checktype(l,-1,LUA_TBOOLEAN);
                put("hat",numberTag(lua_toboolean(l,-1),Nbt::Byte)), lua_pop(l,1);
            }
        } else if (option(l,i,"key")) {
            auto key = word(-1);
            lua_pop(l,1);
            if (key.empty()) luaL_error(l,"empty translation key");
            // 같은 인자를 여러 번 쓰는 번역도 펴기 전에 한도를 본다.
            std::string_view format = key;
            if (const auto* lang = script(l).owner.view()->at.ui.language)
                if (auto it=lang->entries.find(key); it!=lang->entries.end()) format=it->second;
            charge(format.size());
            if (option(l,i,"with")) {
                const auto previous = multiplier;
                multiplier *= std::max<std::size_t>(1,std::count(format.begin(),format.end(),'%'));
                if (multiplier>65536) luaL_error(l,"expanded text too large");
                put("with",list(-1,false)), lua_pop(l,1);
                multiplier = previous;
            }
            put("translate",stringTag(std::move(key)));
        } else {
            if (!option(l,i,"text")) luaL_error(l,"part needs text, key or player");
            put("text",stringTag(word(-1))), lua_pop(l,1);
        }
        if (option(l,i,"color")) {
            char rgb[8];
            std::snprintf(rgb,sizeof rgb,"#%06x",unsigned(integer(l,-1,0,0xffffff)));
            put("color",stringTag(rgb)), lua_pop(l,1);
        }
        for (const auto& flag : flags) if (option(l,i,flag.first)) {
            luaL_checktype(l,-1,LUA_TBOOLEAN);
            put(flag.first,numberTag(lua_toboolean(l,-1),Nbt::Byte)), lua_pop(l,1);
        }
        if (option(l,i,"font")) {
            auto id=word(-1);
            auto [ns,path]=splitId(id);
            if (id.empty() || id.front()==':' || path.empty() || path.front()=='/' || !validNamespace(ns) || !validPath(path) || path.find("..")!=path.npos) luaL_error(l,"invalid font id");
            put("font",stringTag(std::move(id))), lua_pop(l,1);
        }
        bool clicked = false;
        for (const auto& c : clicks) if (option(l,i,c.field)) {
            if (std::exchange(clicked,true)) luaL_error(l,"only one click action per part");
            auto value = word(-1);
            lua_pop(l,1);
            if (c.field == std::string_view("url") && !link(value)) luaL_error(l,"expected an HTTP or HTTPS link");
            if (c.field == std::string_view("run") && (value.empty() || value.front()!='/')) luaL_error(l,"expected /command");
            auto action = compound();
            action.fields.emplace_back("action",stringTag(c.action));
            action.fields.emplace_back(c.key,stringTag(std::move(value)));
            put("click_event",std::move(action));
        }
        if (option(l,i,"hover")) {
            Nbt hover = compound();
            if (lua_istable(l,-1) && (option(l,-1,"item") || option(l,-1,"id"))) {
                lua_pop(l,1);
                const bool wrapped = option(l,-1,"item");
                auto stack = stackAt(l,-1);
                if (wrapped) {
                    lua_pop(l,1);
                    if (option(l,-1,"count")) stack.count=integer(l,-1,1,9999), lua_pop(l,1);
                }
                hover.fields.emplace_back("action",stringTag("show_item"));
                hover.fields.emplace_back("id",stringTag(stack.item));
                hover.fields.emplace_back("count",numberTag(stack.count));
                Nbt patch = compound();
                for (const auto& [id,value] : stack.components) {
                    auto def = itemInfo(stack.item).components.find(id);
                    if (def!=itemInfo(stack.item).components.end() && snbt(def->second)==snbt(value)) continue;
                    bytes += id.size()+snbt(value).size();
                    if (bytes>limit) luaL_error(l,"hover item too large");
                    patch.fields.emplace_back(id,value);
                }
                for (const auto& [id,value] : itemInfo(stack.item).components) if (!stack.component(id)) {
                    bytes += 1+id.size();
                    if (bytes>limit) luaL_error(l,"hover item too large");
                    patch.fields.emplace_back("!"+id,compound());
                }
                hover.fields.emplace_back("components",std::move(patch));
            } else {
                hover.fields.emplace_back("action",stringTag("show_text"));
                hover.fields.emplace_back("value",read(-1,depth+1));
            }
            put("hover_event",std::move(hover));
            lua_pop(l,1);
        }
        return out;
    }
};
void set(lua_State* l, const char* key, const std::string& text) {
    lua_pushlstring(l,text.data(),text.size()), lua_setfield(l,-2,key);
}
void writeParts(lua_State* l, const Component& text, const Language& lang, int depth, int& left) {
    lua_createtable(l,0,0);
    int i = 0;
    if (depth > 4 || left <= 0 || !lua_checkstack(l,12)) return;
    for (const auto& run : visualOrder(flatten(text,lang))) {
        if (--left < 0) break;
        std::u16string utf;
        for (auto c : run.text) {
            if (c > 65535) utf += char16_t(0xd800+((c-65536)>>10)), c = 0xdc00+(c&1023);
            utf += char16_t(c);
        }
        lua_createtable(l,0,6);
        set(l,"text",widgets::utf8(utf));
        const auto& style = run.style;
        if (style.color) lua_pushinteger(l,*style.color & 0xffffff), lua_setfield(l,-2,"color");
        for (const auto& [field,attr] : flags)
            if (style.*attr) lua_pushboolean(l,*(style.*attr)),lua_setfield(l,-2,field);
        if (style.font && style.font->kind == FontDescription::Resource) set(l,"font",style.font->id);
        if (style.font && style.font->kind == FontDescription::PlayerSprite) {  // 되돌려 주면 같은 얼굴이 된다
            const Nbt& who = style.font->profile;
            set(l,"player",who.find("id") ? uuidText(uuidOf(who)) : who.string("name"));
            if (!style.font->hat) lua_pushboolean(l,false),lua_setfield(l,-2,"hat");
        }
        if (const auto& e=style.clickEvent) for (const auto& c : clicks) if (e->string("action")==c.action) {
            auto v = e->string(c.key);
            if (v.size()>4096 || (c.field==std::string_view("url") && !link(v))) continue;
            if (ChatSession::signIn(ChatSession::normalize(v))) continue;
            set(l,c.field,v);
        }
        if (const auto& e=style.hoverEvent; e && left>0 && depth<4) {
            if (e->string("action")=="show_text" && e->find("value")) {
                writeParts(l,Component::fromNbt(*e->find("value")),lang,depth+1,left);
                lua_setfield(l,-2,"hover");
            } else if (e->string("action")=="show_item" && pushItem(l,itemFromNbt(*e),&lang)) lua_setfield(l,-2,"hover");
        }
        lua_rawseti(l,-2,++i);
    }
}
}

Component styled(lua_State* l, int index, std::size_t limit, std::size_t* size) {
    TextReader input{l,limit};
    auto out = lua_type(l,index)==LUA_TSTRING ? Component::literal(input.word(index)) : Component::fromNbt(input.read(index,0));
    if (size) *size = std::max(input.bytes,std::size_t(input.nodes));
    return out;
}
void parts(lua_State* l, const Component& text, const Language* language) {
    static const Language empty;
    int left = 128;
    writeParts(l,text,language ? *language : empty,0,left);
}
bool titleEvent(const char* kind, Component* text, int* times) {
    if (Controls::acting) return true;
    ScreenLock lock;
    bool allow = true;
    const char* fields[] = {"fadeIn","stay","fadeOut"};
    for (auto* r=runningHead; r; r=r->next) if (active(*r) && r->script->wants(Script::Title)) {
        auto& s = *r->script;
        const auto start = Clock::now();
        const auto& handlers = s.handlers[Script::Title];
        for (std::size_t i=0,n=handlers.size(); i<n && !s.off; ++i) {
            bool veto = false;
            std::optional<Component> changed;
            int values[3]{};
            if (s.call([&](lua_State* l) {
                const auto* lang = r->view()->at.ui.language;
                lua_rawgeti(l,LUA_REGISTRYINDEX,handlers[i]),lua_pushstring(l,kind);
                if (text) lua_pushstring(l,plain(*text,lang).c_str()); else lua_pushnil(l);
                lua_createtable(l,0,3);
                if (text) parts(l,*text,lang),lua_setfield(l,-2,"parts");
                if (times) for (int j=0;j<3;j++) lua_pushinteger(l,times[j]),lua_setfield(l,-2,fields[j]);
                lua_call(l,3,1);
                veto = lua_isboolean(l,-1) && !lua_toboolean(l,-1);
                if (text && !lua_isnil(l,-1) && !lua_isboolean(l,-1)) changed = styled(l,-1,4096);
                if (times) for (int j=0;j<3;j++) {
                    values[j] = times[j];
                    if (lua_istable(l,-1) && option(l,-1,fields[j])) values[j] = integer(l,-1,0,1200),lua_pop(l,1);
                }
            },Script::left(start))) {
                allow &= !veto;
                if (changed) *text = std::move(*changed);
                if (times) std::copy_n(values,3,times);
            }
        }
    }
    return allow;
}
}  // namespace mc::addons::lua
