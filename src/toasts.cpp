#include "toasts.h"
#include "gen/packet_ids.h"
#include "item_codec.h"
#include "recipe_book.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <unordered_set>

namespace mc {
namespace {
using Time = std::int64_t;
using Color = GuiGraphics::Color;
using System = ToastManager::System;
using Icon = ToastManager::Icon;
constexpr Color white = 0xffffffff, yellow = 0xffffff00, purple = 0xff500050;
constexpr unsigned allSlots = 31;

struct Slide {
    Time start = -1, full = -1, age = 0;
    float portion = 0;
    bool show = false;

    void begin(Time now) {
        if (start == -1) { start = now; show = true; }
        // 마지막으로 실제 갱신한 시각부터 센다. 프레임이 건너뛰면 start + 600과 다르다.
        if (show && now - start <= 600) full = now;
        age = now - full;
        const float t = std::clamp(float(now - start) / 600.f, 0.f, 1.f);
        portion = show ? t * t : 1.f - t * t;
    }
    bool end(Time now, bool wanted) {
        if (show != wanted) {
            start = now - int((1.f - portion) * 600.f);
            show = wanted;
        }
        return !show && now - start > 600;
    }
};

struct Award {
    Component title;
    ItemStack item;
    int type;
};

struct Node {
    std::string parent;
    std::shared_ptr<const Award> award;
    std::vector<std::vector<std::string>> requirements;
};
using Tree = std::unordered_map<std::string, Node>;

struct TextCache {
    const Font* font = nullptr;
    const Language* language = nullptr;
    StyledText heading, detail;
    bool changed(const GuiGraphics& g) {
        if (font == &g.font && language == &g.language) return false;
        font = &g.font;
        language = &g.language;
        return true;
    }
};

enum class Kind { Message, Tutorial, Recipe, Advancement, Guest };
struct Toast {
    struct PendingText { Component title; std::optional<Component> body; };
    Kind kind;
    std::uint64_t token;
    Slide slide;
    int first = 0, width = 160, height = 32, duration = 5000, titles = 0;
    unsigned mask = 0;
    bool changed = false, hide = false, progressBar = false;
    Time last = 0;
    float target = 0, smooth = 0;
    std::vector<StyledText> lines;
    std::vector<std::pair<ItemStack, ItemStack>> recipes;
    std::size_t index = 0;
    std::shared_ptr<const Award> award;
    struct Extra { std::weak_ptr<const void> owner; ItemStack item; std::string picture; int left; };  // left: 글이 시작하는 곳
    std::unique_ptr<Extra> guest;  // 애드온의 것 (Kind::Guest)
    std::unique_ptr<PendingText> pending;
    TextCache text;

    explicit Toast(Kind k, std::uint64_t id) : kind(k), token(id) {}
    void split(const ScreenHost& host, Component title, const std::optional<Component>& message) {
        const bool tutorial = kind == Kind::Tutorial;
        const int limit = tutorial ? 126 : 200;
        if (tutorial) title.style.color = purple & 0xffffff;
        lines = host.font->split(flatten(title, *host.language), limit);
        titles = int(lines.size());
        if (message) {
            auto body = host.font->split(flatten(*message, *host.language), limit);
            for (auto& line : body) lines.push_back(std::move(line));
        }
        if (tutorial) {
            height = 10 + std::max(int(lines.size()), 2) * 11;
        } else if (kind == Kind::Guest) {
            if (lines.size() > 10) lines.resize(10);  // 다섯 칸보다 높은 것은 영영 자리를 얻지 못한다 (promote)
            height = 10 + std::max(int(lines.size()), 2) * 11;
            for (const auto& line : lines) width = std::max(width, guest->left + host.font->width(line) + 8);
        } else {
            height = 20 + (titles - 1 + std::max(1, int(lines.size()) - titles)) * 12;
            width = lines.empty() ? 200 : 160;
            for (auto& line : lines) width = std::max(width, host.font->width(line));
            width += 30;
        }
    }
    int bar() const { return int(3.f + 154.f * smooth); }
    int top(int slot) const { return slot * (guest ? 32 : height); }  // 바닐라는 제 높이를 곱해서, 큰 것은 다음 것과 겹친다
    bool gone() const { return guest && guest->owner.expired(); }
    bool update(Time now, double multiplier, std::uint64_t& revision) {
        const Time before = slide.age;
        const float old = slide.portion;
        slide.begin(now);
        if (old != slide.portion) ++revision;
        const Time age = slide.age;
        if (kind == Kind::Tutorial) {
            const int end = bar();
            const bool increasing = target >= smooth;
            if (duration > 0) {
                smooth = target = std::min(float(age) / float(duration), 1.f);
                if (age > duration) hide = true;
            } else if (progressBar) {
                float t = float(age - last) / 100.f;
                smooth = t > 1.f ? target : smooth + std::max(0.f, t) * (target - smooth);
            }
            last = age;
            if (progressBar && (end != bar() || increasing != (target >= smooth))) ++revision;
            return slide.end(now, !hide);
        }
        if (changed) { last = age; changed = false; }
        const double lifetime = duration * multiplier;
        if (kind == Kind::Recipe) {
            const double count = double(recipes.size());
            const auto next = std::size_t(std::fmod(double(age) / std::max(1., lifetime / count), count));
            if (next != index) { index = next; ++revision; }
        } else if (award && lines.size() != 1 && before != age && before < 1800 && age > 1200) ++revision;
        return slide.end(now, !hide && double(age - last) < lifetime);
    }

    void drawAward(GuiGraphics& g, const ItemContext& level) {
        static const std::string bg = "toast/advancement";
        g.sprite(bg, 0, 0, width, height);
        if (text.changed(g)) {
            lines = g.font.split(flatten(award->title, g.language), 125);
            const char* key = award->type == 1 ? "advancements.toast.challenge"
                            : award->type == 2 ? "advancements.toast.goal" : "advancements.toast.task";
            text.heading = visualOrder(flatten(Component::translatable(key), g.language));
        }
        const Color color = award->type == 1 ? 0xffff88ff : yellow;
        if (lines.size() == 1) {
            g.text(text.heading, 30, 7, color, false);
            g.text(lines[0], 30, 18, white, false);
        } else if (slide.age < 1500) {
            const auto alpha = Color(std::min(1.f, float(1500 - slide.age) / 300.f) * 255.f);
            g.text(text.heading, 30, 11, (color & 0xffffff) | (alpha << 24), false);
        } else {
            const auto alpha = Color(std::min(1.f, float(slide.age - 1500) / 300.f) * 252.f);
            int y = 16 - int(lines.size()) * 9 / 2;
            for (const auto& line : lines) { g.text(line, 30, y, 0xffffff | (alpha << 24), false); y += 9; }
        }
        g.item(award->item, 8, 8, level);
    }
    void draw(GuiGraphics& g, const ItemContext& level) {
        static const std::string systemBg = "toast/system", tutorialBg = "toast/tutorial", recipeBg = "toast/recipe", guestBg = "toast/now_playing";
        static const std::string icons[] = {"toast/movement_keys", "toast/mouse", "toast/tree", "toast/recipe_book",
            "toast/wooden_planks", MC >= 260400 ? "pause_menu/other_players" : "toast/social_interactions", "toast/right_click"};
        g.push();
        g.translate(float(g.width()) - float(width) * slide.portion, float(top(first)));
        if (award) drawAward(g, level);
        else if (kind == Kind::Recipe) {
            g.sprite(recipeBg, 0, 0, width, height);
            if (text.changed(g)) {
                text.heading = visualOrder(flatten(Component::translatable("recipe.toast.title"), g.language));
                text.detail = visualOrder(flatten(Component::translatable("recipe.toast.description"), g.language));
            }
            g.text(text.heading, 30, 7, purple, false);
            g.text(text.detail, 30, 18, 0xff000000, false);
            g.push();
            g.scale(.6f, .6f);
            g.item(recipes[index].first, 3, 3, level);
            g.pop();
            g.item(recipes[index].second, 8, 8, level);
        } else if (kind == Kind::Tutorial) {
            g.sprite(tutorialBg, 0, 0, width, height);
            g.sprite(icons[token], 6, 6, 20, 20);
            const int y = 7 + (height - 10 - int(lines.size()) * 11) / 2;
            for (int i = 0; i < int(lines.size()); ++i) g.text(lines[i], 30, y + 11 * i, 0xff000000, false);
            if (progressBar) {
                g.fill(3, height - 4, 157, height - 3, white);
                g.fill(3, height - 4, bar(), height - 3, target >= smooth ? 0xff005500 : 0xff550000);
            }
        } else if (kind == Kind::Guest) {  // 발전 과제의 알림과 같은 모양인데 글에 맞춰 커진다
            g.sprite(guestBg, 0, 0, width, height);
            const int y = 7 + (height - 10 - int(lines.size()) * 11) / 2, middle = height / 2 - 8;
            for (int i = 0; i < int(lines.size()); ++i) g.text(lines[i], guest->left, y + 11 * i, white, false);
            if (!guest->picture.empty()) g.blit(guest->picture, 8, middle, 24, middle + 16, 0, 1, 0, 1);
            else g.item(guest->item, 8, middle, level);
        } else {
            g.sprite(systemBg, 0, 0, width, height);
            const int y = titles == int(lines.size()) ? 12 : 7;
            for (int i = 0; i < int(lines.size()); ++i) g.text(lines[i], 18, y + 12 * i, i < titles ? yellow : white, false);
        }
        g.pop();
    }
};

struct Notes {
    Color text;
    std::array<Color, 360> colors;
    Notes() {
        std::ifstream file("data/debug_music.tsv");
        int value;
        if (!(file >> value)) throw std::runtime_error("음표 색상표가 없습니다");
        text = Color(value);
        for (auto& c : colors) {
            if (!(file >> value)) throw std::runtime_error("음표 색상표가 짧습니다");
            c = Color(value);
        }
    }
};
const Notes& notes() { static const Notes table; return table; }

struct Music {
    enum Mode { Never, Pause, Both };
    Mode mode = Never;
    std::string key;
    Slide slide;
    bool playing = false, requested = false;
    double lifetime = 0;
    Time last = -26;
    int tick = 0, width = 0;
    TextCache text;

    static Mode setting(const Options& o) {
        const auto v = o.get("musicToast");
        return v == "\"pause_and_toast\"" ? Both : v == "\"pause\"" ? Pause : Never;
    }
    static bool audible(const Options& o) { return float(o.soundVolumes[0]) * float(o.soundVolumes[1]) > 0.f; }
    bool overlay() const { return playing && mode == Both && !key.empty(); }
    void start(const Options& o) {
        slide = {};
        lifetime = 5000. * o.notificationDisplayTime;
        playing = mode != Never;
        requested = true;
    }
    bool advanceNote(Time now) {
        if (key.empty() || now <= last + 25) return false;
        tick = (tick + 1) % 360;
        last = now;
        return true;
    }
    void update(Time now, std::uint64_t& revision) {
        const float old = slide.portion;
        slide.begin(now);
        const bool changed = advanceNote(now);
        if (slide.end(now, double(slide.age) < lifetime)) playing = false;
        if (mode == Both && (changed || !playing || old != slide.portion)) ++revision;
    }
    void draw(GuiGraphics& g, bool animate) {
        static const std::string bg = "toast/now_playing", icon = "icon/music_notes";
        if (text.changed(g)) {
            text.heading = visualOrder(flatten(Component::translatable(key), g.language));
            width = 37 + g.font.width(text.heading);
        }
        if (animate) { g.push(); g.translate(float(width) * slide.portion - float(width), 0); }
        g.sprite(bg, 0, 0, width, 30);
        g.sprite(icon, 7, 7, 16, 16, last < 0 ? white : notes().colors[tick]);
        g.text(text.heading, 30, 11, notes().text);
        if (animate) g.pop();
    }
};
}  // namespace

struct ToastManager::Impl {
    ScreenHost& host;
    std::vector<Toast> active, waiting;
    unsigned occupied = 0;
    bool dirty = false, warned = false, needsFont = false;
    bool refused = false;  // 조합법은 한 번에 수백 개가 온다. 싫다고 했으면 같은 패킷의 나머지는 묻지 않는다
    std::uint64_t revision = 0, nextId = std::uint64_t(System::PackDownload);
    Tree tree;
    struct Download { Time bytes = -1, total = -1; bool refused = false; };
    std::unordered_map<System, Download> downloads;
    Music music;

    explicit Impl(ScreenHost& h) : host(h) { music.mode = Music::setting(h.options); }
    Toast& add(Kind kind, std::uint64_t id = 0) {
        dirty = true;
        return waiting.emplace_back(kind, id);
    }
    Toast* find(Kind kind, std::uint64_t id = 0) {
        for (auto* list : {&active, &waiting})
            for (auto& t : *list) if (t.kind == kind && t.token == id) return &t;
        return nullptr;
    }
    void layout(Toast& t, Component title, std::optional<Component> message) {
        // LOGIN은 첫 월드 글꼴을 준비하기 전에 도착할 수도 있다.
        if (host.font && host.language) {
            t.pending.reset();
            t.split(host, std::move(title), message);
        } else {
            t.pending = std::make_unique<Toast::PendingText>(Toast::PendingText{std::move(title), std::move(message)});
            needsFont = true;
        }
    }
    bool layoutPending() {
        if (!host.font || !host.language) return false;
        for (auto* list : {&active, &waiting}) for (auto& t : *list) if (t.pending) {
            t.split(host, std::move(t.pending->title), t.pending->body);
            t.pending.reset();
        }
        needsFont = false;
        return true;
    }
    // 새로 띄울 때 애드온에 묻는다. 이미 떠 있는 것이 바뀔 때는 묻지 않는다
    static bool allowed(const char* kind, const Component& title, const Component* text = nullptr) { return !addons::Controls::toast || addons::Controls::toast(kind, title, text); }
    void recipe(const ItemStack& station, const ItemStack& result) {
        if (refused) return;
        auto* t = find(Kind::Recipe);
        if (!t && addons::Controls::toast) {
            const auto text = Component::translatable("recipe.toast.description");
            if (!allowed("recipe", Component::translatable("recipe.toast.title"), &text)) return void(refused = true);
        }
        if (!t) t = &add(Kind::Recipe);
        t->recipes.emplace_back(station, result);
        t->changed = true;
    }
    void award(std::shared_ptr<const Award> a) { if (allowed("advancement", a->title)) add(Kind::Advancement).award = std::move(a); }
    bool promote(Toast& t) {
        int n = (t.height + 31) / 32;
        if (n > 5 || occupied == allSlots) return false;
        const auto bits = (1u << n) - 1;
        for (int j = 0; j <= 5 - n; ++j) {
            if (occupied & (bits << j)) continue;
            // 게임의 큰 알림은 제 칸보다 아래에 그려진다. 애드온의 것과는 겹치지 않게 한다
            const auto covers = [&, y = t.top(j)](const Toast& a) { return (a.guest || t.guest) && y < a.top(a.first) + a.height && a.top(a.first) < y + t.height; };
            if (std::any_of(active.begin(), active.end(), covers)) continue;
            t.first = j;
            occupied |= (t.mask = bits << j);
            active.push_back(std::move(t));
            ++revision;
            return true;
        }
        return false;
    }
    bool pauseMusic() const { return music.mode != Music::Never && !music.key.empty() && Music::audible(host.options); }
    void advancements(Reader& r);
};

ToastManager::ToastManager(ScreenHost& h) : impl(std::make_shared<Impl>(h)) { bindRecipes(); }
void ToastManager::bindRecipes() {
    recipeBook(impl->host).notify = [weak = std::weak_ptr<Impl>(impl)](const ItemStack& station, const ItemStack& result) {
        if (auto manager = weak.lock()) manager->recipe(station, result);
    };
}
void ToastManager::clear() {
    impl->occupied = 0;
    impl->active.clear();
    impl->waiting.clear();
    impl->dirty = impl->needsFont = false;
    ++impl->revision;
}
void ToastManager::reset() {
    clear();
    impl->tree.clear();
    impl->downloads.clear();
    impl->warned = false;
}
void ToastManager::inherit(ToastManager& lobby) {
    auto &m = *impl, &old = *lobby.impl;  // 이쪽은 아직 그려진 적이 없어 자리를 얻은 것이 없다
    m.active = std::move(old.active), m.occupied = std::exchange(old.occupied, 0);
    m.waiting.insert(m.waiting.begin(), std::make_move_iterator(old.waiting.begin()), std::make_move_iterator(old.waiting.end()));
    old.active.clear(), old.waiting.clear();
    m.downloads = std::move(old.downloads), m.nextId = old.nextId;
    m.dirty = true, m.needsFont |= old.needsFont;
    ++m.revision;
}

void ToastManager::update(Time now) {
    auto& m = *impl;
    if (!m.occupied && !m.dirty && !m.music.playing) return;
    if (m.needsFont && !m.layoutPending()) return;
    const double multiplier = m.host.options.notificationDisplayTime;
    const char* sound = nullptr;
    auto finished = [&](Toast& t) {
        const bool old = t.slide.show;
        const bool done = t.gone() || t.update(now, multiplier, m.revision);
        if (!sound && old != t.slide.show) sound = old ? "minecraft:ui.toast.out" : "minecraft:ui.toast.in";
        if (done) {
            m.occupied &= ~t.mask;
            m.dirty = true;
            ++m.revision;
        }
        return done;
    };
    m.active.erase(std::remove_if(m.active.begin(), m.active.end(), finished), m.active.end());
    bool challenge = false;
    // 빈칸이 바뀌지 않았으면 오래 기다리는 큰 알림을 재검사할 필요가 없다.
    if (m.dirty && m.occupied != allSlots && !m.waiting.empty()) {
        auto admitted = [&](Toast& t) {
            if (t.gone()) return true;
            if (!m.promote(t)) return false;
            const auto& a = m.active.back().award;
            if (a && a->type == 1) challenge = true;
            return true;
        };
        m.waiting.erase(std::remove_if(m.waiting.begin(), m.waiting.end(), admitted), m.waiting.end());
    }
    m.dirty = false;
    if (m.music.playing) m.music.update(now, m.revision);
    if (m.host.sound) {
        if (sound) m.host.sound(sound, 1, 1);
        if (challenge) m.host.sound("minecraft:ui.toast.challenge_complete", 1, 1);
    }
}
bool ToastManager::visible(bool pauseScreen) const {
    return impl->occupied || (!pauseScreen && impl->music.overlay());
}
std::uint64_t ToastManager::revision() const { return impl->revision; }
void ToastManager::draw(GuiGraphics& g, bool pauseScreen, const ItemContext* level) const {
    auto& m = *impl;
    if (m.occupied) {
        static const ItemContext empty;
        g.nextStratum();
        for (Toast& t : m.active) t.draw(g, level ? *level : empty);
    }
    if (!pauseScreen && m.music.overlay()) m.music.draw(g, true);
}

void ToastManager::advancement(Component title, ItemStack icon, int type) {
    impl->award(std::make_shared<Award>(Award{std::move(title), std::move(icon), type}));
}
void ToastManager::recipe(const ItemStack& station, const ItemStack& result) { impl->recipe(station, result); }
void ToastManager::tutorial(Icon icon, Component title, std::optional<Component> message, bool bar, int durationMs) {
    if (!Impl::allowed("tutorial", title, message ? &*message : nullptr)) return;
    auto& t = impl->add(Kind::Tutorial, std::uint64_t(icon));
    t.duration = durationMs;
    t.progressBar = bar;
    impl->layout(t, std::move(title), std::move(message));
}
void ToastManager::progress(Icon icon, float value) {
    if (auto* t = impl->find(Kind::Tutorial, std::uint64_t(icon))) {
        if ((value >= t->smooth) != (t->target >= t->smooth)) ++impl->revision;
        t->target = value;
    }
}
void ToastManager::hide(Icon icon) {
    if (auto* t = impl->find(Kind::Tutorial, std::uint64_t(icon))) t->hide = true;
}
void ToastManager::socialInteractions() {
    Component key;
    key.type = Component::Keybind;
    key.text = MC >= 260400 ? "key.otherPlayers" : "key.socialInteractions";
    const auto& host = impl->host;
    if (host.language && !host.language->keybind) {
        const int i = host.options.keys.find(key.text);
        if (i >= 0) key = host.options.keys.display(i, *host.language);
    }
    key.style.bold = true;
#if MC >= 260400
    tutorial(Icon::SocialInteractions, Component::translatable("tutorial.other_players.title"),
        Component::translatable("tutorial.other_players.description", {key}), true, int(8000.0 * host.options.notificationDisplayTime));
#else
    tutorial(Icon::SocialInteractions, Component::translatable("tutorial.socialInteractions.title"),
        Component::translatable("tutorial.socialInteractions.description", {key}), true, 8000);
#endif
}
bool ToastManager::system(System id, Component title, std::optional<Component> message, bool replace) {
    const auto token = std::uint64_t(id);
    auto* t = replace ? impl->find(Kind::Message, token) : nullptr;
    if (!t) {
        if (!Impl::allowed("system", title, message ? &*message : nullptr)) return false;
        t = &impl->add(Kind::Message, token);
        if (id == System::LowDiskSpace || id == System::UnsecureServerWarning) t->duration = 10000;
    } else {
        // 줄 수가 바뀌어도 이미 배정된 칸은 그대로 유지한다.
        t->changed = true;
        if (!t->mask) impl->dirty = true;
        else ++impl->revision;
    }
    impl->layout(*t, std::move(title), std::move(message));
    return true;
}
void ToastManager::hide(System id) {
    if (auto* t = impl->find(Kind::Message, std::uint64_t(id))) t->hide = true;
}
bool ToastManager::warned() const { return impl->warned; }
void ToastManager::unsecureServer() {
    system(System::UnsecureServerWarning, Component::translatable("multiplayer.unsecureserver.toast.title"),
        Component::translatable("multiplayer.unsecureserver.toast"), false);
    impl->warned = true;
}
void ToastManager::lowDiskSpace() {
    system(System::LowDiskSpace, Component::translatable("chunk.toast.lowDiskSpace"),
        Component::translatable("chunk.toast.lowDiskSpace.description"));
}
void ToastManager::packLoadFailure(std::optional<Component> message) {
    system(System::PackLoadFailure, Component::translatable("resourcePack.load_fail"), std::move(message));
}
void ToastManager::packCopyFailure(std::string path) {
    system(System::PackCopyFailure, Component::translatable("pack.copyFailure"), Component::literal(std::move(path)), false);
}
void ToastManager::fileDropFailure(int count) {
    system(System::FileDropFailure, Component::translatable("gui.fileDropFailure.title"),
        Component::translatable("gui.fileDropFailure.detail", {Component::literal(std::to_string(count))}), false);
}
bool ToastManager::room(const std::weak_ptr<const void>& owner) const {
    const auto same = [who = owner.lock()](const Toast& t) { return t.guest && t.guest->owner.lock() == who; };
    return std::count_if(impl->waiting.begin(), impl->waiting.end(), same) < 8;
}
bool ToastManager::guest(Guest g) {
    if (!room(g.owner)) return false;
    auto& m = *impl;
    if (g.title && !g.title->style.color) g.title->style.color = yellow & 0xffffff;
    auto& t = m.add(Kind::Guest);
    t.duration = g.millis;
    const int left = g.picture.empty() && g.item.empty() ? 8 : 30;
    t.guest = std::make_unique<Toast::Extra>(Toast::Extra{std::move(g.owner), std::move(g.item), std::move(g.picture), left});
    if (g.title) m.layout(t, std::move(*g.title), std::move(g.text));
    else m.layout(t, std::move(*g.text), {});
    return true;
}
ToastManager::System ToastManager::downloadToken() { return System(++impl->nextId); }
void ToastManager::download(System token, int index, int count, Time bytes, Time totalBytes) {
    auto& state = impl->downloads[token];
    if (state.refused) return;  // 끝날 때까지 다시 묻지 않는다
    auto title = Component::translatable("download.pack.title",
        {Component::literal(std::to_string(index)), Component::literal(std::to_string(count))});
    std::optional<Component> detail;
    // 다음 파일의 길이를 받기 전에는 직전 진행률이 남는다.
    if (bytes >= 0) state.bytes = bytes, state.total = totalBytes;
    else { bytes = state.bytes; totalBytes = state.total; }
    if (bytes >= 0 && totalBytes > 0) {
        detail = Component::translatable("download.pack.progress.percent", {Component::literal(std::to_string(bytes * 100 / totalBytes))});
    } else if (bytes >= 0) {
        std::string size;
        if (bytes < 1024) size = std::to_string(bytes) + " B";
        else {
            const auto exp = int(std::log(double(bytes)) / std::log(1024.));
            const auto tenths = Time(std::floor(std::ldexp(double(bytes), -10 * exp) * 10 + .5));
            size = std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " " + "KMGTPE"[exp-1] + "B";
        }
        detail = Component::translatable("download.pack.progress.bytes", {Component::literal(std::move(size))});
    }
    state.refused = !system(token, std::move(title), std::move(detail));
}
void ToastManager::downloadFinished(System token, int failed, int count) {
    impl->downloads.erase(token);
    if (failed == 0) hide(token);
    else system(token, Component::translatable("download.pack.failed",
        {Component::literal(std::to_string(failed)), Component::literal(std::to_string(count))}));
}

void ToastManager::nowPlaying(std::string soundId, bool show) {
    auto& m = impl->music;
    if (soundId.compare(0, 10, "minecraft:") == 0) soundId.erase(0, 10);
    std::replace(soundId.begin(), soundId.end(), ':', '.');
    std::replace(soundId.begin(), soundId.end(), '/', '.');
    m.key = std::move(soundId);
    m.text.font = nullptr;
    m.requested = false;
    m.playing = false;
    m.mode = Music::setting(impl->host.options);
    if (!m.key.empty() && show) m.start(impl->host.options);
    ++impl->revision;
}
void ToastManager::musicOptionsChanged() {
    auto& m = impl->music;
    const auto& o = impl->host.options;
    const auto mode = Music::setting(o);
    const bool switched = m.mode != mode;
    m.mode = mode;
    if (switched) m.playing = false;
    if (Music::audible(o) && !m.key.empty() && (!m.requested || (switched && mode == Music::Both))) m.start(o);
    ++impl->revision;
}
void ToastManager::tickPause(Time millis) {
    if (impl->pauseMusic() && impl->music.advanceNote(millis)) ++impl->revision;
}
void ToastManager::drawNowPlaying(GuiGraphics& g) const {
    if (impl->pauseMusic()) impl->music.draw(g, false);
}
void ToastManager::resourcesChanged() {
    impl->music.text.font = nullptr;
    for (auto& t : impl->active) t.text.font = nullptr;
    for (auto* list : {&impl->active, &impl->waiting}) for (auto& t : *list) if (t.guest && t.guest->picture.rfind("equilient:", 0) == 0) t.guest->picture.clear();  // 애드온이 올려 둔 그림은 팩과 함께 사라졌다
    ++impl->revision;
}

namespace {
std::pair<std::string, Node> readNode(Reader& r, const Registries& reg) {
    std::string id = wire::id(r);
    Node node;
    if (r.boolean()) node.parent = wire::id(r);
    if (r.boolean()) {
        auto title = readTag(r);
        readTag(r);
        auto item = readItemTemplate(r, reg);
        const int type = r.varint();
        const int flags = r.i32();
        if (flags & 1) wire::id(r);
        if (flags & 2) node.award = std::make_shared<Award>(Award{Component::fromNbt(title), std::move(item), type});
    }
    for (int n = wire::count(r); n > 0; --n) {
        if (node.award) node.requirements.push_back(wire::list(r, [&] { return r.utf(); }));
        else for (int j = wire::count(r); j > 0; --j) r.utf();
    }
    r.boolean();
    r.take(8);  // 화면의 나무 좌표
    return {std::move(id), std::move(node)};
}
void removeNodes(Tree& tree, std::vector<std::string>& ids) {
    if (ids.empty() || tree.empty()) return;
    std::unordered_multimap<std::string, std::string> children;
    for (const auto& entry : tree) if (!entry.second.parent.empty()) children.emplace(entry.second.parent, entry.first);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (!tree.erase(ids[i])) continue;
        const auto range = children.equal_range(ids[i]);
        for (auto it = range.first; it != range.second; ++it) ids.push_back(it->second);
    }
}
void addNodes(Tree& tree, std::vector<std::pair<std::string, Node>>& additions) {
    // 부모가 뒤에 오더라도 그 부모가 등록된 뒤에만 자식을 붙인다.
    std::unordered_map<std::string, std::vector<std::size_t>> blocked;
    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < additions.size(); ++i) {
        const auto& parent = additions[i].second.parent;
        if (!parent.empty() && !tree.count(parent)) { blocked[parent].push_back(i); continue; }
        ready.push_back(i);
        while (!ready.empty()) {
            auto& pair = additions[ready.back()];
            ready.pop_back();
            auto it = blocked.find(pair.first);
            if (it != blocked.end()) {
                ready.insert(ready.end(), it->second.rbegin(), it->second.rend());
                blocked.erase(it);
            }
            tree.insert_or_assign(std::move(pair.first), std::move(pair.second));
        }
    }
}
bool completed(Reader& r, const Node* node) {
    std::unordered_set<std::string> done;
    for (int n = wire::count(r); n > 0; --n) {
        auto name = r.utf();
        if (r.boolean()) {
            r.i64();
            if (node) done.insert(std::move(name));
        } else if (node) done.erase(name);
    }
    if (!node || node->requirements.empty()) return false;
    for (const auto& group : node->requirements) {
        if (std::none_of(group.begin(), group.end(), [&](const std::string& s) { return done.count(s); })) return false;
    }
    return true;
}
std::uint32_t idHash(std::string_view id) {
    std::uint32_t h = 0, ns = 0;
    for (char c : id) {
        if (c == ':') { ns = h; h = 0; }
        else h = h * 31 + std::uint32_t(c);
    }
    h += ns * 31;
    return h ^ (h >> 16);
}
}  // namespace

void ToastManager::Impl::advancements(Reader& r) {
    const bool reset = r.boolean();
    auto additions = wire::list(r, [&] { return readNode(r, host.game.registries); });
    auto removed = wire::list(r, [&] { return wire::id(r); });
    if (reset) tree.clear();
    else removeNodes(tree, removed);
    addNodes(tree, additions);

    // 여러 개가 한꺼번에 완료되면 바닐라는 패킷을 푼 HashMap의 버킷 순서대로 알린다.
    struct Update { std::uint32_t hash; std::shared_ptr<const Award> award; };
    std::vector<Update> updates;
    std::unordered_map<std::string, std::size_t> index;
    const int count = wire::count(r);
    unsigned capacity = 1;
    while (capacity < unsigned(std::min(65536, count))) capacity <<= 1;
    for (int i = 0; i < count; ++i) {
        std::string id = wire::id(r);
        if (reset) { completed(r, nullptr); continue; }
        auto it = tree.find(id);
        const auto* node = it != tree.end() && it->second.award ? &it->second : nullptr;
        const bool done = completed(r, node);
        const auto pos = index.emplace(std::move(id), updates.size());
        if (pos.second) {
            if (index.size() > capacity * 3 / 4) capacity <<= 1;
            updates.push_back({idHash(pos.first->first), {}});
        }
        updates[pos.first->second].award = done ? node->award : nullptr;
    }
    if (!r.boolean() || updates.empty()) return;
    std::stable_sort(updates.begin(), updates.end(), [mask = capacity - 1](const Update& a, const Update& b) {
        return (a.hash & mask) < (b.hash & mask);
    });
    for (auto& u : updates) if (u.award) award(std::move(u.award));
}
bool ToastManager::handle(const Packet& p, bool canValidateProfileKeys, bool hasServerData) {
    impl->refused = false;
    if (p.id == packets::play_in::UPDATE_ADVANCEMENTS) {
        Reader r(p.body);
        impl->advancements(r);
        return true;
    }
    if (p.id == packets::play_in::LOW_DISK_SPACE_WARNING) {
        lowDiskSpace();
        return true;
    }
    if (p.id != packets::play_in::LOGIN) return false;
    impl->tree.clear();
    bindRecipes();
    if (hasServerData && !impl->warned) {
        Reader r(p.body);
        if (!canValidateProfileKeys || !packet::Login::read(r, impl->host.game.registries).enforcesSecureChat) unsecureServer();
    }
    return true;
}

}  // namespace mc
