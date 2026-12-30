// Lua 의 screen 가운데 열린 상자의 숫자: 화로와 양조기, 마법부여대, 모루, 주민의 거래 (docs/ADDONS.md 의 Numbers in a container). 읽기만 한다
#include "script.h"

#include "../../screen.h"

namespace mc::addons::lua {
namespace {

const ScreenHost* opened(lua_State* l, std::initializer_list<std::string_view> types) {  // 이 가운데 하나가 열려 있으면 그 화면이 보는 것
    script(l).check(l);
    const Running& on = script(l).owner;
    const View* v = on.view();
    const Screen* screen = on.joined && v && v->at.ui.now ? v->at.ui.now() : nullptr;
    if (!screen || !screen->slotItem(0)) return nullptr;
    return std::find(types.begin(), types.end(), v->at.ui.play.inventory.type()) == types.end() ? nullptr : &v->at.ui;
}
int none(lua_State* l) { return lua_pushnil(l), 1; }
void field(lua_State* l, const char* key, lua_Integer value) { lua_pushinteger(l, value), lua_setfield(l, -2, key); }
double share(int part, int whole) { return whole > 0 ? std::clamp(double(part) / whole, 0., 1.) : 0; }

int progress(lua_State* l) {
    const auto* ui = opened(l, {"minecraft:furnace", "minecraft:blast_furnace", "minecraft:smoker", "minecraft:brewing_stand"});
    if (!ui) return none(l);
    const Inventory& box = ui->play.inventory;
    double done = 0;
    int left = 0, stock = 0, most = 0;  // 끝날 때까지의 틱 · 남은 연료와 처음의 연료 (화로는 틱, 양조기는 횟수)
    if (box.type() == "minecraft:brewing_stand") {  // BrewingStandMenu: 남은 틱, 연료, 처음의 틱, 처음의 연료
        left = std::max(0, box.data(0)), done = left && box.data(2) > 0 ? 1 - share(left, box.data(2)) : 0;
        stock = box.data(1), most = box.data(3);
    } else {  // AbstractFurnaceMenu: 남은 불, 처음의 불, 익은 틱, 익는 틱
        stock = box.data(0), most = box.data(1) ? box.data(1) : 200;
        done = share(box.data(2), box.data(3)), left = done > 0 && stock > 0 ? std::max(0, box.data(3) - box.data(2)) : 0;  // 불이 꺼졌으면 익던 것도 식는다
    }
    lua_createtable(l, 0, 4);
    lua_pushnumber(l, done), lua_setfield(l, -2, "done"), lua_pushnumber(l, share(stock, most)), lua_setfield(l, -2, "fuel");
    return field(l, "left", left), field(l, "fuel_left", std::max(0, stock)), 1;
}

int enchantments(lua_State* l) {
    const auto* ui = opened(l, {"minecraft:enchantment"});
    if (!ui) return none(l);
    const Inventory& box = ui->play.inventory;
    const Registries& reg = ui->game.registries;
    lua_createtable(l, 3, 0);
    for (int i = 0; i < 3; i++) {  // EnchantmentMenu: 필요한 레벨 셋, 씨앗, 보여 주는 마법 셋, 그 세기 셋
        const int needed = box.data(i), id = box.data(4 + i), level = box.data(7 + i);
        if (needed <= 0) lua_pushboolean(l, 0);
        else {
            lua_createtable(l, 0, 5);
            field(l, "needs", needed), field(l, "cost", i + 1);
            if (const Nbt* what = level > 0 ? reg.value("minecraft:enchantment", id) : nullptr) {  // Enchantment.getFullname
                Component name;
                name.extra.push_back(readText(what->find("description") ? *what->find("description") : Nbt()));
                if (level != 1 || what->i32("max_level") != 1) name.extra.push_back(Component::literal(" ")), name.extra.push_back(Component::translatable("enchantment.level." + std::to_string(level)));
                const std::string text = plain(name, ui->language), key = reg.name("minecraft:enchantment", id);
                lua_pushlstring(l, text.data(), text.size()), lua_setfield(l, -2, "name");
                lua_pushlstring(l, key.data(), key.size()), lua_setfield(l, -2, "id"), field(l, "level", level);
            }
        }
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

int anvilCost(lua_State* l) {  // AnvilScreen 이 적는 것: 결과가 없으면 값도 없고, 40 부터는 너무 비싸다
    const auto* ui = opened(l, {"minecraft:anvil"});
    if (!ui) return none(l);
    const Inventory& box = ui->play.inventory;
    const int cost = std::max(0, box.data(0));
    const bool expensive = cost >= 40 && !ui->play.infiniteItems();
    return lua_pushinteger(l, expensive || !box.slot(2).empty() ? cost : 0), lua_pushboolean(l, expensive), 2;
}

int trades(lua_State* l) {
    const auto* ui = opened(l, {"minecraft:merchant"});
    if (!ui) return none(l);
    const auto& offers = ui->play.inventory.merchant().offers;
    lua_createtable(l, int(std::min<std::size_t>(offers.size(), 1024)), 0);
    lua_Integer n = 0;
    for (const Inventory::Offer& offer : offers) {
        script(l).check(l);
        lua_createtable(l, 0, 6);
        lua_createtable(l, 2, 0);
        int costs = 0;
        for (const ItemStack& price : offer.price) if (pushItem(l, price, ui->language)) lua_rawseti(l, -2, ++costs);
        lua_setfield(l, -2, "price");
        if (pushItem(l, offer.result, ui->language)) lua_setfield(l, -2, "result");
        field(l, "uses", offer.uses), field(l, "max_uses", offer.maxUses), field(l, "xp", offer.xp);
        lua_pushboolean(l, offer.uses >= offer.maxUses), lua_setfield(l, -2, "sold_out");
        lua_rawseti(l, -2, ++n);
        if (n == 1024) break;
    }
    return 1;
}

}  // namespace

void openContainer(lua_State* l) { library(l, "screen", {{"progress", safe<progress>}, {"enchantments", safe<enchantments>}, {"anvil_cost", safe<anvilCost>}, {"trades", safe<trades>}}); }

}  // namespace mc::addons::lua
