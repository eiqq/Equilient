#include "component.h"
#include "bidi.h"
#include "addons/addons.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <tuple>

namespace mc {
namespace {

constexpr std::string_view kColorNames[] = {"black", "dark_blue", "dark_green", "dark_aqua", "dark_red", "dark_purple", "gold", "gray",
                                            "dark_gray", "blue", "green", "aqua", "red", "light_purple", "yellow", "white"};
constexpr std::uint32_t kColors[] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                                     0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

[[noreturn]] void fail(const std::string& why) { throw ProtocolError("컴포넌트: " + why); }

bool same(const Nbt& a, const Nbt& b) {
    if (a.type != b.type || a.integer != b.integer || a.real != b.real || a.text != b.text || a.numbers != b.numbers ||
        a.list.size() != b.list.size() || a.fields.size() != b.fields.size()) return false;
    for (std::size_t i = 0; i < a.list.size(); i++)
        if (!same(a.list[i], b.list[i])) return false;
    return std::all_of(a.fields.begin(), a.fields.end(), [&](const auto& f) { const Nbt* o = b.find(f.first); return o && same(f.second, *o); });
}
template <class T>
bool sameValue(const std::shared_ptr<const T>& a, const std::shared_ptr<const T>& b) {
    return a == b || (a && b && *a == *b);
}
bool sameValue(const std::shared_ptr<const Nbt>& a, const std::shared_ptr<const Nbt>& b) { return a == b || (a && b && same(*a, *b)); }

// 자바 Float.toString, Double.toString: 되읽으면 같은 값이 되는 가장 짧은 숫자. 1e-3 이상 1e7 미만만 소수로 적는다
template <class F>
std::string javaNumber(F v) {
    if (std::isnan(v)) return "NaN";
    const std::string sign = std::signbit(v) ? "-" : "";
    if (std::isinf(v)) return sign + "Infinity";
    if (v == 0) return sign + "0.0";
    char buf[64];
    const std::string s(buf, std::to_chars(buf, buf + sizeof buf, std::abs(v), std::chars_format::scientific).ptr);  // 1.25e-05
    const std::size_t e = s.find('e');
    const int exponent = std::stoi(s.substr(e + 1));
    std::string digits = s.substr(0, 1) + (e > 2 ? s.substr(2, e - 2) : "");
    const auto split = [&](std::size_t at) { return sign + digits.substr(0, at) + "." + (digits.size() > at ? digits.substr(at) : "0"); };
    if (exponent < -3 || exponent >= 7) return split(1) + "E" + std::to_string(exponent);
    if (exponent < 0) return sign + "0." + std::string(std::size_t(-exponent - 1), '0') + digits;
    digits.resize(std::max(digits.size(), std::size_t(exponent) + 1), '0');
    return split(std::size_t(exponent) + 1);
}

// JSON 도 NBT 로 바꿔 한 길로 읽는다. 참/거짓은 숫자와 구별해야 해서 text 에 "true" 를 함께 적는다
Nbt toNbt(const Json& j) {
    Nbt n;
    switch (j.type) {
        case Json::Type::Null: break;
        case Json::Type::Bool: n.type = Nbt::Byte, n.integer = j.boolean(), n.text = j.boolean() ? "true" : "false"; break;
        case Json::Type::String: n.type = Nbt::String, n.text = j.string(); break;
        case Json::Type::Number: {
            const double v = j.number();
            if (std::abs(v) < 9e18 && v == double(std::int64_t(v))) n.type = Nbt::Long, n.integer = std::int64_t(v);
            else n.type = double(float(v)) == v ? Nbt::Float : Nbt::Double, n.real = v;
            break;
        }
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

struct Decoder {  // ComponentSerialization.CODEC
    bool json;

    // 종류가 섞인 NBT 목록의 원소는 {"": 값} 으로 싸여 온다 (ListTag.tryUnwrap)
    const Nbt& item(const Nbt& n) const { return !json && n.type == Nbt::Compound && n.fields.size() == 1 && n.fields[0].first.empty() ? n.fields[0].second : n; }
    static const Nbt* text(const Nbt& n, std::string_view key) {
        const Nbt* v = n.find(key);
        return v && v->type == Nbt::String ? v : nullptr;
    }
    static const std::string& string(const Nbt& n) { return n.type == Nbt::String ? n.text : (fail("글자가 아님"), n.text); }
    bool isBool(const Nbt& n) const { return json ? n.type == Nbt::Byte : n.isNumber(); }
    bool boolean(const Nbt& n) const { return isBool(n) ? n.number() != 0 : (fail("참/거짓이 아님"), false); }
    static std::string identifier(const Nbt& n) {
        const auto [ns, path] = splitId(string(n));
        if (ns == ".." || !validNamespace(ns) || !validPath(path)) fail("이름이 잘못됨 " + n.text);
        return ns + ":" + path;
    }

    static std::uint32_t color(const std::string& s) {
        if (s.substr(0, 1) == "#") {
            const std::size_t from = s.substr(1, 1) == "+" ? 2 : 1;  // 자바 parseInt 는 + 를 받는다
            std::uint32_t v = 0;
            const auto r = std::from_chars(s.data() + from, s.data() + s.size(), v, 16);
            if (r.ec == std::errc() && r.ptr == s.data() + s.size() && v <= 0xFFFFFF) return v;
        }
        for (int i = 0; i < 16; i++)
            if (s == kColorNames[i]) return kColors[i];
        fail("모르는 색 " + s);
    }
    std::uint32_t argb(const Nbt& n) const {
        if (n.isNumber() && !(json && isBool(n))) return n.type >= Nbt::Float ? std::uint32_t(int(std::clamp(n.real, -2147483648.0, 2147483647.0))) : std::uint32_t(n.integer);
        if (n.type != Nbt::List || n.list.size() != 4) fail("그림자 색이 잘못됨");
        std::uint32_t c[4];
        for (std::size_t i = 0; i < 4; i++) {
            const Nbt& v = item(n.list[i]);
            if (!v.isNumber()) fail("그림자 색이 잘못됨");
            c[i] = std::uint32_t(int(std::floor(float(v.number()) * 255.0f))) & 255;
        }
        return c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
    }

    Style style(const Nbt& n) const {
        Style s;
        if (const Nbt* v = n.find("color")) s.color = color(string(*v));
        if (const Nbt* v = n.find("shadow_color")) s.shadowColor = argb(*v);
        constexpr std::pair<const char*, std::optional<bool> Style::*> flags[] = {
            {"bold", &Style::bold}, {"italic", &Style::italic}, {"underlined", &Style::underlined}, {"strikethrough", &Style::strikethrough}, {"obfuscated", &Style::obfuscated}};
        for (const auto& [name, field] : flags)
            if (const Nbt* v = n.find(name)) s.*field = boolean(*v);
        constexpr std::pair<const char*, std::shared_ptr<const Nbt> Style::*> events[] = {{"click_event", &Style::clickEvent}, {"hover_event", &Style::hoverEvent}};
        for (const auto& [name, field] : events)
            if (const Nbt* v = n.find(name)) {
                if (v->type != Nbt::Compound) fail(std::string(name) + " 가 잘못됨");
                s.*field = std::make_shared<const Nbt>(*v);
            }
        if (const Nbt* v = n.find("insertion")) s.insertion = string(*v);
        if (const Nbt* v = n.find("font")) s.font = std::make_shared<const FontDescription>(FontDescription{FontDescription::Resource, identifier(*v), {}, {}, true});
        return s;
    }

    // 번역 인자는 숫자와 글자를 그대로 받고, 자바 toString 모양으로 적는다
    Component argument(const Nbt& n) const {
        if (!n.isNumber()) return component(n);
        return Component::literal(!n.text.empty() ? n.text : n.type == Nbt::Float ? javaNumber(float(n.real)) : n.type == Nbt::Double ? javaNumber(n.real) : std::to_string(n.integer));
    }

    // kind 의 필드가 제대로 있으면 c 를 채우고 참
    bool contents(const Nbt& n, std::string_view kind, Component& c) const {
        constexpr std::tuple<std::string_view, const char*, Component::Type> simple[] = {
            {"text", "text", Component::Text}, {"translatable", "translate", Component::Translate}, {"keybind", "keybind", Component::Keybind}, {"selector", "selector", Component::Selector}};
        for (const auto& [name, field, type] : simple) {
            if (kind != name) continue;
            const Nbt* v = text(n, field);
            if (!v) return false;
            c.type = type, c.text = v->text;
            if (type != Component::Translate) return true;
            if (const Nbt* f = text(n, "fallback")) c.fallback = f->text;
            if (const Nbt* with = n.find("with")) {
                const bool array = with->type == Nbt::ByteArray || with->type == Nbt::IntArray || with->type == Nbt::LongArray;  // NbtOps.getList 는 숫자 배열도 목록으로 읽는다
                if (with->type != Nbt::List && !array) fail("with 가 목록이 아님");
                for (const auto number : with->numbers) c.with.push_back(Component::literal(std::to_string(number)));
                for (const Nbt& a : with->list) c.with.push_back(argument(item(a)));
            }
            return true;
        }
        if (kind == "score" || kind == "nbt") {
            const Nbt* score = n.find("score");
            c.type = Component::Nothing;
            return kind == "score" ? score && text(*score, "name") && text(*score, "objective") : text(n, "nbt") && (text(n, "entity") || text(n, "block") || text(n, "storage"));
        }
        if (kind != "object") return false;
        const Nbt *which = n.find("object"), *sprite = n.find("sprite"), *player = n.find("player");
        auto d = std::make_shared<FontDescription>();
        if (sprite && (!which || which->text == "atlas")) {
            const Nbt* atlas = n.find("atlas");
            d->kind = FontDescription::AtlasSprite, d->sprite = identifier(*sprite), d->id = atlas ? identifier(*atlas) : "minecraft:blocks";
        } else if (player && (player->type == Nbt::String || player->type == Nbt::Compound) && (!which || which->text == "player")) {
            const Nbt* hat = n.find("hat");
            d->kind = FontDescription::PlayerSprite, d->hat = !hat || boolean(*hat);
            if (player->type == Nbt::String) d->profile.type = Nbt::Compound, d->profile.fields.emplace_back("name", *player);
            else d->profile = *player;
        } else {
            return false;
        }
        c.type = Component::Object, c.object = std::move(d);
        return true;
    }

    Component component(const Nbt& n) const {
        if (n.type == Nbt::String) return Component::literal(n.text);
        if (n.type == Nbt::List && !n.list.empty()) {
            Component first = component(item(n.list[0]));
            for (std::size_t i = 1; i < n.list.size(); i++) first.extra.push_back(component(item(n.list[i])));
            return first;
        }
        if (n.type != Nbt::Compound) fail("글자, 목록, 묶음이 아님");
        Component c;
        constexpr std::string_view kinds[] = {"text", "translatable", "keybind", "score", "selector", "nbt", "object"};
        const Nbt* type = n.find("type");
        if (type ? !contents(n, string(*type), c) : std::none_of(std::begin(kinds), std::end(kinds), [&](std::string_view k) { return contents(n, k, c); })) fail("내용이 없음");
        if (const Nbt* extra = n.find("extra")) {
            if (extra->type != Nbt::List || extra->list.empty()) fail("extra 가 잘못됨");
            for (const Nbt& e : extra->list) c.extra.push_back(component(item(e)));
        }
        c.style = style(n);
        return c;
    }
};

struct Flattener {
    const Language& language;
    std::vector<TextPart> out;
    std::size_t parts = 0, length = 0;

    // FormattedText.visit, Component.getString: 26.4 는 조각 65,536개, 글자 1,048,576개에서 멈춘다. 번역문 속에 번역문을 겹쳐 끝없이 불어나는 글을 막는다
    bool full() const { return MC >= 260400 && (parts > 65536 || length > 1048576); }
    void add(const Style& style, std::string_view text) {
        parts++, length += text.size();
        if (!text.empty() && !full()) out.push_back({style, utf16(text)});
    }

    void visit(const Component& c, const Style& parent) {
        if (full()) return;
        const Style style = c.style.over(parent);
        switch (c.type) {
            case Component::Text:
            case Component::Selector: add(style, c.text); break;
            case Component::Translate: {
                const auto found = language.entries.find(c.text);
                const std::string& format = found != language.entries.end() ? found->second : c.fallback ? *c.fallback : c.text;
                const auto start = out.size();
                if (fill(c, format, style)) break;
                out.erase(out.begin() + std::ptrdiff_t(start), out.end());  // 형식이 하나라도 이상하면 번역문을 그대로 보여 준다
                add(style, format);
                break;
            }
            case Component::Keybind: visit(language.keybind ? language.keybind(c.text) : Component::translatable(c.text), style); break;
            case Component::Object: {
                Style s = style;
                s.font = c.object;
                parts++;
                out.push_back({std::move(s), u"\uFFFC"});
                break;
            }
            case Component::Nothing: parts++; break;
        }
        for (const Component& e : c.extra) visit(e, style);
    }

    // TranslatableContents.decomposeTemplate: %s, %1$s, %% 만 안다
    bool fill(const Component& c, const std::string& format, const Style& style) {
        std::size_t next = 0;
        for (std::size_t at = 0; at < format.size();) {
            const std::size_t percent = std::min(format.find('%', at), format.size());
            if (percent > at) add(style, std::string_view(format).substr(at, percent - at));
            if (percent == format.size()) break;
            std::size_t p = percent + 1, end = p, number = 0;
            for (; format[end] >= '0' && format[end] <= '9'; end++) number = std::min<std::size_t>(number * 10 + std::size_t(format[end] - '0'), 1u << 30);
            const bool numbered = end > p && format[end] == '$';
            if (numbered) p = end + 1;
            if (format[p] == 's') {
                const std::size_t index = numbered ? number - 1 : next++;
                if (index >= c.with.size()) return false;
                visit(c.with[index], style);
            } else if (format[p] == '%' && !numbered) {
                add(style, "%");
            } else {
                return false;
            }
            at = p + 1;
        }
        return true;
    }
};

// Language.loadFromJson: %d, %1$d, %.2f 같은 것을 %s, %1$s 로 바꾼다
std::string onlyStringFormats(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); i++) {
        out += s[i];
        if (s[i] != '%') continue;
        const auto digit = [&](std::size_t p) { return s[p] >= '0' && s[p] <= '9'; };
        std::size_t p = i + 1, group = i + 1;
        while (digit(p)) p++;
        if (p > i + 1 && s[p] == '$') group = ++p;
        while (digit(p) || s[p] == '.') p++;
        if (s[p] != 'd' && s[p] != 'f') continue;
        out += s.substr(i + 1, group - i - 1) + "s";
        i = p;
    }
    return out;
}

}  // namespace

bool operator==(const FontDescription& a, const FontDescription& b) {
    return a.kind == b.kind && a.id == b.id && a.sprite == b.sprite && a.hat == b.hat && same(a.profile, b.profile);
}

bool operator==(const Style& a, const Style& b) {
    return a.color == b.color && a.shadowColor == b.shadowColor && a.bold == b.bold && a.italic == b.italic && a.underlined == b.underlined &&
           a.strikethrough == b.strikethrough && a.obfuscated == b.obfuscated && a.insertion == b.insertion && sameValue(a.font, b.font) &&
           sameValue(a.clickEvent, b.clickEvent) && sameValue(a.hoverEvent, b.hoverEvent);
}

Style Style::over(const Style& parent) const {
    Style s = *this;
    const auto fill = [](auto& mine, const auto& theirs) { if (!mine) mine = theirs; };
    fill(s.color, parent.color), fill(s.shadowColor, parent.shadowColor), fill(s.bold, parent.bold), fill(s.italic, parent.italic);
    fill(s.underlined, parent.underlined), fill(s.strikethrough, parent.strikethrough), fill(s.obfuscated, parent.obfuscated);
    fill(s.clickEvent, parent.clickEvent), fill(s.hoverEvent, parent.hoverEvent), fill(s.insertion, parent.insertion), fill(s.font, parent.font);
    return s;
}

void Style::applyLegacy(char16_t code) {
    if (code >= u'A' && code <= u'Z') code = char16_t(code + 32);
    switch (code) {
        case u'k': obfuscated = true; return;
        case u'l': bold = true; return;
        case u'm': strikethrough = true; return;
        case u'n': underlined = true; return;
        case u'o': italic = true; return;
        default: break;
    }
    const int i = code >= u'0' && code <= u'9' ? code - u'0' : code >= u'a' && code <= u'f' ? code - u'a' + 10 : -1;
    if (i < 0) return;
    color = kColors[i];
    obfuscated = bold = strikethrough = underlined = italic = false;  // 색은 꾸밈을 지운다
}

Component Component::literal(std::string text) {
    Component c;
    c.text = std::move(text);
    return c;
}

Component Component::translatable(std::string key, std::vector<Component> with) {
    Component c;
    c.type = Translate, c.text = std::move(key), c.with = std::move(with);
    return c;
}

Component Component::head(const Uuid& id) {
    auto d = std::make_shared<FontDescription>();
    Nbt who;
    who.type = Nbt::IntArray;
    for (std::size_t i = 0; i < 16; i += 4) who.numbers.push_back(std::int32_t(std::uint32_t(id[i]) << 24 | std::uint32_t(id[i + 1]) << 16 | std::uint32_t(id[i + 2]) << 8 | id[i + 3]));
    d->kind = FontDescription::PlayerSprite, d->profile.type = Nbt::Compound, d->profile.fields.emplace_back("id", std::move(who));
    Component c;
    c.type = Object, c.object = std::move(d);
    return c;
}

Component Component::fromNbt(const Nbt& nbt) { return Decoder{false}.component(nbt); }
Component Component::fromJson(const Json& json) { return Decoder{true}.component(toNbt(json)); }

Language Language::load(const Resources& resources, const std::string& code) {
    Language out;
    // 바닐라는 이름공간을 자바 HashMap 순서로 읽는다. 두 이름공간에 같은 키가 있으면 나중에 읽은 것이 남는다.
    // 표의 크기는 lang 이 없는 것까지 모든 이름공간의 수로 정해진다
    std::vector<std::pair<std::uint32_t, std::string>> namespaces;
    for (const std::string& id : resources.list("lang", ".json")) {
        const std::string ns = splitId(id).first;
        std::uint32_t h = 0;
        for (const char c : ns) h = h * 31 + std::uint8_t(c);
        namespaces.emplace_back(h ^ h >> 16, ns);
    }
    std::sort(namespaces.begin(), namespaces.end());
    namespaces.erase(std::unique(namespaces.begin(), namespaces.end()), namespaces.end());
    std::uint32_t buckets = 16;
    for (const std::size_t all = resources.namespaces(); all > buckets * 3 / 4;) buckets *= 2;
    std::stable_sort(namespaces.begin(), namespaces.end(), [&](const auto& a, const auto& b) { return (a.first & (buckets - 1)) < (b.first & (buckets - 1)); });

    for (const std::string& language : code == "en_us" ? std::vector<std::string>{code} : std::vector<std::string>{"en_us", code}) {
        bool any = false;
        for (const auto& [hash, ns] : namespaces) {
            std::size_t builtIn = 0, at = 0;
            for (const std::string& file : resources.readStack(ns + ":lang/" + language + ".json", &builtIn)) {
                any = true;
                bool own = at++ < builtIn;
                if constexpr (MC < 260400) own = true;
                const Json json = Json::parse(file, true);
                for (const auto& [key, v] : json.fields())
                    // ClientLanguage.NON_REPLACEABLE_PREFIXES: 서버가 띄운 화면이라는 알림은 팩이 바꾸지 못한다
                    if (own || (key.compare(0, 19, "menu.custom_options") != 0 && key.compare(0, 23, "menu.custom_screen_info") != 0)) out.entries[key] = onlyStringFormats(v.word());
            }
        }
        if (!any && language == "en_us") throw std::runtime_error("언어 파일이 없음: en_us");  // 모르는 언어면 바닐라처럼 영어로 둔다
    }

    // 우리가 더한 글. 팩이 같은 키에 번역을 넣으면 그것을 쓴다
    static const addons::Text kOurs[] = {
        {"key.category.equilient", "Equilient", "Equilient"},
        {"key.equilient.zoom", "Zoom (hold)", "줌 (누르고 있기)"},
        {"options.equilient", "Equilient...", "Equilient..."},
        {"options.equilient.chat", "Chat", "채팅"},
        {"options.equilient.chatHistory", "Longer chat history", "긴 채팅 기록"},
        {"options.equilient.chatHistory.tooltip", "Keeps 16,384 lines of chat instead of 100.", "채팅을 100줄이 아니라 16,384줄까지 남겨 둡니다."},
        {"options.equilient.zooming", "Zoom", "줌"},
        {"options.equilient.zoomKey", "Zoom key", "줌 키"},
        {"options.equilient.zoom", "Zoom strength", "줌 배율"},
        {"options.equilient.zoom.tooltip", "How far the key zooms in. Scroll while holding it to change this for the moment.", "키를 눌렀을 때 확대하는 배율입니다. 누른 채로 휠을 돌리면 그동안만 바뀝니다."},
    };
    const auto add = [&](const addons::Text& t) { out.entries.emplace(t.key, code == "ko_kr" ? t.words.hangul : t.words.english); };
    for (const addons::Text& t : kOurs) add(t);
    for (const addons::Addon* a : addons::active()) for (const addons::Text& t : a->texts) add(t);

    // DeprecatedTranslationsInfo: 옛 키를 지우거나 이름을 바꾼다. 팩이 덮어써도 게임에 든 것만 본다
    const auto stack = resources.readStack("lang/deprecated.json");
    if (stack.empty()) return out;
    const Json deprecated = Json::parse(stack.front(), true);
    for (const Json& key : deprecated.at("removed").items()) out.entries.erase(key.string());
    for (const auto& [from, to] : deprecated.at("renamed").fields()) {
        const auto old = out.entries.find(from);
        if (old == out.entries.end()) {
            out.entries.erase(to.string());
        } else {
            std::string value = std::move(old->second);
            out.entries.erase(old);
            out.entries[to.string()] = std::move(value);
        }
    }
    return out;
}

std::vector<TextPart> flatten(const Component& component, const Language& language) {
    Flattener f{language, {}, 0, 0};
    f.visit(component, {});
    return std::move(f.out);
}

StyledText visualOrder(const std::vector<TextPart>& parts, bool plain) {
    if (Language::rightToLeft || (!plain && std::any_of(parts.begin(), parts.end(), [](const TextPart& p) { return turnsText(p.text); })))
        if (auto turned = bidi(parts, Language::rightToLeft)) return std::move(*turned);
    StyledText out;
    for (const TextPart& part : parts)
        decompose(part.text, part.style, part.style, [&](int, const Style& style, char32_t c) {
            if (out.empty() || !(out.back().style == style)) out.push_back({style, {}});
            out.back().text += c;
            return true;
        });
    return out;
}

bool decompose(std::u16string_view text, Style style, const Style& reset, const std::function<bool(int, const Style&, char32_t)>& sink) {
    for (std::size_t i = 0; i < text.size(); i++) {
        const char16_t c = text[i], next = i + 1 < text.size() ? text[i + 1] : u'\0';
        if (c == u'\u00A7') {
            if (i + 1 == text.size()) break;
            if (next == u'r' || next == u'R') style = reset;
            else style.applyLegacy(next);
            i++;
        } else if (c >= 0xD800 && c < 0xDC00 && next >= 0xDC00 && next < 0xE000) {
            if (!sink(int(i++), style, 0x10000 + ((char32_t(c) - 0xD800) << 10) + (char32_t(next) - 0xDC00))) return false;
        } else if (!sink(int(i), style, c >= 0xD800 && c < 0xE000 ? 0xFFFD : c)) {
            return false;
        }
    }
    return true;
}

std::u32string utf32(std::string_view s) {
    std::u32string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto b = std::uint8_t(s[i]);
        const std::size_t more = b < 0x80 ? 0 : b >> 5 == 6 ? 1 : b >> 4 == 14 ? 2 : b >> 3 == 30 ? 3 : 9;
        char32_t c = more == 0 ? b : b & (0x3Fu >> more);
        bool good = i + more < s.size();
        for (std::size_t k = 1; good && k <= more; k++) {
            good = (std::uint8_t(s[i + k]) & 0xC0) == 0x80;
            c = c << 6 | (std::uint8_t(s[i + k]) & 0x3F);
        }
        good = good && c < 0x110000;
        out += good ? c : 0xFFFD;
        i += good ? more + 1 : 1;
    }
    return out;
}

static _locale_t plainLocale() {
    static const _locale_t locale = _create_locale(LC_CTYPE, "en-US");
    return locale;
}
char16_t lowerCase(char16_t c) { return c < 128 ? char16_t(c >= u'A' && c <= u'Z' ? c + 32 : c) : char16_t(_towlower_l(wint_t(c), plainLocale())); }
char16_t upperCase(char16_t c) { return c < 128 ? char16_t(c >= u'a' && c <= u'z' ? c - 32 : c) : char16_t(_towupper_l(wint_t(c), plainLocale())); }

std::u16string utf16(std::string_view s) {
    std::u16string out;
    for (const char32_t c : utf32(s)) {
        if (c >= 0x10000) out += {char16_t(0xD7C0 + (c >> 10)), char16_t(0xDC00 | (c & 0x3FF))};
        else out += char16_t(c);
    }
    return out;
}

std::string plainText(const Component& c, const Language& language) {
    std::string out;
    for (const TextPart& part : flatten(c, language)) {
        for (std::size_t i = 0; i < part.text.size(); i++) {  // UTF-16 을 UTF-8 로
            char32_t code = part.text[i];
            if (code >= 0xd800 && code < 0xdc00 && i + 1 < part.text.size()) code = 0x10000 + ((code - 0xd800) << 10) + (part.text[++i] - 0xdc00);
            if (code < 0x80) out += char(code);
            else if (code < 0x800) out += char(0xc0 | code >> 6), out += char(0x80 | (code & 63));
            else if (code < 0x10000) out += char(0xe0 | code >> 12), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
            else out += char(0xf0 | code >> 18), out += char(0x80 | (code >> 12 & 63)), out += char(0x80 | (code >> 6 & 63)), out += char(0x80 | (code & 63));
        }
    }
    return out;
}

}  // namespace mc
