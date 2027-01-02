#pragma once
// 서버 접속 하나: 연결하고, 받은 패킷을 부품들에 나눠 주고, 키로 논다 (ClientPacketListener, Minecraft.tick, Minecraft.handleKeybinds)
#include "addons/addons.h"
#include "chat_screen.h"
#include "chat_signing.h"
#include "dialog_screen.h"
#include "menu_screens.h"
#include "player.h"
#include "server_list.h"
#include "server_ping.h"
#include "session.h"
#include "tutorial.h"
#include "world_view.h"

namespace mc {

class Replay;
class ServerPacks;
struct Captured;
class Play {
public:
    struct Target {
        ServerData server;
        std::string host;
        std::uint16_t port = 25565;
        bool transferred = false, quiet = false, warned = false;  // 다른 서버가 넘겼다. quiet: 그것을 이 서버에 알리지 않는다. warned: 앞 서버에서 이미 채팅 서명 알림을 봤다
        Session::Cookies cookies;
        std::vector<std::pair<std::string, std::string>> properties;  // 주소 뒤에 붙은 것 (ServerAddress::properties)
        std::filesystem::path replay;                    // 서버 대신 이 녹화를 연다 (play_replay.cpp)
        std::optional<ServerTarget> from;                // 넘겨지기 바로 전에 놀던 서버. 스스로 들어왔거나 돌아온 것이면 없다
        std::optional<ServerTarget> other(bool origin) const;  // 처음 고른 서버(origin)나 바로 전에 놀던 서버. 지금 서버와 같거나 없으면 비어 있다
        Target anew(const std::optional<ServerTarget>& at) const;  // 보통 접속으로 다시. at: 여기 대신 갈 곳
        Target moved(const ServerTarget& to, bool played = true) const;  // 다른 서버로 넘겨졌다. 서버의 팩과 강령에 동의한 것은 원래 서버의 것을 이어 쓴다. played: 이 서버의 월드에 있었다
    };
    Play(Shell& shell, Target target);
    ~Play();

    Target target;
    WorldView view;
    std::unique_ptr<Session> session;

    bool joined() const { return view.game.environment.has_value(); }  // 세계의 정보를 받았다. 이제부터 이 화면을 보인다
    bool arrived() const;                                               // 로비에서 넘어가도 된다. 다시 보기는 켠 때까지 다 채운 다음에
    addons::Reel reel;                                                  // 다시 보기의 시계
    Component status() const;                                           // 접속하는 동안 적을 글
    // 접속 중에 물어볼 것(서버 팩, 대화 상자)을 띄울 곳. 들어가기 전에는 로비의 화면, 그 뒤에는 자기 화면
    ScreenStack* stage = nullptr;
    ToastManager* board = nullptr;  // 그동안 보이는 로비의 알림. 들어갔거나 다시 보기면 없고, 알림은 view 의 것에 뜬다

    void receive(double seconds);  // 온 패킷을 이 시간 안에서 처리한다. 하나라도 있었으면 view.stale
    void tick();
    void frame();                  // 프레임마다: 팩과 창
    bool settled() const;          // 월드가 다 보인다
    // 한 창에 접속이 여럿일 때 (tabs.h). 뒤로 가면 그림과 소리 없이 틱과 통신만 이어 간다. words: 그동안 화면들이 쓸 글꼴과 말
    void away(std::shared_ptr<Baked> words);
    void back();
    void idle();                   // 뒤에 있는 동안 frame 대신
    bool resting() const { return behind; }

    std::function<void()> openOptions;   // 일시 정지 화면의 설정
    struct Ending {
        Component title, reason;
        bool asked = false;
        std::optional<ServerTarget> transfer;
        std::string bugReport;
        std::filesystem::path report;
        bool kicked = false, denied = false, quiet = false;  // quiet: 다음 서버에 넘어왔다고 알리지 않는다
        std::unique_ptr<Screen> screen(ScreenHost& host, std::function<void()> back, addons::Reconnect retry = {}) const;
    };
    std::optional<Ending> ending;        // 끝났다. asked: 스스로 나왔다
    int attempt = 0;
    std::optional<ServerTarget> hold;    // 서버가 이리로 보내려 한다. 애드온이 물어 달라고 해서 플레이어의 답을 기다린다
    bool holdStays = false;              // 그 물음에서 Esc 는 여기 남는 것이다
    bool returns = false;                // 다른 서버로 들어가다 취소하면 이 서버로 돌아온다. 애드온이 부탁했을 때만
    std::optional<Target> onward;        // 나간 다음 들어갈 곳
    bool depart(bool origin);            // 나가서 처음 고른 서버(origin)나 바로 전에 놀던 서버로 간다. 그런 곳이 없으면 거짓이고 그대로 있다
    addons::Reconnect finish();
    void leave() { onward.reset(), ending = Ending{{}, {}, true, {}}; }
    void pause();
    std::vector<std::shared_ptr<Pack>> serverPacks() const;

private:
    // 다시 보기 (play_replay.cpp). 이 접속이 그것이면 Game::replaying 이다
    std::unique_ptr<Replay> replay;
    std::future<std::unique_ptr<Replay>> opening;   // 뒤에서 여는 중
    void watch();                                   // receive 대신: 녹화의 시계만큼 돌린다
    void watchTick();                               // tick 대신: 화면과 애드온만
    bool roll(double until);                        // 녹화의 이때(ms)까지. 시간이 모자라면 거짓
    void feed(const Captured& c);
    void step(bool loaded);                         // 녹화의 한 틱
    void dress(const Captured& c);
    void stand();
    void act(Reader r);                             // 휘두르고 캐고 낸 소리
    void clear();
    void rewind();
    void wearPacks();
    void missing(const std::string& hash);
    ServerPacks& stock() const;
    void moveTo(ServerTarget to, bool quiet = false);
    void askTransfer();
    bool finished = false, behind = false;
    class Packs;
    std::future<std::pair<bool, bool>> allowing;  // 계정의 설정: 글을 거른다, 채팅해도 된다
    std::future<std::pair<std::unique_ptr<Connection>, ServerAddress>> dialing;  // 연결과, 첫 인사에 적을 주소
    std::unique_ptr<Connection> net;
    std::unique_ptr<addons::Link> extensions;     // 켠 애드온들과 이 접속
    std::unique_ptr<Packs> packs;
    PlayerControl control;
    ChatSession chat;
    std::unique_ptr<signing::Chat> secure;  // 받은 말의 서명을 보고, 보낼 말에 서명한다
    std::future<std::optional<signing::ProfileKeyPair>> certificate;  // 정품 계정의 채팅 열쇠. 메모리에만 둔다
    int chatTick = 0;
    std::shared_ptr<signing::ProfileKeys> profileKeys;
    std::optional<signing::ProfileKeyPair> currentKey;
    void updateKey(bool login);
    signing::Time chatTime() const;
    menus::MenuSession menus;
    Tutorial tutorial{view.ui.host, view.toasts, menus, view.shell.save};
    std::shared_ptr<DialogOptions> dialogs;
    std::shared_ptr<menus::Terrain> loading;
    std::unique_ptr<Screen> preservedChat;
    int registries = -1;
    bool ticking = false, immediateRespawn = false, hardcore = false, chunkCame = false;
    std::int64_t unfocused = 0;
    std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
    const Screen* sleeping = nullptr;
    double wheelX = 0, wheelY = 0, zoomTo = 4, baseZoom = 1;
    struct SmoothTurn {
        double target = 0, remaining = 0, last = 0;
        double step(double delta, double time);
    } turnX, turnY;
    std::chrono::steady_clock::time_point lastTurn = std::chrono::steady_clock::now();

    void wire();
    void packet(State state, const Packet& p);
    void show(State state, const Packet& p);       // 화면을 여닫는 패킷
    void waitForWorld(menus::LoadReason reason);
    void keybinds(InteractionInput& in);
    void openChat(const std::string& text, bool inBed = false);
    void spectate(const Entity* e);                // 그 엔티티의 눈에 맞는 후처리
    std::string spectated;
    bool spectating = true;
    void wheel(float x, float y);
    std::unique_ptr<Screen> instead();             // 화면을 닫았을 때 대신 뜰 것
    void fail(const std::exception& e);
    void packetError(const std::exception& e);
    void report(const std::exception& e);          // storeDisconnectionReport
};

}  // namespace mc
