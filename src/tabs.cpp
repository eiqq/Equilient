#include "tabs.h"
#include "menu_screens.h"
#include "widgets.h"
#include "words.h"

#include <algorithm>
#include <cctype>

namespace mc {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

StyledText fitted(Font& font, Component text, const Language& language, int width) {  // 넘치면 끝을 자른다
    StyledText out = visualOrder(flatten(text, language));
    while (!out.empty() && font.width(out) > width) {
        if (!out.back().text.empty()) out.back().text.pop_back();
        if (out.back().text.empty()) out.pop_back();
    }
    return out;
}

}  // namespace

struct Tabs::Seat {
    int id = 0, unread = 0;
    std::uint64_t seen = 0;                 // 앞에 있던 차례. 클수록 최근
    std::string name, address, reason;
    const char* told = "";                  // 마지막으로 알린 상태
    std::unique_ptr<WorldView> lobby;       // 아래는 뒤에 있는 동안에만. 앞에 있을 때는 Front 에 나가 있다
    std::unique_ptr<Play> play, next;
    Account account;
};

// 뒤에 있는 것이 도는 동안
struct Tabs::Backstage {
    template <class... T> static std::tuple<T...> copy(const std::tuple<T&...>& from) { return from; }
    Shell& shell;
    decltype(copy(addons::Controls::hands())) hands = copy(addons::Controls::hands());
    explicit Backstage(Shell& s) : shell(s) {
        std::apply([](auto&... hand) { ((hand = {}), ...); }, addons::Controls::hands());
        shell.window.asleep = shell.options.keys.asleep = true;
        ++addons::Controls::filters;  // 온 채팅을 Ear 가 듣게
    }
    ~Backstage() {
        --addons::Controls::filters;
        shell.window.asleep = shell.options.keys.asleep = false;
        addons::Controls::hands() = hands;
    }
};

// 뒤에 있는 탭의 채팅을 센다
class Tabs::Ear final : public ChatGuest {
public:
    Ear(Tabs& t, Seat& s, WorldView& v) : tabs(t), seat(s), view(v) {}
    void filter(const Component& text, const ChatInfo& info, ChatEdit&) override {
        if (info.overlay) return;
        ++seat.unread;
        if (!addons::TabHost::chat || tabs.news.size() >= 256) return;
        std::string sender;
        if (info.uuid) if (const auto it = view.game.players.find(*info.uuid); it != view.game.players.end()) sender = it->second.profile.string("name");
        if (sender.empty() && info.sender) sender = addons::plain(*info.sender, view.ui.host.language);
        tabs.news.push_back([id = seat.id, text, sender, kind = info.kind, trust = info.trust, uuid = info.uuid ? std::optional<Uuid>(*info.uuid) : std::nullopt, language = view.ui.host.language] {
            if (addons::TabHost::chat) addons::TabHost::chat(id, text, ChatInfo{kind, nullptr, uuid ? &*uuid : nullptr, trust, false}, sender, language);
        });
    }
    bool settings(const addons::Values&) override { return false; }
    bool keys(Options&, Hud&) override { return false; }
    bool frame(int, bool) override { return false; }
    Tail said(const Said&, bool, int, std::int64_t) override { return {}; }
    void row(GuiGraphics&, const HudInput&, Note&, const GuiRect&, int, int, float) override {}
    void draw(GuiGraphics&, const HudInput&) override {}
    void hover(GuiGraphics&, const Said&, int, int) override {}
    bool pressed(const MousePress&, Note*) override { return false; }
    bool dragged(double, double) override { return false; }
    void released() override {}
    void cleared() override {}

private:
    Tabs& tabs;
    Seat& seat;
    WorldView& view;
};

// 새 탭을 열기 전에 묻는다: 애드온이 고른 주소와, 계정이 여럿이면 어느 것으로
class Tabs::Ask final : public WidgetScreen {
public:
    using WidgetScreen::WidgetScreen;
    Component title, body;
    std::vector<std::string> names;
    int who = 0;
    bool world = true;
    std::function<void(bool, int)> answer;

    addons::Panel panel() const override { return {"confirm", true}; }
    const Component* screenTitle() const override { return &title; }
    void layout(int w, int h) override {
        Screen::layout(w, h);
        clearWidgets();
        lines = host.font->split(flatten(body, *host.language), w - 50);
        top = std::max(8, (h - 70 - int(lines.size()) * 9 - (names.empty() ? 0 : 24)) / 2);
        int y = top + 24 + int(lines.size()) * 9 + 12;
        if (!names.empty()) {
            std::vector<Component> choices;
            for (const std::string& n : names) choices.push_back(Component::literal(n));
            add<CycleButton>({w / 2 - 100, y, 200, 20}, Component::literal(phrase("Account", "계정")), std::move(choices), who, [this](int i) { who = i; });
            y += 24;
        }
        add<Button>({w / 2 - 154, y, 150, 20}, Component::literal(phrase("Open", "열기")), [this] { done(true); });
        add<Button>({w / 2 + 4, y, 150, 20}, Component::translatable("gui.cancel"), [this] { close(); });
    }
    void draw(GuiGraphics& g, int x, int y, float partial) override {
        menus::background(host, g, world);
        g.centeredText(title, g.width() / 2, top, 0xffffffff);
        for (std::size_t i = 0; i < lines.size(); i++) g.centeredText(lines[i], g.width() / 2, top + 24 + int(i) * 9, 0xffa0a0a0);
        drawWidgets(g, x, y, partial);
    }
    void close() override { done(false); }
    void closed() override {  // 서버가 다른 화면을 열었다
        if (answer) std::exchange(answer, nullptr)(false, who);
        WidgetScreen::closed();
    }

private:
    std::vector<StyledText> lines;
    int top = 0;
    void done(bool yes) {
        const auto reply = std::exchange(answer, nullptr);
        ScreenHost& h = host;
        const int account = who;
        h.open(nullptr);  // 이 화면은 여기서 사라진다
        if (reply) reply(yes, account);
    }
};

Tabs::Tabs(Shell& s, Front f, Hooks h) : shell(s), set(f), hooks(std::move(h)) { now = this; }

Tabs::~Tabs() {
    now = nullptr;
    shell.over = nullptr;
    for (auto& s : seats) if (s.get() != front) drop(*s);
}

Tabs::Seat* Tabs::find(int id) const {
    for (const auto& s : seats) if (s->id == id) return s.get();
    return nullptr;
}

const std::unique_ptr<Play>& Tabs::playing(const Seat& s) const { return &s == front ? set.play : s.play; }

addons::Tab Tabs::describe(const Seat& s) const {
    addons::Tab t;
    t.id = s.id, t.unread = s.unread, t.front = &s == front;
    t.name = s.name, t.address = s.address, t.reason = s.reason;
    const auto& next = &s == front ? set.next : s.next;
    if (const auto& play = playing(s)) t.state = !play->ending ? "playing" : play->ending->transfer ? "connecting" : "lost";
    else t.state = next && next->ending ? "lost" : "connecting";
    return t;
}

std::vector<addons::Tab> Tabs::list() {
    claim();
    std::vector<addons::Tab> out;
    for (const auto& s : seats) out.push_back(describe(*s));
    return out;
}

void Tabs::tell(const char* kind, const Seat& s) {
    if (addons::TabHost::event) news.push_back([kind, tab = describe(s)] { if (addons::TabHost::event) addons::TabHost::event(kind, tab); });
}

void Tabs::trust(const std::string& address) { trusted.insert(lower(address)); }

// ---- 시킨 일. 애드온이나 화면이 부른 자리에서 바로 하지 않고 run 에서 한다 ----
int Tabs::open(const std::string& address) {
    claim();
    if (opening || int(seats.size()) >= kMost || (!address.empty() && !parseServerAddress(address))) return 0;
    opening = ++made;
    wanted.push_back([this, id = opening, address] { ask(id, address); });
    return opening;
}

bool Tabs::show(int id) {
    if (!find(id)) return false;
    wanted.push_back([this, id] {
        Seat* s = find(id);
        if (!s || s == front) return;
        park(), bring(*s);
    });
    return true;
}

bool Tabs::close(int id) {
    if (!find(id)) return false;
    wanted.push_back([this, id] {
        Seat* s = find(id);
        if (!s) return;
        if (s == front) {  // 끝난 것은 client.cpp 가 치우고 ended 를 부른다
            closing = true;
            if (set.play) set.play->leave();
            else if (set.next) set.next->leave();
            return;
        }
        drop(*s);
        tell("closed", *s);
        seats.erase(std::find_if(seats.begin(), seats.end(), [s](const auto& p) { return p.get() == s; }));
    });
    return true;
}

void Tabs::ask(int id, const std::string& address) {
    int who = 0;
    const auto names = hooks.accounts(who);
    const bool open = std::any_of(seats.begin(), seats.end(), [&](const auto& s) { return lower(s->address) == lower(address); });  // 같은 계정으로 두 번 들어가면 앞의 것이 쫓겨난다
    if (address.empty() ? names.empty() : trusted.count(lower(address)) && !(open && !names.empty())) return start(address, -1);
    WorldView& v = set.play ? set.play->view : *set.lobby;
    auto screen = std::make_unique<Ask>(v.ui.host);
    screen->title = Component::literal(phrase("Open a new tab?", "새 탭을 열까요?"));
    screen->body = Component::literal(address.empty() ? std::string(phrase("Choose the account to play with.", "어느 계정으로 접속할지 고르세요."))
                                                      : address + "\n\n" + phrase("An add-on wants to connect to this server.\nThe server you are on now stays connected.", "애드온이 이 서버에 접속하려고 합니다.\n지금 있는 서버의 접속은 그대로 유지됩니다."));
    screen->names = names, screen->who = who, screen->world = set.play != nullptr;
    screen->answer = [this, id, address, choice = !names.empty()](bool yes, int account) {
        wanted.push_back([=] {
            if (opening != id) return;
            if (yes) return trust(address), start(address, choice ? account : -1);
            forgo();
            if (!set.play) hooks.browse();
        });
    };
    v.ui.open(std::move(screen));
}

void Tabs::forgo() {
    if (const int id = std::exchange(opening, 0); id && addons::TabHost::event) {
        addons::Tab t;
        t.id = id, t.state = "lost";
        news.push_back([t] { if (addons::TabHost::event) addons::TabHost::event("closed", t); });
    }
}

void Tabs::start(const std::string& address, int account) {
    park();
    if (account >= 0) hooks.choose(account);
    hooks.lobby();
    if (address.empty()) hooks.browse();
    else hooks.join(address);
}

void Tabs::claim() {
    if (front || !set.play) return;
    auto s = std::make_unique<Seat>();
    s->id = ++made, s->told = "playing", s->seen = ++looks;
    s->name = set.play->target.server.name, s->address = set.play->view.ui.host.address;
    front = s.get(), seats.push_back(std::move(s));
    shell.over = [this](GuiGraphics& g, const WorldView& v) { draw(g, v); };
}

void Tabs::entering(const Play::Target& to) {
    if (!any() && !opening) return;
    Seat* s = turning ? turning : front;
    const bool fresh = !s;
    if (fresh) {
        seats.push_back(std::make_unique<Seat>());
        s = front = seats.back().get();
        s->id = opening ? opening : ++made, s->told = "connecting", s->seen = ++looks;
        opening = 0;
    }
    s->address = to.port == 25565 ? to.host : to.host + ":" + std::to_string(to.port);
    s->name = to.server.name.empty() ? s->address : to.server.name;
    if (fresh) tell("opened", *s);
}

// ---- 바꿔 끼우기 ----
void Tabs::trade(Seat& s) {
    std::swap(set.lobby, s.lobby), std::swap(set.play, s.play), std::swap(set.next, s.next), std::swap(shell.account, s.account);
}

void Tabs::park() {  // 앞의 것을 뒤로. 앞은 비게 된다
    shell.options.keys.releaseAll(), shell.window.grabMouse(false), shell.window.textInput(false);
    if (!front) {  // 서버 목록만 보고 있었다
        set.next.reset(), set.lobby.reset();
        return;
    }
    const auto words = shell.baked;
    Seat& s = *front;
    for (auto* p : {&set.play, &set.next}) if (*p) {
        (*p)->away(words);
        (*p)->view.hud.hud.guests.push_back(std::make_unique<Ear>(*this, s, (*p)->view));
    }
    if (set.lobby) set.lobby->rest(words);
    s.account = shell.account;
    trade(s);
    front = nullptr;
}

void Tabs::bring(Seat& s) {  // 앞은 비어 있다
    forgo();  // 서버 목록만 보고 왔다
    trade(s);
    front = &s, s.unread = 0, s.seen = ++looks;
    if (set.lobby) set.lobby->load(), set.lobby->ui.refresh();
    if (set.play) set.play->back();
    if (set.next) set.next->view.hud.hud.guests.clear(), set.next->back();
    hooks.became();
    tell("shown", s);
}

void Tabs::drop(Seat& s) {
    const Backstage quiet(shell);
    trade(s);
    set.next.reset(), set.play.reset(), set.lobby.reset();
    trade(s);
}

bool Tabs::ended(const Play::Ending& end, const Language* language) {
    if (!front) return false;
    const bool away = end.asked && (std::exchange(closing, false) || set.play);  // 탭을 닫았거나 게임에서 나왔다. 접속 화면의 취소는 서버 목록으로 돌아간다
    front->reason = addons::plain(end.reason, language);
    if (end.asked || front->told != std::string_view("lost")) tell(end.asked ? "closed" : "lost", *front);
    seats.erase(std::find_if(seats.begin(), seats.end(), [this](const auto& p) { return p.get() == front; }));
    front = nullptr;
    Seat* best = nullptr;
    for (const auto& s : seats) if (!best || s->seen > best->seen) best = s.get();
    if (!away || !best) return false;
    set.next.reset(), set.play.reset(), set.lobby.reset();
    return bring(*best), true;
}

// ---- 돌리기 ----
void Tabs::turn(Seat& s) {  // 창을 내려 두었을 때의 주 순환과 같다: 받고, 틱을 돌고, 그리지 않는다
    trade(s), turning = &s;
    const auto view = [&]() -> WorldView& { return set.play ? set.play->view : *set.lobby; };
    int ticks = view().game.sight.timing.advance(shell.millis());
    if (set.next) set.next->view.game.sight.timing.advance(shell.millis());
    if (set.play) set.play->receive(.003);
    if (set.next) set.next->receive(.003);
    if (set.next && set.next->joined()) hooks.arrived(), ticks = 0;
    if (set.play && set.next && set.next->ending) set.play->target = set.next->target, set.play->ending = std::move(set.next->ending), set.next.reset();  // 넘어가지 못했다
    if (set.play && set.play->ending && set.play->ending->transfer && !set.next) {
        hooks.follow();
        set.next->away(shell.baked);
        set.next->view.hud.hud.guests.push_back(std::make_unique<Ear>(*this, s, set.next->view));
    }
    if (set.play) set.play->idle();
    if (set.next) set.next->idle();
    for (; ticks > 0; ticks--) {
        if (set.play) set.play->tick();
        else view().tick();
    }
    view().ui.settle();
    trade(s), turning = nullptr;
}

void Tabs::run() {
    for (const auto& job : std::exchange(wanted, {})) job();
    if (seats.size() > (front ? 1u : 0u)) {
        const Backstage quiet(shell);
        for (const auto& s : seats) if (s.get() != front) turn(*s);
    }
    for (const auto& s : seats) {
        const char* state = describe(*s).state;
        if (s->told == std::string_view(state)) continue;
        s->told = state;
        if (state == std::string_view("playing")) tell(state, *s);
        if (state != std::string_view("lost")) continue;  // 다른 서버로 넘어가는 동안은 알리지 않는다
        const auto& play = playing(*s);
        const auto& next = s.get() == front ? set.next : s->next;
        const Play* over = play ? play.get() : next.get();
        if (over && over->ending) s->reason = addons::plain(over->ending->reason, over->view.ui.host.language);
        tell("lost", *s);
    }
    if ((set.play ? set.play->view : *set.lobby).scene) for (const auto& item : std::exchange(news, {})) item();  // 애드온은 장면이 있어야 붙어 있다
    if (!any() && !opening) shell.over = nullptr;
}

// ---- 탭 줄 ----
bool Tabs::shown(const WorldView& v) const {
    if (seats.empty() || v.ui.overlay) return false;
    if (!set.play) return true;  // 로비: 서버 목록, 접속하는 중, 끊김
    const Screen* s = v.ui.now();
    if (!s) return seats.size() > 1 && !v.hud.hidden && !v.debug.visible();
    const char* name = s->panel().name;
    if (!name) return false;
    for (const char* on : {"chat", "inventory", "creative", "container", "pause", "death", "loading"}) if (name == std::string_view(on)) return true;
    return false;
}

void Tabs::draw(GuiGraphics& g, const WorldView& v) {
    boxes.clear();
    if (!shown(v)) return;
    constexpr int kHeight = 14, kLeast = 28, kWidest = 118, kPlus = 14;
    const bool menu = !shell.window.mouseGrabbed();  // 누를 수 있다
    const int n = int(seats.size()), plus = menu && n < kMost && !opening && front ? kPlus + 1 : 0;
    const int w = std::clamp((set.play ? g.width() - 4 - plus : g.width() * 2 / 5) / n - 1, kLeast, kWidest);  // 로비에서는 가운데의 제목을 가리지 않게
    const auto [mx, my] = menu ? v.ui.mouse() : std::pair{-1.0, -1.0};
    const auto inside = [mx = mx, my = my](const GuiRect& r) { return mx >= r.x && my >= r.y && mx < r.right() && my < r.bottom(); };
    g.nextStratum();
    int x = 2;
    for (const auto& s : seats) {
        const Box b{{x, 0, w, kHeight}, {x + w - 11, 0, 11, kHeight}, s->id};
        const bool here = s.get() == front, over = inside(b.area), lost = s->told == std::string_view("lost");
        g.fill(b.area.x, 0, b.area.right(), kHeight, here ? 0xe0484848 : over ? 0xd0383838 : 0x90101010);
        if (here) g.fill(b.area.x, kHeight - 1, b.area.right(), kHeight, 0xffffffff);
        int room = w - 8;
        if (over) {
            g.text(std::string("\u00d7"), b.cross.x + 3, 3, inside(b.cross) ? 0xffff5555 : 0xffb8b8b8, false);
            room -= 9;
        } else if (s->unread) {
            const std::string count = s->unread > 99 ? "99+" : std::to_string(s->unread);
            const int size = g.font.width(visualOrder(flatten(Component::literal(count), g.language)));
            g.text(count, b.area.right() - 4 - size, 3, 0xffffff55, false);
            room -= size + 3;
        }
        Component name = Component::literal(s->name);
        if (lost) name.style.strikethrough = true;
        g.text(fitted(g.font, std::move(name), g.language, room), x + 4, 3, lost ? 0xffff5555 : here ? 0xffffffff : 0xffb8b8b8, false);
        if (over && lost && !s->reason.empty()) g.text(fitted(g.font, Component::literal(s->reason), g.language, g.width() - 8), 4, kHeight + 3, 0xffff5555, true);
        if (over) g.cursor = 11;
        if (menu) boxes.push_back(b);
        x += w + 1;
    }
    if (plus) {
        const Box b{{x, 0, kPlus, kHeight}, {}, 0};
        g.fill(b.area.x, 0, b.area.right(), kHeight, inside(b.area) ? 0xd0383838 : 0x90101010);
        g.text(std::string("+"), x + 5, 3, 0xffffffff, false);
        if (inside(b.area)) g.cursor = 11;
        boxes.push_back(b);
    }
}

void Tabs::input(std::vector<WindowEvent>& events) {
    if (boxes.empty() && !swallowed) return;
    WorldView& v = set.play ? set.play->view : *set.lobby;
    const auto [w, h] = shell.window.points();
    auto [px, py] = shell.window.mouse();
    events.erase(std::remove_if(events.begin(), events.end(), [&, w = w, h = h, px = px, py = py](const WindowEvent& e) mutable {
        if (e.kind == WindowEvent::Move) px = e.x, py = e.y;
        if (e.kind == WindowEvent::ButtonUp && e.key == swallowed) return swallowed = 0, true;
        if (e.kind != WindowEvent::ButtonDown || shell.window.mouseGrabbed()) return false;
        const double x = double(px) * v.ui.width / std::max(1, w), y = double(py) * v.ui.height / std::max(1, h);
        const auto in = [&](const GuiRect& r) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); };
        for (const Box& b : boxes) if (in(b.area)) {
            swallowed = e.key;
            if (!b.id) open({});
            else if (e.key == 2 || in(b.cross)) close(b.id);
            else if (e.key == 1) show(b.id);
            if (v.ui.host.sound) v.ui.host.sound("minecraft:ui.button.click", .25f, 1);
            return true;
        }
        return false;
    }), events.end());
}

}  // namespace mc
