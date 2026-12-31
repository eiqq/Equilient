#include "item_codec.h"
#include "rows.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mc {
namespace {

struct EnumNames {
    std::map<int, std::string> names;
    std::string otherwise;  // 표에 없는 번호일 때: 이름, "~clamp"(가까운 끝), "~wrap"(나머지), "!"(오류)
};
std::map<std::string, EnumNames, std::less<>> enums;
std::map<std::string, ItemInfo> items;
int blockStates = 0;
std::set<std::string> transients;  // 영구 코덱이 없는 구성요소. 저장 모양(ItemStackTemplate)에는 적지 않는다

bool same(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }  // 자바 equals 처럼 -0.0 과 0.0 을 가른다

Nbt make(Nbt::Type type) {
    Nbt n;
    n.type = type;
    return n;
}
Nbt whole(Nbt::Type type, std::int64_t v) {
    Nbt n = make(type);
    n.integer = v;
    return n;
}
Nbt real(Nbt::Type type, double v) {
    Nbt n = make(type);
    n.real = v;
    return n;
}
Nbt str(std::string s) {
    Nbt n = make(Nbt::String);
    n.text = std::move(s);
    return n;
}
void put(Nbt& compound, const std::string& key, Nbt value) {
    for (auto& f : compound.fields)
        if (f.first == key) {
            f.second = std::move(value);
            return;
        }
    compound.fields.emplace_back(key, std::move(value));
}

// 영구 코덱 모양의 변경분: {종류: 값, "!지운 종류": {}}
void applyPatch(Components& components, const Nbt& patch) {
    for (const auto& [type, value] : patch.fields)
        if (type[0] == '!') components.erase(fullId(type.substr(1)));
        else components[fullId(type)] = value;
}

// ---- 통신 코덱을 풀어 영구 코덱의 모양으로 ----
// 함수 하나가 바닐라 코덱 하나다. 읽는 순서는 STREAM_CODEC, 이름과 기본값은 CODEC 을 따른다.

struct In {
    Reader& r;
    const Registries& reg;
};
using Read = Nbt (*)(In&);

// 묶음 속의 묶음, 숨은 효과 속의 숨은 효과처럼 끝없이 겹칠 수 있는 것. 나쁜 서버가 스택을 넘치게 하지 못하도록 막는다
struct Nested {
    Nested() {
        if (depth >= 100) throw ProtocolError("너무 깊이 겹침");
        depth++;
    }
    ~Nested() { depth--; }
    static thread_local int depth;
};
thread_local int Nested::depth = 0;

constexpr char kAttribute[] = "minecraft:attribute", kBannerPattern[] = "minecraft:banner_pattern", kBlock[] = "minecraft:block", kBlockEntityType[] = "minecraft:block_entity_type",
               kBlockTransformer[] = "minecraft:block_transformer", kComponentType[] = "minecraft:data_component_type", kConsumeEffect[] = "minecraft:consume_effect_type",
               kDamageType[] = "minecraft:damage_type", kEnchantment[] = "minecraft:enchantment", kEntityType[] = "minecraft:entity_type", kInstrument[] = "minecraft:instrument",
               kItem[] = "minecraft:item", kJukeboxSong[] = "minecraft:jukebox_song", kMobEffect[] = "minecraft:mob_effect", kPainting[] = "minecraft:painting_variant",
               kPotion[] = "minecraft:potion", kPotPattern[] = "minecraft:decorated_pot_pattern", kPredicateType[] = "minecraft:data_component_predicate_type", kSound[] = "minecraft:sound_event",
               kTrimMaterial[] = "minecraft:trim_material", kTrimPattern[] = "minecraft:trim_pattern", kVillagerType[] = "minecraft:villager_type", kWolf[] = "minecraft:wolf_variant",
               kWolfSound[] = "minecraft:wolf_sound_variant", kPig[] = "minecraft:pig_variant", kPigSound[] = "minecraft:pig_sound_variant", kCow[] = "minecraft:cow_variant",
               kCowSound[] = "minecraft:cow_sound_variant", kChicken[] = "minecraft:chicken_variant", kChickenSound[] = "minecraft:chicken_sound_variant",
               kNautilus[] = "minecraft:zombie_nautilus_variant", kFrog[] = "minecraft:frog_variant", kCat[] = "minecraft:cat_variant", kCatSound[] = "minecraft:cat_sound_variant";
constexpr char kRarity[] = "Rarity", kUseAnimation[] = "ItemUseAnimation", kSlot[] = "EquipmentSlot", kSlotGroup[] = "EquipmentSlotGroup", kOperation[] = "AttributeModifier.Operation",
               kSwing[] = "SwingAnimationType", kDye[] = "DyeColor", kShape[] = "FireworkExplosion.Shape", kMapPost[] = "MapPostProcessing", kDisplay[] = "ItemAttributeModifiers.Display.Type",
               kFox[] = "Fox.Variant", kSalmon[] = "Salmon.Variant", kParrot[] = "Parrot.Variant", kTropicalFish[] = "TropicalFish.Pattern", kMooshroom[] = "MushroomCow.Variant",
               kRabbit[] = "Rabbit.Variant", kHorse[] = "Variant", kLlama[] = "Llama.Variant", kAxolotl[] = "Axolotl.Variant";

Nbt boolean(In& in) { return whole(Nbt::Byte, in.r.boolean()); }
Nbt varint(In& in) { return whole(Nbt::Int, in.r.varint()); }
Nbt int32(In& in) { return whole(Nbt::Int, in.r.i32()); }
Nbt float32(In& in) { return real(Nbt::Float, in.r.f32()); }
Nbt float64(In& in) { return real(Nbt::Double, in.r.f64()); }
Nbt string(In& in) { return str(in.r.utf()); }
Nbt id(In& in) { return str(wire::id(in.r)); }
Nbt unit(In&) { return make(Nbt::Compound); }
Nbt tag(In& in) { return readTag(in.r); }
Nbt compoundTag(In& in) {
    Nbt n = readTag(in.r);
    if (n.type != Nbt::Compound) throw ProtocolError("NBT 묶음이어야 함");
    return n;
}
Nbt unitTag(In& in) { return readTag(in.r), make(Nbt::Compound); }
Nbt uuid(In& in) {
    Nbt n = make(Nbt::IntArray);
    for (int i = 0; i < 4; i++) n.numbers.push_back(in.r.i32());
    return n;
}

template <const char* Registry> Nbt ref(In& in) { return str(wire::name(in.r, in.reg, Registry)); }  // 번호로 온 것
template <const char* Table> Nbt named(In& in) { return str(wire::enumName(Table, in.r.varint())); }
template <Read Each> Nbt list(In& in) {
    Nbt out = make(Nbt::List);
    for (int n = wire::count(in.r); n > 0; n--) out.list.push_back(Each(in));
    return out;
}
Nbt compact(Nbt list) {  // compactListCodec: 하나뿐이면 목록으로 감싸지 않는다
    if (list.list.size() != 1) return list;
    Nbt only = std::move(list.list[0]);
    return only;
}
template <Read Each> Nbt compactList(In& in) { return compact(list<Each>(in)); }
template <const char* Registry, Read Direct> Nbt holder(In& in) {  // 0 이면 내용이 바로 온다
    const int n = in.r.varint();
    if (n == 0) return Direct(in);
    const std::string& name = in.reg.name(Registry, n - 1);
    if (name.empty()) throw ProtocolError("모르는 번호: " + std::string(Registry) + " " + std::to_string(n - 1));
    return str(name);
}
template <const char* Registry> Nbt holders(In& in) {  // HolderSet: 꼬리표 하나이거나 이름 목록
    const int n = in.r.varint() - 1;
    if (n == -1) return str("#" + wire::id(in.r));
    Nbt out = make(Nbt::List);
    for (int i = 0; i < n; i++) out.list.push_back(ref<Registry>(in));
    return compact(std::move(out));
}

class Obj {
public:
    explicit Obj(In& source) : in(source), out(make(Nbt::Compound)) {}

    Obj& put(const char* key, Nbt value) { return out.fields.emplace_back(key, std::move(value)), *this; }
    Obj& add(const char* key, Read read) { return put(key, read(in)); }
    Obj& opt(const char* key, Read read) { return in.r.boolean() ? add(key, read) : *this; }  // Optional
    // optionalFieldOf(이름, 기본값): 기본값과 같으면 적지 않는다
    Obj& def(const char* key, Read read, double otherwise) {
        Nbt v = read(in);
        return same(v.number(), otherwise) ? *this : put(key, std::move(v));
    }
    Obj& defName(const char* key, Read read, std::string_view otherwise) {
        Nbt v = read(in);
        return v.type == Nbt::String && v.text == otherwise ? *this : put(key, std::move(v));
    }
    Obj& defTag(const char* key, Read read, std::string_view otherwise) {
        Nbt v = read(in);
        return snbt(v) == otherwise ? *this : put(key, std::move(v));
    }
    Obj& some(const char* key, Read read) {  // 기본값이 빈 목록
        Nbt v = read(in);
        return v.list.empty() ? *this : put(key, std::move(v));
    }
    operator Nbt() { return std::move(out); }

private:
    In& in;
    Nbt out;
};

template <Read Value> Nbt filterable(In& in) { return Obj(in).add("raw", Value).opt("filtered", Value); }

Nbt soundEvent(In& in) { return Obj(in).add("sound_id", id).opt("range", float32); }
constexpr Read sound = holder<kSound, soundEvent>;

Nbt globalPos(In& in) {
    Obj o(in);
    o.add("dimension", id);
    Nbt pos = make(Nbt::IntArray);
    const std::int64_t packed = in.r.i64();  // BlockPos.asLong
    pos.numbers = {packed >> 38, packed << 52 >> 52, packed << 26 >> 38};
    return o.put("pos", std::move(pos));
}

// 구성요소 변경분. each(종류, 값) 을 부르고, 지운 것은 값이 nullptr 이다. 바뀐 개수를 돌려준다
template <class F> int readPatch(In& in, F each) {
    const int added = in.r.varint(), removed = in.r.varint();
    for (int i = 0; i < added; i++) {
        const std::string type = wire::name(in.r, in.reg, kComponentType);
        Nbt value = readComponentValue(in.r, in.reg, type);
        each(type, &value);
    }
    for (int i = 0; i < removed; i++) each(wire::name(in.r, in.reg, kComponentType), static_cast<Nbt*>(nullptr));
    return added + removed;
}

Nbt itemTemplate(In& in) {
    Obj o(in);
    o.add("id", ref<kItem>).def("count", varint, 1);
    Nbt patch = make(Nbt::Compound);
    const int changes = readPatch(in, [&](const std::string& type, Nbt* value) {
        if (!transients.count(type)) put(patch, value ? type : "!" + type, value ? std::move(*value) : make(Nbt::Compound));
    });
    if (changes) o.put("components", std::move(patch));
    return o;
}

Nbt useEffects(In& in) { return Obj(in).def("can_sprint", boolean, 0).def("interact_vibrations", boolean, 1).def("speed_multiplier", float32, 0.2f); }
Nbt enchantments(In& in) {
    Nbt out = make(Nbt::Compound);
    for (int n = wire::count(in.r); n > 0; n--) {
        const std::string name = wire::name(in.r, in.reg, kEnchantment);
        put(out, name, varint(in));
    }
    return out;
}

Nbt stateValue(In& in) { return in.r.boolean() ? string(in) : Nbt(Obj(in).opt("min", string).opt("max", string)); }
Nbt stateProperties(In& in) {
    Nbt out = make(Nbt::Compound);
    for (int n = wire::count(in.r); n > 0; n--) {
        const std::string name = in.r.utf();
        put(out, name, stateValue(in));
    }
    return out;
}
Nbt nbtText(In& in) { return str(snbt(compoundTag(in))); }  // NbtPredicate 는 NBT 를 글로 적는다
Nbt blockPredicate(In& in) {
    Obj o(in);
    o.opt("blocks", holders<kBlock>).opt("state", stateProperties).opt("nbt", nbtText);
    Nbt exact = make(Nbt::Compound), partial = make(Nbt::Compound);
    const int n = wire::count(in.r);
    for (int i = 0; i < n; i++) {
        const std::string type = wire::name(in.r, in.reg, kComponentType);
        Nbt value = readComponentValue(in.r, in.reg, type);
        if (!transients.count(type)) put(exact, type, std::move(value));
    }
    if (n) o.put("components", std::move(exact));
    for (int m = wire::count(in.r); m > 0; m--) {
        const std::string type = in.r.boolean() ? wire::name(in.r, in.reg, kPredicateType) : wire::name(in.r, in.reg, kComponentType);
        put(partial, type, readTag(in.r));
    }
    return partial.fields.empty() ? o : o.put("predicates", std::move(partial));
}

Nbt attributeDisplay(In& in) {
    Nbt type = named<kDisplay>(in);
    const bool override = type.text == "override";
    Obj o(in);
    o.put("type", std::move(type));
    return override ? o.add("value", tag) : o;
}
Nbt attributeModifier(In& in) {
    return Obj(in).add("type", ref<kAttribute>).add("id", id).add("amount", float64).add("operation", named<kOperation>).defName("slot", named<kSlotGroup>, "any")
        .defTag("display", attributeDisplay, "{type:\"default\"}");
}
Nbt customModelData(In& in) { return Obj(in).some("floats", list<float32>).some("flags", list<boolean>).some("strings", list<string>).some("colors", list<int32>); }
Nbt componentTypes(In& in) {  // 순서 있는 집합
    Nbt all = list<ref<kComponentType>>(in), out = make(Nbt::List);
    for (Nbt& t : all.list)
        if (std::none_of(out.list.begin(), out.list.end(), [&](const Nbt& seen) { return seen.text == t.text; })) out.list.push_back(std::move(t));
    return out;
}
Nbt tooltipDisplay(In& in) {
    Obj o(in);
    if constexpr (MC >= 260400) o.def("split_lines", boolean, 1);
    return o.def("hide_tooltip", boolean, 0).some("hidden_components", componentTypes);
}
Nbt food(In& in) { return Obj(in).add("nutrition", varint).add("saturation", float32).def("can_always_eat", boolean, 0); }

Nbt amplifier(In& in) { return whole(Nbt::Byte, std::int8_t(std::clamp(in.r.varint(), 0, 255))); }  // UNSIGNED_BYTE
Nbt hiddenEffect(In& in) {
    const Nested guard;
    return Obj(in).def("amplifier", amplifier, 0).def("duration", varint, 0).def("ambient", boolean, 0).def("show_particles", boolean, 1).add("show_icon", boolean).opt("hidden_effect", hiddenEffect);
}
Nbt mobEffect(In& in) {
    Nbt type = ref<kMobEffect>(in), out = hiddenEffect(in);
    put(out, "id", std::move(type));
    return out;
}
Nbt consumeEffect(In& in) {
    const std::string type = wire::name(in.r, in.reg, kConsumeEffect);
    Obj o(in);
    o.put("type", str(type));
    if (type == "minecraft:apply_effects") o.add("effects", list<mobEffect>).def("probability", float32, 1);
    else if (type == "minecraft:remove_effects") o.add("effects", holders<kMobEffect>);
    else if (type == "minecraft:teleport_randomly") o.def("diameter", float32, 16).def("directional_particles", boolean, 1);
    else if (type == "minecraft:play_sound") o.add("sound", sound);
    else if (type != "minecraft:clear_all_effects") throw ProtocolError("모르는 섭취 효과: " + type);
    return o;
}
Nbt consumable(In& in) {
    Obj o(in);
    o.def("consume_seconds", float32, 1.6f).defName("animation", named<kUseAnimation>, "eat");
    if constexpr (MC >= 260400) o.opt("sound", sound);  // 26.4 부터 소리가 없으면 정말 없는 것이다
    else o.defName("sound", sound, "minecraft:entity.generic.eat");
    return o.def("has_consume_particles", boolean, 1).some("on_consume_effects", list<consumeEffect>);
}
Nbt useCooldown(In& in) { return Obj(in).add("seconds", float32).opt("cooldown_group", id); }
Nbt damageResistant(In& in) { return Obj(in).add("types", holders<kDamageType>); }
Nbt toolRule(In& in) { return Obj(in).add("blocks", holders<kBlock>).opt("speed", float32).opt("correct_for_drops", boolean); }
Nbt tool(In& in) {
    return Obj(in).add("rules", list<toolRule>).def("default_mining_speed", float32, 1).def("damage_per_block", varint, 1).def("can_destroy_blocks_in_creative", boolean, 1);
}
Nbt weapon(In& in) { return Obj(in).def("item_damage_per_attack", varint, 1).def("disable_blocking_for_seconds", float32, 0); }
Nbt attackRange(In& in) {
    return Obj(in).def("min_reach", float32, 0).def("max_reach", float32, 3).def("min_creative_reach", float32, 0).def("max_creative_reach", float32, 5).def("hitbox_margin", float32, 0.3f)
        .def("mob_factor", float32, 1);
}
Nbt enchantable(In& in) { return Obj(in).add("value", varint); }
Nbt equippable(In& in) {
    Obj o(in);
    o.add("slot", named<kSlot>);
    if constexpr (MC >= 260400) o.opt("equip_sound", sound);
    else o.defName("equip_sound", sound, "minecraft:item.armor.equip_generic");
    o.opt("asset_id", id).opt("camera_overlay", id).opt("allowed_entities", holders<kEntityType>).def("dispensable", boolean, 1).def("swappable", boolean, 1).def("damage_on_hurt", boolean, 1)
        .def("equip_on_interact", boolean, 0).def("can_be_sheared", boolean, 0);
    return MC >= 260400 ? o.opt("shearing_sound", sound) : o.defName("shearing_sound", sound, "minecraft:item.shears.snip");
}
Nbt repairable(In& in) { return Obj(in).add("items", holders<kItem>); }
Nbt deathProtection(In& in) { return Obj(in).some("death_effects", list<consumeEffect>); }
Nbt damageReduction(In& in) { return Obj(in).def("horizontal_blocking_angle", float32, 90).opt("type", holders<kDamageType>).add("base", float32).add("factor", float32); }
Nbt itemDamage(In& in) { return Obj(in).add("threshold", float32).add("base", float32).add("factor", float32); }
Nbt blocksAttacks(In& in) {
    return Obj(in).def("block_delay_seconds", float32, 0).def("disable_cooldown_scale", float32, 1).defTag("damage_reductions", list<damageReduction>, "[{base:0.0f,factor:1.0f}]")
        .defTag("item_damage", itemDamage, "{base:0.0f,factor:1.0f,threshold:1.0f}").opt("bypassed_by", holders<kDamageType>).opt("block_sound", sound).opt("disabled_sound", sound);
}
Nbt piercingWeapon(In& in) { return Obj(in).def("deals_knockback", boolean, 1).def("dismounts", boolean, 0).opt("sound", sound).opt("hit_sound", sound); }
Nbt kineticCondition(In& in) { return Obj(in).add("max_duration_ticks", varint).def("min_speed", float32, 0).def("min_relative_speed", float32, 0); }
Nbt kineticWeapon(In& in) {
    return Obj(in).def("contact_cooldown_ticks", varint, 10).def("delay_ticks", varint, 0).opt("dismount_conditions", kineticCondition).opt("knockback_conditions", kineticCondition)
        .opt("damage_conditions", kineticCondition).def("forward_movement", float32, 0).def("damage_multiplier", float32, 1).opt("sound", sound).opt("hit_sound", sound);
}
Nbt swingAnimation(In& in) { return Obj(in).defName("type", named<kSwing>, "whack").def("duration", varint, 6); }
Nbt villagerFood(In& in) { return Obj(in).add("nutrition", varint); }
Nbt potionContents(In& in) { return Obj(in).opt("potion", ref<kPotion>).opt("custom_color", int32).some("custom_effects", list<mobEffect>).opt("custom_name", string); }
Nbt stewEffect(In& in) { return Obj(in).add("id", ref<kMobEffect>).def("duration", varint, 160); }
Nbt writableBook(In& in) { return Obj(in).some("pages", list<filterable<string>>); }
Nbt writtenBook(In& in) {
    return Obj(in).add("title", filterable<string>).add("author", string).def("generation", varint, 0).some("pages", list<filterable<tag>>).def("resolved", boolean, 0);
}
Nbt trimMaterial(In& in) { return Obj(in).add("palette_id", id).add("description", tag); }
Nbt trimPattern(In& in) { return Obj(in).add("asset_id", id).add("description", tag).add("decal", boolean); }
Nbt trim(In& in) { return Obj(in).add("material", holder<kTrimMaterial, trimMaterial>).add("pattern", holder<kTrimPattern, trimPattern>); }
Nbt typedData(In& in, std::string type) {  // TypedEntityData: 종류와 나머지를 따로 보내고, 저장할 때는 id 로 합친다
    Nbt data = compoundTag(in);
    put(data, "id", str(std::move(type)));
    return data;
}
Nbt entityData(In& in) { return typedData(in, wire::name(in.r, in.reg, kEntityType, "pig")); }
Nbt blockEntityData(In& in) { return typedData(in, wire::name(in.r, in.reg, kBlockEntityType)); }
Nbt instrument(In& in) {
    return Obj(in).add("sound_event", sound).add("use_duration", float32).add("range", float32).def("durability_damage", varint, 0).add("description", tag);
}
Nbt jukeboxSong(In& in) { return Obj(in).add("sound_event", sound).add("description", tag).add("length_in_seconds", float32).add("comparator_output", varint); }
Nbt lodestone(In& in) { return Obj(in).opt("target", globalPos).def("tracked", boolean, 1); }
Nbt fireworkExplosion(In& in) {
    return Obj(in).add("shape", named<kShape>).some("colors", list<int32>).some("fade_colors", list<int32>).def("has_trail", boolean, 0).def("has_twinkle", boolean, 0);
}
Nbt unsignedByte(In& in) { return whole(Nbt::Byte, std::int8_t(in.r.varint())); }
Nbt fireworks(In& in) { return Obj(in).def("flight_duration", unsignedByte, 0).some("explosions", list<fireworkExplosion>); }
Nbt profileProperty(In& in) { return Obj(in).add("name", string).add("value", string).opt("signature", string); }
Nbt skinModel(In& in) { return str(in.r.boolean() ? "slim" : "wide"); }
Nbt profile(In& in) {
    Obj o(in);
    if (in.r.boolean()) o.add("id", uuid).add("name", string);  // 다 갖춘 GameProfile
    else o.opt("name", string).opt("id", uuid);
    return o.some("properties", list<profileProperty>).opt("texture", id).opt("cape", id).opt("elytra", id).opt("model", skinModel);
}
Nbt bannerPattern(In& in) { return Obj(in).add("asset_id", id).add("translation_key", string); }
Nbt bannerLayer(In& in) { return Obj(in).add("pattern", holder<kBannerPattern, bannerPattern>).add("color", named<kDye>); }
Nbt potDecorations(In& in) { return Obj(in).opt("back", itemTemplate).opt("left", itemTemplate).opt("right", itemTemplate).opt("front", itemTemplate); }
Nbt container(In& in) {
    Nbt out = make(Nbt::List);
    const int n = wire::count(in.r);
    for (int i = 0; i < n; i++)
        if (in.r.boolean()) out.list.push_back(Obj(in).put("slot", whole(Nbt::Int, i)).add("item", itemTemplate));
    return out;
}
Nbt blockState(In& in) {
    Nbt out = make(Nbt::Compound);
    for (int n = wire::count(in.r); n > 0; n--) {
        const std::string name = in.r.utf();
        put(out, name, string(in));
    }
    return out;
}
Nbt bee(In& in) { return Obj(in).add("entity_data", entityData).add("ticks_in_hive", varint).add("min_ticks_in_hive", varint); }
Nbt resolvableInt(In& in) { return in.r.boolean() ? int32(in) : id(in); }
Nbt resolvableFloat(In& in) { return in.r.boolean() ? float32(in) : id(in); }
Nbt compostable(In& in) { return Obj(in).add("layers", resolvableInt); }
Nbt cookingFuel(In& in) { return Obj(in).add("burn_time", resolvableInt).add("speed_multiplier", resolvableFloat); }
Nbt brewingFuel(In& in) { return Obj(in).add("uses", resolvableInt).add("speed_multiplier", resolvableFloat); }
Nbt mobVisibility(In& in) { return Obj(in).add("targeting_entity_types", holders<kEntityType>).add("visibility", float32); }
Nbt painting(In& in) { return Obj(in).add("width", varint).add("height", varint).add("asset_id", id).opt("title", tag).opt("author", tag); }
Nbt signLines(In& in) {
    Nbt out = make(Nbt::List);
    for (int i = 0; i < 4; i++) out.list.push_back(readTag(in.r));
    return out;
}
Nbt signText(In& in) {
    Nbt lines = signLines(in);
    const std::string plain = snbt(lines);
    Obj o(in);
    o.put("messages", std::move(lines));
    if (in.r.boolean()) o.defTag("filtered_messages", signLines, plain);  // 거른 글이 원문과 같으면 없는 것과 같다
    return o.add("color", named<kDye>).add("has_glowing_text", boolean);
}

const std::map<std::string_view, Read>& readers() {
    static const std::map<std::string_view, Read> all = {
        {"custom_data", tag}, {"max_stack_size", varint}, {"max_damage", varint}, {"damage", varint}, {"unbreakable", unit}, {"use_effects", useEffects}, {"custom_name", tag},
        {"minimum_attack_charge", float32}, {"damage_type", ref<kDamageType>}, {"item_name", tag}, {"item_model", id}, {"lore", list<tag>}, {"rarity", named<kRarity>},
        {"enchantments", enchantments}, {"can_place_on", compactList<blockPredicate>}, {"can_break", compactList<blockPredicate>}, {"attribute_modifiers", list<attributeModifier>},
        {"custom_model_data", customModelData}, {"tooltip_display", tooltipDisplay}, {"repair_cost", varint}, {"creative_slot_lock", unit}, {"enchantment_glint_override", boolean},
        {"intangible_projectile", unitTag}, {"food", food}, {"consumable", consumable}, {"use_remainder", itemTemplate}, {"use_cooldown", useCooldown}, {"damage_resistant", damageResistant},
        {"tool", tool}, {"weapon", weapon}, {"attack_range", attackRange}, {"enchantable", enchantable}, {"equippable", equippable}, {"repairable", repairable}, {"glider", unit},
        {"tooltip_style", id}, {"death_protection", deathProtection}, {"blocks_attacks", blocksAttacks}, {"piercing_weapon", piercingWeapon}, {"kinetic_weapon", kineticWeapon},
        {"attack_animation", swingAnimation}, {"interact_animation", swingAnimation}, {"additional_trade_cost", varint}, {"block_transformer", ref<kBlockTransformer>},
        {"villager_food", villagerFood}, {"stored_enchantments", enchantments}, {"dye", named<kDye>}, {"dyed_color", int32}, {"map_id", varint}, {"map_decorations", tag},
        {"map_post_processing", named<kMapPost>}, {"charged_projectiles", list<itemTemplate>}, {"bundle_contents", list<itemTemplate>}, {"potion_contents", potionContents},
        {"potion_duration_scale", float32}, {"suspicious_stew_effects", list<stewEffect>}, {"writable_book_content", writableBook}, {"written_book_content", writtenBook}, {"trim", trim},
        {"debug_stick_state", tag}, {"entity_data", entityData}, {"bucket_entity_data", compoundTag}, {"block_entity_data", blockEntityData},
        {"instrument", holder<kInstrument, instrument>}, {"provides_trim_material", holder<kTrimMaterial, trimMaterial>}, {"ominous_bottle_amplifier", varint},
        {"jukebox_playable", holder<kJukeboxSong, jukeboxSong>}, {"provides_banner_patterns", holders<kBannerPattern>}, {"recipes", tag}, {"lodestone_tracker", lodestone},
        {"firework_explosion", fireworkExplosion}, {"fireworks", fireworks}, {"profile", profile}, {"note_block_sound", id}, {"banner_patterns", list<bannerLayer>}, {"base_color", named<kDye>},
        {"pot_decorations", potDecorations}, {"container", container}, {"block_state", blockState}, {"bees", list<bee>}, {"sulfur_cube_content", itemTemplate}, {"lock", tag},
        {"container_loot", tag}, {"break_sound", sound}, {"compostable", compostable}, {"cooking_fuel", cookingFuel}, {"brewing_fuel", brewingFuel}, {"mob_visibility", mobVisibility},
        {"villager/variant", ref<kVillagerType>}, {"wolf/variant", ref<kWolf>}, {"wolf/sound_variant", ref<kWolfSound>}, {"wolf/collar", named<kDye>}, {"fox/variant", named<kFox>},
        {"salmon/size", named<kSalmon>}, {"parrot/variant", named<kParrot>}, {"tropical_fish/pattern", named<kTropicalFish>}, {"tropical_fish/base_color", named<kDye>},
        {"tropical_fish/pattern_color", named<kDye>}, {"mooshroom/variant", named<kMooshroom>}, {"rabbit/variant", named<kRabbit>}, {"pig/variant", ref<kPig>},
        {"pig/sound_variant", ref<kPigSound>}, {"cow/variant", ref<kCow>}, {"cow/sound_variant", ref<kCowSound>}, {"chicken/variant", ref<kChicken>},
        {"chicken/sound_variant", ref<kChickenSound>}, {"zombie_nautilus/variant", ref<kNautilus>}, {"frog/variant", ref<kFrog>}, {"horse/variant", named<kHorse>},
        {"painting/variant", holder<kPainting, painting>}, {"llama/variant", named<kLlama>}, {"axolotl/variant", named<kAxolotl>}, {"cat/variant", ref<kCat>},
        {"cat/sound_variant", ref<kCatSound>}, {"cat/collar", named<kDye>}, {"sheep/color", named<kDye>}, {"shulker/color", named<kDye>}, {"provides_pottery_pattern", ref<kPotPattern>},
        {"sign_text_front", signText}, {"sign_text_back", signText}, {"waxed", unit}, {"cushion/color", named<kDye>},
#if MC >= 260400
        {"dispense_behavior", tag},  // 통신 코덱이 따로 없어 NBT 로 온다
#endif
    };
    return all;
}

void readComponents(Components& components, Reader& r, const Registries& reg) {
    In in{r, reg};
    readPatch(in, [&](const std::string& type, Nbt* value) {
        if (value) components[type] = std::move(*value);
        else components.erase(type);
    });
}

void plainZeros(Nbt& n) {  // FloatTag.valueOf, DoubleTag.valueOf: -0.0 은 NBT 에 없다
    if (n.real == 0) n.real = 0;
    for (auto& f : n.fields) plainZeros(f.second);
    for (Nbt& e : n.list) plainZeros(e);
}

// ---- SNBT ----

template <class F> std::string number(F v) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
    if (v == 0) return std::signbit(v) ? "-0.0" : "0.0";
    char buf[48];
    const char* end = std::to_chars(buf, std::end(buf), std::abs(v), std::chars_format::scientific).ptr;
    // 한 자리로 나타낼 수 있어도 자바는 두 자리 가운데 가장 가까운 것을 고른다 (4.9E-324)
    if (buf[1] != '.') end = std::to_chars(buf, std::end(buf), std::abs(v), std::chars_format::scientific, 1).ptr;
    const char* e = std::find(static_cast<const char*>(buf), end, 'e');
    const int exponent = std::stoi(std::string(e + 1, end));
    std::string digits = buf[0] + std::string(static_cast<const char*>(buf) + 2, e);
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    const std::string sign = v < 0 ? "-" : "";
    if (exponent < -3 || exponent > 6) return sign + digits[0] + '.' + (digits.size() > 1 ? digits.substr(1) : "0") + 'E' + std::to_string(exponent);
    if (exponent < 0) return sign + "0." + std::string(std::size_t(-exponent - 1), '0') + digits;
    if (digits.size() < std::size_t(exponent) + 2) digits.resize(std::size_t(exponent) + 2, '0');
    return sign + digits.insert(std::size_t(exponent) + 1, 1, '.');
}

void quote(std::string_view s, std::string& out) {  // StringTag.quoteAndEscape
    const std::size_t first = s.find_first_of("\"'");
    const char mark = first != std::string_view::npos && s[first] == '"' ? '\'' : '"';
    out += mark;
    for (const char c : s) {
        static constexpr std::string_view kNames = "btn?fr";  // 8 ~ 13. 11 은 이름이 없다
        if (c == '\\' || c == mark) (out += '\\') += c;
        else if (c >= 8 && c <= 13 && c != 11) (out += '\\') += kNames[std::size_t(c - 8)];
        else if (c >= 0 && c < ' ') ((out += "\\x") += "0123456789ABCDEF"[c >> 4]) += "0123456789ABCDEF"[c & 15];
        else out += c;
    }
    out += mark;
}

bool plainKey(std::string_view s) {  // [A-Za-z._]+[A-Za-z0-9._+-]* 이고 true, false 가 아닌 것
    auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_'; };
    if (s.empty() || !letter(s[0]) || !std::all_of(s.begin(), s.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '+' || c == '-'; })) return false;
    auto equals = [&](std::string_view word) { return std::equal(s.begin(), s.end(), word.begin(), word.end(), [](char a, char b) { return (a | 32) == b; }); };
    return !equals("true") && !equals("false");
}

void write(const Nbt& n, std::string& out) {
    auto numbers = [&](const char* head, const char* tail) {
        out += head;
        for (std::size_t i = 0; i < n.numbers.size(); i++) ((out += i ? "," : "") += std::to_string(n.numbers[i])) += tail;
        out += ']';
    };
    switch (n.type) {
        case Nbt::End: out += "END"; break;
        case Nbt::Byte: (out += std::to_string(n.integer)) += 'b'; break;
        case Nbt::Short: (out += std::to_string(n.integer)) += 's'; break;
        case Nbt::Int: out += std::to_string(n.integer); break;
        case Nbt::Long: (out += std::to_string(n.integer)) += 'L'; break;
        case Nbt::Float: (out += javaText(float(n.real))) += 'f'; break;
        case Nbt::Double: (out += javaText(n.real)) += 'd'; break;
        case Nbt::ByteArray: numbers("[B;", "B"); break;
        case Nbt::IntArray: numbers("[I;", ""); break;
        case Nbt::LongArray: numbers("[L;", "L"); break;
        case Nbt::String: quote(n.text, out); break;
        case Nbt::List:
            out += '[';
            for (std::size_t i = 0; i < n.list.size(); i++) {
                if (i) out += ',';
                write(n.list[i], out);
            }
            out += ']';
            break;
        case Nbt::Compound: {
            std::map<std::string_view, const Nbt*> sorted;
            for (const auto& [k, v] : n.fields) sorted[k] = &v;
            out += '{';
            for (const auto& [k, v] : sorted) {
                if (out.back() != '{' || v != sorted.begin()->second) out += ',';
                if (plainKey(k)) out += k;
                else quote(k, out);
                out += ':';
                write(*v, out);
            }
            out += '}';
            break;
        }
    }
}

std::string utf8Of(char32_t c) {
    if (c > 0x10FFFF) throw std::runtime_error("SNBT 가 틀림: 없는 글자 번호");
    if (c < 0x80) return {char(c)};
    if (c < 0x800) return {char(0xC0 | c >> 6), char(0x80 | (c & 63))};
    if (c < 0x10000) return {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
    return {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))};
}

class SnbtParser {
public:
    explicit SnbtParser(std::string_view text) : s(text) {}
    Nbt take(std::string_view& rest) {
        limited = true;
        Nbt n = value();
        next();
        rest.remove_prefix(at);
        return n;
    }
    Nbt whole() {
        Nbt n = value();
        if (next(), at != s.size()) fail();
        return n;
    }

private:
    std::string_view s;
    std::size_t at = 0;

    [[noreturn]] void fail() const { throw std::runtime_error("SNBT 가 틀림: " + std::string(s.substr(std::min(at, s.size()), 40))); }
    char peek() const { return at < s.size() ? s[at] : '\0'; }
    char next() {  // 빈칸을 넘긴다
        while (at < s.size() && (s[at] == ' ' || (s[at] >= '\t' && s[at] <= '\r'))) at++;
        return peek();
    }
    void expect(char c) {
        if (next() != c) fail();
        at++;
    }
    std::string word() {  // 따옴표 없는 글자 (StringReader.isAllowedInUnquotedString)
        const std::size_t end = std::min(s.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-.+", at), s.size());
        if (end == at) fail();
        std::string out(s.substr(at, end - at));
        at = end;
        return out;
    }
    std::string quoted() {
        std::string out;
        for (const char mark = s[at++]; peek() != mark; at++) {
            if (at >= s.size()) fail();
            if (s[at] != '\\') {
                out += s[at];
                continue;
            }
            const char c = ++at < s.size() ? s[at] : '\0';
            if (const int digits = c == 'x' ? 2 : c == 'u' ? 4 : c == 'U' ? 8 : 0) {
                const std::string code(s.substr(std::min(at + 1, s.size()), std::size_t(digits)));
                if (int(code.size()) != digits || code.find_first_not_of("0123456789abcdefABCDEF") != code.npos) fail();
                out += utf8Of(char32_t(std::stoul(code, nullptr, 16))), at += std::size_t(digits);
            } else if (c == 's') out += ' ';
            else if (const auto k = std::string_view("btn?fr").find(c); k != std::string_view::npos && c != '?') out += char(8 + k);
            else if (c == '\\' || c == '\'' || c == '"') out += c;
            else fail();
        }
        at++;
        return out;
    }
    std::string text() { return next() == '"' || peek() == '\'' ? quoted() : word(); }
    Nbt number(std::size_t usual = 2) {  // SnbtGrammar 의 float_literal 과 integer_literal. usual: 뒤에 글자가 없는 정수의 종류 (바이트, 짧은 것, 보통, 긴 것)
        std::string t = word();
        if (t.front() == '_' || t.back() == '_') fail();
        t.erase(std::remove(t.begin(), t.end(), '_'), t.end());
        const bool minus = t[0] == '-';
        if (minus || t[0] == '+') t.erase(0, 1);
        if (t == "Infinityd" || t == "Infinityf") return real(t.back() == 'f' ? Nbt::Float : Nbt::Double, minus ? -HUGE_VAL : HUGE_VAL);  // snbt() 가 이렇게 적는다
        for (char& c : t) if (c >= 'A' && c <= 'Z') c += 32;
        const bool hex = t.compare(0, 2, "0x") == 0, binary = t.compare(0, 2, "0b") == 0 && t.size() > 2 && (t[2] == '0' || t[2] == '1');
        const char* const allowed = hex ? "0123456789abcdef" : binary ? "01" : "0123456789";
        const std::size_t from = hex || binary ? 2 : 0, end = std::min(t.find_first_not_of(allowed, from), t.size());
        if (std::string tail = t.substr(end); !hex && !binary && !tail.empty() && std::string_view(".efd").find(tail[0]) != std::string_view::npos) {
            const char kind = tail.back();
            if (kind == 'f' || kind == 'd') t.pop_back();
            std::size_t used = 0;
            const std::string all = (minus ? "-" : "") + t;
            if (t.empty() || t.find_first_not_of("0123456789.e+-") != t.npos || t.find_first_of("0123456789") == t.npos) fail();
            const double wide = std::stod(all, &used);
            if (used != all.size() || !std::isfinite(kind == 'f' ? double(std::stof(all)) : wide)) fail();
            return kind == 'f' ? real(Nbt::Float, std::stof(all)) : real(Nbt::Double, wide);
        } else {
            if (end == from || (!from && end > 1 && t[0] == '0')) fail();
            bool natural = hex || binary;
            if (tail.size() > 1) natural = tail[0] == 'u', (tail[0] == 'u' || tail[0] == 's' ? void(tail.erase(0, 1)) : fail());
            const std::size_t kind = tail.empty() ? usual : std::string_view("bsil").find(tail[0]);
            if (kind > 3 || tail.size() > 1 || (natural && minus)) fail();
            static constexpr Nbt::Type kinds[] = {Nbt::Byte, Nbt::Short, Nbt::Int, Nbt::Long};
            const int bits = 8 << kind;
            const unsigned long long size = std::stoull(t.substr(from, end - from), nullptr, hex ? 16 : binary ? 2 : 10);
            const unsigned long long most = natural ? ~0ull >> (64 - bits) : (1ull << (bits - 1)) - !minus;
            if (size > most) fail();
            const std::int64_t v = std::int64_t(minus ? 0 - size : size);
            return mc::whole(kinds[kind], kind == 0 ? std::int8_t(v) : kind == 1 ? std::int16_t(v) : kind == 2 ? std::int32_t(v) : v);
        }
    }
    template <class F> void items(char close, F each) {
        while (next() != close) {  // 끝에 쉼표가 남아도 된다
            each();
            if (next() != close) expect(',');
        }
        at++;
    }
    bool limited = false;
    int left = 65536;
    Nbt value(int depth = 0) {
        if (limited && (depth > 64 || --left < 0)) fail();
        switch (const char c = next()) {
            case '"': case '\'': return str(quoted());
            case '{': {
                at++;
                Nbt n = make(Nbt::Compound);
                items('}', [&] {
                    std::string key = text();
                    expect(':');
                    if (limited && n.fields.size() >= 4096) fail();
                    Nbt read = value(depth + 1);
                    const auto same = std::find_if(n.fields.begin(), n.fields.end(), [&](const auto& f) { return f.first == key; });
                    if (same != n.fields.end()) same->second = std::move(read);  // 같은 이름이 두 번이면 뒤의 것
                    else n.fields.emplace_back(std::move(key), std::move(read));
                });
                return n;
            }
            case '[': {
                at++;
                const std::size_t start = at;
                if (const std::size_t kind = std::string_view("BIL").find(next()); peek() && kind != std::string_view::npos) {
                    if (at++, next() == ';') {
                        Nbt n = make(kind == 0 ? Nbt::ByteArray : kind == 1 ? Nbt::IntArray : Nbt::LongArray);
                        at++, items(']', [&] {
                            next();
                            const Nbt one = number(kind == 0 ? 0 : kind + 1);
                            const bool small = one.type == Nbt::Byte || (kind && (one.type == Nbt::Short || one.type == Nbt::Int)) || (kind == 2 && one.type == Nbt::Long);
                            if (!small) fail();
                            n.numbers.push_back(one.integer);
                        });
                        return n;
                    }
                    at = start;  // B, I, L 로 시작하는 글자의 목록
                }
                Nbt n = make(Nbt::List);
                items(']', [&] { n.list.push_back(value(depth + 1)); });
                return n;
            }
            default: {
                if (std::string_view("+-.0123456789").find(c) != std::string_view::npos) return number();
                std::string bare = word(), low = bare;  // ponytail: bool(1) 과 uuid(..) 는 모른다. 그런 팩이 나오면 SnbtOperations 를 옮긴다
                for (char& l : low) if (l >= 'A' && l <= 'Z') l += 32;
                if (bare == "Infinityd" || bare == "Infinityf" || bare == "NaNd" || bare == "NaNf") return real(bare.back() == 'f' ? Nbt::Float : Nbt::Double, bare[0] == 'N' ? std::nan("") : HUGE_VAL);  // snbt() 가 이렇게 적는다. 바닐라는 글자로 읽지만 팩에 이런 것을 적을 일은 없다
                return low == "true" || low == "false" ? mc::whole(Nbt::Byte, low == "true") : str(std::move(bare));
            }
        }
    }
};

}  // namespace

// ---- 밖에서 부르는 것 ----

std::string javaText(float v) { return number(v); }
std::string javaText(double v) { return number(v); }

std::string snbt(const Nbt& tag) {
    std::string out;
    write(tag, out);
    return out;
}
Nbt parseSnbt(std::string_view text) { return SnbtParser(text).whole(); }
Nbt takeSnbt(std::string_view& text) { return SnbtParser(text).take(text); }

Nbt readTag(Reader& r) {
    Nbt n = Nbt::read(r);
    if (!n) throw ProtocolError("NBT 가 비어 있음");
    return n;
}

namespace wire {

std::int64_t varlong(Reader& r) {
    std::uint64_t out = 0;
    for (int i = 0; i < 10; i++) {
        const std::uint8_t b = r.u8();
        out |= std::uint64_t(b & 127) << (i * 7);
        if (!(b & 128)) return std::int64_t(out);
    }
    throw ProtocolError("VarLong 이 너무 김");
}
int blockState(Reader& r, int otherwise) {
    const int n = r.varint();
    if (n >= 0 && n < blockStates) return n;
    if (otherwise < 0) throw ProtocolError("모르는 블록 상태 " + std::to_string(n));
    return otherwise;
}
int count(Reader& r) {
    const int n = r.varint();
    if (n < 0) throw ProtocolError("목록 길이가 음수");
    return n;
}
std::string id(Reader& r) {
    const auto [ns, path] = splitId(r.utf());
    if (!validNamespace(ns) || !validPath(path)) throw ProtocolError("이름표에 쓸 수 없는 글자: " + ns + ":" + path);
    return ns + ":" + path;
}
int index(Reader& r, const Registries& reg, const std::string& registry, std::string_view otherwise) {
    int n = r.varint();
    if (reg.name(registry, n).empty()) {
        if (otherwise.empty()) throw ProtocolError("모르는 번호: " + registry + " " + std::to_string(n));
        n = reg.id(registry, otherwise);
    }
    return n;
}
std::string name(Reader& r, const Registries& reg, const std::string& registry, std::string_view otherwise) { return reg.name(registry, index(r, reg, registry, otherwise)); }

void addEnum(const std::string& line) {
    const auto a = line.find('\t'), b = line.find('\t', a + 1);
    EnumNames& e = enums[line.substr(1, a - 1)];
    e = {{}, line.substr(a + 1, b - a - 1)};
    for (std::size_t at = b + 1; at < line.size();) {
        const auto end = std::min(line.find(',', at), line.size()), equals = line.find('=', at);
        e.names[std::stoi(line.substr(at, equals - at))] = line.substr(equals + 1, end - equals - 1);
        at = end + 1;
    }
}
int enumId(std::string_view table, int id) {
    const auto found = enums.find(table);
    if (found == enums.end()) throw std::runtime_error("이름표가 없음: " + std::string(table));
    const auto& [names, otherwise] = found->second;
    if (names.count(id)) return id;
    if (otherwise == "!") throw ProtocolError("모르는 번호: " + found->first + " " + std::to_string(id));
    if (otherwise == "~clamp") return id < names.begin()->first ? names.begin()->first : names.rbegin()->first;
    if (otherwise == "~wrap") return ((id % int(names.size())) + int(names.size())) % int(names.size());
    return std::find_if(names.begin(), names.end(), [&](const auto& n) { return n.second == otherwise; })->first;
}
const std::string& enumName(std::string_view table, int id) {
    id = enumId(table, id);
    return enums.find(table)->second.names.at(id);
}

}  // namespace wire

void loadItems(const std::filesystem::path& tsv) {
    Rows in(tsv);
    if (!in) throw std::runtime_error("아이템 표를 열 수 없음: " + tsv.u8string());
    Components common;
    for (std::string line; getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '@') {
            wire::addEnum(line);
            continue;
        }
        const auto a = line.find('\t'), b = std::min(line.find('\t', a + 1), line.size());
        const std::string name = line.substr(0, a), rest = line.substr(a + 1, b - a - 1);
        if (name == "!block_states") {
            blockStates = std::stoi(rest);
        } else if (name == "!transient") {
            for (std::size_t at = 0; at < rest.size();) {
                const auto end = std::min(rest.find(',', at), rest.size());
                transients.insert(rest.substr(at, end - at));
                at = end + 1;
            }
        } else if (name == "*") {
            applyPatch(common, parseSnbt(rest));
        } else {
            ItemInfo& item = items[name] = {common, b < line.size() ? line.substr(b + 1) : ""};
            applyPatch(item.components, parseSnbt(rest));
        }
    }
}

const ItemInfo& itemInfo(const std::string& item) {
    static const ItemInfo none;
    const auto i = items.find(item);
    return i == items.end() ? none : i->second;
}

ItemStack newItemStack(const std::string& item, int count) { return {item, count, itemInfo(item).components}; }

ItemStack readItemStack(Reader& r, const Registries& reg) {
    const int count = r.varint();
    if (count <= 0) return {};
    ItemStack out = newItemStack(wire::name(r, reg, kItem), count);
    readComponents(out.components, r, reg);
    return out.item == "minecraft:air" ? ItemStack() : out;
}

ItemStack readItemTemplate(Reader& r, const Registries& reg) {
    ItemStack out = newItemStack(wire::name(r, reg, kItem));
    out.count = r.varint();
    readComponents(out.components, r, reg);
    if (out.count == 0 || out.item == "minecraft:air") throw ProtocolError("아이템이 비어 있음");
    return out;
}

ItemStack itemFromNbt(const Nbt& tag) {
    if (tag.type == Nbt::String) return newItemStack(fullId(tag.text));
    ItemStack out = newItemStack(fullId(tag.string("id")), tag.i32("count", 1));
    if (const Nbt* patch = tag.find("components")) applyPatch(out.components, *patch);
    return out;
}

Nbt readComponentValue(Reader& r, const Registries& reg, const std::string& type) {
    const Nested guard;
    In in{r, reg};
    const auto read = readers().find(std::string_view(type).substr(type.find(':') + 1));
    if (read == readers().end()) throw ProtocolError("모르는 구성요소: " + type);
    Nbt value = read->second(in);
    plainZeros(value);
    return value;
}

}  // namespace mc
