#include "account_screen.h"
#include "app_name.h"

namespace mc {
namespace {

// 계정을 미리 여럿 넣어 두고 골라서 논다 (MultiMC 처럼). 로그인해도 바로 시작하지 않고 목록에 남는다. Play 를 눌러야 시작한다
class AccountScreen final : public WidgetScreen {
    AccountHooks hooks;
    std::unique_ptr<login::SignIn> signing;
    SelectionList* list = nullptr;
    Button *play = nullptr, *remove = nullptr;
    std::optional<Uuid> before;             // 타이틀에서 열었을 때 쓰던 계정. Back 은 이 계정으로 돌아간다
    std::vector<Component> heads;
    std::vector<StyledText> hint, status, notice;  // 빈 목록의 글, 단추 위의 글, 맨 아래의 안내
    int statusY = 0;
    std::uint32_t statusColor = 0xffffffff;
    std::string added;                      // 방금 넣은 계정
    bool browsing = false;

    // 바닐라에 없는 화면이라 옮긴 말도 없다. 게임의 언어와 상관없이 영어로 적는다 (제작자)
    static Component say(const char* text) { return Component::literal(text); }

    Component reason(login::Why why) const {
        using login::Why;
        switch (why) {
            case Why::Network: return say("Could not reach the Internet.");
            case Why::Expired: return say("Your sign-in has expired. Please sign in again.");
            case Why::NoXbox: return say("This account has no Xbox profile. Sign in once at minecraft.net to create it.");
            case Why::Country: return say("Xbox Live is not available in your country.");
            case Why::Adult: return say("This account needs adult verification at xbox.com.");
            case Why::Child: return say("This is a child account. An adult has to add it to a Microsoft family group.");
            case Why::Banned: return say("This account is banned from Xbox.");
            case Why::NotApproved: return say("Mojang has not approved sign-in for this client yet.");
            case Why::NotOwned: return say("This account does not own Minecraft: Java Edition.");
            case Why::NoName: return say("This account has no player name yet. Choose one at minecraft.net first.");
            default: return say("The sign-in service failed. Please try again later.");
        }
    }

    std::vector<StyledText> split(const Component& text, int w) const { return host.font->split(flatten(text, *host.language), w); }

    void signIn() {
        if (hooks.client.empty()) return;
        hooks.failed.reset(), added.clear(), browsing = true;
        try {
            signing = std::make_unique<login::SignIn>(hooks.client, host.browse);
        } catch (const login::Error& e) {
            hooks.failed = e.why;
        }
        layout(width, height);
    }
    void use(int index) {
        const auto& known = hooks.accounts->list;
        if (index < 0 || index >= int(known.size())) return;
        hooks.accounts->choose(std::size_t(index));
        if (known[std::size_t(index)].refresh.empty()) signIn();  // 다른 PC 에서 베껴 온 것
        else hooks.play();
    }
    int indexOf(const std::optional<Uuid>& id) const {
        const auto& known = hooks.accounts->list;
        for (std::size_t i = 0; id && i < known.size(); i++) if (known[i].id == *id) return int(i);
        return -1;
    }

public:
    AccountScreen(ScreenHost& h, AccountHooks init) : WidgetScreen(h), hooks(std::move(init)) {
        if (const login::Player* now = hooks.accounts->active(); now && !now->refresh.empty()) before = now->id;
    }

    void layout(int w, int h) override {
        Screen::layout(w, h);
        const auto& known = hooks.accounts->list;
        const login::Player* now = hooks.accounts->active();
        const double scrolled = list ? list->scroll : 0;
        clearWidgets(), list = nullptr, play = remove = nullptr;
        // 모장의 사용 지침이 바라는 문구 (minecraft.net/usage-guidelines)
        notice = split(say("NOT AN OFFICIAL MINECRAFT PRODUCT. NOT APPROVED BY OR ASSOCIATED WITH MOJANG OR MICROSOFT."), w - 20);
        const int x = w / 2, low = h - 32 - 9 * int(notice.size()), high = low - 24, top = 58;

        list = &add<SelectionList>({0, top, w, high - 26 - top}, int(known.size()), 24, 240);
        list->inWorld = false;
        heads.clear();
        for (const login::Player& p : known) heads.push_back(Component::head(p.id));
        list->drawRow = [this](GuiGraphics& g, int i, GuiRect r, int, int, float) {
            const login::Player& p = hooks.accounts->list[std::size_t(i)];
            const bool stale = p.refresh.empty(), last = hooks.accounts->active() == &p;
            g.push(), g.translate(float(r.x + 4), float(r.y + 6)), g.scale(2, 2);  // 머리는 글자처럼 줄보다 한 칸 위에 그려진다
            g.text(heads[std::size_t(i)], 0, 0, 0xffffffff, false);
            g.pop();
            g.text(Component::literal(p.name), r.x + 26, r.y + 8, 0xffffffff);
            if (!stale && !last) return;
            const Component note = say(stale ? "Sign in again" : "Last used");
            g.text(note, r.right() - 6 - widgets::width(host, note), r.y + 8, stale ? 0xffffff55 : 0xff808080);
        };
        list->onClick = [this](int i, const MousePress& e) {
            if (e.twice) use(i);
            return true;
        };
        list->active = !signing;
        hint.clear();
        if (known.empty()) hint = split(hooks.client.empty() ? say("This build has no sign-in app ID yet.") : say("No accounts yet. Add a Microsoft account that owns Minecraft: Java Edition."), std::min(w - 20, 260));

        statusColor = 0xffffffff, status.clear();
        if (signing) status = split(browsing ? say("Sign in with your Microsoft account in the browser that just opened.") : say("Checking your account..."), w - 20);
        else if (hooks.failed) status = split(reason(*hooks.failed), w - 20), statusColor = 0xffff5555;
        else if (!added.empty()) status = split(Component::literal(added + " was added. You can add more accounts or start playing."), w - 20), statusColor = 0xff55ff55;
        statusY = high - 13 - 9 * int(status.size()) / 2;

        const bool back = indexOf(before) >= 0;
        escapeCloses = back || signing;
        if (signing) {
            add<Button>({x - 100, high, 200, 20}, say("Cancel"), [this] { signing.reset(), layout(width, height); });
            return;
        }
        play = &add<Button>({x - 154, high, 150, 20}, say("Play"), [this] { use(list->selected); });
        add<Button>({x + 4, high, 150, 20}, say("Add Microsoft account"), [this] { signIn(); }).active = !hooks.client.empty();
        remove = &add<Button>({x - 154, low, 150, 20}, say("Remove"), [this] {
            added.clear(), hooks.failed.reset();
            hooks.accounts->remove(std::size_t(list->selected));
            layout(width, height);
        });
        if (back) add<Button>({x + 4, low, 150, 20}, say("Back"), [this] { close(); });
        else add<Button>({x + 4, low, 150, 20}, say("Quit Game"), hooks.quit);
        list->onSelect = [this](int i) { play->active = remove->active = i >= 0; };
        list->setScroll(scrolled);
        list->select(now ? int(now - known.data()) : known.empty() ? -1 : 0);
        list->onSelect(list->selected);
        if (list->selected >= 0) setFocus(play);  // Enter 로 바로 시작한다
    }

    void draw(GuiGraphics& g, int mx, int my, float partial) override {
        g.nextStratum();
        hooks.background(g);
        if (host.options.menuBackgroundBlurriness >= 1) g.blurBeforeThisStratum();
        g.blit("minecraft:textures/gui/menu_background.png", 0, 0, width, height, 0, float(width) / 32, 0, float(height) / 32);
        g.nextStratum();
        g.push(), g.translate(float(width) / 2, 12), g.scale(3, 3);  // 우리 화면이므로 모장의 로고를 쓰지 않는다
        g.centeredText(Component::literal(APP_NAME), 0, 0, 0xffffffff);
        g.pop();
        g.centeredText(say("Unofficial client for Minecraft 26.3"), width / 2, 41, 0xffa0a0a0);
        drawWidgets(g, mx, my, partial);
        const auto lines = [&](const std::vector<StyledText>& all, int y, std::uint32_t color) { for (std::size_t i = 0; i < all.size(); i++) g.centeredText(all[i], width / 2, y + 9 * int(i), color); };
        lines(hint, list->box.y + (list->box.h - 9 * int(hint.size())) / 2, 0xffe0e0e0);
        lines(status, statusY, statusColor);
        lines(notice, height - 4 - 9 * int(notice.size()), 0xff808080);
    }

    void tick() override {
        if (!signing) return;
        if (signing->done()) {
            const auto done = std::move(signing);
            if (done->player()) hooks.accounts->remember(*done->player()), added = done->player()->name;
            else if (done->why() != login::Why::Cancelled) hooks.failed = done->why();
            layout(width, height);
        } else if (browsing != signing->browsing()) {
            browsing = signing->browsing();
            layout(width, height);
        }
    }
    void close() override {
        if (signing) return signing.reset(), layout(width, height);
        if (const int i = indexOf(before); i >= 0) use(i);
    }
    bool key(const KeyPress& e) override {
        if (list && list == focused() && (e.key == 40 || e.key == 88)) return use(list->selected), true;
        return WidgetScreen::key(e);
    }
};

}  // namespace

std::unique_ptr<Screen> accountScreen(ScreenHost& h, AccountHooks hooks) { return std::make_unique<AccountScreen>(h, std::move(hooks)); }

}  // namespace mc
