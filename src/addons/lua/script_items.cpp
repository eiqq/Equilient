#include "script.h"
#include "../../item_tooltip.h"
#include "../../screen.h"
#include "../../widgets.h"
#include <charconv>
#include <deque>

namespace mc::addons::lua {
namespace {
bool same(const Nbt& a, const Nbt& b) {
    if (a.type!=b.type || a.integer!=b.integer || a.real!=b.real || a.text!=b.text || a.numbers!=b.numbers ||
        a.fields.size()!=b.fields.size() || a.list.size()!=b.list.size()) return false;
    for (std::size_t i=0; i<a.fields.size(); ++i)
        if (a.fields[i].first!=b.fields[i].first || !same(a.fields[i].second,b.fields[i].second)) return false;
    for (std::size_t i=0; i<a.list.size(); ++i) if (!same(a.list[i],b.list[i])) return false;
    return true;
}
bool matches(const ItemStack& a, const ItemStack& b) {
    if (a.count!=b.count || a.item!=b.item || a.components.size()!=b.components.size()) return false;
    auto it = b.components.begin();
    for (auto& [key,value] : a.components) {
        if (key!=it->first || !same(value,it->second)) return false;
        ++it;
    }
    return true;
}
std::size_t weight(const Nbt& n) {
    std::size_t total = sizeof n+n.text.size()+n.numbers.size()*8;
    for (auto& entry : n.fields) total += sizeof(std::string)+entry.first.size()+weight(entry.second);
    for (auto& entry : n.list) total += weight(entry);
    return total;
}
std::size_t weight(const ItemStack& item) {
    std::size_t total = sizeof item+item.item.size();
    for (auto& [key,value] : item.components) total += key.size()+weight(value);
    return total;
}
std::string idAt(lua_State* l, int index) {
    luaL_checktype(l,index,LUA_TSTRING);
    auto value = str(l,index,256);
    auto [ns,path] = splitId(value);
    if (value.empty() || value.front()==':' || path.empty() || path.front()=='/' || ns==".." || !validNamespace(ns) || !validPath(path) || path.find("..")!=path.npos)
        luaL_error(l,"invalid resource id");
    return ns+":"+path;
}
void put(lua_State* l, const std::string& text) { lua_pushlstring(l,text.data(),text.size()); }
void checkCount(lua_State* l, int n) { if (lua_gettop(l)!=n) luaL_error(l,"wrong argument count"); }
bool textComponent(std::string_view id) {
    return id=="minecraft:custom_name" || id=="minecraft:item_name" || id=="minecraft:instrument_description" || id=="description";
}
std::string_view componentLike(std::string_view key) {  // 블록 엔티티의 칸을 모양이 같은 구성요소로 본다: 글, 글의 목록, 아이템, 아이템의 목록
    if (key=="CustomName" || key=="custom_name") return "minecraft:custom_name";
    if (key=="messages" || key=="filtered_messages") return "minecraft:lore";
    if (key=="Items") return "minecraft:bundle_contents";
    return key=="Book" || key=="RecordItem" ? "item" : key;
}
struct Values {
    lua_State* l;
    const Language* language;
    bool block = false;  // 블록 엔티티의 내용이다 (world.data)
    int left = 32768;
    void value(const Nbt& n, std::string_view key, int depth=0) {
        if (--left<0 || depth>32 || !lua_checkstack(l,6)) luaL_error(l,"component too large");
        if (!(left%128)) script(l).check(l);
        if (textComponent(key) || (key=="page" && n.type!=Nbt::Compound)) {
            try { return put(l,plain(Component::fromNbt(n),language)); } catch (const std::exception&) {}
        }
        switch (n.type) {
        case Nbt::End: lua_pushnil(l); break;
        case Nbt::Byte:
            if ((n.integer==0 || n.integer==1) && !(block && (key=="Slot" || key=="hit_direction"))) { lua_pushboolean(l,n.integer!=0); break; }  // 그 둘은 바이트로 적은 수다
            [[fallthrough]];
        case Nbt::Short: case Nbt::Int: case Nbt::Long: lua_pushinteger(l,n.integer); break;
        case Nbt::Float: case Nbt::Double: lua_pushnumber(l,n.real); break;
        case Nbt::String: put(l,n.text); break;
        case Nbt::Compound:
            lua_createtable(l,0,int(n.fields.size()));
            if (key=="item" && n.find("id") && n.find("components")) remember(l,itemFromNbt(n));
            for (auto& [k,v] : n.fields) {
                std::string_view child = block ? componentLike(k) : k;
                if (key=="minecraft:written_book_content" && k=="pages") child="book_pages";
                if (key=="page" && (k=="raw" || k=="filtered")) child="minecraft:custom_name";
                put(l,k), value(v,child,depth+1), lua_rawset(l,-3);
            }
            break;
        case Nbt::List: {
            auto child = key=="minecraft:lore" ? "minecraft:custom_name" : key=="book_pages" ? "page" :
                key=="minecraft:bundle_contents" || key=="minecraft:charged_projectiles" ? "item" : "";
            lua_createtable(l,int(n.list.size()),0);
            for (std::size_t i=0;i<n.list.size();i++) {
                value(n.list[i],child,depth+1);
                lua_rawseti(l,-2,i+1);
            }
            break;
        }
        default:
            if (n.numbers.size()>std::size_t(left)) luaL_error(l,"array too large");
            left -= int(n.numbers.size());
            lua_createtable(l,int(n.numbers.size()),0);
            for (std::size_t i=0;i<n.numbers.size();i++) lua_pushinteger(l,n.numbers[i]),lua_rawseti(l,-2,i+1);
        }
    }
};
int component(lua_State* l) {
    checkCount(l,2);
    const auto id = idAt(l,2);
    const auto stack = stackAt(l,1);
    if (auto* n = stack.component(id)) Values{l,script(l).owner.view()->at.ui.language}.value(*n,id);
    else lua_pushnil(l);
    return 1;
}
int components(lua_State* l) {
    checkCount(l,1);
    const auto stack = stackAt(l,1);
    lua_createtable(l,int(stack.components.size()),0);
    int i = 0;
    for (auto& entry : stack.components) put(l,entry.first),lua_rawseti(l,-2,++i);
    return 1;
}
int tagged(lua_State* l) {
    checkCount(l,2);
    const auto id = idAt(l,2);
    auto stack = stackAt(l,1);
    const auto& reg = script(l).owner.view()->at.ui.game.registries;
    lua_pushboolean(l,reg.tagged("minecraft:item",id,reg.id("minecraft:item",stack.item)));
    return 1;
}
template<class F> void changes(lua_State* l, const ItemStack& stack, F write) {
    const auto& defaults = itemInfo(stack.item).components;
    std::size_t total = 0;
    for (const auto& [key,value] : stack.components) {
        const auto was = defaults.find(key);
        if (was!=defaults.end() && same(value,was->second)) continue;
        script(l).check(l);
        const auto encoded = snbt(value);
        if ((total+=encoded.size()) > (2u<<20)) luaL_error(l,"stack too large");
        write(key,&encoded);
    }
    for (const auto& entry : defaults) if (!stack.component(entry.first)) write(entry.first,nullptr);
}
int saveStack(lua_State* l) {
    if (lua_gettop(l)!=1) return luaL_error(l,"item.save expects a stack");
    if (lua_isnil(l,1)) return lua_pushnil(l),1;
    if (lua_istable(l,1) && option(l,1,"count")) {
        if (lua_isinteger(l,-1) && lua_tointeger(l,-1)==0) return lua_pushnil(l),1;
        lua_pop(l,1);
    }
    const auto stack = stackAt(l,1);
    if (stack.empty() || stack.item=="minecraft:air") return lua_pushnil(l),1;
    std::string out = stack.item;
    bool first = true;
    changes(l,stack,[&](const std::string& key, const std::string* encoded) {
        out += std::exchange(first,false) ? '[' : ',';
        if (encoded) out += key, out += '=', out += *encoded;
        else out += '!', out += key;
    });
    if (!first) out += ']';
    out += " "+std::to_string(stack.count);
    if (out.size() > (2u<<20)) return luaL_error(l,"stack too large");
    return put(l,out),1;
}
ItemStack readStack(std::string_view text, const Registries& reg) {
    auto take = [&](char c) {
        if (text.empty() || text.front()!=c) return false;
        return text.remove_prefix(1),true;
    };
    auto name = [&](const char* registry) {
        const auto n = std::min(text.find_first_of("[ =,]"),text.size());
        if (!n || n>256) return std::string();
        auto id = fullId(std::string(text.substr(0,n)));
        text.remove_prefix(n);
        return reg.id(registry,id)<0 ? std::string() : id;
    };
    const std::string id = name("minecraft:item");
    if (id.empty() || id=="minecraft:air") return {};
    ItemStack stack = newItemStack(id);
    if (take('[') && !take(']')) {
        std::set<std::string> seen;
        do {
            const bool remove = take('!');
            const auto key = name("minecraft:data_component_type");
            if (key.empty() || !seen.insert(key).second) return {};
            if (remove) stack.components.erase(key);
            else {
                if (!take('=')) return {};
                stack.components[key] = takeSnbt(text);
            }
        } while (take(','));
        if (!take(']')) return {};
    }
    if (!text.empty()) {
        if (!take(' ')) return {};
        const auto end = text.data()+text.size();
        const auto r = std::from_chars(text.data(),end,stack.count);
        if (r.ec!=std::errc{} || r.ptr!=end || stack.count<=0) return {};
    }
    return stack;
}
int loadStack(lua_State* l) {
    if (lua_gettop(l)!=1 || lua_type(l,1)!=LUA_TSTRING) return luaL_error(l,"item.load expects text");
    std::size_t size;
    const char* data = lua_tolstring(l,1,&size);
    auto* v = script(l).owner.view();
    if (v && size<=(2u<<20)) try {
        auto stack = readStack({data,size},v->at.ui.game.registries);
        if (pushItem(l,stack,v->at.ui.language)) return 1;
    } catch (const std::exception&) {}
    return lua_pushnil(l),1;
}
int redraw(lua_State* l) {
    checkCount(l,0);
    auto& s = script(l);
    if (s.drawingItem) s.redrawNext = true;
    else ++s.redraw;
    if (auto* view = s.owner.view()) view->invalidated = true;
    return 0;
}
}

void pushData(lua_State* l, const Nbt& data, const Language* language) {
    if (data.type==Nbt::Compound) Values{l,language,true}.value(data,"");
    else lua_newtable(l);  // 서버가 내용을 보내지 않는 것 (상자, 화로)
}
// 스택 표가 사라지면 함께 사라지는 변경분. 스크립트에는 원본을 내주지 않는다.
void remember(lua_State* l, const ItemStack& item) {
    lua_rawgeti(l,LUA_REGISTRYINDEX,script(l).stacks);
    lua_pushvalue(l,-2);
    lua_createtable(l,0,2);
    put(l,item.item),lua_rawseti(l,-2,1);
    changes(l,item,[&](const std::string& id, const std::string* encoded) {
        if (encoded) put(l,*encoded);
        else lua_pushboolean(l,0);
        lua_setfield(l,-2,id.c_str());
    });
    lua_rawset(l,-3),lua_pop(l,1);
}
ItemStack stackAt(lua_State* l, int index) {
    const int i = lua_absindex(l,index);
    const bool table = lua_istable(l,i);
    if (table && !option(l,i,"id")) luaL_error(l,"expected an item with an id");
    auto id = idAt(l,table?-1:i);
    if (table) lua_pop(l,1);
    const auto& reg = script(l).owner.view()->at.ui.game.registries;
    if (reg.id("minecraft:item",id)<0) luaL_error(l,"unknown item");
    auto stack = newItemStack(id);
    if (!table) return stack;
    if (option(l,i,"count")) stack.count = integer(l,-1,1,INT_MAX),lua_pop(l,1);
    lua_rawgeti(l,LUA_REGISTRYINDEX,script(l).stacks);
    lua_pushvalue(l,i),lua_rawget(l,-2);
    if (lua_istable(l,-1)) {
        lua_rawgeti(l,-1,1);
        bool match = id==lua_tostring(l,-1);
        lua_pop(l,1);
        if (match) {
            lua_pushnil(l);
            while (lua_next(l,-2)) {
                if (lua_type(l,-2)==LUA_TSTRING) {
                    const std::string name = lua_tostring(l,-2);
                    if (lua_isboolean(l,-1)) stack.components.erase(name);
                    else stack.components[name] = parseSnbt(str(l,-1,2u<<20));
                }
                lua_pop(l,1);
            }
        }
    }
    lua_pop(l,2);
    if (option(l,i,"damage")) {
        Nbt damage;
        damage.type=Nbt::Int, damage.integer=integer(l,-1,0,INT_MAX);
        if (stack.component("minecraft:damage") || damage.integer) stack.components["minecraft:damage"]=std::move(damage);
        lua_pop(l,1);
    }
    return stack;
}
std::size_t stackBytes(const ItemStack& item) { return weight(item); }
void openItems(lua_State* l) {
    lua_newtable(l),lua_newtable(l),lua_pushliteral(l,"k"),lua_setfield(l,-2,"__mode"),lua_setmetatable(l,-2);
    script(l).stacks = luaL_ref(l,LUA_REGISTRYINDEX);
    library(l,"item",{{"save",safe<saveStack>},{"load",safe<loadStack>}});
    library(l,"item",{{"component",safe<component>},{"components",safe<components>},{"tagged",safe<tagged>},{"redraw",safe<redraw>}});
}

namespace {
using Line = GuiGraphics::TooltipLine;
struct Recording {
    ItemStack stack;
    std::string where;
    Drawing commands;
    std::size_t bytes = 0;
};
struct Tip {
    ItemStack stack;
    int slot = -1;
    std::uint64_t screen = 0, input = 0, version = 0;
    bool shift = false, advanced = false, refresh = false;
    unsigned tick = 0;
    std::vector<Line> rows;
};
std::string plainLine(const StyledText& text) {
    std::u16string value;
    for (auto& run : text) for (auto c : run.text) {
        if (c>=65536) value+=char16_t(0xd800+((c-65536)>>10)),c=0xdc00+(c&1023);
        value+=char16_t(c);
    }
    return widgets::utf8(value);
}
int number(lua_State* l, int i, const char* name, int lo, int hi, int fallback) {
    if (!option(l,i,name)) return fallback;
    int n = integer(l,-1,lo,hi);
    return lua_pop(l,1),n;
}
struct Edit {
    GuiGraphics& g;
    const std::vector<Line>& previous;
    std::vector<Line> output;
    std::size_t bytes = 0;
    int cells = 0;
    void grid(lua_State* l, Line& row, int table, bool single) {
        auto stacks = std::make_shared<std::vector<ItemStack>>();
        int columns = single ? 1 : number(l,table,"columns",1,16,9);
        int n = 1;
        if (!single) {
            luaL_checktype(l,-1,LUA_TTABLE);
            n = 0;
            lua_pushnil(l);
            while (lua_next(l,-2)) {
                n = std::max(n,integer(l,-2,1,256));
                lua_pop(l,1);
            }
        }
        if ((cells+=n)>256) luaL_error(l,"too many tooltip cells");
        for (int i=1;i<=n;i++) {
            if (!single) lua_rawgeti(l,-1,i);
            if (!single && (lua_isnil(l,-1) || (lua_isboolean(l,-1) && !lua_toboolean(l,-1)))) stacks->emplace_back();
            else {
                auto stack = stackAt(l,-1);
                if (single) stack.count = number(l,table,"count",1,9999,stack.count);
                if ((bytes+=weight(stack)) > (2u<<20)) luaL_error(l,"tooltip items too large");
                stacks->push_back(std::move(stack));
            }
            if (!single) lua_pop(l,1);
        }
        row.width = 18*std::min(n,columns);
        row.height = 18*((n+columns-1)/columns);
        row.image = [stacks,columns,single](GuiGraphics& to, int x, int y, int, int) {
            for (int i=0;i<int(stacks->size());i++) {
                const auto& stack = (*stacks)[i];
                int px=x+18*(i%columns), py=y+18*(i/columns);
                if (!single) to.fill(px,py,px+17,py+17,0x50484848);
                if (!stack.empty()) to.item(stack,px+1,py+1),to.itemDecorations(stack,px+1,py+1);
            }
        };
    }
    Line read(lua_State* l, int table, int originals) {
        Line row;
        table = lua_absindex(l,table);
        if (lua_istable(l,table)) {
            if (option(l,table,"item")) {
                grid(l,row,table,true);
                return lua_pop(l,1),row;
            }
            if (option(l,table,"items")) {
                grid(l,row,table,false);
                return lua_pop(l,1),row;
            }
            if (option(l,table,"image")) {
                luaL_checktype(l,-1,LUA_TSTRING);
                auto path = str(l,-1,256);
                lua_pop(l,1);
                if (path.compare(0,9,"pictures/") && path.compare(0,9,"textures/")) luaL_error(l,"expected a package picture");
                int w = number(l,table,"w",1,256,16), h = number(l,table,"h",1,256,16);
                auto id = script(l).owner.view()->texture(script(l),path);
                row.width=w,row.height=h;
                row.image=[id,w,h](GuiGraphics& to, int x, int y, int, int) { to.blit(id,x,y,x+w,y+h,0,1,0,1); };
                return row;
            }
            if (option(l,table,"bar")) {
                double fraction=range(l,-1,0,1);
                lua_pop(l,1);
                int w=number(l,table,"w",1,512,60);
                unsigned color=unsigned(number(l,table,"color",0,0xffffff,0x55ff55))|0xff000000;
                row.width=w,row.height=6;
                row.image=[fraction,w,color](GuiGraphics& to, int x, int y, int, int) {
                    to.fill(x,y,x+w,y+4,0xff404040);
                    to.fill(x,y,x+int(fraction*w),y+4,color);
                };
                return row;
            }
            if (option(l,table,"text")) {
                lua_pushvalue(l,table), lua_rawget(l,originals);
                int old = int(lua_tointeger(l,-1));
                lua_pop(l,1);
                if (old && lua_type(l,-1)==LUA_TSTRING && str(l,-1,65536)==plainLine(previous[old-1].text))
                    return lua_pop(l,1),previous[old-1];
                table = lua_absindex(l,-1);
            }
        }
        std::size_t length = 0;
        auto value = styled(l,table,4096,&length);
        if ((bytes+=length)>(2u<<20)) luaL_error(l,"tooltip too large");
        row.text = visualOrder(flatten(value,g.language));
        lua_settop(l,originals+1);
        return row;
    }
    bool run(lua_State* l, int fn, const Tip& tip, const char* screen) {
        lua_newtable(l);
        const int originals=lua_gettop(l);
        lua_rawgeti(l,LUA_REGISTRYINDEX,fn);
        if (!pushItem(l,tip.stack,&g.language)) lua_pushnil(l);
        lua_createtable(l,int(previous.size()),0);
        for (int i=0; i<int(previous.size()); i++) {
            lua_createtable(l,0,1);
            put(l,plainLine(previous[i].text)),lua_setfield(l,-2,"text");
            lua_pushvalue(l,-1),lua_pushinteger(l,i+1),lua_rawset(l,originals);
            lua_rawseti(l,-2,i+1);
        }
        lua_pushvalue(l,-1),lua_insert(l,originals+1);
        lua_createtable(l,0,4);
        lua_pushboolean(l,tip.advanced),lua_setfield(l,-2,"advanced");
        lua_pushboolean(l,tip.shift),lua_setfield(l,-2,"shift");
        if (tip.slot>=0) lua_pushinteger(l,tip.slot+1),lua_setfield(l,-2,"slot");
        if (screen) lua_pushstring(l,screen),lua_setfield(l,-2,"screen");
        lua_call(l,3,1);
        bool refresh = lua_isboolean(l,-1) && lua_toboolean(l,-1);
        lua_pop(l,1);
        const auto n=lua_rawlen(l,-1);
        if (n>256) luaL_error(l,"too many tooltip lines");
        int height = 0;
        for (std::size_t i=1;i<=n;i++) {
            lua_rawgeti(l,originals+1,i);
            if (!lua_isnil(l,-1)) {
                output.push_back(read(l,-1,originals));
                if ((height+=output.back().height)>8192) luaL_error(l,"tooltip too tall");
            }
            lua_settop(l,originals+1);
        }
        return refresh;
    }
};
}
struct Art {
    int serial = 0;
    std::deque<Recording> records;
    unsigned revision = 0;
    std::size_t bytes = 0;
    Tip tips[2];
};
namespace {
std::shared_ptr<Art> artFor(Script& s, View& v) {
    if (!s.art || s.art->serial!=v.serial) s.art=std::make_shared<Art>(),s.art->serial=v.serial;
    return s.art;
}
}
void decorateItem(GuiGraphics& g, const ItemStack& stack, int x, int y, const char* where) {
    if (stack.empty()) return;
    for (auto* r=runningHead; r; r=r->next) if (active(*r) && r->script->wants(Script::Item)) {
        auto& v = *r->view();
        auto& s = *r->script;
        auto art = artFor(s,v);
        auto& records = art->records;
        if (art->revision!=s.redraw) records.clear(), art->bytes=0, art->revision=s.redraw;
        auto it = std::find_if(records.begin(),records.end(),[&](const Recording& p) { return p.where==where && matches(p.stack,stack); });
        if (it==records.end()) {
            const auto size = weight(stack);
            if (size > (2u<<20)) continue;
            while (records.size()>=512 || art->bytes+size>(16u<<20)) art->bytes-=records.front().bytes,records.pop_front();
            records.push_back({stack,where,{},size});
            art->bytes+=size;
            it=std::prev(records.end());
            DrawingBudget budget;
            budget.maxCalls=64,budget.maxLetters=1024;
            bool smooth=false;
            s.drawingItem=true;
            const auto& list=s.handlers[Script::Item];
            for (std::size_t i=0,n=list.size();i<n && !s.off;++i)
                v.paint(g,list[i],[&](lua_State* l) {
                    pushItem(l,stack,&g.language),lua_pushstring(l,where);
                    return 2;
                },budget,it->commands,smooth);
            s.drawingItem=false;
            const auto used = std::min<std::uint64_t>(budget.retained,256u<<10)+it->commands.size()*128;
            it->bytes+=used, art->bytes+=used;
            while (art->bytes>(16u<<20) && records.size()>1) art->bytes-=records.front().bytes,records.pop_front();
            it=std::prev(records.end());
        }
        if (!it->commands.empty() && !s.off) {
            g.push(),g.translate(float(x),float(y)),g.enableScissor(-4,-4,20,20);
            v.replay(g,it->commands);
            g.disableScissor(),g.pop();
        }
    }
}
void tooltip(GuiGraphics& g, const ItemStack& stack, ItemLines& lines) {
    static std::uint64_t revision = 0;
    if (stack.empty() || lines.rows.size()>256) return;
    ScreenLock lock;
    std::uint64_t input = 0;
    for (auto* r=runningHead; r; r=r->next) if (active(*r) && r->script->wants(Script::Tooltip)) {
        auto& s=*r->script;
        auto& v=*r->view();
        const auto& ui=v.at.ui;
        auto* menu=ui.now ? ui.now() : nullptr;
        const auto screen=menu ? menu->serial : 0;
        const bool shift=ui.options.keys.shiftDown, advanced=lines.advanced || ui.options.advancedItemTooltips;
        auto art=artFor(s,v);
        auto& tip=art->tips[lines.nested];
        if (tip.input!=input || tip.screen!=screen || tip.shift!=shift || tip.advanced!=advanced || tip.slot!=lines.slot ||
                (tip.refresh && tip.tick!=r->ticks) || !matches(tip.stack,stack)) {
            if (weight(stack)>(2u<<20)) continue;
            tip = {stack,lines.slot,screen,input,++revision,shift,advanced,false,r->ticks,lines.rows};
            const auto& list=s.handlers[Script::Tooltip];
            const auto start=Script::now();
            for (std::size_t i=0,n=list.size();i<n && !s.off;++i) {
                Edit edit{g,tip.rows};
                bool again=false;
                if (s.call([&](lua_State* l) {
                    again=edit.run(l,list[i],tip,menu ? menu->panel().name : nullptr);
                },Script::left(start))) tip.rows=std::move(edit.output),tip.refresh|=again;
            }
        }
        if (!s.off) lines.rows=tip.rows,input=tip.version,s.refreshTooltip|=tip.refresh;
    }
}
}  // namespace mc::addons::lua
