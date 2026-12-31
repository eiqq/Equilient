#include "container_screen.h"
#include "version.h"
#include "log.h"
#include "gen/packet_ids.h"
#include "item_tooltip.h"
#include "widgets.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <numeric>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace mc {
namespace {

int stackLimit(const ItemStack& s) {
    auto* n = s.component("minecraft:max_stack_size");
    return n ? std::max(1, n->i32()) : 1;
}

bool sameTag(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.fields.size() != b.fields.size() || a.list.size() != b.list.size()) return false;
    for (const auto& [key, value] : a.fields) {
        auto* other = b.find(key);
        if (!other || !sameTag(value, *other)) return false;
    }
    return std::equal(a.list.begin(), a.list.end(), b.list.begin(), sameTag);
}

bool sameStack(const ItemStack& a, const ItemStack& b) {
    if (a.empty() || b.empty()) return a.empty() == b.empty();
    if (a.item != b.item || a.components.size() != b.components.size()) return false;
    return std::equal(a.components.begin(), a.components.end(), b.components.begin(), [](const auto& x, const auto& y) {
        return x.first == y.first && sameTag(x.second, y.second);
    });
}

// NBT는 글자 수 대신 수정 UTF-8의 바이트 수를 쓴다.
void writeString(Writer& out, const std::string& text) {
    Writer w;
    for (char16_t c : utf16(text)) {
        if (c > 0 && c <= 127) w.u8(c);
        else {
            if (c <= 2047) w.u8(192 | (c >> 6));
            else w.u8(224 | (c >> 12)).u8(128 | ((c >> 6) & 63));
            w.u8(128 | (c & 63));
        }
    }
    if (w.data.size() > 65535) throw ProtocolError("NBT 글자가 너무 김");
    out.u16(int(w.data.size()));
    if (!w.data.empty()) out.raw(w.data.data(), w.data.size());
}

void tagBody(Writer& w, const Nbt& n) {
    switch (n.type) {
        case Nbt::Byte: w.u8(n.i32()); break;
        case Nbt::Short: w.u16(n.i32()); break;
        case Nbt::Int: w.i32(n.i32()); break;
        case Nbt::Long: w.i64(n.integer); break;
        case Nbt::Float: w.f32(float(n.real)); break;
        case Nbt::Double: w.f64(n.real); break;
        case Nbt::String: writeString(w, n.text); break;
        case Nbt::Compound:
            for (auto& [key, value] : n.fields) {
                writeString(w.u8(value.type), key);
                tagBody(w, value);
            }
            w.u8(0);
            break;
        case Nbt::List: {
            auto kind = n.list.empty() ? Nbt::End : n.list.front().type;
            for (auto& e : n.list) if (kind != e.type) kind = Nbt::Compound;
            w.u8(kind).i32(int(n.list.size()));
            for (auto& e : n.list) {
                const bool wrap = e.type != kind || (kind == Nbt::Compound && e.fields.size() == 1 && e.fields.front().first.empty());
                if (wrap) w.u8(e.type).u16(0);
                tagBody(w, e);
                if (wrap) w.u8(0);
            }
            break;
        }
        case Nbt::ByteArray: case Nbt::IntArray: case Nbt::LongArray:
            w.i32(int(n.numbers.size()));
            for (auto v : n.numbers) {
                if (n.type == Nbt::ByteArray) w.u8(int(v));
                else if (n.type == Nbt::IntArray) w.i32(int(v));
                else w.i64(v);
            }
            break;
        case Nbt::End: break;
    }
}

// 크리에이티브는 CONTAINER_CLICK의 해시가 아니라 변경 성분의 길이와 원본을 보낸다.
struct CreativeWriter {
    const Registries& reg;
    int index(const std::string& name, const std::string& value) const {
        int id = reg.id(name, value);
        if (id < 0) throw ProtocolError("등록되지 않은 항목 " + value);
        return id;
    }
    static int named(std::string_view table, const std::string& value) {
        // 열대어는 무늬와 몸 모양을 서로 다른 바이트에 담는다.
        for (int i = 0; i < 256; ++i) {
            int id = table == "TropicalFish.Pattern" ? (i / 2) * 256 + (i & 1) : i;
            if (wire::enumName(table, id) == value) return id;
        }
        throw ProtocolError("알 수 없는 항목 " + value);
    }
    static const Nbt& field(const Nbt& n, const char* key) {
        static const Nbt empty;
        auto* v = n.find(key);
        return v ? *v : empty;
    }
    static void tag(Writer& w, const Nbt& n) { tagBody(w.u8(n.type), n); }
    static void explosion(Writer& w, const Nbt& n) {
        w.varint(named("FireworkExplosion.Shape", n.string("shape", "small_ball")));
        for (auto key : {"colors", "fade_colors"}) {
            auto& a = field(n, key);
            w.varint(int(a.list.size() + a.numbers.size()));
            for (auto& e : a.list) w.i32(e.i32());
            for (auto v : a.numbers) w.i32(int(v));
        }
        w.boolean(n.i32("has_trail") != 0).boolean(n.i32("has_twinkle") != 0);
    }
    void effect(Writer& w, const Nbt& n) const {
        bool particles = n.i32("show_particles", 1) != 0;
        w.varint(n.i32("amplifier") & 255).varint(n.i32("duration")).boolean(n.i32("ambient") != 0);
        w.boolean(particles).boolean(n.i32("show_icon", int(particles)) != 0);
        auto* child = n.find("hidden_effect");
        w.boolean(child != nullptr);
        if (child) effect(w, *child);
    }
    static void optionalId(Writer& w, const Nbt* n) {
        w.boolean(n != nullptr);
        if (n) w.utf(fullId(n->text));
    }
    static void optionalFloat(Writer& w, const Nbt* n) {
        w.boolean(n != nullptr);
        if (n) w.f32(float(n->number()));
    }
    void holders(Writer& w, const std::string& registry, const Nbt& n) const {
        if (n.type != Nbt::String) {
            w.varint(int(n.list.size()) + 1);
            for (auto& e : n.list) w.varint(index(registry,e.text));
        } else if (!n.text.empty() && n.text.front() == '#') w.varint(0).utf(fullId(n.text.substr(1)));
        else w.varint(2).varint(index(registry,n.text));
    }
    void sound(Writer& w, const Nbt& n, const char* fallback = "") const {
        if constexpr (MC >= 260400) if (*fallback) {  // 기본값이 있던 소리는 26.4 부터 Optional 이다
            w.boolean(bool(n));
            if (!n) return;
        }
        if (n.type == Nbt::Compound) {
            w.varint(0).utf(fullId(n.string("sound_id")));
            optionalFloat(w, n.find("range"));
        } else w.varint(index("minecraft:sound_event",n ? n.text : fallback) + 1);
    }
    void holder(Writer& w, const std::string& registry, const Nbt& n) const {
        if (n.type == Nbt::String) { w.varint(index(registry,n.text) + 1); return; }
        w.varint(0);
        if (registry == "minecraft:trim_material") tag(w.utf(fullId(n.string("palette_id"))),field(n,"description"));
        else if (registry == "minecraft:trim_pattern") {
            tag(w.utf(fullId(n.string("asset_id"))),field(n,"description"));
            w.boolean(n.i32("decal") != 0);
        } else if (registry == "minecraft:banner_pattern") w.utf(fullId(n.string("asset_id"))).utf(n.string("translation_key"));
        else if (registry == "minecraft:painting_variant") {
            w.varint(n.i32("width")).varint(n.i32("height")).utf(fullId(n.string("asset_id")));
            for (auto key : {"title","author"}) {
                w.boolean(n.find(key) != nullptr);
                if (auto* v = n.find(key)) tag(w,*v);
            }
        } else if (registry == "minecraft:instrument") {
            sound(w,field(n,"sound_event"));
            w.f32(float(n.number("use_duration"))).f32(float(n.number("range"))).varint(n.i32("durability_damage"));
            tag(w,field(n,"description"));
        } else if (registry == "minecraft:jukebox_song") {
            sound(w,field(n,"sound_event"));
            tag(w,field(n,"description"));
            w.f32(float(n.number("length_in_seconds"))).varint(n.i32("comparator_output"));
        }
    }
    void consumeEffects(Writer& w, const Nbt& list) const {
        w.varint(int(list.list.size()));
        for (auto& entry : list.list) {
            auto type = fullId(entry.string("type"));
            w.varint(index("minecraft:consume_effect_type",type));
            auto& effects = field(entry,"effects");
            if (type == "minecraft:apply_effects") {
                w.varint(int(effects.list.size()));
                for (auto& e : effects.list) effect(w.varint(index("minecraft:mob_effect",e.string("id"))),e);
                w.f32(float(entry.number("probability",1)));
            } else if (type == "minecraft:remove_effects") holders(w,"minecraft:mob_effect",effects);
            else if (type == "minecraft:teleport_randomly")
                w.f32(float(entry.number("diameter",16))).boolean(entry.i32("directional_particles",1) != 0);
            else if (type == "minecraft:play_sound") sound(w,field(entry,"sound"));
        }
    }
    void predicate(Writer& w, const Nbt& n) const {
        w.boolean(n.find("blocks") != nullptr);
        if (auto* blocks = n.find("blocks")) holders(w,"minecraft:block",*blocks);
        w.boolean(n.find("state") != nullptr);
        if (auto* state = n.find("state")) {
            w.varint(int(state->fields.size()));
            for (auto& [name, value] : state->fields) {
                w.utf(name).boolean(value.type == Nbt::String);
                if (value.type == Nbt::String) w.utf(value.text);
                else for (auto key : {"min","max"}) {
                    w.boolean(value.find(key) != nullptr);
                    if (auto* v = value.find(key)) w.utf(v->text);
                }
            }
        }
        w.boolean(n.find("nbt") != nullptr);
        if (auto* value = n.find("nbt")) tag(w,parseSnbt(value->text));
        auto& exact = field(n,"components").fields;
        w.varint(int(exact.size()));
        for (auto& [name, value] : exact) {
            w.varint(index("minecraft:data_component_type",name));
            component(w,std::string_view(name).substr(name.find(':') + 1),value);
        }
        auto& partial = field(n,"predicates").fields;
        w.varint(int(partial.size()));
        for (auto& [name, value] : partial) {
            int id = reg.id("minecraft:data_component_predicate_type",name);
            w.boolean(id >= 0).varint(id >= 0 ? id : index("minecraft:data_component_type",name));
            tag(w,value);
        }
    }
    void other(Writer& w, std::string_view key, const Nbt& n) const {
        if (key == "attribute_modifiers") {
            w.varint(int(n.list.size()));
            for (auto& e : n.list) {
                w.varint(index("minecraft:attribute",e.string("type"))).utf(fullId(e.string("id"))).f64(e.number("amount"));
                w.varint(named("AttributeModifier.Operation",e.string("operation"))).varint(named("EquipmentSlotGroup",e.string("slot","any")));
                auto& display = field(e,"display");
                auto type = display.string("type","default");
                w.varint(named("ItemAttributeModifiers.Display.Type",type));
                if (type == "override") tag(w,field(display,"value"));
            }
        } else if (key == "can_place_on" || key == "can_break") {
            if (n.type == Nbt::List) {
                w.varint(int(n.list.size()));
                for (auto& e : n.list) predicate(w,e);
            } else predicate(w.varint(1),n);
        } else if (key == "use_effects") {
            w.boolean(n.i32("can_sprint") != 0).boolean(n.i32("interact_vibrations",1) != 0).f32(float(n.number("speed_multiplier",.2)));
        } else if (key == "food") w.varint(n.i32("nutrition")).f32(float(n.number("saturation"))).boolean(n.i32("can_always_eat") != 0);
        else if (key == "consumable") {
            w.f32(float(n.number("consume_seconds",1.6))).varint(named("ItemUseAnimation",n.string("animation","eat")));
            sound(w,field(n,"sound"),"minecraft:entity.generic.eat");
            consumeEffects(w.boolean(n.i32("has_consume_particles",1) != 0),field(n,"on_consume_effects"));
        } else if (key == "use_cooldown") optionalId(w.f32(float(n.number("seconds"))),n.find("cooldown_group"));
        else if (key == "damage_resistant") holders(w,"minecraft:damage_type",field(n,"types"));
        else if (key == "death_protection") consumeEffects(w,field(n,"death_effects"));
        else if (key == "repairable") holders(w,"minecraft:item",field(n,"items"));
        else if (key == "break_sound") sound(w,n);
        else if (key == "tool") {
            auto& rules = field(n,"rules").list;
            w.varint(int(rules.size()));
            for (auto& e : rules) {
                holders(w,"minecraft:block",field(e,"blocks"));
                optionalFloat(w,e.find("speed"));
                w.boolean(e.find("correct_for_drops") != nullptr);
                if (auto* v = e.find("correct_for_drops")) w.boolean(v->i32() != 0);
            }
            w.f32(float(n.number("default_mining_speed",1))).varint(n.i32("damage_per_block",1)).boolean(n.i32("can_destroy_blocks_in_creative",1) != 0);
        } else if (key == "weapon") w.varint(n.i32("item_damage_per_attack",1)).f32(float(n.number("disable_blocking_for_seconds")));
        else if (key == "attack_range") {
            w.f32(float(n.number("min_reach"))).f32(float(n.number("max_reach",3)));
            w.f32(float(n.number("min_creative_reach"))).f32(float(n.number("max_creative_reach",5)));
            w.f32(float(n.number("hitbox_margin",.3))).f32(float(n.number("mob_factor",1)));
        } else if (key == "equippable") {
            w.varint(named("EquipmentSlot",n.string("slot")));
            sound(w,field(n,"equip_sound"),"minecraft:item.armor.equip_generic");
            optionalId(w,n.find("asset_id"));
            optionalId(w,n.find("camera_overlay"));
            w.boolean(n.find("allowed_entities") != nullptr);
            if (auto* v = n.find("allowed_entities")) holders(w,"minecraft:entity_type",*v);
            for (auto k : {"dispensable","swappable","damage_on_hurt"}) w.boolean(n.i32(k,1) != 0);
            w.boolean(n.i32("equip_on_interact") != 0).boolean(n.i32("can_be_sheared") != 0);
            sound(w,field(n,"shearing_sound"),"minecraft:item.shears.snip");
        } else if (key == "piercing_weapon" || key == "kinetic_weapon") {
            if (key == "piercing_weapon") w.boolean(n.i32("deals_knockback",1) != 0).boolean(n.i32("dismounts") != 0);
            else {
                w.varint(n.i32("contact_cooldown_ticks",10)).varint(n.i32("delay_ticks"));
                for (auto k : {"dismount_conditions","knockback_conditions","damage_conditions"}) {
                    w.boolean(n.find(k) != nullptr);
                    if (auto* c = n.find(k)) w.varint(c->i32("max_duration_ticks")).f32(float(c->number("min_speed"))).f32(float(c->number("min_relative_speed")));
                }
                w.f32(float(n.number("forward_movement"))).f32(float(n.number("damage_multiplier",1)));
            }
            for (auto k : {"sound","hit_sound"}) {
                w.boolean(n.find(k) != nullptr);
                if (auto* s = n.find(k)) sound(w,*s);
            }
        } else if (key == "blocks_attacks") {
            w.f32(float(n.number("block_delay_seconds"))).f32(float(n.number("disable_cooldown_scale",1)));
            auto& list = field(n,"damage_reductions");
            if (list) {
                w.varint(int(list.list.size()));
                for (auto& e : list.list) {
                    w.f32(float(e.number("horizontal_blocking_angle",90))).boolean(e.find("type") != nullptr);
                    if (auto* type = e.find("type")) holders(w,"minecraft:damage_type",*type);
                    w.f32(float(e.number("base"))).f32(float(e.number("factor")));
                }
            } else w.varint(1).f32(90).boolean(false).f32(0).f32(1);
            auto& damage = field(n,"item_damage");
            w.f32(float(damage.number("threshold",1))).f32(float(damage.number("base"))).f32(float(damage.number("factor",1)));
            w.boolean(n.find("bypassed_by") != nullptr);
            if (auto* v = n.find("bypassed_by")) holders(w,"minecraft:damage_type",*v);
            for (auto k : {"block_sound","disabled_sound"}) {
                w.boolean(n.find(k) != nullptr);
                if (auto* v = n.find(k)) sound(w,*v);
            }
        } else if (key == "mob_visibility") {
            holders(w,"minecraft:entity_type",field(n,"targeting_entity_types"));
            w.f32(float(n.number("visibility")));
        } else if (key == "compostable" || key == "cooking_fuel" || key == "brewing_fuel") {
            auto& count = field(n,key == "compostable" ? "layers" : key == "cooking_fuel" ? "burn_time" : "uses");
            w.boolean(count.isNumber());
            if (count.isNumber()) w.i32(count.i32()); else w.utf(fullId(count.text));
            if (key == "cooking_fuel") {
                auto& speed = field(n,"speed_multiplier");
                w.boolean(speed.isNumber());
                if (speed.isNumber()) w.f32(float(speed.number())); else w.utf(fullId(speed.text));
            }
        } else if (key == "enchantable") w.varint(n.i32("value"));
        else if (key == "villager_food") w.varint(n.i32("nutrition"));
        else if (key == "attack_animation" || key == "interact_animation")
            w.varint(named("SwingAnimationType",n.string("type","whack"))).varint(n.i32("duration",6));
        else if (key == "writable_book_content" || key == "written_book_content") {
            bool written = key == "written_book_content";
            auto filtered = [&](const Nbt& s, bool componentText) {
                auto write = [&](const Nbt& v){ if (componentText) tag(w,v); else w.utf(v.text); };
                write(s.find("raw") ? field(s,"raw") : s);
                w.boolean(s.find("filtered") != nullptr);
                if (auto* v = s.find("filtered")) write(*v);
            };
            if (written) {
                filtered(field(n,"title"),false);
                w.utf(n.string("author")).varint(n.i32("generation"));
            }
            auto& pages = field(n,"pages").list;
            w.varint(int(pages.size()));
            for (auto& page : pages) filtered(page,written);
            if (written) w.boolean(n.i32("resolved") != 0);
        } else if (key == "profile") {
            auto* id = n.find("id");
            auto* name = n.find("name");
            auto uuid = [&] {
                if (id->numbers.size() != 4) throw ProtocolError("프로필 UUID 길이 오류");
                for (auto v : id->numbers) w.i32(int(v));
            };
            w.boolean(id && name);
            if (id && name) {
                uuid();
                w.utf(name->text);
            } else {
                w.boolean(name != nullptr);
                if (name) w.utf(name->text);
                w.boolean(id != nullptr);
                if (id) uuid();
            }
            auto& properties = field(n,"properties").list;
            w.varint(int(properties.size()));
            for (auto& p : properties) {
                w.utf(p.string("name")).utf(p.string("value")).boolean(p.find("signature") != nullptr);
                if (auto* sig = p.find("signature")) w.utf(sig->text);
            }
            for (auto k : {"texture","cape","elytra"}) optionalId(w,n.find(k));
            w.boolean(n.find("model") != nullptr);
            if (auto* model = n.find("model")) w.boolean(model->text == "slim");
        } else if (key == "lodestone_tracker") {
            w.boolean(n.find("target") != nullptr);
            if (auto* t = n.find("target")) {
                auto& pos = field(*t,"pos").numbers;
                if (pos.size() != 3) throw ProtocolError("자석석 위치 오류");
                auto value = (std::uint64_t(pos[0] & 0x3ffffff) << 38) | (std::uint64_t(pos[2] & 0x3ffffff) << 12) | (pos[1] & 4095);
                w.utf(fullId(t->string("dimension"))).i64(std::int64_t(value));
            }
            w.boolean(n.i32("tracked",1) != 0);
        } else if (key == "pot_decorations") {
            for (auto k : {"back","left","right","front"}) {
                w.boolean(n.find(k) != nullptr);
                if (auto* v = n.find(k)) stack(w,itemFromNbt(*v),false);
            }
        } else if (key == "use_remainder" || key == "sulfur_cube_content") stack(w,itemFromNbt(n),false);
        else if (key == "bees") {
            w.varint(int(n.list.size()));
            for (auto& bee : n.list) {
                component(w,"entity_data",field(bee,"entity_data"));
                w.varint(bee.i32("ticks_in_hive")).varint(bee.i32("min_ticks_in_hive"));
            }
        } else if (key == "sign_text_front" || key == "sign_text_back") {
            for (auto k : {"messages","filtered_messages"}) {
                auto& messages = field(n,k);
                if (k == std::string_view("filtered_messages")) {
                    w.boolean(bool(messages));
                    if (!messages) continue;
                }
                if (messages.list.size() != 4) throw ProtocolError("표지판 줄 수 오류");
                for (auto& line : messages.list) tag(w,line);
            }
            w.varint(named("DyeColor",n.string("color","black"))).boolean(n.i32("has_glowing_text") != 0);
        } else if (key == "provides_banner_patterns") holders(w,"minecraft:banner_pattern",n);
        else if (key == "provides_trim_material") holder(w,"minecraft:trim_material",n);
        else if (key == "provides_pottery_pattern") w.varint(index("minecraft:decorated_pot_pattern",n.text));
        else if (key == "damage_type" || key == "block_transformer") w.varint(index(fullId(key),n.text));
        else if (key == "map_post_processing") w.varint(named("MapPostProcessing",n.text));
        else if (key == "intangible_projectile") tag(w,n);
        else {
            static const std::pair<std::string_view,std::string_view> names[] = {
                {"fox/variant","Fox.Variant"},{"salmon/size","Salmon.Variant"},{"parrot/variant","Parrot.Variant"},
                {"tropical_fish/pattern","TropicalFish.Pattern"},{"mooshroom/variant","MushroomCow.Variant"},
                {"rabbit/variant","Rabbit.Variant"},{"horse/variant","Variant"},{"llama/variant","Llama.Variant"},
                {"axolotl/variant","Axolotl.Variant"}
            };
            for (auto& [k,table] : names) if (k == key) { w.varint(named(table,n.text)); return; }
            auto slash = key.find('/');
            if (slash == std::string_view::npos) throw ProtocolError("보내기 코덱이 없는 구성요소 " + std::string(key));
            auto prop = key.substr(slash + 1);
            if (prop == "color" || prop == "collar" || prop == "base_color" || prop == "pattern_color") w.varint(named("DyeColor",n.text));
            else {
                auto registry = key == "villager/variant" ? "villager_type" : std::string(key.substr(0,slash)) + "_" + std::string(prop);
                w.varint(index(fullId(registry),n.text));
            }
        }
    }
    void component(Writer& w, std::string_view key, const Nbt& n) const {
        if (key == "stored_enchantments" || key == "enchantments") {
            w.varint(int(n.fields.size()));
            for (auto& [name, value] : n.fields) w.varint(index("minecraft:enchantment", name)).varint(value.i32());
        } else if (key == "potion_contents") {
            auto* potion = n.type == Nbt::String ? &n : n.find("potion");
            w.boolean(potion != nullptr);
            if (potion) w.varint(index("minecraft:potion", potion->text));
            w.boolean(n.find("custom_color") != nullptr);
            if (n.find("custom_color")) w.i32(n.i32("custom_color"));
            auto& list = field(n, "custom_effects").list;
            w.varint(int(list.size()));
            for (auto& e : list) effect(w.varint(index("minecraft:mob_effect", e.string("id"))), e);
            w.boolean(n.find("custom_name") != nullptr);
            if (n.find("custom_name")) w.utf(n.string("custom_name"));
        } else if (key == "suspicious_stew_effects") {
            w.varint(int(n.list.size()));
            for (auto& e : n.list) w.varint(index("minecraft:mob_effect", e.string("id"))).varint(e.i32("duration", 160));
        } else if (key == "fireworks") {
            auto& list = field(n, "explosions").list;
            w.varint(n.i32("flight_duration") & 255).varint(int(list.size()));
            for (auto& e : list) explosion(w, e);
        } else if (key == "firework_explosion") explosion(w, n);
        else if (key == "painting/variant") holder(w,"minecraft:painting_variant",n);
        else if (key == "instrument") holder(w,"minecraft:instrument",n);
        else if (key == "jukebox_playable") holder(w,"minecraft:jukebox_song",n);
        else if (key == "block_state") {
            w.varint(int(n.fields.size()));
            for (auto& [name, value] : n.fields) w.utf(name).utf(value.text);
        } else if (key == "repair_cost" || key == "damage" || key == "max_damage" || key == "max_stack_size" ||
                   key == "map_id" || key == "ominous_bottle_amplifier" || key == "additional_trade_cost") w.varint(n.i32());
        else if (key == "enchantment_glint_override") w.boolean(n.i32() != 0);
        else if (key == "dyed_color") w.i32(n.i32());
        else if (key == "minimum_attack_charge" || key == "potion_duration_scale") w.f32(float(n.number()));
        else if (key == "item_name" || key == "custom_name" || key == "custom_data" || key == "bucket_entity_data" ||
                 key == "map_decorations" || key == "debug_stick_state" || key == "recipes" || key == "lock" || key == "container_loot" || key == "dispense_behavior") tag(w, n);
        else if (key == "lore") {
            w.varint(int(n.list.size()));
            for (auto& e : n.list) tag(w, e);
        } else if (key == "item_model" || key == "tooltip_style" || key == "note_block_sound") w.utf(fullId(n.text));
        else if (key == "rarity") w.varint(named("Rarity", n.text));
        else if (key == "dye" || key == "base_color") w.varint(named("DyeColor", n.text));
        else if (key == "trim") {
            holder(w,"minecraft:trim_material",field(n,"material"));
            holder(w,"minecraft:trim_pattern",field(n,"pattern"));
        } else if (key == "custom_model_data") {
            for (std::string_view k : {"floats", "flags", "strings", "colors"}) {
                auto* group = n.find(k);
                w.varint(group ? int(group->list.size() + group->numbers.size()) : 0);
                if (group) {
                    for (auto& e : group->list) {
                        if (k == "floats") w.f32(float(e.number()));
                        else if (k == "strings") w.utf(e.text);
                        else if (k == "flags") w.boolean(e.i32() != 0);
                        else w.i32(e.i32());
                    }
                    for (auto v : group->numbers) {
                        if (k == "flags") w.boolean(v != 0);
                        else w.i32(int(v));
                    }
                }
            }
        } else if (key == "tooltip_display") {
            auto& list = field(n, "hidden_components").list;
            if constexpr (MC >= 260400) w.boolean(n.i32("split_lines",1) != 0);
            w.boolean(n.i32("hide_tooltip") != 0).varint(int(list.size()));
            for (auto& e : list) w.varint(index("minecraft:data_component_type", e.text));
        } else if (key == "bundle_contents" || key == "charged_projectiles") {
            w.varint(int(n.list.size()));
            for (auto& e : n.list) stack(w, itemFromNbt(e), false);
        } else if (key == "container") {
            std::array<const Nbt*, 256> items{};
            int end = 0;
            for (auto& e : n.list) {
                int slot = e.i32("slot");
                if (slot < 0 || slot >= int(items.size())) throw ProtocolError("범위를 벗어난 칸");
                items[slot] = e.find("item");
                end = std::max(end, slot + 1);
            }
            w.varint(end);
            for (int i = 0; i < end; ++i) {
                w.boolean(items[i] != nullptr);
                if (items[i]) stack(w, itemFromNbt(*items[i]), false);
            }
        } else if (key == "banner_patterns") {
            w.varint(int(n.list.size()));
            for (auto& e : n.list) {
                holder(w,"minecraft:banner_pattern",field(e,"pattern"));
                w.varint(named("DyeColor", e.string("color")));
            }
        } else if (key == "entity_data" || key == "block_entity_data") {
            w.varint(index(key == "entity_data" ? "minecraft:entity_type" : "minecraft:block_entity_type", n.string("id")));
            Nbt rest = n;
            rest.fields.erase(std::remove_if(rest.fields.begin(), rest.fields.end(), [](auto& kv) { return kv.first == "id"; }), rest.fields.end());
            tag(w, rest);
        } else if (key != "unbreakable" && key != "glider" && key != "waxed" && key != "creative_slot_lock") other(w,key,n);
    }
    void stack(Writer& w, const ItemStack& s, bool outer = true) const {
        if (s.empty()) { w.varint(0); return; }
        if (outer) w.varint(s.count);
        w.varint(index("minecraft:item", s.item));
        if (!outer) w.varint(s.count);
        auto& defaults = itemInfo(s.item).components;
        Writer added, removed;
        int plus = 0, minus = 0;
        for (const auto& [name, value] : s.components) {
            auto it = defaults.find(name);
            if (it != defaults.end() && sameTag(value, it->second)) continue;
            ++plus;
            added.varint(index("minecraft:data_component_type", name));
            Writer part;
            component(part, std::string_view(name).substr(name.find(':') + 1), value);
            if (outer) added.varint(int(part.data.size()));
            if (!part.data.empty()) added.raw(part.data.data(), part.data.size());
        }
        for (auto& pair : defaults) if (!s.component(pair.first)) {
            ++minus;
            removed.varint(index("minecraft:data_component_type", pair.first));
        }
        w.varint(plus).varint(minus);
        if (plus) w.raw(added.data.data(), added.data.size());
        if (minus) w.raw(removed.data.data(), removed.data.size());
    }
};

void sendSlot(ScreenHost& host, int slot, const ItemStack& stack) {
    if (!host.game.registries.features.vanilla) return;
    if (!host.send || (slot == -1 && (stack.empty() || !host.play.inventory.canDropCreative()))) return;
    Writer w;
    w.u16(slot);
    auto& encoder = containers::hooks(host).writeCreativeStack;
    if (encoder) encoder(w, stack, host.game.registries);
    else CreativeWriter{host.game.registries}.stack(w, stack);
    host.send(packets::play_out::SET_CREATIVE_MODE_SLOT, w);
    if (slot == -1) host.play.inventory.droppedCreative();
}

containers::Hooks& hotbarData(ScreenHost& host) {
    auto& h = containers::hooks(host);
    if (h.barsLoaded || h.hotbarFile.empty()) return h;
    h.barsLoaded = true;
    std::ifstream file(h.hotbarFile, std::ios::binary);
    if (!file) return h;
    try {
        Bytes data(std::istreambuf_iterator<char>{file}, {});
        Reader r(data);
        if (r.u8() != Nbt::Compound || r.u16() != 0) return h;
        auto tag = Nbt::read(r, Nbt::Compound);
        for (int i = 0; i < 9; ++i) {
            const auto* row = tag.find(std::to_string(i));
            if (!row || row->list.size() != 9) continue;
            for (int j = 0; j < 9; ++j) {
                auto& slot = row->list[j];
                h.hotbarTags[i][j] = slot, h.hotbars[i][j] = {};
                if (!slot.find("id")) continue;
                // 다른 서버에서만 등록된 항목은 불러올 수 없다.
                try {
                    auto stack = itemFromNbt(slot);
                    Writer check;
                    CreativeWriter{host.game.registries}.stack(check, stack);
                    h.hotbars[i][j] = std::move(stack);
                } catch (const ProtocolError&) {}
            }
        }
    } catch (const ProtocolError&) {}
    return h;
}

void saveBars(const containers::Hooks& h) {
    if (h.hotbarFile.empty()) return;
    Writer out;
    out.u8(Nbt::Compound).u16(0);
    for (int i = 0; i < 9; ++i) {
        writeString(out.u8(Nbt::List), std::to_string(i));
        out.u8(Nbt::Compound).i32(9);
        for (const Nbt& t : h.hotbarTags[i]) tagBody(out, t.type == Nbt::Compound ? t : Inventory::storedItem({}));
    }
    writeString(out.u8(Nbt::Int), "DataVersion"), out.i32(MC_DATA);  // 없으면 바닐라가 1.12 때의 것으로 알고 고쳐 읽는다
    out.u8(Nbt::End);
    auto temp = h.hotbarFile;
    temp += ".tmp";
    std::ofstream file(temp, std::ios::binary);
    file.write(reinterpret_cast<const char*>(out.data.data()), std::streamsize(out.data.size()));
    file.close();
    std::error_code ec;
    if (file) std::filesystem::rename(temp, h.hotbarFile, ec);
    if (!file || ec) throw ProtocolError("단축바 저장 실패");
}

enum class Category { Items, Search, Hotbar, Inventory };
struct Tab {
    Category type = Category::Items;
    Component title;
    ItemStack icon;
    std::string background, normal, selected;
    bool top = false, showTitle = true, scroll = true;
    int x = 0;
    std::vector<int> items;
    int y() const { return top ? -32 : 136; }
    bool clicked(double mx, double my) const { return mx >= x && mx <= x + 26 && my >= y() && my <= y() + 32; }
};

std::string lower(const std::string& value) {
    if (std::all_of(value.begin(), value.end(), [](char c) { return std::uint8_t(c) < 128 && (c < 'A' || c > 'Z'); })) return value;
    auto wide = utf16(value);
    for (auto& c : wide) c = lowerCase(c);
    return widgets::utf8(wide);
}

struct Query {
    std::string_view ns, text;
    bool split = false;
    explicit Query(std::string_view input) {
        auto trim = [](std::string_view s) {
            while (!s.empty() && s.front() <= ' ') s.remove_prefix(1);
            while (!s.empty() && s.back() <= ' ') s.remove_suffix(1);
            return s;
        };
        auto colon = input.find(':');
        split = colon != std::string_view::npos;
        if (split) ns = trim(input.substr(0, colon)), text = trim(input.substr(colon + 1));
        else text = input;
    }
    bool matches(std::string_view name, std::string_view lines = {}) const {
        const auto colon = name.find(':');
        if (split && name.substr(0, colon).find(ns) == std::string_view::npos) return false;
        return name.substr(colon + 1).find(text) != std::string_view::npos || (!lines.empty() && lines.find(text) != std::string_view::npos);
    }
};

// 탭과 검색에서 같은 아이템을 두 번 만들지 않는다.
struct Catalogue {
    struct Product {
        ItemStack stack;
        unsigned categories = 0;
        int itemId = -1;
        std::string text;
    };
    std::vector<Product> items;
    std::vector<Tab> tabs;
    std::vector<std::string> tags;
    std::unordered_map<std::string, std::vector<int>> byItem;
    int search = -1, op = -1;
    const Registries* registries;
    int epoch;
    const Language* language = nullptr;
    const Resources* source = nullptr;
    bool indexed = false;

    explicit Catalogue(ScreenHost& owner) : registries(&owner.game.registries), epoch(owner.game.registryEpoch) {
        std::ifstream in("data/creative_tabs.tsv");
        if (!in) throw std::runtime_error("data/creative_tabs.tsv 열기 실패");
        std::unordered_map<std::string, int> seen;
        for (std::string line; std::getline(in, line);) {
            if (line.empty()) continue;
            if (line[0] == '#') {
                tags.push_back(fullId(line.substr(line.size() > 1 && line[1] == '\t' ? 2 : 1)));
                continue;
            }
            if (line[0] == '@') {
                std::istringstream row(line);
                std::string cell;
                auto read = [&] { std::getline(row, cell, '\t'); return cell; };
                read();
                int index = int(tabs.size());
                auto& t = tabs.emplace_back();
                auto type = read();
                if (type == "SEARCH") search = index, t.type = Category::Search;
                if (type == "INVENTORY") t.type = Category::Inventory;
                if (type == "HOTBAR") t.type = Category::Hotbar;
                t.top = read() == "TOP";
                int column = std::stoi(read());
                t.x = column * 27 + (read() == "true" ? 7 : 0);
                t.showTitle = read() == "true";
                t.scroll = read() == "true";
                t.background = read();
                t.title = Component::translatable(read());
                t.icon = itemFromNbt(parseSnbt(read()));
                if (fullId(read()) == "minecraft:op_blocks") op = index;
                std::string prefix = t.top ? "container/creative_inventory/tab_top_" : "container/creative_inventory/tab_bottom_";
                t.selected = prefix + "selected_" + std::to_string(column + 1);
                t.normal = prefix + "unselected_" + std::to_string(column + 1);
                continue;
            }
            if (!registries->features.vanilla) continue;
            bool searchOnly = line.compare(0, 2, "S\t") == 0;
            if (searchOnly) line.erase(0, 2);
            auto [it, fresh] = seen.emplace(line, int(items.size()));
            if (fresh) {
                auto& entry = items.emplace_back();
                entry.stack = itemFromNbt(parseSnbt(line));
                entry.itemId = registries->id("minecraft:item", entry.stack.item);
                byItem[entry.stack.item].push_back(it->second);
            }
            if (!searchOnly) tabs.back().items.push_back(it->second);
            if (tabs.back().type == Category::Items) items[it->second].categories |= 1u << (tabs.size() - 1);
        }
        if (search < 0 || tabs.size() > 32) throw std::runtime_error("크리에이티브 탭 목록 오류");
        variants();
    }
    // 마법 부여와 그림은 서버가 준 항목·순서가 우선이다. 표에는 탭 안의 삽입 위치가 있다.
    void variants() {
        auto replace = [&](const std::string& item, const std::string& key, bool operators, auto make) {
            auto& variantsOf = byItem[item];
            std::vector<bool> old(items.size());
            std::vector<int> available, all, displayed;
            unsigned mask = 0;
            for (int id : variantsOf) {
                auto& p = items[id];
                if (!p.stack.component(key) || operators != (op >= 0 && (p.categories & (1u << op)) != 0)) continue;
                mask |= p.categories;
                old[id] = true;
                available.push_back(id);
                p = {};
            }
            if (!mask) return;
            const int itemId = registries->id("minecraft:item",item);
            make([&](Nbt value, bool parent = true) {
                int id;
                if (available.empty()) {
                    id = int(items.size());
                    items.emplace_back();
                    variantsOf.push_back(id);
                } else {
                    id = available.back();
                    available.pop_back();
                }
                auto& p = items[id];
                p.stack = newItemStack(item);
                p.stack.components[key] = std::move(value);
                p.itemId = itemId;
                p.categories = mask;
                all.push_back(id);
                if (parent) displayed.push_back(id);
            });
            for (auto& t : tabs) {
                auto it = std::find_if(t.items.begin(), t.items.end(), [&](int id) { return old[id]; });
                if (it == t.items.end()) continue;
                auto& to = t.type == Category::Search ? all : displayed;
                auto offset = it - t.items.begin();
                t.items.erase(std::remove_if(it, t.items.end(), [&](int id) { return old[id]; }), t.items.end());
                t.items.insert(t.items.begin() + offset, to.begin(), to.end());
            }
        };
        const std::string ench = "minecraft:enchantment";
        const std::string paint = "minecraft:painting_variant";
        const std::string horns = "minecraft:instrument";
        if (registries->size(ench)) replace("minecraft:enchanted_book", "minecraft:stored_enchantments", false, [&](auto add) {
            for (int i = 0; i < registries->size(ench); ++i) {
                auto* data = registries->value(ench, i);
                int max = data ? std::clamp(data->i32("max_level",1), 1, 255) : 1;
                for (int level = 1; level <= max; ++level) {
                    Nbt map, n;
                    map.type = Nbt::Compound;
                    n.type = Nbt::Int;
                    n.integer = level;
                    map.fields.emplace_back(registries->name(ench,i), std::move(n));
                    add(std::move(map), level == max);
                }
            }
        });
        if (auto* placeable = registries->tag(paint,"placeable")) {
            std::vector<int> ordered;
            for (int i = 0; i < registries->size(paint); ++i) if (registries->value(paint,i)) ordered.push_back(i);
            auto size = [&](int i) {
                auto& p = *registries->value(paint, i);
                return std::make_pair(p.i32("width") * p.i32("height"), p.i32("width"));
            };
            std::stable_sort(ordered.begin(),ordered.end(),[&](int a,int b){return size(a)<size(b);});
            for (bool operators : {false,true}) replace("minecraft:painting","minecraft:painting/variant",operators,[&](auto add) {
                for (int id : ordered) if (operators == (placeable->count(id) == 0)) {
                    Nbt variant;
                    variant.type = Nbt::String;
                    variant.text = registries->name(paint,id);
                    add(std::move(variant));
                }
            });
        }
        if (auto* tag = registries->tag(horns,"goat_horns")) {
            // Registries는 태그를 집합으로 저장하므로 기존 염소 뿔 순서를 보존한다.
            auto remaining = *tag;
            std::vector<int> ordered;
            for (int id : byItem["minecraft:goat_horn"]) {
                auto* n = items[id].stack.component("minecraft:instrument");
                int i = n ? registries->id(horns,n->text) : -1;
                if (remaining.erase(i)) ordered.push_back(i);
            }
            ordered.insert(ordered.end(),remaining.begin(),remaining.end());
            replace("minecraft:goat_horn",horns,false,[&](auto add) {
                for (int id : ordered) {
                    Nbt instrument;
                    instrument.type = Nbt::String;
                    instrument.text = registries->name(horns,id);
                    add(std::move(instrument));
                }
            });
        }
    }
    void index(const Language* lang, const Resources* resources) {
        if (language == lang && source == resources && indexed) return;
        language = lang;
        source = resources;
        indexed = true;
        static const Language fallback;
        for (auto i : tabs[search].items) {
            auto& p = items[i];
            p.text.clear();
            for (auto& line : itemTooltip(p.stack, false, registries, true)) {
                std::u16string text;
                for (auto& part : flatten(line, lang ? *lang : fallback)) text += part.text;
                auto begin = text.find_first_not_of(u" \r\n\t");
                if (begin == std::u16string::npos) continue;
                std::u16string plain;
                for (auto j = begin, end = text.find_last_not_of(u" \r\n\t"); j <= end; ++j) {
                    if (text[j] == u'§' && j < end) ++j;
                    else plain.push_back(text[j]);
                }
                p.text += lower(widgets::utf8(plain));
                p.text.push_back('\n');
            }
        }
    }
    unsigned categories(const ItemStack& stack) const {
        auto found = byItem.find(stack.item);
        if (found != byItem.end()) for (int i : found->second) if (sameStack(stack, items[i].stack)) return items[i].categories;
        return 0;
    }
};

std::shared_ptr<Catalogue> catalogue(ScreenHost& host) {
    static thread_local std::shared_ptr<Catalogue> loaded;
    if (!loaded || loaded->registries != &host.game.registries || loaded->epoch != host.game.registryEpoch)
        loaded = std::make_shared<Catalogue>(host);
    return loaded;
}

thread_local int lastTab = 0;
class Creative final : public Screen {
    Inventory& inv;
    std::shared_ptr<Catalogue> book;
    EditBox box;
    int left = 0, top = 0, selected = -1, hover = -1, previous = -1, bundle = -1;
    bool showOp = false, ignore = false, scrolling = false, editing = false, closedByUser = false, shift = false;
    bool skip = true, twice = false;
    double wheelX = 0, wheelY = 0;
    float scroll = 0;
    std::vector<int> matches;
    std::vector<const std::string*> visibleTags;
    std::array<ItemStack, 81> bars;
    std::array<GuiRect, 54> slots{};
    std::array<bool, 54> draggedTo{};
    int dragging = -1, dragButton = 0, draggedCount = 0;
    ItemStack lastMoved, preview;
    ItemContext context;
    const Language* titleLanguage = nullptr;
    const Resources* titlePack = nullptr;
    StyledText title;
#if MC >= 260400
    std::deque<Widget> cells, tabCells;  // SlotWidget, ItemTabButton
    Widget* focus = nullptr;
    containers::ByKeys byKeys;
    int mouseX = 0, mouseY = 0;

    std::int64_t now() const { return host.millis ? host.millis() : 0; }
    void at(double x, double y) { mouseX = int(std::floor(x)), mouseY = int(std::floor(y)); }
    int pointed() const { return host.byKeys() ? -1 : locate(mouseX, mouseY); }  // getHoveredSlot. 밖이면 -999
    int focusedCell() const {
        if (host.byKeys()) for (int i = 0; i < 54; ++i) if (&cells[i] == focus) return i;
        return -1;
    }
    // 묶음마다의 칸 (Slot.Section): 그리는 차례이고, 앞은 Tab 의 차례다
    std::vector<std::pair<int, std::vector<int>>> sections() const {
        const auto run = [](int from, int to) { std::vector<int> v(to - from); std::iota(v.begin(), v.end(), from); return v; };
        if (inventory()) return {{1, {5, 6, 7, 8, 45}}, {10, run(9, 36)}, {11, run(36, 45)}, {11, {46}}};
        return {{2, run(0, 45)}, {11, run(45, 54)}};
    }
    void place() {
        for (int i = 0; i < 54; ++i) {
            cells[i].box = {left + slots[i].x - 1, top + slots[i].y - 1, 18, 18};
            cells[i].visible = i < slotCount() && !(inventory() && i < 5);
        }
        for (int i = 0; i < int(book->tabs.size()); ++i) {
            const auto& t = book->tabs[i];
            if (i == int(tabCells.size())) tabCells.emplace_back(host, GuiRect{});
            tabCells[i].box = {left + t.x, top + (t.top ? -28 : 132), 26, 32};
            tabCells[i].visible = visible(i);
            tabCells[i].tooltip = t.title;
        }
    }
    void setFocus(Widget* w, bool arrow = false) {  // Screen.changeFocus
        if (w == focus) return;
        if (focus) focus->setFocused(false);
        focus = w;
        if (!w) return;
        w->keyboardFocus = host.byKeys();
        w->tabFocus = !arrow;
        w->setFocused(true);
        for (int i = 0; i < int(book->tabs.size()); ++i) if (&tabCells[i] == w && i != selected) {  // TabNavigationBar.setFocused
            if (host.sound) host.sound("minecraft:ui.button.click", .25f, 1);
            return select(i);
        }
    }
    std::vector<int> barTabs(bool upper) const {  // 왼쪽부터
        std::vector<int> out;
        for (int i = 0; i < int(book->tabs.size()); ++i) if (visible(i) && book->tabs[i].top == upper) out.push_back(i);
        std::sort(out.begin(), out.end(), [&](int a, int b) { return book->tabs[a].x < book->tabs[b].x; });
        return out;
    }
    FocusNode tree(int code) {
        place();
        FocusNode root{nullptr, {0, 0, width, height}};
        for (bool upper : {true, false}) {
            FocusNode bar{nullptr, {left, top + (upper ? -28 : 132), 195, 32}};
            bar.inside = false;
            for (int i : barTabs(upper)) {
                bar.children.push_back({&tabCells[i]});
                if (i == selected) bar.entry = &tabCells[i];
            }
            if (bar.entry || code != 9) root.children.push_back(std::move(bar));  // 지금 탭이 없는 줄은 Tab 이 지나친다
        }
        root.children.push_back({&box});
        for (const auto& [order, ids] : sections()) {
            FocusNode group{nullptr, cells[ids.front()].box, order, false};
            for (int i : ids) {
                const GuiRect a = group.box, b = cells[i].box;
                group.box.x = std::min(a.x, b.x), group.box.y = std::min(a.y, b.y);
                group.box.w = std::max(a.right(), b.right()) - group.box.x, group.box.h = std::max(a.bottom(), b.bottom()) - group.box.y;
                group.children.push_back({&cells[i]});
            }
            root.children.push_back(std::move(group));
        }
        return root;
    }
    bool typeKey(const KeyPress& e) {
        const auto old = box.value();
        const bool used = box.key(e);
        if (old != box.value()) filter();
        return used;
    }
    bool keyed(const KeyPress& e) {  // Screen.keyPressed
        if (e.key == 41 || e.code == 27) { close(); return true; }
        if (focus == &box && typeKey(e)) return true;
        for (int i = 0; e.mods.control() && i < int(tabCells.size()); ++i) if (focus == &tabCells[i]) {  // TabNavigationBar.keyPressed
            const auto bar = barTabs(book->tabs[i].top);
            const int count = int(bar.size()), here = int(std::find(bar.begin(), bar.end(), i) - bar.begin());
            int to = -1;
            if (e.code >= '0' && e.code <= '9') to = (e.code - '0' + 9) % 10;
            else if (e.key >= 89 && e.key <= 98) to = e.key - 89;
            else if (e.code == 9) to = (here + (e.mods.shift() ? count - 1 : 1)) % count;
            if (to < 0) break;
            setFocus(&tabCells[bar[std::min(to, count - 1)]]);
            return true;
        }
        if (e.code != 9 && (e.code < 1073741903 || e.code > 1073741906)) return false;
        Widget* next = mc::nextFocus(tree(e.code), focus, e.code, e.mods.shift());
        if (!next && e.code == 9) { setFocus(nullptr); next = mc::nextFocus(tree(e.code), nullptr, e.code, e.mods.shift()); }
        if (next) setFocus(next, e.code != 9);
        return false;
    }
    bool swapKeys(const containers::Bindings& keys) {  // checkHotbarSwap
        int i = pointed();
        if (i < 0) i = focusedCell();
        return i >= 0 && inv.carried().empty() && keys.swap([&](int slot) { click(i, slot, Inventory::Swap); });
    }
    void addTarget(int i, bool isTwice) {  // shouldAddSlotToQuickCraft
        if (i < 0 || dragging < 0 || isTwice || !(dragging == 2 || inv.carried().count > draggedCount) || !draggable(i) || draggedTo[i]) return;
        draggedTo[i] = true;
        ++draggedCount;
    }
    void pickUp(int i, int button, bool clone) {  // tryPickUpItem
        click(i, button, clone ? Inventory::Clone : i == -999 ? Inventory::Throw : shift ? Inventory::QuickMove : Inventory::Pickup);
        skip = true;
    }
    void startDrag(int kind, int button) { dragging = kind, dragButton = button, draggedTo.fill(false), draggedCount = 0; }
    bool doublePress(int i, bool isTwice, int button) {  // handleDoublePress
        if (i < 0 || !isTwice || button || custom(i) || (inventory() && i == 46)) return false;
        if (!shift) click(i, 0, Inventory::PickupAll);
        else if (!lastMoved.empty())
            for (const auto& section : sections()) for (int j : section.second)
                if (!custom(j) && !(inventory() && j == 46) && sameStack(lastMoved, stack(j))) click(j, 0, Inventory::QuickMove);
        return true;
    }
#endif

    void spread() {  // quickCraftToSlots
        if (addons::Controls::slot && !addons::Controls::acting) {
            bool allow = true;
            for (int j = 0; j < slotCount(); ++j) if (draggedTo[j])
                if (addons::Controls::slot) allow &= addons::Controls::slot(j, dragging, Inventory::QuickCraft);
            if (!allow) return draggedTo.fill(false), void(draggedCount = 0);
        }
        click(-999, dragging * 4, Inventory::QuickCraft);
        for (int j = 0; j < slotCount(); ++j) if (draggedTo[j]) click(j, dragging * 4 + 1, Inventory::QuickCraft);
        click(-999, dragging * 4 + 2, Inventory::QuickCraft);
        draggedTo.fill(false), draggedCount = 0;
    }
    bool valid() const { return !closedByUser && !inv.containerId() && inv.size() == int(sent.size()); }
    const Tab& tab() const { return book->tabs[selected]; }
    bool visible(int i) const { return showOp || i != book->op; }
    bool inventory() const { return tab().type == Category::Inventory; }
    bool custom(int i) const { return !inventory() && i >= 0 && i < 45; }
    int target(int i) const { return inventory() || i < 0 ? i : i - 9; }
    int slotCount() const { return inventory() ? 47 : 54; }
    int rows() const {
        int count = tab().type == Category::Hotbar ? 81 : tab().type == Category::Search ? int(matches.size()) : int(tab().items.size());
        return (count + 8) / 9 - 5;
    }
    int first() const { return 9 * std::max(0, int(scroll * float(rows()) + .5)); }
    bool canScroll() const { return tab().scroll && rows() > 0; }
    const ItemStack& stack(int i) const {
        static const ItemStack empty;
        if (i < 0 || i >= slotCount()) return empty;
        if (inventory()) return i < 46 ? inv.slot(i) : empty;
        if (i >= 45) return inv.item(i - 45);
        int pos = i + first();
        if (tab().type == Category::Hotbar) return bars[pos];
        auto& list = tab().type == Category::Search ? matches : tab().items;
        return pos < int(list.size()) ? book->items[list[pos]].stack : empty;
    }
    int locate(double x, double y) const {
        x -= left;
        y -= top;
        for (int i = 0; i < slotCount(); ++i) {
            auto& r = slots[i];
            if (x >= r.x - 1 && x < r.x + 17 && y >= r.y - 1 && y < r.y + 17) return i;
        }
#if MC >= 260400
        if (x >= 0 && x < 195 && y >= -28 && y < 164) return -1;  // 탭의 줄은 밖이 아니다
#endif
        return x < 0 || y < 0 || x >= 195 || y >= 136 ? -999 : -1;
    }
    int tabAt(double x, double y) const {
        for (int i = 0; i < int(book->tabs.size()); ++i)
            if (visible(i) && book->tabs[i].clicked(x - left, y - top)) return i;
        return -1;
    }
    void filter() {
        matches.clear();
        visibleTags.clear();
        scroll = 0;
        const auto& value = box.value();
        const bool tags = !value.empty() && value.front() == '#';
        auto term = lower(tags ? value.substr(1) : value);
        Query query(term);
        std::vector<bool> allowed;
        if (tags) {
            Query show(MC >= 260400 ? std::string_view(term) : std::string_view(value).substr(1));
            allowed.resize(host.game.registries.size("minecraft:item"));
            for (const auto& name : book->tags) if (query.matches(name)) {
                auto* ids = host.game.registries.tag("minecraft:item", name);
                if (!ids) continue;
                if (show.matches(name)) visibleTags.push_back(&name);
                for (int id : *ids) if (id >= 0 && id < int(allowed.size())) allowed[id] = true;
            }
        } else if (!value.empty()) book->index(host.language,host.resources);
        for (int id : tab().items) {
            auto& item = book->items[id];
            if (!showOp && book->op >= 0 && item.categories == (1u << book->op)) continue;
            if (tags) {
                if (item.itemId < 0 || item.itemId >= int(allowed.size()) || !allowed[item.itemId]) continue;
            } else if (!value.empty() && !(query.split ? query.matches(item.stack.item, item.text) : item.text.find(term) != std::string::npos)) continue;
            matches.push_back(id);
        }
    }
    void loadBars() {
        auto& stored = hotbarData(host).hotbars;
        for (int i = 0; i < 9; ++i) {
            auto& row = stored[i];
            std::copy(row.begin(), row.end(), bars.begin() + 9 * i);
            if (!std::all_of(row.begin(), row.end(), [](auto& s) { return s.empty(); })) continue;
            auto& placeholder = bars[i * 10];
            placeholder = newItemStack("minecraft:paper");
            placeholder.components["minecraft:creative_slot_lock"].type = Nbt::Compound;
            placeholder.components["minecraft:item_name"] = parseSnbt("{translate:\"inventory.hotbarInfo\",with:[{keybind:\"key.saveToolbarActivator\"},{keybind:\"key.hotbar." + std::to_string(i + 1) + "\"}]}");
        }
    }
    void select(int index) {
        int old = selected;
        selected = lastTab = index;
        titleLanguage = nullptr;
        visibleTags.clear();
        dragging = -1;
        scroll = 0;
        if (inventory()) {
            for (int i = 0; i < 5; ++i) slots[i] = {-2000, -2000};
            for (int i = 0; i < 4; ++i) slots[5 + i] = {54 + i / 2 * 54, 6 + (i & 1) * 27};
            for (int i = 0; i < 36; ++i) slots[9 + i] = {9 + i % 9 * 18, i >= 27 ? 112 : 54 + i / 9 * 18};
            slots[45] = {35, 20};
            slots[46] = {173, 112};
        } else {
            for (int i = 0; i < 54; ++i) slots[i] = {9 + i % 9 * 18, i < 45 ? 18 + i / 9 * 18 : 112};
            if (tab().type == Category::Hotbar) loadBars();
        }
        box.visible = tab().type == Category::Search;
#if MC < 260400
        box.canLoseFocus = !box.visible;
        box.setFocused(box.visible);
#endif
        if (old != index && !box.value().empty()) box.setValue("");
        if (box.visible) filter();
    }

    bool isBundle(int i) const {
        const auto& s = stack(i);
        if (!s.component("minecraft:bundle_contents")) return false;
        auto& r = host.game.registries;
        auto* ids = r.tag("minecraft:item", "bundles");
        return ids ? ids->count(r.id("minecraft:item", s.item)) != 0 : s.item.size() >= 6 && s.item.compare(s.item.size() - 6, 6, "bundle") == 0;
    }
    void selectBundle(int i, int value) {
        if (!isBundle(i)) return;
        bundle = value;
        // 아이템 선택기의 단축바 칸 번호는 실제 플레이어 칸보다 9 크다.
        if (!custom(i)) inv.selectBundle([](int, const Writer&) {}, target(i), value);
        if (host.send) host.send(packets::play_out::BUNDLE_ITEM_SELECTED, Writer().varint(i).varint(value));
    }
    static int wheel(double& sum, double step) {
        if (step * sum <= 0) sum = 0;
        sum += step;
        const int n = int(sum);
        sum -= n;
        return n;
    }
    void itemContext(ItemContext& ctx, float partial) const {
        auto& game = host.game;
        ctx.carried = ctx.selected = false;
        ctx.bundleSelected = -1;
        ctx.seed = 0;
        ctx.shiftDown = shift;
        ctx.owner = ctx.living = ctx.player = ctx.localPlayer = ctx.viewEntity = false;
        ctx.useTicksRemaining = host.play.useRemaining();
        ctx.useDuration = host.play.useDuration();
        ctx.level = game.world.dimension().type >= 0;
        ctx.dimension = game.world.dimension().name;
        ctx.gameTime = game.clocks.gameTime;
        ctx.tickRateNormal = game.running();
        if (game.environment) {
            ctx.sunAngle = game.environment->number("visual/sun_angle", partial);
            ctx.moonPhase = int(game.environment->number("visual/moon_phase", partial));
        }
        if (auto* e = game.entities.find(game.playerId)) {
            ctx.owner = ctx.living = ctx.player = ctx.localPlayer = true;
            ctx.entityType = "minecraft:player";
            ctx.x = e->pos[0];
            ctx.y = e->pos[1];
            ctx.z = e->pos[2];
            ctx.yaw = e->yRot;
            ctx.viewEntity = game.cameraEntity() == e;
        }
        auto place = [](std::optional<ItemContext::Place>& out, const std::optional<GlobalPos>& p) {
            if (!p) { out.reset(); return; }
            if (!out) out.emplace();
            out->dimension = p->dimension;
            out->x = p->pos[0]; out->y = p->pos[1]; out->z = p->pos[2];
        };
        place(ctx.spawn, game.spawn);
        place(ctx.lastDeath, game.lastDeath);
    }
    void drawItem(GuiGraphics& g, const ItemStack& s, int x, int y, ItemContext& ctx, float partial) const {
        ctx.usingItem = host.play.usingItem() && &inv.hand(host.play.usedHand()) == &s;
        ctx.crossbowChargeDuration = ctx.usingItem ? host.play.useChargeDuration() : 25;
        auto& hook = containers::hooks(host).itemContext;
        if (hook) hook(ctx, s, partial);
        g.item(s, x, y, ctx);
    }
    void tabButton(GuiGraphics& g, int i, ItemContext& ctx, int mx, int my, float partial) {
        auto& t = book->tabs[i];
        int x = left + t.x, y = top + (t.top ? -28 : 132);
#if MC >= 260400
        auto& w = tabCells[i];
        if (addons::Controls::tooltip) {
            auto old = std::exchange(w.tooltip, {});
            w.draw(g, mx, my, partial);
            w.tooltip = std::move(old);
        } else w.draw(g, mx, my, partial);
        if (i != selected && w.hovered) g.cursor = 11;
#else
        if (i != selected && mx > x && my > y && mx < x + 26 && my < y + 32) g.cursor = 11;
#endif
        g.sprite(i == selected ? t.selected : t.normal, x, y, 26, 32);
        ctx.cooldown = inv.cooldownPercent(t.icon);
        drawItem(g, t.icon, x + 5, y + (t.top ? 9 : 7), ctx, partial);
    }
    int limit(int i, const ItemStack& s) const {
        return inventory() && i >= 5 && i < 9 ? 1 : stackLimit(s);
    }
    void drawSlots(GuiGraphics& g, ItemContext& ctx, int mx, int my, float partial) {
#if MC < 260400
        if (hover >= 0) g.sprite("container/slot_highlight_back", slots[hover].x - 4, slots[hover].y - 4, 24, 24);
#endif
        auto& cursor = inv.carried();
        int remaining = cursor.count;
        if (dragging >= 0) {
            for (int i=0; i<slotCount(); ++i) if (draggedTo[i] && !draggable(i)) {
                draggedTo[i] = false;
                --draggedCount;
            }
        }
        bool splitting = dragging >= 0 && draggedCount > 1 && !cursor.empty();
        if (splitting) {
            if (!sameStack(cursor,preview)) preview = cursor;
            if (dragging == 2) remaining = stackLimit(cursor);
        }
#if MC >= 260400  // 묶음마다, 칸마다 강조를 함께 그린다
        for (const auto& section : sections()) for (int i : section.second) {
            const bool lit = host.byKeys() ? cells[i].focused : i == hover;
            const auto glow = [&](const char* sprite) { if (lit) g.sprite(sprite, slots[i].x - 4, slots[i].y - 4, 24, 24); };
            glow("container/slot_highlight_back");
            drawSlot(g, ctx, i, partial, splitting, remaining);
            glow("container/slot_highlight_front");
        }
#else
        for (int i = 0; i < slotCount(); ++i) drawSlot(g, ctx, i, partial, dragging >= 0 && !cursor.empty(), remaining);
        if (hover >= 0) g.sprite("container/slot_highlight_front", slots[hover].x - 4, slots[hover].y - 4, 24, 24);
#endif
        g.pop();
        int cx = mx - 8, cy = my - 8;
#if MC >= 260400
        std::tie(cx, cy) = byKeys.carry(host.byKeys() && !cursor.empty() ? focus : nullptr, mx, my, now());
#endif
        if (!cursor.empty()) {
            g.nextStratum();
            ctx.bundleSelected = -1;
            ctx.seed = 0;
            ctx.selected = false;
            ctx.carried = !splitting;
            ctx.cooldown = inv.cooldownPercent(cursor);
            const auto& shown = splitting ? preview : cursor;
            if (splitting) preview.count = remaining;
            drawItem(g, shown, cx, cy, ctx, partial);
            g.itemDecorations(shown, cx, cy, inv.cooldownPercent(shown, partial));
            if (auto draw = addons::Controls::item) draw(g, shown, cx, cy, "cursor");
        }
    }
    void drawSlot(GuiGraphics& g, ItemContext& ctx, int i, float partial, bool splitting, int& remaining) {
        auto& s = stack(i);
        auto& cursor = inv.carried();
        int x = slots[i].x, y = slots[i].y;
        const ItemStack* displayed = &s;
        std::optional<std::string> count;
        if (splitting && draggedTo[i]) {
            if (draggedCount == 1) return;
            int amount = dragging == 0 ? cursor.count / draggedCount : dragging == 1 ? 1 : stackLimit(cursor);
            preview.count = std::min(s.count + amount, limit(i, cursor));
            if (preview.count < s.count + amount) count = "§e" + std::to_string(preview.count);
            if (dragging != 2) remaining -= preview.count - s.count;
            displayed = &preview;
            g.fill(x, y, x + 16, y + 16, 0x80ffffff);
        }
        if (displayed->empty()) {
            if (inventory()) {
                static const std::string icons[]{"container/slot/helmet","container/slot/chestplate","container/slot/leggings","container/slot/boots"};
                if (i >= 5 && i < 9) g.sprite(icons[i - 5], x, y, 16, 16);
                else if (i == 45) g.sprite("container/slot/shield", x, y, 16, 16);
            }
            return;
        }
        ctx.bundleSelected = i == hover ? bundle : -1;
        ctx.seed = x + y * 195;
        ctx.selected = !custom(i) && target(i) == inv.selected() + 36 && displayed == &s;
        ctx.cooldown = inv.cooldownPercent(*displayed);
        drawItem(g, *displayed, x, y, ctx, partial);
        g.itemDecorations(*displayed, x, y, inv.cooldownPercent(*displayed, partial), std::move(count));
        if (auto draw = addons::Controls::item) draw(g, *displayed, x, y, "slot");
    }
    void tooltip(GuiGraphics& g, int x, int y) {
#if MC >= 260400
        const int spot = host.byKeys() ? focusedCell() : hover;
        const auto around = host.byKeys() && spot >= 0 ? std::optional<GuiRect>(cells[spot].box) : std::nullopt;
#else
        const int spot = hover;
#endif
        auto& s = stack(spot);
        auto* reg = &host.game.registries;
        if (!s.empty() && (inv.carried().empty() || hasBundleTooltip(s))) {
            bool advanced = containers::advanced(host);
#if MC < 260400
            if (hasBundleTooltip(s)) {
                drawItemTooltip(g, s, x, y, advanced, reg, bundle, spot);
                return;
            }
#endif
            auto lines = itemTooltip(s, advanced, reg, custom(spot));
            if (lines.empty()) return;
#if MC >= 260400
            std::vector<Component> result;
            auto add = [&](const Component& c) { result.push_back(c); };
#else
            std::vector<StyledText> result;
            auto add = [&](const Component& c) { result.push_back(visualOrder(flatten(c, g.language))); };
#endif
            add(lines.front());
            if (!custom(spot) || tab().type != Category::Items) {
                unsigned flags = book->categories(s);
                for (int i = 0; i < int(book->tabs.size()); ++i) if (visible(i) && (flags & (1u << i))) {
                    auto c = book->tabs[i].title;
                    c.style.color = 0x5555ff;
                    add(c);
                }
                if (custom(spot) && tab().type == Category::Search && !visibleTags.empty()) {
                    int id = reg->id("minecraft:item", s.item);
                    for (auto it = visibleTags.rbegin(); it != visibleTags.rend(); ++it) if (reg->tagged("minecraft:item", **it, id)) {
                        auto c = Component::literal("#" + **it);
                        c.style.color = 0xaa00aa;
                        add(c);
                    }
                }
            }
            for (std::size_t i = 1; i < lines.size(); ++i) add(lines[i]);
#if MC >= 260400
            drawItemTip(g, s, itemTip(g, s, result), x, y, around, host.byKeys() ? -1 : bundle, spot);
#else
            auto* style = s.component("minecraft:tooltip_style");
            if (addons::Controls::tooltip) return showItemLines(g,s,result,x,y,1,{},-1,spot,advanced);
            g.deferTooltip(std::move(result), x, y, style ? style->text : "", true, true);
#endif
            return;
        }
#if MC >= 260400  // 탭의 설명은 탭이 스스로 보인다
        if (addons::Controls::tooltip) for (int i=0; i<int(tabCells.size()); ++i) if (visible(i) && tabCells[i].highlighted()) {
            const auto& t = book->tabs[i];
            return showItemLines(g,t.icon,{visualOrder(flatten(t.title,g.language))},x,y,0,
                host.byKeys() ? std::optional<GuiRect>(tabCells[i].box) : std::nullopt);
        }
        if (inventory() && spot == 46) {
            cells[46].hovered = !host.byKeys();
            cells[46].tooltip = Component::translatable("inventory.binSlot");
            widgets::tooltip(g, cells[46], x, y);
        }
#else
        for (int i = 0; i < int(book->tabs.size()); ++i) if (visible(i)) {
            auto& t = book->tabs[i];
            int dx = x - left - t.x, dy = y - top - t.y();
            if (dx >= 2 && dx < 25 && dy >= 2 && dy < 31) {
                if (addons::Controls::tooltip) return showItemLines(g,t.icon,{visualOrder(flatten(t.title,g.language))},x,y,0);
                g.deferTooltip({visualOrder(flatten(t.title, g.language))}, x, y);
                return;
            }
        }
        if (inventory() && spot == 46)
            g.deferTooltip({visualOrder(flatten(Component::translatable("inventory.binSlot"), g.language))}, x, y);
#endif
    }
    void broadcast() {
        // 인벤토리의 클릭 처리는 그대로 쓰고, 바뀐 칸만 플레이어 메뉴 순서로 보낸다.
        for (int i = 0; i < inv.size(); ++i) {
            auto& s = inv.slot(i);
            if (s.count == sent[i].count && sameStack(s, sent[i])) continue;
            sendSlot(host, i, s);
            sent[i] = s;
        }
    }
    void takeCreative(int i, int button, Inventory::Action action) {
        auto& cursor = inv.carried();
        auto& product = stack(i);
        if (!host.game.registries.features.vanilla || product.component("minecraft:creative_slot_lock")) return;
        if (action == Inventory::Swap) {
            if (!product.empty()) {
                inv.item(button) = product;
                inv.item(button).count = stackLimit(product);
                broadcast();
            }
        } else if (action == Inventory::Clone) {
            if (cursor.empty() && !product.empty()) {
                cursor = product;
                cursor.count = stackLimit(product);
            }
        } else if (action == Inventory::Throw) {
            if (!product.empty()) {
                auto drop = product;
                drop.count = button == 0 ? 1 : stackLimit(product);
                sendSlot(host, -1, drop);
            }
        } else if (!product.empty() && !cursor.empty() && sameStack(cursor, product)) {
            if (button == 0) cursor.count = std::min(stackLimit(product), cursor.count + (action == Inventory::QuickMove ? stackLimit(product) : 1));
            else if (--cursor.count <= 0) cursor = {};
        } else if (!product.empty() && cursor.empty()) {
            cursor = product;
            if (action == Inventory::QuickMove) cursor.count = stackLimit(product);
        } else if (button == 0 || (!cursor.empty() && --cursor.count <= 0)) cursor = {};
    }
    void click(int i, int button, Inventory::Action action, [[maybe_unused]] bool remember = false) {
        if (addons::Controls::slot && action != Inventory::QuickCraft && !addons::Controls::acting && !addons::Controls::slot(i, button, action)) {
            twice = false, previous = -1;
#if MC >= 260400
            byKeys.twice = false;
#endif
            return;
        }
#if MC < 260400
        if (remember) lastMoved = stack(i);
#endif
        if ((custom(i) || (inventory() && i == 46)) && !host.byKeys()) {
            box.moveCursorTo(box.length());
            box.setHighlightPos(0);
        }
#if MC >= 260400
        if (action == Inventory::QuickMove) lastMoved = i >= 0 ? stack(i) : ItemStack{};  // updateLastQuickMoved
#endif
        // 한도를 넘긴 입력은 커서와 슬롯의 수량도 그대로 둔다.
        if ((action == Inventory::Throw || (i == -999 && action != Inventory::QuickCraft)) && !inv.canDropCreative()) return;
        if (action == Inventory::Swap || action == Inventory::QuickMove) selectBundle(i, -1);
        if (action != Inventory::QuickCraft) {
            if (i == -999) {
                auto& cursor = inv.carried();
                if (cursor.empty()) return;
                if (!inventory() && button == 1) {
                    ItemStack drop = cursor;
                    drop.count = 1;
                    sendSlot(host, -1, drop);
                    if (--cursor.count <= 0) cursor = {};
                } else {
                    sendSlot(host, -1, cursor);
                    cursor = {};
                }
                return;
            }
            if (i < 0 || i >= slotCount()) return;
            if (inventory() && i == 46) {
                if (action == Inventory::QuickMove) {
                    for (int slot = 0; slot < inv.size(); ++slot) {
                        inv.slot(slot) = {};
                        sendSlot(host, slot, {});
                    }
                } else inv.carried() = {};
                return;
            }
            if (custom(i)) {
                takeCreative(i, button, action);
                return;
            }
            auto& current = inv.slot(target(i));
            if (action == Inventory::Throw && !current.empty()) {
                auto drop = current;
                drop.count = button == 0 ? 1 : std::min(current.count, stackLimit(current));
                sendSlot(host, -1, drop);
                current.count -= drop.count;
                if (!current.count) current = {};
                if (inventory()) sendSlot(host, i, current);
                else broadcast();
                return;
            }
            if (!inventory() && action == Inventory::QuickMove) {
                current = {};
                broadcast();
                return;
            }
            if (!inventory() && action == Inventory::PickupAll) {
                auto& cursor = inv.carried();
                if (!cursor.empty() && current.empty()) for (int pass = 0; pass < 2; ++pass) {
                    for (int j = 0; j < 9; ++j) {
                        auto& from = inv.item(j);
                        if (!sameStack(cursor, from) || (!pass && from.count == stackLimit(cursor))) continue;
                        int n = std::min(stackLimit(cursor) - cursor.count, from.count);
                        cursor.count += n;
                        from.count -= n;
                        if (!from.count) from = {};
                    }
                }
                broadcast();
                return;
            }
        }
        inv.click([](int, const Writer&) {}, target(i), button, action, 1);
#if MC < 260400
        if (!inventory() && (button & 3) == 2) {
            for (int j = 0; j < 9; ++j) sendSlot(host, 36 + j, inv.item(j));
        } else
#endif
        broadcast();
    }

    bool draggable(int i) const {
        auto& cursor = inv.carried();
        if (i < 0 || custom(i) || (inventory() && (i < 5 || i == 46)) || cursor.empty()) return false;
        auto& dst = stack(i);
        if (!dst.empty() && (!sameStack(dst, cursor) || dst.count > stackLimit(cursor))) return false;
        if (inventory() && i < 9) {
            auto* equip = cursor.component("minecraft:equippable");
            return equip && equip->string("slot") == wire::enumName("EquipmentSlot", 9 - i);
        }
        return true;
    }
    void pickup(int i, const MousePress& event) {
        int button = event.button == 3 ? 1 : event.button == 1 ? 0 : event.button;
        if (containers::Bindings{host.options.keys, -event.button}.pick()) click(i, button, Inventory::Clone);
        else if (i != -999 && event.mods.shift()) {
            click(i, button, Inventory::QuickMove, true);
        } else click(i, button, Inventory::Pickup);
    }
    void close() {
        if (!valid()) return;
#if MC >= 260400
        selectBundle(pointed(), -1);
        closedByUser = true;
        if (host.send) inv.close(host.send);
#else
        closedByUser = true;
        if (!inv.containerId() && host.send) inv.close(host.send);
        selectBundle(hover, -1);
#endif
        if (host.open) host.open(nullptr);
    }
public:
    std::array<ItemStack, 46> sent;  // 서버가 아는 칸
    explicit Creative(ScreenHost& owner)
        : Screen(owner), inv(owner.play.inventory), book(catalogue(owner)), box(owner, {}, Component::translatable("itemGroup.search")) {
        if (!valid()) throw ProtocolError("크리에이티브 화면에 플레이어 메뉴가 필요함");
        showOp = containers::operatorTab(host);
        box.bordered = false;
        box.color = 0xffffffff;
        box.invertHighlight = false;
        box.setMaxLength(50);
        for (int i = 0; i < inv.size(); ++i) sent[i] = inv.slot(i);
#if MC >= 260400
        for (int i = 0; i < 54; ++i) cells.emplace_back(host, GuiRect{});
#endif
        select(visible(lastTab) && lastTab < int(book->tabs.size()) ? lastTab : 0);
    }
    void layout(int w, int h) override {
#if MC >= 260400
        const bool again = width > 0;
#endif
        Screen::layout(w, h);
        left = (w - 195) / 2;
        top = (h - 136) / 2;
        box.box = {left + 82, top + 6, 80, 9};
        if (rows() > 0) scroll = float(first() / 9) / float(rows());
#if MC >= 260400
        place();
        setFocus(box.visible ? &box : nullptr);  // setInitialFocus
        if (again && host.byKeys()) initialFocus();
#endif
    }
#if MC >= 260400
    void initialFocus() override {
        if (!focus) if (Widget* first = mc::nextFocus(tree(9), nullptr, 9, false)) setFocus(first);
    }
    bool inputCaptured() const override { return box.capturesInput(); }
#endif
    void tick() override {
        if (closedByUser) return;
        if (host.game.health <= 0) { close(); return; }
        if (inv.containerId() || !containers::hooks(host).infinite.value_or(host.game.gameMode == 1)) {
            if (host.open) host.open(containerScreen(host));
            return;
        }
        const bool op = containers::operatorTab(host);
        if (op != showOp || book->epoch != host.game.registryEpoch) {
            showOp = op;
            book = catalogue(host);
            select(visible(selected) && selected < int(book->tabs.size()) ? selected : 0);
        } else if (box.visible && (book->language != host.language || book->source != host.resources) &&
                   !box.value().empty() && box.value()[0] != '#') filter();
    }
    bool inGameUi() const override { return true; }
    Portal inPortal() const override { return Portal::Container; }
    bool showsActiveEffects() const override { return width - left - 195 - 2 >= 32; }
    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        if (!valid()) return;
#if MC >= 260400
        at(mx, my);
        place();
#endif
        auto& ctx = context;
        itemContext(ctx, partial);
#if MC >= 260400
        ItemContext tabs = ctx;  // 탭에는 주인이 없다. 검색 탭의 나침반은 늘 위를 가리킨다
        tabs.owner = tabs.living = tabs.player = tabs.localPlayer = tabs.viewEntity = false;
#else
        auto& tabs = ctx;
#endif
        host.transparentBackground(g);
        for (int i = 0; i < int(book->tabs.size()); ++i) if (i != selected && visible(i)) tabButton(g, i, tabs, mx, my, partial);
        g.blit(tab().background, left, top, left + 195, top + 136, 0, 195 / 256.f, 0, 136 / 256.f);
#if MC < 260400
        if (box.visible) box.draw(g, mx, my, partial);
#endif
        if (tab().scroll) g.sprite(canScroll() ? "container/creative_inventory/scroller" : "container/creative_inventory/scroller_disabled",
                                   left + 175, top + 18 + int(95 * scroll), 12, 15);
        if (tab().scroll && mx >= left + 175 && mx < left + 189 && my >= top + 18 && my < top + 130) g.cursor = !canScroll() ? 10 : scrolling ? 8 : 11;
        tabButton(g, selected, tabs, mx, my, partial);
        if (inventory()) containers::picture(host, g, "player", {left + 73, top + 6, 32, 43}, 20, float(mx), float(my), partial);
        g.nextStratum();
        containers::effects(host, g, left + 195, top, mx, my);
#if MC >= 260400
        if (box.visible) box.draw(g, mx, my, partial);
#endif
        g.push();
        g.translate(float(left), float(top));
        if (tab().showTitle) {
            if (titleLanguage != &g.language || titlePack != host.resources) {
                titleLanguage = &g.language;
                titlePack = host.resources;
                title = visualOrder(flatten(tab().title,g.language));
            }
            g.text(title, 8, 6, 0xff404040, false);
        }
        int next = MC >= 260400 && host.byKeys() ? -1 : locate(mx, my);
        if (next != hover) {
            selectBundle(hover, -1);
            bundle = -1;
            hover = next;
        }
        drawSlots(g, ctx, mx, my, partial);
        tooltip(g, mx, my);
        if (box.visible) box.drawPreedit(g);
    }
    addons::Panel panel() const override { return {"creative", false, inv.type(), left, top, 195, 136}; }
    int hoveredSlot() const override { return hover; }
    int playerSlot(int i) const override { return custom(i) ? -1 : inv.playerIndex(target(i)); }
    std::optional<GuiRect> slotBox(int i) const override {
        if (!slotItem(i) || (inventory() && i < 5)) return {};
        return GuiRect{left + slots[i].x, top + slots[i].y, 16, 16};
    }
    const Component* screenTitle() const override { return &tab().title; }
    const ItemStack* slotItem(int i) const override { return valid() && i >= 0 && i < slotCount() ? &stack(i) : nullptr; }
    bool slot(int i, int b, bool quick) override {
        if (!slotItem(i) || dragging >= 0 || scrolling || (b != 1 && b != 3)) return false;
        const MousePress e{double(left + slots[i].x + 8), double(top + slots[i].y + 8), b, {quick ? 1 : 0}, false};
        if (locate(e.x, e.y) != i || tabAt(e.x, e.y) >= 0 || !pressed(e)) return false;
        return released(e), true;
    }
#if MC >= 260400
    void moved(double x, double y) override { at(x, y); }
    bool pressed(const MousePress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        at(event.x, event.y);
        if (event.button == 1 && tab().scroll && !inventory() && event.x >= left + 175 && event.x < left + 189 && event.y >= top + 18 && event.y < top + 130) {
            scrolling = canScroll();
            return true;
        }
        if (event.button == 1) {  // 눌린 것이 초점을 받는다
            Widget* took = nullptr;
            for (auto& t : tabCells) if (t.enabled() && t.contains(event.x, event.y)) took = &t;
            if (!took && box.pressed(event)) took = &box;
            if (const int i = pointed(); !took && i >= 0) took = &cells[i];
            if (took) setFocus(took), editing = took == &box;
        }
        const int i = pointed(), button = event.button == 3 ? 1 : event.button == 1 ? 0 : event.button;
        twice = event.twice && previous == i;
        previous = i;
        skip = false;
        const containers::Bindings keys{host.options.keys, -event.button};
        const bool clone = keys.pick();
        if (event.button != 1 && event.button != 3 && !clone) {
            swapKeys(keys);
            return true;
        }
        if (i == -1 || dragging >= 0) return true;
        if (inv.carried().empty()) pickUp(i, button, clone);
        else startDrag(event.button == 3 ? 1 : clone ? 2 : 0, button);
        return true;
    }
    bool dragged(const MousePress& event, double dx, double dy) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        at(event.x, event.y);
        if (scrolling) {
            scroll = std::clamp((float(event.y) - float(top + 18) - 7.5f) / 97, 0.f, 1.f);
            return true;
        }
        const int before = draggedCount;
        addTarget(pointed(), twice);
        return draggedCount != before || (editing && focus == &box && box.dragged(event, dx, dy));
    }
    bool released(const MousePress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        at(event.x, event.y);
        const int i = pointed(), button = event.button == 3 ? 1 : event.button == 1 ? 0 : event.button;
        if (event.button == 1) {
            scrolling = false;
            if (i != -999 && box.visible) setFocus(&box);
        }
        if (doublePress(i, twice, button)) twice = false;
        else if (dragging >= 0 && button != dragButton) {
            dragging = -1;
            skip = true;
            return true;
        } else if (skip) {
            skip = false;
            return true;
        } else if (dragging >= 0 && draggedCount > 0) spread();
        else if (!inv.carried().empty())  // releaseCarriedItem
            click(i, button, containers::Bindings{host.options.keys, -event.button}.pick() ? Inventory::Clone : shift && i != -999 ? Inventory::QuickMove : Inventory::Pickup);
        dragging = -1;
        if (event.button == 1) editing = false;
        return false;
    }
#else
    bool pressed(const MousePress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        if (event.button == 1) {
            if (tabAt(event.x, event.y) >= 0) return true;
            if (tab().scroll && !inventory() && event.x >= left + 175 && event.x < left + 189 &&
                event.y >= top + 18 && event.y < top + 130) {
                scrolling = canScroll();
                return true;
            }
            if (box.pressed(event)) {
                editing = true;
                return true;
            }
        }
        int i = locate(event.x, event.y);
        twice = event.twice && previous == i;
        previous = i;
        skip = false;
        const containers::Bindings keys{host.options.keys, -event.button};
        if (event.button != 1 && event.button != 3 && !keys.pick()) {
            if (hover >= 0 && inv.carried().empty()) keys.swap([&](int slot) { click(hover, slot, Inventory::Swap); });
            return true;
        }
        if (i == -1 || dragging >= 0) return true;
        if (inv.carried().empty()) {
            pickup(i, event);
            skip = true;
        } else {
            dragButton = event.button;
            dragging = event.button == 1 ? 0 : event.button == 3 ? 1 : 2;
            draggedTo.fill(false);
            draggedCount = 0;
        }
        return true;
    }
    bool dragged(const MousePress& event, double dx, double dy) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        if (scrolling) {
            scroll = std::clamp((float(event.y) - float(top + 18) - 7.5f) / 97, 0.f, 1.f);
            return true;
        }
        if (editing) return box.dragged(event, dx, dy);
        int i = locate(event.x, event.y);
        if (dragging >= 0 && (dragging == 2 || inv.carried().count > draggedCount) && draggable(i) && !draggedTo[i]) {
            draggedTo[i] = true;
            ++draggedCount;
        }
        return i >= 0 || !inv.carried().empty();
    }
    bool released(const MousePress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        if (event.button == 1) {
            scrolling = false;
            int index = tabAt(event.x, event.y);
            if (index >= 0) {
                editing = false;
                select(index);
                return true;
            }
            if (editing) {
                editing = false;
                return box.released(event);
            }
        }
        int i = locate(event.x, event.y);
        if (twice && event.button == 1 && i >= 0 && !custom(i) && (!inventory() || i != 46)) {
            if (event.mods.shift()) {
                if (!lastMoved.empty()) for (int j = inventory() ? 5 : 45; j < (inventory() ? 46 : 54); ++j)
                    if (sameStack(lastMoved, stack(j))) click(j, 0, Inventory::QuickMove);
            } else click(i, 0, Inventory::PickupAll);
            twice = false;
        } else if (dragging >= 0 && event.button != dragButton) {
            dragging = -1;
            skip = true;
            return true;
        } else if (skip) {
            skip = false;
            return true;
        } else if (dragging >= 0 && draggedCount > 0) {
            spread();
        } else if (!inv.carried().empty()) pickup(i, event);
        dragging = -1;
        return false;
    }
#endif
    bool scrolled(double, double, double dx, double dy) override {
        if (!valid()) return false;
        if (isBundle(hover)) {
            int count = bundleShown(stack(hover));
            if (count > 0) {
                int x = wheel(wheelX, dx), y = wheel(wheelY, dy), step = y ? y : -x;
                if (step) {
                    int next = (std::max(-1, bundle + (step < 0 ? 1 : -1)) + count) % count;
                    if (next != bundle) selectBundle(hover, next);
                }
                return true;
            }
        }
        if (!canScroll()) return false;
        scroll = std::clamp(scroll - float(dy / rows()), 0.f, 1.f);
        return true;
    }
#if MC >= 260400
    bool key(const KeyPress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        ignore = false;
        place();
        const containers::Bindings keys{host.options.keys, event.key};
        if (const int i = focusedCell(); custom(i) && canScroll()) {  // tryScrollGrid: 끝에서 두 줄 안이면 초점은 두고 목록을 민다
            const float old = scroll;
            if (event.code == 1073741905 && i / 9 >= 3) scroll = std::clamp(scroll + float(1. / rows()), 0.f, 1.f);
            if (event.code == 1073741906 && i / 9 < 2) scroll = std::clamp(scroll - float(1. / rows()), 0.f, 1.f);
            if (scroll != old) return true;
        }
        if (!box.visible && keys.chat()) {
            ignore = true;
            select(book->search);
            setFocus(&box);
            return true;
        }
        const bool number = (event.key >= 30 && event.key <= 39) || (event.key >= 89 && event.key <= 98);
        if (const int i = pointed(); box.visible && number && (!custom(i) || !stack(i).empty()) && swapKeys(keys)) {
            ignore = true;
            return true;
        }
        const bool captured = inputCaptured(), used = keyed(event);
        if (captured || !valid()) return used;
        place();
        if (keys.inventory()) { close(); return true; }
        swapKeys(keys);
        const bool pick = (event.key == 40 || event.key == 44 || event.key == 88) && !event.repeat;
        if (pick) skip = false;
        const int cell = focusedCell(), button = event.mods.control();
        if (!event.repeat) byKeys.press(cell, event.code, now());
        if (cell >= 0) {
            if (pick && dragging < 0) {
                if (inv.carried().empty()) pickUp(cell, button, event.mods.alt());
                else startDrag(button ? 1 : event.mods.alt() ? 2 : 0, button);
            }
            addTarget(cell, byKeys.twice);
        }
        const int over = pointed(), i = over >= 0 && !stack(over).empty() ? over : cell;
        if (i >= 0) {
            if (keys.pick()) click(i, 0, Inventory::Clone);
            else if (keys.drop()) click(i, button, Inventory::Throw);
        }
        return used;
    }
    bool keyUp(const KeyPress& e) override {
        if (!valid()) return false;
        shift = e.mods.shift();
        ignore = false;
        if (e.key != 40 && e.key != 44 && e.key != 88) return focus && focus->keyUp(e);
        const int i = focusedCell(), button = e.mods.control();
        if (doublePress(i, byKeys.twice, button)) byKeys.twice = false;
        else if (skip) { skip = false; return true; }
        else if (dragging >= 0 && draggedCount > 0) spread();
        else if (i >= 0 && !inv.carried().empty()) click(i, button, shift ? Inventory::QuickMove : Inventory::Pickup);
        dragging = -1;
        return focus && focus->keyUp(e);
    }
    bool typed(std::uint32_t c) override {
        if (!valid() || !box.visible || ignore || focus != &box) return false;
        const auto old = box.value();
        const bool used = box.typed(c);
        if (old != box.value()) filter();
        return used;
    }
    void preedit(const std::optional<Preedit>& value) override { if (box.visible && !ignore && focus == &box) box.preedit(value); }
    std::optional<GuiRect> textArea() const override { return box.visible && focus == &box ? box.textArea() : std::nullopt; }
#else
    bool key(const KeyPress& event) override {
        if (!valid()) return false;
        shift = event.mods.shift();
        ignore = false;
        const containers::Bindings keys{host.options.keys, event.key};
        if (!box.visible && keys.chat()) {
            ignore = true;
            select(book->search);
            return true;
        }
        if (event.key == 41 || event.code == 27 || (!box.visible && keys.inventory())) {
            close();
            return true;
        }
        bool number = (event.key >= 30 && event.key <= 39) || (event.key >= 89 && event.key <= 98);
        if (hover >= 0 && inv.carried().empty() && (!box.visible || (number && (!custom(hover) || !stack(hover).empty()))) &&
            keys.swap([&](int slot) { click(hover, slot, Inventory::Swap); }) && box.visible) {
            ignore = true;
            return true;
        }
        if (box.visible) {
            auto old = box.value();
            box.key(event);
            if (old != box.value()) filter();
            return true;
        }
        if (hover >= 0 && !stack(hover).empty()) {
            if (keys.pick()) click(hover, 0, Inventory::Clone);
            else if (keys.drop()) click(hover, event.mods.control() ? 1 : 0, Inventory::Throw);
        }
        return false;
    }
    bool keyUp(const KeyPress& e) override { shift = e.mods.shift(); ignore = false; return false; }
    bool typed(std::uint32_t c) override {
        if (!valid() || !box.visible || ignore) return false;
        auto old = box.value();
        bool handled = box.typed(c);
        if (old != box.value()) filter();
        return handled;
    }
    void preedit(const std::optional<Preedit>& value) override { if (box.visible && !ignore) box.preedit(value); }
    std::optional<GuiRect> textArea() const override { return box.visible ? box.textArea() : std::nullopt; }
#endif
};
} // namespace

std::unique_ptr<Screen> creativeScreen(ScreenHost& host) { return std::make_unique<Creative>(host); }
bool isCreativeScreen(const Screen* screen) { return dynamic_cast<const Creative*>(screen) != nullptr; }

bool setCreativeSlot(ScreenHost& host, int index, ItemStack stack) {
    if (!host.send || !host.play.infiniteItems() || !containers::hooks(host).infinite.value_or(true) ||
        !host.game.registries.features.vanilla || index < 0 || index > 40) return false;
    // 플레이어 메뉴의 갑옷은 머리부터, 가방에서는 발부터다.
    const int slot = index < 9 ? index + 36 : index < 36 ? index : index == 40 ? 45 : 44 - index;
    try { sendSlot(host, slot, stack); }
    catch (const std::exception&) { return false; }
    if (auto* open = host.now ? dynamic_cast<Creative*>(host.now()) : nullptr) open->sent[std::size_t(slot)] = stack;  // 열린 화면이 또 보내거나 빠뜨리지 않게
    host.play.inventory.item(index) = std::move(stack);
    return true;
}

void creativeHotbar(ScreenHost& host, int index, bool load) {
    if (index < 0 || index >= 9 || !containers::hooks(host).infinite.value_or(host.game.gameMode == 1)) return;
    if (!load) containers::hooks(host).barsLoaded = false;  // 다른 세션이나 다른 창이 그사이 저장한 줄을 되돌리지 않게 다시 읽는다
    auto& h = hotbarData(host);
    auto& saved = h.hotbars[index];
    auto& inv = host.play.inventory;
    for (int i = 0; i < 9; ++i) {
        if (load) {
            inv.item(i) = saved[i];
            sendSlot(host, i + 36, saved[i]);
        } else saved[i] = inv.item(i), h.hotbarTags[index][i] = Inventory::storedItem(saved[i]);
    }
    if (!load) {
        try { saveBars(h); }
        catch (const ProtocolError& e) { logWarn("%s", e.what()); return; }
        const auto& keys = host.options.keys;
        if (h.hotbarSaved && host.language) h.hotbarSaved(Component::translatable("inventory.hotbarSaved", {
            keys.display(keys.find("key.loadToolbarActivator"), *host.language),
            keys.display(keys.find("key.hotbar." + std::to_string(index + 1)), *host.language)}));
    }
}
} // namespace mc
