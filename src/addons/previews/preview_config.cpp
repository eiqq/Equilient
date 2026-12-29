#include "preview_config.h"
#include "../../options.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

namespace mc {
namespace {
using C = PreviewConfig;
#define RANGE(key, low, high, step) {#key, &C::key, low, high, step}
constexpr C::Range ranges[] = {
    RANGE(maxImages, 1, 20, 1), RANGE(chatLines, 3, 15, 1), RANGE(popupSize, 100, 400, 10),
    RANGE(popupPosX, 0, 100, 5), RANGE(popupPosY, 0, 100, 5), RANGE(popupDuration, 3, 180, 1),
    RANGE(videoVolume, 0, 100, 5), RANGE(loadTimeoutSeconds, 3, 60, 1), RANGE(soundPitch, 50, 200, 10),
    RANGE(fadeDuration, 100, 1000, 50), RANGE(dashSpeed, 10, 100, 5), RANGE(dashThickness, 1, 5, 1),
    RANGE(dashAlpha, 0, 255, 5), RANGE(dashLength, 1, 20, 1), RANGE(dashGap, 1, 20, 1)
};
#undef RANGE
#define FLAG(key) {#key, &C::key}
constexpr std::pair<const char*, bool C::*> flags[] = {
    FLAG(youtubePreview), FLAG(twitterPreview), FLAG(previewEnabled), FLAG(cacheEnabled), FLAG(gifAsStatic), FLAG(stackNewestFirst),
    FLAG(spreadMode), FLAG(spreadFromRight), FLAG(soundEnabled), FLAG(dashClockwise), FLAG(firstRun)
};
#undef FLAG
template<class F, class T> void enums(T& c, F f) {
    f("displayMode", c.displayMode, {"POPUP", "CHAT_EMBED", "HOVER"});
    f("youtubePlayMode", c.youtubePlayMode, {"CLICK", "AUTO"});
    f("timeoutBehavior", c.timeoutBehavior, {"RETRY_ONCE", "FAIL_IMMEDIATELY"});
    f("stackDirection", c.stackDirection, {"N", "NE", "E", "SE", "S", "SW", "W", "NW"});
    f("soundTiming", c.soundTiming, {"ON_DETECT", "ON_LOAD"});
}
std::string quote(std::string_view s) {
    std::string out = "\"";
    for (unsigned char ch : s) {
        if (ch < 32) {
            constexpr char digits[] = "0123456789abcdef";
            out += "\\u00", out += digits[ch >> 4], out += digits[ch & 15];
        } else {
            if (ch == '"' || ch == '\\') out += '\\';
            out += char(ch);
        }
    }
    return out + '"';
}
std::string encoded(const Json& j) {
    switch (j.type) {
    case Json::Type::Bool: return j.boolean() ? "true" : "false";
    case Json::Type::Number: return j.numberText();
    case Json::Type::String: return quote(j.string());
    case Json::Type::Array: {
        std::string out = "[";
        for (const auto& v : j.items()) out += (out.size() > 1 ? ", " : "") + encoded(v);
        return out + ']';
    }
    case Json::Type::Object: {
        std::string out = "{";
        for (const auto& v : j.fields()) out += (out.size() > 1 ? ", " : "") + quote(v.first) + ": " + encoded(v.second);
        return out + '}';
    }
    default: return "null";
    }
}
}  // namespace

int PreviewConfig::Range::snap(double v) const {
    return std::clamp(int(std::round(std::clamp(v, double(low), double(high)) / step)) * step, low, high);
}
const PreviewConfig::Range& PreviewConfig::range(int C::*field) {
    return *std::find_if(std::begin(ranges), std::end(ranges), [field](const Range& r) { return r.field == field; });
}
bool PreviewConfig::hex(std::string_view s) { return s.size() == 6 && s.find_first_not_of("0123456789abcdefABCDEF") == s.npos; }
bool PreviewConfig::blocks(std::string_view text) const {
    for (const auto& name : blockedUsers) if (!name.empty() && text.find(name) != text.npos) return true;
    return false;
}
void PreviewConfig::load(const std::filesystem::path& home, const Options& options) {
    *this = C{};
    if (home.empty()) return;
    path = home / "config/imgur-preview.json";
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        if (error) return;
        const auto prior = [&](const char* key, int fallback) {
            const auto s = options.get(std::string("equilient.") + key);
            if (s == "true" || s == "false") return int(s == "true");
            int n = 0;
            const auto result = std::from_chars(s.data(), s.data() + s.size(), n);
            return result.ec == std::errc{} && result.ptr == s.data() + s.size() ? n : fallback;
        };
        const int old = prior("linkPreviews", 3);
        displayMode = old == 1 ? HOVER : old == 2 ? CHAT_EMBED : POPUP;
        previewEnabled = old != 0;
        soundEnabled = prior("previewSound", 1) != 0;
        youtubePlayMode = prior("videoAutoplay", 1) ? AUTO : CLICK;
        const auto take = [&](const char* key, int C::*field) { this->*field = range(field).snap(prior(key, this->*field)); };
        take("previewLines", &C::chatLines), take("popupTime", &C::popupDuration), take("popupSize", &C::popupSize);
        take("popupX", &C::popupPosX), take("popupY", &C::popupPosY), take("videoVolume", &C::videoVolume);
        save();
        return;
    }
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) return;
        std::ostringstream data;
        data << in.rdbuf();
        original = Json::parse(data.str());
        original.fields();
        for (const Range& r : ranges)
            if (auto v = original.find(r.name); v && v->is(Json::Type::Number)) this->*r.field = r.snap(v->number());
        for (const auto& f : flags)
            if (auto v = original.find(f.first); v && v->is(Json::Type::Bool)) this->*f.second = v->boolean();
        enums(*this, [&](const char* key, auto& field, std::initializer_list<const char*> names) {
            if (auto v = original.find(key); v && v->is(Json::Type::String)) {
                auto it = std::find(names.begin(), names.end(), v->string());
                if (it != names.end()) field = static_cast<std::decay_t<decltype(field)>>(it - names.begin());
            }
        });
        if (auto v = original.find("soundId"); v && v->is(Json::Type::String) && !v->string().empty()) soundId = v->string();
        if (auto v = original.find("dashColor"); v && v->is(Json::Type::String) && hex(v->string())) dashColor = v->string();
        if (auto v = original.find("blockedUsers"); v && v->is(Json::Type::Array))
            for (const auto& item : v->items()) if (item.is(Json::Type::String)) blockedUsers.push_back(item.string());
    } catch (const JsonError&) {
        original = {};
        save();
    }
}
bool PreviewConfig::save() const {
    if (path.empty()) return false;
    std::map<std::string, std::string> fields;
    for (const Range& r : ranges) fields[r.name] = std::to_string(this->*r.field);
    for (const auto& f : flags) fields[f.first] = this->*f.second ? "true" : "false";
    enums(*this, [&](const char* key, auto field, std::initializer_list<const char*> names) { fields[key] = quote(names.begin()[int(field)]); });
    fields["soundId"] = quote(soundId), fields["dashColor"] = quote(dashColor);
    std::string names = "[";
    for (const auto& name : blockedUsers) names += (names.size() > 1 ? ",\n    " : "\n    ") + quote(name);
    fields["blockedUsers"] = names + (blockedUsers.empty() ? "]" : "\n  ]");
    if (original.is(Json::Type::Object)) for (const auto& f : original.fields()) if (!fields.count(f.first)) fields[f.first] = encoded(f.second);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto tmp = path;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary);
    if (!out) return false;
    out << "{";
    bool first = true;
    for (const auto& f : fields) out << (std::exchange(first, false) ? "\n  " : ",\n  ") << quote(f.first) << ": " << f.second;
    out << "\n}\n";
    out.close();
    if (!out) return false;
    std::filesystem::rename(tmp, path, error);
    return !error;
}
void PreviewConfig::reset() {
    C fresh;
    fresh.firstRun = firstRun, fresh.blockedUsers = std::move(blockedUsers);
    fresh.original = std::move(original), fresh.path = std::move(path);
    *this = std::move(fresh);
    save();
}
}  // namespace mc
