#pragma once
#include <set>

// 게임 위에 뜨는 화면(가방, 채팅, 메뉴)이 갖추는 것과, 화면이 바깥에 시키는 일. 바닐라 Screen, GuiEventListener, client.input
#include "addons/addon_api.h"
#include "gui.h"
#include "interaction.h"
#include "options.h"
#include "version.h"

namespace mc {

// 키와 단추에 함께 눌려 있던 것 (SDL_Keymod)
struct InputMods {
    int bits = 0;
    bool shift() const { return bits & 3; }
    bool control() const { return bits & 192; }
    bool alt() const { return bits & 768; }
};
struct KeyPress { int key = 0; int code = 0; InputMods mods; bool repeat = false; };  // key: SDL_Scancode (자리), code: SDL_Keycode (글자. 단축키는 이것으로 본다)
struct MousePress { double x = 0, y = 0; int button = 0; InputMods mods; bool twice = false; };  // GUI 좌표. button: SDL (1 왼쪽, 2 가운데, 3 오른쪽)
enum class InputType { Mouse, Arrow, Tab, Selection };  // 마지막으로 화면을 다룬 것. Selection 은 26.4 부터
inline std::optional<InputType> inputType(const KeyPress& e, bool captured) {  // 이 키를 누르면 무엇으로 바뀌나 (KeyboardHandler.keyPress). captured: Screen::inputCaptured
    if (e.key == 43) return InputType::Tab;
    if (captured || e.repeat) return {};
    if (e.key == 40 || e.key == 44 || e.key == 88) return InputType::Selection;
    if (e.key >= 79 && e.key <= 82) return InputType::Arrow;
    return {};
}
struct Preedit { std::string text; int caret = 0, selected = 0; };                                // 한글처럼 조합 중인 글자. caret, selected 는 코드 포인트

class Screen;
class Widget;
namespace containers { struct Hooks; }
class Recording;

// 화면이 바깥에 시키는 일. 프로그램이 채운다
struct ScreenHost {
    Game& game;
    Interaction& play;  // 가방(inventory)도 여기 있다
    Options& options;
    const Resources* resources = nullptr;  // 팩이 바뀌면 달라진다
    Font* font = nullptr;
    const Language* language = nullptr;
    std::function<void(int packet, const Writer& body)> send;                      // play 단계의 보내는 패킷
    std::function<void(GuiGraphics&)> panorama;      // 월드 밖의 배경 (흐리기 전). 끊긴 화면처럼 로비의 것이 아닌 화면도 쓴다
    std::function<void(std::unique_ptr<Screen>)> open;                              // 화면을 바꾼다. nullptr 이면 닫는다. 부른 화면은 지금 부른 함수가 끝난 뒤에 사라진다
    std::function<Screen*()> now;                                                   // 지금 떠 있는 화면. 없으면 nullptr
    std::function<void(int key, bool down)> spare;                                  // 칸이 있는 화면에서 글을 받지 않는 동안의 키. 0 은 모두 뗌
    std::function<void(double dx, double dy)> turn;                                 // 마우스를 이만큼 움직인 것처럼 시선을 돌린다 (PlayerControl::turn). 접속한 동안에만 있다
    std::function<bool(std::string_view text)> say;                                 // 채팅창에 적어 보낸 것과 같다 (ChatSession::submit). 기록에는 남기지 않는다. 접속한 동안에만 있다
    std::function<void(const std::string& text)> chat;                              // 이 글을 미리 적은 채팅창을 연다. 접속한 동안에만 있다
    std::function<void(const std::string& id, float volume, float pitch)> sound;    // 화면에서 나는 소리 (SimpleSoundInstance.forUI)
    std::function<std::string()> clipboard;
    std::function<void(const std::string&)> copy;
    std::function<void(const std::string& url)> browse;                             // 묻지 않고 연다
    std::function<void(const std::string& url)> link;                               // 글자 속 주소를 눌렀을 때: 설정에 따라 물어보고 연다 (menu_screens.h)
    std::function<void(const Nbt& dialog)> dialog;                                  // 서버가 만든 대화 상자를 연다. 이름이거나 내용째 (dialog_screen.h)
    std::function<std::int64_t()> millis;                                           // Util.getMillis
    std::function<void()> disconnect;                                               // 서버에서 나간다
    std::string address;                                                            // 이어진 서버의 주소 (플레이어가 적은 대로). 로비에서는 비어 있다
    std::function<void(std::string_view)> soundSetting;
    std::optional<Bytes> sentInformation;                                           // 이 접속에서 마지막으로 알린 CLIENT_INFORMATION (ClientPacketListener.remoteClientInformation)
    std::set<std::string> files;                                                    // 이 클라이언트가 만든 파일. 글을 눌러 여는 것(open_file)은 이것만 된다. 서버가 보낸 글이 남의 파일을 열게 두지 않는다
    std::function<void(GuiGraphics&)> subtitles;
    std::shared_ptr<containers::Hooks> containerHooks;
    std::shared_ptr<void> levelOptions;  // world_options.cpp 의 것
    std::shared_ptr<Recording> recording;  // 이 접속을 적는 중이면 (replay.arm). 아니면 비어 있다
    std::optional<Preedit> lastPreedit;  // 입력란을 옮겨도 한글 조합은 이어진다
    InputType input = InputType::Mouse;  // Minecraft.lastInputType
    std::string serverName;
    std::map<std::string, std::function<void()>, std::less<>> clientCommands;
    std::map<std::string, addons::Command, std::less<>> extraCommands;
    unsigned commandRevision = 0;
    bool escaped = false;
    std::function<void()> saveControls;
    std::function<bool(int)> playerDown;
    bool localCommand(std::string_view command) const {
        if (clientCommands.empty()) return false;
        const auto it = clientCommands.find(command.substr(0, command.find_first_of(" \t")));
        if (it == clientCommands.end()) return false;
        it->second();
        return true;
    }
    bool byKeys() const { return input != InputType::Mouse; }
    void transparentBackground(GuiGraphics& g) const {
        g.fillGradient(0, 0, g.width(), g.height(), 0xc0101010, 0xd0101010);
        if (subtitles) subtitles(g);
    }
};

class Screen {
public:
    explicit Screen(ScreenHost& host) : host(host) {}
    static inline std::uint64_t made = 0;
    const std::uint64_t serial = ++made;  // 같은 화면인지는 이것으로 가린다. 새 화면이 방금 지운 화면의 주소에 놓이기도 해서 주소로는 모른다
    virtual ~Screen() = default;
    Screen(const Screen&) = delete;

    virtual void layout(int w, int h) { width = w, height = h; }  // 열릴 때와 창 크기나 GUI 배율이 바뀔 때 (Screen.init, resize)
    virtual int scale(int, int) const { return 0; }                                              // 창의 크기(픽셀)를 받아 이 화면만의 배율을 준다. 0 이면 설정대로
    virtual void tick() {}                                                                       // Game::tick 다음에
    virtual void draw(GuiGraphics& g, int mouseX, int mouseY, float partial) = 0;                // 어두운 배경까지 스스로 그린다
    virtual void closed() {}                                                                     // 다른 화면으로 바뀌거나 닫힐 때 (Screen.removed)
    virtual bool inGameUi() const { return false; }
    virtual bool showsActiveEffects() const { return false; }
    virtual addons::Panel panel() const { return {}; }
    virtual void refused() {}
    virtual bool choosingKey() const { return false; }
    virtual bool guestScreen() const { return false; }
    virtual int hoveredSlot() const { return -1; }
    virtual std::optional<GuiRect> slotBox(int) const { return {}; }
    virtual int playerSlot(int) const { return -1; }
    virtual bool pauseMenu() const { return false; }
    bool opensGuests() const { const char* name = panel().name; return pauseMenu() || (name && std::string_view(name) == "title"); }  // 애드온이 여기 붙인 단추로 제 화면을 열 수 있다
    virtual bool allowGlobalShortcut() const { return true; }
    virtual bool inputCaptured() const { return false; }                                         // 글자 칸이 키를 받는 중이다 (isInputCaptured)
    virtual void initialFocus() {}                                                               // 키보드로 열었으면 layout 다음에 부른다 (setInitialFocus)
    enum class Portal { Close, Keep, Container };
    virtual Portal inPortal() const { return Portal::Close; }                                    // 네더 차원문 안에서 닫힌다, 남는다, 서버에 알리고 닫힌다 (isAllowedInPortal)
    virtual const Component* screenTitle() const { return nullptr; }                             // 화면의 제목만. 입력 중인 글은 내주지 않는다
    virtual bool hearsKeys() const { return slotItem(0) != nullptr; }  // 떠 있는 동안에도 애드온의 키가 눌린다. 글자를 치는 동안은 아니다
    bool ownKeys() const { return hearsKeys() && !slotItem(0); }  // 애드온이 그렇게 연 제 화면. 걷는 키도 읽는다
    virtual bool tellsKey(const KeyPress&) const { return !textArea(); }  // 이 키를 애드온에 알려도 되나. 글자 칸에 치는 것은 안 된다
    virtual const ItemStack* slotItem(int) const { return nullptr; }                            // 칸이 없으면 nullptr
    // 애드온이 보고 고치는 위젯 (Screens.getWidgets). 화면이 스스로 그리는 것은 들지 않는다
    virtual std::vector<Widget*> widgets() { return {}; }
    virtual void place(Widget&, const GuiRect& to);                                              // 옮긴다. 두루마리 안의 줄이면 굴려도 그 자리에서 움직인다
    virtual std::optional<GuiRect> clip(const Widget&) const { return {}; }                      // 두루마리 안의 줄이면 그것이 보이는 테두리
    virtual bool room(Widget&, int /*pixels*/) { return false; }                                 // 두루마리에서 이 줄부터 아래를 내려 빈자리를 만든다
    unsigned rebuilt = 0;                                                                        // 위젯을 새로 만들 때마다 커진다
    virtual bool slot(int /*index*/, int /*button*/, bool /*shift*/) { return false; }          // 그 칸의 한가운데를 마우스로 눌렀다 뗀 것과 같다. button: SDL (1 왼쪽, 3 오른쪽). 누를 수 없었으면 거짓

    // 참이면 이 화면이 처리했다
    virtual void moved(double, double) {}
    virtual bool pressed(const MousePress&) { return false; }
    virtual bool released(const MousePress&) { return false; }
    virtual bool dragged(const MousePress&, double, double) { return false; }  // 누른 채 움직인 거리
    virtual bool scrolled(double, double, double, double) { return false; }     // x, y, 가로 휠, 세로 휠
    virtual bool key(const KeyPress&) { return false; }                         // Esc 도 화면이 처리한다
    virtual bool keyUp(const KeyPress&) { return false; }
    virtual void filesDropped(const std::vector<std::string>&) {}                    // 창에 끌어다 놓은 파일들
    virtual bool typed(std::uint32_t) { return false; }                         // 입력이 끝난 글자 (코드 포인트)
    virtual void preedit(const std::optional<Preedit>&) {}                      // 조합이 끝나거나 취소되면 빈 값
    virtual std::optional<GuiRect> textArea() const { return std::nullopt; }    // 글자를 받는 중이면 그 칸 (한글 입력기의 창이 붙을 곳). 없으면 글자 입력을 끈다

    int width = 0, height = 0;

protected:
    ScreenHost& host;
};

}  // namespace mc
