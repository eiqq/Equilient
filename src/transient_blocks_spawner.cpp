#include "transient_blocks.h"
#include "component.h"
#include "entity_motion.h"
#include "entity_render.h"
#include "item_codec.h"
#include "widgets.h"

#include <algorithm>
#include <cmath>

namespace mc::spawner {
namespace {

const Nbt& child(const Nbt& n, std::string_view key) {
    static const Nbt empty;
    const auto* t = n.find(key);
    return t ? *t : empty;
}

std::string full(std::string name) { return name.find(':') == name.npos ? "minecraft:" + name : name; }

std::string plain(const Nbt& name, const Language* language) {
    if (!name) return {};
    std::string out;
    try {
        static const Language empty;
        for (const auto& part : flatten(Component::fromNbt(name), language ? *language : empty)) out += widgets::utf8(part.text);
    } catch (const ProtocolError&) {}
    return out;
}

bool vector(const Nbt& n, double* out, std::size_t count) {
    if (n.list.size() != count) return false;
    for (std::size_t i = 0; i < count; ++i)
        if (!n.list[i].isNumber() || !std::isfinite(n.list[i].number())) return false;
    for (std::size_t i = 0; i < count; ++i) out[i] = n.list[i].number();
    return true;
}

int dye(int x) { return x >= 0 && x < 16 ? x : 0; }

// 유전자 번호와 플레이어 덧옷 비트는 실제 enum 에서 뽑는다.
struct Code { std::string_view name; int id; };
constexpr Code genes[] = {
#define G(key, value) {key, value},
#define L(key, value)
#include "../data/detail_spawn_ids.tsv"
#undef G
#undef L
};
constexpr Code parts[] = {
#define G(key, value)
#define L(key, value) {key, value},
#include "../data/detail_spawn_ids.tsv"
#undef G
#undef L
};

ItemStack stack(const Nbt& n, const Registries& reg) {
    if (n.type != Nbt::Compound || !n.find("id")) return {};
    auto item = itemFromNbt(n);
    if (item.empty() || item.count > 99 || reg.id("minecraft:item", item.item) <= 0) return {};
    return item;
}

// 서버의 속성 목록은 클라이언트의 LivingEntity.load 에서 읽지 않는다.
void apply(Entity& e, const Nbt& tag, const Registries& reg, const Blocks* blocks) {
    const EntityType& type = entityType(e.type);
    const auto t = std::string_view(type.name).substr(10);
    auto n = [&](std::string_view key, int fallback = 0) { return tag.i32(key, fallback); };
    auto b = [&](std::string_view key, bool fallback = false) { return n(key, fallback) != 0; };
    auto flag = [&](std::string_view key, int mask) { return b(key) ? mask : 0; };
    auto state = [&](std::string_view field, std::string fallback = {}) {
        const auto& data = child(tag, field);
        auto name = data.type == Nbt::String ? data.text : data.string("id", std::move(fallback));
        const int id = reg.id("minecraft:block", name);
        return blocks && id >= 0 && id < int(blocks->types.size()) ? blocks->types[std::size_t(id)].defaultState : 0;
    };
    if (t == "falling_block") e.spawnData = state("BlockState", "sand");
    e.onGround = b("OnGround");
    vector(child(tag, "Pos"), e.pos.data(), 3);
    e.old = e.pos;
    vector(child(tag, "Motion"), e.motion.data(), 3);
    for (auto& axis : e.motion) if (std::abs(axis) > 10) axis = 0;
    double rot[2]{};
    vector(child(tag, "Rotation"), rot, 2);
    e.oldYRot = e.oldHeadYRot = e.headYRot = e.yRot = float(rot[0]);
    e.oldXRot = e.xRot = float(rot[1]);
    const bool stand = t == "armor_stand";
    const bool frame = t == "item_frame" || t == "glow_item_frame";
    const bool cube = t == "slime" || t == "magma_cube" || t == "sulfur_cube";
    const bool ages = t != "parrot" && t != "frog" && t != "zombie_nautilus" && (!cube || t == "sulfur_cube");
    const int size = std::clamp(int(std::uint32_t(n("Size")) + 1), 1, 127);
    for (std::size_t i = 0; i < type.fields.size(); ++i) {
        const auto& f = type.fields[i];
        const auto k = std::string_view(f.name).substr(f.name.find('.') + 1);
        auto& v = e.data[i];
        if (k == "DATA_SHARED_FLAGS_ID") v = int(std::int8_t(((stand || frame) ? flag("Invisible", 32) : 0) | flag("FallFlying", 128)));
        else if (k == "DATA_CUSTOM_NAME" && tag.find("CustomName")) v = child(tag, "CustomName");
        else if (k == "DATA_CUSTOM_NAME_VISIBLE") v = b("CustomNameVisible");
        else if (k == "DATA_NO_GRAVITY") v = b("NoGravity");
        else if (k == "DATA_SILENT") v = b("Silent");
        else if (k == "DATA_TICKS_FROZEN") v = n("TicksFrozen");
        else if (k == "DATA_AIR_SUPPLY_ID" && tag.find("Air")) v = n("Air");
        else if (k == "DATA_HEALTH_ID") {
            const float maximum = !cube ? std::get<float>(v) : t == "sulfur_cube" ? float(4 * size) : std::min(1024.f, float(size * size));
            e.attributes["minecraft:max_health"] = maximum;
            v = std::clamp(float(tag.number("Health", maximum)), 0.f, maximum);
            for (const auto& slot : child(tag, "equipment").fields) {
                auto item = stack(slot.second, reg);
                if (!item.empty()) e.equipment.emplace(slot.first, std::move(item));
            }
        } else if (k == "DATA_POSE") {
            if (t == "mannequin") v = tag.string("pose", "standing");
            else if (tag.find("sleeping_pos")) v = std::string("sleeping");
        } else if (k == "DATA_MOB_FLAGS_ID") v = flag("NoAI", 1) | flag("LeftHanded", 2);
        else if (k == "DATA_BABY_ID") v = f.name == "AgeableMob.DATA_BABY_ID" ? ages && n("Age") < 0 : b("IsBaby");
        else if (k == "AGE_LOCKED") v = ages && b("AgeLocked");
        else if (k == "ID_SIZE") v = cube ? size : std::clamp(n("size"), 0, 64);
        else if (k == "DATA_WOOL_ID") v = dye(n("Color")) | flag("Sheared", 16);
        else if (k == "DATA_CLIENT_FLAGS") v = flag("Small", 1) | flag("ShowArms", 4) | flag("NoBasePlate", 8) | flag("Marker", 16);
        else if (stand && std::holds_alternative<Float3>(v)) {
            constexpr const char* keys[] = {"Head", "Body", "LeftArm", "RightArm", "LeftLeg", "RightLeg"};
            const int j = int(i) - entityField("ArmorStand.DATA_HEAD_POSE");
            double xyz[3];
            if (j >= 0 && j < 6 && vector(child(child(tag, "Pose"), keys[j]), xyz, 3)) {
                auto& a = std::get<Float3>(v);
                for (std::size_t c = 0; c < 3; ++c) a[c] = std::fmod(float(xyz[c]), 360.f);
            }
        } else if (k == "DATA_TYPE") {
            if (t == "salmon") v = tag.string("type") == "large" ? 2 : tag.string("type") == "small" ? 0 : 1;
            else if (t == "mooshroom") v = int(tag.string("Type") == "brown");
        } else if (k == "DATA_TYPE_ID") {
            if (t == "fox") v = int(tag.string("Type") == "snow");
            else if (t == "rabbit") v = wire::enumId("Rabbit.Variant", n("RabbitType"));
        } else if (k == "DATA_ID_TYPE_VARIANT") v = n("Variant");
        else if (k == "DATA_VARIANT_ID" || k == "DATA_VARIANT" || k == "DATA_PAINTING_VARIANT_ID") {
            if (!f.registry.empty()) {
                const auto name = full(tag.string("variant"));
                if (reg.id(f.registry, name) >= 0) v = name;
                else if (!reg.size(f.registry)) v = f.value;
            } else if (std::holds_alternative<int>(v)) {
                const char* table = t == "parrot" ? "Parrot.Variant" : t == "axolotl" ? "Axolotl.Variant" : "Llama.Variant";
                v = wire::enumId(table, n("Variant"));
            }
        } else if (k == "DATA_VILLAGER_DATA") {
            const auto& data = child(tag, "VillagerData");
            if (data) v = VillagerData{full(data.string("type", "plains")), full(data.string("profession", "none")), std::max(1, data.i32("level", 1))};
        } else if (k == "DATA_VILLAGER_DATA_FINALIZED") v = b("VillagerDataFinalized") || tag.find("VillagerData");
        else if (k == "MAIN_GENE_ID" || k == "HIDDEN_GENE_ID") {
            const auto& gene = child(tag, k == "MAIN_GENE_ID" ? "MainGene" : "HiddenGene").text;
            for (const auto& entry : genes) if (gene == entry.name) v = entry.id;
        } else if (k == "DATA_COLLAR_COLOR") v = dye(n("CollarColor", 14));
        else if (k == "DATA_FLAGS_ID") {
            if (t == "fox") v = flag("Sitting", 1) | flag("Crouching", 4) | flag("Sleeping", 32);
            else if (t == "bee") v = flag("HasStung", 4) | flag("HasNectar", 8);
            else if (t == "iron_golem") v = flag("PlayerCreated", 1);
            else if (f.name == "TamableAnimal.DATA_FLAGS_ID") v = (child(tag, "Owner").numbers.size() == 4 ? 4 : 0) | flag("Sitting", 1);
        } else if (k == "DATA_ID_FLAGS") {
            if (t == "bat") v = int(std::int8_t(n("BatFlags")));
            else if (f.name == "AbstractHorse.DATA_ID_FLAGS") v = flag("Tame", 2) | flag("Bred", 8) | flag("EatingHaystack", 16);
        } else if (k == "DATA_ID_CHEST") v = b("ChestedHorse");
        else if (k == "DATA_STRENGTH_ID") v = std::clamp(n("Strength"), 1, 5);
        else if (k == "DATA_IS_SCREAMING_GOAT") v = b("IsScreamingGoat");
        else if (k == "DATA_HAS_LEFT_HORN") v = b("HasLeftHorn", true);
        else if (k == "DATA_HAS_RIGHT_HORN") v = b("HasRightHorn", true);
        else if (k == "HAS_EGG") v = b("has_egg");
        else if (k == "DATA_PUMPKIN_ID") v = b("Pumpkin", true) ? 16 : 0;
        else if (k == "DATA_IS_POWERED") v = b("powered");
        else if (k == "DATA_IS_IGNITED") v = b("ignited");
        else if (k == "DATA_IMMUNE_TO_ZOMBIFICATION") v = b("IsImmuneToZombification");
        else if (k == "DATA_SHEARED") v = b("sheared");
        else if (k == "DATA_DARK_TICKS_REMAINING") v = n("DarkTicksRemaining");
        else if (k == "DATA_ID_INV") v = n("Invul");
        else if (k == "DATA_COLOR_ID") v = int(std::int8_t(n("Color", 16)));
        else if (k == "DATA_PEEK_ID") v = int(std::int8_t(n("Peek")));
        else if (k == "DATA_ATTACH_FACE_ID") v = wire::enumId("Direction", n("AttachFace"));
        else if (k == "PUFF_STATE") v = std::min(n("PuffState"), 2);
        else if (k == "DATA_WEATHER_STATE") v = tag.string("weather_state", "unaffected");
        else if (k == "DATA_COLOR") v = tag.string("color", "white");
        else if (k == "DATA_CARRY_STATE" && tag.find("carriedBlockState")) v = state("carriedBlockState");
        else if (k == "DATA_ID_CUSTOM_DISPLAY_BLOCK" && tag.find("DisplayState")) v = state("DisplayState");
        else if (k == "DATA_ID_DISPLAY_OFFSET" && tag.find("DisplayOffset")) v = n("DisplayOffset");
        else if (k == "DATA_BLOCK_STATE_ID" && tag.find("block_state")) v = state("block_state");
        else if (k == "DATA_FUSE_ID") v = n("fuse", 80);
        else if (k == "MAX_FUSE") v = n("fuse", -1);
        else if (k == "FROM_BUCKET") v = b(t == "sulfur_cube" ? "from_bucket" : "FromBucket");
        else if (k == "DATA_SHOW_BOTTOM") v = b("ShowBottom", true);
        else if (k == "DATA_PROFILE" && tag.find("profile")) v = child(tag, "profile");
        else if (k == "DATA_PLAYER_MODE_CUSTOMISATION") {
            int mask = 0;
            for (const auto& entry : parts) mask |= entry.id;
            for (const auto& hidden : child(tag, "hidden_layers").list)
                for (const auto& entry : parts) if (entry.name == hidden.text) mask &= ~entry.id;
            v = mask;
        } else if (k == "DATA_PLAYER_MAIN_HAND") v = int(tag.string("main_hand") != "left");
        else if (k == "DATA_ROTATION") v = n("ItemRotation") % 8;
        else if (k == "DATA_DIRECTION" && frame) v = wire::enumId("Direction", n("Facing"));
        else if (std::holds_alternative<ItemStack>(v)) {
            if (const auto* item = tag.find("Item")) v = stack(*item, reg);
        }
    }
}

}  // namespace

EntityView load(const Nbt& mob, const Registries& reg, const Blocks* blocks, const Language* language) {
    Entity e;
    e.id = -1;
    e.type = reg.id("minecraft:entity_type", mob.string("id"));
    if (e.type < 0 || entityType(e.type).name == "minecraft:player") return {};
    e.data = newEntityData(e.type, reg);
    apply(e, mob, reg, blocks);
    EntityView view;
    tick(view, e);
    // 표시 개체는 생성만 하고 틱을 돌리지 않는다. 크기는 배율까지 적용한 실제 충돌 상자다.
    const auto size = motion::size(e);
    view.width = size.width, view.height = size.height, view.eyeHeight = size.eyeHeight;
    view.baby = view.i("DATA_BABY_ID") || (view.i("DATA_CLIENT_FLAGS") & 1);
    view.invisible = (view.i("DATA_SHARED_FLAGS_ID") & 32) != 0;
    view.name = plain(child(mob, "CustomName"), language);
    view.hurtTime = mob.i32("HurtTime"), view.deathTime = mob.i32("DeathTime");
    if (view.data.count("DATA_HEALTH_ID") && view.type != "armor_stand") view.prevBodyYaw = view.prevHeadYaw = 0;
    if (view.type == "sulfur_cube") view.data.set("fuse", view.i("MAX_FUSE"));
    if (blocks) {
        if (view.type == "mooshroom") view.data.set("mushroomBlock", blocks->defaultState(view.i("DATA_TYPE") ? "minecraft:brown_mushroom" : "minecraft:red_mushroom"));
        if (view.type == "snow_golem" && view.i("DATA_PUMPKIN_ID")) view.data.set("headBlock", blocks->defaultState("minecraft:carved_pumpkin"));
        if (view.type == "sulfur_cube" || view.type == "copper_golem") {
            const bool golem = view.type == "copper_golem";
            const auto& name = itemInfo(view.item(golem ? "saddle" : "body").item).block;
            if (!name.empty()) view.data.set(golem ? "blockOnAntenna" : "containedBlock", blocks->defaultState(name));
        }
    }
    return view;
}

}  // namespace mc::spawner
