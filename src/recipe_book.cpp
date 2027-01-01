#include "recipe_book.h"
#include "container_screen.h"
#include "gen/packet_ids.h"
#include "item_tooltip.h"
#include "random.h"
#include "widgets.h"

#include <algorithm>
#include <fstream>
#include <numeric>
#include <unordered_map>

namespace mc {
namespace {

using Icon = std::shared_ptr<const ItemStack>;
using Cell = std::vector<Icon>;
using Ids = std::vector<int>;

struct TabInfo { int category; std::string first, second; };
struct Tables {
    std::array<std::vector<TabInfo>,4> tabs;
    std::map<std::string,int> dyes;
    Tables() {
        std::ifstream input("data/container_recipe_tabs.tsv", std::ios::binary);
        int type;
        TabInfo row;
        while (input >> type >> row.category >> row.first >> row.second) {
            if (type == 4) dyes[row.first] = row.category;
            else tabs.at(type).push_back(row);
        }
        for (auto& list : tabs)
            if (list.empty() || list.front().category != -1) throw std::runtime_error("조합법 탭 표가 없거나 잘못됨");
    }
};
const Tables& tables() { static const Tables t; return t; }

struct Display {
    enum Kind { Shapeless, Shaped, Furnace, Stone, Smith } kind = Shapeless;
    int w = 0, h = 0;
    std::vector<Cell> inputs;
    Cell result, station;

    bool fits(int grid) const {
        if (!grid) return kind == Furnace;
        if (kind == Shaped) return w <= grid && h <= grid;
        return kind == Shapeless && int(inputs.size()) <= grid * grid;
    }
    // 3×3 안에서는 폭 또는 높이가 한 칸일 때만 그 방향으로 가운데 정렬한다.
    int position(int i, int grid) const {
        if (kind == Furnace) return 4;
        if (kind != Shaped || !w) return i;
        return i % w + (grid == 3 && w == 1) + grid * (i / w + (grid == 3 && h == 1));
    }
};

struct Recipe {
    int id = 0, group = 0, category = 0;
    bool highlight = false, toast = false;
    Display display;
    std::optional<std::vector<Ids>> needs;
};
struct Listener {
    virtual void refresh() = 0;
    virtual void fillGhost(Display&&) = 0;
protected:
    ~Listener() = default;
};

Nbt number(int value, Nbt::Type type = Nbt::Int) {
    Nbt out;
    out.type = type;
    out.integer = value;
    return out;
}
Nbt stringTag(std::string value) {
    Nbt out;
    out.type = Nbt::String;
    out.text = std::move(value);
    return out;
}
Nbt compound(std::initializer_list<std::pair<std::string,Nbt>> fields) {
    Nbt out;
    out.type = Nbt::Compound;
    out.fields = fields;
    return out;
}
int blend(int dye, const Nbt* existing) {
    int rgb[3] = {}, brightness = 0;
    const int n = existing ? 2 : 1;
    for (int i = 0; i < n; ++i) {
        const int color = i ? existing->i32() : dye;
        int peak = 0;
        for (int j = 0; j < 3; ++j) {
            const int c = (color >> (j*8)) & 255;
            rgb[j] += c;
            peak = std::max(c,peak);
        }
        brightness += peak;
    }
    for (int& c : rgb) c /= n;
    const float peak = float(std::max({rgb[0],rgb[1],rgb[2]}));
    if (!peak) return 0;
    int out = 0;
    for (int j = 0; j < 3; ++j) out |= int(float(rgb[j]) * (float(brightness)/float(n)) / peak) << (j*8);
    return out;
}

struct Assets {
    Cell defaults, fuels;
    std::unordered_map<std::string,Ids> tags, banners;
    Ids enchantments;
    void bind(const Registries& reg) const {
        auto& order = itemTooltipContext(reg).enchantmentOrder;
        order.clear();
        for (int id : enchantments) order.push_back(reg.name("minecraft:enchantment",id));
    }
};
struct Decoder {
    Reader& r;
    const Registries& reg;
    Assets& assets;
    int generated = 0;

    Icon icon(int id) {
        if (assets.defaults.empty()) assets.defaults.resize(reg.size("minecraft:item"));
        if (id < 0 || id >= int(assets.defaults.size())) throw ProtocolError("알 수 없는 재료");
        auto& ptr = assets.defaults[id];
        if (!ptr) ptr = std::make_shared<ItemStack>(newItemStack(reg.name("minecraft:item",id)));
        return ptr;
    }

    Ids items() {
        int n = wire::count(r);
        if (!n) {
            auto name = wire::id(r);
            auto it = assets.tags.find(name);
            if (it != assets.tags.end()) return it->second;
            if (auto* ids = reg.tag("minecraft:item",name)) return {ids->begin(),ids->end()};
            return {};
        }
        Ids out;
        while (--n) out.push_back(wire::index(r,reg,"minecraft:item"));
        return out;
    }

    std::shared_ptr<ItemStack> copy(const Icon& from) {
        // 중첩된 물약·색상 표시가 작은 패킷에서 무한히 불어나지 않게 한다.
        if (++generated > 65536) throw ProtocolError("조합법 표시가 너무 많음");
        return std::make_shared<ItemStack>(*from);
    }

    Cell slot(int depth = 0) {
        if (depth > 64) throw ProtocolError("조합법 표시가 너무 깊음");
        auto nested = [&] { return slot(depth+1); };
        const auto& name = reg.name("minecraft:slot_display",r.varint());
        Cell out;
        if (name == "minecraft:empty") return out;
        if (name == "minecraft:item") return {icon(wire::index(r,reg,"minecraft:item"))};
        if (name == "minecraft:item_stack") return {std::make_shared<ItemStack>(readItemTemplate(r,reg))};
        if (name == "minecraft:any_fuel") {
            if (assets.fuels.empty()) {
                for (int i = 0, n = reg.size("minecraft:item"); i < n; ++i)
                    if (itemInfo(reg.name("minecraft:item",i)).components.count("minecraft:cooking_fuel"))
                        assets.fuels.push_back(icon(i));
            }
            return assets.fuels;
        }
        if (name == "minecraft:tag") {
            for (int id : items()) out.push_back(icon(id));
        } else if (name == "minecraft:composite") {
            for (int n = wire::count(r); n > 0; --n) {
                Cell part = nested();
                out.insert(out.end(),part.begin(),part.end());
            }
        } else if (name == "minecraft:with_remainder") {
            out = nested();
            nested();
        } else if (name == "minecraft:only_with_component") {
            out = nested();
            auto key = wire::name(r,reg,"minecraft:data_component_type");
            out.erase(std::remove_if(out.begin(),out.end(),[&](const Icon& s){return !s->component(key);}),out.end());
        } else if (name == "minecraft:with_any_potion") {
            Cell targets = nested();
            for (int i = 0, n = reg.size("minecraft:potion"); i < n; ++i) {
                auto tag = compound({{"potion",stringTag(reg.name("minecraft:potion",i))}});
                for (auto& t : targets) {
                    auto item = copy(t);
                    item->components["minecraft:potion_contents"] = tag;
                    out.push_back(std::move(item));
                }
            }
        } else if (name == "minecraft:dyed") {
            Cell dyes = nested(), targets = nested();
            const auto& colors = tables().dyes;
            for (auto& dye : dyes) {
                auto* d = dye->component("minecraft:dye");
                auto color = colors.find(d ? d->text : "white");
                if (color == colors.end()) continue;
                for (auto& target : targets) {
                    auto item = copy(target);
                    item->count = 1;
                    item->components["minecraft:dyed_color"] = number(blend(color->second,target->component("minecraft:dyed_color")));
                    out.push_back(std::move(item));
                    if (out.size() == 16) return out;
                }
            }
        } else if (name == "minecraft:smithing_trim") {
            Cell bases = nested(), materials = nested();
            int patternId = wire::count(r);
            Nbt pattern;
            if (patternId) pattern = stringTag(reg.name("minecraft:trim_pattern",patternId-1));
            else pattern = compound({{"asset_id",stringTag(wire::id(r))},{"description",readTag(r)},{"decal",number(r.boolean(),Nbt::Byte)}});
            // Java의 객체 해시는 실행마다 바뀐다. 이쪽도 이 표시의 수명 동안 같은 예시를 쓴다.
            LegacyRandom random(std::int64_t(reinterpret_cast<std::uintptr_t>(bases.data())));
            if (!bases.empty() && !materials.empty()) for (int i = 0; i < 256 && out.size() < 16; ++i) {
                auto& base = bases[random.nextInt(int(bases.size()))];
                auto* mat = materials[random.nextInt(int(materials.size()))]->component("minecraft:provides_trim_material");
                if (!mat) continue;
                auto trim = compound({{"material",*mat},{"pattern",pattern}});
                auto* current = base->component("minecraft:trim");
                if (current && snbt(*current) == snbt(trim)) continue;
                auto item = copy(base);
                item->count = 1;
                item->components["minecraft:trim"] = std::move(trim);
                out.push_back(std::move(item));
            }
        } else throw ProtocolError("알 수 없는 조합법 표시");
        return out;
    }

    Display display(bool ghost = false) {
        Display d;
        const auto& name = reg.name("minecraft:recipe_display",r.varint());
        if (name == "minecraft:crafting_shaped") {
            d.kind = Display::Shaped;
            d.w = wire::count(r);
            d.h = wire::count(r);
        } else if (name == "minecraft:furnace") d.kind = Display::Furnace;
        else if (name == "minecraft:stonecutter") d.kind = Display::Stone;
        else if (name == "minecraft:smithing") d.kind = Display::Smith;
        else if (name != "minecraft:crafting_shapeless") throw ProtocolError("알 수 없는 조합법 종류");
        int count = d.kind == Display::Smith ? 3 : d.kind == Display::Furnace ? 2 : d.kind == Display::Stone ? 1 : wire::count(r);
        if (d.kind == Display::Shaped && std::int64_t(d.w)*d.h != count) throw ProtocolError("잘못된 조합법 크기");
        for (int i = 0; i < count; ++i) {
            if (!ghost && i == 1 && d.kind == Display::Furnace) slot();
            else d.inputs.push_back(slot());
        }
        d.result = slot();
        d.station = slot();
        if (d.kind == Display::Furnace) { r.varint(); r.f32(); }
        return d;
    }

    Recipe recipe() {
        Recipe e;
        e.id = r.varint();
        e.display = display();
        e.group = r.varint();  // 0이면 묶지 않는다.
        e.category = wire::index(r,reg,"minecraft:recipe_book_category");
        if (r.boolean()) e.needs = wire::list(r,[&]{return items();});
        int flags = r.u8();
        e.highlight = (flags & 2) != 0;
        e.toast = (flags & 1) != 0;
        return e;
    }
};

const ItemStack& pick(const Cell& values, int index = 0) {
    static const ItemStack empty;
    return values.empty() ? empty : *values[index % int(values.size())];
}

struct Collection {
    int category = -1;
    Ids members;
    std::string text, paths, spaces;
    const Language* language = nullptr;
};

}  // namespace

struct RecipeBook::Impl {
    struct Setting { bool open = false, filter = false; };
    std::array<Setting,4> settings;
    Assets assets;
    std::vector<Recipe> entries;
    std::unordered_map<int,int> byId;
    std::vector<Collection> groups;
    std::unordered_map<std::string,std::vector<ItemStack>> stone;
    int capacity = 16;
    Listener* listener = nullptr;

    void group() {
        // 바닐라는 등록 순서가 아닌 HashMap 버킷 순서로 한 탭을 채운다.
        Ids order(entries.size());
        std::iota(order.begin(),order.end(),0);
        auto bucket = [&](int i) {
            unsigned id = unsigned(entries[i].id);
            return (id ^ (id >> 16)) & unsigned(capacity-1);
        };
        std::stable_sort(order.begin(),order.end(),[&](int a, int b){return bucket(a) < bucket(b);});
        groups.clear();
        std::map<std::pair<int,int>,int> grouped;
        for (int i : order) {
            auto& e = entries[i];
            int index = int(groups.size());
            if (e.group) index = grouped.emplace(std::make_pair(e.category,e.group),index).first->second;
            if (index == int(groups.size())) groups.emplace_back().category = e.category;
            groups[index].members.push_back(i);
        }
        if (listener) listener->refresh();
    }
};

RecipeBook::RecipeBook() : impl(std::make_shared<Impl>()) {}
RecipeBook::~RecipeBook() = default;
RecipeBook& recipeBook(ScreenHost& host) {
    auto& ptr = containers::hooks(host).recipes;
    if (!ptr) ptr = std::make_shared<RecipeBook>();
    return *ptr;
}

void RecipeBook::reset() {
    auto* listener = impl->listener;
    *impl = Impl{};
    impl->listener = listener;
    if (listener) listener->refresh();
}
int RecipeBook::size() const { return int(impl->entries.size()); }
bool RecipeBook::isOpen(int type) const { return impl->settings.at(type).open; }
bool RecipeBook::filtering(int type) const { return impl->settings.at(type).filter; }
const std::vector<ItemStack>& RecipeBook::stonecutter(const ItemStack& input) const {
    static const std::vector<ItemStack> empty;
    auto it = impl->stone.find(input.item);
    return input.empty() || it == impl->stone.end() ? empty : it->second;
}

const std::vector<int>* RecipeBook::bannerTag(const std::string& fullId) const {
    const auto& banners = impl->assets.banners;
    auto it = banners.find(fullId);
    return it == banners.end() ? nullptr : &it->second;
}

void RecipeBook::readTags(Reader r) {
    for (int i = wire::count(r); i > 0; --i) {
        auto key = wire::id(r);
        auto* target = key == "minecraft:item" ? &impl->assets.tags : key == "minecraft:banner_pattern" ? &impl->assets.banners : nullptr;
        if (target) target->clear();
        if (key == "minecraft:enchantment") impl->assets.enchantments.clear();
        for (int j = wire::count(r); j > 0; --j) {
            auto name = wire::id(r);
            if (target) (*target)[name] = wire::list(r,[&]{return r.varint();});
            else if (key == "minecraft:enchantment" && name == "minecraft:tooltip_order")
                impl->assets.enchantments = wire::list(r,[&]{return r.varint();});
            else for (int k = wire::count(r); k > 0; --k) r.varint();
        }
    }
}
void RecipeBook::readTags(ScreenHost& host, Reader r) {
    readTags(r);
    impl->assets.bind(host.game.registries);
}

void RecipeBook::handle(ScreenHost& host, const Packet& packet) {
    using namespace packets::play_in;
    auto& b = *impl;
    Reader r(packet.body);
    Decoder d{r,host.game.registries,b.assets};
    switch (packet.id) {
        case LOGIN: {
            auto tags = std::move(b.assets.tags);
            auto banners = std::move(b.assets.banners);
            auto enchantments = std::move(b.assets.enchantments);
            reset();
            b.assets.tags = std::move(tags);
            b.assets.banners = std::move(banners);
            b.assets.enchantments = std::move(enchantments);
            b.assets.bind(host.game.registries);
            return;
        }
        case UPDATE_TAGS: readTags(host,r); return;
        case UPDATE_RECIPES: {
            for (int n = wire::count(r); n > 0; --n) {
                wire::id(r);
                for (int i = wire::count(r); i > 0; --i) r.varint();
            }
            b.stone.clear();
            for (int n = wire::count(r); n > 0; --n) {
                auto inputs = d.items();
                auto result = d.slot();
                for (int id : inputs) b.stone[d.reg.name("minecraft:item",id)].push_back(pick(result));
            }
            return;
        }
        case RECIPE_BOOK_SETTINGS:
            for (auto& setting : b.settings) setting = {r.boolean(),r.boolean()};
            if (b.listener) b.listener->refresh();
            return;
        case RECIPE_BOOK_ADD: {
            auto list = wire::list(r,[&]{return d.recipe();});
            if (r.boolean()) { b.byId.clear(); b.entries.clear(); }
            for (auto& e : list) {
                if (e.toast && notify) notify(pick(e.display.station),pick(e.display.result));
                e.display.station.clear();
                const auto [it,added] = b.byId.emplace(e.id,int(b.entries.size()));
                if (added) {
                    b.entries.push_back(std::move(e));
                    if (size() > b.capacity*3/4) b.capacity *= 2;
                } else {
                    auto& old = b.entries[it->second];
                    e.highlight |= old.highlight;
                    old = std::move(e);
                }
            }
            b.group();
            return;
        }
        case RECIPE_BOOK_REMOVE: {
            for (int n = wire::count(r); n > 0; --n) b.byId.erase(r.varint());
            auto removed = [&](const Recipe& e){return !b.byId.count(e.id);};
            b.entries.erase(std::remove_if(b.entries.begin(),b.entries.end(),removed),b.entries.end());
            for (int i = 0; i < size(); ++i) b.byId.at(b.entries[i].id) = i;
            b.group();
            return;
        }
        case PLACE_GHOST_RECIPE:
            if (r.varint() == host.play.inventory.containerId() && b.listener) b.listener->fillGhost(d.display(true));
            return;
    }
}

namespace {

struct Contents {
    Ids count, next, assigned;
    std::vector<unsigned> seen;
    unsigned pass = 0;
    int matched = 0;

    bool update(const Inventory& inv, const Registries& reg, int grid) {
        next.assign(reg.size("minecraft:item"),0);
        auto account = [&](const ItemStack& item, bool simple) {
            if (item.empty()) return;
            if (simple) {
                auto* damage = item.component("minecraft:damage");
                auto* ench = item.component("minecraft:enchantments");
                if (item.component("minecraft:custom_name") || (ench && !ench->fields.empty()) ||
                    (damage && damage->i32() > 0 && item.component("minecraft:max_damage") && !item.component("minecraft:unbreakable"))) return;
            }
            int id = reg.id("minecraft:item",item.item);
            auto* limit = item.component("minecraft:max_stack_size");
            if (id >= 0) next[id] += std::min(item.count,limit ? limit->i32() : 1);
        };
        for (int i = 0; i < 36; ++i) account(inv.item(i),true);
        if (grid) for (int i = 1; i <= grid*grid; ++i) account(inv.slot(i),true);
        else for (int i = 0; i < 3; ++i) account(inv.slot(i),false);
        if (next == count) return false;
        seen.resize(next.size());
        next.swap(count);
        return true;
    }

    // 같은 나무판자를 여러 재료에 쓸 수 있다. 먼저 배정한 재료를 다른 후보로 옮길 수 있는지도 본다.
    bool allocate(const std::vector<Ids>& needs, int index) {
        for (int id : needs[index]) {
            if (id < 0 || id >= int(count.size()) || seen[id] == pass) continue;
            seen[id] = pass;
            if (count[id] > 0) {
                --count[id];
                assigned[index] = id;
                return true;
            }
            for (int j = 0; j < matched; ++j) if (assigned[j] == id && allocate(needs,j)) {
                assigned[index] = id;
                return true;
            }
        }
        return false;
    }
    bool canCraft(const Recipe& e) {
        if (!e.needs) return false;
        const int n = int(e.needs->size());
        assigned.resize(n);
        for (matched = 0; matched < n; ++matched) {
            if (!++pass) { std::fill(seen.begin(),seen.end(),0); ++pass; }
            if (!allocate(*e.needs,matched)) break;
        }
        for (int i = 0; i < matched; ++i) ++count[assigned[i]];
        return matched == n;
    }
};

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c-'A'+'a');
    return s;
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && static_cast<unsigned char>(s.front()) <= 32) s.remove_prefix(1);
    while (!s.empty() && static_cast<unsigned char>(s.back()) <= 32) s.remove_suffix(1);
    return s;
}
std::string plain(const Component& value, const Language& language) {
    std::u16string s;
    for (auto& part : flatten(value,language)) s += part.text;
    for (auto i = s.find(u'§'); i != s.npos; i = s.find(u'§',i)) s.erase(i,2);
    return lower(widgets::utf8(s));
}

bool matches(Collection& c, const std::vector<Recipe>& entries, ScreenHost& host, std::string_view search) {
    if (search.empty()) return true;
    if (!c.language || c.language != host.language) {
        c.text.clear(); c.spaces.clear(); c.paths.clear();
        for (int index : c.members) for (auto& item : entries[index].display.result) {
            auto id = splitId(item->item);
            c.spaces += id.first + '\n';
            c.paths += id.second + '\n';
            if (host.language) for (auto& component : itemTooltip(*item,false,&host.game.registries)) {
                auto text = plain(component,*host.language);
                auto line = trim(text);
                if (!line.empty()) { c.text += line; c.text += '\n'; }
            }
        }
        c.language = host.language;
    }
    auto colon = search.find(':');
    if (colon == search.npos) return c.text.find(search) != c.text.npos;
    auto path = trim(search.substr(colon+1));
    return c.spaces.find(trim(search.substr(0,colon))) != c.spaces.npos &&
           (c.paths.find(path) != c.paths.npos || c.text.find(path) != c.text.npos);
}

bool sameIcon(const ItemStack& a, const ItemStack& b) {
    if (&a == &b) return true;
    if (a.item != b.item || a.components.size() != b.components.size()) return false;
    auto j = b.components.begin();
    for (auto& [k,v] : a.components) {
        if (j->first != k || snbt(j->second) != snbt(v)) return false;
        ++j;
    }
    return true;
}

void imageButton(Button& b, const std::string& name) {
    b.kind = Button::Image;
    b.sprite = "recipe_book/"+name;
    b.spriteHighlighted = b.sprite+"_highlighted";
}
bool animate(GuiGraphics& g, const GuiRect& box, float& time, float partial, bool tab) {
    if (time <= 0) return false;
    float scale = 1.f + .1f*float(std::sin(double(time/15.f * 3.1415927f)));
    float x = float(box.x+8), y = float(box.y+12);
    g.push();
    g.translate(x,y);
    g.scale(tab ? 1.f : scale,scale);
    g.translate(-x,-y);
    time -= partial;
    return true;
}

struct Tab {
    Button button;
    int category;
    float time = 0;
    ItemStack first, second;
    Ids groups;
    Tab(ScreenHost& host, const TabInfo& info) :
        button(host,{},{}), category(info.category), first(newItemStack(info.first)) {
        if (info.second != "-") second = newItemStack(info.second);
        button.kind = Button::Image;
        button.sprite = "recipe_book/tab";
        button.spriteHighlighted = "recipe_book/tab_selected";
    }
};
struct Choice {
    Ids entries;
    bool craftable = false;
};
struct PageSlot {
    Button button;
    int group = -1;
    bool same = true;
    float time = 0;
    explicit PageSlot(ScreenHost& host) : button(host,{},{}) { button.kind = Button::Image; }
};
struct Ghost {
    int index;
    bool result;
    Cell items;
};

}  // namespace

struct RecipePanel::Impl : Listener {
    ScreenHost& host;
    std::shared_ptr<RecipeBook::Impl> book;
    Inventory& inv;
    const int type, grid;
    bool visible = false, narrow = false, control = false, shift = false, ignore = false, ready = false;
    int x = 0, y = 0, left = 0, width = 0, height = 0;
    int selected = 0, page = 0, pages = 0, hover = -1;
    int last = -1, placed = -1;
    float time = 0;
    EditBox search;
    Button toggle, filter, forward, back;
    Contents contents;
    std::vector<Tab> tabs;
    std::vector<Choice> options;
    std::vector<PageSlot> buttons;
    Ids filtered;
    std::vector<bool> craftable;
    std::string query;
    StyledText pageLabel;
    std::vector<Ghost> ghosts;
    std::vector<Button> overlay;
    Ids overlayIds;
    GuiRect overlayBox;
    ItemContext fake, player;
#if MC >= 260400
    std::function<void(Widget*)>* wantFocus = nullptr;
    int opener = -1;  // 열린 갈래의 단추
    Widget* own = nullptr;  // 화면 없이 책만 쓸 때의 초점
    void focus(Widget* w) {
        if (*wantFocus) return (*wantFocus)(w);
        if (own) own->setFocused(false);
        own = w;
        if (w) w->setFocused(true);
    }
    bool optionFocused() const { return std::any_of(overlay.begin(),overlay.end(),[](const Button& b){return b.focused;}); }
    bool holdsFocus() const {
        return search.focused || filter.focused || forward.focused || back.focused || optionFocused() ||
            std::any_of(tabs.begin(),tabs.end(),[](const Tab& t){return t.button.focused;}) ||
            std::any_of(buttons.begin(),buttons.end(),[](const PageSlot& b){return b.button.focused;});
    }
    void dropOptions(bool toOpener = false) {  // hideOverlay, closeOverlay
        if (toOpener && opener >= 0 && buttons[opener].button.visible) focus(&buttons[opener].button);
        else if (optionFocused()) focus(nullptr);
        overlay.clear();
    }
#endif

    Impl(ScreenHost& h, RecipeBook& state) :
        host(h), book(state.impl), inv(h.play.inventory),
        type(inv.type()=="minecraft:furnace" ? 1 : inv.type()=="minecraft:blast_furnace" ? 2 : inv.type()=="minecraft:smoker" ? 3 : 0),
        grid(type ? 0 : inv.containerId() ? 3 : 2),
        search(host,{},Component::translatable("itemGroup.search")), toggle(host,{},{}), filter(host,{},{}), forward(host,{},{}), back(host,{},{}) {
        imageButton(toggle,"button");
        imageButton(forward,"page_forward");
        imageButton(back,"page_backward");
        forward.tooltip = Component::translatable("gui.recipebook.next_page");
        back.tooltip = Component::translatable("gui.recipebook.previous_page");
        search.hint = Component::translatable("gui.recipebook.search_hint");
        search.hint->style.color = 0xaaaaaa;
        search.hint->style.italic = true;
        search.color = 0xffffffff;
        search.setMaxLength(50);
        search.responder = [this](const std::string& text) {
            auto value = lower(text);
            if (query == value) return;
            query = std::move(value);
            if (visible) updateList();
        };
        toggle.onPress = [this]{setOpen(!visible);};
        filter.onPress = [this] {
            auto& flag = book->settings[type].filter;
            flag = !flag;
            sendSettings();
            select(false);
        };
        forward.onPress = [this]{++page; updatePage();};
        back.onPress = [this]{--page; updatePage();};
        book->listener = this;
    }
    ~Impl() { if (book->listener == this) book->listener = nullptr; }
    bool filtering() const { return book->settings[type].filter; }
    int current() const { return int(time/30.f); }
    // 탭과 미리보기의 소유자는 비어 있지만 월드 시각과 차원은 모델에 전달된다.
    void contexts(float partial) {
        auto& game = host.game;
        const auto& dim = game.world.dimension();
        fake.level = dim.type >= 0;
        fake.dimension = dim.name;
        fake.gameTime = game.clocks.gameTime;
        fake.tickRateNormal = game.running();
        fake.shiftDown = shift;
        if (game.environment) {
            fake.sunAngle = game.environment->number("visual/sun_angle",partial);
            fake.moonPhase = int(game.environment->number("visual/moon_phase",partial));
        }
        player = fake;
        if (auto* e = game.entities.find(game.playerId)) {
            player.owner = player.living = player.player = player.localPlayer = true;
            player.viewEntity = e == game.cameraEntity();
            player.entityType = "minecraft:player";
            player.x = e->pos[0]; player.y = e->pos[1]; player.z = e->pos[2];
            player.yaw = e->yRot;
        }
        auto place = [](const GlobalPos& p){return ItemContext::Place{p.dimension,p.pos[0],p.pos[1],p.pos[2]};};
        if (game.spawn) player.spawn = place(*game.spawn);
        if (game.lastDeath) player.lastDeath = place(*game.lastDeath);
    }
    void owned(GuiGraphics& g, const ItemStack& item, int px, int py) {
        player.cooldown = inv.cooldownPercent(item);
        g.item(item,px,py,player);
    }
    void position() {
        left = visible && !narrow ? 177 + (width-376)/2 : (width-176)/2;
        toggle.box = {left+(grid==2 ? 104 : grid ? 5 : 20),height/2-(grid==2 ? 22 : 49),20,18};
    }
    void sendSettings() const {
        if (host.send) host.send(packets::play_out::RECIPE_BOOK_CHANGE_SETTINGS,Writer().varint(type).boolean(visible).boolean(filtering()));
    }
    void init() {
        if (buttons.empty()) {
            buttons.reserve(20);
            for (int i = 0; i < 20; ++i) buttons.emplace_back(host);
            for (auto& info : tables().tabs[type]) tabs.emplace_back(host,info);
#if MC >= 260400
            for (int i = 0; i < 20; ++i) buttons[i].button.onPressWithMods = [this,i](InputMods mods) {
                const auto& entries = options[buttons[i].group].entries;
                place(entries[current()%int(entries.size())],mods.shift(),false);
            };
            for (auto& tab : tabs) {
                std::string name = tab.category < 0 ? "gui.recipebook.tab.all" : host.game.registries.name("minecraft:recipe_book_category",tab.category);
                if (tab.category >= 0) name = "recipe_book_category." + name.replace(name.find(':'),1,".");
                tab.button.tooltip = Component::translatable(name);
            }
#endif
        }
        x = (width-147)/2 - (narrow ? 0 : 86);
        y = (height-166)/2;
        search.box = {x+25,y+13,81,14};
#if MC < 260400
        search.setFocused(false);
#endif
        filter.box = {x+110,y+12,26,16};
        forward.box = {x+93,y+137,12,17};
        back.box = {x+38,y+137,12,17};
        for (int i = 0; i < 20; ++i) buttons[i].button.box = {x+11+25*(i%5),y+31+25*(i/5),25,25};
        for (auto& tab : tabs) tab.time = 0;
        refresh();
    }
    void setOpen(bool open) {
        visible = book->settings[type].open = open;
        if (open) init();
        else {
#if MC >= 260400
            if (holdsFocus()) focus(nullptr);
            overlay.clear();
#else
            overlay.clear();
            search.setFocused(false);
#endif
        }
        position();
        sendSettings();
    }
    void refresh() override {
        if (!ready || !visible) return;
#if MC >= 260400
        dropOptions();  // 갈래가 가리키던 조합법의 번호가 바뀐다
#else
        overlay.clear();
#endif
        contents.update(inv,host.game.registries,grid);
        options.resize(book->groups.size());
        for (auto& tab : tabs) tab.groups.clear();
        for (int i = 0; i < int(book->groups.size()); ++i) {
            for (auto& tab : tabs) if (tab.category == book->groups[i].category) tab.groups.push_back(i);
        }
        for (int i = 1; i < int(tabs.size()); ++i)
            tabs[0].groups.insert(tabs[0].groups.end(),tabs[i].groups.begin(),tabs[i].groups.end());
        select(true);
    }
    void select(bool updateTabs) {
        static const char* names[] = {"craftable","smeltable","blastable","smokable"};
        imageButton(filter,std::string(type ? "furnace_filter_" : "filter_") + (filtering() ? "enabled" : "disabled"));
        filter.tooltip = Component::translatable(std::string("gui.recipebook.toggleRecipes.")+(filtering() ? names[type] : "all"));
        craftable.assign(book->entries.size(),false);
        int row = 0;
        for (auto& tab : tabs) {
            bool shown = tab.category < 0;
            if (!shown) for (int index : tab.groups) {
                auto& choice = options[index];
                choice.entries.clear();
                choice.craftable = false;
                for (int i : book->groups[index].members) {
                    const auto& e = book->entries[i];
                    if (!e.display.fits(grid)) continue;
                    shown = true;
                    craftable[i] = contents.canCraft(e);
                    choice.craftable |= craftable[i];
                    if (filtering() && !craftable[i]) continue;
                    choice.entries.push_back(i);
                    if (updateTabs && e.highlight) tab.time = 15;
                }
            }
            if (updateTabs) {
                tab.button.visible = shown;
                if (shown) tab.button.box = {x-30,y+3+27*row++,35,27};
            }
        }
#if MC >= 260400
        if (updateTabs && !tabs[selected].button.visible) {  // updateTabs: 고른 탭이 없어졌으면 첫 탭
            if (tabs[selected].button.focused) focus(&tabs[0].button);
            selected = 0;
        }
#endif
        updateList();
    }

    void updateList() {
        filtered.clear();
        for (int index : tabs[selected].groups) {
            if (!options[index].entries.empty() && matches(book->groups[index],book->entries,host,query))
                filtered.push_back(index);
        }
        pages = (int(filtered.size()) + 19)/20;
        if (page >= pages) page = 0;
        updatePage();
    }

    void updatePage() {
        hover = -1;
        forward.visible = page+1 < pages;
        back.visible = page > 0;
#if MC >= 260400
        if (host.byKeys()) {  // updateArrowButtons
            if (forward.focused && !forward.visible) focus(&back);
            else if (back.focused && !back.visible) focus(&forward);
        }
#endif
        if (pages > 1 && host.language) {
            auto label = Component::translatable("gui.recipebook.page",{Component::literal(std::to_string(page+1)),Component::literal(std::to_string(pages))});
            pageLabel = visualOrder(flatten(label,*host.language));
        }
        for (int i = 0; i < 20; ++i) {
            auto& b = buttons[i];
            int index = page*20+i;
            b.button.visible = index < int(filtered.size());
            if (!b.button.visible) continue;
            b.group = filtered[index];
            auto& choice = options[b.group];
            bool multiple = choice.entries.size() > 1;
            b.button.sprite = std::string("recipe_book/slot_") + (multiple ? "many_" : "") + (choice.craftable ? "craftable" : "uncraftable");
            b.same = true;
            const ItemStack* first = nullptr;
            for (int j : choice.entries) {
                auto& e = book->entries[j];
                if (e.highlight) {
                    e.highlight = false;
                    b.time = 15;
                    if (host.send) host.send(packets::play_out::RECIPE_BOOK_SEEN_RECIPE,Writer().varint(e.id));
                }
                if (multiple && b.same) for (auto& result : e.display.result) {
                    if (!first) first = result.get();
                    else if (!sameIcon(*first,*result)) { b.same = false; break; }
                }
            }
        }
    }

    const ItemStack& display(const PageSlot& b) const {
        auto& entries = options[b.group].entries;
        int n = int(entries.size());
        return pick(book->entries[entries[current()%n]].display.result,current()/n);
    }

    void fillGhost(Display&& d) override {
        ghosts.clear();
        auto put = [&](int slot, bool result, Cell& items) {
            if (!items.empty()) ghosts.push_back({slot,result,std::move(items)});
        };
        put(grid ? 0 : 2,true,d.result);
        if (grid && (d.kind == Display::Shaped || d.kind == Display::Shapeless)) {
            int count = std::min(int(d.inputs.size()),grid*grid);
            for (int i = 0; i < count; ++i) {
                int slot = d.position(i,grid);
                if (slot < grid*grid) put(slot+1,false,d.inputs[i]);
            }
        }
        if (!grid && d.kind == Display::Furnace) {
            put(0,false,d.inputs[0]);
            if (inv.slot(1).empty()) put(1,false,d.inputs[1]);
        }
    }

    bool place(int index, bool useMaxItems, bool repeat) {
        int id = book->entries[index].id;
        if (placed == id && !craftable[index]) return false;
        last = placed = id;
        ghosts.clear();
        if (host.send) host.send(packets::play_out::PLACE_RECIPE,Writer().varint(inv.containerId()).varint(id).boolean(useMaxItems));
        if ((!repeat || MC >= 260400) && narrow) setOpen(false);
        return true;
    }

    void showOptions(const PageSlot& b) {
        overlayIds.clear();
        for (bool can : {true,false}) for (int i : options[b.group].entries)
            if (craftable[i] == can) overlayIds.push_back(i);
        int n = int(overlayIds.size());
        int columns = n <= 16 ? 4 : 5, rows = (n + columns-1)/columns;
        int ox = b.button.box.x, oy = b.button.box.y;
        int dx = ox + std::min(n,columns)*25 - (x+123);
        constexpr int low = MC >= 260400 ? 144 : 146, high = low - 150;  // 책의 가운데에서 위로 100, 아래로 50
        int dy = oy + rows*25 - (y+low);
        if (dx > 0) ox -= dx/25*25;
        if (dy > 0) oy -= (dy+24)/25*25;
        if (oy < y+high) oy += (y+high-oy)/25*25;
        overlayBox = {ox,oy,std::min(n,columns)*25+8,rows*25+8};
        overlay.clear();
        overlay.reserve(n);
        for (int i = 0; i < n; ++i) {
            auto box = GuiRect{ox+4+25*(i%columns),oy+5+25*(i/columns),24,24};
            auto& button = overlay.emplace_back(host,box,Component{});
            imageButton(button,std::string(type ? "furnace_overlay" : "crafting_overlay")+(craftable[overlayIds[i]] ? "" : "_disabled"));
#if MC >= 260400
            button.onPressWithMods = [this,i](InputMods mods) { place(overlayIds[i],mods.shift(),false); };
#endif
        }
    }
#if MC >= 260400
    bool openOptions(int i) {  // RecipeButton.openOverlay, RecipeBookComponent.tryOpenOverlay
        if (!overlay.empty() || options[buttons[i].group].entries.size() == 1) return false;
        showOptions(buttons[i]);
        opener = i;
        if (!overlay.empty()) focus(&overlay.front());
        if (host.sound) host.sound("minecraft:ui.button.click",.25f,1);
        return true;
    }
#endif

    void drawOptions(GuiGraphics& g, int mx, int my, float partial) {
        if (overlay.empty()) return;
        auto box = overlayBox;
        g.sprite("recipe_book/overlay_recipe",box.x,box.y,box.w,box.h);
        for (int i = 0; i < int(overlay.size()); ++i) {
            auto& b = overlay[i];
            b.draw(g,mx,my,partial);
            auto& d = book->entries[overlayIds[i]].display;
            for (int j = 0; j < int(d.inputs.size()); ++j) if (!d.inputs[j].empty()) {
                int p = d.position(j,3);
                g.push();
                g.translate(float(b.box.x+5+(p%3)*7),float(b.box.y+5+(p/3)*7));
                g.scale(.375f,.375f);
                g.translate(-8.f,-8.f);
                owned(g,pick(d.inputs[j],current()),0,0);
                g.pop();
            }
        }
    }

#if MC >= 260400
    void draw(GuiGraphics& g, int mouseX, int mouseY, float partial) {
        if (!visible) return;
        contexts(partial);
        if (!control) time += partial;
        const int mx = overlay.empty() ? mouseX : -1, my = overlay.empty() ? mouseY : -1;  // 갈래가 열려 있으면 뒤의 것은 마우스를 모른다
        g.blit("textures/gui/recipe_book.png",x,y,x+147,y+166,1.f/256,148.f/256,1.f/256,167.f/256);
        for (int i = 0; i < int(tabs.size()); ++i) {  // ItemTabButton
            auto& tab = tabs[i];
            if (!tab.button.visible) continue;
            const auto& box = tab.button.box;
            const bool pop = tab.time > 0;
            if (pop) {
                const float cx = float(box.x)+float(box.w)/2, cy = float(box.y)+float(box.h)/2;
                g.push();
                g.translate(cx,cy);
                g.scale(1,1.f + .1f*float(std::sin(double(tab.time/15.f * 3.1415927f))));
                g.translate(-cx,-cy);
                tab.time -= partial;
            }
            tab.button.highlight = i == selected;
            if (i == selected) g.push(), g.translate(-2,0);
            const int cursor = g.cursor;
            tab.button.draw(g,mx,my,partial);
            if (i == selected) g.cursor = cursor;
            g.item(tab.first,box.x+(tab.second.empty() ? 9 : 3),box.y+5,fake);
            if (!tab.second.empty()) g.item(tab.second,box.x+14,box.y+5,fake);
            if (i == selected) g.pop();
            if (pop) g.pop();
        }
        search.draw(g,mx,my,partial);
        filter.draw(g,mx,my,partial);
        if (pages > 1) g.centeredText(pageLabel,x+73,y+141,0xffffffff);
        hover = -1;
        g.enableScissor(x+11,y+31,x+142,y+131);  // RecipeBookPage 의 ScrollableLayout: 칸 125 와 막대 자리 6
        for (int i = 0; i < 20; ++i) {  // RecipeButton
            auto& b = buttons[i];
            if (!b.button.visible) continue;
            auto& box = b.button.box;
            bool pop = animate(g,box,b.time,partial,false);
            b.button.draw(g,mx,my,partial);
            const bool hot = b.button.highlighted();
            if (hot) hover = i, g.sprite("recipe_book/slot_highlight_back",box.x,box.y,box.w,box.h);
            const auto& stack = display(b);
            bool layered = options[b.group].entries.size() > 1 && b.same;
            if (layered) owned(g,stack,box.x+5,box.y+5);
            int offset = layered ? 3 : 4;
            g.item(stack,box.x+offset,box.y+offset,fake);
            if (hot) g.sprite("recipe_book/slot_highlight_front",box.x,box.y,box.w,box.h);
            if (pop) g.pop();
        }
        g.disableScissor();
        back.draw(g,mx,my,partial);
        forward.draw(g,mx,my,partial);
        g.nextStratum();
        drawOptions(g,mouseX,mouseY,partial);
    }

    bool click(const MousePress& e) {  // RecipeBookComponent.mouseClicked: 눌린 것이 초점을 받는다
        if (!overlay.empty()) {
            for (int i = 0; i < int(overlay.size()); ++i) if (overlay[i].contains(e.x,e.y) && e.button == 1) {
                focus(&overlay[i]);
                overlay[i].pressed(e);
                return true;
            }
            dropOptions(true);
            return true;
        }
        if (e.button == 1 && e.x >= x+8 && e.x < search.box.x && e.y >= search.box.y && e.y < search.box.bottom()) { focus(&search); return true; }  // 돋보기
        for (auto& tab : tabs) if (e.button == 1 && tab.button.enabled() && tab.button.contains(e.x,e.y)) { focus(&tab.button); return true; }
        for (Widget* w : {static_cast<Widget*>(&search),static_cast<Widget*>(&filter),static_cast<Widget*>(&back),static_cast<Widget*>(&forward)})
            if (w->pressed(e)) { focus(w); return true; }
        for (int i = 0; i < int(buttons.size()); ++i) {
            auto& b = buttons[i].button;
            if (!b.enabled() || !b.contains(e.x,e.y)) continue;
            if (e.button == 3 && openOptions(i)) return true;
            if (!b.pressed(e)) return false;
            if (visible) focus(&b);
            return true;
        }
        return false;
    }
#else
    void draw(GuiGraphics& g, int mx, int my, float partial) {
        if (!visible) return;
        contexts(partial);
        if (!control) time += partial;
        g.blit("textures/gui/recipe_book.png",x,y,x+147,y+166,1.f/256,148.f/256,1.f/256,167.f/256);
        search.draw(g,mx,my,partial);
        for (int i = 0; i < int(tabs.size()); ++i) {
            auto& tab = tabs[i];
            if (!tab.button.visible) continue;
            auto& box = tab.button.box;
            bool pop = animate(g,box,tab.time,partial,true);
            tab.button.highlight = i == selected;
            if (i == selected) g.push(), g.translate(-2,0);
            const int cursor = g.cursor;
            tab.button.draw(g,mx,my,partial);
            if (i == selected) g.cursor = cursor;
            g.item(tab.first,box.x+(tab.second.empty() ? 9 : 3),box.y+5,fake);
            if (!tab.second.empty()) g.item(tab.second,box.x+14,box.y+5,fake);
            if (i == selected) g.pop();
            if (pop) g.pop();
        }
        filter.draw(g,mx,my,partial);
        if (pages > 1) g.centeredText(pageLabel,x+73,y+141,0xffffffff);
        hover = -1;
        for (int i = 0; i < 20; ++i) {
            auto& b = buttons[i];
            if (!b.button.visible) continue;
            auto& box = b.button.box;
            bool pop = animate(g,box,b.time,partial,false);
            b.button.draw(g,mx,my,partial);
            if (b.button.hovered) hover = i;
            const auto& stack = display(b);
            bool layered = options[b.group].entries.size() > 1 && b.same;
            if (layered) owned(g,stack,box.x+5,box.y+5);
            int offset = layered ? 3 : 4;
            g.item(stack,box.x+offset,box.y+offset,fake);
            if (pop) g.pop();
        }
        forward.draw(g,mx,my,partial);
        back.draw(g,mx,my,partial);
        g.nextStratum();
        drawOptions(g,mx,my,partial);
    }

    bool click(const MousePress& e) {
        if (!overlay.empty()) {
            for (int i = 0; i < int(overlay.size()); ++i)
                if (overlay[i].pressed(e)) return place(overlayIds[i],e.mods.shift(),false);
            overlay.clear();
            return true;
        }
        if (forward.pressed(e) || back.pressed(e)) return true;
        if (e.button == 1 || e.button == 3) {
            auto leftClick = e;
            leftClick.button = 1;
            for (auto& b : buttons) if (b.button.pressed(leftClick)) {
                const auto& entries = options[b.group].entries;
                if (e.button == 1) return place(entries[current()%int(entries.size())],e.mods.shift(),false);
                if (entries.size() > 1) showOptions(b);
                return true;
            }
        }
        if ((e.x >= x+8 && e.x < x+33 && e.y >= y+13 && e.y < y+27) || search.pressed(e)) {
            search.setFocused(true);
            return true;
        }
        search.setFocused(false);
        if (filter.pressed(e)) return true;
        for (int i = 0; i < int(tabs.size()); ++i) {
            if (!tabs[i].button.pressed(e)) continue;
            if (selected != i) {
                selected = i;
                page = 0;
                updateList();
            }
            return true;
        }
        return false;
    }
#endif
};

RecipePanel::RecipePanel(ScreenHost& h) : RecipePanel(h,recipeBook(h)) {}
RecipePanel::RecipePanel(ScreenHost& h, RecipeBook& state) : Screen(h), impl(std::make_unique<Impl>(h,state)) {
#if MC >= 260400
    impl->wantFocus = &wantFocus;
    impl->toggle.tooltip = Component::translatable("gui.recipebook.tooltip");
#endif
}
RecipePanel::~RecipePanel() = default;
// 닫힌 화면은 조금 뒤에 지워진다 (ScreenStack::leaving). 그사이에 온 조합법을 여기서 "봤다"고 하면 안 된다 (바닐라는 지금 뜬 화면에만 알린다)
void RecipePanel::closed() { if (impl->book->listener == impl.get()) impl->book->listener = nullptr; }
void RecipePanel::layout(int w, int h) {
    Screen::layout(w,h);
    auto& p = *impl;
    p.book->listener = &p;  // 가려져 closed() 를 거친 화면도 다시 뜨면 여기로 온다
    p.width = w;
    p.height = h;
    p.narrow = w < 379;
    p.visible = p.book->settings[p.type].open;
    p.ready = true;
    p.position();
    if (p.visible) p.init();
}
void RecipePanel::tick() {
    auto& p = *impl;
    bool open = p.book->settings[p.type].open;
    if (open != p.visible) p.setOpen(open);
    if (p.visible && p.contents.update(p.inv,host.game.registries,p.grid)) p.select(false);
}
int RecipePanel::left() const { return impl->left; }
bool RecipePanel::covered() const { return impl->narrow && impl->visible; }
bool RecipePanel::outside(double x, double y) const {
    auto& p = *impl;
#if MC >= 260400
    const GuiRect bar{p.x-30,p.y+3,35,27*int(p.tabs.size())};
    return !p.visible || (!(x > p.left-147 && x < p.left && y > p.y && y < p.y+166) && !(x >= bar.x && x < bar.right() && y >= bar.y && y < bar.bottom()));
#else
    return !p.visible || (!(x > p.left-147 && x < p.left && y > p.y && y < p.y+166) &&
                         !p.tabs[p.selected].button.highlighted());
#endif
}
void RecipePanel::slotClicked(int index) {
    auto& p = *impl;
    if (index < 0 || index > (p.grid ? p.grid*p.grid : 2)) return;
    p.ghosts.clear();
    p.placed = -1;
    if (p.visible && p.contents.update(p.inv,host.game.registries,p.grid)) p.select(false);
}
void RecipePanel::drawButton(GuiGraphics& g, int mx, int my) {
    if (!covered()) impl->toggle.draw(g,mx,my,0);
}
void RecipePanel::drawGhost(GuiGraphics& g, const std::vector<GuiRect>& slots, float partial) {
    auto& p = *impl;
    if (covered() || p.ghosts.empty()) return;
    p.contexts(partial);
    for (auto& ghost : p.ghosts) {
        if (ghost.index >= int(slots.size())) continue;
        auto box = slots[ghost.index];
        int x = box.x, y = box.y;
        int border = ghost.result && p.grid != 2 ? 4 : 0;
        const auto& item = pick(ghost.items,p.current());
        g.fill(x-border,y-border,x+16+border,y+16+border,822018048);
        g.item(item,x,y,p.fake);
        g.fill(x,y,x+16,y+16,822083583);
        if (ghost.result) g.itemDecorations(item,x,y,p.inv.cooldownPercent(item,partial));
        if (auto draw=addons::Controls::item) draw(g,item,x,y,"slot");
    }
}
void RecipePanel::draw(GuiGraphics& g, int mx, int my, float partial) { impl->draw(g,mx,my,partial); }
#if MC >= 260400
void RecipePanel::tooltip(GuiGraphics& g, int mx, int my, int) {  // 빈 칸의 유령은 칸이 스스로 보인다 (ghost)
    auto& p = *impl;
    if (!p.visible) return;
    if (p.hover >= 0 && p.overlay.empty()) {
        const auto& b = p.buttons[p.hover];
        const auto& item = p.display(b);
        auto lines = itemTooltip(item,containers::advanced(host),&host.game.registries);
        if (p.options[b.group].entries.size() > 1) lines.push_back(Component::translatable(host.byKeys() ? "gui.recipebook.moreRecipes.keyboard" : "gui.recipebook.moreRecipes"));
        drawItemTip(g,item,itemTip(g,item,lines),mx,my,host.byKeys() ? std::optional<GuiRect>(b.button.box) : std::nullopt);
    }
}

bool RecipePanel::pressed(const MousePress& e) {
    auto& p = *impl;
    p.control = e.mods.control();
    p.shift = e.mods.shift();
    if (p.visible && !host.game.spectator() && p.click(e)) return true;
    if (covered()) return true;
    if (!p.toggle.pressed(e)) return false;
    p.focus(&p.toggle);
    return true;
}
bool RecipePanel::key(const KeyPress& e) {  // AbstractRecipeBookScreen.keyPressed 의 앞부분
    auto& p = *impl;
    p.ignore = false;
    p.control = e.mods.control();
    p.shift = e.mods.shift();
    if (!p.visible || host.game.spectator()) return false;
    if (e.key == 41) {
        if (!p.overlay.empty()) { p.dropOptions(true); return true; }
        if (p.holdsFocus()) p.focus(nullptr);
        if (p.narrow) { p.setOpen(false); return true; }
        return false;
    }
    if (!containers::Bindings{host.options.keys, e.key}.chat() || p.search.focused || !p.overlay.empty()) return false;
    p.ignore = true;
    p.focus(&p.search);
    return true;
}
void RecipePanel::focusNodes(std::vector<FocusNode>& out) {
    auto& p = *impl;
    if (p.visible) {
        FocusNode book{nullptr,{p.x,p.y,147,166}}, bar{nullptr,{p.x-30,p.y+3,35,27*int(p.tabs.size())}};
        bar.inside = false, bar.entry = &p.tabs[p.selected].button;
        for (auto& tab : p.tabs) if (tab.button.visible) bar.children.push_back({&tab.button});
        book.children.push_back(std::move(bar));
        book.children.push_back({&p.search});
        book.children.push_back({&p.filter});
        if (!p.overlay.empty()) {
            FocusNode options{nullptr,p.overlayBox};
            options.inside = false, options.trap = true;
            for (auto& b : p.overlay) options.children.push_back({&b});
            book.children.push_back(std::move(options));
        }
        FocusNode page{nullptr,{p.x+11,p.y+31,125,126}}, grid{nullptr,{p.x+11,p.y+31,131,100}};
        grid.inside = false, grid.active = p.overlay.empty();
        for (auto& b : p.buttons) grid.children.push_back({&b.button});
        page.children.push_back(std::move(grid));
        page.children.push_back({&p.back});
        page.children.push_back({&p.forward});
        book.children.push_back(std::move(page));
        out.push_back(std::move(book));
    }
    out.push_back({&p.toggle});
    out.back().tab = p.grid == 2 ? 9 : 0;  // InventoryScreen.getRecipeBookButtonTabOrderGroup
}
void RecipePanel::focused(Widget* now) {  // TabNavigationBar.setFocused
    auto& p = *impl;
    for (int i = 0; i < int(p.tabs.size()); ++i) if (&p.tabs[i].button == now && i != p.selected) {
        p.selected = i;
        p.page = 0;
        if (host.sound) host.sound("minecraft:ui.button.click",.25f,1);
        p.updateList();
        return;
    }
}
bool RecipePanel::keyOn(Widget* now, const KeyPress& e) {
    auto& p = *impl;
    if (!p.visible || host.game.spectator()) return false;
    for (auto& tab : p.tabs) if (&tab.button == now) {
        if (!e.mods.control()) return false;
        std::vector<int> shown;
        for (int i = 0; i < int(p.tabs.size()); ++i) if (p.tabs[i].button.visible) shown.push_back(i);
        const int count = int(shown.size()), at = int(std::find(shown.begin(),shown.end(),p.selected) - shown.begin());
        int to = -1;
        if (e.code >= '0' && e.code <= '9') to = (e.code-'0'+9)%10;
        else if (e.key >= 89 && e.key <= 98) to = e.key-89;
        else if (e.key == 43) to = (at + (e.mods.shift() ? count-1 : 1)) % count;
        if (to < 0) return false;
        p.focus(&p.tabs[shown[std::min(to,count-1)]].button);
        return true;
    }
    const bool select = e.key == 40 || e.key == 44 || e.key == 88;
    if (select && e.mods.control()) for (int i = 0; i < int(p.buttons.size()); ++i) if (&p.buttons[i].button == now) return p.openOptions(i);
    return false;
}
bool RecipePanel::inOptions(const Widget* now) const {
    return std::any_of(impl->overlay.begin(),impl->overlay.end(),[now](const Button& b){return &b == now;});
}
void RecipePanel::closeOptions() { impl->dropOptions(); }
bool RecipePanel::repeat(bool useMax) {  // tryRepeatLastRecipe
    auto& p = *impl;
    if (!p.visible || host.game.spectator() || p.last == -1) return false;
    const auto it = p.book->byId.find(p.last);
    if (it == p.book->byId.end()) return false;
    if (host.sound) host.sound("minecraft:ui.button.click",.25f,1);
    p.place(it->second,useMax,true);
    return true;
}
bool RecipePanel::ignoring() const { return impl->ignore; }
const ItemStack* RecipePanel::ghost(int slot) const {
    for (const auto& ghost : impl->ghosts) if (ghost.index == slot) return &pick(ghost.items,impl->current());
    return nullptr;
}
#else
void RecipePanel::tooltip(GuiGraphics& g, int mx, int my, int hoveredSlot) {
    auto& p = *impl;
    if (!p.visible) return;
    auto show = [&](const ItemStack& item, bool more) {
        auto lines = itemTooltip(item,containers::advanced(host),&host.game.registries);
        if (more) lines.push_back(Component::translatable("gui.recipebook.moreRecipes"));
        std::vector<StyledText> text;
        for (auto& line : lines) text.push_back(visualOrder(flatten(line,g.language)));
        auto* style = item.component("minecraft:tooltip_style");
        if (addons::Controls::tooltip) return showItemLines(g,item,text,mx,my,0,{},-1,-1,containers::advanced(host));
        g.deferTooltip(std::move(text),mx,my,style ? style->text : "");
    };
    if (p.hover >= 0 && p.overlay.empty()) {
        auto& b = p.buttons[p.hover];
        show(p.display(b),p.options[b.group].entries.size() > 1);
    }
    for (auto& ghost : p.ghosts) if (ghost.index == hoveredSlot) show(pick(ghost.items,p.current()),false);
    p.search.drawPreedit(g);
}

bool RecipePanel::pressed(const MousePress& e) {
    auto& p = *impl;
    p.control = e.mods.control();
    p.shift = e.mods.shift();
    p.toggle.setFocused(false);
    if (p.visible && !host.game.spectator() && p.click(e)) return true;
    if (covered()) return true;
    if (!p.toggle.pressed(e)) return false;
    p.toggle.setFocused(true);
    return true;
}
bool RecipePanel::key(const KeyPress& e) {
    auto& p = *impl;
    p.ignore = false;
    p.control = e.mods.control();
    p.shift = e.mods.shift();
    if (p.visible && !host.game.spectator()) {
        if (e.code == 27 && p.narrow) { p.setOpen(false); return true; }
        if (p.search.key(e) || (p.search.focused && e.code != 27)) return true;
        if (containers::Bindings{host.options.keys, e.key}.chat() && !p.search.focused) {
            p.ignore = true;
            p.search.setFocused(true);
            return true;
        }
        if ((e.code == 13 || e.code == 32 || e.code == 1073741912) && p.last != -1) {
            auto it = p.book->byId.find(p.last);
            if (it != p.book->byId.end()) {
                if (host.sound) host.sound("minecraft:ui.button.click",.25f,1);
                return p.place(it->second,e.mods.shift(),true);
            }
        }
    }
    if (e.code == 9 && !covered()) { p.toggle.setFocused(true); return true; }
    return p.toggle.focused && p.toggle.key(e);
}
#endif
bool RecipePanel::dragged(const MousePress& e, double dx, double dy) {
    return impl->visible && impl->search.focused && impl->search.dragged(e,dx,dy);
}
bool RecipePanel::keyUp(const KeyPress& e) {
    impl->ignore = false;
    impl->control = e.mods.control();
    impl->shift = e.mods.shift();
    return false;
}
bool RecipePanel::typed(std::uint32_t cp) {
    return !impl->ignore && impl->visible && !host.game.spectator() && impl->search.typed(cp);
}
void RecipePanel::preedit(const std::optional<Preedit>& value) {
    if (!impl->ignore && impl->visible && !host.game.spectator()) impl->search.preedit(value);
}
std::optional<GuiRect> RecipePanel::textArea() const {
    return impl->visible ? impl->search.textArea() : std::nullopt;
}

}  // namespace mc
