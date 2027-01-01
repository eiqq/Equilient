#include "inventory.h"

#include "component.h"
#include "entities.h"
#include "gen/packet_ids.h"
#include "rows.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace mc {
namespace {

int value(const ItemStack& s, const std::string& id, int fallback = 0) {
    const auto* n = s.component(id);
    return n ? n->i32() : fallback;
}

int limit(const ItemStack& s) { return value(s, "minecraft:max_stack_size", 1); }
bool damageable(const ItemStack& s) {
    return s.component("minecraft:max_damage") && s.component("minecraft:damage") && !s.component("minecraft:unbreakable");
}
bool stackable(const ItemStack& s) { return limit(s) > 1 && (!damageable(s) || !value(s, "minecraft:damage")); }

bool equalTag(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (std::size_t i = 0; i < a.list.size(); ++i) if (!equalTag(a.list[i], b.list[i])) return false;
    for (const auto& [k, v] : a.fields) {
        const auto* other = b.find(k);
        if (!other || !equalTag(v, *other)) return false;
    }
    return true;
}

bool alike(const ItemStack& a, const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() == b.empty();
    if (a.item != b.item || a.components.size() != b.components.size()) return false;
    auto other = b.components.begin();
    for (const auto& [k, v] : a.components) {
        if (other->first != k || !equalTag(v, other->second)) return false;
        ++other;
    }
    return true;
}

ItemStack split(ItemStack& s, int amount) {
    if (s.empty() || amount <= 0) return {};
    ItemStack part = s;
    part.count = std::min(s.count, amount);
    s.count -= part.count;
    if (!s.count) s = {};
    return part;
}

int transfer(ItemStack& src, ItemStack& dst, int amount, int capacity) {
    if (src.empty() || (!dst.empty() && !alike(src, dst))) return 0;
    int n = std::min({src.count, amount, capacity - (dst.empty() ? 0 : dst.count)});
    if (n <= 0) return 0;
    if (dst.empty()) dst = split(src, n);
    else {
        dst.count += n;
        src.count -= n;
        if (!src.count) src = {};
    }
    return n;
}

// HashOps 는 숫자와 자식 CRC 를 리틀 엔디언으로, 글자는 자바의 UTF-16 단위로 넣는다.
struct Hash {
    std::uint32_t crc = ~0u;
    void put(std::uint64_t v, int width = 1) {
        for (int i = 0; i < width; ++i, v >>= 8) {
            crc ^= std::uint32_t(v & 255);
            for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0x82f63b78u : 0u);
        }
    }
    static std::uint32_t string(const std::string& text) {
        Hash out;
        auto chars = utf16(text);
        out.put(12);
        out.put(chars.size(), 4);
        for (char16_t c : chars) out.put(c, 2);
        return ~out.crc;
    }
    static std::uint32_t of(const Nbt& n, const std::string& key, bool raw = false) {
        Hash out;
        switch (n.type) {
            case Nbt::End: out.put(1); break;
            case Nbt::String: return string(n.text);
            case Nbt::Byte:
                out.put(raw ? 6 : 13);
                out.put(n.integer);
                break;
            case Nbt::Short: case Nbt::Int: case Nbt::Long:
                out.put(5u + n.type);
                out.put(n.integer, 1 << (n.type - 1));
                break;
            case Nbt::Float: {
                std::uint32_t bits;
                float f = float(n.real);
                std::memcpy(&bits, &f, 4);
                out.put(10);
                out.put(bits, 4);
                break;
            }
            case Nbt::Double: {
                std::uint64_t bits;
                std::memcpy(&bits, &n.real, 8);
                out.put(11);
                out.put(bits, 8);
                break;
            }
            case Nbt::List:
                out.put(4);
                for (const auto& child : n.list) out.put(of(child, key, raw), 4);
                out.put(5);
                break;
            case Nbt::Compound: {
                std::vector<std::pair<std::uint32_t, std::uint32_t>> ordered;
                for (const auto& [name, child] : n.fields)
                    ordered.emplace_back(string(name), of(child, name, raw || name == "minecraft:custom_data"));
                std::sort(ordered.begin(), ordered.end());
                out.put(2);
                for (auto p : ordered) out.put(p.first, 4), out.put(p.second, 4);
                out.put(3);
                break;
            }
            default: {
                int width = n.type == Nbt::ByteArray ? 1 : n.type == Nbt::IntArray ? 4 : 8;
                int tag = width == 1 ? 14 : width == 4 ? 16 : 18;
                out.put(tag);
                for (auto number : n.numbers) out.put(number, width);
                out.put(tag + 1);
            }
        }
        return ~out.crc;
    }
};

void hashed(Writer& w, const ItemStack& s, const Registries& reg) {
    w.boolean(!s.empty());
    if (s.empty()) return;
    const auto& defaults = itemInfo(s.item).components;
    w.varint(reg.id("minecraft:item", s.item)).varint(s.count);
    std::vector<std::pair<int, int>> added;
    std::vector<int> removed;
    for (const auto& [key, tag] : s.components) {
        auto it = defaults.find(key);
        if (it != defaults.end() && equalTag(it->second, tag)) continue;
        bool raw = key == "minecraft:custom_data" || key == "minecraft:entity_data" || key == "minecraft:block_entity_data" ||
                   key == "minecraft:bucket_entity_data" || key == "minecraft:map_decorations";
        added.emplace_back(reg.id("minecraft:data_component_type", key), int(Hash::of(tag, key, raw)));
    }
    for (const auto& [key, tag] : defaults)
        if (!s.component(key)) removed.push_back(reg.id("minecraft:data_component_type", key));
    w.varint(int(added.size()));
    for (auto p : added) w.varint(p.first).i32(p.second);
    w.varint(int(removed.size()));
    for (int id : removed) w.varint(id);
}

// Int2ObjectOpenHashMap 은 0 을 먼저 쓰고 테이블 뒤에서부터 순회한다.
std::vector<int> packetOrder(const std::vector<int>& changed) {
    std::vector<int> table(32), out;
    auto insert = [&](int index) {
        unsigned hash = unsigned(index) * 0x9e3779b9u;
        std::size_t mask = table.size() - 1;
        std::size_t p = (hash ^ (hash >> 16)) & mask;
        while (table[p]) p = (p + 1) & mask;
        table[p] = index;
    };
    std::size_t count = 0;
    for (int index : changed) {
        if (!index) out.push_back(0);
        else insert(index);
        if (++count > table.size() * 3 / 4) {
            std::vector<int> old(table.size() * 2);
            table.swap(old);
            for (auto it = old.rbegin(); it != old.rend(); ++it) if (*it) insert(*it);
        }
    }
    for (auto it = table.rbegin(); it != table.rend(); ++it) if (*it) out.push_back(*it);
    return out;
}

std::string group(const ItemStack& s) {
    auto* n = s.component("minecraft:use_cooldown");
    return n ? fullId(n->string("cooldown_group", s.item)) : s.item;
}

std::set<int> idList(const std::string& csv) {
    std::set<int> out;
    if (csv != "*" && csv != "-") {
        Rows in{std::string_view(csv)};
        for (std::string part; getline(in, part, ',');) out.insert(std::stoi(part));
    }
    return out;
}

bool furnace(const std::string& type) {
    return type == "minecraft:furnace" || type == "minecraft:blast_furnace" || type == "minecraft:smoker";
}

void readSet(Reader& r, const Registries& reg, std::set<int>& to) {
    int count = wire::count(r);
    if (!count) {
        if (auto* ids = reg.tag("minecraft:item", wire::id(r))) to.insert(ids->begin(), ids->end());
    } else for (int i = 1; i < count; ++i) to.insert(r.varint());
}

void readDisplay(Reader& r, const Registries& reg, int depth = 0) {
    if (depth > 128) throw ProtocolError("조합법 표시가 너무 깊음");
    const auto& name = reg.name("minecraft:slot_display", r.varint());
    auto child = [&] { readDisplay(r, reg, depth + 1); };
    if (name == "minecraft:item") r.varint();
    else if (name == "minecraft:item_stack") readItemTemplate(r, reg);
    else if (name == "minecraft:tag") {
        std::set<int> ignored;
        readSet(r, reg, ignored);
    } else if (name == "minecraft:composite") {
        for (int i = wire::count(r); i > 0; --i) child();
    } else if (name == "minecraft:with_any_potion") child();
    else if (name == "minecraft:only_with_component") child(), r.varint();
    else if (name == "minecraft:dyed" || name == "minecraft:with_remainder") child(), child();
    else if (name == "minecraft:smithing_trim") {
        child();
        child();
        if (!r.varint()) { wire::id(r); readTag(r); r.boolean(); }
    } else if (name != "minecraft:empty" && name != "minecraft:any_fuel") throw ProtocolError("알 수 없는 조합법 표시");
}

}  // namespace

Inventory::Inventory(const Registries& registries, const std::filesystem::path& path) : reg(registries) {
    Rows in(path / "interaction_menus.tsv");
    if (!in) throw std::runtime_error("메뉴 표를 열 수 없음");
    Definition* layoutRow = nullptr;
    for (std::string line; getline(in, line);) {
        Rows row{std::string_view(line)};
        std::string kind, name, list;
        int index = 0;
        if (!(row >> kind) || kind.front() == '#') continue;
        if (kind == "M") {
            row >> name >> index;
            layoutRow = &definitions[fullId(name)];
            layoutRow->rules.resize(index);
        } else if (kind == "S" && layoutRow) {
            row >> index;
            Rule& rule = layoutRow->rules.at(index);
            row >> rule.playerSlot >> rule.limit >> rule.takeAll >> rule.drag >> list;
            rule.any = list == "*";
            rule.allowed = idList(list);
            if (rule.playerSlot == 9) layoutRow->storage = index;
            if (rule.playerSlot == 8) layoutRow->end = index + 1;
        } else if (kind == "Q" && layoutRow) {
            row >> list;
            layoutRow->quickInput = idList(list);
        } else if (kind == "R") {
            row >> index;
            auto& entry = remainders[index];
            row >> entry.first >> entry.second;
        } else throw ProtocolError("알 수 없는 메뉴 표 항목 " + kind);
        if (!row) throw ProtocolError("잘못된 메뉴 표 항목 " + line);
    }
    player.type = "minecraft:player";
    player.slots.resize(definitions.at(player.type).rules.size());
}

void Inventory::open(int id, const std::string& name) {
    screen = {};
    if (!id) return;
    screen.type = fullId(name);
    screen.slots.resize(definitions.at(screen.type).rules.size());
    screen.id = id;
    if (screen.type == "minecraft:loom") screen.values[0] = -1;
}

bool Inventory::openMount(int id, int columns, int entityType) {
    const auto& name = reg.name("minecraft:entity_type", entityType);
    if (name.empty() || !id || columns < 0 || columns > 30) return false;
    if (name == "minecraft:nautilus" || name == "minecraft:zombie_nautilus") columns = 0;
    const auto& generic = definitions.at("minecraft:generic_9x1");
    mount = {};
    mount.storage = 2 + columns * 3;
    mount.rules.resize(mount.storage, generic.rules.at(0));
    for (int i = 0; i < 2; ++i) mount.rules[i].limit = 1;
    mount.rules.insert(mount.rules.end(), generic.rules.begin() + generic.storage, generic.rules.end());
    mount.end = int(mount.rules.size());
    screen = {};
    screen.id = id;
    screen.type = name;
    screen.mountType = entityType;
    screen.slots.resize(mount.rules.size());
    return true;
}

ItemStack& Inventory::at(Menu& target, int index) {
    int mapped = (target.mountType >= 0 ? mount : definitions.at(target.type)).rules.at(index).playerSlot;
    return mapped < 0 ? target.slots.at(index) : item(mapped);
}
int Inventory::playerIndex(int index) const { return index >= 0 && index < size() ? layout().rules[index].playerSlot : -1; }
const ItemStack& Inventory::slot(int index) const {
    int mapped = layout().rules.at(index).playerSlot;
    return mapped < 0 ? menu().slots.at(index) : item(mapped);
}
int Inventory::data(int index) const {
    auto it = menu().values.find(index);
    return it == menu().values.end() ? 0 : it->second;
}

bool Inventory::recipeAccepts(const std::string& key, int itemId) const {
    auto i = recipeSets.find(key);
    return i != recipeSets.end() && i->second.count(itemId) != 0;
}

void Inventory::recipes(Reader& r) {
    auto& groups = recipeSets;
    groups.clear();
    for (int i = wire::count(r); i > 0; --i) {
        auto& ids = groups[wire::id(r)];
        for (int j = wire::count(r); j > 0; --j) ids.insert(r.varint());
    }
    std::set<int> stones;
    for (int i = wire::count(r); i > 0; --i) {
        readSet(r, reg, stones);
        readDisplay(r, reg);
    }
    definitions.at("minecraft:stonecutter").quickInput = std::move(stones);
    for (auto& [name, def] : definitions) if (furnace(name)) def.quickInput = groups[name + "_input"];
    auto set = [&](const std::string& name, int index, const std::string& key) {
        auto& rule = definitions.at(name).rules.at(index);
        rule.any = false;
        rule.allowed = groups[key];
    };
    set("minecraft:smithing", 0, "minecraft:smithing_template");
    set("minecraft:smithing", 1, "minecraft:smithing_base");
    set("minecraft:smithing", 2, "minecraft:smithing_addition");
    set("minecraft:brewing_stand", 3, "minecraft:brewing_reagent");
    for (int i = 0; i < 3; ++i) set("minecraft:brewing_stand", i, "minecraft:brewing_input");
}

void Inventory::handle(const Packet& packet, const Entities* entities) {
    using namespace packets::play_in;
    Reader r(packet.body);
    switch (packet.id) {
        case LOGIN:
        case RESPAWN:
            if (packet.id == LOGIN) sent = 0;
            player = {};
            player.type = "minecraft:player";
            player.slots.resize(definitions.at(player.type).rules.size());
            screen = {};
            items = {};
            cooldowns.clear();
            hotbar = level = ticksElapsed = dropSpam = 0;
            infinite = false;
            break;
        case OPEN_SCREEN: {
            auto p = packet::OpenScreen::read(r, reg);
            open(p.container, p.menu);
            screen.title = std::move(p.title);
            break;
        }
        case MOUNT_SCREEN_OPEN: {
            mountOpened = false;
            int id = r.varint(), columns = r.varint();
            if (const auto* e = entities ? entities->find(r.i32()) : nullptr) {
                const auto& kind = entityType(e->type);
                bool nautilus = kind.name == "minecraft:nautilus" || kind.name == "minecraft:zombie_nautilus";
                int flags = entityField(nautilus ? "TamableAnimal.DATA_FLAGS_ID" : "AbstractHorse.DATA_ID_FLAGS");
                if (flags >= int(kind.fields.size()) || (!nautilus && kind.fields[flags].name != "AbstractHorse.DATA_ID_FLAGS")) return;
                if (openMount(id, columns, e->type)) {
                    mountOpened = true;
                    const auto* hp = e->get<float>(entityField("LivingEntity.DATA_HEALTH_ID"));
                    const auto* baby = e->get<bool>(entityField("AgeableMob.DATA_BABY_ID"));
                    const auto* tame = e->get<int>(flags);
                    bool ready = hp && *hp > 0 && (!baby || !*baby) && tame && (*tame & (nautilus ? 4 : 2));
                    if (!ready) {
                        if (nautilus) screen.lockedEquipment = 2;
                        else if (type() != "minecraft:horse" && type() != "minecraft:skeleton_horse" && type() != "minecraft:zombie_horse" &&
                                 type() != "minecraft:llama" && type() != "minecraft:trader_llama") screen.lockedEquipment = 1;
                    }
                    for (int i = 0; i < 2; ++i) {
                        auto it = e->equipment.find(i ? "body" : "saddle");
                        if (it != e->equipment.end()) slot(i) = it->second;
                    }
                }
            }
            break;
        }
        case CONTAINER_CLOSE: screen = {}; break;
        case CONTAINER_SET_CONTENT:
        case CONTAINER_SET_SLOT: {
            int id = r.varint();
            if (id && id != screen.id) {
                if (onGetItem && packet.id == CONTAINER_SET_SLOT) {
                    r.varint(), wire::i16(r);
                    onGetItem(readItemStack(r, reg));
                }
                return;
            }
            Menu& target = id ? screen : player;
            target.state = r.varint();
            auto set = [&](int i) {
                auto& dst = at(target, i);
                auto next = readItemStack(r, reg);
                if (onGetItem && packet.id == CONTAINER_SET_SLOT) onGetItem(next);
                if (!id && packet.id == CONTAINER_SET_SLOT && i >= 36 && i <= 45 && !next.empty() &&
                    (dst.empty() || dst.count < next.count)) next.popTime = 5;  // 보조 손도 핫바에 포함된다.
                if (id) {
                    auto old = std::move(dst.item);
                    dst = std::move(next);
                    update(i, old);
                } else dst = std::move(next);
            };
            if (packet.id == CONTAINER_SET_SLOT) set(wire::i16(r));
            else {
                int n = wire::count(r);
                for (int i = 0; i < n; ++i) set(i);
                target.cursor = readItemStack(r, reg);
            }
            break;
        }
        case CONTAINER_SET_DATA:
            if (r.varint() == containerId()) {
                int i = wire::i16(r);
                menu().values[i] = wire::i16(r);
            }
            break;
        case SET_CURSOR_ITEM:
            carried() = readItemStack(r, reg);
            if (onGetItem) onGetItem(carried());
            break;
        case SET_HELD_SLOT: select(r.varint()); break;
        case SET_PLAYER_INVENTORY: {
            int i = r.varint();
            auto stack = readItemStack(r, reg);
            if (onGetItem) onGetItem(stack);
            if (i >= 0 && i < int(items.size())) item(i) = std::move(stack);
            break;
        }
        case SET_EXPERIENCE: r.f32(); level = r.varint(); break;
        case PLAYER_ABILITIES: infinite = (r.u8() & 8) != 0; break;
        case COOLDOWN: {
            auto key = wire::id(r);
            int duration = r.varint();
            if (duration > 0) cooldowns[key] = {int(unsigned(ticksElapsed) + unsigned(duration)), duration};
            else cooldowns.erase(key);
            break;
        }
        case UPDATE_RECIPES: recipes(r); break;
        case MERCHANT_OFFERS: readOffers(r); break;
        default: break;
    }
}

void Inventory::tick() {
    for (auto& stack : items) if (stack.popTime > 0) --stack.popTime;
    if (dropSpam > 0) --dropSpam;
    ticksElapsed = int(unsigned(ticksElapsed) + 1u);
    for (auto it = cooldowns.begin(); it != cooldowns.end();)
        if (it->second.end <= ticksElapsed) it = cooldowns.erase(it);
        else ++it;
}
void Inventory::cooldown(const ItemStack& stack, int ticks) {
    if (ticks > 0) cooldowns[group(stack)] = {int(unsigned(ticksElapsed) + unsigned(ticks)), ticks};
    else cooldowns.erase(group(stack));
}
float Inventory::cooldownPercent(const ItemStack& stack, float partial) const {
    if (cooldowns.empty()) return 0;
    auto it = cooldowns.find(group(stack));
    if (it == cooldowns.end()) return 0;
    float remaining = float(it->second.end) - (float(ticksElapsed) + partial);
    return std::clamp(remaining / float(it->second.duration), 0.0f, 1.0f);
}
std::pair<int, int> Inventory::cooldownTicks(const ItemStack& stack) const {
    const auto it = cooldowns.find(group(stack));
    return it == cooldowns.end() ? std::pair(0, 0) : std::pair(int(unsigned(it->second.end) - unsigned(ticksElapsed)), it->second.duration);
}

void Inventory::setEquipment(const std::string& slot, const ItemStack& stack) {
    if (slot == "mainhand") hand() = stack;
    else for (int i = 1; i <= 7; ++i)
        if (slot == wire::enumName("EquipmentSlot", i)) { item(35 + i) = stack; return; }
}
void Inventory::select(int index) {
    if (index >= 0 && index < 9) hotbar = index;
}
void Inventory::sync(const Send& send) {
    if (sent == hotbar) return;
    sent = hotbar;
    send(packets::play_out::SET_CARRIED_ITEM, Writer().u16(sent));
}
bool Inventory::drop(const Send& send, bool all) {
    bool changed = !split(hand(), all ? hand().count : 1).empty();
    sync(send);
    send(packets::play_out::PLAYER_ACTION, Writer().varint(all ? 4 : 5).i64(0).u8(0).varint(0));
    return changed;
}
void Inventory::swap(const Send& send) {
    // 보조 손 교체는 서버가 고친 칸을 되돌려 줄 때 보인다.
    constexpr int kSwap = MC >= 260400 ? 8 : 7;  // SWAP_ITEM_WITH_OFFHAND. 26.4 에서 앞에 CANCEL_USE_ITEM(7) 이 끼었다
    send(packets::play_out::PLAYER_ACTION, Writer().varint(kSwap).i64(0).u8(0).varint(0));
}
void Inventory::pickBlock(const Send& send, int x, int y, int z, bool includeData) {
    auto pos = (std::uint64_t(x & 0x3ffffff) << 38) | (std::uint64_t(z & 0x3ffffff) << 12) | (y & 0xfff);
    send(packets::play_out::PICK_ITEM_FROM_BLOCK, Writer().i64(std::int64_t(pos)).boolean(includeData));
}
void Inventory::pickEntity(const Send& send, int id, bool includeData) {
    send(packets::play_out::PICK_ITEM_FROM_ENTITY, Writer().varint(id).boolean(includeData));
}
void Inventory::close(const Send& send) {
    send(packets::play_out::CONTAINER_CLOSE, Writer().varint(containerId()));
    screen = {};
}

namespace {

int equip(const ItemStack& stack) {
    const auto* e = stack.component("minecraft:equippable");
    if (!e) return -1;
    auto name = e->string("slot");
    if (name == "offhand") return 45;
    for (int i = 1; i <= 4; ++i)
        if (name == wire::enumName("EquipmentSlot", i)) return 9 - i;
    return -1;
}

bool enchanted(const ItemStack& stack) {
    for (auto key : {"minecraft:enchantments", "minecraft:stored_enchantments"})
        if (auto* n = stack.component(key); n && !n->fields.empty()) return true;
    return false;
}

bool whole(const std::string& kind, int i) {
    if (kind == "minecraft:player" || kind == "minecraft:crafting") return i == 0;
    if (kind == "minecraft:stonecutter") return i == 1;
    if (kind == "minecraft:smithing") return i == 3;
    return i == 2 && (kind == "minecraft:merchant" || kind == "minecraft:anvil" ||
                      kind == "minecraft:grindstone" || kind == "minecraft:cartography_table");
}

int nextCost(int current) {
    return int(std::min<std::int64_t>(std::int64_t(current) * 2 + 1, 2147483647));
}

Nbt integer(int number) {
    Nbt n;
    n.type = Nbt::Int;
    n.integer = number;
    return n;
}

}  // namespace

bool Inventory::same(const ItemStack& a, const ItemStack& b) { return alike(a, b) && (a.empty() || a.count == b.count); }

Nbt Inventory::storedItem(const ItemStack& s) {
    Nbt out, name, patch;
    out.type = patch.type = Nbt::Compound;
    if (s.empty()) return out;
    name.type = Nbt::String;
    name.text = s.item;
    out.fields.emplace_back("id", std::move(name));
    if (s.count != 1) out.fields.emplace_back("count", integer(s.count));
    const auto& defaults = itemInfo(s.item).components;
    for (const auto& [key, tag] : s.components) {
        auto it = defaults.find(key);
        if (it == defaults.end() || !equalTag(it->second, tag)) patch.fields.emplace_back(key, tag);
    }
    for (auto& entry : defaults) if (!s.component(entry.first)) {
        Nbt empty;
        empty.type = Nbt::Compound;
        patch.fields.emplace_back("!" + entry.first, std::move(empty));
    }
    if (!patch.fields.empty()) out.fields.emplace_back("components", std::move(patch));
    return out;
}

namespace {
// 최대 묶음 수가 제각각이라 부동소수점으로는 마지막 하나가 안 들어갈 수 있다.
struct Weight {
    std::int64_t used = 0, units = 1;
    void add(Weight w, int count) {
        if (used >= units || count <= 0) return;
        if (w.used * count >= w.units) { used = units = 1; return; }
        used = used * w.units + units * (w.used * count);
        units *= w.units;
        auto div = std::gcd(used, units);
        used /= div;
        units /= div;
        if (used > 2147483647 || units > 2147483647) used = units = 1;
    }
    static Weight of(const ItemStack& s) {
        if (auto* inner = s.component("minecraft:bundle_contents")) {
            Weight total{1, 16};
            total.add(contents(*inner), 1);
            return total;
        }
        if (auto* bees = s.component("minecraft:bees"); bees && !bees->list.empty()) return {1, 1};
        return {1, std::max(1, limit(s))};
    }
    static Weight contents(const Nbt& list) {
        Weight total;
        for (const auto& tag : list.list) {
            auto s = itemFromNbt(tag);
            total.add(of(s), s.count);
        }
        return total;
    }
    int room(Weight w) const {
        return used >= units ? 0 : int((units - used) * w.units / (units * w.used));
    }
};

void bundleInsert(Nbt& list, ItemStack incoming) {
    if (incoming.empty()) return;
    if (stackable(incoming)) {
        for (auto it = list.list.begin(); it != list.list.end(); ++it) {
            auto found = itemFromNbt(*it);
            if (alike(found, incoming)) {
                incoming.count += found.count;
                list.list.erase(it);
                break;
            }
        }
    }
    list.list.insert(list.list.begin(), Inventory::storedItem(incoming));
}

Nbt* bundle(ItemStack& s) {
    if (s.empty() || !itemInfo(s.item).components.count("minecraft:bundle_contents")) return nullptr;
    auto it = s.components.find("minecraft:bundle_contents");
    return it != s.components.end() ? &it->second : nullptr;
}

ItemStack grind(const ItemStack& a, const ItemStack& b, const Registries& reg) {
    if (a.count > 1 || b.count > 1) return {};
    ItemStack out = a.empty() ? b : a;
    if (a.empty() || b.empty()) {
        if (!enchanted(out)) return {};
    } else {
        if (a.item != b.item) return {};
        if (damageable(a)) {
            int x = value(a, "minecraft:max_damage"), y = value(b, "minecraft:max_damage");
            int total = std::max(x, y);
            int left = (x - value(a, "minecraft:damage")) + (y - value(b, "minecraft:damage")) + total * 5 / 100;
            out.components["minecraft:max_damage"] = integer(total);
            out.components["minecraft:damage"] = integer(std::max(0, total - left));
        } else {
            if (limit(a) < 2 || !alike(a, b)) return {};
            out.count = 2;
        }
    }
    const char* key = out.item == "minecraft:enchanted_book" ? "minecraft:stored_enchantments" : "minecraft:enchantments";
    int cost = 0;
    if (auto entry = out.components.find(key); entry != out.components.end()) {
        Nbt curses;
        curses.type = Nbt::Compound;
        for (auto* s : {&a, &b}) if (auto* n = s->component(key)) {
            for (auto& field : n->fields) {
                int id = reg.id("minecraft:enchantment", field.first);
                if (reg.tagged("minecraft:enchantment", "curse", id) && !curses.find(field.first)) {
                    curses.fields.push_back(field);
                    cost = nextCost(cost);
                }
            }
        }
        entry->second = std::move(curses);
    }
    if (out.item == "minecraft:enchanted_book" && !cost) {
        auto book = newItemStack("minecraft:book");
        for (auto& [name, tag] : out.components) {
            auto it = itemInfo(out.item).components.find(name);
            if (it == itemInfo(out.item).components.end() || !equalTag(it->second, tag)) book.components[name] = tag;
        }
        out = std::move(book);
    }
    out.components["minecraft:repair_cost"] = integer(cost);
    return out;
}

}  // namespace

bool Inventory::accepts(int index, const ItemStack& stack) const {
    const auto& kind = type();
    const auto& rule = layout().rules.at(index);
    if (index < screen.lockedEquipment) return false;
    int id = reg.id("minecraft:item", stack.item);
    if ((kind == "minecraft:player" && index >= 5 && index < 9) || (screen.mountType >= 0 && index < 2)) {
        const auto* equipment = stack.component("minecraft:equippable");
        if (!equipment) return false;
        if (screen.mountType < 0 ? equip(stack) != index : equipment->string("slot") != (index ? "body" : "saddle")) return false;
        const auto* allowed = equipment->find("allowed_entities");
        if (!allowed) return true;
        int entityId = screen.mountType < 0 ? reg.id("minecraft:entity_type", "player") : screen.mountType;
        auto permitted = [&](const std::string& name) {
            if (name.empty()) return false;
            return name.front() == '#' ? reg.tagged("minecraft:entity_type", name.substr(1), entityId)
                                      : reg.id("minecraft:entity_type", name) == entityId;
        };
        if (permitted(allowed->text)) return true;
        for (const auto& child : allowed->list) if (permitted(child.text)) return true;
        return false;
    }
    if (kind == "minecraft:crafter_3x3" && index < 9) return data(index) != 1;
    if (kind == "minecraft:grindstone" && index < 2) return damageable(stack) || enchanted(stack);
    if (kind == "minecraft:cartography_table" && !index) return stack.component("minecraft:map_id") != nullptr;
    if (kind == "minecraft:brewing_stand") {
        if (index < 3 && reg.tagged("minecraft:item", "brewing_potion_inputs", id)) return true;
        if (index == 4) return stack.component("minecraft:brewing_fuel") != nullptr;
    }
    if (kind == "minecraft:beacon" && !index && reg.tag("minecraft:item", "beacon_payment_items"))
        return reg.tagged("minecraft:item", "beacon_payment_items", id);
    if (kind == "minecraft:loom" && (index == 1 || index == 2)) {
        auto tag = index == 1 ? "loom_dyes" : "loom_patterns";
        if (reg.tag("minecraft:item", tag)) return reg.tagged("minecraft:item", tag, id) &&
            stack.component(index == 1 ? "minecraft:dye" : "minecraft:provides_banner_patterns");
    }
    if (furnace(kind) && index == 1) return stack.component("minecraft:cooking_fuel") || stack.item == "minecraft:bucket";
    return rule.any || rule.allowed.count(id);
}

int Inventory::capacity(int index, const ItemStack& stack) const {
    if (index == 1 && furnace(type()) && stack.item == "minecraft:bucket") return 1;
    return std::min(layout().rules.at(index).limit, limit(stack));
}

bool Inventory::canTake(int index, bool creative) const {
    if (type() == "minecraft:crafter_3x3" && index == size() - 1) return false;
    if (type() == "minecraft:merchant" && index == 2) return canTrade();
    if (type() == "minecraft:anvil" && index == 2) return data(0) > 0 && (creative || level >= data(0));
    if (!creative && ((type() == "minecraft:player" && index >= 5 && index < 9) || (screen.mountType >= 0 && index < 2))) {
        if (auto* enchantments = slot(index).component("minecraft:enchantments")) {
            for (auto& field : enchantments->fields) {
                auto* ench = reg.value("minecraft:enchantment", reg.id("minecraft:enchantment", field.first));
                auto* effects = ench ? ench->find("effects") : nullptr;
                if (effects && effects->find("minecraft:prevent_armor_change")) return false;
            }
        }
    }
    return true;
}

void Inventory::putBack(ItemStack stack) {
    auto merge = [&](int i) {
        if (!stack.empty() && !item(i).empty()) transfer(stack, item(i), stack.count, limit(stack));
    };
    if (stackable(stack)) {
        merge(hotbar);
        merge(40);
        for (int i = 0; i < 36 && !stack.empty(); ++i) merge(i);
    }
    for (int i = 0; i < 36 && !stack.empty(); ++i)
        if (item(i).empty()) transfer(stack, item(i), stack.count, limit(stack));
}

void Inventory::onTake(int index, bool creative) {
    auto& kind = type();
    if (!index && (kind == "minecraft:player" || kind == "minecraft:crafting")) {
        int end = kind == "minecraft:player" ? 5 : layout().storage;
        for (int i = 1; i < end; ++i) if (!slot(i).empty()) {
            auto it = remainders.find(reg.id("minecraft:item", slot(i).item));
            split(slot(i), 1);
            if (it == remainders.end()) continue;
            auto rest = newItemStack(reg.name("minecraft:item", it->second.first), it->second.second);
            if (slot(i).empty()) slot(i) = std::move(rest);
            else if (alike(slot(i), rest)) slot(i).count += rest.count;
            else putBack(std::move(rest));
        }
    } else if (kind == "minecraft:merchant" && index == 2) takeTrade();
    else if (kind == "minecraft:stonecutter" && index == 1) {
        if (!split(slot(0), 1).empty()) slot(1) = {};
        if (slot(0).empty()) menu().values[0] = -1;
    } else if ((kind == "minecraft:cartography_table" && index == 2) ||
               ((kind == "minecraft:smithing" || kind == "minecraft:loom") && index == 3)) {
        int n = kind == "minecraft:smithing" ? 3 : 2;
        for (int i = 0; i < n; ++i) split(slot(i), 1);
        if (kind == "minecraft:loom") updateLoom();
        else slot(index) = {};
    } else if (index == 2 && (kind == "minecraft:anvil" || kind == "minecraft:grindstone")) {
        if (kind == "minecraft:anvil") {
            if (!creative) level -= data(0);
            menu().values[0] = 0;
            if (menu().repairCount > 0) split(slot(1), menu().repairCount);
            else if (!menu().renameOnly) slot(1) = {};
        } else slot(1) = {};
        slot(0) = {};
        slot(2) = {};
    }
}

void Inventory::updateAnvil() {
    const auto& a = slot(0);
    const auto& b = slot(1);
    slot(2) = {};
    auto& cost = screen.values[0];
    cost = 0;
    screen.repairCount = 0;
    screen.renameOnly = false;
    auto enchants = [](const ItemStack& s) {
        return s.item == "minecraft:enchanted_book" ? "minecraft:stored_enchantments" : "minecraft:enchantments";
    };
    if (a.empty() || !a.component(enchants(a))) return;
    ItemStack result = a;
    const std::string enchantment = "minecraft:enchantment";
    auto lookup = [&](const std::string& name) { return reg.value(enchantment, reg.id(enchantment, name)); };
    auto includes = [&](const Nbt* set, const std::string& registry, const std::string& name) {
        if (!set) return false;
        if (!set->text.empty() && set->text.front() == '#')
            return reg.tagged(registry, set->text.substr(1), reg.id(registry, name));
        if (!set->text.empty() && fullId(set->text) == name) return true;
        for (const auto& child : set->list) if (fullId(child.text) == name) return true;
        return false;
    };
    std::int64_t fee = 0;
    auto* repair = a.component("minecraft:repairable");
    int damage = value(a, "minecraft:damage"), maximum = value(a, "minecraft:max_damage");
    if (!b.empty() && damageable(a) && repair && includes(repair->find("items"), "minecraft:item", b.item)) {
        int amount = maximum / 4;
        if (damage <= 0 || amount <= 0) return;
        screen.repairCount = std::min((damage - 1) / amount + 1, b.count);
        fee = screen.repairCount;
        result.components["minecraft:damage"] = integer(std::max(0, damage - amount * screen.repairCount));
    } else if (!b.empty()) {
        bool book = b.component("minecraft:stored_enchantments") != nullptr;
        if (!book) {
            if (!damageable(a) || a.item != b.item) return;
            int left = value(b, "minecraft:max_damage") - value(b, "minecraft:damage");
            int fixed = std::max(0, damage - left - maximum * 12 / 100);
            if (fixed < damage) {
                result.components["minecraft:damage"] = integer(fixed);
                fee += 2;
            }
        }
        bool denied = false, accepted = false;
        auto& effects = result.components[enchants(a)];
        if (auto* other = b.component(enchants(b))) for (auto& [name, lvl] : other->fields) {
            auto* info = lookup(name);
            if (!info) continue;
            int current = effects.i32(name);
            int next = std::min(info->i32("max_level"), current == lvl.i32() ? current + 1 : std::max(current, lvl.i32()));
            bool allowed = infinite || a.item == "minecraft:enchanted_book" || includes(info->find("supported_items"), "minecraft:item", a.item);
            for (const auto& [existing, oldLevel] : effects.fields) if (name != existing) {
                auto* old = lookup(existing);
                if (includes(info->find("exclusive_set"), enchantment, existing) ||
                    (old && includes(old->find("exclusive_set"), enchantment, name))) {
                    ++fee;
                    allowed = false;
                }
            }
            if (!allowed) { denied = true; continue; }
            accepted = true;
            if (!current) effects.fields.emplace_back(name, integer(next));
            else for (auto& field : effects.fields) if (field.first == name) field.second = integer(next);
            int price = info->i32("anvil_cost");
            fee += std::int64_t(book ? std::max(1, price / 2) : price) * next;
            if (a.count > 1) fee = 40;
        }
        if (denied && !accepted) return;
    }
    if (result.components.erase("minecraft:custom_name")) {
        screen.renameOnly = fee == 0;
        ++fee;
    }
    if (fee <= 0) return;
    int x = value(a, "minecraft:repair_cost"), y = value(b, "minecraft:repair_cost");
    cost = int(std::min<std::int64_t>(fee + x + y, screen.renameOnly ? 39 : 2147483647));
    if (cost >= 40 && !infinite) return;
    int base = std::max(x, y);
    result.components["minecraft:repair_cost"] = integer(screen.renameOnly ? base : nextCost(base));
    slot(2) = std::move(result);
}

void Inventory::updateLoom() {
    int& selectedPattern = screen.values[0];
    auto& patterns = screen.patterns;
    auto previous = selectedPattern >= 0 && selectedPattern < int(patterns.size()) ? patterns[selectedPattern] : std::string{};
    slot(3) = {};
    selectedPattern = -1;
    patterns.clear();
    if (slot(0).empty() || slot(1).empty()) return;
    auto append = [&](const std::string& id) {
        if (id.empty()) return;
        if (id[0] != '#') patterns.push_back(fullId(id));
        else if (auto* ids = reg.tag("minecraft:banner_pattern", id.substr(1)))
            for (int i : *ids) patterns.push_back(reg.name("minecraft:banner_pattern", i));
    };
    if (slot(2).empty()) append("#minecraft:no_item_required");
    else if (auto* n = slot(2).component("minecraft:provides_banner_patterns")) {
        append(n->text);
        for (auto& child : n->list) append(child.text);
    }
    if (patterns.size() == 1) selectedPattern = 0;
    else for (int i = 0; i < int(patterns.size()); ++i) if (patterns[i] == previous) selectedPattern = i;
    auto* dye = slot(1).component("minecraft:dye");
    if (!dye || selectedPattern < 0) return;
    ItemStack out = slot(0);
    auto& layers = out.components["minecraft:banner_patterns"];
    if (layers.list.size() >= 6) { selectedPattern = -1; return; }
    Nbt layer, name;
    layer.type = Nbt::Compound;
    name.type = Nbt::String;
    name.text = patterns[selectedPattern];
    layer.fields.emplace_back("pattern", std::move(name));
    layer.fields.emplace_back("color", *dye);
    layers.type = Nbt::List;
    layers.list.push_back(std::move(layer));
    out.count = 1;
    slot(3) = std::move(out);
}

void Inventory::update(int index, const std::string& oldItem) {
    auto& kind = type();
    if (kind == "minecraft:stonecutter" && !index && oldItem != slot(0).item) {
        menu().values[0] = -1;
        slot(1) = {};
    } else if (kind == "minecraft:smithing" && index < 3) slot(3) = {};
    else if (kind == "minecraft:loom" && index < 3) updateLoom();
    else if (kind == "minecraft:cartography_table" && index <= 2 && (slot(0).empty() || slot(1).empty())) slot(2) = {};
    else if (kind == "minecraft:merchant" && index <= 2) updateTrade();
    else if (kind == "minecraft:grindstone" && index < 2) slot(2) = grind(slot(0), slot(1), reg);
    else if (kind == "minecraft:anvil" && index < 2) updateAnvil();
}

bool Inventory::moveStack(int index, int start, int stop, bool reverse) {
    auto& src = slot(index);
    int before = src.count;
    // 기존 묶음을 먼저 채울 때에는 mayPlace 를 다시 묻지 않는다.
    for (int pass = stackable(src) ? 0 : 1; pass < 2 && !src.empty(); ++pass) {
        for (int i = start; i < stop && !src.empty(); ++i) {
            int j = reverse ? stop - 1 - (i - start) : i;
            auto& dst = slot(j);
            if (&src == &dst || (pass ? !dst.empty() || !accepts(j, src) : dst.empty())) continue;
            auto old = dst.item;
            if (transfer(src, dst, src.count, capacity(j, src))) {
                update(j, old);
                if (pass) break;
            }
        }
    }
    return before != src.count;
}

bool Inventory::quickMove(int index) {
    auto& src = slot(index);
    if (src.empty()) return false;
    const auto& def = layout();
    const auto& kind = type();
    int first = def.storage, end = def.end, bar = end - 9;
    if (first < 0 || end < 0) return false;
    auto move = [&](int a, int b, bool reverse = false) { return moveStack(index, a, b, reverse); };
    auto between = [&] { return index < bar ? move(bar, end) : move(first, bar); };
    if (screen.mountType >= 0) {
        if (index < first) return move(first, end, true);
        for (int i : {1, 0}) if (slot(i).empty() && accepts(i, src)) return move(i, i + 1);
        if (first > 2 && move(2, first)) return true;
        between();
        return false;
    }
    if (kind == "minecraft:player") {
        if (index < first) return move(first, end, !index);
        int to = equip(src);
        if (to >= 0 && slot(to).empty()) return move(to, to + 1);
        return index < end ? between() : move(first, end);
    }
    if (kind == "minecraft:crafting")
        return index < first ? move(first, end, !index) : move(1, first) || between();
    if (kind == "minecraft:enchantment") {
        if (index < first) return move(first, end, true);
        if (accepts(1, src)) return move(1, 2);
        return slot(0).empty() && move(0, 1);
    }
    if (kind == "minecraft:brewing_stand") {
        if (index < first) return move(first, end, true);
        if (accepts(4, src)) return move(4, 5) || (accepts(3, src) && move(3, 4));
        if (accepts(3, src)) return move(3, 4);
        return accepts(0, src) ? move(0, 3) : between();
    }
    if (kind == "minecraft:beacon") {
        if (!index) return move(first, end, true);
        return src.count == 1 && slot(0).empty() && accepts(0, src) ? move(0, 1) : between();
    }
    if (kind == "minecraft:hopper" || kind == "minecraft:shulker_box" || kind == "minecraft:crafter_3x3" ||
        kind == "minecraft:jukebox" || kind.find("minecraft:generic_") == 0)  // 26.4 의 JukeboxMenu 는 ChestMenu 다
        return index < first ? move(first, end, true) : move(0, first);
    if (index < first) return move(first, end, index == first - 1);
    if (kind == "minecraft:merchant") return between();
    if (kind == "minecraft:anvil") return move(0, first - 1);
    if (kind == "minecraft:grindstone") return slot(0).empty() || slot(1).empty() ? move(0, 2) : between();
    if (furnace(kind) || kind == "minecraft:stonecutter") {
        if (def.quickInput.count(reg.id("minecraft:item", src.item))) return move(0, 1);
        if (furnace(kind) && src.component("minecraft:cooking_fuel")) return move(1, 2);
        return between();
    }
    for (int j = 0; j < first - 1; ++j) if (accepts(j, src)) {
        if (kind != "minecraft:smithing") return move(j, j + 1);
        if (slot(j).empty()) return move(0, first - 1);
    }
    return between();
}

void Inventory::selectBundle(const Send& send, int index, int selection) {
    if (index < 0 || index >= size()) return;
    auto* contents = bundle(slot(index));
    if (!contents || selection < -1 || selection >= int(contents->list.size())) return;
    auto& m = menu();
    m.bundleIndex = m.bundleSlot == index && m.bundleIndex == selection ? -1 : selection;
    m.bundleSlot = index;
    send(packets::play_out::BUNDLE_ITEM_SELECTED, Writer().varint(index).varint(m.bundleIndex));
}

void Inventory::perform(int index, int button, int action, bool creative) {
    auto& cursor = carried();
    auto& m = menu();
    auto clear = [&] { m.drag = -1; m.targets.clear(); };
    auto fits = [&](int i) {
        const auto& s = slot(i);
        return s.empty() || (alike(s, cursor) && s.count <= limit(cursor));
    };
    auto dragTo = [&](int i) { return fits(i) && accepts(i, cursor) && layout().rules.at(i).drag; };
    if (action == QuickCraft) {
        int stage = button & 3, mode = (button >> 2) & 3;
        if (cursor.empty()) clear();
        else if (!stage && m.drag < 0 && (mode < 2 || (mode == 2 && creative))) m.drag = mode;
        else if (stage == 1 && m.drag >= 0 && index >= 0) {
            if ((m.drag == 2 || int(m.targets.size()) < cursor.count) && dragTo(index)) m.targets.insert(index);
        } else if (stage == 2 && m.drag >= 0 && !m.targets.empty()) {
            int n = int(m.targets.size());
            if (n == 1) {
                int i = *m.targets.begin(), b = m.drag;
                clear();
                perform(i, b, Pickup, creative);
                return;
            }
            int amount = m.drag == 2 ? limit(cursor) : m.drag == 1 ? 1 : cursor.count / n;
            int left = cursor.count;
            for (int i : m.targets) if ((m.drag == 2 || cursor.count >= n) && dragTo(i)) {
                auto& s = slot(i);
                auto old = s.item;
                int total = std::min(s.count + amount, capacity(i, cursor));
                left -= total - s.count;
                s = cursor;
                s.count = total;
                update(i, old);
            }
            if (left > 0) cursor.count = left;
            else cursor = {};
            clear();
        } else clear();
        return;
    }
    if (m.drag >= 0) { clear(); return; }
    if (action == Pickup || action == QuickMove) {
        if (button != 0 && button != 1) return;
        if (index == -999) {
            split(cursor, button ? 1 : cursor.count);
            return;
        }
    }
    if (index < 0) return;
    auto& target = slot(index);
    auto old = target.item;
    auto take = [&](int i, int amount, int max) {
        auto& s = slot(i);
        if (s.empty() || !canTake(i, creative) || (!accepts(i, s) && s.count > max)) return ItemStack{};
        auto name = s.item;
        ItemStack taken = split(s, whole(type(), i) ? s.count : std::min(amount, max));
        if (!taken.empty()) {
            onTake(i, creative);
            update(i, name);
        }
        return taken;
    };
    constexpr int any = std::numeric_limits<int>::max();
    if (action == Pickup) {
        auto* contents = bundle(cursor);
        bool held = contents && (button == 0 ? !target.empty() : target.empty());
        if (!held) contents = bundle(target);
        auto& other = held ? target : cursor;
        if (contents && (button == 0 ? !other.empty() : other.empty())) {
            bool moved = false;
            if (held || (canTake(index, creative) && accepts(index, target))) {
                if (!button) {
                    auto& fitsInside = definitions.at("minecraft:shulker_box").rules.at(0);
                    if (fitsInside.any || fitsInside.allowed.count(reg.id("minecraft:item", other.item))) {
                        int max = Weight::contents(*contents).room(Weight::of(other));
                        ItemStack part = held ? take(index, other.count, max) : split(other, max);
                        moved = !part.empty();
                        bundleInsert(*contents, std::move(part));
                    }
                } else if (!contents->list.empty()) {
                    int i = m.bundleSlot == index && m.bundleIndex >= 0 && m.bundleIndex < int(contents->list.size()) ? m.bundleIndex : 0;
                    auto part = itemFromNbt(contents->list[i]);
                    contents->list.erase(contents->list.begin() + i);
                    if (!held) other = std::move(part), moved = true;
                    else {
                        if (accepts(index, part)) transfer(part, other, part.count, capacity(index, part));
                        moved = part.empty();
                        bundleInsert(*contents, std::move(part));
                    }
                    m.bundleSlot = -1;
                }
            }
            if (feedback && (!button || moved))
                feedback(button ? Feedback::RemoveOne : moved ? Feedback::Insert : Feedback::InsertFail);
            update(index, old);
            return;
        }
        if (m.bundleSlot == index) m.bundleSlot = -1;
        if (target.empty()) {
            if (!cursor.empty() && accepts(index, cursor))
                transfer(cursor, target, button ? 1 : cursor.count, capacity(index, cursor));
        } else if (canTake(index, creative)) {
            if (cursor.empty()) cursor = take(index, button ? (target.count + 1) / 2 : target.count, any);
            else if (accepts(index, cursor)) {
                if (alike(target, cursor)) transfer(cursor, target, button ? 1 : cursor.count, capacity(index, cursor));
                else if (cursor.count <= capacity(index, cursor)) std::swap(target, cursor);
            } else if (alike(target, cursor)) cursor.count += take(index, target.count, limit(cursor) - cursor.count).count;
        }
        update(index, old);
    } else if (action == QuickMove && canTake(index, creative)) {
        while (!target.empty() && target.item == old && quickMove(index)) {
            onTake(index, creative);
            update(index, old);
        }
    } else if (action == Swap && ((button >= 0 && button < 9) || button == 40)) {
        auto& src = item(button);
        if (&src == &target || (src.empty() && target.empty())) return;
        bool occupied = !target.empty();
        if (occupied && !canTake(index, creative)) return;
        if (src.empty()) std::swap(src, target);
        else if (accepts(index, src)) {
            int max = capacity(index, src);
            if (src.count <= max) std::swap(src, target);
            else {
                auto previous = std::move(target);
                target = split(src, max);
                if (occupied) putBack(std::move(previous));
            }
        } else return;
        if (occupied) onTake(index, creative);
        update(index, old);
    } else if (action == Clone && creative && cursor.empty() && !target.empty()) {
        cursor = target;
        cursor.count = limit(target);
    } else if (action == Throw && cursor.empty()) {
        int count = button ? target.count : 1;
        while (!take(index, count, any).empty() && button == 1 && target.item == old) {}
    } else if (action == PickupAll && !cursor.empty() && (target.empty() || !canTake(index, creative))) {
        for (int pass = 0; pass < 2; ++pass) {
            for (int pos = 0; pos < size() && cursor.count < limit(cursor); ++pos) {
                int i = button ? size() - 1 - pos : pos;
                auto& s = slot(i);
                if (!s.empty() && fits(i) && layout().rules.at(i).takeAll && (pass || s.count != limit(s)))
                    cursor.count += take(i, s.count, limit(cursor) - cursor.count).count;
            }
        }
    }
}

void Inventory::click(const Send& send, int index, int button, int action, int gameMode) {
    if (index >= size() || (index < 0 && index != -999 && index != -1) || action < Pickup || action > PickupAll) return;
    std::vector<ItemStack> before;
    before.reserve(size());
    for (int i = 0; i < size(); ++i) before.push_back(slot(i));
    infinite = gameMode == 1;
    perform(index, button, action, infinite);
    if (performed) performed();
    std::vector<int> changed;
    for (int i = 0; i < size(); ++i)
        if (before[i].count != slot(i).count || !alike(before[i], slot(i))) changed.push_back(i);
    Writer w;
    w.varint(containerId()).varint(stateId()).u16(index).u8(button).varint(action).varint(int(changed.size()));
    for (int i : packetOrder(changed)) hashed(w.u16(i), slot(i), reg);
    hashed(w, carried(), reg);
    send(packets::play_out::CONTAINER_CLICK, w);
}

namespace {
// 거래 조건에는 상인이 지정한 구성요소만 대조한다.
bool matchesPrice(const Inventory::Offer& offer, int part, const ItemStack& stack) {
    if (stack.empty() || offer.price[part].item != stack.item) return false;
    for (const auto& name : offer.required[part]) {
        auto tag = stack.component(name);
        if (!tag || !equalTag(*tag, offer.price[part].components.at(name))) return false;
    }
    return true;
}

bool payable(const Inventory::Offer& offer, const ItemStack& a, const ItemStack& b) {
    if (!matchesPrice(offer, 0, a) || a.count < offer.price[0].count) return false;
    if (offer.price[1].empty()) return b.empty();
    return matchesPrice(offer, 1, b) && b.count >= offer.price[1].count;
}
}  // namespace

void Inventory::readOffers(Reader& r) {
    if (r.varint() != containerId() || type() != "minecraft:merchant") return;
    std::vector<Offer> offers;
    for (int n = wire::count(r); n > 0; --n) {
        Offer o;
        auto cost = [&](int part) {
            auto& stack = o.price[part];
            stack = newItemStack(wire::name(r, reg, "minecraft:item"));
            stack.count = r.varint();
            for (int k = wire::count(r); k > 0; --k) {
                auto name = wire::name(r, reg, "minecraft:data_component_type");
                o.required[part].insert(name);
                stack.components[name] = readComponentValue(r, reg, name);
            }
        };
        cost(0);
        o.result = readItemStack(r, reg);
        if (r.boolean()) cost(1);
        const bool exhausted = r.boolean();
        o.uses = r.i32();
        o.maxUses = r.i32();
        if (exhausted) o.uses = o.maxUses;
        o.xp = r.i32();
        const int special = r.i32();
        const float multiplier = r.f32();
        const int base = o.price[0].count;
        // 자바는 수요를 먼저 int로 곱하고 나서 float으로 바꾼다.
        const float demand = float(int(std::uint32_t(base) * std::uint32_t(r.i32()))) * multiplier;
        const int extra = !(demand > 0) ? 0 : demand >= 2147483648.0f ? 2147483647 : int(demand);
        const int price = int(std::uint32_t(base) + std::uint32_t(extra) + std::uint32_t(special));
        o.price[0].count = std::max(1, std::min(price, limit(o.price[0])));
        offers.push_back(std::move(o));
    }
    auto& t = screen.trader;
    t.offers = std::move(offers);
    t.level = r.varint();
    t.xp = r.varint();
    t.progress = r.boolean();
    t.restock = r.boolean();
    if (t.active >= int(t.offers.size())) t.active = -1;
}

void Inventory::updateTrade() {
    auto& t = screen.trader;
    t.active = -1;
    if (!slot(0).empty() || !slot(1).empty()) {
        if (t.offers.empty()) return;
        auto find = [&](int a) {
            // 0은 첫 거래로 고정하지 않고 목록을 처음부터 검색하는 값이다.
            const bool fixed = t.hint > 0 && t.hint < int(t.offers.size());
            for (int i = fixed ? t.hint : 0; i < (fixed ? t.hint + 1 : int(t.offers.size())); ++i) {
                const auto& o = t.offers.at(i);
                if (!payable(o, slot(a), slot(1-a))) continue;
                t.active = i;
                if (o.uses >= o.maxUses) return false;
                slot(2) = o.result;
                t.futureXp = o.xp;
                return true;
            }
            return false;
        };
        const int first = slot(0).empty() ? 1 : 0;
        if (find(first) || find(1-first)) return;
    }
    slot(2) = {};
    t.futureXp = 0;
}

bool Inventory::canTrade() const {
    const auto& t = screen.trader;
    if (t.active < 0) return false;
    const auto& o = t.offers.at(t.active);
    return payable(o, slot(0), slot(1)) || payable(o, slot(1), slot(0));
}

void Inventory::takeTrade() {
    auto& t = screen.trader;
    if (!canTrade()) return;
    auto& o = t.offers.at(t.active);
    int first = payable(o, slot(0), slot(1)) ? 0 : 1;
    split(slot(first), o.price[0].count);
    split(slot(1-first), o.price[1].count);
    o.uses = int(std::uint32_t(o.uses) + 1);
    t.xp = int(std::uint32_t(t.xp) + std::uint32_t(o.xp));
    updateTrade();
}

void Inventory::selectTrade(const Send& send, int index) {
    auto& t = screen.trader;
    if (type() != "minecraft:merchant" || index < 0 || index >= int(t.offers.size())) return;
    t.hint = index;
    updateTrade();
    const auto& offer = t.offers.at(index);
    // 남아 있던 대금은 뒤에서부터 돌려주고 새 대금은 앞에서부터 모은다.
    for (int j = 0; j < 2; ++j) {
        if (slot(j).empty()) continue;
        if (!moveStack(j, 3, size(), true)) break;
        updateTrade();
    }
    if (slot(0).empty() && slot(1).empty()) {
        for (int j = 0; j < 2 && !offer.price[j].empty(); ++j) {
            for (int i = 3; i < size(); ++i) {
                auto& s = slot(i);
                if (!matchesPrice(offer, j, s) || (!slot(j).empty() && !alike(s, slot(j)))) continue;
                int cap = limit(s);
                if (transfer(s, slot(j), s.count, cap)) updateTrade();
                if (slot(j).count >= cap) break;
            }
        }
    }
    send(packets::play_out::SELECT_TRADE, Writer{}.varint(index));
}

}  // namespace mc
