#pragma once
// 한 창에서 서버 여럿: 탭 (docs/ADDONS.md 의 Tabs). 애드온이 열 때만 생긴다. 열지 않으면 자리가 비어 있고 여기 있는 것은 하나도 돌지 않는다
//   접속 한 벌(로비, 하는 중, 들어가는 중, 계정)을 통째로 앞의 것과 바꿔 끼운다. 뒤에 있는 것은 틱과 통신만 이어 간다 (Play::away). 소리와 작은 그림은 애드온이 시킬 때만 (WorldView::Quiet, Peek)
//   뒤에 있는 것이 도는 동안에는 창도 키도 애드온도 없는 것처럼 답하게 해 두어서, 접속 쪽 코드는 자기가 뒤에 있는지 몰라도 된다
#include "play.h"

namespace mc {

class Tabs final : public addons::TabHost {
public:
    struct Front {  // 앞에 있는 한 벌. client.cpp 의 것
        std::unique_ptr<WorldView>& lobby;
        std::unique_ptr<Play>& play;
        std::unique_ptr<Play>& next;
    };
    struct Hooks {  // client.cpp 가 해 주는 일
        std::function<void()> lobby, browse;           // 로비를 새로 연다. 거기에 서버 목록을 띄운다
        std::function<void(const std::string&)> join;  // 로비에서 이 주소로 들어간다
        std::function<void()> arrived;                 // next 가 월드에 들어갔다: play 로 옮긴다
        std::function<void(Play::Target, std::shared_ptr<Baked>)> enter;  // 뒤에 있는 것이 이 서버에 들어간다: 하던 것을 버리고, 앞에서처럼 로비를 두고 next 로. 로비는 그림 없이 이 팩의 글꼴과 말로
        std::function<std::vector<std::string>(int& current)> accounts;  // 고를 수 있는 계정의 이름. 하나뿐이거나 고를 수 없으면 빈 것
        std::function<void(const std::string&)> watch;  // 로비에서 이 녹화를 연다
        std::function<void(int)> choose;               // 이제부터 들어가는 곳에는 이 계정으로
        std::function<void()> became;                  // 앞의 것이 바뀌어 shell.account 도 바뀌었다
        std::function<void()> packs;                   // 지금 설정의 resourcePacks 대로 shell.packs 를 채운다
    };
    Tabs(Shell& shell, Front front, Hooks hooks);
    ~Tabs() override;

    bool any() const { return !seats.empty(); }
    bool playing() const;                                // 뒤에 있는 것 가운데 하나라도 서버의 월드에 있다
    bool busy() const { return any() || opening || !wanted.empty() || !news.empty() || !lent.empty(); }
    void run();                                          // 프레임마다 한 번, 앞의 것을 바꿔도 되는 자리에서: 시킨 일을 하고 뒤의 것들을 돌린다
    void input(std::vector<WindowEvent>& events);        // 탭 줄을 누른 것은 빼낸다
    void entering(const Play::Target& to);               // 앞에서 이 서버로 들어가기 시작했다
    bool ended(const Play::Ending& end, const Language* language);  // 앞의 접속이 끝났다. 참이면 다른 탭을 앞으로 가져왔으니 로비를 열지 않는다
    void trust(const std::string& address);              // 묻지 않고 연다 (대본)
    void bare() { if (aimed) forgo(); }                  // 애드온이 정한 서버에 들어가기 전에 그만두었다. 다음에 고르는 서버는 그 탭이 아니다
    void resume();                                       // 방금 끊긴 앞의 세션을 다시 잇는다. 그 세션만의 설정도 이어진다
    void repack();                                       // 팩과 애드온을 다시 읽는다 (F3+T). 다른 세션의 것도 다음에 앞으로 올 때 다시 연다

    // addons::TabHost
    std::vector<addons::Tab> list() override;
    int open(const std::string& address, Own own = {}) override;
    bool show(int id) override;
    bool close(int id) override;
    bool say(int id, const std::string& text) override;
    bool volume(int id, double value) override;
    bool rename(int id, const std::string& name) override;
    bool move(int id, int place) override;
    bool reconnect(int id, bool origin, bool previous) override;
    std::string picture(int id, const addons::TabPicture& how) override;
    std::string detach(int id, const addons::TabWindow& how) override;
    bool attach(int id) override;
    gpu::TexturePtr poke(int id, const std::string& what);  // 시험 (ViewWindow::poke). 지금 창에 보이는 그림을 돌려준다
    void bar(bool on) override { hidden = !on; }
    int watch(const std::string& name) override;
    addons::Reel* reel(int id) override;

    static constexpr int kMost = 8;

private:
    struct Seat;
    class Ear;
    class Ask;
    struct Backstage;
    struct Borrowed;
    struct Box { GuiRect area, cross; int id; };         // id 0: 새 탭
    struct Menu { int id, x; std::vector<TabItem> items; GuiRect area; };  // 탭을 오른쪽 단추로 누르면. 애드온이 넣은 줄들과 맨 아래의 닫기. area 는 지난번에 그린 자리

    Shell& shell;
    Front set;
    Hooks hooks;
    std::vector<std::unique_ptr<Seat>> seats;            // 줄에 놓인 차례
    Seat* front = nullptr;                               // 앞에 있는 것의 자리. 서버 목록을 보고 있으면 없다
    Seat* turning = nullptr;                             // 지금 돌고 있는 뒤의 것
    std::vector<std::function<void()>> wanted, news;
    std::vector<Box> boxes;                              // 지난번에 그린 줄
    std::optional<Menu> menu;
    std::set<std::string> trusted;
    std::map<std::string, std::int64_t> lent;            // 앞의 장면에 빌려준 그림의 이름과 마지막으로 찾은 때
    Own wearing, lost;                                   // 열려는 새 탭만의 설정 · 방금 끊긴 앞의 세션의 것
    std::optional<addons::Reel> reeling;                 // 열려는 새 탭이 녹화다. 접속이 생기기 전에 애드온이 시킨 것을 받아 둔다
    int made = 0, opening = 0, swallowed = 0;            // 마지막 번호 · 묻거나 고르는 중인 새 탭의 번호 · 눌림을 먹은 단추
    std::uint64_t looks = 0;
    bool aimed = false;                                  // 열려는 새 탭의 주소를 애드온이 정했다
    bool closing = false, hidden = false, pictured = false;  // pictured: 새 탭을 묻는 창이 뜨기 앞의 화면을 이미 남겼다

    Seat* find(int id) const;
    addons::Tab describe(const Seat& s) const;
    const std::unique_ptr<Play>& playing(const Seat& s) const;
    WorldView& view() const { return set.play ? set.play->view : *set.lobby; }
    void tell(const char* kind, const Seat& s);
    void claim();                                        // 탭을 처음 쓴다: 지금 하고 있는 것이 첫 탭이 된다
    void ask(int id, const std::string& address);
    void start(const std::string& address, int account);
    void forgo();                                        // 새 탭을 열지 않기로 했다
    void trade(Seat& s);
    void dress(Seat& s);                                 // 앞에 온 세션만의 설정과 팩으로
    void undress(Seat& s);                               // 물러나기 전에 모두가 함께 쓰는 것으로 되돌린다
    void park();
    void bring(Seat& s);
    void drop(Seat& s);
    void keep(Seat& s);
    void title(const char* kind, const Component* text);
    void turn(Seat& s);
    void enter(Seat& s, Play::Target to);
    void watch();
    void panes();                                        // 보기만 하는 창들을 누르거나 닫은 것
    bool shown(const WorldView& v) const;
    void draw(GuiGraphics& g, const WorldView& v);
    void drawMenu(GuiGraphics& g, double mx, double my);
};

}  // namespace mc
