#include "key_binds.h"
#include "addons/addons.h"
#include "component.h"
#include "version.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <numeric>
#include <SDL3/SDL_keyboard.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace mc {
namespace {

struct InputNames {
    std::vector<std::string> names;
    std::unordered_map<std::string, int> values;
    InputNames() : names(SDL_SCANCODE_COUNT + 8) {
        std::ifstream f("data/lobby_codes.tsv");
        int i;
        std::string id;
        while (f >> i >> id) {
            names.at(i + 8) = id;
            values.emplace(id, i);
        }
        if (values.empty()) throw std::runtime_error("data/lobby_codes.tsv");
    }
};

const InputNames& codes() {
    static const InputNames table;
    return table;
}

std::vector<KeyBinds::Mapping> loadMappings() {
    std::ifstream file("data/lobby_keys.tsv");
    std::vector<KeyBinds::Mapping> keys;
    KeyBinds::Mapping k;
    std::string restore;
    while (file >> k.name >> k.category >> k.categoryOrder >> k.order >> k.defaultKey >> restore) {
        k.key = k.defaultKey;
        k.canToggle = restore != "-";
        k.restore = restore == "true";
        keys.push_back(k);
    }
    if (keys.empty()) throw std::runtime_error("data/lobby_keys.tsv");
    int order = 0;
    // 우리가 더한 것. 바닐라의 갈래(0-7) 뒤에 온다
    const std::string category = "key.category.equilient";
    keys.push_back({"key.equilient.zoom", category, 8, order++, 0, 0});
    int group = 9;
    for (const addons::Addon* a : addons::active()) {
        for (const addons::Key& more : a->keys) keys.push_back({more.name, more.category, more.category == category ? 8 : group, order++, more.scancode, more.scancode});
        group++;
    }
    return keys;
}

std::string systemLetter(int code) {
    if (code >= SDL_SCANCODE_COUNT) return {};
    const char* text = SDL_GetKeyName(SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(code), 0, false));
    if (!text || !*text) return {};
    if (static_cast<unsigned char>(text[0]) < 128) {
        if (text[1]) return {};
        return std::string(1, *text >= 'a' && *text <= 'z' ? char(*text - 'a' + 'A') : *text);
    }
    if (utf32(text).size() != 1) return {};
    wchar_t letter[3], upper[8];
    char out[32];
    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, letter, 3) &&
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, letter, -1, upper, 8, nullptr, nullptr, 0) &&
        WideCharToMultiByte(CP_UTF8, 0, upper, -1, out, 32, nullptr, nullptr)) return out;
    return text;
}

}  // namespace

KeyBinds::KeyBinds() {
    static const auto defaults = loadMappings();
    mappings = defaults;
    byKey.resize(mappings.size());
    index();
}

void KeyBinds::index() {
    std::iota(byKey.begin(), byKey.end(), 0);
    // 기본 키 충돌도 양쪽에 모두 전달한다. 순서는 options.txt 차례다.
    std::sort(byKey.begin(), byKey.end(), [this](int a, int b) {
        return mappings[a].key == mappings[b].key ? a < b : mappings[a].key < mappings[b].key;
    });
}

int KeyBinds::find(const std::string& id) const {
    for (int i = 0; i < size(); ++i) if (mappings[i].name == id) return i;
    return -1;
}

void KeyBinds::bind(int i, int key) {
    if (i < 0 || i >= size() || mappings[i].key == key) return;
    ++revision;
    auto& m = mappings[i];
    m.key = key;
    m.kept = m.typed = false;
    if (!m.name.compare(0, 10, "key.addon.")) m.clicks = 0, m.down = false;
    index();
}

void KeyBinds::reset() {
    ++revision;
    for (auto& m : mappings) m.key = m.defaultKey;
    index();
}

std::vector<int> KeyBinds::conflicts(int i) const {
    std::vector<int> others;
    const auto& m = mappings.at(i);
    if (m.key) {
        for (int j = 0; j < size(); ++j)
            if (j != i && mappings[j].key == m.key && (m.key != m.defaultKey || m.key != mappings[j].defaultKey))
                others.push_back(j);
    }
    return others;
}

int KeyBinds::parse(const std::string& id) {
    const auto& values = codes().values;
    auto it = values.find(id);
    if (it != values.end()) return it->second;
    const bool mouse = id.compare(0, 10, "key.mouse.") == 0;
    if (!mouse && id.compare(0, 13, "key.keyboard.") != 0) return 0;
    const char* end = id.data() + id.size();
    int n;
    const auto r = std::from_chars(id.data() + (mouse ? 10 : 13), end, n);
    if (r.ec != std::errc() || r.ptr != end || n < 0) return 0;
    return mouse ? -n : n;
}

std::string KeyBinds::name(int key) {
    if (key >= -8 && key < SDL_SCANCODE_COUNT && !codes().names[key + 8].empty()) return codes().names[key + 8];
    return key < 0 ? "key.mouse." + std::to_string(-static_cast<long long>(key)) : "key.keyboard." + std::to_string(key);
}

Component KeyBinds::display(int i, const Language& language) const {
    int code = mappings.at(i).key;
    auto id = name(code);
    if (code < 0 && !language.entries.count(id))
        return Component::translatable("key.mouse", {Component::literal(std::to_string(-static_cast<long long>(code)))});
    if (code > 0) {
        auto letter = systemLetter(code);
        if (!letter.empty()) return Component::literal(std::move(letter));
        if (id == "key.keyboard.left.win" || id == "key.keyboard.right.win") id += "dows";
    }
    return Component::translatable(std::move(id));
}

void KeyBinds::install(Language& language) const {
    language.keybind = [this, &language](const std::string& id) {
        int i = find(id);
        return i < 0 ? Component::translatable(id) : display(i, language);
    };
}

void KeyBinds::setToggle(int i, bool toggle) {
    if (i >= 0 && i < size() && mappings[i].canToggle) mappings[i].toggle = toggle;
}

bool KeyBinds::intercept(int key, bool down, bool repeat, bool playing) {
    if (!key || key == 41) return false;
    const auto addon = [&] {  // 막는 것은 게임의 조작뿐이다. 같은 단추에 묶인 애드온의 키는 그대로 듣는다
        auto at = std::lower_bound(byKey.begin(), byKey.end(), key, [this](int i, int k) { return mappings[i].key < k; });
        for (; at != byKey.end() && mappings[*at].key == key; ++at)
            if (auto& m = mappings[*at]; !m.name.compare(0, 10, "key.addon.") && (!down || playing)) m.down = down, m.typed = false, m.clicks += down;
    };
    const auto it = std::find(blocked.begin(), blocked.end(), key);
    if (it != blocked.end()) {
        if (!down) blocked.erase(it);
        return addon(), true;
    }
    if (!playing || repeat || !addons::Controls::press) return false;
    bool cancel = false;
    auto first = std::lower_bound(byKey.begin(), byKey.end(), key, [this](int i, int k) { return mappings[i].key < k; });
    for (; first != byKey.end() && mappings[*first].key == key; ++first) {
        const auto& name = mappings[*first].name;
        if (name.compare(0, 10, "key.addon.") && name.compare(0, 10, "key.debug.") && addons::Controls::press) cancel |= !addons::Controls::press(name, down);
    }
    if (down && cancel) blocked.push_back(key), addon();
    return down && cancel;
}

void KeyBinds::set(int key, bool down) {
#if MC >= 260400
    if (!key) return;  // forAllKeyMappings: 모르는 키는 비워 둔 조작을 부르지 않는다
#endif
    auto it = std::lower_bound(byKey.begin(), byKey.end(), key, [this](int i, int k) { return mappings[i].key < k; });
    for (; it != byKey.end() && mappings[*it].key == key; ++it) {
        auto& m = mappings[*it];
        if (!down) m.typed = false;  // 치던 글자를 누르고 있으면 되풀이해서 온다. 떼기 전에는 새로 누른 것이 아니다
        if (!m.toggle) m.down = down;
        else if (down) m.down = !m.down;
    }
}

void KeyBinds::click(int key) {
#if MC >= 260400
    if (!key) return;
#endif
    auto it = std::lower_bound(byKey.begin(), byKey.end(), key, [this](int i, int k) { return mappings[i].key < k; });
    for (; it != byKey.end() && mappings[*it].key == key; ++it) if (auto& m = mappings[*it]; !m.typed || m.name.compare(0, 10, "key.addon.")) ++m.clicks;
}

bool KeyBinds::consumeClick(int i) {
    if (asleep || i < 0 || i >= size()) return false;
    if (mappings[i].clicks) return --mappings[i].clicks, true;
    if (!taps.empty()) for (auto& t : taps) if (t.first == i) {
        t = taps.back(), taps.pop_back();
        return true;
    }
    return false;
}

bool KeyBinds::tap(int i, const void* source, bool once) {
    if (asleep || i < 0 || i >= size() || taps.size() >= 4096) return false;
    const auto next = std::make_pair(i, source);
    if (!once || std::find(taps.begin(), taps.end(), next) == taps.end()) taps.push_back(next);
    return true;
}
void KeyBinds::cancel(const void* source) {
    taps.erase(std::remove_if(taps.begin(), taps.end(), [source](const auto& t) { return t.second == source; }), taps.end());
}

void KeyBinds::releaseAll() {
    if (asleep) return;
    taps.clear();
    for (auto& m : mappings) {
        if (!m.canToggle) m.clicks = 0;
        if (m.toggle && m.down) m.released = true;
        m.kept = m.kept || (m.down && !m.typed);
        m.down = m.held = m.typed = false;
    }
}

void KeyBinds::releaseHeld() {
    if (asleep) return;
    blocked.clear();
    for (auto& m : mappings) if (m.kept = false; !m.toggle) m.down = m.typed = false;
}
void KeyBinds::restoreToggleStatesOnScreenClosed() {
    if (asleep) return;
    for (auto& m : mappings) {
        if (m.restore && m.toggle && m.released && m.key > 0) m.down = !m.down;
        m.released = false;
    }
}

void KeyBinds::resetToggleKeys() {
    if (!asleep) for (auto& m : mappings) if (m.canToggle) m.down = false;
}

void KeyBinds::setAll(const bool* keyboard, int count) {
    if (asleep) return;
    for (auto& m : mappings) if (m.key > 0 && m.key < count && !m.toggle) {
        m.typed = keyboard[m.key] && (m.typed || (!m.down && !m.kept));
        m.down = keyboard[m.key], m.kept = false;
    }
    for (auto& m : mappings) if (!m.toggle && m.name.compare(0, 10, "key.addon.") && std::find(blocked.begin(), blocked.end(), m.key) != blocked.end()) m.down = false;
}

}  // namespace mc
