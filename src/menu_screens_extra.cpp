#include "menu_screens.h"
#include "container_screen.h"
#include "widgets.h"
#include "item_codec.h"
#include "item_tooltip.h"
#include "gen/packet_ids.h"

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <fstream>
#include <tuple>
#include <unordered_set>

namespace mc::menus {

struct MenuData {
    struct Advancement {
        std::string id, parent, background;
        Component title, description;
        ItemStack icon;
        std::vector<std::vector<std::string>> requirements;
        int frame = 0, x = 0, y = 0, completed = 0;
        bool hidden = false, progress = false;
        bool done() const { return completed > 0 && completed == int(requirements.size()); }
    };
    std::vector<Advancement> nodes;
    std::unordered_map<std::string, int> index;
    std::string selected;
    Screen* viewer = nullptr;
    enum class Change { Reset, Structure, Selection, Progress };
    std::function<void(Change)> onTree;
    std::array<std::vector<int>, 9> stats;
    std::size_t awards = 0, playerUpdates = 0;
    std::set<Uuid> hidden;
    std::map<Uuid, std::string> seen;

    int value(int type, int id) const {
        const auto& row = stats[type];
        return id >= 0 && id < int(row.size()) ? row[id] : 0;
    }
};

MenuSession makeSession() { return std::make_shared<MenuData>(); }
bool hidden(const MenuSession& session, const Uuid& id) { return session && session->hidden.count(id); }

namespace {
using Node = MenuData::Advancement;
using Change = MenuData::Change;
using Color = GuiGraphics::Color;
constexpr Color white = 0xffffffff, gray = 0xffbababa, dark = 0xff808080, black = 0xff000000;
constexpr int mined = 0, crafted = 1, used = 2, broken = 3, picked = 4, dropped = 5, killed = 6, killedBy = 7, custom = 8;
constexpr const char* blockRegistry = "minecraft:block";
constexpr const char* itemRegistry = "minecraft:item";
constexpr const char* mobRegistry = "minecraft:entity_type";
constexpr const char* statRegistry = "minecraft:custom_stat";

Component tr(std::string key) { return Component::translatable(std::move(key)); }
Component number(int n) { return Component::literal(std::to_string(n)); }
StyledText visual(const Component& c, const ScreenHost& h) { return visualOrder(flatten(c, *h.language)); }

Node readNode(Reader& r, const Registries& reg) {
    Node a;
    a.id = wire::id(r);
    if (r.boolean()) a.parent = wire::id(r);
    if (r.boolean()) {
        a.title = Component::fromNbt(readTag(r));
        a.description = Component::fromNbt(readTag(r));
        a.icon = readItemTemplate(r, reg);
        a.frame = r.varint();
        if (a.frame < 0 || a.frame > 2) a.frame = 0;
        const int flags = r.i32();
        if (flags & 1) {
            auto [ns, path] = splitId(wire::id(r));
            a.background = ns + ":textures/" + path + ".png";
        }
        a.hidden = (flags & 4) != 0;
    }
    a.requirements = wire::list(r, [&] { return wire::list(r, [&] { return r.utf(); }); });
    r.boolean();  // 통계 전송 옵션
    auto position = [](float v) { return std::isfinite(v) ? int(std::floor(std::clamp(v, -1e7f, 1e7f))) : 0; };
    a.x = position(r.f32() * 28);
    a.y = position(r.f32() * 27);
    return a;
}

void updateTree(MenuData& s, Reader& r, const Registries& reg) {
    const bool reset = r.boolean();
    auto additions = wire::list(r, [&] { return readNode(r, reg); });
    std::unordered_set<std::string> removed;
    for (int n = wire::count(r); n > 0; --n) removed.insert(wire::id(r));
    if (reset) {
        s.nodes.clear();
        s.index.clear();
        s.selected.clear();
    } else if (!removed.empty()) {
        // 부모가 항상 먼저 있으므로 자손까지 한 번에 지운다.
        s.index.clear();
        int next = 0;
        for (int i = 0; i < int(s.nodes.size()); ++i) {
            auto& node = s.nodes[i];
            if (removed.count(node.parent)) removed.insert(node.id);
            if (removed.count(node.id)) continue;
            s.index.emplace(node.id, next);
            if (i != next) s.nodes[next] = std::move(node);
            ++next;
        }
        s.nodes.resize(next);
    }
    // 부모가 뒤늦게 온 자식은 다음 순회에서 붙는다. 형제 순서도 패킷 순서를 따른다.
    std::vector<int> pending, order;
    std::unordered_map<std::string, std::vector<int>> waiting;
    for (int i = 0; i < int(additions.size()); ++i) {
        auto& node = additions[i];
        if (!node.parent.empty() && !s.index.count(node.parent)) waiting[node.parent].push_back(i);
        else pending.push_back(i);
    }
    std::make_heap(pending.begin(), pending.end(), std::greater<int>());
    while (!pending.empty()) {
        std::pop_heap(pending.begin(), pending.end(), std::greater<int>());
        const int i = pending.back();
        pending.pop_back();
        auto& node = additions[i];
        auto children = waiting.find(node.id);
        if (children != waiting.end()) {
            for (int child : children->second) {
                if (child < i) order.push_back(child);
                else {
                    pending.push_back(child);
                    std::push_heap(pending.begin(), pending.end(), std::greater<int>());
                }
            }
            waiting.erase(children);
        }
        auto [it, inserted] = s.index.emplace(node.id, int(s.nodes.size()));
        if (inserted) s.nodes.push_back(std::move(node));
        else if (s.nodes[it->second].parent == node.parent) s.nodes[it->second] = std::move(node);
        if (pending.empty()) {
            pending.swap(order);
            std::make_heap(pending.begin(), pending.end(), std::greater<int>());
        }
    }
    for (int n = wire::count(r); n > 0; --n) {
        auto pos = s.index.find(wire::id(r));
        std::unordered_set<std::string> complete;
        for (int m = wire::count(r); m > 0; --m) {
            std::string name = r.utf();
            if (r.boolean()) {
                r.i64();
                complete.insert(std::move(name));
            } else complete.erase(name);
        }
        if (pos == s.index.end()) continue;
        Node& node = s.nodes[pos->second];
        node.completed = 0;
        node.progress = true;
        for (const auto& group : node.requirements)
            if (std::any_of(group.begin(), group.end(), [&](const auto& name) { return complete.count(name); })) ++node.completed;
    }
    r.boolean();  // 토스트 표시 여부. 창의 진행도는 항상 반영한다.
    if (s.onTree) s.onTree(reset ? Change::Reset : additions.empty() && removed.empty() ? Change::Progress : Change::Structure);
}
}  // namespace

bool hasStatistic(const MenuSession& session, const std::set<int>* entries, bool crafting) {
    if (session && entries)
        for (int id : *entries) if (session->value(crafting ? crafted : mined, id) > 0) return true;
    return false;
}

bool handle(const MenuSession& session, const Game& game, const Packet& packet) {
    if (!session) return false;
    MenuData& s = *session;
    Reader r(packet.body);
    const Registries& reg = game.registries;
    switch (packet.id) {
    case packets::play_in::LOGIN:
        s.nodes.clear(), s.index.clear(), s.selected.clear();
        s.stats = {};
        s.awards = s.playerUpdates = 0;
        return true;
    case packets::play_in::AWARD_STATS:
        for (int n = wire::count(r); n > 0; --n) {
            int type = wire::index(r, reg, "minecraft:stat_type");
            if (type >= int(s.stats.size())) throw ProtocolError("알 수 없는 통계 종류");
            const char* key = type == mined ? blockRegistry : type == custom ? statRegistry : type >= killed ? mobRegistry : itemRegistry;
            int id = wire::index(r, reg, key);
            if (s.stats[type].empty()) s.stats[type].resize(reg.size(key));
            s.stats[type][id] = r.varint();
        }
        ++s.awards;
        return true;
    case packets::play_in::SELECT_ADVANCEMENTS_TAB: {
        std::string id = r.boolean() ? wire::id(r) : "";
        s.selected = s.index.count(id) ? std::move(id) : "";
        if (s.onTree) s.onTree(Change::Selection);
        return true;
    }
    case packets::play_in::UPDATE_ADVANCEMENTS:
        updateTree(s, r, reg);
        return true;
    case packets::play_in::ADD_ENTITY: {
        // 탭 목록에만 있던 플레이어는 나간 뒤 전체 목록에 남지 않는다.
        const Entity* entity = game.entities.find(r.varint());
        if (entity) {
            auto found = game.players.find(entity->uuid);
            if (found != game.players.end()) s.seen[entity->uuid] = found->second.profile.string("name");
        }
        break;
    }
    case packets::play_in::PLAYER_INFO_UPDATE:
        if (r.u8() & mc::packet::PlayerInfoUpdate::AddPlayer) ++s.playerUpdates;
        break;
    case packets::play_in::PLAYER_INFO_REMOVE:
        ++s.playerUpdates;
        break;
    }
    return false;
}

namespace {
class Submenu : public WidgetScreen {
public:
    Submenu(ScreenHost& h, MenuSession data, std::function<void()> back)
        : WidgetScreen(h), session(data ? std::move(data) : makeSession()), onBack(std::move(back)) {}
    void close() override {
        if (onBack) onBack();
        else if (host.open) host.open(nullptr);
    }
protected:
    MenuSession session;
    std::function<void()> onBack;
    void done() {
        add<Button>({(width - 200) / 2, height - 26, 200, 20}, tr("gui.done"), [this] { close(); }).tabGroup = 1;
    }
};

struct TaskView {
    int index, parent, width = 0, progressWidth = 0;
    int completed = -1;
    std::vector<StyledText> title, description;
    StyledText progress;
    std::string sprite;

    TaskView(const Node& n, int i, int p) : index(i), parent(p) { update(n); }
    void update(const Node& n) {
        int amount = n.progress ? n.completed : -1;
        if (!sprite.empty() && amount == completed) return;
        completed = amount;
        width = 0;
        const char* frames[] = {"task", "challenge", "goal"};
        sprite = std::string("advancements/") + frames[n.frame] + (n.done() ? "_frame_obtained" : "_frame_unobtained");
    }
    void wrap(const Node& n, ScreenHost& h) {
        auto& font = *h.font;
        title = font.split(flatten(n.title, *h.language), 163);
        int w = 80;
        for (const auto& line : title) w = std::max(w, font.width(line));
        w += 29;
        const int total = int(n.requirements.size());
        if (total > 1) {
            auto label = [&](int v) { return visual(Component::translatable("advancements.progress", {number(v), number(total)}), h); };
            w += 8 + font.width(label(total));
            if (n.progress) {
                progress = label(n.completed);
                progressWidth = font.width(progress);
            }
        }
        auto desc = n.description;
        if (!desc.style.color) desc.style.color = n.frame == 1 ? 0xaa00aa : 0x55ff55;
        const auto parts = flatten(desc, *h.language);
        int best = INT_MAX;
        for (int margin : {0, 10, -10, 25, -25}) {
            auto lines = font.split(parts, w - margin);
            int longest = 0;
            for (const auto& line : lines) longest = std::max(longest, font.width(line));
            const int distance = std::abs(w - longest);
            if (distance < best) {
                best = distance;
                description = std::move(lines);
                width = std::max(w, longest) + 8;
            }
            if (distance <= 10) break;
        }
    }
    void tooltip(GuiGraphics& g, const Node& n, int x, int y, int leftPos, int screenWidth) const {
        int h = 17 + int(title.size()) * 9, top = y + (26 - h) / 2;
        int d = int(description.size()) * 9 + 6;
        bool over = top + h + d >= 113;
        bool flip = leftPos + x + width + 26 >= screenWidth;
        int left = flip ? x - width + 32 : x;
        if (!description.empty()) g.sprite("advancements/title_box", left, over ? top - d : top, width, h + d);
        const int total = int(n.requirements.size());
        const int a = total ? int((float(n.completed) / float(total)) * float(width)) : 0;
        if (a < 2 || a > width - 2) {
            g.sprite(a < 2 ? "advancements/box_unobtained" : "advancements/box_obtained", left, top, width, h);
        } else {
            g.spritePart("advancements/box_obtained", 200, h, 0, 0, left, top, a, h);
            g.spritePart("advancements/box_unobtained", 200, h, 200 - width + a, 0, left + a, top, width - a, h);
        }
        g.sprite(sprite, x + 3, y, 26, 26);
        int lineY = top + 9;
        for (const auto& line : title) {
            g.text(line, flip ? left + 5 : x + 32, lineY, white);
            lineY += 9;
        }
        if (!progress.empty()) g.text(progress, (flip ? x : x + width - 5) - progressWidth, top + 9, white);
        lineY = over ? top - d + 7 : top + h;
        for (const auto& line : description) {
            g.text(line, left + 5, lineY, 0xff00ff00);
            lineY += 9;
        }
        g.item(n.icon, x + 8, y + 5);
    }
};

struct TreeTab {
    std::string id, sprite, selectedSprite;
    GuiRect box;
    int iconX, iconY;
    int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
    std::vector<TaskView> tasks;
    std::vector<int> order;
    bool centered = false;
    double scrollX = 0, scrollY = 0;
    float fade = 0;
    int hovered = -1;
    TreeTab(int i, const Node& n) : id(n.id) {
        const int side = i < 16 ? i / 8 : 2 + (i - 16) / 5;
        const int j = side < 2 ? i % 8 : (i - 16) % 5;
        constexpr const char* names[] = {"above", "below", "left", "right"};
        sprite = std::string("advancements/tab_") + names[side] + "_";
        if (side < 2) {
            box = {32 * j, side ? 136 : -28, 28, 32};
            iconX = box.x + 6;
            iconY = box.y + (side ? 6 : 9);
            sprite += j == 0 ? "left" : j == 7 ? "right" : "middle";
        } else {
            box = {side == 2 ? -28 : 248, j * 28, 32, 28};
            iconX = box.x + (side == 2 ? 10 : 6);
            iconY = box.y + 5;
            sprite += j == 0 ? "top" : j == 4 ? "bottom" : "middle";
        }
        selectedSprite = sprite + "_selected";
    }
    bool inside(double x, double y) const { return x > box.x && x < box.right() && y > box.y && y < box.bottom(); }
    void append(const Node& node, int i, int parent) {
        minX = std::min(minX, node.x);
        minY = std::min(minY, node.y);
        maxX = std::max(maxX, node.x + 28);
        maxY = std::max(maxY, node.y + 27);
        tasks.emplace_back(node, i, parent);
    }
    void arrange() {
        // 깊은 트리도 재귀 없이 부모부터 그린다.
        std::vector<int> first(tasks.size(), -1), next(tasks.size(), -1);
        for (int i = int(tasks.size()) - 1; i > 0; --i) {
            auto& child = first[tasks[i].parent];
            next[i] = child;
            child = i;
        }
        int k = 0;
        while (k >= 0) {
            order.push_back(k);
            if (first[k] >= 0) k = first[k];
            else {
                while (k >= 0 && next[k] < 0) k = tasks[k].parent;
                if (k >= 0) k = next[k];
            }
        }
    }
    void scroll(double dx, double dy) {
        if (maxX - minX > 234) scrollX = std::min(0., std::max(double(234 - maxX), scrollX + dx));
        if (maxY - minY > 113) scrollY = std::min(0., std::max(double(113 - maxY), scrollY + dy));
    }
    int x() const { return int(std::floor(scrollX)); }
    int y() const { return int(std::floor(scrollY)); }
    void update(const std::vector<Node>& nodes, int mx, int my) {
        hovered = -1;
        if (mx > 0 && mx < 234 && my > 0 && my < 113) {
            for (int i = 0; i < int(tasks.size()); ++i) {
                const auto& n = nodes[tasks[i].index];
                int dx = mx - x() - n.x, dy = my - y() - n.y;
                if ((!n.hidden || n.done()) && dx >= 0 && dx <= 26 && dy >= 0 && dy <= 26) {
                    hovered = i;
                    break;
                }
            }
        }
        fade = hovered < 0 ? std::max(0.f, fade - .12f) : std::min(.3f, fade + .06f);
    }
    void center() {
        if (centered) return;
        scrollX = 117 - (maxX + minX) / 2;
        scrollY = 56 - (maxY + minY) / 2;
        centered = true;
    }
    void draw(GuiGraphics& g, const std::vector<Node>& nodes, int left, int top) {
        center();
        const int dx = x(), dy = y();
        g.enableScissor(left, top, left + 234, top + 113);
        g.push();
        g.translate(float(left), float(top));
        for (int i = -1; i <= 15; ++i) for (int j = -1; j <= 8; ++j) {
            int tx = dx % 16 + 16 * i, ty = dy % 16 + 16 * j;
            g.blit(nodes[tasks.front().index].background, tx, ty, tx + 16, ty + 16, 0, 1, 0, 1);
        }
        for (bool shadow : {true, false}) for (int i : order) {
            const auto& task = tasks[i];
            if (task.parent < 0) continue;
            const auto& n = nodes[task.index];
            const auto& p = nodes[tasks[task.parent].index];
            int x0 = dx + p.x + 13, x1 = dx + n.x + 13, mid = x0 + 17;
            int y0 = dy + p.y + 13, y1 = dy + n.y + 13;
            if (shadow) {
                for (int t = -1; t <= 1; ++t) g.horizontalLine(mid + (t == 0), x0, y0 + t, black);
                for (int t = -1; t <= 1; ++t) g.horizontalLine(x1, mid - 1, y1 + t, black);
                g.verticalLine(mid - 1, y1, y0, black);
                g.verticalLine(mid + 1, y1, y0, black);
            } else {
                g.horizontalLine(mid, x0, y0, white);
                g.horizontalLine(x1, mid, y1, white);
                g.verticalLine(mid, y1, y0, white);
            }
        }
        for (int i : order) {
            const auto& task = tasks[i];
            const auto& n = nodes[task.index];
            if (n.hidden && !n.done()) continue;
            g.sprite(task.sprite, dx + n.x + 3, dy + n.y, 26, 26);
            g.item(n.icon, dx + n.x + 8, dy + n.y + 5);
        }
        g.pop();
        g.disableScissor();
    }
};

class Advancements final : public Submenu {
    addons::Panel panel() const override { return {"advancements", false, {}, left, top, 252, 140}; }
    std::vector<TreeTab> tabs;
    int left = 0, top = 0, current = -1, mx = -1, my = -1;
    bool scrolling = false;
    const Component title = tr("gui.advancements"), empty = tr("advancements.empty"), sad = tr("advancements.sad_label");
    const Component* screenTitle() const override { return &title; }
    const Node& root(const TreeTab& tab) const { return session->nodes[tab.tasks.front().index]; }
    void select(int i) {
        current = i;
        session->selected = tabs[i].id;
        if (host.send) host.send(packets::play_out::SEEN_ADVANCEMENTS, Writer().varint(0).utf(tabs[i].id));
    }
    void detach() {
        if (session->viewer == this) {
            session->viewer = nullptr;
            session->onTree = {};
        }
    }
    void rebuild(Change change) {
        const bool reset = change == Change::Reset;
        if (change == Change::Progress) {
            for (auto& tab : tabs) {
                tab.fade = 0;
                tab.hovered = -1;
                for (auto& task : tab.tasks) task.update(session->nodes[task.index]);
            }
        } else if (change != Change::Selection) {
            auto old = std::move(tabs);
            tabs.clear();
            const auto& nodes = session->nodes;
            std::vector<int> tabFor(nodes.size(), -1), parent(nodes.size(), -1);
            for (int i = 0; i < int(nodes.size()); ++i) {
                const Node& n = nodes[i];
                if (n.parent.empty()) {
                    if (n.icon.empty() || n.background.empty() || tabs.size() >= 26) continue;
                    tabFor[i] = int(tabs.size());
                    auto& tab = tabs.emplace_back(tabFor[i], n);
                    if (!reset) for (const auto& prev : old) if (prev.id == n.id) {
                        tab.scrollX = prev.scrollX;
                        tab.scrollY = prev.scrollY;
                        tab.centered = prev.centered;
                        tab.minX = prev.minX;
                        tab.minY = prev.minY;
                        tab.maxX = prev.maxX;
                        tab.maxY = prev.maxY;
                    }
                } else {
                    const int p = session->index.at(n.parent);
                    tabFor[i] = tabFor[p];
                    parent[i] = parent[p];
                }
                if (tabFor[i] < 0 || n.icon.empty()) continue;
                auto& tab = tabs[tabFor[i]];
                tab.append(n, i, parent[i]);
                parent[i] = int(tab.tasks.size()) - 1;
            }
            for (auto& tab : tabs) {
                tab.arrange();
                if constexpr (MC >= 260400) tab.center();  // centerIfNeeded: 처음 볼 때가 아니라 만들 때
            }
        }
        current = -1;
        if (!reset) for (int i = 0; i < int(tabs.size()); ++i)
            if (tabs[i].id == session->selected) current = i;
        if (change != Change::Selection && current < 0 && !tabs.empty()) select(0);
    }
public:
    using Submenu::Submenu;
    ~Advancements() override { detach(); }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        left = (w - 252) / 2;
        top = (h - 140) / 2;
        if (session->viewer != this) {
            session->viewer = this;
            session->onTree = [this](Change change) { rebuild(change); };
            // 리스너 등록 중 한 번, 화면 초기화 마지막에 한 번 선택을 보고한다.
            rebuild(Change::Reset);
            if (current >= 0) select(current);
        } else {
            for (auto& tab : tabs) for (auto& task : tab.tasks) task.width = 0;
        }
        done();
    }
    void closed() override {
        detach();
        if (host.send) host.send(packets::play_out::SEEN_ADVANCEMENTS, Writer().varint(1));
    }
    void tick() override {
        if (current >= 0) tabs[current].update(session->nodes, mx - left - 9, my - top - 18);
    }
    void moved(double x, double y) override { WidgetScreen::moved(x, y); mx = int(x); my = int(y); }
    bool pressed(const MousePress& e) override {
        if (e.button == 1) for (int i = 0; i < int(tabs.size()); ++i) if (tabs[i].inside(e.x - left, e.y - top)) {
            select(i);
            break;
        }
        return WidgetScreen::pressed(e);
    }
    bool key(const KeyPress& e) override {
        static const int advancementsKey = host.options.keys.find("key.advancements");
        if (e.key && e.key == host.options.keys[advancementsKey].key) { close(); return true; }
        return WidgetScreen::key(e);
    }
    bool dragged(const MousePress& e, double dx, double dy) override {
        if (e.button == 1 && scrolling && current >= 0) tabs[current].scroll(dx, dy);
        scrolling = e.button == 1;
        return scrolling;
    }
    bool released(const MousePress& e) override {
        scrolling = false;
        return WidgetScreen::released(e);
    }
    bool scrolled(double, double, double dx, double dy) override {
        if (current < 0) return false;
        tabs[current].scroll((MC >= 260400 ? -dx : dx) * 16, dy * 16);
        return true;
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        mx = x;
        my = y;
        background(host, g);
        g.text(title, (width - widgets::width(host, title)) / 2, 12, white);
        drawWidgets(g, x, y, partial);
        g.nextStratum();
        int l = left + 9, t = top + 18;
        if (current < 0) {
            g.fill(l, t, l + 234, t + 113, black);
            g.centeredText(empty, l + 117, t + 52, white);
            g.centeredText(sad, l + 117, t + 104, white);
        } else tabs[current].draw(g, session->nodes, l, t);
        g.nextStratum();
        g.blit("minecraft:textures/gui/advancements/window.png", left, top, left + 252, top + 140, 0, 252.f / 256, 0, 140.f / 256);
        if (tabs.size() > 1) {
            for (int i = 0; i < int(tabs.size()); ++i) {
                const auto& tab = tabs[i];
                g.sprite(i == current ? tab.selectedSprite : tab.sprite, left + tab.box.x, top + tab.box.y, tab.box.w, tab.box.h);
                if (i != current && tab.inside(x - left, y - top)) g.cursor = 11;
            }
            for (const auto& tab : tabs) g.item(root(tab).icon, left + tab.iconX, top + tab.iconY);
        }
        if (scrolling && current >= 0) {
            const bool wide = tabs[current].maxX - tabs[current].minX > 234, tall = tabs[current].maxY - tabs[current].minY > 113;
            if (wide || tall) g.cursor = wide && tall ? 9 : wide ? 7 : 8;
        }
        g.text(current < 0 ? title : root(tabs[current]).title, left + 8, top + 6, 0xff404040, false);
        if (current >= 0) {
            auto& tab = tabs[current];
            g.push();
            g.translate(float(l), float(t));
            g.nextStratum();
            g.fill(0, 0, 234, 113, Color(tab.fade * 255.f) << 24);
            if (tab.hovered >= 0) {
                auto& task = tab.tasks[tab.hovered];
                const auto& n = session->nodes[task.index];
                if (!task.width) task.wrap(n, host);
                task.tooltip(g, n, tab.x() + n.x, tab.y() + n.y, left, width);
            }
            g.pop();
        }
        if (tabs.size() > 1) for (const auto& tab : tabs) if (tab.inside(x - left, y - top))
            g.deferTooltip(host.font->split(flatten(root(tab).title, g.language), 170), x, y);
    }
};
}  // namespace

ScreenPtr advancements(ScreenHost& h, MenuSession session, Action back) {
    return std::make_unique<Advancements>(h, std::move(session), std::move(back));
}
namespace {
enum class Formatter { Whole, Time, Distance, Damage };

std::string formatValue(int n, Formatter kind = Formatter::Whole) {
    auto decimal = [](double v, const char* unit) {
        char buffer[64];
        auto end = std::to_chars(buffer, buffer + sizeof buffer, v, std::chars_format::fixed, 2).ptr;
        return std::string(buffer, end) + unit;
    };
    if (kind == Formatter::Damage) return decimal(n * .1, "");
    if (kind == Formatter::Time) {
        double seconds = n / 20., minutes = seconds / 60, hours = minutes / 60, days = hours / 24, years = days / 365;
        if (years > .5) return decimal(years, " y");
        if (days > .5) return decimal(days, " d");
        if (hours > .5) return decimal(hours, " h");
        if (minutes > .5) return decimal(minutes, " min");
        return javaText(seconds) + " s";
    }
    if (kind == Formatter::Distance) {
        const double m = n / 100., km = m / 1000;
        if (km > .5) return decimal(km, " km");
        if (m > .5) return decimal(m, " m");
        return std::to_string(n) + " cm";
    }
    auto text = std::to_string(n);
    for (int i = int(text.size()) - 3; i > int(n < 0); i -= 3) text.insert(i, 1, ',');
    return text;
}

const auto& statFormats() {
    // 바닐라 포매터별로 같은 입력의 출력이 다르므로 원본의 표본에서 종류를 판별한다.
    static const auto formats = [] {
        std::unordered_map<std::string, Formatter> table;
        std::ifstream input("data/menu_stats.tsv");
        if (!input) throw std::runtime_error("data/menu_stats.tsv 없음");
        std::string key, value;
        while (std::getline(input, key, '\t') && std::getline(input, value)) {
            for (auto kind : {Formatter::Whole, Formatter::Damage, Formatter::Distance, Formatter::Time})
                if (formatValue(12345, kind) == value) table.emplace(key, kind);
            if (!table.count(key)) throw std::runtime_error("알 수 없는 통계 단위: " + key);
        }
        return table;
    }();
    return formats;
}

Component translateId(std::string prefix, std::string id) {
    std::replace(id.begin(), id.end(), ':', '.');
    return tr(prefix + id);
}
struct StatText {
    StyledText text;
    int width = 0;
    void set(ScreenHost& h, const Component& c) {
        text = visual(c, h);
        width = h.font->width(text);
    }
    void right(GuiGraphics& g, int x, int y, Color color) const { g.text(text, x - width, y, color); }
};
struct GeneralRow {
    int id = 0, amount = 0;
    Formatter format = Formatter::Whole;
    std::u16string key;
    StyledText label;
    StatText value;
};
struct ItemRow {
    int id = 0, block = -1;
    ItemStack icon;
    std::array<int, 6> values{};
    std::array<StatText, 6> labels;
};
struct MobRow {
    StyledText name, kills, deaths;
    bool hasKills = false, hasDeaths = false;
};

class Statistics final : public Submenu {
    addons::Panel panel() const override { return {"statistics"}; }
    const Component* screenTitle() const override { static const auto title = tr("gui.stats"); return &title; }
    std::vector<GeneralRow> general;
    std::vector<ItemRow> items;
    std::vector<MobRow> mobs;
    std::array<SelectionList*, 3> lists{};
    std::array<std::unique_ptr<Button>, 6> sortButtons;
    std::size_t awards = 0;
    bool requested = false, loading = true;
    int page = 0, sortColumn = -1, direction = 0, focusedColumn = 0;
    int loadingWidth = 0;
    const Component waitingText = tr("multiplayer.downloadingStats");
    const std::vector<Component> labels = {tr("stat.generalButton"), tr("stat.itemsButton"), tr("stat.mobsButton")};
    static constexpr int columns[] = {mined, broken, crafted, used, picked, dropped};

    void sort() {
        if (!direction) return;
        std::sort(items.begin(), items.end(), [this](const ItemRow& a, const ItemRow& b) {
            int u = a.values[sortColumn], v = b.values[sortColumn];
            if (u == v) { u = a.id; v = b.id; }
            return direction == 1 ? u < v : u > v;
        });
    }
    void makeRows() {
        general.clear();
        items.clear();
        mobs.clear();
        const auto& reg = host.game.registries;
        const auto& formats = statFormats();
        for (int id = 0, end = reg.size(statRegistry); id < end; ++id) {
            const auto& name = reg.name(statRegistry, id);
            auto& row = general.emplace_back();
            auto parts = flatten(translateId("stat.", name), *host.language);
            for (const auto& part : parts) row.key += part.text;
            row.label = visualOrder(parts);
            row.id = id;
            row.amount = session->value(custom, id);
            row.format = formats.at(name);
            row.value.set(host, Component::literal(formatValue(row.amount, row.format)));
        }
        std::sort(general.begin(), general.end(), [](const GeneralRow& a, const GeneralRow& b) { return a.key < b.key; });
        for (int id = 0, end = reg.size(itemRegistry); id < end; ++id) {
            const auto& name = reg.name(itemRegistry, id);
            if (name == "minecraft:air") continue;
            const auto& block = itemInfo(name).block;
            const int blockId = block.empty() ? -1 : reg.id(blockRegistry, block);
            std::array<int, 6> values;
            values[0] = blockId < 0 ? -1 : session->value(mined, blockId);
            for (int c = 1; c < 6; ++c) values[c] = session->value(columns[c], id);
            if (*std::max_element(values.begin(), values.end()) <= 0) continue;
            auto& row = items.emplace_back();
            row.id = id;
            row.block = blockId;
            row.icon = newItemStack(name);
            row.values = values;
            for (int c = 0; c < 6; ++c)
                row.labels[c].set(host, c == 0 && blockId < 0 ? tr("stats.none") : Component::literal(formatValue(values[c])));
        }
        sort();
        for (int id = 0, end = reg.size(mobRegistry); id < end; ++id) {
            int k = session->value(killed, id), d = session->value(killedBy, id);
            if (k <= 0 && d <= 0) continue;
            auto name = translateId("entity.", reg.name(mobRegistry, id));
            auto& row = mobs.emplace_back();
            row.name = visual(name, host);
            row.hasKills = k != 0;
            row.hasDeaths = d != 0;
            row.kills = visual(k ? Component::translatable("stat_type.minecraft.killed", {number(k), name})
                                 : Component::translatable("stat_type.minecraft.killed.none", {name}), host);
            row.deaths = visual(d ? Component::translatable("stat_type.minecraft.killed_by", {name, number(d)})
                                  : Component::translatable("stat_type.minecraft.killed_by.none", {name}), host);
        }
    }
    void configureSort() {
        for (int c = 0; c < 6; ++c) {
            auto label = translateId("stat_type.", host.game.registries.name("minecraft:stat_type", columns[c]));
            auto& button = sortButtons[c];
            button = std::make_unique<Button>(host, GuiRect{}, label, [this, c] {
                direction = c != sortColumn ? -1 : direction == -1 ? 1 : 0;
                sortColumn = direction ? c : -1;
                sort();
            });
            button->kind = Button::Image;
            button->sprite = "statistics/header";
            button->spriteHighlighted = "container/slot";
            button->tooltip = label;
        }
    }
    void drawItem(GuiGraphics& g, int i, GuiRect b, int mx, int my, float partial) {
        static const char* icons[] = {"statistics/block_mined", "statistics/item_broken", "statistics/item_crafted",
                                      "statistics/item_used", "statistics/item_picked_up", "statistics/item_dropped"};
        const int x = b.x + 2, y = b.y + 2;
        const bool focusRow = lists[1]->focused && lists[1]->selected == i && lists[1]->byKeys();
        if (i == 0) {
            for (int c = 0; c < 6; ++c) {
                auto& button = *sortButtons[c];
                button.box = {x + 57 + 40 * c, y + 1, 18, 18};
                button.keyboardFocus = true;
                button.setFocused(focusRow && focusedColumn == c);
                button.draw(g, mx, my, partial);
                g.sprite(icons[c], button.box.x, button.box.y, 18, 18);
            }
            if (direction) g.sprite(direction == 1 ? "statistics/sort_up" : "statistics/sort_down", x + 39 + 40 * sortColumn, y + 1, 18, 18);
            return;
        }
        const auto& row = items[i - 1];
        g.sprite("container/slot", x, y, 18, 18);
        g.item(row.icon, x + 1, y + 1);
#if MC >= 260400  // ItemDisplayWidget: 테가 없어지고, 키보드로 골라도 설명이 뜬다
        const bool over = !host.byKeys() && mx >= x && mx < x + 18 && my >= y && my < y + 18 && g.containsPointInScissor(mx, my);
        if (over || focusRow)
            drawItemTip(g, row.icon, itemTip(g, row.icon, itemTooltip(row.icon, containers::advanced(host), &host.game.registries)), mx, my,
                        over ? std::nullopt : std::optional<GuiRect>(GuiRect{x, y, 18, 18}));
#else
        if (focusRow) g.outline(x, y, 18, 18, white);
        if (mx >= x && mx < x + 18 && my >= y && my < y + 18 && g.containsPointInScissor(mx, my))
            drawItemTooltip(g, row.icon, x + 18, y + 18, false, &host.game.registries);
#endif
        for (int c = 0; c < 6; ++c) row.labels[c].right(g, x + 75 + 40 * c, y + 5, i % 2 ? gray : white);
    }
    TabBar* bar = nullptr;
    bool available(int p) const { return p == 0 || (!loading && (p == 1 ? !items.empty() : !mobs.empty())); }
    void choose(int p) {
        if (available(p)) page = p;
        bar->selected = page;
        if (!loading) for (int i = 0; i < 3; ++i) lists[i]->visible = i == page;
    }
    void setup() {
        std::array<double, 3> scroll{};
        for (int i = 0; i < 3; ++i) if (lists[i]) scroll[i] = lists[i]->scroll;
        clearWidgets();
        if (!loading) {
            done();
            makeRows();
            configureSort();
        }
        auto names = labels;
        for (int i = 1; i < 3; ++i) if (!available(i)) names[i].style.color = 0xa0a0a0;
        bar = &add<TabBar>({0, 0, width, 24}, std::move(names), page, [this](int p) { choose(p); });
        if (loading) { done(); return; }
        const int counts[] = {int(general.size()), items.empty() ? 0 : 1 + int(items.size()), int(mobs.size())};
        const int sizes[] = {14, 22, 36};
        for (int i = 0; i < 3; ++i) {
            auto& list = add<SelectionList>({0, 24, width, height - 57}, counts[i], sizes[i], 280);
            list.background = list.separators = false;
            list.showSelection = i != 1;
            list.setScroll(scroll[i]);
            lists[i] = &list;
        }
        lists[0]->drawRow = [this](GuiGraphics& g, int i, GuiRect b, int, int, float) {
            const auto& row = general[i];
            const Color color = i % 2 ? gray : white;
            g.text(row.label, b.x + 4, b.y + 3, color);
            row.value.right(g, b.right() - 6, b.y + 3, color);
        };
        lists[1]->drawRow = [this](GuiGraphics& g, int i, GuiRect b, int x, int y, float a) { drawItem(g, i, b, x, y, a); };
        lists[1]->onClick = [this](int i, const MousePress& e) {
            if (!i) {
                auto b = lists[1]->rowBox(0);
                for (int c = 0; c < 6; ++c) {
                    auto& button = *sortButtons[c];
                    button.box = {b.x + 59 + 40 * c, b.y + 3, 18, 18};
                    if (button.pressed(e)) { focusedColumn = c; return true; }
                }
            } else {
                auto b = lists[1]->rowBox(i);
                return e.x >= b.x + 2 && e.x < b.x + 20 && e.y >= b.y + 2 && e.y < b.y + 20;
            }
            return false;
        };
        lists[2]->drawRow = [this](GuiGraphics& g, int i, GuiRect b, int, int, float) {
            const auto& row = mobs[i];
            g.text(row.name, b.x + 4, b.y + 3, white);
            constexpr int gap = MC >= 260400 ? 13 : 12;
            g.text(row.kills, b.x + 14, b.y + gap, row.hasKills ? gray : dark);
            g.text(row.deaths, b.x + 14, b.y + gap + 9, row.hasDeaths ? gray : dark);
        };
        choose(available(page) ? page : 0);
    }
    void sync() {
        if (awards == session->awards) return;
        awards = session->awards;
        if (loading) {
            loading = false;
            setup();
            return;
        }
        // 창이 열린 동안 추가 통계는 기존 행의 수치만 바꾼다. 몹 설명은 처음 만든 뒤 고정된다.
        for (auto& row : general) {
            int amount = session->value(custom, row.id);
            if (amount != row.amount) {
                row.amount = amount;
                row.value.set(host, Component::literal(formatValue(amount, row.format)));
            }
        }
        for (auto& row : items) for (int c = row.block < 0 ? 1 : 0; c < 6; ++c) {
            int amount = session->value(columns[c], c ? row.id : row.block);
            if (amount != row.values[c]) {
                row.values[c] = amount;
                row.labels[c].set(host, Component::literal(formatValue(amount)));
            }
        }
    }
    int tabAt(double x, double y) const {
        int span = std::max(0, std::min(400, width) - 28);
        int left = ((width - span) / 2 + 1) & ~1;
        int w = (span / 3 + 1) & ~1;
        return y >= 0 && y < 24 && x >= left && x < left + w * 3 ? int(x - left) / w : -1;
    }
public:
    using Submenu::Submenu;
    void layout(int w, int h) override {
        Screen::layout(w, h);
        if (loading) loadingWidth = widgets::width(host, waitingText);
        setup();
        if (!requested) {
            requested = true;
            awards = session->awards;
            if (host.send) host.send(packets::play_out::CLIENT_COMMAND, Writer().varint(1));
        }
    }
    void tick() override { sync(); }
    bool pressed(const MousePress& e) override {
        sync();
        int p = tabAt(e.x, e.y);
        if (p >= 0 && !available(p)) return false;
        return WidgetScreen::pressed(e);
    }
    bool key(const KeyPress& e) override {
        sync();
        if (page == 1 && focused() == lists[1] && lists[1]->selected == 0) {
            lists[1]->keyboardFocus = true;
            if (sortButtons[focusedColumn]->key(e)) return true;
            if (e.key == 79 || e.key == 80) {
                focusedColumn = std::clamp(focusedColumn + (e.key == 79 ? 1 : -1), 0, 5);
                return true;
            }
        }
        if (e.mods.control()) {
            int p = page;
            if (e.key == 43) {
                do { p = (p + (e.mods.shift() ? 2 : 1)) % 3; } while (!available(p));
            } else if (e.code >= '0' && e.code <= '9') p = std::min(2, (e.code - '0' + 9) % 10);
            else if (e.key >= 89 && e.key <= 98) p = std::min(2, e.key - 89);
            else return WidgetScreen::key(e);
            if (p != page && available(p)) {
                choose(p);
                if (host.sound) host.sound("minecraft:ui.button.click", .25f, 1.f);
            }
            return true;
        }
        return WidgetScreen::key(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        sync();
        g.nextStratum();
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("minecraft:textures/gui/tab_header_background.png", 0, 0, width, 24, 0, float(width) / 16, 0, 1.5f);
        g.blit("minecraft:textures/gui/inworld_menu_background.png", 0, 24, width, height + 24, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
        drawWidgets(g, x, y, partial);
        if (loading) {
            const int center = (width - loadingWidth) / 2 + loadingWidth / 2;
            g.centeredText(waitingText, center, 11, white);
            g.centeredText(loadingDots(host.millis ? host.millis() : 0), center, height - 59, dark);
        } else {
            const int p = tabAt(x, y);
            if (p > 0 && !available(p)) g.deferTooltip({visual(tr("gui.stats.none_found"), host)}, x, y);
        }
        g.blit("minecraft:textures/gui/footer_separator.png", 0, height - 33, width, height - 31, 0, float(width) / 32, 0, 1);
    }
};
}  // namespace

ScreenPtr statistics(ScreenHost& h, MenuSession session, Action back) {
    return std::make_unique<Statistics>(h, std::move(session), std::move(back));
}
namespace {
std::string lowerName(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 'a' - 'A');
    return s;
}
const std::string& defaultFace(const Uuid& id) {
    static const auto faces = [] {
        std::vector<std::string> result;
        std::ifstream input("data/menu_faces.tsv");
        for (std::string path; std::getline(input, path);) result.push_back(std::move(path));
        if (result.empty()) throw std::runtime_error("data/menu_faces.tsv 없음");
        return result;
    }();
    // Java UUID.hashCode와 floorMod. 음수 해시에도 같은 기본 얼굴을 고른다.
    std::uint32_t hash = 0;
    for (int i = 0; i < 16; ++i) hash ^= std::uint32_t(id[i]) << (24 - i % 4 * 8);
    const int n = int(faces.size());
    return faces[(std::int32_t(hash) % n + n) % n];
}
#if MC >= 260400
std::string faceOf(const SocialOptions& options, const Uuid& id) {
    auto face = options.skin ? options.skin(id) : std::string{};
    return face.empty() ? defaultFace(id) : face;
}
void drawFace(GuiGraphics& g, const std::string& skin, int x, int y) {  // PlayerFaceWidget
    g.fill(x, y, x + 26, y + 26, black);
    g.blit(skin, x + 1, y + 1, x + 25, y + 25, .125f, .25f, .125f, .25f);
    g.blit(skin, x + 1, y + 1, x + 25, y + 25, .625f, .75f, .125f, .25f);
}
void blurred(ScreenHost& host, GuiGraphics& g) {  // Screen.extractBackground. 뒤이어 그리는 것도 같은 층이다
    g.nextStratum();
    if (host.options.menuBackgroundBlurriness > 0) g.blurBeforeThisStratum();
    g.blit("textures/gui/inworld_menu_background.png", 0, 0, g.width(), g.height(), 0, float(g.width()) / 32, 0, float(g.height()) / 32);
}
Component presence(bool online, bool muted) {  // PresenceStatusWidget
    auto text = tr(online ? "gui.friends.presence.status.online" : "gui.friends.presence.status.offline");
    if (muted) text = Component::translatable("gui.player_options.status.muted", {text});
    text.style.color = online ? 0x00ff00 : 0xa0a0a0;
    return text;
}

// 플레이어 하나를 고른 화면 (PlayerOptionsScreen). 친구와 신고는 없으므로 그 단추는 늘 꺼져 있다
class PlayerOptions final : public Submenu {
    addons::Panel panel() const override { return {"social"}; }
    Uuid id;
    std::string name;
    SocialOptions options;
    Button* mute = nullptr;
    Component status;
    int x = 0, y = 0, ticks = 0;

    void refresh() {
        const bool muted = hidden(session, id);
        mute->message = tr(muted ? "gui.player_options.unmute" : "gui.player_options.mute");
        mute->tooltip = tr(muted ? "gui.player_options.unmute.tooltip" : "gui.player_options.mute.tooltip");
        status = presence(host.game.players.count(id) != 0, muted);
        widgets::width(host, status);
    }
public:
    PlayerOptions(ScreenHost& h, MenuSession data, Action back, SocialOptions args, const Uuid& who, std::string label)
        : Submenu(h, std::move(data), std::move(back)), id(who), name(std::move(label)), options(std::move(args)) {}
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        x = (w - 320) / 2, y = 21 + (h - 214) / 2;
        const int left = x + 120, top = y + 21;
        const auto label = Component::literal(name);
        auto& copy = add<Button>({left + 31, top + 4, widgets::width(host, label), 9}, label, [this] { if (host.copy) host.copy(name); });
        copy.kind = Button::Link;
        copy.tooltip = tr("chat.copy");
        for (const auto& text : {presence(false, false), tr("gui.player_options.title")}) widgets::width(host, text);  // 바닐라가 만들며 재는 차례(PlayerStatus.DEFAULT, 제목)대로 글자판에 붙는다
        add<Button>({left, top + 46, 200, 20}, tr("gui.player_options.send_request")).active = false;
        mute = &add<Button>({left, top + 72, 200, 20}, Component{}, [this] {
            const bool show = session->hidden.erase(id) != 0;
            if (!show) session->hidden.insert(id);
            if (options.chat) options.chat(Component::translatable(show ? "gui.player_options.unmute.feedback" : "gui.player_options.mute.feedback", {Component::literal(name)}));
            refresh();
        });
        auto& report = add<Button>({left, top + 98, 200, 20}, tr("gui.player_options.report"));
        report.active = false;
        report.tooltip = tr("gui.player_options.report.tooltip.disabled");
        add<Button>({(w - 200) / 2, h - 26, 200, 20}, tr("gui.done"), [this] { close(); });
        refresh();
    }
    void tick() override { ++ticks; }
    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        blurred(host, g);
        const float u = float(width) / 32, v = float(height - 33) / 32;  // extractMenuBackground
        g.blit("textures/gui/inworld_menu_list_background.png", 0, 21, width, height - 33, u, u * 2, v, v + float(height - 54) / 32);
        g.nextStratum();
        const auto title = tr("gui.player_options.title");
        g.text(title, (width - widgets::width(host, title)) / 2, 6, white);
        containers::picture(host, g, "avatar" + std::string(id.begin(), id.end()), {x, y, 110, 160}, 72, float(mx), float(my), float(ticks));
        drawFace(g, faceOf(options, id), x + 120, y + 21);
        for (auto& w : children) {
            w->draw(g, mx, my, partial);
            if (w == children.front()) g.text(status, x + 151, y + 36, white);
        }
        g.blit("textures/gui/inworld_header_separator.png", 0, 19, width, 21, 0, u, 0, 1);
        g.blit("textures/gui/inworld_footer_separator.png", 0, height - 33, width, height - 31, 0, u, 0, 1);
    }
};

// 다른 플레이어 (SocialInteractionsScreen, SocialInteractionsPlayerList, PlayerInteractionsTab, PlayerEntry)
class OtherPlayers final : public Submenu {
    addons::Panel panel() const override { return {"social"}; }
public:
    struct Kept {  // 플레이어 설정에 다녀와도 남는 것
        int page = 0, sort = 0;
        std::string search;
        std::array<double, 3> scroll{};
    };
private:
    struct Page final : Button {  // FriendsOverlayTabButton. 초점을 받으면 골라진다
        using Button::Button;
        bool selected = false;
        void clickSound() override {}
        bool pressed(const MousePress& e) override { return Widget::pressed(e); }
        bool key(const KeyPress&) override { return false; }
        void setFocused(bool on) override {
            Widget::setFocused(on);
            if (on) onPress();
        }
        void render(GuiGraphics& g, int, int, float) override {
            const bool hot = highlighted();
            g.sprite(selected ? hot ? "friends/tab_focused" : "friends/tab_selected" : hot ? "friends/tab_highlighted" : "friends/tab", box.x, box.y, box.w, box.h);
            const int w = std::min(widgets::width(host, message), box.w - 4), left = box.x + (box.w - w) / 2;
            if (selected) g.fill(left, box.bottom() - 2, left + w, box.bottom() - 1, white);
            const int down = selected ? 0 : 1;
            widgets::scrollingText(g, message, {box.x, box.y + down, box.w, box.h - down}, white, now(), 1);
            if (hovered) g.cursor = 11;
        }
    };
    struct Sort final : CycleButton {  // SpriteIconCycleButton
        using CycleButton::CycleButton;
        void render(GuiGraphics& g, int, int, float) override {
            if (hovered) g.cursor = 11;
            tooltip = values[index];
            g.sprite(highlighted() ? "widget/button_highlighted" : "widget/button", box.x, box.y, box.w, box.h);
            g.sprite(index ? "friends/sort_alphabetical" : "friends/sort_presence", box.x + 2, box.y + 2, 16, 16);
        }
    };
    struct Row {
        Uuid id;
        std::string name, key;
        bool online = false, odd = false;
        int rank = 1;
        GuiRect box{};
        std::unique_ptr<Button> button{};  // 얼굴 위의 단추
    };
    struct People final : ScrollArea {  // 두루마리
        using ScrollArea::ScrollArea;
        std::function<void(GuiGraphics&, int, int, float)> paint;
        bool pressed(const MousePress& e) override { return ScrollArea::pressed(e) && scrolling; }
        bool key(const KeyPress&) override { return false; }
        void render(GuiGraphics& g, int mx, int my, float partial) override {
            setScroll(scroll);
            g.enableScissor(box.x, box.y, box.right(), box.bottom());
            paint(g, mx, my, partial);
            g.disableScissor();
            drawScrollbar(g, mx, my);
        }
    };
    SocialOptions options;
    std::shared_ptr<Kept> kept;
    std::vector<Row> rows;
    std::array<Page*, 3> pages{};
    Sort* sort = nullptr;
    EditBox* search = nullptr;
    People* list = nullptr;
    std::unique_ptr<TextLabel> note;  // 아무도 없을 때의 글
    std::string filter;
    std::size_t lastUpdate = 0;
    int left = 0;
    Component title;

    bool matches(const std::string& key) const { return key.find(filter) != std::string::npos; }
    Row row(const Uuid& id, const std::string& name, bool online) {
        Row r;
        r.id = id, r.name = name, r.key = lowerName(name), r.online = online;
        const char c = r.key.empty() ? ' ' : r.key.front();
        r.odd = c != '_' && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9');
        r.rank = (id[6] >> 4) == 2 ? 2 : 1;
        r.button = std::make_unique<Button>(host, GuiRect{}, Component{}, [this, id, name] {
            keep();
            host.open(std::make_unique<PlayerOptions>(host, session, [&h = host, s = session, b = onBack, o = options, k = kept] {
                h.open(std::make_unique<OtherPlayers>(h, s, b, o, k));
            }, options, id, name));
        });
        r.button->kind = Button::Image;
        r.button->sprite = "friends/profile";
        r.button->spriteHighlighted = "friends/profile_highlighted";
        r.button->tooltip = tr("gui.friends.player_options");
        return r;
    }
    void keep() { kept->scroll[kept->page] = list->scroll; }
    void count() {  // updateAllTabCount
        auto all = session->seen;
        for (const auto& [id, info] : host.game.players) all.emplace(id, std::string{});
        pages[0]->message = Component::translatable("gui.player_interactions.tab_all", {number(int(all.size() - all.count(host.game.myUuid)))});
    }
    void dropFocus() {
        for (const auto& r : rows) if (focused() == r.button.get()) return setFocus(nullptr);
        if (note && focused() == note.get()) setFocus(nullptr);
    }
    void say(const char* key) {  // showEmpty
        const std::string url = "https://aka.ms/javablocking";  // CommonLinks.BLOCKING_HELP
        auto link = tr("gui.player_interactions.empty_blocked.link");
        link.style.underlined = true, link.style.color = 0xaaaaaa;
        link.style.clickEvent = std::make_shared<const Nbt>(parseSnbt("{action:\"open_url\",url:\"" + url + "\"}"));
        auto text = kept->page == 2 ? Component::translatable(key, {link}) : tr(key);
        text.style.color = 0xaaaaaa;
        note = std::make_unique<TextLabel>(host, GuiRect{left + 6, 0, 208, 0}, std::move(text), true, true);
        note->showBorder = note->fillBackground = false;
        note->onClick = [this, url](const Style&, bool) {
            if (host.link) host.link(url);
            return true;
        };
    }
    void refresh() {  // showPage, updatePlayerList
        lastUpdate = session->playerUpdates;
        dropFocus();
        rows.clear();
        note.reset();
        const auto& online = host.game.players;
        for (const auto& [id, info] : online)
            if (id != host.game.myUuid && (!kept->page || (kept->page == 1 && hidden(session, id)))) rows.push_back(row(id, info.profile.string("name"), true));
        if (!kept->page) for (const auto& [id, name] : session->seen) if (id != host.game.myUuid && !online.count(id)) rows.push_back(row(id, name, false));
        static constexpr const char* empty[] = {"gui.player_interactions.empty", "gui.player_interactions.empty_muted", "gui.player_interactions.empty_blocked"};
        if (rows.empty()) say(empty[kept->page]);
        else {
            rows.erase(std::remove_if(rows.begin(), rows.end(), [this](const Row& r) { return !matches(r.key); }), rows.end());
            const bool byName = kept->sort == 1;
            std::stable_sort(rows.begin(), rows.end(), [byName](const Row& a, const Row& b) {
                const bool x = !byName && !a.online, y = !byName && !b.online;
                return std::tie(a.rank, a.odd, x, a.key) < std::tie(b.rank, b.odd, y, b.key);
            });
            if (rows.empty()) say("gui.player_interactions.search.no_results");
        }
        for (int i = 0; i < 3; ++i) pages[i]->selected = i == kept->page;
        arrange();
    }
    void follow() {  // onAddPlayer, onRemovePlayer: 줄의 차례는 그대로 두고 새 사람은 끝에 붙인다
        lastUpdate = session->playerUpdates;
        const auto& online = host.game.players;
        for (auto& r : rows) r.online = online.count(r.id) != 0;
        for (const auto& [id, info] : online) {
            if (id == host.game.myUuid || (kept->page && !hidden(session, id)) || std::any_of(rows.begin(), rows.end(), [&id = id](const Row& r) { return r.id == id; })) continue;
            auto added = row(id, info.profile.string("name"), true);
            if (!matches(added.key)) continue;
            rows.push_back(std::move(added));
            dropFocus();
            note.reset();
        }
        count();
        arrange();
    }
    void arrange() {
        list->contentHeight = note ? note->box.h : 3 + 29 * int(rows.size());
        list->setScroll(list->scroll);
        int y = list->box.y - int(list->scroll);
        if (note) note->box.y = y + int(std::floor(.5f * float(list->box.h - note->box.h) + .5f));
        for (int i = 0; i < int(rows.size()); ++i) {
            rows[i].box = {left + 6, y + 3 + 29 * i, 208, 29};
            rows[i].button->box = {left + 7, y + 5 + 29 * i, 24, 24};
        }
    }
    void drawRow(GuiGraphics& g, Row& r, int mx, int my, float partial) {
        const GuiRect& b = r.box;
        const bool over = !host.byKeys() && mx >= b.x && mx < b.right() && my >= b.y && my < b.bottom() && g.containsPointInScissor(mx, my);
        drawFace(g, faceOf(options, r.id), b.x, b.y + 1);
        if (!r.online) g.fill(b.x + 1, b.y + 2, b.x + 25, b.y + 26, 0xbe000000);
        g.text(r.name, b.x + 31, b.y + 5, white);
        if (over || (host.byKeys() && r.button->focused)) {
            g.fill(b.x + 1, b.y + 2, b.x + 25, b.y + 26, 0xa0909090);
            r.button->draw(g, mx, my, partial);
        }
        const auto status = presence(r.online, hidden(session, r.id));
        if (widgets::width(host, status) > 175) widgets::scrollingText(g, status, {b.x + 31, b.y + 16, 175, 9}, white, host.millis ? host.millis() : 0);
        else g.text(status, b.x + 31, b.y + 16, white);
        if (r.button->focused) g.outline(b.x - 1, b.y, b.w + 1, b.h - 1, white);
        else if (over) g.outline(b.x - 1, b.y, b.w + 1, b.h - 1, dark);
    }
    void choose(int i) {  // TabManager.setCurrentTab
        if (i == kept->page) return;
        keep();
        kept->page = i;
        if (host.sound) host.sound("minecraft:ui.button.click", .25f, 1);
        list->scroll = kept->scroll[i];
        refresh();
    }
    FocusNode focusTree() override {
        arrange();
        FocusNode root{nullptr, {0, 0, width, height}}, bar{nullptr, {left, 19, 220, 20}}, area{nullptr, list->box};
        bar.inside = false, bar.entry = pages[kept->page];
        for (auto* p : pages) bar.children.push_back({p});
        area.content = list->contentHeight;
        if (note) area.children.push_back({note.get()});
        for (auto& r : rows) {
            FocusNode entry{nullptr, r.box};
            entry.children.push_back({r.button.get()});
            area.children.push_back(std::move(entry));
        }
        root.children.push_back(std::move(bar));
        root.children.push_back({sort});
        root.children.push_back({search});
        root.children.push_back(std::move(area));
        return root;
    }
public:
    OtherPlayers(ScreenHost& h, MenuSession data, Action back, SocialOptions args, std::shared_ptr<Kept> state)
        : Submenu(h, std::move(data), std::move(back)), options(std::move(args)), kept(std::move(state)) {
        title = options.serverName.empty() ? Component::translatable("gui.player_interactions.title", {Component{}}) :
                                             Component::translatable("gui.player_interactions.title.full", {Component::literal(options.serverName)});
    }
    void layout(int w, int h) override {
        if (list) keep();
        Screen::layout(w, h);
        dropFocus();
        clearWidgets();
        if (options.below) options.below->layout(w, h);
        left = (w - 220) / 2;
        static constexpr const char* labels[] = {"gui.player_interactions.tab_all", "gui.player_interactions.tab_muted", "gui.player_interactions.tab_blocked"};
        for (int i = 0; i < 3; ++i) pages[i] = &add<Page>({left + (i ? 1 + 73 * i : 0), 19, i ? 73 : 74, 20}, tr(labels[i]), [this, i] { choose(i); });
        sort = &add<Sort>({left + 6, 52, 20, 20}, tr("gui.friends.sort"), std::vector<Component>{tr("gui.friends.sort.presence"), tr("gui.friends.sort.alphabetical")}, kept->sort, [this](int i) {
            kept->sort = i;
            refresh();
        });
        search = &add<EditBox>({left + 29, 52, 185, 20}, tr("gui.player_interactions.search"));
        search->hint = search->message;
        search->setValue(kept->search);
        const auto trimmed = [](const std::string& text) {
            const auto from = text.find_first_not_of(" \t"), to = text.find_last_not_of(" \t");
            return from == std::string::npos ? std::string{} : lowerName(text.substr(from, to - from + 1));
        };
        filter = trimmed(kept->search);
        search->responder = [this, trimmed](const std::string& text) {
            kept->search = text;
            auto key = trimmed(text);
            if (filter != key) { filter = std::move(key); refresh(); }
        };
        list = &add<People>({left, 79, 220, h - 97});
        list->scrollRate = 10;
        list->scroll = kept->scroll[kept->page];
        list->paint = [this](GuiGraphics& g, int mx, int my, float partial) {
            arrange();
            if (note) note->draw(g, mx, my, partial);
            for (auto& r : rows) if (r.box.bottom() >= list->box.y && r.box.y <= list->box.bottom()) drawRow(g, r, mx, my, partial);
        };
        count();
        refresh();
        list->setScroll(kept->scroll[kept->page]);
    }
    void tick() override { if (session->playerUpdates != lastUpdate) follow(); }
    bool pressed(const MousePress& e) override {
        arrange();
        const auto& area = list->box;
        const auto within = [&e](const GuiRect& b) { return e.x >= b.x && e.x < b.right() && e.y >= b.y && e.y < b.bottom(); };
        if (e.button == 1 && within(area)) {
            if (note && within(note->box)) { setFocus(note.get()); return note->pressed(e); }
            for (auto& r : rows) if (within(r.box)) {
                Button& button = *r.button;
                setFocus(&button);
                button.pressed(e);
                return true;
            }
        }
        if (WidgetScreen::pressed(e)) return true;
        if (e.button != 1 || within({left - 8, 39, 236, height - 49})) return false;
        close();
        return true;
    }
    bool key(const KeyPress& e) override {
        static const int other = host.options.keys.find("key.otherPlayers");
        if (!inputCaptured() && e.key && e.key == host.options.keys[other].key) { close(); return true; }
        if (e.mods.control()) {  // TabNavigationBar.keyPressed
            int to = -1;
            if (e.code >= '0' && e.code <= '9') to = (e.code - '0' + 9) % 10;
            else if (e.key >= 89 && e.key <= 98) to = e.key - 89;
            else if (e.code == 9) to = (kept->page + (e.mods.shift() ? 2 : 1)) % 3;
            if (to >= 0) {
                to = std::min(to, 2);
                const bool onBar = std::any_of(pages.begin(), pages.end(), [this](Page* p) { return p == focused(); });
                if (onBar) setFocus(pages[to], true, true);
                else choose(to);
                return true;
            }
        }
        Widget* before = focused();
        const bool took = WidgetScreen::key(e);
        if (focused() != before && host.byKeys()) for (const auto& r : rows) if (focused() == r.button.get()) {  // ScrollableLayout.Container.setFocused
            const int above = r.box.y - list->box.y, below = r.box.bottom() - list->box.bottom();
            if (above < 0) list->setScroll(list->scroll + above - 10);
            else if (below > 0) list->setScroll(list->scroll + below + 10);
            break;
        }
        return took;
    }
    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        tick();
        if (options.below) {
            options.below->draw(g, -1, -1, partial);
            g.nextStratum();
            if (host.options.menuBackgroundBlurriness > 0) g.blurBeforeThisStratum();
        } else blurred(host, g);
        g.sprite("friends/background", left - 8, 39, 236, height - 48);
        g.sprite("friends/background_light", left, 47, 220, 30);
        g.nextStratum();
        g.text(title, (width - widgets::width(host, title)) / 2, 6, white);
        for (auto& w : children) {
            if (w.get() == list) g.sprite("friends/list_separator_top", left, 77, 220, 2);
            w->draw(g, mx, my, partial);
        }
        search->drawPreedit(g);
    }
};
#else
class Social final : public Submenu {
    addons::Panel panel() const override { return {"social"}; }
    struct Player {
        Uuid id;
        std::string name, key, face;
        bool offline = false, unusual = false;
        int rank = 0;
        std::array<std::unique_ptr<Button>, 2> buttons;
    };
    SocialOptions options;
    std::vector<Player> players;
    std::size_t lastUpdate = 0;
    EditBox* search = nullptr;
    bool firstDraw = true;
    SelectionList* list = nullptr;
    std::array<Button*, 3> pages{};
    int page = 0, margin = 0, bottom = 0, titleX = 0;
    Component title = tr("gui.socialInteractions.title"), serverLabel;
    const Component* screenTitle() const override { return &title; }
    std::array<Component, 3> status, empty;
    std::string filter;

    void hide(int i) {
        if (i < 0 || i >= int(players.size())) return;
        const auto& p = players[i];
        if (p.id == host.game.myUuid) return;
        const bool show = session->hidden.erase(p.id) != 0;
        if (!show) session->hidden.insert(p.id);
        players[i].buttons[0].reset();
        if (options.chat) options.chat(Component::translatable(show ? "gui.socialInteractions.shown_in_chat" : "gui.socialInteractions.hidden_in_chat",
                                                               {Component::literal(p.name)}));
    }
    void refresh() {
        lastUpdate = session->playerUpdates;
        const auto& online = host.game.players;
        int count = int(online.size());
        serverLabel = Component::translatable(count > 1 ? "gui.socialInteractions.server_label.multiple" : "gui.socialInteractions.server_label.single",
                                             {Component::literal(options.serverName), number(count)});
        for (int i = 0; i < 3; ++i) pages[i]->message.style.underlined = i == page;
        auto addPlayer = [&](const Uuid& id, const std::string& name, bool offline) {
            if (page == 1 && !hidden(session, id)) return;
            if (page == 2) return;  // 차단 목록은 모장 계정에 있다. 여기서는 언제나 비었다
            std::string key = lowerName(name);
            if (!filter.empty() && key.find(filter) == std::string::npos) return;
            char c = key.empty() ? ' ' : key.front();
            bool unusual = c != '_' && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9');
            int rank = id == host.game.myUuid ? 0 : (id[6] >> 4) == 2 ? 4 :
                       options.hasRecentMessages && options.hasRecentMessages(id) ? 2 : 3;
            players.push_back({id, name, std::move(key), defaultFace(id), offline, unusual, rank, {}});
        };
        players.clear();
        for (const auto& [id, info] : online) addPlayer(id, info.profile.string("name"), false);
        if (!page) for (const auto& [id, name] : session->seen) if (!online.count(id)) addPlayer(id, name, true);
        std::sort(players.begin(), players.end(), [](const Player& a, const Player& b) {
            return std::tie(a.rank, a.unusual, a.key) < std::tie(b.rank, b.unusual, b.key);
        });
        list->setCount(int(players.size()));
    }
    Button& action(int i, GuiRect b, bool report = false) {
        // 화면에 들어온 행에만 단추를 만들어 각 행의 도움말 지연을 따로 잰다.
        auto& row = players[i];
        auto& btn = row.buttons[report ? 1 : 0];
        const bool muted = hidden(session, row.id);
        if (!btn) {
            btn = std::make_unique<Button>(host, GuiRect{}, Component{});
            btn->kind = Button::Image;
            btn->active = !report;
            btn->sprite = report ? "social_interactions/report_button_disabled" :
                          muted ? "social_interactions/unmute_button" : "social_interactions/mute_button";
            if (!report) btn->spriteHighlighted = btn->sprite + "_highlighted";
            btn->tooltip = tr(report ? "gui.socialInteractions.tooltip.report.disabled" :
                              muted ? "gui.socialInteractions.tooltip.show" : "gui.socialInteractions.tooltip.hide");
            btn->tooltipDelay = 500;
        }
        btn->box = {b.right() - (report ? 26 : 50), b.y + 8, 20, 20};
        return *btn;
    }
    void drawPlayer(GuiGraphics& g, int i, GuiRect b, int mx, int my, float partial) {
        const auto& p = players[i];
        bool muted = hidden(session, p.id);
        int sx = b.x + 6, sy = b.y + 6, y = b.y + (p.offline || muted ? 9 : 13);
        g.fill(b.x + 2, b.y + 2, b.right() - 2, b.bottom() - 2, p.offline || muted ? 0xff303030 : 0xff4a4a4a);
        if (p.offline || muted) g.text(status[p.offline ? (muted ? 2 : 1) : 0], sx + 28, y + 12, 0x8cffffff);
        auto face = options.skin ? options.skin(p.id) : std::string{};
        const auto& texture = face.empty() ? p.face : face;
        g.blit(texture, sx, sy, sx + 24, sy + 24, .125f, .25f, .125f, .25f);
        g.blit(texture, sx, sy, sx + 24, sy + 24, .625f, .75f, .125f, .25f);
        g.text(p.name, sx + 28, y, white);
        if (p.offline) g.fill(sx, sy, sx + 24, sy + 24, 0xbe000000);
        if (p.id != host.game.myUuid) {
            auto& btn = action(i, b);
            btn.setFocused(list->focused && list->selected == i && list->keyboardFocus);
            btn.draw(g, mx, my, partial);
            action(i, b, true).draw(g, mx, my, partial);
        }
    }
public:
    Social(ScreenHost& h, MenuSession sessionData, Action back, SocialOptions args)
        : Submenu(h, std::move(sessionData), std::move(back)), options(std::move(args)) {
        status = {tr("gui.socialInteractions.status_hidden"), tr("gui.socialInteractions.status_offline"),
                  tr("gui.socialInteractions.status_hidden_offline")};
        empty = {tr("gui.socialInteractions.search_empty"), tr("gui.socialInteractions.empty_hidden"), tr("gui.socialInteractions.empty_blocked")};
        for (int i = 0; i < 3; ++i) {
            status[i].style.italic = true;
            empty[i].style.color = 0xaaaaaa;
        }
    }
    void layout(int w, int h) override {
        auto value = search ? search->value() : "";
        double scroll = list ? list->scroll : 0;
        Screen::layout(w, h);
        clearWidgets();
        margin = (w - 238) / 2;
        titleX = (w - widgets::width(host, title)) / 2;
        bottom = 72 + std::max(52, h - 144);
        const char* labels[] = {"gui.socialInteractions.tab_all", "gui.socialInteractions.tab_hidden", "gui.socialInteractions.tab_blocked"};
        int left = w / 2 - 110;
        for (int i = 0; i < 3; ++i) {
            int x = i == 0 ? left : i == 1 ? left + 74 : left + 148;
            pages[i] = &add<Button>({x, 45, 73, 20}, tr(labels[i]), [this, i] { page = i; refresh(); });
        }
        Component hint = tr("gui.socialInteractions.search_hint");
        hint.style.color = 0xaaaaaa;
        hint.style.italic = true;
        search = &add<EditBox>({margin + 28, 74, 200, 15}, hint);
        search->hint = hint;
        search->setMaxLength(16);
        search->color = white;
        search->setValue(value);
        search->responder = [this](const std::string& text) {
            auto key = lowerName(text);
            if (filter != key) { filter = std::move(key); refresh(); }
        };
        list = &add<SelectionList>({0, 88, width, bottom - 88}, 0, 36);
        list->background = list->separators = list->showSelection = false;
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect b, int x, int y, float a) { drawPlayer(g, i, b, x, y, a); };
        list->onClick = [this](int i, const MousePress& e) {
            if (players[i].id == host.game.myUuid || !action(i, list->rowBox(i)).pressed(e)) return false;
            hide(i);
            return true;
        };
        done();
        refresh();
        list->setScroll(scroll);
        setFocus(search);
    }
    void tick() override { if (session->playerUpdates != lastUpdate) refresh(); }
    bool key(const KeyPress& e) override {
        static const int socialKey = host.options.keys.find("key.socialInteractions");
        if (e.key && e.key == host.options.keys[socialKey].key && !textArea()) { close(); return true; }
        if (focused() == list && list->selected >= 0 && (e.key == 40 || e.key == 44 || e.key == 88)) {
            int i = list->selected;
            if (players[i].id != host.game.myUuid && action(i, list->rowBox(i)).key(e)) { hide(i); return true; }
        }
        return WidgetScreen::key(e);
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        tick();
        g.nextStratum();
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("textures/gui/inworld_menu_background.png", 0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.sprite("social_interactions/background", margin + 3, 64, 236, bottom - 56);
        g.sprite("icon/search", margin + 13, 76, 12, 12);
        g.nextStratum();
        for (auto& child : children) if (child.get() != list) {
            if (child.get() == children.back().get()) {
                // 차단 안내는 첫 렌더 뒤에야 탭에 따라 숨겨진다.
                if (firstDraw) {
                    Button hint(host, {width / 2 - 100, bottom - 8, 200, 20}, tr("gui.socialInteractions.blocking_hint"));
                    hint.draw(g, x, y, partial);
                    firstDraw = false;
                }
                g.text(title, titleX, 12, white);
            }
            child->draw(g, x, y, partial);
        }
        if (!host.game.players.empty()) g.text(serverLabel, margin + 8, 35, white);
        if (!players.empty()) {
            g.enableScissor(0, 92, width, bottom);
            list->draw(g, x, y, partial);
            g.disableScissor();
        } else if (!filter.empty() || page) {
            g.centeredText(empty[filter.empty() ? page : 0], width / 2, (72 + bottom) / 2, white);
        }
        search->drawPreedit(g);
    }
};
#endif
}  // namespace

ScreenPtr social(ScreenHost& h, MenuSession session, Action back, SocialOptions options) {
#if MC >= 260400
    return std::make_unique<OtherPlayers>(h, std::move(session), std::move(back), std::move(options), std::make_shared<OtherPlayers::Kept>());
#else
    return std::make_unique<Social>(h, std::move(session), std::move(back), std::move(options));
#endif
}
}  // namespace mc::menus
