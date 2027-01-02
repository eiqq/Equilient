#include "tabs.h"
#include "log.h"
#include "menu_screens.h"
#include "view_window.h"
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
    std::string name, address, reason, label;  // label: 애드온이 붙인 이름
    double volume = 0;                      // 뒤에 있을 때의 소리
    std::vector<std::string> says;          // 뒤에서 보낼 채팅
    bool again = false, origin = false, previous = false;  // 끊긴 것을 다시 잇는다 · 넘겨진 곳이 아니라 처음 고른 서버로 · 바로 전 서버로
    bool replay = false;                    // 녹화를 다시 본다
    gpu::TexturePtr still;                  // 뒤로 갈 때의 화면
    addons::TabPicture preview, wish;       // 지금의 월드를 어떻게 그릴까 · 지난번에 그린 뒤로 애드온들이 바란 것 가운데 큰 것
    bool wished = false;
    std::int64_t asked = -1000000, drawn = 0;  // 애드온이 그 그림을 마지막으로 찾은 때와 우리가 그린 때
    std::unique_ptr<ViewWindow> pane;       // 보기만 하는 창. 뒤에 있는 동안만
    addons::TabWindow paned;
    bool docking = false;                   // 애드온이 그 창을 닫으라고 했다
    const char* told = "";                  // 마지막으로 알린 상태
    Own own;                                // 이 세션만의 설정. 앞에 있는 동안에는 Options 에 나가 있다
    bool worn = false, packed = false;      // 나가 있다 · 그 가운데 리소스팩이 있다
    std::vector<std::shared_ptr<Pack>> packs;  // packed: 뒤에 있으면 이 세션의 팩, 앞에 있으면 함께 쓰는 팩. 같은 것을 들고 있어야 바꿀 때마다 다시 읽지 않는다. 비었으면 설정대로 다시 연다
    std::unique_ptr<WorldView> lobby;       // 아래는 뒤에 있는 동안에만. 앞에 있을 때는 Front 에 나가 있다
    std::unique_ptr<Play> play, next;
    Account account;
};

struct Tabs::Borrowed {  // 그 세션의 설정으로 돈다. 앞의 세션만의 것이 채팅이나 서버에 알리는 시야에 섞이지 않게. 팩은 앞에 올 때
    Options& options;
    Own &mine, front;
    const bool on;
    Borrowed(Options& o, Own& own, bool yes) : options(o), mine(own), on(yes) { if (on) front = options.giveBack(), options.lend(std::exchange(mine, {})); }
    ~Borrowed() { if (on) mine = options.giveBack(), options.lend(std::move(front)); }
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
        if (addons::TabHost::title) addons::Controls::title = [](const char* kind, Component* text, int*) { return static_cast<Tabs*>(now)->title(kind, text), true; };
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
        tabs.news.push_back([tab = tabs.describe(seat), text, sender, kind = info.kind, trust = info.trust, serial = info.serial, uuid = info.uuid ? std::optional<Uuid>(*info.uuid) : std::nullopt, words = view.words()] {
            if (addons::TabHost::chat) addons::TabHost::chat(tab, text, ChatInfo{kind, nullptr, uuid ? &*uuid : nullptr, trust, false, serial}, sender, words.get());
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

    addons::Panel panel() const override { return names.empty() ? addons::Panel{"confirm", true} : addons::Panel{}; }  // 계정의 이름은 애드온에 보이지 않는다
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

const std::unique_ptr<Play>& Tabs::playing(const Seat& s) const { return &s == (turning ? turning : front) ? set.play : s.play; }  // 뒤의 것이 도는 동안에는 그것이 앞자리에 나와 있다

addons::Tab Tabs::describe(const Seat& s) const {
    addons::Tab t;
    t.id = s.id, t.unread = s.unread, t.front = &s == front;
    t.name = s.label.empty() ? s.name : s.label, t.address = s.address, t.reason = s.reason, t.volume = s.volume, t.replay = s.replay, t.window = s.pane != nullptr;
    const auto& next = &s == (turning ? turning : front) ? set.next : s.next;
    if (next && !next->ending) t.state = "connecting";
    else if (const auto& play = playing(s)) t.state = !play->ending ? "playing" : play->ending->transfer ? "connecting" : "lost";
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
int Tabs::open(const std::string& address, Own own) {
    claim();
    if (opening || int(seats.size()) >= kMost || (!address.empty() && !parseServerAddress(address))) return 0;
    opening = ++made, wearing = std::move(own), aimed = !address.empty();
    wanted.push_back([this, id = opening, address] { ask(id, address); });
    return opening;
}

int Tabs::watch(const std::string& name) {  // 플레이어가 방금 시킨 일이고 어디에도 이어지지 않으니 묻지 않는다
    claim();
    if (opening || int(seats.size()) >= kMost) return 0;
    opening = ++made, reeling.emplace().goal = 0;
    wanted.push_back([this, id = opening, name] {
        if (opening != id) return;
        const addons::Reel asked = *reeling;
        park(), hooks.lobby(), hooks.watch(name);
        if (set.next) set.next->reel = asked;
    });
    return opening;
}

addons::Reel* Tabs::reel(int id) {
    if (opening && id == opening) return reeling ? &*reeling : nullptr;
    const Seat* s = find(id);
    if (!s) return nullptr;
    const auto& next = s == (turning ? turning : front) ? set.next : s->next;
    Play* on = next ? next.get() : playing(*s).get();
    return on && !on->target.replay.empty() ? &on->reel : nullptr;
}

bool Tabs::show(int id) {
    if (!find(id)) return false;
    wanted.push_back([this, id] {
        Seat* s = find(id);
        if (!s || s == front) return;
        { const Backstage quiet(shell); turn(*s); }  // 그 앞에 시킨 말과 다시 잇기를 마친다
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
        drop(*s), s->pane.reset();
        tell("closed", *s);
        seats.erase(std::find_if(seats.begin(), seats.end(), [s](const auto& p) { return p.get() == s; }));
    });
    return true;
}

bool Tabs::say(int id, const std::string& text) {
    Seat* s = find(id);
    if (!s || s == front || describe(*s).state != std::string_view("playing") || !s->play->joined() || s->says.size() >= 64) return false;
    return s->says.push_back(text), true;
}

bool Tabs::volume(int id, double value) {
    Seat* s = find(id);
    return s && (s->volume = value, true);
}

bool Tabs::rename(int id, const std::string& name) {
    Seat* s = find(id);
    return s && (s->label = name, true);
}

bool Tabs::move(int id, int place) {
    const auto at = std::find_if(seats.begin(), seats.end(), [id](const auto& s) { return s->id == id; });
    if (at == seats.end()) return false;
    wanted.push_back([this, id, place] {  // 줄을 도는 도중이 아니게
        const auto from = std::find_if(seats.begin(), seats.end(), [id](const auto& s) { return s->id == id; });
        if (from == seats.end()) return;
        auto seat = std::move(*from);
        seats.erase(from), seats.insert(seats.begin() + std::clamp(place, 0, int(seats.size())), std::move(seat));
    });
    return true;
}

bool Tabs::reconnect(int id, bool origin, bool previous) {
    Seat* s = find(id);
    if (!s || s == front || describe(*s).state != std::string_view("lost")) return false;
    if (!std::exchange(s->again, true)) s->origin = s->previous = false;
    return s->origin |= origin, s->previous |= previous, true;  // 하나라도 바라면 그리로. 처음 서버가 먼저다
}

std::string Tabs::picture(int id, const addons::TabPicture& how) {
    Seat* s = find(id);
    if (!s || s == front || !view().scene) return {};
    const std::int64_t now = shell.millis();
    if (how.live) {
        auto& w = s->wish;
        if (std::exchange(s->wished, true)) w = {true, std::max(w.width, how.width), std::max(w.height, how.height), std::max(w.distance, how.distance), std::max(w.fps, how.fps)};
        else w = how;
        s->asked = now;
    }
    const auto* peek = how.live && s->play ? s->play->view.peeking.get() : nullptr;
    const bool live = peek && peek->ready;  // 준비되는 동안에는 남겨 둔 화면
    const gpu::TexturePtr& shown = live ? peek->picture : s->still;
    if (!shown) return {};
    const std::string name = "equilient:session/" + std::to_string(id) + (live ? "/live" : "");
    view().scene->renderer.parts().textures.lend(name, shown), lent[name] = now;
    return name;
}

std::string Tabs::detach(int id, const addons::TabWindow& how) {
    Seat* s = find(id);
    if (!s) return "closed";
    if (s == front) return "in front";
    if (!s->pane) try {
        s->drawn = 0;
        s->pane = std::make_unique<ViewWindow>(shell.device, describe(*s).name, how.at, how.width, how.height, shell.window.unseen());
    } catch (const std::exception& e) {
        return logWarn("The window of a session could not be opened: %s", e.what()), "failed";
    }
    return s->docking = false, s->paned = how, std::string();  // 닫으라고 한 바로 다음이면 그대로 둔다
}

bool Tabs::attach(int id) {
    Seat* s = find(id);
    if (!s || !s->pane) return false;
    return s->docking = true;  // 다음 프레임에. 지금은 그리는 중일 수 있다
}

void Tabs::panes() {
    for (const auto& s : seats) if (s->pane) {
        if (!s->pane->closed && !s->pane->broken() && !s->docking) {
            if (std::exchange(s->pane->clicked, false)) show(s->id), shell.window.raise();
            const addons::Tab now = describe(*s);
            s->pane->title(now.name + (now.state == std::string_view("lost") ? phrase(" (disconnected)", " (연결 끊김)") : now.state == std::string_view("connecting") ? phrase(" (connecting)", " (연결 중)") : ""));
            continue;
        }
        s->pane.reset(), s->docking = false, tell("attached", *s);
    }
}

gpu::TexturePtr Tabs::poke(int id, const std::string& what) {
    const Seat* s = find(id);
    if (!s || !s->pane) return nullptr;
    s->pane->poke(what);
    const auto* peek = s->play ? s->play->view.peeking.get() : nullptr;
    return peek && peek->ready ? peek->color : nullptr;
}

void Tabs::keep(Seat& s) {  // 뒤로 갈 때의 화면을 작게 줄여 둔다
    s.still = nullptr;
    gpu::TexturePtr from = shell.shown;
    if (!set.play || !set.play->view.game.environment || !from) return;
    try {
        const auto smaller = [&](double k) { return shell.device.createTexture(VK_FORMAT_R8G8B8A8_UNORM, std::max(1, int(from->width * k)), std::max(1, int(from->height * k)), 0); };
        while (std::max(from->width, from->height) > 1024) {  // 한 번에 절반까지라야 빠지는 점이 없다
            auto to = smaller(.5);
            shell.device.blit(*from, *to), from = std::move(to);
        }
        auto still = shell.device.mipView(smaller(std::min(1., 512. / std::max(from->width, from->height))), 0, true);
        shell.device.blit(*from, *still, true), s.still = std::move(still);
    } catch (const std::exception& e) { logWarn("The last picture of a session could not be kept: %s", e.what()); }
}

void Tabs::title(const char* kind, const Component* text) {
    if (!turning || !text || news.size() >= 256) return;
    news.push_back([tab = describe(*turning), kind, text = *text, words = view().words()] { if (addons::TabHost::title) addons::TabHost::title(tab, kind, text, words.get()); });
}

void Tabs::ask(int id, const std::string& address) {
    int who = 0;
    const auto names = hooks.accounts(who);
    const bool open = std::any_of(seats.begin(), seats.end(), [&](const auto& s) { return lower(s->address) == lower(address); });  // 같은 계정으로 두 번 들어가면 앞의 것이 쫓겨난다
    if (address.empty() ? names.empty() : trusted.count(lower(address)) && !(open && !names.empty())) return start(address, -1);
    if (front) keep(*front), pictured = true;
    WorldView& v = view();
    auto screen = std::make_unique<Ask>(v.ui.host);
    screen->title = Component::literal(phrase("Open a new server tab?", "새 서버 탭을 열까요?"));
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

bool Tabs::playing() const {
    return std::any_of(seats.begin(), seats.end(), [this](const auto& s) { return s.get() != front && s->play && !s->play->ending && s->play->joined() && s->play->target.replay.empty(); });
}

void Tabs::forgo() {
    pictured = false;
    const int id = std::exchange(opening, 0);
    if (id && addons::TabHost::event) {
        addons::Tab t;
        t.id = id, t.state = "lost", t.replay = reeling.has_value();
        news.push_back([t] { if (addons::TabHost::event) addons::TabHost::event("closed", t); });
    }
    reeling.reset(), wearing.clear();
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
    s->name = set.play->target.server.name, s->address = set.play->view.ui.host.address, s->replay = !set.play->target.replay.empty();
    front = s.get(), seats.push_back(std::move(s));
    shell.over = [this](GuiGraphics& g, const WorldView& v) { draw(g, v); };
}

void Tabs::resume() {
    if (!opening && !lost.empty()) opening = ++made, wearing = lost;
}

void Tabs::entering(const Play::Target& to) {
    if (!turning) lost.clear();
    if (!any() && !opening) return;
    Seat* s = turning ? turning : front;
    const bool fresh = !s;
    if (fresh) {
        seats.push_back(std::make_unique<Seat>());
        s = front = seats.back().get();
        s->id = opening ? opening : ++made, s->told = "connecting", s->seen = ++looks;
        s->own = std::exchange(wearing, {}), s->packed = std::any_of(s->own.begin(), s->own.end(), [](const auto& o) { return o.first == "resourcePacks"; });
        opening = 0, reeling.reset(), dress(*s);
        if (!shell.over) shell.over = [this](GuiGraphics& g, const WorldView& v) { draw(g, v); };  // 타이틀에서 연 것이 첫 탭이다
    }
    s->replay = !to.replay.empty();
    s->address = to.port == 25565 ? to.host : to.host + ":" + std::to_string(to.port);
    s->name = to.server.name.empty() ? s->address : to.server.name;
    if (fresh) tell("opened", *s);
}

// ---- 바꿔 끼우기 ----
void Tabs::trade(Seat& s) {
    std::swap(set.lobby, s.lobby), std::swap(set.play, s.play), std::swap(set.next, s.next), std::swap(shell.account, s.account);
}

void Tabs::dress(Seat& s) {
    if (s.own.empty()) return;
    s.worn = true, shell.options.lend(std::exchange(s.own, {}));
    if (!s.packed) return;
    std::swap(shell.packs, s.packs);
    if (shell.packs.empty()) hooks.packs();
}

void Tabs::undress(Seat& s) {
    if (!std::exchange(s.worn, false)) return;
    s.own = shell.options.giveBack();
    if (!s.packed) return;
    std::swap(shell.packs, s.packs);
    if (shell.packs.empty()) hooks.packs();
}

void Tabs::repack() { for (const auto& s : seats) s->packs.clear(); }

void Tabs::park() {  // 앞의 것을 뒤로. 앞은 비게 된다
    shell.options.keys.releaseAll(), shell.window.grabMouse(false), shell.window.textInput(false);
    if (!front) {  // 서버 목록만 보고 있었다
        set.next.reset(), set.lobby.reset();
        return;
    }
    const auto words = shell.baked;
    Seat& s = *front;
    if (!std::exchange(pictured, false)) keep(s);
    if (view().scene) for (const auto& one : lent) view().scene->renderer.parts().textures.lend(one.first, nullptr);  // 재워 두는 장면이 남의 그림을 쥐고 있지 않게
    lent.clear();
    for (auto* p : {&set.play, &set.next}) if (*p) {
        (*p)->away(words);
        (*p)->view.hud.hud.guests.push_back(std::make_unique<Ear>(*this, s, (*p)->view));
    }
    if (set.lobby) set.lobby->rest(words);
    s.account = shell.account;
    trade(s), undress(s);
    front = nullptr;
}

void Tabs::bring(Seat& s) {  // 앞은 비어 있다
    forgo();  // 서버 목록만 보고 왔다
    const bool docked = s.pane != nullptr;
    s.pane.reset(), s.docking = false;  // 이제 놀던 창이 보여 준다. 장면을 짓기 전에 메모리를 놓는다
    trade(s), dress(s);
    shell.shown = nullptr;  // 아직 이 세션의 화면이 아니다
    front = &s, s.unread = 0, s.seen = ++looks;
    if (set.lobby) set.lobby->load(), set.lobby->ui.refresh();
    if (set.play) set.play->back();
    if (set.next) set.next->view.hud.hud.guests.clear(), set.next->back();
    hooks.became();
    if (docked) tell("attached", s);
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
    if (!end.asked && front->told != std::string_view("lost")) tell("lost", *front);
    tell("closed", *front);
    const bool worn = front->worn;
    undress(*front);
    if (!end.asked) lost = front->own;
    seats.erase(std::find_if(seats.begin(), seats.end(), [this](const auto& p) { return p.get() == front; }));
    front = nullptr;
    Seat* best = nullptr;
    for (const auto& s : seats) if (!best || s->seen > best->seen) best = s.get();
    if (!away || !best) {
        if (worn && set.lobby && !set.play) set.lobby->load(), set.lobby->ui.refresh();  // 옮겨 가다가 못 들어갔다. 로비는 그 세션의 팩으로 지었다
        return false;
    }
    set.next.reset(), set.play.reset(), set.lobby.reset();
    return bring(*best), true;
}

// ---- 돌리기 ----
void Tabs::turn(Seat& s) {  // 창을 내려 두었을 때의 주 순환과 같다: 받고, 틱을 돌고, 그리지 않는다
    const Borrowed borrowed(shell.options, s.own, !s.own.empty() || (front && front->worn));
    trade(s), turning = &s;
    int ticks = view().timing().advance(shell.millis());
    if (set.next) set.next->view.timing().advance(shell.millis());
    if (set.play) set.play->receive(.003);
    if (set.next) set.next->receive(.003);
    if (set.next && set.next->arrived()) hooks.arrived(), ticks = 0;
    const Play* over = set.play ? set.play.get() : set.next.get();
    if (over && !over->ending) over = nullptr;
    if (over && over->ending->transfer) enter(s, over->target.moved(*over->ending->transfer, over == set.play.get()));
    else if (std::exchange(s.again, false) && over) {
        Play::Target to = over->target;
        to.transferred = false, to.cookies = {};
        if (const auto first = s.origin ? parseServerAddress(to.server.ip) : std::nullopt) to.host = first->host, to.port = first->port, to.properties = first->properties, to.from.reset();
        else if (const auto last = s.previous ? std::exchange(to.from, {}) : std::nullopt) to.host = last->host, to.port = last->port, to.properties = last->properties;
        enter(s, std::move(to));
        s.reason.clear(), s.told = "connecting";
    }
    if (set.play) set.play->idle();
    if (set.next) set.next->idle();
    for (auto* p : {&set.play, &set.next}) if (*p)
        if (const double volume = (*p)->ending ? 0 : s.volume; (*p)->view.loudness != volume) (*p)->view.hum(volume);
    for (const std::string& text : std::exchange(s.says, {})) if (set.play && !set.play->ending && set.play->view.ui.host.say) set.play->view.ui.host.say(text);
    for (; ticks > 0; ticks--) {
        if (set.play) set.play->tick();
        else view().tick();
    }
    view().ui.settle();
    trade(s), turning = nullptr;
}

void Tabs::enter(Seat& s, Play::Target to) {  // 뒤에서 다른 서버로 넘어가거나 다시 잇는다. turn 안에서
    const auto pack = view().pack();
    hooks.enter(std::move(to), pack);
    set.next->away(pack);
    set.next->view.hud.hud.guests.push_back(std::make_unique<Ear>(*this, s, set.next->view));
}

void Tabs::watch() {  // 애드온이 보고 있는 뒤의 월드를 그린다. 프레임마다 하나만, 오래 기다린 것부터. 찾지 않으면 바로 멈추고 10초 뒤에 버린다
    const std::int64_t now = shell.millis();
    Seat* next = nullptr;
    std::pair<int, int> size;  // 그 창의 크기. 창이 없거나 보이지 않으면 0, 0
    bool waited = false;
    for (const auto& s : seats) {
        if (s.get() == front || !s->play) continue;
        auto& peeking = s->play->view.peeking;
        const auto room = s->pane && !s->pane->closed && !s->docking ? s->pane->size() : std::pair(0, 0);
        const bool seen = room.first > 0 && room.second > 0, sought = now - s->asked < 500;
        if (seen) s->preview.fps = std::max(s->paned.fps, sought && s->wished ? s->wish.fps : 0);
        if (s->play->ending || (!seen && now - (s->pane ? std::max(s->asked, s->drawn) : s->asked) > 10000)) {
            if (peeking && !std::exchange(waited, true)) shell.device.waitIdle();
            peeking.reset();
        } else if (s->play->joined() && (seen || sought) && now - s->drawn >= 1000 / s->preview.fps && (!next || s->drawn < next->drawn)) next = s.get(), size = room;
    }
    if (!next) return;
    next->drawn = now;
    if (std::exchange(next->wished, false)) next->preview = next->wish;
    ViewWindow* const pane = size.first > 0 && size.second > 0 ? next->pane.get() : nullptr;
    if (pane) {  // 창의 크기로 그린다. 같은 세션의 그림을 찾는 애드온도 그것을 받는다
        std::tie(next->preview.width, next->preview.height) = size;
        next->preview.distance = std::max(next->paned.distance, next->preview.live ? next->preview.distance : 0), next->preview.live = false;
    }
    try {
        const Borrowed borrowed(shell.options, next->own, pane && (!next->own.empty() || (front && front->worn)));  // HUD 가 채팅 설정을 읽는다
        next->play->view.peek(next->preview.width, next->preview.height, next->preview.distance, double(now) / 1000, pane && next->paned.hud);
        if (const auto& peek = *next->play->view.peeking; pane && peek.ready) pane->present(*peek.color);
        else if (pane) shell.device.submit();  // 놀던 창을 내려 두었으면 아무도 제출하지 않아 땅이 다 만들어질 때까지 쌓인다
    } catch (const std::exception& e) {  // 곁의 그림 때문에 게임까지 멈추지 않는다
        logWarn("The live picture of a session could not be drawn: %s", e.what());
        if (next->pane) next->pane->closed = true;
        next->play->view.unpeek(), next->drawn = now + (pane ? 0 : 10000);  // 창 때문이면 그림을 찾는 애드온은 기다리지 않는다
    }
}

void Tabs::run() {
    for (const auto& job : std::exchange(wanted, {})) job();
    const Screen* seen = opening && seats.empty() && !set.play && !set.next && wanted.empty() ? view().ui.now() : nullptr;
    if (const char* name = seen ? seen->panel().name : nullptr; name && name == std::string_view("title")) forgo();  // 고르지 않고 타이틀로 돌아왔다
    if (seats.size() > (front ? 1u : 0u)) {
        const Backstage quiet(shell);
        for (const auto& s : seats) if (s.get() != front) turn(*s);
        WorldView* last = nullptr;  // 재워 두는 장면은 방금까지 보던 것 하나뿐이다
        for (const auto& s : seats) if (s.get() != front && s->play) s->play->view.doze(last);
        watch();
    }
    if (ViewWindow::any()) panes();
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
    if (view().scene) for (const auto& item : std::exchange(news, {})) item();  // 애드온은 장면이 있어야 붙어 있다
    for (auto it = lent.begin(); it != lent.end();) {  // 아무도 찾지 않는 그림을 놓는다. 닫힌 세션의 것도
        if (shell.millis() - it->second < 10000) { ++it; continue; }
        if (view().scene) view().scene->renderer.parts().textures.lend(it->first, nullptr);
        it = lent.erase(it);
    }
    if (!any() && !opening) shell.over = nullptr;
}

// ---- 탭 줄 ----
constexpr int kBar = 14, kLine = 13;  // 줄의 높이와 그 아래 메뉴의 한 줄

bool Tabs::shown(const WorldView& v) const {
    if (seats.empty() || hidden || v.ui.overlay) return false;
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
    if (!shown(v)) return menu.reset();
    constexpr int kHeight = kBar, kLeast = 28, kWidest = 118, kPlus = 14;
    const bool usable = !shell.window.mouseGrabbed();  // 누를 수 있다
    const int n = int(seats.size()), plus = usable && n < kMost && !opening && front ? kPlus + 1 : 0;
    const int w = std::clamp((set.play ? g.width() - 4 - plus : g.width() * 2 / 5) / n - 1, kLeast, kWidest);  // 로비에서는 가운데의 제목을 가리지 않게
    const auto [mx, my] = usable ? v.ui.mouse() : std::pair{-1.0, -1.0};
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
        Component name = Component::literal(s->label.empty() ? s->name : s->label);
        if (lost) name.style.strikethrough = true;
        g.text(fitted(g.font, std::move(name), g.language, room), x + 4, 3, lost ? 0xffff5555 : here ? 0xffffffff : 0xffb8b8b8, false);
        if (over && lost && !s->reason.empty()) g.text(fitted(g.font, Component::literal(s->reason), g.language, g.width() - 8), 4, kHeight + 3, 0xffff5555, true);
        if (over) g.cursor = 11;
        if (usable) boxes.push_back(b);
        x += w + 1;
    }
    if (plus) {
        const Box b{{x, 0, kPlus, kHeight}, {}, 0};
        g.fill(b.area.x, 0, b.area.right(), kHeight, inside(b.area) ? 0xd0383838 : 0x90101010);
        g.text(std::string("+"), x + 5, 3, 0xffffffff, false);
        if (inside(b.area)) g.cursor = 11;
        boxes.push_back(b);
    }
    if (menu && (!usable || !find(menu->id))) menu.reset();
    if (menu) drawMenu(g, mx, my);
}

void Tabs::drawMenu(GuiGraphics& g, double mx, double my) {
    const Component end = Component::literal(phrase("Close", "닫기"));
    const int n = int(menu->items.size());
    const bool boxed = std::any_of(menu->items.begin(), menu->items.end(), [](const TabItem& i) { return i.checked.has_value(); });
    const int left = boxed ? 14 : 4;
    int w = 60;
    for (int i = 0; i <= n; i++) w = std::max(w, g.font.width(visualOrder(flatten(i < n ? menu->items[std::size_t(i)].text : end, g.language))) + left + 5);
    w = std::min({w, 200, g.width() - 4});
    const GuiRect a = menu->area = {std::max(2, std::min(menu->x, g.width() - w - 2)), kBar, w, (n + 1) * kLine + 3};
    g.nextStratum();
    g.fill(a.x - 1, a.y, a.right() + 1, a.bottom() + 1, 0xff686868);
    g.fill(a.x, a.y, a.right(), a.bottom(), 0xf0181818);
    if (n) g.fill(a.x + 3, a.y + n * kLine + 1, a.right() - 3, a.y + n * kLine + 2, 0xff505050);
    for (int i = 0; i <= n; i++) {
        const int y = a.y + i * kLine + (i == n ? 3 : 0);
        const bool over = mx >= a.x && mx < a.right() && my >= y && my < y + kLine;
        if (over) g.fill(a.x, y, a.right(), y + kLine, 0xff404040), g.cursor = 11;
        if (i < n && menu->items[std::size_t(i)].checked) {
            g.fill(a.x + 4, y + 3, a.x + 11, y + 10, 0xffb8b8b8), g.fill(a.x + 5, y + 4, a.x + 10, y + 9, 0xff181818);
            if (*menu->items[std::size_t(i)].checked) g.fill(a.x + 6, y + 5, a.x + 9, y + 8, 0xff80ff80);
        }
        g.text(fitted(g.font, i < n ? menu->items[std::size_t(i)].text : end, g.language, w - left - 3), a.x + left, y + 3, 0xffffffff, false);
    }
}

void Tabs::input(std::vector<WindowEvent>& events) {
    if (boxes.empty() && !swallowed && !menu) return;
    WorldView& v = view();
    const auto [w, h] = shell.window.points();
    auto [px, py] = shell.window.mouse();
    events.erase(std::remove_if(events.begin(), events.end(), [&, w = w, h = h, px = px, py = py](const WindowEvent& e) mutable {
        if (e.kind == WindowEvent::Move) px = e.x, py = e.y;
        if (e.kind == WindowEvent::ButtonUp && e.key == swallowed) return swallowed = 0, true;
        if (e.kind == WindowEvent::KeyDown && e.key == 41 && menu) return menu.reset(), true;  // Esc 는 메뉴부터 닫는다
        if (e.kind != WindowEvent::ButtonDown || shell.window.mouseGrabbed()) return false;
        const double x = double(px) * v.ui.width / std::max(1, w), y = double(py) * v.ui.height / std::max(1, h);
        const auto in = [&](const GuiRect& r) { return x >= r.x && y >= r.y && x < r.right() && y < r.bottom(); };
        const auto click = [&] { if (v.ui.host.sound) v.ui.host.sound("minecraft:ui.button.click", .25f, 1); };
        const auto last = std::exchange(menu, {});  // 어디를 누르든 떠 있던 메뉴는 닫힌다
        if (last && in(last->area)) {
            const int n = int(last->items.size()), i = std::min(n, int(y - last->area.y) / kLine);
            swallowed = e.key, click();
            if (i == n) close(last->id);
            else wanted.push_back(last->items[std::size_t(i)].run);  // 누른 것을 다 나눠 준 다음에
            return true;
        }
        for (const Box& b : boxes) if (in(b.area)) {
            swallowed = e.key;
            if (!b.id) open({});
            else if (e.key == 2 || in(b.cross)) close(b.id);
            else if (e.key == 1) show(b.id);
            else {
                const Seat* s = e.key == 3 && (!last || last->id != b.id) ? find(b.id) : nullptr;  // 같은 탭을 다시 누르면 닫기만 한다
                auto items = s && addons::TabHost::menu ? addons::TabHost::menu(describe(*s)) : std::vector<TabItem>{};
                if (items.empty()) return true;
                menu = Menu{b.id, b.area.x, std::move(items), {}};
            }
            return click(), true;
        }
        return last ? swallowed = e.key, true : false;
    }), events.end());
}

}  // namespace mc
