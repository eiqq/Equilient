#include "item_tooltip.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace mc {
namespace {
using C = Component;
using Lines = std::vector<C>;
const Nbt missing;
const Nbt& field(const Nbt& n, std::string_view key) {
    const auto* p = n.find(key);
    return p ? *p : missing;
}
const Nbt& value(const ItemStack& s, const char* key) {
    const auto* p = s.component(key);
    return p ? *p : missing;
}
C tr(std::string name, Lines args = {}) { return C::translatable(std::move(name),std::move(args)); }
C num(int i) { return C::literal(std::to_string(i)); }
C prefix(std::string s, C c) {
    auto result = C::literal(std::move(s));
    result.extra.push_back(std::move(c));
    return result;
}
C tint(C c, int index, bool italic = false) {
    if (!c.style.color && index>=0 && index<16) {
        Style style;
        style.applyLegacy(u"0123456789abcdef"[index]);
        c.style.color=style.color;
    }
    if (italic && !c.style.italic) c.style.italic=true;
    return c;
}
C gray(C c) { return tint(std::move(c),7); }
bool blank(const std::string& s) { return s.find_first_not_of(" \t\r\n\f\v")==std::string::npos; }
std::string translation(std::string prefixName, const std::string& id) {
    auto p=splitId(id);
    std::replace(p.second.begin(),p.second.end(),'/','.');
    return prefixName+"."+p.first+"."+p.second;
}

struct Attribute { std::string name; int positive=9, negative=12; };
struct Modifier { std::string id; int op; double amount; };
struct Effect { std::string name; int color; std::vector<Modifier> modifiers; };
struct Dose { std::string id; int amplifier, duration; };
struct Potion { std::string name; std::vector<Dose> effects; };
struct Tables {
    std::unordered_map<std::string,Attribute> attributes;
    std::unordered_map<std::string,Effect> effects;
    std::unordered_map<std::string,Potion> potions;
    std::unordered_map<std::string,std::string> fish;
    std::unordered_map<int,std::string> dyes;
    std::unordered_map<std::string,Nbt> lookup;
    std::unordered_map<std::string,Lines> details;
    std::vector<std::string> order;
    std::set<std::string> hostile, opEntities, opBlocks, eggs;
    Tables() {
        std::ifstream file("data/container_tooltips.tsv",std::ios::binary);
        if (!file) throw std::runtime_error("아이템 설명 표가 없습니다");
        for (std::string line; std::getline(file,line);) {
            std::istringstream in(line);
            std::string a,b,c;
            char kind=0;
            in>>kind>>a;
            switch (kind) {
            case 'A': { auto& v=attributes[a]; in>>v.name>>v.positive>>v.negative; break; }
            case 'P':
            case 'E': {
                in>>b;
                if (kind=='P') potions[a].name=b;
                else { effects[a].name=b; in>>effects[a].color; }
                while (in>>c) {
                    auto i=c.find(','), j=c.find(',',i+1);
                    auto id=c.substr(0,i);
                    int code=std::stoi(c.substr(i+1,j-i-1));
                    if (kind=='P') potions[a].effects.push_back({id,code,std::stoi(c.substr(j+1))});
                    else effects[a].modifiers.push_back({id,code,std::stod(c.substr(j+1))});
                }
                break;
            }
            case 'I': std::getline(in>>std::ws,b); details[a].push_back(C::fromNbt(parseSnbt(b))); break;
            case 'R': in>>b; std::getline(in>>std::ws,c); lookup.emplace(a+"/"+b,parseSnbt(c)); break;
            case 'F': in>>fish[a]; break;
            case 'D': in>>dyes[std::stoi(a)]; break;
            case 'O': order.push_back(a); break;
            case 'Y': in>>b>>c; if (b=="0") hostile.insert(a); if (c=="1") opEntities.insert(a); break;
            case 'B': opBlocks.insert(a); break;
            case 'G': eggs.insert(a); break;
            default: throw ProtocolError("아이템 설명 표 오류");
            }
        }
    }
};
const Tables& tables() { static const Tables data; return data; }
const Potion* potion(const Nbt& contents) {
    auto name=contents.type==Nbt::String ? contents.text : contents.string("potion");
    if (name.empty()) return nullptr;
    auto it=tables().potions.find(fullId(name));
    return it==tables().potions.end() ? nullptr : &it->second;
}
// 표시에는 소수점 아래 두 자리까지만 남긴다.
C amountText(double n) {
    char buffer[340];
    auto end=std::to_chars(buffer,buffer+sizeof(buffer),n,std::chars_format::fixed,2).ptr;
    if (std::isfinite(n)) {
        while (end>buffer && end[-1]=='0') --end;
        if (end>buffer && end[-1]=='.') --end;
    }
    return C::literal(std::string(buffer,end));
}
C durationText(int ticks,float scale,float tickRate) {
    if (ticks==-1) return tr("effect.duration.infinite");
    double seconds=std::floor(std::floor(float(ticks)*scale)/std::max(1.f,tickRate));
    int t=int(std::clamp(seconds,0.,2147483647.));
    char buf[32];
    if (t>=3600) std::snprintf(buf,sizeof(buf),"%02d:%02d:%02d",t/3600,t/60%60,t%60);
    else std::snprintf(buf,sizeof(buf),"%02d:%02d",t/60,t%60);
    return C::literal(buf);
}
} // namespace

static std::unordered_map<const Registries*,ItemTooltipContext>& contexts() {  // 접속마다 하나 (한 창에 여럿일 수 있다)
    static thread_local std::unordered_map<const Registries*,ItemTooltipContext> all;
    return all;
}
ItemTooltipContext& itemTooltipContext(const Registries& reg) { return contexts()[&reg]; }
void forgetItemTooltips(const Registries& reg) { contexts().erase(&reg); }

std::optional<Component> givenItemName(const ItemStack& s) {
    if (auto* c=s.component("minecraft:custom_name")) return C::fromNbt(*c);
    if (auto* book=s.component("minecraft:written_book_content")) {
        const auto& t=field(*book,"title");
        auto title=t.type==Nbt::String ? t.text : t.string("raw");
        if (!blank(title)) return C::literal(title);
    }
    return std::nullopt;
}

Component plainItemName(const ItemStack& s) {
    if (s.item=="minecraft:tipped_arrow" || s.item=="minecraft:potion" || s.item=="minecraft:splash_potion" || s.item=="minecraft:lingering_potion") {
        if (auto* contents=s.component("minecraft:potion_contents")) {
            auto* p=potion(*contents);
            return tr(translation("item",s.item)+".effect."+contents->string("custom_name",p ? p->name : "empty"));
        }
    } else if (s.item=="minecraft:compass" && s.component("minecraft:lodestone_tracker")) return tr("item.minecraft.lodestone_compass");
    else if (s.item=="minecraft:shield") {
        if (auto* color=s.component("minecraft:base_color")) return tr("item.minecraft.shield."+color->text);
    } else if (s.item=="minecraft:player_head") {
        const auto& profile=value(s,"minecraft:profile");
        if (profile.find("name") || profile.type==Nbt::String)
            return tr("block.minecraft.player_head.named",{C::literal(profile.string("name",profile.text))});
    }
    if (auto* c=s.component("minecraft:item_name")) return C::fromNbt(*c);
    return s.item.empty() || s.item=="minecraft:air" ? tr("block.minecraft.air") : C{};
}

Component itemName(const ItemStack& s) {
    auto given=givenItemName(s);
    return given ? std::move(*given) : plainItemName(s);
}

Component styledItemName(const ItemStack& s) {
    auto& rarity=value(s,"minecraft:rarity").text;
    int color=rarity=="epic" ? 13 : rarity=="rare" ? 11 : rarity=="uncommon" ? 14 : 15;
    if (!value(s,"minecraft:enchantments").fields.empty()) color=color==13 || color==11 ? 13 : 11;
    return tint(prefix("",itemName(s)),color,s.component("minecraft:custom_name")!=nullptr);
}

namespace {
struct Tooltip {
    const ItemStack& s;
    const Registries* reg;
    const ItemTooltipContext& ctx;
    bool advanced,creative;
    int depth;
    const Nbt& display=value(s,"minecraft:tooltip_display");
    const Tables& data=tables();
    Lines lines;
    bool shows(const char* key) const {
        if (display.i32("hide_tooltip")) return false;
        for (auto& name:field(display,"hidden_components").list) if (fullId(name.text)==key) return false;
        return true;
    }
    const Nbt& get(const char* key) const { return shows(key) ? value(s,key) : missing; }
    const Nbt& registry(const std::string& type,const std::string& id) const {
        if (id.empty()) return missing;
        if (reg) {
            auto key="minecraft:"+type;
            if (auto* v=reg->value(key,reg->id(key,id))) return *v;
        }
        auto it=data.lookup.find(type+"/"+fullId(id));
        return it==data.lookup.end() ? missing : it->second;
    }
    const Nbt& resolve(const std::string& type,const Nbt& n) const {
        return n.type==Nbt::String ? registry(type,n.text) : n;
    }
    void add(C c) { lines.push_back(std::move(c)); }
    void info(std::string key,Lines args={}) { add(gray(tr(std::move(key),std::move(args)))); }

    void modifier(const Modifier& m,bool equals,bool fromPotion) {
        if (!equals && m.amount==0) return;
        auto it=data.attributes.find(m.id);
        if (it==data.attributes.end()) return;
        const auto& a=it->second;
        double amount=m.amount*(m.op ? 100 : (!fromPotion && m.id=="minecraft:knockback_resistance") ? 10 : 1);
        auto key=std::string("attribute.modifier.")+(equals?"equals.":m.amount>0?"plus.":"take.")+std::to_string(m.op);
        auto c=tr(key,{amountText(equals?amount:std::abs(amount)),tr(a.name)});
        if (equals) add(tint(prefix(" ",std::move(c)),2));
        else add(tint(std::move(c),fromPotion ? (m.amount>0?9:12) : (m.amount>0?a.positive:a.negative)));
    }
    void attributes() {
        if (!shows("minecraft:attribute_modifiers")) return;
        const auto& list=value(s,"minecraft:attribute_modifiers").list;
        const auto& enchant=value(s,"minecraft:enchantments").fields;
        if (list.empty() && enchant.empty()) return;
        for (int i=0;i<=10;++i) {
            const auto& slot=wire::enumName("EquipmentSlotGroup",i);
            bool first=true;
            auto header=[&] {
                if (first) { add({}); info("item.modifiers."+slot); first=false; }
            };
            for (auto& attr:list) {
                if (attr.string("slot","any")!=slot) continue;
                const auto& show=field(attr,"display");
                if (show.string("type")=="hidden") continue;
                header();
                if (auto* v=show.find("value")) { add(C::fromNbt(*v)); continue; }
                auto id=attr.string("id"), op=attr.string("operation");
                double n=attr.number("amount");
                bool base=false;
                if (!depth && id=="minecraft:base_attack_damage") { base=true; n+=ctx.attackDamage; }
                if (!depth && id=="minecraft:base_attack_speed") { base=true; n+=ctx.attackSpeed; }
                modifier({attr.string("type"),op=="add_multiplied_total"?2:op=="add_multiplied_base"?1:0,n},base,false);
            }
            for (auto& [id,level]:enchant) {
                const auto& entry=registry("enchantment",id);
                const auto& slots=field(entry,"slots").list;
                if (std::none_of(slots.begin(),slots.end(),[&](auto& v){return v.text==slot;})) continue;
                for (auto& attr:field(field(entry,"effects"),"minecraft:attributes").list) {
                    header();
                    auto op=attr.string("operation");
                    modifier({attr.string("attribute"),op=="add_multiplied_total"?2:op=="add_multiplied_base"?1:0,
                              levelValue(field(attr,"amount"),level.i32())},false,false);
                }
            }
        }
    }
    void effects(const Nbt& n,bool stew=false,bool ominous=false) {
        std::vector<Modifier> mods;
        float scale=1;
        if (!stew && !ominous) if (auto* t=s.component("minecraft:potion_duration_scale")) scale=float(t->number());
        bool any=false;
        auto apply=[&](const Dose& dose) {
            auto it=data.effects.find(dose.id);
            if (it==data.effects.end()) return;
            any=true;
            const auto& effect=it->second;
            for (auto mod:effect.modifiers) {
                mod.amount*=dose.amplifier+1;
                mods.push_back(std::move(mod));
            }
            C line=tr(effect.name);
            if (dose.amplifier>0) line=tr("potion.withAmplifier",{line,tr("potion.potency."+std::to_string(dose.amplifier))});
            if (dose.duration==-1 || dose.duration>20) line=tr("potion.withDuration",{line,durationText(dose.duration,scale,ctx.tickRate)});
            add(tint(std::move(line),effect.color));
        };
        if (ominous) apply({"minecraft:bad_omen",n.i32(),120000});
        else {
            if (!stew) if (auto* p=potion(n)) for (const auto& d:p->effects) apply(d);
            for (const auto& v:(stew?n:field(n,"custom_effects")).list)
                apply({fullId(v.string("id")),v.i32("amplifier")&255,v.i32("duration",stew?160:0)});
        }
        if (!any) info("effect.none");
        if (!mods.empty()) {
            add({}); add(tint(tr("potion.whenDrank"),5));
            for (auto& mod:mods) modifier(mod,false,true);
        }
    }
    void enchantments(const Nbt& n) {
        if (n.fields.empty()) return;
        auto emit=[&](const std::string& id,int level) {
            const Nbt& entry=registry("enchantment",id);
            bool curse=entry.i32("curse")!=0;
            if (reg && reg->size("minecraft:enchantment")) curse=reg->tagged("minecraft:enchantment","minecraft:curse",reg->id("minecraft:enchantment",id));
            auto* desc=entry.find("description");
            auto line=tint(desc ? C::fromNbt(*desc) : tr(translation("enchantment",id)),curse?12:7);
            if (level!=1 || entry.i32("max_level")!=1) {
                line.extra.push_back(C::literal(" "));
                line.extra.push_back(tr("enchantment.level."+std::to_string(level)));
            }
            add(std::move(line));
        };
        const auto& order=ctx.enchantmentOrder.empty()?data.order:ctx.enchantmentOrder;
        for (auto& id:order) if (int level=n.i32(id);level>0) emit(id,level);
        for (auto& p:n.fields) if (std::find(order.begin(),order.end(),p.first)==order.end()) emit(p.first,p.second.i32());
    }
    void explosion(const Nbt& n,int count=0) {
        const std::string star="item.minecraft.firework_star.";
        auto shape=tr(star+"shape."+n.string("shape"));
        if (!count) add(gray(std::move(shape)));
        else if (count==1) info("item.minecraft.firework_rocket.single_star",{shape});
        else info("item.minecraft.firework_rocket.multiple_stars",{num(count),shape});
        auto detail=[&](C line) {
            line=gray(std::move(line));
            add(count ? prefix("  ",std::move(line)) : std::move(line));
        };
        for (bool fade:{false,true}) {
            const auto& colors=field(n,fade?"fade_colors":"colors");
            if (colors.list.empty() && colors.numbers.empty()) continue;
            C line;
            if (fade) { line=tr(star+"fade_to"); line.extra.push_back(C::literal(" ")); }
            bool first=true;
            auto color=[&](int rgb) {
                if (!first) line.extra.push_back(C::literal(", "));
                first=false;
                auto it=data.dyes.find(rgb);
                line.extra.push_back(tr(star+(it==data.dyes.end() ? "custom_color" : it->second)));
            };
            for (auto& rgb:colors.list) color(rgb.i32());
            for (auto rgb:colors.numbers) color(int(rgb));
            detail(std::move(line));
        }
        if (n.i32("has_trail")) detail(tr(star+"trail"));
        if (n.i32("has_twinkle")) detail(tr(star+"flicker"));
    }
    // 연속해서 같은 폭죽과 발사체만 한 줄에 모은다.
    void groups(const Nbt& n,bool rocket) {
        if (depth>=64) return;
        for (size_t i=0;i<n.list.size();) {
            const auto& entry=n.list[i++];
            int count=1;
            if (i<n.list.size()) {
                auto key=snbt(entry);
                while (i<n.list.size() && key==snbt(n.list[i])) { ++i; ++count; }
            }
            if (rocket) { explosion(entry,count); continue; }
            auto stack=itemFromNbt(entry);
            if (count==1) {
                auto name=styledItemName(stack);
                auto color=name.style.color;
                name.style.color.reset();
                auto bracket=tr("chat.square_brackets",{name});
                bracket.style.color=color;
                auto event=std::make_shared<Nbt>(entry);
                Nbt action;
                action.type=Nbt::String; action.text="show_item";
                event->fields.emplace_back("action",std::move(action));
                bracket.style.hoverEvent=event;
                add(tr("item.minecraft.crossbow.projectile.single",{bracket}));
            } else add(tr("item.minecraft.crossbow.projectile.multiple",{num(count),itemName(stack)}));
            Tooltip nested{stack,reg,ctx,false,false,depth+1};
            nested.details();
            for (auto& line:nested.lines) add(gray(prefix("  ",std::move(line))));
        }
    }
    void adventure(const Nbt& n,const char* key) {
        if (!n) return;
        add({}); info(key);
        std::vector<std::string> ids;
        auto predicate=[&](const Nbt& p) {
            auto& blocks=field(p,"blocks");
            if (blocks.type==Nbt::List) for (auto& b:blocks.list) ids.push_back(b.text);
            else if (!blocks.text.empty()) {
                if (blocks.text[0]!='#') ids.push_back(blocks.text);
                else if (reg) if (auto* tag=reg->tag("minecraft:block",blocks.text.substr(1)))
                    for (int i:*tag) ids.push_back(reg->name("minecraft:block",i));
            }
            return bool(blocks);
        };
        if (n.type==Nbt::List ? !std::all_of(n.list.begin(),n.list.end(),predicate) : !predicate(n)) {
            info("item.canUse.unknown");
            return;
        }
        std::set<std::string> seen;
        for (auto& id:ids) if (seen.insert(id).second) add(tint(tr(translation("block",id)),8));
    }
    void map(int id) {
        auto state=ctx.mapInfo ? ctx.mapInfo(id) : std::nullopt;
        if (!state) { info("filled_map.unknown"); return; }
        const Nbt& pp=value(s,"minecraft:map_post_processing");
        if (!pp && !s.component("minecraft:custom_name")) info("filled_map.id",{num(id)});
        if (state->second || pp.text=="lock") info("filled_map.locked");
        if (advanced) {
            int scale=std::clamp(state->first+(pp.text=="scale"),0,4);
            info("filled_map.scale",{num(1<<scale)});
            info("filled_map.level",{num(scale),num(4)});
        }
    }
    void contents(const Nbt& n) {
        std::array<const Nbt*,256> slots{};
        for (auto& p:n.list) {
            int i=p.i32("slot");
            if (i>=0 && i<256) slots[i]=p.find("item");
        }
        int total=0;
        for (auto* item:slots) if (item && ++total<=5) {
            auto stack=itemFromNbt(*item);
            add(tr("item.container.item_count",{num(stack.count),itemName(stack)}));
        }
        if (total>5) add(tint(tr("item.container.more_items",{num(total-5)}),-1,true));
    }
    void fish(const std::string& pattern) {
        auto& base=value(s,"minecraft:tropical_fish/base_color");
        auto& color=value(s,"minecraft:tropical_fish/pattern_color");
        std::string a=base?base.text:"white", b=color?color.text:"white";
        auto it=data.fish.find(pattern+","+a+","+b);
        if (it!=data.fish.end()) add(tint(tr(it->second),7,true));
        else {
            add(tint(tr("entity.minecraft.tropical_fish.type."+pattern),7,true));
            auto name=tr("color.minecraft."+a);
            if (a!=b) name.extra={C::literal(", "),tr("color.minecraft."+b)};
            add(tint(std::move(name),7,true));
        }
    }
    void description(const char* registryName,const Nbt& n) {
        if (!n) return;
        if (auto* text=resolve(registryName,n).find("description")) add(gray(C::fromNbt(*text)));
    }
    void sign(const Nbt& n,const char* key) {
        if (!n) return;
        const auto& messages=field(n,"messages").list;
        if (!n.i32("has_glowing_text") && n.string("color","black")=="black" && !n.find("filtered_messages")
            && std::all_of(messages.begin(),messages.end(),[](const Nbt& v){return v.type==Nbt::String && v.text.empty();})) return;
        info(key);
        for (auto& m:messages) add(prefix("  ",C::fromNbt(m)));
    }
    void details() {
        auto extra=data.details.find(s.item);
        if (extra!=data.details.end()) lines.insert(lines.end(),extra->second.begin(),extra->second.end());
        if (s.item=="minecraft:painting" && shows("minecraft:painting/variant")) {
            auto& variant=resolve("painting_variant",value(s,"minecraft:painting/variant"));
            if (variant) {
                for (auto key:{"title","author"}) if (auto* t=variant.find(key)) add(C::fromNbt(*t));
                add(tr("painting.dimensions",{num(variant.i32("width")),num(variant.i32("height"))}));
            } else if (creative) info("painting.random");
        }
        if (auto& n=get("minecraft:tropical_fish/pattern")) fish(n.text);
        description("instrument",get("minecraft:instrument"));
        if (auto& n=get("minecraft:map_id")) map(n.i32());
        if (auto& n=get("minecraft:bees")) info("container.beehive.bees",{num(int(n.list.size())),num(3)});
        if (get("minecraft:container_loot")) add(tr("item.container.loot_table.unknown"));
        if (auto& n=get("minecraft:container")) contents(n);
        int layer=0;
        for (auto& pat:get("minecraft:banner_patterns").list) {
            if (layer++==6) break;
            auto& entry=resolve("banner_pattern",field(pat,"pattern"));
            if (entry) info(entry.string("translation_key")+"."+pat.string("color"));
        }
        if (auto& n=get("minecraft:pot_decorations"); !n.fields.empty()) {
            add({});
            for (auto side:{"front","left","right","back"}) if (auto* item=n.find(side)) {
                auto name=itemName(itemFromNbt(*item)); name.extra.clear(); name.style={};
                add(gray(std::move(name)));
            }
        }
        if (auto& n=get("minecraft:written_book_content")) {
            auto author=n.string("author");
            if (!blank(author)) info("book.byAuthor",{C::literal(author)});
            info("book.generation."+std::to_string(n.i32("generation")));
        }
        groups(get("minecraft:charged_projectiles"),false);
        if (auto& n=get("minecraft:fireworks")) {
            if (int flight=n.i32("flight_duration")&255) info("item.minecraft.firework_rocket.flight_duration",{num(flight)});
            groups(field(n,"explosions"),true);
        }
        if (auto& n=get("minecraft:firework_explosion")) explosion(n);
        if (auto& n=get("minecraft:potion_contents")) effects(n);
        description("jukebox_song",get("minecraft:jukebox_playable"));
        if (auto& n=get("minecraft:trim")) {
            auto* mat=resolve("trim_material",field(n,"material")).find("description");
            auto* pat=resolve("trim_pattern",field(n,"pattern")).find("description");
            if (mat && pat) {
                info("item.minecraft.smithing_template.upgrade");
                C material=C::fromNbt(*mat), pattern=C::fromNbt(*pat);
                pattern.style=material.style.over(pattern.style);
                add(prefix(" ",std::move(pattern))); add(prefix(" ",std::move(material)));
            }
        }
        enchantments(get("minecraft:stored_enchantments"));
        enchantments(get("minecraft:enchantments"));
        if (auto& n=get("minecraft:dyed_color")) {
            if (advanced) {
                char buf[12];
                std::snprintf(buf,sizeof(buf),"#%06X",unsigned(n.i32()));
                info("item.color",{C::literal(buf)});
            } else add(tint(tr("item.dyed"),7,true));
        }
        if (auto& n=get("minecraft:profile"); n && !n.find("properties") && (n.type==Nbt::String || bool(n.find("name"))!=bool(n.find("id"))))
            info("component.profile.dynamic");
        for (auto& line:get("minecraft:lore").list) add(tint(C::fromNbt(line),5,true));
        if (auto& n=get("minecraft:sulfur_cube_content")) add(tint(tr("entity.minecraft.sulfur_cube.content",{itemName(itemFromNbt(n))}),7,true));
        attributes();
        if (get("minecraft:intangible_projectile")) info("item.intangible");
        if (get("minecraft:unbreakable")) add(tint(tr("item.unbreakable"),9));
        sign(get("minecraft:sign_text_front"),"sign.front_text");
        sign(get("minecraft:sign_text_back"),"sign.back_text");
        if (auto& n=get("minecraft:ominous_bottle_amplifier")) effects(n,false,true);
        if (auto& n=get("minecraft:suspicious_stew_effects"); creative && n) effects(n,true);
        auto honey=get("minecraft:block_state").string("honey_level");
        if (honey.size()==1 && honey[0]>='0' && honey[0]<='5') info("container.beehive.honey",{C::literal(honey),num(5)});
        if (ctx.peaceful && data.hostile.count(get("minecraft:entity_data").string("id"))) add(tint(tr("item.spawn_egg.peaceful"),12));
        if ((s.item=="minecraft:spawner" || s.item=="minecraft:trial_spawner") && shows("minecraft:block_entity_data")) {
            auto id=field(field(value(s,"minecraft:block_entity_data"),"SpawnData"),"entity").string("id");
            if (!id.empty()) info(translation("entity",id));
            else { add({}); info("block.minecraft.spawner.desc1"); add(prefix(" ",tint(tr("block.minecraft.spawner.desc2"),9))); }
        }
        adventure(get("minecraft:can_break"),"item.canBreak");
        adventure(get("minecraft:can_place_on"),"item.canPlace");
        if (advanced) {
            int damage=get("minecraft:damage").i32(), max=value(s,"minecraft:max_damage").i32();
            if (damage>0 && max>0 && !s.component("minecraft:unbreakable")) add(tr("item.durability",{num(std::max(0,max-damage)),num(max)}));
            add(tint(C::literal(s.item),8));
            if (!s.components.empty()) add(tint(tr("item.components",{num(int(s.components.size()))}),8));
        }
    }
    Lines build() {
        if (creative || !display.i32("hide_tooltip")) {
            add(styledItemName(s));
            details();
            if (reg && !reg->features.vanilla) add(tint(tr("item.disabled"),12));
        }
        if (ctx.gameMaster && ((!itemInfo(s.item).block.empty() && data.opBlocks.count(value(s,"minecraft:block_entity_data").string("id"))) ||
            (data.eggs.count(s.item) && data.opEntities.count(value(s,"minecraft:entity_data").string("id"))))) {
            add(tint(tr("item.op_warning.line1"),12)); lines.back().style.bold=true;
            add(tint(tr("item.op_warning.line2"),12)); add(tint(tr("item.op_warning.line3"),12));
        }
        return std::move(lines);
    }
};
} // namespace

std::vector<Component> itemTooltip(const ItemStack& s,bool advanced,const Registries* reg,bool creative) {
    static const ItemTooltipContext vanilla;
    return Tooltip{s,reg,reg?itemTooltipContext(*reg):vanilla,advanced,creative,0}.build();
}
} // namespace mc
