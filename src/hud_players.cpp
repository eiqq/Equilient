#include "hud.h"
#include "item_codec.h"

#include <algorithm>
#include <set>

namespace mc {
namespace {
constexpr std::uint32_t white = 0xffffffff;
int measure(GuiGraphics& g, const Component& c) { return g.font.width(visualOrder(flatten(c, g.language))); }
std::u16string folded(const std::string& name) {  // String.CASE_INSENSITIVE_ORDER 가 견주는 글자
    auto s = utf16(name);
    for (auto& c : s) c = lowerCase(upperCase(c));
    return s;
}
Component teamName(const HudInput& in, const std::string& team, const Component& player) {
    for (const auto& t : in.teams) if (t.name == team) {
        Component name;
        name.extra = {t.prefix, player, t.suffix};
        name.style.color = t.color;
        return name;
    }
    return player;
}
Component scoreName(const std::optional<Component>& formatted, int score, char16_t color) {
    if (formatted) return *formatted;
    auto c = Component::literal(std::to_string(score));
    c.style.applyLegacy(color);
    return c;
}
}  // namespace

void Hud::sidebar(GuiGraphics& g, const HudInput& in) {
    g.nextStratum();
    const auto& board = *in.sidebar;
    std::vector<const HudInput::Score*> entries;
    for (const auto& s : board.scores) if (s.owner.empty() || s.owner.front() != '#') entries.push_back(&s);
    std::stable_sort(entries.begin(), entries.end(), [](const auto* a, const auto* b) {
        return a->value != b->value ? a->value > b->value : folded(a->owner) < folded(b->owner);
    });
    if (entries.size() > 15) entries.resize(15);
    struct Line { Component name, score; int width = 0; };
    std::vector<Line> lines;
    for (const auto* s : entries) {
        auto name = teamName(in, s->team, s->name.value_or(Component::literal(s->owner)));
        auto score = scoreName(s->formatted, s->value, u'c');
        lines.push_back({std::move(name), score, measure(g, score)});
    }
    const int titleWidth = measure(g, board.title), gap = measure(g, Component::literal(": "));
    int width = titleWidth;
    for (const auto& l : lines) width = std::max(width, measure(g, l.name) + (l.width > 0 ? gap + l.width : 0));
    const int height = int(lines.size()) * 9, bottom = g.height() / 2 + height / 3, left = g.width() - width - 3, right = g.width() - 1;
    int y = bottom - height;
    auto part = custom ? layer(g, in, HudParts::Scoreboard, {left - 2, y - 10, right - left + 2, height + 10}) : Layer{};
    if (!part) return;
    g.fill(left - 2, y - 10, right, y - 1, in.background(0.4f));
    g.fill(left - 2, y - 1, right, bottom, in.background(0.3f));
    g.text(board.title, left + width / 2 - titleWidth / 2, y - 9, white, false);
    for (const auto& l : lines) {
        g.text(l.name, left, y, white, false);
        g.text(l.score, right - l.width, y, white, false);
        y += 9;
    }
}

void Hud::tabList(GuiGraphics& g, const HudInput& in) {
    if (!in.tab) {
        tabHearts.clear();
        return;
    }
    g.nextStratum();
    std::vector<const HudInput::Player*> players;
    for (const auto& p : in.players) if (p.listed) players.push_back(&p);
    std::stable_sort(players.begin(), players.end(), [](const auto* a, const auto* b) {
        if (a->order != b->order) return a->order > b->order;
        if (a->spectator != b->spectator) return !a->spectator;
        if (a->team != b->team) return utf16(a->team) < utf16(b->team);
        return folded(a->name) < folded(b->name);
    });
    if (players.size() > 80) players.resize(80);
    struct Entry {
        Component name;
        std::optional<Component> score;
        int width = 0;
    };
    const int space = measure(g, Component::literal(" "));
    int maxName = 0, scoreWidth = in.objective == HudInput::Objective::Hearts ? 90 : 0;
    std::vector<Entry> entries;
    std::set<Uuid> listed;
    for (const auto* p : players) {
        listed.insert(p->uuid);
        Entry entry;
        entry.name = p->display ? *p->display : teamName(in, p->team, Component::literal(p->name));
        if (p->spectator) entry.name.style.italic = true;
        maxName = std::max(maxName, measure(g, entry.name));
        if (in.objective == HudInput::Objective::Number && p->score) {
            entry.score = scoreName(p->formatted, *p->score, u'e');
            entry.width = measure(g, *entry.score);
            if (entry.width > 0) scoreWidth = std::max(scoreWidth, entry.width + space);
        }
        entries.push_back(std::move(entry));
    }
    for (auto it = tabHearts.begin(); it != tabHearts.end();) {
        if (!listed.count(it->first)) it = tabHearts.erase(it);
        else ++it;
    }
    const int slots = int(players.size()), cols = std::max(1, (slots + 19) / 20), rows = (slots + cols - 1) / cols;
    const int limit = g.width() - 50, center = g.width() / 2;
    const int slot = std::min(cols * ((in.onlineMode ? 9 : 0) + maxName + scoreWidth + 13), limit) / cols;
    int width = slot * cols + (cols - 1) * 5, y = 10;
    const int start = center - width / 2;
    auto split = [&](const std::optional<Component>& text) {
        std::vector<StyledText> lines;
        if (text) lines = g.font.split(flatten(*text, g.language), limit);
        for (const auto& line : lines) width = std::max(width, g.font.width(line));
        return lines;
    };
    const auto header = split(in.header), footer = split(in.footer);
    auto part = custom ? layer(g, in, HudParts::TabList, {center - width / 2 - 1, y - 1, width / 2 * 2 + 2,
        (int(header.size() + footer.size()) + rows) * 9 + 1 + int(bool(in.header)) + int(bool(in.footer))}) : Layer{};
    if (!part) return;
    auto background = [&](int count) { g.fill(center - width / 2 - 1, y - 1, center + width / 2 + 1, y + count * 9, 0x80000000); };
    auto block = [&](const std::vector<StyledText>& lines) {
        background(int(lines.size()));
        for (const auto& text : lines) {
            g.text(text, center - g.font.width(text) / 2, y, white);
            y += 9;
        }
    };
    if (in.header) { block(header); ++y; }
    background(rows);
    const auto bg = in.backgroundForChatOnly ? 0x20ffffffu : in.background(0);
    for (int i = 0; i < slots; ++i) {
        const auto& p = *players[i];
        const auto& e = entries[i];
        const int left = start + (i / rows) * (slot + 5), top = y + i % rows * 9;
        g.fill(left, top, left + slot, top + 8, bg);
        int x = left;
        if (in.onlineMode) {
            if (in.head) in.head(g, p, x, top, 8, white);
            x += 9;
        }
        g.text(e.name, x, top, p.spectator ? 0x90ffffff : white);
        if (!p.spectator && scoreWidth > 5) {
            const int l = x + maxName + 1;
            if (in.objective == HudInput::Objective::Hearts) tabScore(g, p, l, top, scoreWidth);
            else if (e.score) g.text(*e.score, l + scoreWidth - e.width, top, white);
        }
        const int ping = p.ping;
        const char* icon = ping < 0 ? "unknown" : ping < 150 ? "5" : ping < 300 ? "4" : ping < 600 ? "3" : ping < 1000 ? "2" : "1";
        g.sprite(std::string("icon/ping_") + icon, left + slot - 11, top, 10, 8);
    }
    if (in.footer) { y += rows * 9 + 1; block(footer); }
}

void Hud::tabScore(GuiGraphics& g, const HudInput::Player& p, int x, int y, int width) {
    const int hp = p.score.value_or(0);
    auto& h = tabHearts.try_emplace(p.uuid, TabHealth{hp, hp}).first->second;
    if (hp != h.last) {
        h.until = ticks + (hp < h.last ? 20 : 10);
        h.last = hp;
        h.update = ticks;
    }
    if (ticks - h.update > 20) h.displayed = hp;
    const int value = std::max(hp, h.displayed);
    if (value <= 0) return;
    const int full = value / 2 + value % 2, count = std::max(value, 20) / 2, step = std::min((width - 4) / count, 9);
    const bool blink = h.until > ticks && (h.until - ticks) % 6 >= 3;
    if (step <= 3) {
        const float k = std::clamp(float(hp) / 20, 0.0f, 1.0f);
        const auto color = 0xff000000u | (std::uint32_t((1 - k) * 255) << 16) | (std::uint32_t(k * 255) << 8);
        const auto number = Component::literal(javaText(float(hp) / 2));
        auto text = Component::translatable("multiplayer.player.list.hp", {number});
        if (measure(g, text) > width) text = number;
        g.text(text, (2 * x + width - measure(g, text)) / 2, y, color);
        return;
    }
    auto container = [&](int i) { g.sprite(blink ? "hud/heart/container_blinking" : "hud/heart/container", x + i * step, y, 9, 9); };
    for (int i = full; i < count; ++i) container(i);
    for (int i = 0; i < full; ++i) {
        container(i);
        if (blink && i * 2 < h.displayed)
            g.sprite(i * 2 + 1 == h.displayed ? "hud/heart/half_blinking" : "hud/heart/full_blinking", x + i * step, y, 9, 9);
        if (i * 2 < hp) {
            const bool half = i * 2 + 1 == hp;
            const char* sprite = i >= 10 ? (half ? "hud/heart/absorbing_half_blinking" : "hud/heart/absorbing_full_blinking")
                                         : (half ? "hud/heart/half" : "hud/heart/full");
            g.sprite(sprite, x + i * step, y, 9, 9);
        }
    }
}

std::array<Hud::MenuItem, 9> Hud::menuItems(const HudInput& in) const {
    using M = MenuItem;
    std::array<M, 9> slots;
    std::vector<M> items;
    const bool picking = menu == Players || menu == TeamPlayers;
    std::vector<const HudInput::Player*> people;
    if (picking) for (const auto& p : menuPeople) people.push_back(&p);
    else for (const auto& p : in.players) if (!p.spectator && p.listed) people.push_back(&p);
    if (menu == Root || menu == Teams) {
        for (const auto& team : in.teams) {
            std::vector<const HudInput::Player*> members;
            for (const auto& p : in.players) if (!p.spectator && p.team == team.name) members.push_back(&p);
            if (!members.empty()) {
                const auto* chosen = members[std::size_t(team.icon) % members.size()];
                items.push_back({M::Team, team.display, chosen, &team});
            }
        }
        if (menu == Root) {
            const bool hasTeam = !items.empty();
            items = {{M::ToPlayers, Component::translatable("spectatorMenu.teleport"), nullptr, nullptr, !people.empty()},
                     {M::ToTeams, Component::translatable("spectatorMenu.team_teleport"), nullptr, nullptr, hasTeam}};
        }
    } else {
        for (const auto* p : people) items.push_back({M::Player, Component::literal(p->name), p});
    }
    if (menuPage > 0) slots[0] = {M::Previous, Component::translatable("spectatorMenu.previous_page")};
    for (int i = menuPage ? 1 : 0; i < 7 && i + menuPage * 6 < int(items.size()); ++i) slots[i] = items[i + menuPage * 6];
    slots[7] = {M::Next, Component::translatable("spectatorMenu.next_page"), nullptr, nullptr, 7 + menuPage * 6 < int(items.size())};
    slots[8] = {M::Close, Component::translatable("spectatorMenu.close")};
    return slots;
}

std::optional<Uuid> Hud::selectSpectator(const HudInput& in, int slot) {
    menuTime = in.millis;
    if (menu == Closed) {
        menu = Root;
        menuPage = 0;
        menuSlot = -1;
        return {};
    }
    if (slot < 0) slot = menuSlot;
    if (slot < 0 || slot > 8) return {};
    const auto item = menuItems(in)[slot];
    if (item.kind == MenuItem::Empty) return {};
    if (!item.enabled || menuSlot != slot) { menuSlot = slot; return {}; }
    switch (item.kind) {
        case MenuItem::ToPlayers: menu = Players; break;
        case MenuItem::ToTeams: menu = Teams; break;
        case MenuItem::Team: menu = TeamPlayers; menuTeam = item.team->name; break;
        case MenuItem::Player: return item.player->uuid;
        case MenuItem::Previous: --menuPage; return {};
        case MenuItem::Next: ++menuPage; return {};
        case MenuItem::Close: menu = Closed; break;
        default: return {};
    }
    menuPage = 0;
    menuSlot = -1;
    menuPeople.clear();
    if (menu != Players && menu != TeamPlayers) return {};
    for (const auto& p : in.players) if (!p.spectator && (menu == TeamPlayers ? p.team == menuTeam : p.listed)) menuPeople.push_back(p);
    // UUID.compareTo 는 부호 있는 long 두 개를 비교한다.
    std::stable_sort(menuPeople.begin(), menuPeople.end(), [](const auto& a, const auto& b) {
        for (int i = 0; i < 16; ++i) {
            const int flip = i % 8 == 0 ? 128 : 0;
            if (a.uuid[i] != b.uuid[i]) return (a.uuid[i] ^ flip) < (b.uuid[i] ^ flip);
        }
        return false;
    });
    return {};
}

void Hud::scrollSpectator(const HudInput& in, int wheel) {
    if (menu == Closed || wheel == 0) return;
    const auto items = menuItems(in);
    for (int i = menuSlot + wheel; i >= 0 && i < 9; i += wheel) {
        if (items[i].kind != MenuItem::Empty && items[i].enabled) {
            selectSpectator(in, i);
            break;
        }
    }
}
void Hud::spectatorMenu(GuiGraphics& g, const HudInput& in, bool label) {
    if (menu == Closed) return;
    const float a = std::clamp(float(menuTime - in.millis + 5000) / 2000, 0.0f, 1.0f);
    if (a < 1) in.moving();
    in.lasts(menuTime + 3000);
    if (a <= 0) { menu = Closed, menuPeople.clear(); return; }
    const auto items = menuItems(in);
    const auto opacity = std::uint32_t(a * 255) << 24, color = opacity | 0xffffff;
    if (label) {
        const char* prompt = menu == Root ? "spectatorMenu.root.prompt" :
                             menu == Teams ? "spectatorMenu.team_teleport.prompt" : "spectatorMenu.teleport.prompt";
        const auto message = menuSlot < 0 || items[menuSlot].kind == MenuItem::Empty ? Component::translatable(prompt) : items[menuSlot].name;
        const int w = measure(g, message);
        if (auto part = custom ? layer(g, in, HudParts::SpectatorLabel, {(g.width() - w) / 2, g.height() - 35, w, 9}) : Layer{})
            backdrop(g, in, message, (g.width() - w) / 2, g.height() - 35, w, color);
        return;
    }
    const int center = g.width() / 2, y = mth::floor(float(g.height()) - 22 * a);
    auto part = custom ? layer(g, in, HudParts::Spectator, {center - 91, y, 182, 22}) : Layer{};
    if (!part) return;
    g.sprite("hud/hotbar", center - 91, y, 182, 22, color);
    if (menuSlot >= 0) g.sprite("hud/hotbar_selection", center - 92 + menuSlot * 20, y - 1, 24, 23, color);
    for (int i = 0; i < 9; ++i) {
        const auto& item = items[i];
        if (item.kind == MenuItem::Empty) continue;
        const int x = center - 88 + i * 20;
        g.push();
        g.translate(float(x), float(y + 3));
        if (item.player) {
            if (item.team && item.team->color) g.fill(1, 1, 15, 15, *item.team->color);
            if (in.head) {
                auto player = *item.player;
                player.hat = true;
                player.flip = false;
                in.head(g, player, 2, 2, 12, color);
            }
        } else {
            const char* sprite = item.kind == MenuItem::ToPlayers ? "teleport_to_player" : item.kind == MenuItem::ToTeams ? "teleport_to_team" :
                                 item.kind == MenuItem::Next ? "scroll_right" : item.kind == MenuItem::Previous ? "scroll_left" : "close";
            g.sprite(std::string("spectator/") + sprite, 0, 0, 16, 16, item.enabled ? color : opacity | 0x3f3f3f);
        }
        g.pop();
        if (item.enabled) {
            if (const auto* key = in.hotbarKeys[i]) g.text(*key, x + 17 - g.font.width(*key), y + 12, color);
            else {
                const auto digit = Component::literal(std::to_string(i + 1));
                g.text(digit, x + 17 - measure(g, digit), y + 12, color);
            }
        }
    }
}
}  // namespace mc
