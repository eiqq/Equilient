#include "options.h"
#include "addons/addons.h"
#include "json.h"
#include "version.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <unordered_map>

namespace mc {
namespace {

// 순서, 기본값, 범위와 프리셋은 Lobby.java가 실제 Options.save와 코덱에서 뽑는다.
struct Field {
    std::string name, initial, kind, caption;
    std::vector<std::string> choices, presets;
    std::size_t index = 0;
    bool ours = false, extra = false;  // 바닐라에 없는 것, 그 가운데 애드온의 것 (Options::extras)
    int letters = 0;
    bool secret = false;
    int mask = 0, sound = -1, key = -1, toggle = -1;
    int Options::*integer = nullptr;
    float Options::*real = nullptr;
    double Options::*number = nullptr;
    bool Options::*flag = nullptr;
};

std::vector<std::string> split(const std::string& s, char delimiter) {
    std::vector<std::string> out;
    for (std::size_t i = 0;;) {
        auto j = s.find(delimiter, i);
        out.emplace_back(s.substr(i, j - i));
        if (j == std::string::npos) return out;
        i = j + 1;
    }
}

template<class F>
void readTable(const char* name, F line) {
    std::string path = std::string("data/lobby_") + name + ".tsv";
    std::ifstream f(std::filesystem::u8path(path));
    if (!f) throw std::runtime_error(path);
    for (std::string s; std::getline(f, s);) if (!s.empty()) line(split(s, '\t'));
}

std::string quote(const std::string& input);
struct OptionTable {
    struct Private {
        decltype(addons::Setting::secret) file = nullptr;
        std::vector<std::size_t> fields;
    };
    std::map<std::string, Private> secrets;
    std::vector<Field> fields;
    std::unordered_map<std::string, std::size_t> ids;
    Field& at(const std::string& name) { return fields.at(ids.at(name)); }
    const Field* lookup(const std::string& name) const {
        auto it = ids.find(name);
        return it == ids.end() ? nullptr : &fields[it->second];
    }
    OptionTable() {
        int part = 0, sound = 0;
        const KeyBinds keys;
        readTable("options", [&](const auto& row) {
            Field f;
            f.index = fields.size();
            f.name = row.at(0);
            f.initial = row.at(1);
            if (f.name.compare(0, 4, "key_") == 0) f.key = keys.find(f.name.substr(4));
            if (f.name.compare(0, 10, "modelPart_") == 0) f.mask = 1 << part++;
            if (f.name.compare(0, 14, "soundCategory_") == 0) f.sound = sound++;
            ids.emplace(f.name, f.index);
            fields.push_back(std::move(f));
        });
        const auto ours = [&](std::string name, std::string initial) -> Field& {
            Field f;
            f.index = fields.size(), f.name = name, f.initial = std::move(initial), f.ours = true;
            ids.emplace(std::move(name), f.index);
            return fields.emplace_back(std::move(f));
        };
        for (int i = 0; i < keys.size(); i++) if (!ids.count("key_" + keys[i].name)) ours("key_" + keys[i].name, KeyBinds::name(keys[i].defaultKey)).key = i;  // 애드온이 더한 키
        ours("equilient.moreChatHistory", "false").flag = &Options::moreChatHistory;
        Field& zoom = ours("equilient.zoom", "4");
        zoom.integer = &Options::zoomStrength, zoom.kind = "int", zoom.choices = {"2", "10"};
        for (const addons::Addon* a : addons::active()) for (const addons::Setting& s : a->settings) {
            if (s.kind == addons::Setting::Header || s.kind == addons::Setting::KeyRow || s.kind == addons::Setting::ButtonRow) continue;
            if (s.kind == addons::Setting::TextRow) {
                auto& f = ours(std::string("equilient.") + s.id, quote(s.initialText));
                f.letters = s.most;
                if (s.secret) {
                    f.secret = true;
                    auto& group = secrets[a->id];
                    group.file = s.secret;
                    group.fields.push_back(f.index);
                }
                continue;
            }
            const bool two = s.kind == addons::Setting::Toggle;
            Field& f = ours(std::string("equilient.") + s.id, two ? s.initial ? "true" : "false" : std::to_string(s.initial));
            f.extra = true;
            if (!two) f.kind = "int", f.choices = {std::to_string(s.least), std::to_string(s.most)};
        }
        readTable("controls", [&](const auto& row) {
            auto& f = at(row.at(0));
            f.caption = row.at(1);
            f.kind = row.at(2);
            if (!row.at(3).empty()) f.choices = split(row[3], '|');
            if (f.name.compare(0, 6, "toggle") == 0) f.toggle = keys.find(f.caption);
        });
        readTable("presets", [&](const auto& row) {
            at(row.at(0)).presets.assign(row.begin() + 1, row.end());
        });
        // 자주 읽는 값만 구조체에 바로 둔다.
#define INT(x) at(#x).integer = &Options::x
        INT(renderDistance); INT(biomeBlendRadius); INT(mipmapLevels); INT(weatherRadius); INT(cloudRange); INT(prioritizeChunkUpdates);
        INT(menuBackgroundBlurriness); INT(guiScale); INT(maxAnisotropyBit); INT(textureFiltering);
        INT(simulationDistance); INT(debugGuiScale); INT(maxFps); INT(particles); INT(chatVisibility); INT(attackIndicator); INT(sprintWindow);
#undef INT
#define REAL(x) at(#x).real = &Options::x
        REAL(gamma); REAL(glintStrength); REAL(glintSpeed); REAL(chunkSectionFadeInTime); REAL(entityDistanceScaling);
        REAL(screenEffectScale); REAL(fovEffectScale); REAL(darknessEffectScale); REAL(damageTiltStrength);
#undef REAL
#define NUMBER(x) at(#x).number = &Options::x
        NUMBER(panoramaScrollSpeed); NUMBER(mouseSensitivity); NUMBER(mouseWheelSensitivity);
        NUMBER(chatOpacity); NUMBER(chatLineSpacing); NUMBER(textBackgroundOpacity); NUMBER(chatHeightFocused);
        NUMBER(chatHeightUnfocused); NUMBER(chatDelay); NUMBER(chatScale); NUMBER(chatWidth); NUMBER(notificationDisplayTime);
#undef NUMBER
#define FLAG(x) at(#x).flag = &Options::x
        FLAG(ao); FLAG(cutoutLeaves); FLAG(bobView); FLAG(entityShadows); FLAG(vignette);
        FLAG(hideSplashTexts); FLAG(hideServerAddress); FLAG(skipMultiplayerWarning); FLAG(joinedFirstServer);
        FLAG(enableVsync); FLAG(fullscreen); FLAG(exclusiveFullscreen); FLAG(forceUnicodeFont); FLAG(japaneseGlyphVariants);
        FLAG(improvedTransparency); FLAG(reducedDebugInfo); FLAG(showSubtitles); FLAG(directionalAudio);
        FLAG(autoJump); FLAG(rotateWithMinecart); FLAG(operatorItemsTab); FLAG(autoSuggestions);
        FLAG(chatColors); FLAG(chatLinks); FLAG(chatLinksPrompt); FLAG(onlyShowSecureChat); FLAG(saveChatDrafts);
        FLAG(invertXMouse); FLAG(invertYMouse); FLAG(highContrast); FLAG(highContrastBlockOutline);
        FLAG(backgroundForChatOnly); FLAG(advancedItemTooltips); FLAG(pauseOnLostFocus); FLAG(allowServerListing);
#if MC >= 260400
        FLAG(improvedFog);
#endif
#undef FLAG
        at("hideLightningFlashes").flag = &Options::hideLightningFlash;
        at("discrete_mouse_scroll").flag = &Options::discreteMouseScroll;
    }
};

const OptionTable& table() {
    static const OptionTable t;
    return t;
}

std::string quote(const std::string& input) {
    // Gson은 JSON 안의 HTML 특수 문자도 이스케이프한다.
    constexpr char hex[] = "0123456789abcdef";
    std::string out = "\"";
    for (std::size_t i = 0; i < input.size(); ++i) {
        auto c = static_cast<unsigned char>(input[i]);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 32 || c == '<' || c == '>' || c == '&' || c == '=' || c == '\'') {
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else if (c == 0xe2 && (input.compare(i, 3, "\xe2\x80\xa8") == 0 || input.compare(i, 3, "\xe2\x80\xa9") == 0)) {
                out += static_cast<unsigned char>(input[i + 2]) == 0xa8 ? "\\u2028" : "\\u2029";
                i += 2;
            } else out += char(c);
        }
    }
    return out + '"';
}

std::string list(const std::vector<std::string>& packs) {
    std::string out = "[";
    for (const auto& s : packs) {
        if (out.size() > 1) out += ',';
        out += quote(s);
    }
    return out + ']';
}

std::string decimal(double d) {
    char buf[64];
    const bool scientific = (d != 0 && std::abs(d) < .001) || std::abs(d) >= 1e7;
    auto r = std::to_chars(buf, buf + sizeof(buf), d, scientific ? std::chars_format::scientific : std::chars_format::fixed);
    if (r.ec != std::errc{}) throw JsonError("옵션 숫자 변환 실패");
    std::string s(buf, r.ptr);
    if (scientific) {
        auto i = s.find('e');
        int exponent = std::stoi(s.substr(i + 1));
        s.resize(i);
        if (s.find('.') == std::string::npos) s += ".0";
        return s + "E" + std::to_string(exponent);
    }
    if (s.find('.') == std::string::npos) s += ".0";
    return s;
}

const char* boolean(bool b) { return b ? "true" : "false"; }

std::string normalized(const Field& f, const std::string& s) {
    if (f.kind.empty()) {
        if (f.initial == "true" || f.initial == "false") return boolean(s == "true");
        if (f.name == "overrideWidth" || f.name == "overrideHeight" || f.name == "glDebugVerbosity") {
            int n;
            const char* end = s.data() + s.size();
            auto r = std::from_chars(s.data() + (!s.empty() && s.front() == '+'), end, n);
            return r.ec == std::errc{} && r.ptr == end ? std::to_string(n) : f.initial;
        }
        return s;
    }
    const auto j = Json::parse(s.empty() ? "\"\"" : s, true);
    if (f.kind == "unit") {
        if (j.is(Json::Type::Bool) && f.name != "fovEffectScale") return j.boolean() ? "1.0" : "0.0";
        double d = j.number();
        if (!(d >= 0 && d <= 1)) return f.initial;
        if (f.name == "fovEffectScale") d = std::sqrt(d) * std::sqrt(d);
        if (f.name == "darknessEffectScale") d = std::sqrt(d * d);
        return decimal(d);
    }
    if (f.initial == "true" || f.initial == "false") {
        if (j.is(Json::Type::Number)) return boolean(j.number() != 0);
        return boolean(j.boolean());
    }
    if (f.initial.front() == '"') {
        if (f.name == "renderClouds" && j.is(Json::Type::Bool)) return quote(boolean(j.boolean()));
        auto value = quote(j.string());
        if (f.choices.empty() || std::find(f.choices.begin(), f.choices.end(), value) != f.choices.end()) return value;
        return f.initial;
    }
    double d = j.number();
    if (!std::isfinite(d) || d > (std::numeric_limits<int>::max)() || d < (std::numeric_limits<int>::min)()) return f.initial;
    if (f.kind == "scale") {
        if (d < (f.name == "guiScale" ? 0 : -1)) return f.initial;
        return std::to_string(std::min(static_cast<int>(d), 2147483646));
    }
    if (f.kind == "cycle") {
        int n = static_cast<int>(f.choices.size());
        int i = static_cast<int>(d) % n;
        return f.choices[i < 0 ? i + n : i];
    }
    if (f.name == "fov") {
        double value = std::trunc(d * 40 + 70);
        return value < 30 || value > 110 ? f.initial : decimal((value - 70) / 40);
    }
    if (d < std::stod(f.choices.front()) || d > std::stod(f.choices.back())) return f.initial;
    if (f.name == "mouseWheelSensitivity") return f.choices.at(static_cast<int>(std::floor(std::log10(d) * 100)) + 200);
    if (f.name == "chunkSectionFadeInTime") return decimal(std::trunc(d * 20) / 20);
    if (f.name == "entityDistanceScaling") return decimal(std::trunc(d * 4) / 4);
    if (f.name == "chatDelay" || f.name == "notificationDisplayTime") return decimal(std::trunc(d * 10) / 10);
    if (f.name == "maxFps") return std::to_string(static_cast<int>(d) / 10 * 10);
    return std::to_string(static_cast<int>(d));
}

float asFloat(const Field& field, const std::string& value) {
    const double d = std::stod(value);
    return static_cast<float>(field.name == "darknessEffectScale" ? d * d : d);
}

}  // namespace

bool Options::validText(std::string_view value, int most) {
    if (value.empty()) return true;
    if (value.size() > std::size_t(most) * 4) return false;
    std::wstring units(value.size(), L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), units.data(), int(units.size()));
    if (!n) return false;
    units.resize(n);
    for (wchar_t c : units) {
        if (c < 32 || (c >= 127 && c <= 159) || c == 0x2028 || c == 0x2029) return false;
        if ((c < 0xdc00 || c > 0xdfff) && --most < 0) return false;
    }
    return true;
}
Options::Options() {
    values.resize(table().fields.size());
    for (const auto& f : table().fields) {
        if (f.letters) extraText[f.name.substr(10)] = Json::parse(f.initial).string();
        else assign(f.name, f.initial);
    }
}

void Options::assign(const std::string& name, const std::string& value) {
    if (name == "fullscreenResolution") { fullscreenResolution = value; return; }
#if MC >= 260400
    if (name == "key_key.socialInteractions") return assign("key_key.otherPlayers", value);  // DataFixers: Rename socialInteractions setting
#endif
    auto f = table().lookup(name);
    if (!f) {
        const auto same = std::find_if(unknown.begin(), unknown.end(), [&](const std::string& line) { return line.compare(0, name.size() + 1, name + ":") == 0; });
        (same == unknown.end() ? unknown.emplace_back() : *same) = name + ":" + value;
        return;
    }
    if (f->key >= 0) { keys.bind(f->key, KeyBinds::parse(value)); return; }
    if (f->letters) {
        if (f->secret) return;
        auto& text = extraText[name.substr(10)];
        text = Json::parse(f->initial).string();
        try {
            auto j = Json::parse(value);
            if (j.is(Json::Type::String) && validText(j.string(), f->letters)) text = j.string();
        } catch (const JsonError&) {}
        return;
    }
    if (name == "version") return;
    try {
        if (name == "resourcePacks" || name == "incompatibleResourcePacks") {
            auto j = Json::parse(value);
            std::vector<std::string> packs;
            if (!j.is(Json::Type::Null)) for (const auto& pack : j.items()) packs.push_back(pack.string());
            (name == "resourcePacks" ? resourcePacks : incompatibleResourcePacks) = std::move(packs);
            return;
        }
        auto v = normalized(*f, value);
        if (f->extra) extras[name.substr(10)] = v == "true" ? 1 : v == "false" ? 0 : std::stoi(v);  // equilient. 뒤
        else if (f->integer) this->*f->integer = std::stoi(v);
        else if (f->real) this->*f->real = asFloat(*f, v);
        else if (f->number) this->*f->number = std::stod(v);
        else if (f->flag) this->*f->flag = v == "true";
        else if (f->toggle >= 0) keys.setToggle(f->toggle, v == "true");
        else if (f->mask) modelParts = v == "true" ? modelParts | f->mask : modelParts & ~f->mask;
        else if (f->sound >= 0) soundVolumes.at(f->sound) = std::stod(v);
        else if (name == "renderClouds") clouds = static_cast<Clouds>(std::find(f->choices.begin(), f->choices.end(), v) - f->choices.begin());
        else if (name == "fov") fov = static_cast<float>(std::stod(v) * 40 + 70);
        else if (name == "lang") lang = v;
        else if (name == "lastServer") lastServer = v;
        values[f->index] = std::move(v);
    } catch (const JsonError&) {}  // 잘못된 항목 하나 때문에 뒤의 키 설정을 잃지 않는다.
}

std::vector<std::string> Options::names() {
    std::vector<std::string> out;
    for (const Field& f : table().fields) out.push_back(f.name);
    return out;
}

std::optional<Options::Range> Options::range(const std::string& name) {
    const Field* f = table().lookup(name);
    if (!f || f->key >= 0 || f->initial.empty() || f->initial == "true" || f->initial == "false") return std::nullopt;
    if (f->initial.front() == '"') return Range{0, 0, f->choices};
    if (f->kind == "scale") return Range{name == "guiScale" ? 0. : -1., 2147483646., {}};
    if (f->kind == "cycle") return Range{0, double(f->choices.size()) - 1, {}};
    if (name == "fov") return Range{-1, 1, {}};
    if (f->kind == "unit" || f->choices.empty()) return Range{0, 1, {}};
    return Range{std::stod(f->choices.front()), std::stod(f->choices.back()), {}};
}

std::optional<std::string> Options::valid(const std::string& name, const std::string& value) {
    const Field* f = table().lookup(name);
    if (!f || f->key >= 0 || value.empty()) return std::nullopt;
    const auto limits = range(name);
    if (!limits) return value == "true" || value == "false" ? std::optional(value) : std::nullopt;
    if (f->initial.front() == '"') return limits->choices.empty() || std::find(limits->choices.begin(), limits->choices.end(), value) != limits->choices.end() ? std::optional(value) : std::nullopt;
    char* end = nullptr;
    const double d = std::strtod(value.c_str(), &end);
    return !*end && d >= limits->least && d <= limits->most ? std::optional(normalized(*f, value)) : std::nullopt;
}

std::string Options::get(const std::string& name) const {
    if (name == "fullscreenResolution") return fullscreenResolution;
    auto f = table().lookup(name);
    if (!f) {
        for (auto it = unknown.rbegin(); it != unknown.rend(); ++it)
            if (it->compare(0, name.size() + 1, name + ":") == 0) return it->substr(name.size() + 1);
        return {};
    }
    if (f->key >= 0) return KeyBinds::name(keys[f->key].key);
    if (f->letters) return f->secret ? std::string() : quote(extraText.at(name.substr(10)));
    if (f->mask) return boolean((modelParts & f->mask) != 0);
    if (f->sound >= 0) return decimal(soundVolumes.at(f->sound));
    if (f->toggle >= 0) return boolean(keys[f->toggle].toggle);
    if (f->extra) return f->kind.empty() ? boolean(extra(name.substr(10)) != 0) : std::to_string(extra(name.substr(10)));
    if (f->flag) return boolean(this->*f->flag);
    if (f->integer) return std::to_string(this->*f->integer);
    if (f->number) return decimal(this->*f->number);
    const auto& text = values[f->index];
    if (f->real) {
        // 렌더러가 쓰는 float로 반올림하기 전의 double까지 보존한다.
        float n = this->*f->real;
        if (n == asFloat(*f, text)) return text;
        return decimal(name == "darknessEffectScale" ? std::sqrt(double(n)) : double(n));
    }
    if (name == "fov") return decimal((double(fov) - 70) / 40);
    if (name == "renderClouds") return f->choices.at(static_cast<int>(clouds));
    if (name == "version") return f->initial;
    if (name == "lang") return lang;
    if (name == "lastServer") return lastServer;
    if (name == "resourcePacks") return list(resourcePacks);
    if (name == "incompatibleResourcePacks") return list(incompatibleResourcePacks);
    return text;
}

void Options::set(const std::string& name, const std::string& value) {
    const Field* f = table().lookup(name);
    if (f && !f->presets.empty()) {
        auto before = get(name);
        if (name == "graphicsPreset") {
            if (value != before) applyPreset(value);
        } else {
            assign(name, value);
            const bool borrowed = std::any_of(lent.begin(), lent.end(), [&](const auto& l) { return l.first == name; });  // 모두의 설정은 그대로다
            if (!borrowed && get(name) != before) assign("graphicsPreset", "\"custom\"");
        }
    } else assign(name, value);
}

void Options::trade(Own& with) {  // set 이 아니다: 그래픽 묶음의 이름까지 따라 바뀌면 되돌릴 수 없다
    for (auto& [name, value] : with) {
        std::string was = get(name);
        const auto f = table().lookup(name);  // 이미 다듬은 값이다. 수를 또 다듬으면 마우스 휠 감도는 돌려줄 때마다 한 칸씩 내려간다
        if (f && f->number) this->*f->number = std::stod(value), values[f->index] = value;
        else if (f && f->real) this->*f->real = asFloat(*f, value), values[f->index] = value;
        else assign(name, value);
        value = std::move(was);
    }
}
void Options::lend(Own own) { trade(own), lent = std::move(own); }
Options::Own Options::giveBack() {
    Own own = std::exchange(lent, {});
    return trade(own), own;
}
std::string Options::packList(const std::vector<std::string>& ids) { return list(ids); }

void Options::applyPreset(const std::string& name, bool anisotropyIssues, const std::function<void(const std::string&)>& changed) {
    const auto& names = table().lookup("graphicsPreset")->presets;
    auto id = !name.empty() && name.front() == '"' ? name : quote(name);
    if (id == "\"custom\"") { assign("graphicsPreset", id); return; }
    auto it = std::find(names.begin(), names.end(), id);
    if (it == names.end()) return;
    const auto idx = std::size_t(it - names.begin());
    for (const auto& f : table().fields) {
        if (f.presets.empty()) continue;
        const auto before = get(f.name);
        assign(f.name, f.presets.at(idx));
        if (anisotropyIssues && f.name == "textureFiltering" && textureFiltering == 2) textureFiltering = 1;
        if (changed && f.name != "graphicsPreset" && before != get(f.name)) changed(f.name);
    }
}

bool Options::load(const std::string& path) {
    const auto file = std::filesystem::u8path(path);
    std::ifstream in(file);
    if (!in && table().secrets.empty()) return false;
    Options next;
    for (std::string line; std::getline(in, line);) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) next.unknown.push_back(std::move(line));
        else next.assign(line.substr(0, colon), line.substr(colon + 1));
    }
    if (in.bad()) return false;
    for (const auto& [id, group] : table().secrets) {
        std::string data;
        const auto from = file.parent_path() / "addons-data" / (id + ".secrets.json");
        std::error_code failed;
        if (!group.file(from, data, false)) {
            if (std::filesystem::exists(from, failed) || failed) next.unread.insert(id);
            continue;
        }
        try {
            const auto doc = Json::parse(data);
            for (auto index : group.fields) {
                const auto& f = table().fields[index];
                const auto key = f.name.substr(10);
                const Json* v = doc.find(key);
                if (v && v->is(Json::Type::String) && validText(v->string(), f.letters)) next.extraText[key] = v->string();
            }
        } catch (const JsonError&) { next.unread.insert(id); }
    }
    *this = std::move(next);
    return in.is_open();
}

bool Options::save(const std::string& path) const {
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary);
    if (!out) return false;
    for (const auto& f : table().fields) {
        if (f.secret) continue;
        const auto borrowed = std::find_if(lent.begin(), lent.end(), [&](const auto& l) { return l.first == f.name; });
        if (const std::string value = borrowed == lent.end() ? get(f.name) : borrowed->second; !f.ours || value != f.initial) out << f.name << ':' << value << "\r\n";
    }
    if (!fullscreenResolution.empty()) out << "fullscreenResolution:" << fullscreenResolution << "\r\n";
    for (const auto& line : unknown) out << line << "\r\n";
    out.close();
    if (out.fail()) return false;
    for (const auto& [id, group] : table().secrets) {
        const auto to = std::filesystem::u8path(path).parent_path() / "addons-data" / (id + ".secrets.json");
        std::string data = "{", before;
        for (auto index : group.fields) {
            const auto& f = table().fields[index];
            const auto key = f.name.substr(10);
            const auto value = quote(extraText.at(key));
            if (value == f.initial) continue;
            if (data.size() > 1) data += ',';
            data += quote(key) + ":" + value;
        }
        data += '}';
        if (data == "{}" && unread.count(id)) continue;
        if (group.file(to, before, false) ? data == before : data == "{}") continue;
        if (!group.file(to, data, true)) return false;
    }
    return true;
}

}  // namespace mc
