#include "container_screen.h"
#include "gen/packet_ids.h"
#include "hud.h"
#include "item_tooltip.h"
#include "random.h"
#include "recipe_book.h"
#include "widgets.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace mc::containers {
namespace {

using Strings = std::vector<std::string>;
using Color = GuiGraphics::Color;

struct Tables {
    Strings words, templates;
    std::map<std::string, std::array<Strings,2>> smith;
    std::array<std::vector<int>,4> effects;
    std::array<std::pair<int,int>,5> xp{};
    std::array<int,7> bubbles{};

    Tables() {
        std::ifstream file("data/container_menus.tsv");
        if (!file) throw std::runtime_error("data/container_menus.tsv");
        auto names = [](const std::string& csv) {
            Strings ids;
            std::istringstream fields(csv);
            std::string id;
            while (std::getline(fields, id, ',')) ids.push_back(fullId(id));
            return ids;
        };
        std::string line;
        while (std::getline(file,line)) {
            std::istringstream row(line);
            char key;
            if (!(row >> key)) continue;
            std::string a, b, c;
            int i, n;
            if (key == 'W' && row >> a) words.push_back(a);
            if (key == 'B' && row >> i >> n) effects.at(i).push_back(n);
            if (key == 'X' && row >> i) row >> xp.at(i).first >> xp.at(i).second;
            if (key == 'T' && row >> a) templates = names(a);
            if (key == 'S' && row >> a >> b >> c) smith[fullId(a)] = {names(b),names(c)};
            if (key == 'F') {
                for (int& length : bubbles) {
                    row >> length;
                    if (row.peek() == ',') row.get();
                }
            }
        }
    }
};

const Tables& tables() {
    static const Tables data;
    return data;
}

enum class Kind { Other, Chest, Furnace, Brew, Anvil, Smith, Grind, Beacon, Enchant, Merchant, Stone, Loom, Map, Crafter, Mount, Lectern };

bool hit(double x, double y, int left, int top, int w, int h) {
    return x >= left && x < left+w && y >= top && y < top+h;
}

Component tr(std::string key, std::vector<Component> args = {}) {
    return Component::translatable(std::move(key),std::move(args));
}
Component num(int n) { return Component::literal(std::to_string(n)); }
StyledText styled(const Component& c, GuiGraphics& g) { return visualOrder(flatten(c,g.language)); }
bool same(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text ||
        a.numbers != b.numbers || a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (size_t i = 0; i < a.list.size(); ++i) if (!same(a.list[i],b.list[i])) return false;
    for (size_t i = 0; i < a.fields.size(); ++i)
        if (a.fields[i].first != b.fields[i].first || !same(a.fields[i].second,b.fields[i].second)) return false;
    return true;
}
bool changed(ItemStack& previous, const ItemStack& current) {
    if (previous.count == current.count && previous.item == current.item && previous.components.size() == current.components.size() &&
        std::equal(previous.components.begin(),previous.components.end(),current.components.begin(),
                   [](const auto& a, const auto& b) { return a.first == b.first && same(a.second,b.second); })) return false;
    previous = current;
    return true;
}

// 클릭 직후의 슬롯 판정에도 새 값이 필요하므로 인벤토리가 가진 데이터만 갱신한다.
void predict(Inventory& inv, int index, int value) {
    Writer w;
    w.varint(inv.containerId()).u16(index).u16(value);
    inv.handle({packets::play_in::CONTAINER_SET_DATA,std::move(w.data)});
}

struct Cycle {
    const Strings* icons = nullptr;
    int ticks = 0, index = 0;
    void step(const Strings* list) {
        if (icons != list && (!icons || !list || *icons != *list)) index = 0;
        icons = list;
        if (icons && !icons->empty() && ++ticks % 30 == 0) index = (index+1) % int(icons->size());
    }
    void draw(GuiGraphics& g, int x, int y, float partial) const {
        if (!icons || icons->empty()) return;
        const int count = int(icons->size());
        const float alpha = count > 1 && ticks >= 30 ? std::min(1.f,(float(ticks % 30)+partial)*.25f) : 1.f;
        auto icon = [&](int i, float a) { g.sprite((*icons)[i],x,y,16,16,(Color(255*a)<<24)|0xffffff); };
        if (alpha < 1) icon((index+count-1)%count,1-alpha);
        icon(index,alpha);
    }
};

struct BeaconButton final : Button {
    using Button::Button;
    int tier = 0, effect = -1;
    bool selected = false;
    std::string image;
    void setEffect(int id, bool upgrade = false) {
        if (effect == id) return;
        effect = id;
        auto name = splitId(host.game.registries.name("minecraft:mob_effect",effect));
        image = name.first+":mob_effect/"+name.second;
        tooltip = tr("effect."+name.first+"."+name.second);
        if (upgrade) tooltip->extra.push_back(Component::literal(" II"));
    }
    void render(GuiGraphics& g, int, int, float) override {
        g.sprite(!active ? "container/beacon/button_disabled" : selected ? "container/beacon/button_selected" :
                 highlighted() ? "container/beacon/button_highlighted" : "container/beacon/button",box.x,box.y,22,22);
        g.sprite(image,box.x+2,box.y+2,18,18);
    }
};

struct MenuControls final : WidgetScreen {
    explicit MenuControls(Menu& menu) : WidgetScreen(menu.host), m(menu), inv(menu.inv), random(host.millis ? host.millis() : 0) {
        escapeCloses = false;
        inv.performed = [this] { if (kind == Kind::Anvil) syncName(); };
    }
    ~MenuControls() override { inv.performed = nullptr; }
    Menu& m;
    Inventory& inv;
    Kind kind = Kind::Other;
    std::string texture, flame, arrow;
    int columns = 0;
    bool llama = false, nautilus = false;
    bool equipment[2]{};
    LegacyRandom random;
    ItemStack last[3];

    EditBox* edit = nullptr;
    std::optional<std::string> sentName;
    std::string originalName;
    int basePrice = 0;
    Cycle icons[3];

    std::array<int,3> beaconData{};
    int primary = -1, secondary = -1;
    std::vector<BeaconButton*> powers;
    BeaconButton *confirm = nullptr, *upgrade = nullptr;
    std::array<ItemStack,5> payments;
    std::array<Button*,7> offers{};
    int row = 0, shop = 0;
    float scroll = 0;
    bool draggingBar = false, full = false;
    struct Pattern { std::string id, image, key; };
    std::vector<Pattern> patterns;

    float flip = 0, oldFlip = 0, speed = 0, target = 0, open = 0, oldOpen = 0;
    struct Clue { StyledText name, price; int span = 0; };
    Clue clues[3];
    std::array<int,4> enchantData{};
    const Font* lastFont = nullptr;

    bool creative() const { return hooks(host).infinite.value_or(host.game.gameMode == 1); }
    void layout(int width, int height) override;
    void tick() override;
    bool key(const KeyPress& e) override;
    bool pressed(const MousePress& e) override;
    bool released(const MousePress& e) override;
    bool dragged(const MousePress& e, double dx, double dy) override;
    bool scrolled(double x, double y, double dx, double dy) override;
    void syncName();
    void rename(const std::string& value);
    void beaconButtons();
    void updateBeacon();
    void updateGrid();
    void previewPattern(int i);
    int extraRows() const;
    void moveGrid(float fraction);
    void grid(GuiGraphics& g, int x, int y, float partial);
    void map(GuiGraphics& g, float partial) const;
    void trade(GuiGraphics& g, int mx, int my, float partial);
    void tickBook();
    void enchant(GuiGraphics& g, int x, int y, float partial);
    void enchantTip(GuiGraphics& g, int x, int y) const;
    void tip(GuiGraphics& g, int x, int y) const;
};

MenuControls& controlsOf(const Menu& m) { return static_cast<MenuControls&>(*m.controls); }

void MenuControls::layout(int w, int h) {
    Screen::layout(w,h);
    const int x = m.left, y = m.top;
    if (kind == Kind::Anvil) {
        GuiRect box{x+62,y+24,103,12};
        if (!edit) {
            edit = &add<EditBox>(box,tr("container.repair"));
            edit->canLoseFocus = edit->invertHighlight = edit->bordered = false;
            edit->color = edit->disabledColor = 0xffffffff;
            edit->setMaxLength(50);
            edit->editable = false;
            edit->responder = [this](const std::string& value) { rename(value); };
            setFocus(edit);
            syncName();
        } else edit->box = box;
    }
    if (kind == Kind::Merchant) {
        for (int i=0; i<7; ++i) {
            GuiRect box{x+5,y+18+20*i,88,20};
            if (offers[i]) offers[i]->box = box;
            else {
                offers[i] = &add<Button>(box,Component{},[this,i] {
                    shop = row+i;
                    inv.selectTrade(host.send,shop);
                });
                offers[i]->visible = false;
            }
        }
    }
    if (kind == Kind::Beacon) beaconButtons();
}

void MenuControls::syncName() {
    if (!edit) return;
    bool inputChanged = changed(last[0],inv.slot(0));
    if (!changed(last[1],inv.slot(1)) && !inputChanged) return;
    // 입력이 바뀐 순간의 수리 결과를 보관해야 이름을 지웠을 때 비용도 되돌릴 수 있다.
    last[2] = inv.slot(2);
    basePrice = inv.data(0);
    if (!last[2].empty()) {
        auto* before = last[0].component("minecraft:custom_name");
        auto* after = last[2].component("minecraft:custom_name");
        if ((before && !after) || (!before && after) || (before && after && !same(*before,*after)))
            basePrice = std::max(0,basePrice-1);
    }
    if (!inputChanged) {
        rename(edit->value());
        return;
    }
    originalName.clear();
    edit->editable = !last[0].empty();
    if (edit->editable && host.language) {
        for (const auto& part : flatten(itemName(last[0]),*host.language)) originalName += widgets::utf8(part.text);
    }
    edit->setValue(originalName);
    setFocus(edit);
}

void MenuControls::rename(const std::string& value) {
    const auto& first = inv.slot(0);
    if (first.empty()) return;
    auto* custom = first.component("minecraft:custom_name");
    std::string raw = !custom && value == originalName ? "" : value;
    auto chars = utf16(raw);
    chars.erase(std::remove_if(chars.begin(),chars.end(),[](char16_t ch) { return ch < 32 || ch == 127 || ch == 167; }),chars.end());
    if (chars.size()>50) return;
    const auto name = widgets::utf8(chars);
    auto& out = inv.slot(2);
    bool blank = std::all_of(chars.begin(),chars.end(),[](char16_t ch) {
        return ch == 32 || ch == 160 || ch == 0x1680 || (ch>=0x2000 && ch<=0x200a) ||
               ch == 0x2028 || ch == 0x2029 || ch == 0x202f || ch == 0x205f || ch == 0x3000;
    });
    bool change = blank ? custom != nullptr : name != originalName;
    if (inv.slot(1).empty() && first.component(first.item == "minecraft:enchanted_book" ? "minecraft:stored_enchantments" : "minecraft:enchantments")) {
        if (change) {
            auto* repair = first.component("minecraft:repair_cost");
            out = first;
            predict(inv,0,std::clamp(repair ? repair->i32() : 0,0,38)+1);
        } else {
            out = {};
            predict(inv,0,0);
        }
    } else if (!last[2].empty() && basePrice>0) {
        int price = std::min(basePrice,32766)+int(change);
        out = price>=40 && !creative() ? ItemStack{} : last[2];
        predict(inv,0,price);
    }
    if (!out.empty()) {
        if (!change && custom) out.components["minecraft:custom_name"] = *custom;
        else if (blank) out.components.erase("minecraft:custom_name");
        else {
            Nbt tag;
            tag.type = Nbt::String;
            tag.text = name;
            out.components["minecraft:custom_name"] = std::move(tag);
        }
    }
    if (sentName != name && host.send) host.send(packets::play_out::RENAME_ITEM,Writer{}.utf(raw));
    sentName = name;
}

bool MenuControls::key(const KeyPress& e) {
    if (!edit) return WidgetScreen::key(e);
    if (e.key == 41) return false;
    syncName();
    return edit->key(e) || (edit->editable && edit->focused);
}

void MenuControls::beaconButtons() {
    clearWidgets();
    powers.clear();
    for (int tier=0; tier<4; ++tier) {
        const auto& effects = tables().effects[tier];
        bool lastTier = tier == 3;
        int count = int(effects.size()) + int(lastTier);
        int x = m.left+(lastTier ? 167 : 76)-12*count+1;
        int y = m.top+(lastTier ? 47 : 22+25*tier);
        for (int i=0; i<count; ++i) {
            auto& b = add<BeaconButton>({x+24*i,y,22,22},Component{});
            b.active = false;
            b.tier = tier;
            if (i == int(effects.size())) {
                upgrade = &b;
                b.visible = false;
            } else b.setEffect(effects[i]);
            b.onPress = [this,&b] {
                if (b.selected) return;
                if (b.tier < 3) {
                    primary = b.effect;
                    if (secondary != primary) secondary = -1;
                } else secondary = b.effect;
                updateBeacon();
            };
            powers.push_back(&b);
        }
    }
    auto finish = [this](bool save) {
        if (save) {
            Writer msg;
            for (int id : {primary,secondary}) {
                msg.boolean(id >= 0);
                if (id >= 0) msg.varint(id);
            }
            host.send(packets::play_out::SET_BEACON,msg);
        }
        inv.close(host.send);
        if (host.open) host.open(nullptr);
    };
    for (bool ok : {true,false}) {
        auto& b = add<BeaconButton>({m.left+(ok ? 164 : 190),m.top+107,22,22},tr(ok ? "gui.done" : "gui.cancel"),[finish,ok] { finish(ok); });
        b.tooltip = b.message;
        b.image = ok ? "container/beacon/confirm" : "container/beacon/cancel";
        if (ok) confirm = &b;
    }
}

void MenuControls::updateBeacon() {
    if (!confirm || !upgrade) return;
    const std::array<int,3> values{inv.data(0),inv.data(1),inv.data(2)};
    if (beaconData != values) {
        beaconData = values;
        primary = values[1]-1;
        secondary = values[2]-1;
    }
    upgrade->visible = primary >= 0;
    if (upgrade->visible) upgrade->setEffect(primary,true);
    for (auto* b : powers) {
        b->active = b->tier < values[0];
        b->selected = (b->tier < 3 ? primary : secondary) == b->effect;
    }
    confirm->active = !inv.slot(0).empty() && primary >= 0;
}

void MenuControls::tick() {
    switch (kind) {
    case Kind::Anvil: syncName(); break;
    case Kind::Beacon: updateBeacon(); break;
    case Kind::Enchant: tickBook(); break;
    case Kind::Smith: {
        auto& data = tables();
        auto it = data.smith.find(inv.slot(0).item);
        icons[0].step(&data.templates);
        for (int i=0; i<2; ++i) icons[i+1].step(it == data.smith.end() ? nullptr : &it->second[i]);
        break;
    }
    case Kind::Stone:
    case Kind::Loom: updateGrid(); break;
    default: break;
    }
}

void MenuControls::tickBook() {
    if (changed(last[0],inv.slot(0))) {
        do {
            const int a = random.nextInt(4);
            target += float(a-random.nextInt(4));
        } while (std::abs(target-flip) <= 1.f);
    }
    oldOpen = open;
    oldFlip = flip;
    open = std::clamp(open+((inv.data(0) || inv.data(1) || inv.data(2)) ? .2f : -.2f),0.f,1.f);
    speed += (std::clamp((target-flip)*.4f,-.2f,.2f)-speed)*.9f;
    flip += speed;
}

void MenuControls::enchant(GuiGraphics& g, int x, int y, float partial) {
    const int left = m.left+60, top = m.top+14;
    picture(host,g,"book",{m.left+14,top,38,31},40,oldOpen+partial*(open-oldOpen),oldFlip+partial*(flip-oldFlip),partial);
    const std::array<int,4> values{inv.data(0),inv.data(1),inv.data(2),inv.data(3)};
    // 같은 시드라도 비용이 0인 줄은 난수를 소비하지 않는다.
    if (lastFont != &g.font || enchantData != values) {
        lastFont = &g.font;
        enchantData = values;
        LegacyRandom rng(values[3]);
        const auto& words = tables().words;
        auto alt = std::make_shared<FontDescription>();
        alt->id = "minecraft:alt";
        Style style;
        style.font = alt;
        for (int i=0; i<3; ++i) if (values[i]) {
            auto& c = clues[i];
            c.price = styled(num(values[i]),g);
            c.span = 86-g.font.width(c.price);
            std::string name;
            for (int n=rng.nextInt(2)+3; n>0 && !words.empty(); --n) {
                if (!name.empty()) name.push_back(' ');
                name += words[rng.nextInt(int(words.size()))];
            }
            c.name = {{style,utf32(name)}};
            auto& text = c.name.front().text;
            while (!text.empty() && g.font.width(c.name)>c.span) text.pop_back();
        }
    }
    for (int i=0; i<3; ++i) {
        const int yy = top+i*19;
        const bool enabled = values[i] && (creative() || (level(host) >= values[i] && inv.slot(1).count > i));
        const bool hover = enabled && hit(x,y,left,yy,108,19);
        if (hover) g.cursor = 11;
        g.sprite(!enabled ? "container/enchanting_table/enchantment_slot_disabled" :
                 hover ? "container/enchanting_table/enchantment_slot_highlighted" : "container/enchanting_table/enchantment_slot",left,yy,108,19);
        if (!values[i]) continue;
        g.sprite("container/enchanting_table/level_"+std::to_string(i+1)+(enabled ? "" : "_disabled"),left+1,yy+1,16,16);
        const auto& c = clues[i];
        g.text(c.name,left+20,yy+2,!enabled ? 0xff342f25 : hover ? 0xffffff80 : 0xff685e4a,false);
        g.text(c.price,left+20+c.span,yy+9,enabled ? 0xff80ff20 : 0xff407f10);
    }
}

void MenuControls::enchantTip(GuiGraphics& g, int x, int y) const {
    const auto& reg = host.game.registries;
    for (int i=0; i<3; ++i) {
        const int cost = inv.data(i), id = inv.data(4+i), rank = inv.data(7+i);
        if (cost <= 0 || rank < 0 || !hit(x,y,m.left+59,m.top+13+19*i,110,19)) continue;
        const auto* entry = reg.value("minecraft:enchantment",id);
        const auto* desc = entry ? entry->find("description") : nullptr;
        if (!desc) continue;
        auto name = Component::fromNbt(*desc);
        if (!name.style.color) name.style.color = reg.tagged("minecraft:enchantment","curse",id) ? 0xff5555 : 0xaaaaaa;
        if (rank != 1 || entry->i32("max_level") != 1) {
            name.extra.push_back(Component::literal(" "));
            name.extra.push_back(tr("enchantment.level."+std::to_string(rank)));
        }
        std::vector<StyledText> lines;
        auto addLine = [&](Component line, Color rgb) {
            line.style.color = rgb;
            lines.push_back(styled(line,g));
        };
        addLine(tr("container.enchant.clue",{name}),0xffffff);
        if (!creative()) {
            lines.emplace_back();
            if (level(host) < cost) addLine(tr("container.enchant.level.requirement",{num(cost)}),0xff5555);
            else {
                addLine(i ? tr("container.enchant.lapis.many",{num(i+1)}) : tr("container.enchant.lapis.one"),inv.slot(1).count > i ? 0xaaaaaa : 0xff5555);
                addLine(i ? tr("container.enchant.level.many",{num(i+1)}) : tr("container.enchant.level.one"),0xaaaaaa);
            }
        }
        g.deferTooltip(std::move(lines),x,y);
        return;
    }
}

void MenuControls::updateGrid() {
    if (kind == Kind::Stone) {
        if (changed(last[0],inv.slot(0))) {
            row = 0;
            scroll = 0;
        }
        return;
    }
    bool dirty = false;
    for (int i=0; i<3; ++i) if (changed(last[i],inv.slot(i))) dirty = true;
    if (!dirty) return;
    patterns.clear();
    const auto* layers = last[0].component("minecraft:banner_patterns");
    full = layers && layers->list.size() >= 6;
    if (!full && !last[0].empty() && !last[1].empty()) {
        const auto& reg = host.game.registries;
        const std::string registry = "minecraft:banner_pattern";
        auto include = [&](int index) {
            auto* entry = reg.value(registry,index);
            if (!entry) return;
            auto asset = splitId(entry->string("asset_id"));
            patterns.push_back({reg.name(registry,index),asset.first+":entity/banner/"+asset.second,entry->string("translation_key")});
        };
        auto resolve = [&](const std::string& id) {
            if (id.empty()) return;
            if (id[0] == '#') {
                const auto key = fullId(id.substr(1));
                if (auto* list = recipeBook(host).bannerTag(key)) { for (int i : *list) include(i); }
                else if (auto* tag = reg.tag(registry,key)) { for (int i : *tag) include(i); }
            } else include(reg.id(registry,id));
        };
        if (last[2].empty()) resolve("#minecraft:no_item_required");
        else if (auto* pattern = last[2].component("minecraft:provides_banner_patterns")) {
            resolve(pattern->text);
            for (const auto& child : pattern->list) resolve(child.text);
        }
    }
    if (4*row >= int(patterns.size())) {
        scroll = 0;
        row = 0;
    }
}

void MenuControls::previewPattern(int index) {
    const auto* dye = inv.slot(1).component("minecraft:dye");
    if (!dye) return;
    ItemStack out = inv.slot(0);
    out.count = 1;
    Nbt layer, name;
    layer.type = Nbt::Compound;
    name.type = Nbt::String;
    name.text = patterns[index].id;
    layer.fields.emplace_back("pattern",std::move(name));
    layer.fields.emplace_back("color",*dye);
    auto& layers = out.components["minecraft:banner_patterns"];
    layers.type = Nbt::List;
    layers.list.push_back(std::move(layer));
    inv.slot(3) = std::move(out);
}

int MenuControls::extraRows() const {
    if (kind == Kind::Merchant) return std::max(0,int(inv.merchant().offers.size())-7);
    if (kind == Kind::Loom) return std::max(0,(int(patterns.size())+3)/4-4);
    return std::max(0,(int(recipeBook(host).stonecutter(inv.slot(0)).size())+3)/4-3);
}

void MenuControls::moveGrid(float fraction) {
    scroll = std::clamp(fraction,0.f,1.f);
    row = int(double(scroll*float(extraRows()))+.5);
}

void MenuControls::grid(GuiGraphics& g, int x, int y, float partial) {
    updateGrid();
    const bool loom = kind == Kind::Loom;
    const int left = m.left, top = m.top;
    if (loom) {
        static const char* empty[] = {"container/slot/banner","container/slot/dye","container/slot/banner_pattern"};
        for (int i=0; i<3; ++i) if (inv.slot(i).empty()) g.sprite(empty[i],left+m.slots[i].x,top+m.slots[i].y,16,16);
    }
    const bool enabled = extraRows() > 0;
    const char* bar = loom ? (enabled ? "container/loom/scroller" : "container/loom/scroller_disabled") :
                            (enabled ? "container/stonecutter/scroller" : "container/stonecutter/scroller_disabled");
    g.sprite(bar,left+119,top+(loom ? 13 : 15)+int(41*scroll),12,15);
    if (hit(x,y,left+119,top+(loom ? 13 : 15),12,loom ? 56 : 54)) g.cursor = !enabled ? 10 : draggingBar ? 8 : 11;
    if (loom) {
        if (full) g.sprite("container/loom/error",left+m.slots[3].x-5,top+m.slots[3].y-5,26,26);
        else if (!inv.slot(3).empty()) picture(host,g,"banner",{left+141,top+8,20,40},1,0,0,partial);
        auto& lookup = hooks(host).bannerSprite;
        for (int i=0; i<16 && row*4+i<int(patterns.size()); ++i) {
            int px = left+60+14*(i%4), py = top+13+14*(i/4);
            const auto& p = patterns[row*4+i];
            bool selected = row*4+i == inv.data(0), hover = hit(x,y,px,py,14,14);
            if (!selected && hover) {
                g.cursor = 11;
                auto* dye = inv.slot(1).component("minecraft:dye");
                g.deferTooltip({styled(tr(p.key+"."+(dye ? dye->text : "white")),g)},x,y);
            }
            g.sprite(selected ? "container/loom/pattern_selected" : hover ? "container/loom/pattern_highlighted" : "container/loom/pattern",px,py,14,14);
            px += 4;
            py += 2;
            g.fill(px,py,px+5,py+10,0xff474f52);
            if (lookup) if (auto uv = lookup(p.image)) {
                const float dv = uv->v1-uv->v0, v = uv->v0+dv/64;
                g.blit("minecraft:banner_patterns",px,py,px+5,py+10,uv->u0,uv->u0+(uv->u1-uv->u0)*21/64,v,v+dv*40/64);
            }
        }
    } else {
        const auto& recipes = recipeBook(host).stonecutter(inv.slot(0));
        int visible = std::min(12,int(recipes.size())-row*4);
        for (int i=0; i<visible; ++i) {
            const int px = left+52+16*(i%4), py = top+16+18*(i/4);
            bool hover = hit(x,y,px,py,16,18);
            if (hover) g.cursor = 11;
            g.sprite(row*4+i == inv.data(0) ? "container/stonecutter/recipe_selected" :
                     hover ? "container/stonecutter/recipe_highlighted" : "container/stonecutter/recipe",px,py-1,16,18);
        }
        for (int i=0; i<visible; ++i) g.item(recipes[row*4+i],left+52+16*(i%4),top+16+18*(i/4));
    }
}

bool MenuControls::pressed(const MousePress& e) {
    const double x = e.x-m.left, y = e.y-m.top;
    int button = -1;
    if (kind == Kind::Enchant && hit(x,y,60,14,108,57)) {
        const int index = int(y-14)/19;
        if (!inv.slot(0).empty() && inv.data(index) > 0 &&
            (creative() || (inv.slot(1).count > index && level(host) >= std::max(index+1,inv.data(index))))) button = index;
    } else if (kind == Kind::Merchant) {
        if (extraRows() && x>94 && x<100 && y>18 && y<=158) draggingBar = true;
    } else if (kind == Kind::Stone || kind == Kind::Loom) {
        updateGrid();
        const bool loom = kind == Kind::Loom;
        const int n = loom ? int(patterns.size()) : int(recipeBook(host).stonecutter(inv.slot(0)).size());
        const int left = loom ? 60 : 52, top = loom ? 13 : 14, w = loom ? 14 : 16, h = loom ? 14 : 18, extent = loom ? 56 : 54;
        if (n && hit(x,y,left,top,w*4,extent)) {
            int index = (row+int(y-top)/h)*4+int(x-left)/w;
            // 돌 절단기는 빈 단추를 눌러도 이미 선택된 번호가 아니면 서버로 보낸다.
            if (loom ? index<n : index!=inv.data(0)) {
                button = index;
                if (index < n) {
                    predict(inv,0,index);
                    if (loom) previewPattern(index);
                    else inv.slot(1) = {};
                }
                if (host.sound) host.sound(loom ? "minecraft:ui.loom.select_pattern" : "minecraft:ui.stonecutter.select_recipe",.25f,1);
            }
        }
        if (n && hit(x,y,119,9,12,extent)) draggingBar = true;
    }
    if (button < 0) return WidgetScreen::pressed(e);
    host.send(packets::play_out::CONTAINER_BUTTON_CLICK,Writer{}.varint(inv.containerId()).varint(button));
    return true;
}

bool MenuControls::released(const MousePress& e) {
    draggingBar = false;
    return WidgetScreen::released(e);
}
bool MenuControls::dragged(const MousePress& e, double dx, double dy) {
    if (draggingBar && extraRows()) {
        const float y = float(e.y)-float(m.top);
        if (kind == Kind::Merchant) row = std::clamp(int((y-31.5f)/112*float(extraRows())+.5f),0,extraRows());
        else moveGrid(kind == Kind::Loom ? (y-20.5f)/41 : (y-21.5f)/39);
        return true;
    }
    return WidgetScreen::dragged(e,dx,dy);
}
bool MenuControls::scrolled(double x, double y, double dx, double dy) {
    if (kind == Kind::Merchant) {
        row = int(std::clamp(row-dy,0.,double(extraRows())));
        return true;
    }
    if (kind == Kind::Stone || kind == Kind::Loom) {
        updateGrid();
        if (int n = extraRows()) moveGrid(scroll-float(dy)/float(n));
        return true;
    }
    return WidgetScreen::scrolled(x,y,dx,dy);
}

void MenuControls::map(GuiGraphics& g, float partial) const {
    const auto& first = inv.slot(0);
    const auto& second = inv.slot(1).item;
    bool scaling = second == "minecraft:paper", locking = second == "minecraft:glass_pane", locked = false;
    const int x = m.left, y = m.top;
    const auto* id = first.component("minecraft:map_id");
    auto& info = itemTooltipContext(host.game.registries).mapInfo;
    if (id && info) if (auto state = info(id->i32())) {
        locked = state->second;
        if (locked && (scaling || locking)) g.sprite("container/cartography_table/error",x+35,y+31,28,21);
        const auto& reg = host.game.registries;
        if (scaling && (state->first >= 4 || !reg.tagged("minecraft:item","extendable_maps",reg.id("minecraft:item",first.item)))) {
            locked = true;
            g.sprite("container/cartography_table/error",x+35,y+31,28,21);
        }
    }
    auto draw = [&](int px, int py, float scale) {
        int size = int(std::ceil(128*scale));
        if (id) picture(host,g,"map",{x+px,y+py,size,size},scale,0,0,partial);
    };
    if (scaling && !locked) {
        g.sprite("container/cartography_table/scaled_map",x+67,y+13,66,66);
        draw(85,31,.226f);
    } else if (second == "minecraft:map") {
        g.sprite("container/cartography_table/duplicated_map",x+83,y+13,50,66);
        draw(86,16,.34f);
        g.nextStratum();
        g.sprite("container/cartography_table/duplicated_map",x+67,y+29,50,66);
        draw(70,32,.34f);
    } else {
        g.sprite("container/cartography_table/map",x+67,y+13,66,66);
        draw(71,17,.45f);
        if (locking) g.sprite("container/cartography_table/locked",x+118,y+60,10,14);
    }
}

bool outOfStock(const Inventory::Offer& offer) { return offer.uses >= offer.maxUses; }

void MenuControls::trade(GuiGraphics& g, int mx, int my, float partial) {
    const auto& trader = inv.merchant();
    const auto& list = trader.offers;
    if (list.empty()) return;
    const int x = m.left, y = m.top;
    const int steps = extraRows()+1;
    row = std::min(row,steps-1);
    if (steps > 1) {
        const int rest = 139-(27+(steps-1)*139/steps);
        const int pos = row == steps-1 ? 113 : std::min(113,row*(1+rest/steps+139/steps));
        g.sprite("container/villager/scroller",x+94,y+18+pos,6,27);
        if (hit(mx,my,x+94,y+18+pos,6,28)) g.cursor = draggingBar ? 8 : 11;
    } else g.sprite("container/villager/scroller_disabled",x+94,y+18,6,27);
    for (int i=0; i<7; ++i) {
        offers[i]->visible = row+i < int(list.size());
        if (!offers[i]->visible) continue;
        const auto& offer = list[row+i];
        int yy = y+19+i*20;
        auto item = [&](const ItemStack& stack, int px) {
            if (stack.empty()) return;
            g.item(stack,x+px,yy);
            g.itemDecorations(stack,x+px,yy,inv.cooldownPercent(stack,partial));
        };
        const auto& prices = hooks(host).tradePrice;
        const auto& price = offer.price[0];
        if (row+i < int(prices.size()) && prices[row+i] != price.count) {
            g.item(price,x+10,yy);
            float cooldown = inv.cooldownPercent(price,partial);
            g.itemDecorations(price,x+10,yy,cooldown,std::to_string(prices[row+i]));
            g.itemDecorations(price,x+24,yy,cooldown,std::to_string(price.count));
            g.sprite("container/villager/discount_strikethrough",x+17,yy+12,9,2);
        } else item(price,10);
        item(offer.price[1],40);
        g.sprite(outOfStock(offer) ? "container/villager/trade_arrow_out_of_stock" : "container/villager/trade_arrow",x+60,yy+3,10,9);
        item(offer.result,73);
    }
    if (trader.progress && trader.level < 5) {
        g.sprite("container/villager/experience_bar_background",x+136,y+16,102,5);
        if (trader.level < 1) return;
        const auto range = tables().xp[trader.level];
        if (trader.xp >= range.first && range.second > range.first) {
            const float factor = 102.f/float(range.second-range.first);
            const int current = int(std::min(102.f,factor*float(trader.xp-range.first)));
            g.spritePart("container/villager/experience_bar_current",102,5,0,0,x+136,y+16,current,5);
            if (trader.futureXp > 0) {
                int future = int(std::min(float(102-current),factor*float(trader.futureXp)));
                g.spritePart("container/villager/experience_bar_result",102,5,current,0,x+136+current,y+16,future,5);
            }
        }
    }
}

void MenuControls::tip(GuiGraphics& g, int x, int y) const {
    const int px = x-m.left, py = y-m.top;
    auto item = [&](const ItemStack& stack) {
        if (!stack.empty()) drawItemTooltip(g,stack,x,y,advanced(host),&host.game.registries);
    };
    auto hovered = [&](int i) {
        const auto& slot = m.slots[i];
        return hit(px,py,slot.x-1,slot.y-1,18,18);
    };
    if (kind == Kind::Enchant) enchantTip(g,x,y);
    else if (kind == Kind::Merchant) {
        const auto& t = inv.merchant();
        if (shop < int(t.offers.size()) && outOfStock(t.offers[shop]) && t.restock && hit(px,py,185,34,24,23))
            g.deferTooltip({styled(tr("merchant.deprecated"),g)},x,y);
        if (!hit(px,py,5,18,88,140)) return;
        const int i = row+(py-18)/20;
        if (i >= int(t.offers.size())) return;
        const auto& o = t.offers[i];
        if (px < 25) item(o.price[0]);
        if (px > 35 && px < 55) item(o.price[1]);
        if (px > 70) item(o.result);
    } else if (kind == Kind::Stone && hit(px,py,52,16,64,54)) {
        const int i = (row+(py-16)/18)*4+(px-52)/16;
        auto& recipes = recipeBook(host).stonecutter(inv.slot(0));
        if (i < int(recipes.size())) item(recipes[i]);
    } else if (kind == Kind::Smith) {
        std::string key;
        if (inv.data(0) > 0 && hit(px,py,64,45,30,23)) key = "container.upgrade.error_tooltip";
        if (inv.slot(0).empty()) {
            if (hovered(0)) key = "container.upgrade.missing_template_tooltip";
        } else if (tables().smith.count(inv.slot(0).item)) {
            for (int i=1; i<=2; ++i) if (inv.slot(i).empty() && hovered(i)) {
                key = "item.minecraft.smithing_template.";
                key += inv.slot(0).item == "minecraft:netherite_upgrade_smithing_template" ? "netherite_upgrade." : "armor_trim.";
                key += i == 1 ? "base_slot_description" : "additions_slot_description";
            }
        }
        if (!key.empty()) g.deferTooltip(g.font.split(flatten(tr(key),g.language),115),x,y);
    } else if (kind == Kind::Crafter && !host.game.spectator() && inv.carried().empty()) {
        for (int i=0; i<9; ++i) if (hovered(i) && inv.data(i) != 1 && inv.slot(i).empty())
            g.deferTooltip({styled(tr("gui.togglable_slot"),g)},x,y);
    }
}

} // namespace

struct EffectCache {
    struct Row {
        int age = 0, duration = -1, remaining = -1, color = 0;
        int rank = -1, seconds = -2, nameWidth = 0, timeWidth = 0, clippedTo = 0;
        bool ambient = false;
        std::string sprite;
        StyledText name, time, clipped;
    };
    std::map<std::string,Row> rows;
    std::vector<Row*> order;
    const Font* font = nullptr;
    const Language* language = nullptr;
};

namespace {
EffectCache& effectCache(ScreenHost& host) {
    auto& cache = hooks(host).effects;
    if (!cache) cache = std::make_shared<EffectCache>();
    return *cache;
}
int playerAge(ScreenHost& host) {
    auto* player = host.game.entities.find(host.game.playerId);
    return player ? player->age : 0;
}
Component timeText(int seconds) {
    if (seconds < 0) return tr("effect.duration.infinite");
    auto two = [](int n) { return (n<10 ? "0" : "")+std::to_string(n); };
    return Component::literal((seconds>=3600 ? two(seconds/3600)+":" : "")+two(seconds/60%60)+":"+two(seconds%60));
}
} // namespace

void effects(ScreenHost& host, GuiGraphics& g, int x, int y, int mouseX, int mouseY) {
    x += 2;
    const int available = g.width()-x;
    const auto& active = host.game.effects;
    if (available < 32 || active.empty()) return;
    const int maxWidth = available >= 120 ? available-7 : 32;
    const int step = active.size()>5 ? 132/(int(active.size())-1) : 33;
    auto& cache = effectCache(host);
    auto& order = cache.order;
    auto& ticks = hooks(host).effectTicks;
    const auto rate = std::max(1.f,itemTooltipContext(host.game.registries).tickRate);
    if (cache.font != &g.font || cache.language != &g.language) {
        cache.font = &g.font;
        cache.language = &g.language;
        for (auto& entry : cache.rows) {
            entry.second.rank = -1;
            entry.second.seconds = -2;
        }
    }
    order.clear();
    int age = playerAge(host);
    for (const auto& [name,rank] : active) {
        auto& e = cache.rows[name];
        if (e.sprite.empty()) {
            auto id = splitId(name);
            e.sprite = id.first+":mob_effect/"+id.second;
            e.color = HudInput::effect(name,0).color;
        }
        if (e.rank != rank) {
            e.rank = rank;
            auto id = splitId(name);
            auto label = tr("effect."+id.first+"."+id.second);
            if (rank>=1 && rank<=9) {
                label.extra.push_back(Component::literal(" "));
                label.extra.push_back(tr("enchantment.level."+std::to_string(rank+1)));
            }
            e.name = styled(label,g);
            e.nameWidth = g.font.width(e.name);
            e.clippedTo = 0;
        }
        e.remaining = ticks ? ticks(name) : e.duration < 0 ? -1 : std::max(0,e.duration-std::max(0,age-e.age));
        // 효과의 남은 틱은 매번 보되, 화면에 쓰는 시간은 초가 넘어갈 때만 바뀐다.
        int seconds = e.remaining < 0 ? -1 : int(std::min(2147483647.,double(float(e.remaining)/rate)));
        if (e.seconds != seconds) {
            e.seconds = seconds;
            e.time = styled(timeText(seconds),g);
            e.timeWidth = g.font.width(e.time);
        }
        order.push_back(&e);
    }
    auto before = [](const auto* a, const auto* b) {
        if (a->ambient != b->ambient) return !a->ambient;
        if (!a->ambient && a->remaining != b->remaining && std::min(a->remaining,b->remaining) <= 32147)
            return b->remaining == -1 || (a->remaining != -1 && a->remaining < b->remaining);
        return a->color < b->color;
    };
    for (size_t i=1; i<order.size(); ++i)
        for (size_t j=i; j>0 && before(order[j],order[j-1]); --j) std::swap(order[j-1],order[j]);
    for (auto* row : order) {
        auto& e = *row;
        int width = std::min(maxWidth,39+std::max(e.nameWidth,e.timeWidth));
        int limit = width-39;
        bool clip = e.nameWidth>limit;
        g.sprite(e.ambient ? "container/inventory/effect_background_ambient" : "container/inventory/effect_background",x,y,width,32);
        if (limit > 0) {
            if (clip && e.clippedTo != limit) {
                e.clippedTo = limit;
                e.clipped = e.name;
                const StyledRun dots{{},U"..."};
                int room = limit-g.font.width({dots});
                while (!e.clipped.empty() && g.font.width(e.clipped)>room) {
                    auto& run = e.clipped.back().text;
                    if (!run.empty()) run.pop_back();
                    if (run.empty()) e.clipped.pop_back();
                }
                e.clipped.push_back(dots);
            }
            g.text(clip ? e.clipped : e.name,x+32,y+7,0xffffffff);
            g.text(e.time,x+32,y+16,0xff808080);
        }
        if ((clip || limit<=0) && hit(mouseX,mouseY,x,y,width+1,step+1))
            g.deferTooltip({e.name,e.time},mouseX,mouseY);
        g.sprite(e.sprite,x+7,y+7,18,18);
        y += step;
    }
}

void menuPacket(ScreenHost& host, const Packet& packet) {
    using namespace packets::play_in;
    Reader r(packet.body);
    switch (packet.id) {
    case LOGIN:
        itemTooltipContext(host.game.registries).tickRate = 20;
        [[fallthrough]];
    case RESPAWN:
        hooks(host).effects.reset();
        hooks(host).infinite.reset();
        hooks(host).level = 0;
        [[fallthrough]];
    case OPEN_SCREEN:
    case CONTAINER_CLOSE:
        hooks(host).tradePrice.clear();
        hooks(host).mountEntity = -1;
        break;
    case SET_EXPERIENCE:
        r.f32();
        hooks(host).level = r.varint();
        break;
    case PLAYER_ABILITIES:
        hooks(host).infinite = (r.u8() & 8) != 0;
        break;
    case TICKING_STATE:
        itemTooltipContext(host.game.registries).tickRate = std::max(1.f,r.f32());
        break;
    case UPDATE_MOB_EFFECT: {
        auto update = mc::packet::UpdateMobEffect::read(r,host.game.registries);
        if (update.id != host.game.playerId) break;
        auto& e = effectCache(host).rows[update.effect];
        e.age = playerAge(host);
        e.duration = update.duration;
        e.ambient = update.ambient;
        break;
    }
    case REMOVE_MOB_EFFECT: {
        auto update = mc::packet::RemoveMobEffect::read(r,host.game.registries);
        if (update.id == host.game.playerId && hooks(host).effects) hooks(host).effects->rows.erase(update.effect);
        break;
    }
    case MOUNT_SCREEN_OPEN:
        if (r.varint() == host.play.inventory.containerId()) {
            r.varint();
            hooks(host).mountEntity = r.i32();
        }
        break;
    case MERCHANT_OFFERS: {
        // Inventory에는 수요와 할인까지 반영한 가격만 남는다.
        const auto& inv = host.play.inventory;
        if (r.varint() != inv.containerId() || inv.type() != "minecraft:merchant") break;
        auto& prices = hooks(host).tradePrice;
        prices.clear();
        prices.reserve(inv.merchant().offers.size());
        const auto& reg = host.game.registries;
        auto readCost = [&] {
            r.varint();
            int count = r.varint();
            for (int n=wire::count(r); n>0; --n) {
                auto type = wire::name(r,reg,"minecraft:data_component_type");
                readComponentValue(r,reg,type);
            }
            return count;
        };
        for (int i=wire::count(r); i>0; --i) {
            prices.push_back(readCost());
            readItemStack(r,reg);
            if (r.boolean()) readCost();
            r.take(1+6*4);
        }
        break;
    }
    default: break;
    }
}

void Menu::init() {
    if (inv.type() == "minecraft:player") return;
    controls = std::make_unique<MenuControls>(*this);
    auto& c = controlsOf(*this);
    auto& k = c.kind;
    auto name = splitId(inv.type()).second;
    auto tex = name;
    if (name.find("generic_9x") == 0) {
        k = Kind::Chest;
        h = 114+(inv.size()-36)*2;
        tex = "generic_54";
    } else if (name == "generic_3x3") {
        tex = "dispenser";
        titleX = -1;
    } else if (name == "crafter_3x3") {
        k = Kind::Crafter;
        tex = "crafter";
        titleX = -1;
    } else if (name == "anvil") {
        k = Kind::Anvil;
        titleX = 60;
    } else if (name == "beacon") {
        k = Kind::Beacon;
        w = 230;
        h = 219;
        showTitle = showLabel = false;
        const char* ids[] = {"netherite_ingot","emerald","diamond","gold_ingot","iron_ingot"};
        for (int i=0; i<5; ++i) c.payments[i] = newItemStack(fullId(ids[i]));
    } else if (name == "furnace" || name == "blast_furnace" || name == "smoker") {
        k = Kind::Furnace;
        titleX = -1;
        c.flame = "container/"+name+"/lit_progress";
        c.arrow = "container/"+name+"/burn_progress";
    } else if (name == "brewing_stand") {
        k = Kind::Brew;
        titleX = -1;
    } else if (name == "crafting") {
        titleX = 29;
        tex = "crafting_table";
    } else if (name == "enchantment") {
        k = Kind::Enchant;
        tex = "enchanting_table";
    } else if (name == "grindstone") k = Kind::Grind;
    else if (name == "hopper") h = 133;
    else if (name == "lectern") {
        k = Kind::Lectern;
        showTitle = showLabel = false;
    } else if (name == "loom" || name == "cartography_table") {
        k = name == "loom" ? Kind::Loom : Kind::Map;
        titleY -= 2;
    } else if (name == "merchant") {
        k = Kind::Merchant;
        tex = "villager";
        w = 276;
        labelX = 107;
        showTitle = showLabel = false;
    } else if (name == "shulker_box") h = 167;
    else if (name == "smithing") {
        k = Kind::Smith;
        titleX = 44;
        titleY = 15;
    } else if (name == "stonecutter") {
        k = Kind::Stone;
        --titleY;
    } else if (inv.size() >= 38) {
        k = Kind::Mount;
        c.columns = (inv.size()-38)/3;
        c.llama = name == "llama" || name == "trader_llama";
        c.nautilus = name == "nautilus" || name == "zombie_nautilus";
        tex = c.nautilus ? "nautilus" : "horse";
        const auto& reg = host.game.registries;
        auto tagged = [&](const char* tag, bool fallback) {
            return reg.tag("minecraft:entity_type",tag) ? reg.tagged("minecraft:entity_type",tag,reg.id("minecraft:entity_type",name)) : fallback;
        };
        c.equipment[0] = c.nautilus || tagged("can_equip_saddle",!c.llama);
        c.equipment[1] = c.nautilus || c.llama || tagged("can_wear_horse_armor",name == "horse");
        slots.clear();
        slots.reserve(inv.size());
        auto append = [&](int x, int y) { slots.push_back({x,y,16,16}); };
        append(8,18);
        append(8,36);
        for (int j=0; j<3; ++j) for (int i=0; i<c.columns; ++i) append(80+18*i,18+18*j);
        for (int j=0; j<4; ++j) for (int i=0; i<9; ++i) append(8+18*i,84+18*j+(j==3 ? 4 : 0));
    }
    labelY = h-94;
    c.texture = "minecraft:textures/gui/container/"+tex+".png";
}

void Menu::background(GuiGraphics& g, int x, int y, float partial) {
    if (!controls) return;
    auto& c = controlsOf(*this);
    if (c.kind == Kind::Lectern) return;
    auto part = [&](int dy, int range, int v) {
        g.blit(c.texture,left,top+dy,left+w,top+dy+range,0,float(w)/(c.kind == Kind::Merchant ? 512.f : 256.f),
               float(v)/256,float(v+range)/256);
    };
    if (c.kind == Kind::Chest) {
        const int rows = h-114+17;
        part(0,rows,0);
        part(rows,96,126);
        return;
    }
    part(0,h,0);
    switch (c.kind) {
    case Kind::Furnace: {
        auto fraction = [&](int i, int total) { return total ? std::clamp(float(inv.data(i))/float(total),0.f,1.f) : 0.f; };
        if (inv.data(0)>0) {
            int size = int(std::ceil(13*fraction(0,inv.data(1) ? inv.data(1) : 200)))+1;
            g.spritePart(c.flame,14,14,0,14-size,left+56,top+50-size,14,size);
        }
        g.spritePart(c.arrow,24,16,0,0,left+79,top+34,int(std::ceil(24*fraction(2,inv.data(3)))),16);
        break;
    }
    case Kind::Brew: {
        int ticks = inv.data(0), total = inv.data(2), fuel = inv.data(3);
        int width = fuel>0 ? std::clamp((18*inv.data(1)+fuel-1)/fuel,0,18) : 0;
        if (width) g.spritePart("container/brewing_stand/fuel_length",18,4,0,0,left+60,top+44,width,4);
        if (ticks>0 && total>0) {
            int size = int(28*(1.f-float(ticks)/float(total)));
            if (size>0) g.spritePart("container/brewing_stand/brew_progress",9,28,0,0,left+97,top+16,9,size);
            size = tables().bubbles[ticks/2%7];
            if (size>0) g.spritePart("container/brewing_stand/bubbles",12,29,0,29-size,left+63,top+43-size,12,size);
        }
        break;
    }
    case Kind::Grind:
    case Kind::Anvil: {
        bool anvil = c.kind == Kind::Anvil;
        if (anvil) c.syncName();
        if (inv.slot(2).empty() && (!inv.slot(0).empty() || !inv.slot(1).empty()))
            g.sprite(anvil ? "container/anvil/error" : "container/grindstone/error",left+(anvil ? 99 : 92),top+(anvil ? 45 : 31),28,21);
        if (anvil) g.sprite(inv.slot(0).empty() ? "container/anvil/text_field_disabled" : "container/anvil/text_field",left+59,top+20,110,16);
        break;
    }
    case Kind::Smith:
        if (inv.data(0)>0) g.sprite("container/smithing/error",left+65,top+46,28,21);
        for (int i=0; i<3; ++i) if (inv.slot(i).empty()) c.icons[i].draw(g,left+slots[i].x,top+slots[i].y,partial);
        picture(host,g,"armor_stand",{left+121,top+20,40,60},25,210,25,partial);
        break;
    case Kind::Beacon: {
        constexpr int offsets[] = {20,41,63,86,108};
        for (int i=0; i<5; ++i) g.item(c.payments[i],left+offsets[i],top+109);
        break;
    }
    case Kind::Mount:
        if (c.columns) g.spritePart("container/horse/chest_slots",90,54,0,0,left+79,top+17,c.columns*18,54);
        for (int i=0; i<2; ++i) if (active(i)) g.sprite("container/slot",left+7,top+17+18*i,18,18);
        picture(host,g,"mount",{left+26,top+18,52,52},17,float(x),float(y),partial);
        break;
    case Kind::Map: c.map(g,partial); break;
    case Kind::Loom:
    case Kind::Stone: c.grid(g,x,y,partial); break;
    case Kind::Merchant: {
        const auto& offers = inv.merchant().offers;
        if (c.shop < int(offers.size()) && outOfStock(offers[c.shop])) g.sprite("container/villager/out_of_stock",left+182,top+35,28,21);
        break;
    }
    case Kind::Enchant: c.enchant(g,x,y,partial); break;
    default: break;
    }
}

void Menu::labels(GuiGraphics& g, const Component& title) {
    if (!controls) return;
    const auto& c = controlsOf(*this);
    if (c.kind == Kind::Beacon) {
        g.centeredText(tr("block.minecraft.beacon.primary"),left+62,top+10,0xffe0e0e0);
        g.centeredText(tr("block.minecraft.beacon.secondary"),left+169,top+10,0xffe0e0e0);
    } else if (c.kind == Kind::Merchant) {
        const auto& t = inv.merchant();
        if (t.progress && t.level > 0 && t.level <= 5)
            g.centeredText(tr("merchant.title",{title,tr("merchant.level."+std::to_string(t.level))}),left+187,top+6,0xff404040,false);
        else g.centeredText(title,left+187,top+6,0xff404040,false);
        g.text(tr("container.inventory"),left+labelX,top+labelY,0xff404040,false);
        g.centeredText(tr("merchant.trades"),left+53,top+6,0xff404040,false);
    } else if (c.kind == Kind::Anvil) {
        int cost = inv.data(0);
        const bool expensive = cost>=40 && !c.creative();
        if (cost<=0 || (!expensive && inv.slot(2).empty())) return;
        auto line = styled(expensive ? tr("container.repair.expensive") : tr("container.repair.cost",{num(cost)}),g);
        int x = left+w-10-g.font.width(line);
        g.fill(x-2,top+67,left+w-8,top+79,0x4f000000);
        g.text(line,x,top+69,expensive || (!c.creative() && level(host)<cost) ? 0xffff6060 : 0xff80ff20);
    }
}

void Menu::foreground(GuiGraphics& g, int x, int y, float partial) {
    if (!controls) return;
    auto& c = controlsOf(*this);
    if (c.kind == Kind::Merchant) c.trade(g,x,y,partial);
    if (c.kind != Kind::Crafter) return;
    for (int i=0; i<9; ++i) if (x > left+slots[i].x-2 && y > top+slots[i].y-2 && x < left+slots[i].x+17 && y < top+slots[i].y+17) g.cursor = 11;
    g.sprite(inv.data(9)==1 ? "container/crafter/powered_redstone" :
                                           "container/crafter/unpowered_redstone",g.width()/2+9,g.height()/2-48,16,16);
}
void Menu::tooltip(GuiGraphics& g, int x, int y) {
    if (controls) controlsOf(*this).tip(g,x,y);
}
bool Menu::active(int slot) const {
    if (!controls) return true;
    const auto& c = controlsOf(*this);
    if (c.kind == Kind::Lectern) return false;
    if (c.kind != Kind::Mount || slot<0 || slot>=2) return true;
    if (!c.equipment[slot]) return false;
    const auto& name = inv.type();
    if (!c.nautilus && (slot == 1 || c.llama || name == "minecraft:horse" ||
                        name == "minecraft:zombie_horse" || name == "minecraft:skeleton_horse")) return true;
    if (const auto* mount = host.game.entities.find(hooks(host).mountEntity)) {
        const auto* health = mount->get<float>(entityField("LivingEntity.DATA_HEALTH_ID"));
        const auto* baby = mount->get<bool>(entityField("AgeableMob.DATA_BABY_ID"));
        const auto* flags = mount->get<int>(entityField(c.nautilus ? "TamableAnimal.DATA_FLAGS_ID" : "AbstractHorse.DATA_ID_FLAGS"));
        return health && *health>0 && (!baby || !*baby) && flags && (*flags & (c.nautilus ? 4 : 2));
    }
    return true;
}
std::string Menu::icon(int slot) const {
    if (!controls) return {};
    const auto& c = controlsOf(*this);
    if (c.kind == Kind::Mount) {
        if (slot == 0) return "container/slot/saddle";
        if (slot == 1) return c.llama ? "container/slot/llama_armor" : c.nautilus ?
                                  "container/slot/nautilus_armor_inventory" : "container/slot/horse_armor";
    }
    return {};
}
bool Menu::slotOverlay(GuiGraphics& g, int i) {
    if (!controls || controlsOf(*this).kind != Kind::Crafter || i<0 || i>=9 || inv.data(i)!=1) return false;
    g.sprite("container/crafter/disabled_slot",slots[i].x-1,slots[i].y-1,18,18);
    return true;
}

bool Menu::beforeClick(int i, int button, int action) {
    if (!controls || controlsOf(*this).kind != Kind::Crafter || i<0 || i>=9 || host.game.spectator() || !inv.slot(i).empty()) return false;
    bool disabled = inv.data(i)==1;
    if ((action == Inventory::Pickup && (disabled || inv.carried().empty())) ||
        (action == Inventory::Swap && disabled && button>=0 && button<=40 && !inv.item(button).empty())) {
        predict(inv,i,disabled ? 0 : 1);
        host.send(packets::play_out::CONTAINER_SLOT_STATE_CHANGED,Writer{}.varint(i).varint(inv.containerId()).boolean(disabled));
        if (inv.feedback) inv.feedback(disabled ? Inventory::Feedback::EnableSlot : Inventory::Feedback::DisableSlot);
    }
    return false;
}

} // namespace mc::containers
