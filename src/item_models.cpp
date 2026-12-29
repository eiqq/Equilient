#include "item_models.h"

#include "component.h"
#include "item_codec.h"
#include "item_models.gen.h"
#include "key_binds.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <random>
#include <unordered_map>

#pragma warning(push, 0)
#include <icu.h>  // 윈도우에 든 ICU. 바닐라의 local_time 도 ICU 로 날짜를 적는다
#pragma warning(pop)
#pragma comment(lib, "icu.lib")

namespace mc {

void applyItemTransform(JomlMatrix& pose, const ItemTransform& t, bool leftHand, const JomlMatrix& local) {
    constexpr float kDegrees = float(3.14159265358979323846 / 180.0);
    if (t.present) {
        const float flip = leftHand ? -1.0f : 1.0f;
        pose.translate(flip * t.translation[0], t.translation[1], t.translation[2]);
        pose.rotate(JomlMatrix::rotationXYZ(t.rotation[0] * kDegrees, flip * t.rotation[1] * kDegrees, flip * t.rotation[2] * kDegrees));
        pose.scale(t.scale[0], t.scale[1], t.scale[2]);
    }
    pose.translate(-0.5f, -0.5f, -0.5f);
    pose = pose * local;
}

namespace {

struct Query {
    const ItemStack& stack;
    ItemDisplayContext display;
    const ItemContext& outside;
    ItemRender& out;
    const ItemContext& context() const { return out.contextual = true, outside; }
};

using Node = std::function<void(const Query&)>;  // 층을 덧붙인다
using Test = std::function<bool(const Query&)>;
using Number = std::function<float(const Query&)>;
using Choice = std::function<std::optional<std::string>(const Query&)>;
using Tint = std::function<std::uint32_t(const Query&)>;
using StackTest = std::function<bool(const ItemStack&)>;
using ValueTest = std::function<bool(const Nbt&)>;

// 마법 부여, 갑옷 장식처럼 서버가 주는 레지스트리의 이름은 월드가 있어야 뜻이 생긴다. 없으면 바닐라도 아무것과도 같다고 보지 않는다
// (PlaceholderLookupProvider). resolve 가 부를 때마다 정한다
thread_local bool hasWorld = false;

// 그릴 때마다 찾는 이름. 찾을 때마다 문자열을 새로 만들지 않으려고 미리 둔다
const std::string kItemModel = "minecraft:item_model", kGlint = "minecraft:enchantment_glint_override", kEnchantments = "minecraft:enchantments", kCustomModelData = "minecraft:custom_model_data";

// ---- 구성요소 값 읽기. 숫자 목록은 List 로도 IntArray, ByteArray 로도 온다 ----

std::size_t length(const Nbt& n) { return n.type == Nbt::List ? n.list.size() : n.numbers.size(); }

Nbt element(const Nbt& n, std::size_t i) {
    if (n.type == Nbt::List) return n.list[i];
    Nbt e;
    e.type = n.type == Nbt::ByteArray ? Nbt::Byte : n.type == Nbt::IntArray ? Nbt::Int : Nbt::Long;
    e.integer = n.numbers[i];
    return e;
}

std::vector<Nbt> elements(const Nbt* n) {
    std::vector<Nbt> out;
    for (std::size_t i = 0; n && i < length(*n); i++) out.push_back(element(*n, i));
    return out;
}

std::optional<Nbt> customData(const ItemStack& s, const char* list, int index) {
    const Nbt* c = s.component(kCustomModelData);
    const Nbt* l = c ? c->find(list) : nullptr;
    return l && index < int(length(*l)) ? std::optional(element(*l, std::size_t(index))) : std::nullopt;
}

int number(const ItemStack& s, const char* type, int otherwise) {
    const Nbt* c = s.component(type);
    return c ? c->i32() : otherwise;
}

int damageOf(const ItemStack& s) { return std::clamp(number(s, "minecraft:damage", 0), 0, std::max(0, number(s, "minecraft:max_damage", 0))); }
bool damageable(const ItemStack& s) { return s.component("minecraft:max_damage") && !s.component("minecraft:unbreakable") && s.component("minecraft:damage"); }

std::string reference(const Nbt* n) { return n && n->type == Nbt::String ? fullId(n->text) : std::string(); }  // 레지스트리에 없는 것을 직접 적은 값이면 ""

std::vector<Nbt> potionEffects(const Nbt& contents) {  // PotionContents.getAllEffects
    std::vector<Nbt> out;
    const std::string potion = contents.type == Nbt::String ? fullId(contents.text) : reference(contents.find("potion"));
    for (const auto& e : gen::kPotionEffects)
        if (potion == e.potion) {
            Nbt n;
            n.type = Nbt::Compound;
            const auto put = [&](const char* key, Nbt::Type type, std::int64_t v) {
                Nbt field;
                field.type = type, field.integer = v;
                n.fields.emplace_back(key, std::move(field));
            };
            put("amplifier", Nbt::Byte, e.amplifier), put("duration", Nbt::Int, e.duration), put("ambient", Nbt::Byte, e.ambient), put("show_particles", Nbt::Byte, e.visible);
            Nbt id;
            id.type = Nbt::String, id.text = e.effect;
            n.fields.emplace_back("id", std::move(id));
            out.push_back(std::move(n));
        }
    for (Nbt& e : elements(contents.find("custom_effects"))) out.push_back(std::move(e));
    return out;
}

struct Fraction { std::int64_t n = 0, d = 1; };

std::optional<Fraction> reduced(std::int64_t n, std::int64_t d) {  // 약분해도 int 를 넘으면 바닐라는 예외를 던지고 꾸러미가 꽉 찬 것으로 친다
    const std::int64_t g = std::gcd(n, d);
    return n / g > INT32_MAX || d / g > INT32_MAX ? std::nullopt : std::optional(Fraction{n / g, d / g});
}

std::optional<Fraction> bundleWeight(const Nbt* contents) {  // BundleContents.computeContentWeight
    Fraction total;
    for (const Nbt& item : elements(contents)) {
        const ItemStack s = itemFromNbt(item);
        std::optional<Fraction> one = Fraction{1, std::max(1, number(s, "minecraft:max_stack_size", 1))};
        if (const Nbt* nested = s.component("minecraft:bundle_contents")) {
            const auto w = bundleWeight(nested);
            one = w ? reduced(w->n * 16 + w->d, w->d * 16) : std::nullopt;
        } else if (const Nbt* bees = s.component("minecraft:bees"); bees && length(*bees) > 0) {
            one = Fraction{1, 1};
        }
        if (one) one = reduced(one->n * s.count, one->d);
        if (one) one = reduced(total.n * one->d + one->n * total.d, total.d * one->d);
        if (!one) return std::nullopt;
        total = *one;
    }
    return total;
}

const Nbt* selectedInBundle(const Query& q, Nbt& scratch) {
    const Nbt* contents = q.stack.component("minecraft:bundle_contents");
    const int i = q.context().bundleSelected;
    if (!contents || i < 0 || i >= int(length(*contents))) return nullptr;
    return &(scratch = element(*contents, std::size_t(i)));
}

// ---- 팩에 적힌 값과 구성요소 비교하기 ----

Nbt toNbt(const Json& j) {  // JsonOps.convertTo(NbtOps)
    Nbt n;
    switch (j.type) {
        case Json::Type::Null: break;
        case Json::Type::Bool: n.type = Nbt::Byte, n.integer = j.boolean(); break;
        case Json::Type::String: n.type = Nbt::String, n.text = j.string(); break;
        case Json::Type::Number:
            if (const double v = j.number(); v == double(std::int64_t(v))) {
                n.integer = std::int64_t(v);
                n.type = n.integer == std::int8_t(n.integer) ? Nbt::Byte : n.integer == std::int16_t(n.integer) ? Nbt::Short : n.integer == std::int32_t(n.integer) ? Nbt::Int : Nbt::Long;
            } else {
                n.type = double(float(v)) == v ? Nbt::Float : Nbt::Double, n.real = v;
            }
            break;
        case Json::Type::Array:
            n.type = Nbt::List;
            for (const Json& e : j.items()) n.list.push_back(toNbt(e));
            break;
        case Json::Type::Object:
            n.type = Nbt::Compound;
            for (const auto& [k, v] : j.fields()) n.fields.emplace_back(k, toNbt(v));
            break;
    }
    return n;
}

Nbt tagFrom(const Json& j) {  // TagParser.LENIENT_CODEC
    if (!j.is(Json::Type::String)) return j.fields(), toNbt(j);
    try {
        return parseSnbt(j.string());
    } catch (const std::exception& e) {
        throw JsonError(e.what());
    }
}

bool containsTag(const Nbt& want, const Nbt& have) {  // NbtUtils.compareNbt(want, have, true)
    if (want.type != have.type) return false;
    if (want.type == Nbt::Compound)
        return std::all_of(want.fields.begin(), want.fields.end(), [&](const auto& f) {
            const Nbt* v = have.find(f.first);
            return v && containsTag(f.second, *v);
        });
    if (want.type == Nbt::List)
        return want.list.empty() ? have.list.empty() : have.list.size() >= want.list.size() && std::all_of(want.list.begin(), want.list.end(), [&](const Nbt& w) {
            return std::any_of(have.list.begin(), have.list.end(), [&](const Nbt& h) { return containsTag(w, h); });
        });
    return snbt(want) == snbt(have);
}

std::array<float, 3> color3(const Json& j) {
    const auto& v = j.items();
    if (v.size() != 3) throw JsonError("색은 숫자 하나나 셋");
    return {v[0].f32(), v[1].f32(), v[2].f32()};
}

int rgb(const Json& j) {  // ExtraCodecs.RGB_COLOR_CODEC
    if (j.is(Json::Type::Number)) return codec::i32(j);
    std::uint32_t out = 0xFF;
    for (const float c : color3(j)) out = out << 8 | (std::uint32_t(int(std::floor(c * 255.0f))) & 0xFF);
    return int(out);
}

bool same(const Component& a, const Component& b) {
    const auto list = [](const std::vector<Component>& x, const std::vector<Component>& y) { return std::equal(x.begin(), x.end(), y.begin(), y.end(), same); };
    const bool object = a.object && b.object ? *a.object == *b.object : a.object == b.object;
    return a.type == b.type && a.text == b.text && a.fallback == b.fallback && object && a.style == b.style && list(a.with, b.with) && list(a.extra, b.extra);
}

bool sameText(const Component& want, const Nbt& have) {
    try {
        return same(want, Component::fromNbt(have));
    } catch (const ProtocolError&) {  // 바닐라라면 받을 때 끊겼을 글이다. 그리다가 멈추지는 않게 한다
        return false;
    }
}

// 바닐라의 코덱은 기본값과 같은 칸을 적지 않는다 (optionalFieldOf). 팩이 그 값을 굳이 적어도 같은 것으로 보려고 기본값을 적어 둔다. 0, false, 빈 것은 뺐다
const Json* usualOf(const std::string& type) {
    static const Json all = Json::parse(R"({
        "consumable": {"consume_seconds": 1.6, "animation": "eat", )"
#if MC >= 260400  // 소리는 기본값이 없어졌고, tooltip_display 에 split_lines 가 생겼다
        R"("has_consume_particles": true, "show_particles": true, "probability": 1}, "tooltip_display": {"split_lines": true},
        "equippable": {"dispensable": true, "swappable": true, "damage_on_hurt": true},)"
#else
        R"("sound": "entity.generic.eat", "has_consume_particles": true, "show_particles": true, "probability": 1},
        "equippable": {"equip_sound": "item.armor.equip_generic", "dispensable": true, "swappable": true, "damage_on_hurt": true, "shearing_sound": "item.shears.snip"},)"
#endif
        R"(
        "death_protection": {"show_particles": true, "probability": 1},
        "potion_contents": {"show_particles": true},
        "suspicious_stew_effects": {"duration": 160},
        "tool": {"default_mining_speed": 1, "damage_per_block": 1, "can_destroy_blocks_in_creative": true},
        "weapon": {"item_damage_per_attack": 1},
        "attack_range": {"max_reach": 3, "max_creative_reach": 5, "hitbox_margin": 0.3, "mob_factor": 1},
        "kinetic_weapon": {"contact_cooldown_ticks": 10, "damage_multiplier": 1},
        "piercing_weapon": {"deals_knockback": true},
        "use_effects": {"interact_vibrations": true, "speed_multiplier": 0.2},
        "swing_animation": {"type": "whack", "duration": 6},
        "blocks_attacks": {"disable_cooldown_scale": 1, "horizontal_blocking_angle": 90, "item_damage": {"threshold": 1, "base": 0, "factor": 1}, "damage_reductions": [{"horizontal_blocking_angle": 90, "base": 0, "factor": 1}]},
        "attribute_modifiers": {"slot": "any", "display": {"type": "default"}},
        "lodestone_tracker": {"tracked": true}
    })");
    const auto [ns, name] = splitId(type);
    return ns == "minecraft" ? all.find(name) : nullptr;
}

bool matches(const Json& want, const Nbt& have, const Json* usual = nullptr) {  // 구성요소마다 다른 코덱으로 풀지 않고 모양으로 견준다
    switch (want.type) {
        case Json::Type::Null: return false;
        case Json::Type::Bool: return have.isNumber() && (have.number() != 0) == want.boolean();
        case Json::Type::Number:
            if (have.type == Nbt::Float) return float(have.real) == want.f32();
            if (have.type == Nbt::Double) return have.real == want.number();
            return have.isNumber() && have.integer == std::int64_t(want.number());
        case Json::Type::String: return have.type == Nbt::String && (have.text == want.string() || have.text == "minecraft:" + want.string());
        case Json::Type::Array: {
            const auto& items = want.items();
            if (have.type == Nbt::Int && items.size() == 3) return have.integer == rgb(want);  // 색을 [r, g, b] 로 적은 것
            if (have.type != Nbt::List && have.numbers.empty()) return items.size() == 1 && matches(items[0], have, usual);  // 하나짜리 목록은 벗겨서 저장한다
            if (items.size() != length(have)) return false;
            for (std::size_t i = 0; i < items.size(); i++)
                if (!matches(items[i], element(have, i), usual)) return false;
            return true;
        }
        case Json::Type::Object: break;
    }
    if (have.type != Nbt::Compound) return false;
    std::size_t used = 0;
    for (const auto& [key, value] : want.fields()) {
        const Nbt* v = have.find(key);
        if (!v) v = have.find("minecraft:" + key);
        if (v) {
            used++;
            if (!matches(value, *v, usual)) return false;
        } else if (!value.is(Json::Type::Null)) {
            const Nbt n = toNbt(value);
            const Json* skipped = usual ? usual->find(key) : nullptr;
            if (skipped ? !matches(*skipped, n, usual) : n.number() != 0 || !n.text.empty() || !n.list.empty() || !n.fields.empty()) return false;
        }
    }
    return used == have.fields.size();
}

ValueTest valueTest(const std::string& type, const Json& want) {
    try {
        if (type == "minecraft:custom_name" || type == "minecraft:item_name") {
            const Component text = Component::fromJson(want);
            const bool simple = want.is(Json::Type::String);
            return [text, simple](const Nbt& have) { return simple && have.type == Nbt::String ? have.text == text.text : sameText(text, have); };
        }
        if (type == "minecraft:lore") {
            std::vector<Component> lines;
            for (const Json& line : want.items()) lines.push_back(Component::fromJson(line));
            return [lines](const Nbt& have) {
                const std::vector<Nbt> all = elements(&have);
                return std::equal(lines.begin(), lines.end(), all.begin(), all.end(), sameText);
            };
        }
    } catch (const JsonError&) {
        throw;
    } catch (const std::exception& e) {
        throw JsonError(e.what());
    }
    static const std::set<std::string> kFromServer{"enchantments", "stored_enchantments", "trim", "jukebox_playable", "instrument", "provides_trim_material", "banner_patterns", "provides_banner_patterns",
                                                   "damage_type", "block_transformer", "painting/variant", "wolf/variant", "wolf/sound_variant", "pig/variant", "pig/sound_variant", "cow/variant", "cow/sound_variant",
                                                   "chicken/variant", "chicken/sound_variant", "cat/variant", "cat/sound_variant", "frog/variant", "zombie_nautilus/variant"};
    if (kFromServer.count(splitId(type).second) && !(want.is(Json::Type::Object) && want.fields().empty()))
        return [want](const Nbt& have) { return hasWorld && matches(want, have); };  // 이것들에는 0 이 아닌 기본값이 없다
    if (type == "minecraft:custom_data" || type == "minecraft:bucket_entity_data") return [tag = snbt(tagFrom(want))](const Nbt& have) { return snbt(have) == tag; };
    return [want, usual = usualOf(type)](const Nbt& have) { return matches(want, have, usual); };
}

// ---- 구성요소 조건 (core.component.predicates, advancements.predicates) ----

struct Bounds {
    std::optional<double> min, max;
    bool test(double v) const { return (!min || *min <= v) && (!max || *max >= v); }

    static Bounds parse(const Json* j, bool whole = true) {
        Bounds b;
        if (!j) return b;
        const auto value = [&](const Json& n) { return whole ? double(codec::i32(n)) : n.number(); };
        if (j->is(Json::Type::Number)) {
            b.min = b.max = value(*j);
        } else {
            if (const Json* n = codec::find(*j, "min")) b.min = value(*n);
            if (const Json* n = codec::find(*j, "max")) b.max = value(*n);
        }
        if (b.min && b.max && *b.min > *b.max) throw JsonError("범위가 뒤집힘");
        return b;
    }
};

std::optional<bool> flag(const Json& j, const char* key) {
    const Json* b = codec::find(j, key);
    return b ? std::optional(b->boolean()) : std::nullopt;
}

std::optional<std::string> string(const Json& j, const char* key) {
    const Json* s = codec::find(j, key);
    return s ? std::optional(s->string()) : std::nullopt;
}

bool oneOf(const std::string& s, std::initializer_list<const char*> names) {
    return std::any_of(names.begin(), names.end(), [&](const char* n) { return s == n; });
}

class Predicates {
public:
    explicit Predicates(const Registries& r) : registries(r) {}

    StackTest single(const Json& j) const {  // DataComponentPredicate.singleCodec("predicate")
        const std::string type = codec::id(codec::at(j, "predicate"));
        return parse(type, codec::at(j, "value"));
    }

private:
    const Registries& registries;
    using Name = std::function<bool(const std::string&)>;
    using Collection = std::function<bool(const std::vector<Nbt>&)>;

    // HolderSet: "#태그", "이름", ["이름", ...]
    enum From {
        BuiltIn,  // 게임에 박힌 레지스트리. 없는 이름은 오류다
        Server,   // 서버가 준다. 하나라도 없는 이름이 섞이면 아무것도 맞지 않는다
        ByKey     // 서버가 주지만 바닐라가 이름끼리 비교한다 (jukebox_playable)
    };
    Name holders(const Json& j, const char* registry, From from) const {
        const auto name = [&](const Json& n) {
            std::string id = codec::id(n);
            if (from == BuiltIn && registries.id(registry, id) < 0) throw JsonError("모르는 이름: " + id);
            return id;
        };
        if (j.is(Json::Type::String) && !j.string().empty() && j.string()[0] == '#')
            return [r = &registries, registry = std::string(registry), builtin = from == BuiltIn, tag = codec::id(std::string_view(j.string()).substr(1))](const std::string& id) {
                const int n = builtin || hasWorld ? r->id(registry, id) : -1;
                return n >= 0 && r->tagged(registry, tag, n);
            };
        std::set<std::string> names;
        if (j.is(Json::Type::Array))
            for (const Json& n : j.items()) names.insert(name(n));
        else names.insert(name(j));
        if (from != Server) return [names](const std::string& id) { return names.count(id) != 0; };
        return [r = &registries, registry = std::string(registry), names](const std::string& id) {
            return hasWorld && names.count(id) != 0 && std::all_of(names.begin(), names.end(), [&](const std::string& n) { return r->id(registry, n) >= 0; });
        };
    }
    std::optional<Name> holders(const Json& j, const char* key, const char* registry, From from) const {
        const Json* h = codec::find(j, key);
        return h ? std::optional(holders(*h, registry, from)) : std::nullopt;
    }

    template <class F>
    static Collection collection(const Json& owner, const char* key, F parseElement) {  // CollectionPredicate
        const Json* j = codec::find(owner, key);
        if (!j) return [](const std::vector<Nbt>&) { return true; };
        std::vector<ValueTest> contains;
        std::vector<std::pair<ValueTest, Bounds>> counts;
        if (const Json* c = codec::find(*j, "contains"))
            for (const Json& e : c->items()) contains.push_back(parseElement(e));
        if (const Json* c = codec::find(*j, "count"))
            for (const Json& e : c->items()) counts.emplace_back(parseElement(codec::at(e, "test")), Bounds::parse(&codec::at(e, "count")));
        const Bounds size = Bounds::parse(codec::find(*j, "size"));
        return [contains, counts, size](const std::vector<Nbt>& all) {
            return std::all_of(contains.begin(), contains.end(), [&](const ValueTest& t) { return std::any_of(all.begin(), all.end(), t); }) &&
                   std::all_of(counts.begin(), counts.end(), [&](const auto& c) { return c.second.test(double(std::count_if(all.begin(), all.end(), c.first))); }) && size.test(double(all.size()));
        };
    }

    ValueTest firework(const Json& j) const {
        const auto shape = string(j, "shape");
        if (shape && !oneOf(*shape, {"small_ball", "large_ball", "star", "creeper", "burst"})) throw JsonError("모르는 폭죽 모양: " + *shape);
        return [shape, twinkle = flag(j, "has_twinkle"), trail = flag(j, "has_trail")](const Nbt& n) {
            return (!shape || n.string("shape") == *shape) && (!twinkle || (n.i32("has_twinkle") != 0) == *twinkle) && (!trail || (n.i32("has_trail") != 0) == *trail);
        };
    }

    ValueTest effects(const Json& j) const {  // 효과 이름 -> 조건
        struct One { Bounds amplifier, duration; std::optional<bool> ambient, visible; };
        std::map<std::string, One> all;
        for (const auto& [name, e] : j.fields()) {
            const std::string id = codec::id(name);
            if (registries.id("minecraft:mob_effect", id) < 0) throw JsonError("모르는 효과: " + id);
            all[id] = {Bounds::parse(codec::find(e, "amplifier")), Bounds::parse(codec::find(e, "duration")), flag(e, "ambient"), flag(e, "visible")};
        }
        return [all](const Nbt& n) {
            const auto it = all.find(fullId(n.string("id")));
            if (it == all.end()) return false;
            const One& o = it->second;
            return o.amplifier.test(n.i32("amplifier") & 0xFF) && o.duration.test(n.i32("duration")) && (!o.ambient || (n.i32("ambient") != 0) == *o.ambient) &&
                   (!o.visible || (n.i32("show_particles", 1) != 0) == *o.visible);
        };
    }

    ValueTest item(const Json& j) const {  // ItemPredicate
        const auto items = holders(j, "items", "minecraft:item", BuiltIn);
        const Bounds count = Bounds::parse(codec::find(j, "count"));
        std::vector<StackTest> tests;
        if (const Json* exact = codec::find(j, "components"))
            for (const auto& [name, value] : exact->fields()) {
                const std::string type = component(name);
                tests.push_back([type, test = valueTest(type, value)](const ItemStack& s) { return s.component(type) && test(*s.component(type)); });
            }
        if (const Json* partial = codec::find(j, "predicates"))
            for (const auto& [name, value] : partial->fields()) tests.push_back(parse(codec::id(name), value));
        return [items, count, tests](const Nbt& n) {
            const ItemStack s = itemFromNbt(n);
            return (!items || (*items)(s.item)) && count.test(s.count) && std::all_of(tests.begin(), tests.end(), [&](const StackTest& t) { return t(s); });
        };
    }

    std::string component(const std::string& name) const {
        std::string id = codec::id(name);
        if (registries.id("minecraft:data_component_type", id) < 0) throw JsonError("모르는 구성요소: " + id);
        return id;
    }

    static Nbt raw(const Nbt& filterable) {  // Filterable: 값 그대로거나 {raw, filtered}
        const Nbt* r = filterable.type == Nbt::Compound ? filterable.find("raw") : nullptr;
        return r ? *r : filterable;
    }

    StackTest parse(const std::string& type, const Json& j) const {
        const auto on = [](const char* name, ValueTest test) -> StackTest {
            return [name = std::string(name), test = std::move(test)](const ItemStack& s) { return s.component(name) && test(*s.component(name)); };
        };
        if (registries.id("minecraft:data_component_predicate_type", type) < 0) {  // 그 구성요소가 있기만 하면 된다
            j.fields();
            return [name = component(type)](const ItemStack& s) { return s.component(name) != nullptr; };
        }
        if (type == "minecraft:damage")
            return [durability = Bounds::parse(codec::find(j, "durability")), damage = Bounds::parse(codec::find(j, "damage"))](const ItemStack& s) {
                if (!s.component("minecraft:damage")) return false;
                const int d = number(s, "minecraft:damage", 0);
                return durability.test(number(s, "minecraft:max_damage", 0) - d) && damage.test(d);
            };
        if (type == "minecraft:enchantments" || type == "minecraft:stored_enchantments") {
            std::vector<std::pair<std::optional<Name>, Bounds>> all;
            for (const Json& e : j.items()) all.emplace_back(holders(e, "enchantments", "minecraft:enchantment", Server), Bounds::parse(codec::find(e, "levels")));
            return on(type.c_str(), [all](const Nbt& n) {
                return std::all_of(all.begin(), all.end(), [&](const auto& want) {
                    return std::any_of(n.fields.begin(), n.fields.end(), [&](const auto& f) { return (!want.first || (*want.first)(fullId(f.first))) && want.second.test(f.second.i32()); });
                });
            });
        }
        // 람다 안에서 람다를 만들며 담으면 VS2019 컴파일러가 죽어서, 조건을 먼저 만들어 둔다
        if (type == "minecraft:potion_contents") {
            const auto potions = holders(j, "potions", "minecraft:potion", BuiltIn);
            const Collection all = collection(j, "effects", [&](const Json& e) { return effects(e); });
            return on(type.c_str(), [potions, all](const Nbt& n) {
                const std::string potion = reference(n.type == Nbt::String ? &n : n.find("potion"));
                return (!potions || (!potion.empty() && (*potions)(potion))) && all(potionEffects(n));
            });
        }
        if (type == "minecraft:custom_data")
            return [tag = tagFrom(j)](const ItemStack& s) {
                Nbt empty;
                empty.type = Nbt::Compound;
                const Nbt* have = s.component("minecraft:custom_data");
                return containsTag(tag, have ? *have : empty);
            };
        if (type == "minecraft:container" || type == "minecraft:bundle_contents") {
            const Collection items = collection(j, "items", [&](const Json& e) { return item(e); });
            return on(type.c_str(), [items](const Nbt& n) {
                std::vector<Nbt> all = elements(&n);
                for (Nbt& e : all)
                    if (const Nbt* inSlot = e.find("item")) e = Nbt(*inSlot);  // container 는 {slot, item} 의 목록이다
                return items(all);
            });
        }
        if (type == "minecraft:firework_explosion") return on(type.c_str(), firework(j));
        if (type == "minecraft:fireworks") {
            const Collection all = collection(j, "explosions", [&](const Json& e) { return firework(e); });
            const Bounds flight = Bounds::parse(codec::find(j, "flight_duration"));
            return on(type.c_str(), [all, flight](const Nbt& n) { return all(elements(n.find("explosions"))) && flight.test(n.i32("flight_duration")); });
        }
        if (type == "minecraft:writable_book_content" || type == "minecraft:written_book_content") {
            const bool written = type == "minecraft:written_book_content";
            const Collection pages = collection(j, "pages", [&](const Json& e) -> ValueTest {
                if (written) return valueTest("minecraft:custom_name", e);
                return [text = e.string()](const Nbt& n) { return n.text == text; };
            });
            const auto author = written ? string(j, "author") : std::nullopt, title = written ? string(j, "title") : std::nullopt;
            const auto resolved = written ? flag(j, "resolved") : std::nullopt;
            const Bounds generation = Bounds::parse(written ? codec::find(j, "generation") : nullptr);
            return on(type.c_str(), [=](const Nbt& n) {
                const Nbt* t = n.find("title");
                std::vector<Nbt> all = elements(n.find("pages"));
                for (Nbt& page : all) page = raw(page);
                return (!author || n.string("author") == *author) && (!title || (t && raw(*t).text == *title)) && generation.test(n.i32("generation")) &&
                       (!resolved || (n.i32("resolved") != 0) == *resolved) && pages(all);
            });
        }
        if (type == "minecraft:attribute_modifiers") {
            const Collection all = collection(j, "modifiers", [&](const Json& e) -> ValueTest {
                const auto attribute = holders(e, "attribute", "minecraft:attribute", BuiltIn);
                const auto operation = string(e, "operation"), slot = string(e, "slot");
                const std::string id = codec::find(e, "id") ? codec::id(codec::at(e, "id")) : "";
                const Bounds amount = Bounds::parse(codec::find(e, "amount"), false);
                if (operation && !oneOf(*operation, {"add_value", "add_multiplied_base", "add_multiplied_total"})) throw JsonError("모르는 계산: " + *operation);
                if (slot && !oneOf(*slot, {"any", "mainhand", "offhand", "hand", "feet", "legs", "chest", "head", "armor", "body", "saddle"})) throw JsonError("모르는 칸: " + *slot);
                return [=](const Nbt& n) {
                    return (!attribute || (*attribute)(fullId(n.string("type")))) && (id.empty() || fullId(n.string("id")) == id) && amount.test(n.number("amount")) &&
                           (!operation || n.string("operation") == *operation) && (!slot || n.string("slot", "any") == *slot);
                };
            });
            return on(type.c_str(), [all](const Nbt& n) { return all(elements(&n)); });
        }
        if (type == "minecraft:trim") {
            const auto material = holders(j, "material", "minecraft:trim_material", Server), pattern = holders(j, "pattern", "minecraft:trim_pattern", Server);
            return on(type.c_str(), [material, pattern](const Nbt& n) {
                return (!material || (*material)(reference(n.find("material")))) && (!pattern || (*pattern)(reference(n.find("pattern"))));
            });
        }
        if (type == "minecraft:jukebox_playable") {
            const auto song = holders(j, "song", "minecraft:jukebox_song", ByKey);
            return on(type.c_str(), [song](const Nbt& n) { return !song || (*song)(reference(&n)); });
        }
        if (type == "minecraft:villager/variant") {
            const Name types = holders(j, "minecraft:villager_type", BuiltIn);
            return on(type.c_str(), [types](const Nbt& n) { return types(reference(&n)); });
        }
        throw JsonError("모르는 구성요소 조건: " + type);
    }
};

// ---- 바늘 (NeedleDirectionHelper, CompassAngleState, Time) ----

float positiveModulo(float v, float m) { return std::fmod(std::fmod(v, m) + m, m); }

float randomFloat() {  // 바닐라도 켤 때마다 다른 씨앗을 쓴다
    static std::mt19937 random{std::random_device{}()};
    return float(random() >> 8) * 5.9604645e-8f;
}

struct Wobbler {
    bool wobble = true;
    float factor = 0.8f, rotation = 0, delta = 0;
    std::int64_t last = 0;

    void update(std::int64_t tick, const std::function<float()>& target) {
        if (!wobble) {
            rotation = target();
        } else if (last != tick) {
            last = tick;
            delta += (positiveModulo(target() - rotation + 0.5f, 1.0f) - 0.5f) * 0.1f;
            delta *= factor;
            rotation = positiveModulo(rotation + delta, 1.0f);
        }
    }
};

Number parseCompass(const Json& j) {
    const Json* w = codec::find(j, "wobble");
    const std::string target = codec::at(j, "target").string();
    if (!oneOf(target, {"none", "lodestone", "spawn", "recovery"})) throw JsonError("모르는 나침반 목표: " + target);
    struct State { Wobbler needle, lost; };
    const auto state = std::make_shared<State>();
    state->needle.wobble = state->lost.wobble = w ? w->boolean() : true;
    return [state, target](const Query& q) {
        const ItemContext& c = q.context();
        if (!c.owner || !c.level) return 0.0f;
        std::optional<ItemContext::Place> to;
        if (target == "spawn") {
            to = c.spawn;
        } else if (target == "recovery") {
            if (c.player) to = c.lastDeath;
        } else if (target == "lodestone") {
            const Nbt* tracker = q.stack.component("minecraft:lodestone_tracker");
            if (const Nbt* t = tracker ? tracker->find("target") : nullptr) {
                const Nbt* pos = t->find("pos");
                if (pos && length(*pos) == 3) to = {fullId(t->string("dimension")), element(*pos, 0).i32(), element(*pos, 1).i32(), element(*pos, 2).i32()};
            }
        }
        if (to) {
            const double dx = to->x + 0.5 - c.x, dy = to->y + 0.5 - c.y, dz = to->z + 0.5 - c.z;
            if (to->dimension != c.dimension || dx * dx + dy * dy + dz * dz < double(1.0e-5f)) to.reset();
        }
        if (!to) {
            state->lost.update(c.gameTime, randomFloat);
            return positiveModulo(state->lost.rotation + float(int(std::uint32_t(c.seed) * 1327217883u)) / 2.1474836e9f, 1.0f);
        }
        const float angle = float(std::atan2(to->z + 0.5 - c.z, to->x + 0.5 - c.x) / double(float(3.14159265358979323846 * 2)));
        const float yaw = positiveModulo(c.yaw / 360.0f, 1.0f);
        if (!c.localPlayer || !c.tickRateNormal) return positiveModulo(0.5f - (yaw - 0.25f - angle), 1.0f);
        state->needle.update(c.gameTime, [&] { return 0.5f - (yaw - 0.25f); });
        return positiveModulo(angle + state->needle.rotation, 1.0f);
    };
}

Number parseTime(const Json& j) {
    const Json* w = codec::find(j, "wobble");
    const std::string source = codec::at(j, "source").string();
    if (!oneOf(source, {"random", "daytime", "moon_phase"})) throw JsonError("모르는 시계: " + source);
    const auto needle = std::make_shared<Wobbler>();
    needle->wobble = w ? w->boolean() : true;
    needle->factor = 0.9f;
    return [needle, source](const Query& q) {
        const ItemContext& c = q.context();
        if (!c.owner || !c.level) return 0.0f;
        needle->update(c.gameTime, [&] { return source == "random" ? randomFloat() : source == "daytime" ? c.sunAngle / 360.0f : float(c.moonPhase) / 8.0f; });
        return needle->rotation;
    };
}

// ---- 날짜 (LocalTime) ----

class LocalTime {
public:
    LocalTime(const std::string& pattern, const std::string& locale, const std::optional<std::string>& zone) {
        bool quoted = false;
        for (const char c : pattern) {  // 윈도우의 ICU 는 모르는 글자를 말없이 넘기지만 바닐라의 ICU4J 는 거절한다
            const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            if (c == '\'') quoted = !quoted;
            else if (letter && !quoted && !std::strchr("GyMdkHmsSEDFwWahKzYeugAZvcLQqVUOXxrbBl", c)) throw JsonError("날짜 모양에 쓸 수 없는 글자: " + pattern);
        }
        UErrorCode status = U_ZERO_ERROR;
        const std::u16string p = utf16(pattern), z = zone ? utf16(*zone) : std::u16string();
        if (zone) {
            UChar canonical[128];
            UBool system = false;
            ucal_getCanonicalTimeZoneID(z.c_str(), int(z.size()), canonical, 128, &system, &status);
            if (U_FAILURE(status)) throw JsonError("모르는 시간대: " + *zone);
        }
        format.reset(udat_open(UDAT_PATTERN, UDAT_PATTERN, locale.c_str(), zone ? z.c_str() : nullptr, zone ? int(z.size()) : -1, p.c_str(), int(p.size()), &status));
        if (U_FAILURE(status) || !now()) throw JsonError("날짜 모양이 틀림: " + pattern);
    }
    const std::string& text() {  // 1초에 한 번만 다시 적는다
        if (const auto t = std::chrono::steady_clock::now(); t > next) last = now().value_or(last), next = t + std::chrono::seconds(1);
        return last;
    }

private:
    struct Close { void operator()(UDateFormat* f) const { udat_close(f); } };
    std::unique_ptr<UDateFormat, Close> format;
    std::chrono::steady_clock::time_point next;
    std::string last;

    std::optional<std::string> now() const {
        UErrorCode status = U_ZERO_ERROR;
        UChar buffer[512];
        const int n = udat_format(format.get(), ucal_getNow(), buffer, 512, nullptr, &status);
        if (U_FAILURE(status) || n > 512) return std::nullopt;
        std::string out(std::size_t(n) * 3 + 1, '\0');
        int used = 0;
        u_strToUTF8(out.data(), int(out.size()), &used, buffer, n, &status);
        out.resize(std::size_t(used));
        return out;
    }
};

// ---- items/*.json 을 실행할 수 있는 꼴로 바꾸기 ----

std::optional<JomlMatrix> parseTransformation(const Json& owner) {  // Transformation.EXTENDED_CODEC
    const Json* j = codec::find(owner, "transformation");
    if (!j) return std::nullopt;
    const auto floats = [](const Json& list, std::size_t n) {
        std::vector<float> v;
        for (const Json& f : list.items()) v.push_back(f.f32());
        if (v.size() != n) throw JsonError("숫자 개수가 틀림");
        return v;
    };
    JomlMatrix m;
    if (j->is(Json::Type::Array)) {
        const auto v = floats(*j, 16);
        for (std::size_t i = 0; i < 16; i++) m.m[i % 4 * 4 + i / 4] = v[i];  // 줄 순서로 적는다
        m.determineProperties();
        return m;
    }
    const auto quaternion = [&](const Json& q) -> Quat {
        if (q.is(Json::Type::Array)) {
            const auto v = floats(q, 4);
            const float inverse = 1.0f / std::sqrt(v[0] * v[0] + (v[1] * v[1] + (v[2] * v[2] + v[3] * v[3])));
            return {v[0] * inverse, v[1] * inverse, v[2] * inverse, v[3] * inverse};
        }
        constexpr float kTurn = float(3.14159265358979323846 * 2);
        const auto axis = floats(codec::at(q, "axis"), 3);
        float angle = codec::at(q, "angle").f32();
        angle = std::fmod(angle < 0 ? kTurn + std::fmod(angle, kTurn) : angle, kTurn);
        const float s = JomlMatrix::sin(angle * 0.5f), c = JomlMatrix::cosFromSin(s, angle * 0.5f);
        return {axis[0] * s, axis[1] * s, axis[2] * s, c};
    };
    const auto t = floats(codec::at(*j, "translation"), 3), s = floats(codec::at(*j, "scale"), 3);
    const Quat left = quaternion(codec::at(*j, "left_rotation")), right = quaternion(codec::at(*j, "right_rotation"));
    m.translate(t[0], t[1], t[2]).rotate(left).scale(s[0], s[1], s[2]).rotate(right);
    return m;
}

SpecialModel parseSpecial(const Json& j) {
    SpecialModel out{codec::id(codec::at(j, "type")), j};
    const auto id = [&](const char* key) { codec::id(codec::at(j, key)); };
    const auto real = [&](const char* key, bool required) {
        if (required) codec::at(j, key).number();
        else if (const Json* n = codec::find(j, key)) n->number();
    };
    const auto name = [&](const char* key, bool required, std::initializer_list<const char*> names) {
        const auto s = string(j, key);
        if (s ? !oneOf(*s, names) : required) throw JsonError(std::string("틀린 값: ") + key);
    };
    const std::string type = out.type.compare(0, 10, "minecraft:") == 0 ? out.type.substr(10) : out.type;
    if (type == "banner")
        name("color", true, {"white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray", "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black"}), name("attachment", false, {"wall", "ground"});
    else if (type == "book") real("open_angle", true), real("page1", true), real("page2", true);
    else if (type == "chest") id("texture"), real("openness", false), name("chest_type", false, {"single", "left", "right"});
    else if (type == "copper_golem_statue") id("texture"), name("pose", true, {"standing", "sitting", "running", "star"});
    else if (type == "end_cube") name("effect", true, {"portal", "gateway"});
    else if (type == "head") {
        name("kind", true, {"skeleton", "wither_skeleton", "player", "zombie", "creeper", "piglin", "dragon"}), real("animation", false);
        if (codec::find(j, "texture")) id("texture");
    } else if (type == "shulker_box") id("texture"), real("openness", false);
    else if (!oneOf(type, {"bell", "conduit", "player_head", "shield", "trident", "decorated_pot"})) throw JsonError("모르는 특별 모델: " + type);
    return out;
}

struct Placed {  // 어떤 모델을 어디에 놓는가. 자리는 display 마다 미리 셈해 둔다
    std::shared_ptr<const ItemGeometry> model;
    JomlMatrix local;
    std::array<Mat4, 10> transforms;

    Placed(std::shared_ptr<const ItemGeometry> geometry, const JomlMatrix& at) : model(std::move(geometry)), local(at) {
        for (std::size_t i = 0; i < transforms.size(); i++) {
            JomlMatrix pose;
            applyItemTransform(pose, model->display[i], isLeftHand(ItemDisplayContext(i)), local);
            transforms[i] = pose.mat4();
        }
    }
    ItemLayer& addTo(const Query& q) const {
        ItemLayer& l = q.out.layers.emplace_back();
        l.model = model.get(), l.local = &local, l.display = &model->display[std::size_t(q.display)], l.transform = transforms[std::size_t(q.display)];
        return l;
    }
};

}  // namespace

struct ItemModels::Impl {
    struct Entry { Node node; Properties properties; };

    const Models& models;  // 만드는 동안에만 쓴다
    const Registries& registries;
    const KeyBinds* keys;
    mutable std::vector<std::pair<int, bool>> watched;
    std::vector<int> grass;  // textures/colormap/grass.png (ARGB)
    std::unordered_map<std::string, Entry> all;
    Node missing;

    bool down(int id) const { return id < 0 ? keys->shiftDown : keys->isDown(id); }
    bool input(const Query& q, int id) const {
        q.out.contextual = true;
        const bool value = down(id);
        if (q.display == ItemDisplayContext::Gui) {
            for (auto& p : watched) if (p.first == id) return p.second = value;
            watched.emplace_back(id, value);
        }
        return value;
    }

    Impl(const Resources& resources, const Models& models, const Registries& registries, const KeyBinds* keys) : models(models), registries(registries), keys(keys) {
        if (keys) watched.reserve(std::size_t(keys->size()) + 1);
        const auto png = resources.read("minecraft:textures/colormap/grass.png");
        const auto image = png ? Image::decode(png->data(), png->size()) : std::nullopt;
        for (std::size_t i = 0; image && i < image->rgba.size(); i += 4)
            grass.push_back(int(std::uint32_t(image->rgba[i + 3]) << 24 | std::uint32_t(image->rgba[i]) << 16 | std::uint32_t(image->rgba[i + 1]) << 8 | image->rgba[i + 2]));
        missing = missingAt({});

        const std::vector<std::string> files = resources.list("items", ".json");
        std::vector<std::optional<Entry>> parsed(files.size());
        parallelFor(files.size(), [&](std::size_t i) {
            try {
                const Json j = Json::parse(resources.read(files[i]).value_or(""));
                Entry e;
                const Json& model = codec::at(j, "model");
                if (const auto b = flag(j, "hand_animation_on_swap")) e.properties.handAnimationOnSwap = *b;
                if (const auto b = flag(j, "oversized_in_gui")) e.properties.oversizedInGui = *b;
                if (const Json* s = codec::find(j, "swap_animation_scale")) e.properties.swapAnimationScale = s->f32();
                bool failed = false;
                e.node = compile(model, {}, failed);
                if (failed) e.node = missing;  // 굽지 못한 것은 모양만 missing 이고 위 설정은 남는다
                parsed[i] = std::move(e);
            } catch (const JsonError&) {  // 틀린 정의는 없는 것으로 친다
            }
        });
        for (std::size_t i = 0; i < files.size(); i++)
            if (parsed[i]) {
                const auto [ns, path] = splitId(files[i]);
                all.emplace(ns + ":" + path.substr(6, path.size() - 11), std::move(*parsed[i]));
            }
    }

    const Entry* find(const Nbt* id) const {
        if (!id) return nullptr;
        auto it = all.find(id->text);
        if (it == all.end()) it = all.find(fullId(id->text));  // 이름공간 없이 적은 것
        return it == all.end() ? nullptr : &it->second;
    }

    void append(const Query& q) const {
        const Nbt* id = q.stack.component(kItemModel);
        if (!id) return;
        const Entry* e = find(id);
        q.out.oversizedInGui = e && e->properties.oversizedInGui;
        (e ? e->node : missing)(q);
    }

    bool foil(const ItemStack& s) const {  // ItemStack.hasFoil
        if (const Nbt* glint = s.component(kGlint)) return glint->integer != 0;
        const Nbt* enchantments = s.component(kEnchantments);
        return (enchantments && !enchantments->fields.empty()) || (s.item == "minecraft:compass" && s.component("minecraft:lodestone_tracker"));
    }

    bool specialFoil(const ItemStack& s) const {
        if (s.item == "minecraft:clock") return true;
        if (registries.tag("minecraft:item", "minecraft:compasses")) return registries.tagged("minecraft:item", "minecraft:compasses", registries.id("minecraft:item", s.item));
        return s.item == "minecraft:compass" || s.item == "minecraft:recovery_compass";  // 태그가 아직 안 왔을 때
    }

    Node missingAt(JomlMatrix at) const {  // MissingItemModel. 반짝이지 않는다
        if (std::equal(at.m, at.m + 16, JomlMatrix().m, [](float a, float b) { return a == b && std::signbit(a) == std::signbit(b); })) at = {};
        return [placed = std::make_shared<const Placed>(models.missingItem(), at)](const Query& q) { placed->addTo(q); };
    }

    // json 이 틀리면 JsonError(정의를 통째로 버린다). 굽다가 실패하면 failed 만 세우고 나머지 json 을 마저 검사한다
    Node compile(const Json& j, const JomlMatrix& parent, bool& failed) const {
        const std::string type = codec::id(codec::at(j, "type"));
        if (type == "minecraft:empty") return [](const Query&) {};
        if (type == "minecraft:bundle/selected_item")
            return [this](const Query& q) {
                Nbt scratch;
                if (const Nbt* selected = selectedInBundle(q, scratch)) {
                    const ItemStack s = itemFromNbt(*selected);
                    ItemContext inner = q.context();
                    inner.bundleSelected = -1;  // 고른 칸은 꾸러미마다 따로다. 안에 든 꾸러미는 고른 것이 없다
                    append({s, q.display, inner, q.out});
                }
            };
        const auto own = parseTransformation(j);
        const JomlMatrix at = own ? parent * *own : parent;
        if (type == "minecraft:model") {
            const std::string model = codec::id(codec::at(j, "model"));
            std::vector<Tint> tints;
            if (const Json* list = codec::find(j, "tints"))
                for (const Json& t : list->items()) tints.push_back(tint(t));
            std::shared_ptr<const ItemGeometry> geometry;
            try {
                geometry = models.item(model);
            } catch (const std::runtime_error&) {
                failed = true;
                return {};
            }
            return [this, placed = std::make_shared<const Placed>(std::move(geometry), at), tints](const Query& q) {
                ItemLayer& layer = placed->addTo(q);
                if (foil(q.stack)) layer.foil = specialFoil(q.stack) ? FoilType::Special : FoilType::Standard, q.out.animated = true;
                for (const Tint& t : tints) layer.tints.push_back(t(q));
                q.out.animated |= placed->model->animated;
            };
        }
        if (type == "minecraft:special") {
            const std::string base = codec::id(codec::at(j, "base"));
            auto special = std::make_shared<const SpecialModel>(parseSpecial(codec::at(j, "model")));
            return [this, placed = std::make_shared<const Placed>(models.itemBase(base), at), special](const Query& q) {
                ItemLayer& layer = placed->addTo(q);
                layer.special = special.get();
                if (foil(q.stack)) layer.foil = FoilType::Standard, q.out.animated = true;
            };
        }
        if (type == "minecraft:composite") {
            std::vector<Node> parts;
            for (const Json& m : codec::at(j, "models").items()) parts.push_back(compile(m, at, failed));
            return [parts](const Query& q) {
                for (const Node& n : parts) n(q);
            };
        }
        const auto child = [&](const char* key) { return compile(codec::at(j, key), at, failed); };
        const auto fallback = [&] { return codec::find(j, "fallback") ? child("fallback") : missingAt(at); };
        if (type == "minecraft:condition") {
            const Test test = condition(j);
            return [test, yes = child("on_true"), no = child("on_false")](const Query& q) { (test(q) ? yes : no)(q); };
        }
        if (type == "minecraft:range_dispatch") {
            const Number value = range(j);
            const Json* s = codec::find(j, "scale");
            std::vector<std::pair<float, Node>> entries;
            for (const Json& e : codec::at(j, "entries").items()) {
                const float threshold = codec::at(e, "threshold").f32();
                entries.emplace_back(threshold, compile(codec::at(e, "model"), at, failed));
            }
            std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            return [value, scale = s ? s->f32() : 1.0f, entries, otherwise = fallback()](const Query& q) {
                const float v = value(q) * scale;
                const int i = std::isnan(v) ? -1 : lastAtMost(entries, v);
                (i < 0 ? otherwise : entries[std::size_t(i)].second)(q);
            };
        }
        if (type == "minecraft:select") return select(j, at, failed, fallback());
        throw JsonError("모르는 아이템 모델: " + type);
    }

    // RangeSelectItemModel.lastIndexLessOrEqual. 같은 문턱이 여럿일 때 무엇이 뽑히는지까지 자바의 이진 탐색을 따른다
    static int lastAtMost(const std::vector<std::pair<float, Node>>& entries, float v) {
        const int n = int(entries.size());
        if (n < 16) {
            for (int i = 0; i < n; i++)
                if (entries[std::size_t(i)].first > v) return i - 1;
            return n - 1;
        }
        int low = 0, high = n - 1;
        while (low <= high) {
            const int mid = (low + high) / 2;
            const float m = entries[std::size_t(mid)].first;
            if (m < v || (m == v && std::signbit(m) && !std::signbit(v))) low = mid + 1;
            else if (m > v || std::signbit(m) != std::signbit(v)) high = mid - 1;
            else return mid;
        }
        return low - 1;
    }

    static int index(const Json& j) {
        const Json* i = codec::find(j, "index");
        return i ? codec::atLeast(*i, 0) : 0;
    }

    Test condition(const Json& j) const {
        const std::string property = codec::id(codec::at(j, "property"));
        const auto is = [&](const char* name) { return property.compare(0, 10, "minecraft:") == 0 && property.compare(10, std::string::npos, name) == 0; };
        if (is("custom_model_data"))
            return [i = index(j)](const Query& q) {
                const auto v = customData(q.stack, "flags", i);
                return v && v->number() != 0;
            };
        if (is("using_item")) return [](const Query& q) { return q.context().living && q.context().usingItem; };
        if (is("broken")) return [](const Query& q) { return damageable(q.stack) && damageOf(q.stack) >= number(q.stack, "minecraft:max_damage", 0) - 1; };
        if (is("damaged")) return [](const Query& q) { return damageable(q.stack) && damageOf(q.stack) > 0; };
        if (is("fishing_rod/cast")) return [](const Query& q) { return q.context().player && q.context().fishing; };
        if (is("has_component")) {
            const std::string type = codec::id(codec::at(j, "component"));
            if (registries.id("minecraft:data_component_type", type) < 0) throw JsonError("모르는 구성요소: " + type);
            if (!flag(j, "ignore_default").value_or(false)) return [type](const Query& q) { return q.stack.component(type) != nullptr; };
            return [type](const Query& q) {  // 바닐라는 기본값과 같은 변경을 지우므로, 바뀐 것이란 기본값과 다른 것이다
                const auto& defaults = itemInfo(q.stack.item).components;
                const auto it = defaults.find(type);
                const Nbt* have = q.stack.component(type);
                return have && it != defaults.end() ? snbt(*have) != snbt(it->second) : have || it != defaults.end();
            };
        }
        if (is("bundle/has_selected_item"))
            return [](const Query& q) {
                Nbt scratch;
                return selectedInBundle(q, scratch) != nullptr;
            };
        if (is("selected")) return [](const Query& q) { return q.context().localPlayer && q.context().selected; };
        if (is("carried")) return [](const Query& q) { return q.context().localPlayer && q.context().carried; };
        if (is("extended_view")) return [this](const Query& q) { return q.display == ItemDisplayContext::Gui && (keys ? input(q, -1) : q.context().shiftDown); };
        if (is("keybind_down")) {
            const std::string key = codec::at(j, "keybind").string();
            if (std::none_of(std::begin(gen::kKeybinds), std::end(gen::kKeybinds), [&](const char* k) { return key == k; })) throw JsonError("모르는 키: " + key);
            if (keys) {
                const int id = keys->find(key);
                if (id < 0) throw JsonError("모르는 키: " + key);
                return [this, id](const Query& q) { return input(q, id); };
            }
            return [key](const Query& q) { return q.context().keyDown && q.context().keyDown(key); };
        }
        if (is("view_entity")) return [](const Query& q) { return q.context().viewEntity; };
        if (is("component")) return [test = Predicates(registries).single(j)](const Query& q) { return test(q.stack); };
        throw JsonError("모르는 조건: " + property);
    }

    Number range(const Json& j) const {
        const std::string property = codec::id(codec::at(j, "property"));
        const auto is = [&](const char* name) { return property.compare(0, 10, "minecraft:") == 0 && property.compare(10, std::string::npos, name) == 0; };
        const auto share = [&](auto value, const char* limit, int otherwise) -> Number {  // value 를 limit 으로 나눈 것, 또는 그대로
            return [value, limit, otherwise, normalize = flag(j, "normalize").value_or(true)](const Query& q) {
                const auto clamp = [](float v, float max) { return v < 0.0f ? 0.0f : std::min(v, max); };
                const float v = float(value(q.stack)), max = float(number(q.stack, limit, otherwise));
                return normalize ? clamp(v / max, 1.0f) : clamp(v, max);
            };
        };
        if (is("custom_model_data"))
            return [i = index(j)](const Query& q) {
                const auto v = customData(q.stack, "floats", i);
                return v ? float(v->number()) : 0.0f;
            };
        if (is("bundle/fullness"))
            return [](const Query& q) {
                const auto w = bundleWeight(q.stack.component("minecraft:bundle_contents"));
                return w ? float(w->n) / float(w->d) : 1.0f;
            };
        if (is("damage")) return share(damageOf, "minecraft:max_damage", 0);
        if (is("count")) return share([](const ItemStack& s) { return s.count; }, "minecraft:max_stack_size", 1);
        if (is("cooldown")) return [](const Query& q) { return q.context().player ? q.context().cooldown : 0.0f; };
        if (is("time")) return parseTime(j);
        if (is("compass")) return parseCompass(j);
        if (is("crossbow/pull"))
            return [](const Query& q) {
                const Nbt* charged = q.stack.component("minecraft:charged_projectiles");
                if (!q.context().living || (charged && length(*charged) > 0)) return 0.0f;
                return float(q.context().useDuration - q.context().useTicksRemaining) / float(q.context().crossbowChargeDuration);
            };
        if (is("use_cycle")) {
            const Json* p = codec::find(j, "period");
            const float period = p ? p->f32() : 1.0f;
            if (!(period > 0)) throw JsonError("period 는 양수");
            return [period](const Query& q) { return q.context().living && q.context().usingItem ? std::fmod(float(q.context().useTicksRemaining), period) : 0.0f; };
        }
        if (is("use_duration"))
            return [remaining = flag(j, "remaining").value_or(false)](const Query& q) {
                if (!q.context().living || !q.context().usingItem) return 0.0f;
                return float(remaining ? q.context().useTicksRemaining : q.context().useDuration - q.context().useTicksRemaining);
            };
        throw JsonError("모르는 값: " + property);
    }

    Node select(const Json& j, const JomlMatrix& at, bool& failed, Node otherwise) const {
        const std::string property = codec::id(codec::at(j, "property"));
        const auto is = [&](const char* name) { return property.compare(0, 10, "minecraft:") == 0 && property.compare(10, std::string::npos, name) == 0; };

        const auto& cases = codec::at(j, "cases").items();
        if (cases.empty()) throw JsonError("cases 가 빔");
        std::vector<Node> nodes;
        for (const Json& c : cases) nodes.push_back(compile(codec::at(c, "model"), at, failed));

        if (is("component")) {
            const std::string type = codec::id(codec::at(j, "component"));
            if (registries.id("minecraft:data_component_type", type) < 0 || oneOf(type, {"minecraft:creative_slot_lock", "minecraft:additional_trade_cost", "minecraft:map_post_processing"}))
                throw JsonError("쓸 수 없는 구성요소: " + type);
            // 값 자체가 목록인 구성요소는 [값] 과 [[값], [값]] 을 가려야 한다
            const bool listValue = oneOf(type, {"minecraft:lore", "minecraft:attribute_modifiers", "minecraft:charged_projectiles", "minecraft:bundle_contents", "minecraft:container",
                                                "minecraft:banner_patterns", "minecraft:pot_decorations", "minecraft:recipes", "minecraft:suspicious_stew_effects", "minecraft:bees"});
            std::vector<std::pair<ValueTest, std::size_t>> tests;
            for (std::size_t i = 0; i < cases.size(); i++) {
                const Json& when = codec::at(cases[i], "when");
                const bool several = when.is(Json::Type::Array) && (!listValue || (!when.items().empty() && when.items()[0].is(Json::Type::Array)));
                if (several && when.items().empty()) throw JsonError("when 이 빔");
                if (!several) tests.emplace_back(valueTest(type, when), i);
                else
                    for (const Json& w : when.items()) tests.emplace_back(valueTest(type, w), i);
            }
            return [type, tests, nodes, otherwise](const Query& q) {
                if (const Nbt* have = q.stack.component(type))
                    for (const auto& [test, i] : tests)
                        if (test(*have)) return nodes[i](q);
                otherwise(q);
            };
        }

        Choice value;
        std::vector<const char*> names;  // 정해진 이름만 받는 것
        bool ids = false;
        if (is("custom_model_data")) {
            value = [i = index(j)](const Query& q) {
                const auto v = customData(q.stack, "strings", i);
                return v ? std::optional(v->text) : std::nullopt;
            };
        } else if (is("main_hand")) {
            names = {"left", "right"};
            value = [](const Query& q) { return q.context().living ? std::optional<std::string>(q.context().leftHanded ? "left" : "right") : std::nullopt; };
        } else if (is("charge_type")) {
            names = {"none", "arrow", "rocket"};
            value = [](const Query& q) {
                const std::vector<Nbt> all = elements(q.stack.component("minecraft:charged_projectiles"));
                const bool rocket = std::any_of(all.begin(), all.end(), [](const Nbt& n) { return itemFromNbt(n).item == "minecraft:firework_rocket"; });
                return std::optional<std::string>(all.empty() ? "none" : rocket ? "rocket" : "arrow");
            };
        } else if (is("trim_material")) {
            ids = true;
            value = [](const Query& q) {
                const Nbt* trim = q.stack.component("minecraft:trim");
                const std::string material = trim ? reference(trim->find("material")) : "";
                return material.empty() ? std::nullopt : std::optional(material);
            };
        } else if (is("block_state")) {
            value = [key = codec::at(j, "block_state_property").string()](const Query& q) {
                const Nbt* state = q.stack.component("minecraft:block_state");
                const Nbt* v = state ? state->find(key) : nullptr;
                return v ? std::optional(v->text) : std::nullopt;
            };
        } else if (is("display_context")) {
            names.assign(std::begin(kItemDisplayContexts), std::end(kItemDisplayContexts));
            value = [](const Query& q) { return std::optional<std::string>(kItemDisplayContexts[std::size_t(q.display)]); };
        } else if (is("local_time")) {
            const auto time = std::make_shared<LocalTime>(codec::at(j, "pattern").string(), string(j, "locale").value_or(""), string(j, "time_zone"));
            value = [time](const Query& q) { return q.context(), std::optional(time->text()); };
        } else if (is("context_entity_type")) {
            ids = true;
            value = [](const Query& q) { return q.context().living ? std::optional(q.context().entityType) : std::nullopt; };
        } else if (is("context_dimension")) {
            ids = true;
            value = [](const Query& q) { return q.context().level ? std::optional(q.context().dimension) : std::nullopt; };
        } else {
            throw JsonError("모르는 고르기: " + property);
        }
        std::unordered_map<std::string, std::size_t> chosen;
        for (std::size_t i = 0; i < cases.size(); i++) {
            const Json& when = codec::at(cases[i], "when");
            const auto add = [&](const Json& w) {
                std::string name = ids ? codec::id(w) : w.string();
                if (!names.empty() && std::none_of(names.begin(), names.end(), [&](const char* n) { return name == n; })) throw JsonError("틀린 when: " + name);
                if (!chosen.emplace(std::move(name), i).second) throw JsonError("when 이 겹침");
            };
            if (!when.is(Json::Type::Array)) add(when);
            else if (when.items().empty()) throw JsonError("when 이 빔");
            else
                for (const Json& w : when.items()) add(w);
        }
        return [value, chosen, nodes, otherwise](const Query& q) {
            const auto v = value(q);
            const auto it = v ? chosen.find(*v) : chosen.end();
            (it == chosen.end() ? otherwise : nodes[it->second])(q);
        };
    }

    Tint tint(const Json& j) const {
        const std::string type = codec::id(codec::at(j, "type"));
        const auto opaque = [](int c) { return std::uint32_t(c) | 0xFF000000u; };
        if (type == "minecraft:constant") return [c = opaque(rgb(codec::at(j, "value")))](const Query&) { return c; };
        if (type == "minecraft:grass") {
            const float temperature = codec::at(j, "temperature").f32(), downfall = codec::at(j, "downfall").f32();
            if (!(temperature >= 0 && temperature <= 1 && downfall >= 0 && downfall <= 1)) throw JsonError("0~1 이어야 함");
            const double rain = double(downfall) * double(temperature);
            const std::size_t at = std::size_t(int((1.0 - rain) * 255.0) << 8 | int((1.0 - double(temperature)) * 255.0));
            return [c = std::uint32_t(at < grass.size() ? grass[at] : -65281)](const Query&) { return c; };
        }
        const int i = type == "minecraft:custom_model_data" ? index(j) : 0, otherwise = rgb(codec::at(j, "default"));
        if (type == "minecraft:custom_model_data")
            return [=](const Query& q) {
                const auto v = customData(q.stack, "colors", i);
                return opaque(v ? v->i32() : otherwise);
            };
        if (type == "minecraft:dye")
            return [=](const Query& q) {
                const Nbt* c = q.stack.component("minecraft:dyed_color");
                return c ? opaque(c->i32()) : std::uint32_t(otherwise);
            };
        if (type == "minecraft:firework")
            return [=](const Query& q) {
                const Nbt* explosion = q.stack.component("minecraft:firework_explosion");
                const std::vector<Nbt> colors = elements(explosion ? explosion->find("colors") : nullptr);
                if (colors.empty()) return std::uint32_t(otherwise);
                if (colors.size() == 1) return opaque(colors[0].i32());
                std::uint32_t out = 0xFF;
                for (const int shift : {16, 8, 0}) {
                    int total = 0;
                    for (const Nbt& c : colors) total += c.i32() >> shift & 0xFF;
                    out = out << 8 | std::uint32_t(total / int(colors.size()));
                }
                return out;
            };
        if (type == "minecraft:potion")
            return [=](const Query& q) {
                const Nbt* contents = q.stack.component("minecraft:potion_contents");
                if (!contents) return opaque(otherwise);
                if (const Nbt* custom = contents->find("custom_color")) return opaque(custom->i32());
                int total = 0, sum[3] = {};
                for (const Nbt& e : potionEffects(*contents)) {
                    if (e.i32("show_particles", 1) == 0) continue;
                    const std::string id = fullId(e.string("id"));
                    const auto* c = std::find_if(std::begin(gen::kEffectColors), std::end(gen::kEffectColors), [&](const auto& k) { return id == k.effect; });
                    const int color = c == std::end(gen::kEffectColors) ? 0 : c->color, weight = (e.i32("amplifier") & 0xFF) + 1;
                    for (int k = 0; k < 3; k++) sum[k] += weight * (color >> (16 - k * 8) & 0xFF);
                    total += weight;
                }
                if (total == 0) return opaque(otherwise);
                return opaque(sum[0] / total << 16 | sum[1] / total << 8 | sum[2] / total);
            };
        if (type == "minecraft:team") return [=](const Query& q) { return opaque(q.context().living && q.context().teamColor ? *q.context().teamColor : otherwise); };
        throw JsonError("모르는 색: " + type);
    }
};

ItemModels::ItemModels(const Resources& resources, const Models& models, const Registries& registries, const KeyBinds* keys)
    : impl(std::make_unique<Impl>(resources, models, registries, keys)) {}
ItemModels::~ItemModels() = default;

bool ItemModels::inputChanged() const {
    for (auto [id, value] : impl->watched) if (impl->down(id) != value) {
        impl->watched.clear();
        return true;
    }
    return false;
}

void ItemModels::resolve(const ItemStack& stack, ItemDisplayContext display, const ItemContext& context, ItemRender& out) const {
    out.layers.clear();
    out.context = ItemDisplayContext::None;
    out.animated = out.oversizedInGui = out.contextual = false;
    if (stack.empty() || stack.item == "minecraft:air") return;
    hasWorld = context.level;
    out.context = display;
    impl->append({stack, display, context, out});
}

const ItemModels::Properties& ItemModels::properties(const ItemStack& stack) const {
    static const Properties kDefault;
    const Impl::Entry* e = impl->find(stack.component(kItemModel));
    return e ? e->properties : kDefault;
}

}  // namespace mc
