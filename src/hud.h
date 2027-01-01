#pragma once
// 네트워크·창과 독립된 HUD 입력. 시간은 일시정지하지 않는 단조 시계(ms), partial 은 게임 틱의 소수부.
#include "gui.h"
#include "addons/chat_guest.h"

#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <set>

namespace mc {

struct Options;

struct HudParts {
    enum Id { Hotbar, Offhand, Health, Armor, Food, Air, Mount, Experience, Level, Jump, Locator, HeldItem,
              Crosshair, Effects, Bosses, Scoreboard, Chat, Title, Actionbar, TabList, Subtitles, Vignette, Scope,
              Equipment, Frozen, Portal, Nausea, Sleep, Attack, Spectator, SpectatorLabel, Everything, Count };
    // 애드온이 그리는 것의 번호 (ChatGuest::part). 요소를 대신하는 것은 그 요소의 번호이고, 바로 앞과 바로 뒤에 그리는 것, 하트 위에 쌓은 줄이 그다음이다
    static constexpr int Before = Count, After = 2 * Count, Rows = 3 * Count;
    struct Entry {
        int dx = 0, dy = 0;
        float scale = 1, opacity = 1;
        bool hidden = false, show = false;
        ChatGuest* replacement = nullptr;
        std::vector<ChatGuest*> before, after;
        GuiRect box{};
        bool drawn = false;
    };
    struct Row { ChatGuest* guest; int id, height; };
    std::array<Entry, Count> entries{};
    std::vector<Row> rows[2];  // 하트 쪽과 허기 쪽. 아래에서부터
    int lift = 0;              // 그 줄들이 높이 쌓여 든 아이템의 이름과 액션바가 비켜선 만큼
    void begin(unsigned parts);
    bool taken(Id id) const {  // 감췄거나 대신 그린다. 통째로 그런 것도
        const auto off = [](const Entry& e) { return e.hidden || e.replacement; };
        return off(entries[id]) || off(entries[Everything]);
    }
};

struct HudInput {
    enum class Attack { Off, Crosshair, Hotbar };
    struct Slot {
        ItemStack stack;
        ItemContext context;
        float pop = 0, cooldown = 0;  // 칸 튀어오르는 틱, partial 을 반영한 사용 대기 비율
    };
    struct Effect {
        std::string id;
        int duration = 0, color = 0;
        bool beneficial = false, ambient = false, showIcon = true;
    };
    static Effect effect(const std::string& id, int duration, bool ambient = false, bool showIcon = true);
    struct Boss {
        Component name;
        float progress = 1;
        std::string color = "pink";
        int notches = 0;  // 0, 6, 10, 12, 20
        std::optional<float> previous;
        std::int64_t changedAt = 0;
        float value(std::int64_t now) const;
        void update(float next, std::int64_t now);
    };
    struct Waypoint {
        double yaw = 0, distanceSq = 0;  // 카메라 상대 각도, 거리 제곱
        int pitch = 0;                   // 위 1, 아래 -1
        std::string style = "minecraft:default";
        std::optional<std::uint32_t> color;
        int idHash = 0;                  // 식별자(UUID 나 이름)의 자바 hashCode
        bool camera = false;
    };
    struct Score {
        std::string owner, team;
        int value = 0;
        std::optional<Component> name, formatted;  // 팀 붙이기 전의 표시 이름, 서버의 numberFormat 을 풀어 놓은 값
    };
    struct Sidebar {
        Component title;
        std::vector<Score> scores;
    };
    struct Team {
        std::string name;
        Component display, prefix, suffix;
        std::optional<std::uint32_t> color;
        int icon = 0;  // 관전 메뉴의 무작위 대표 선수 번호
    };
    struct Player {
        std::string name, team;
        Uuid uuid{};
        int order = 0, ping = 0;
        bool spectator = false, hat = true, flip = false, listed = true;
        std::optional<Component> display, formatted;
        std::optional<int> score;
    };
    enum class Objective { None, Number, Hearts };
    struct Tag {
        std::uint32_t color = 0xd0d0d0;
        bool modified = false;
        std::optional<Component> tooltip;
    };
    struct ChatOptions {
        bool focused = false, colors = true, restricted = false;
        double width = 1, scale = 1, spacing = 0, height = 70.0 / 160.0, focusedHeight = 1;
        float opacity = 1;
        int queued = 0, mouseX = -1, mouseY = -1;
    };
    using Position = std::array<double, 3>;

    std::int64_t millis = 0;
    float partial = 0, deltaTicks = 1;
    // 그린 것이 이 시각(millis)까지 그대로다. 그리는 동안 프레임마다 달라지는 값을 쓴 곳이 줄인다. 틱이나 패킷이 바꾸는 것은 부르는 쪽이 안다
    mutable std::int64_t until = 0;
    void lasts(std::int64_t t) const { if (t < until) until = t; }
    void moving() const { until = 0; }
    bool hidden = false, loading = false, inGameScreen = false, cameraPlayer = true;
    bool spectator = false, survival = true, hardcore = false, firstPerson = true;
    bool vignette = true, scoping = false, debugCrosshair = false, spectatorInteractable = false;
    float brightness = 0, borderWarning = 0, frozen = 0, portalOld = 0, portal = 0, nausea = 0, screenEffectScale = 1;
    std::vector<std::pair<std::string, ItemStack>> equipment;  // EquipmentSlot 순서, 머리는 "head"
    const Sprite* portalSprite = nullptr;  // 네더 차원문 블록 모델의 입자
    int sleepTimer = 0;
    Attack attack = Attack::Crosshair;
    float strength = 1, attackDelay = 0;
    bool livingTargetInRange = false;
    bool leftHanded = false;
    int selected = 0;
    std::array<Slot, 9> hotbar;
    Slot offhand;
    std::optional<Component> hoverName;  // 아이템 자체에서 이름을 계산해야 하는 경우(물약 등)
    double notificationTime = 1;
    bool backgroundForChatOnly = true;
    float backgroundOpacity = 0.5f;

    float health = 20, maxHealth = 20, absorption = 0, saturation = 5;
    int armor = 0, food = 20, air = 300, maxAir = 300, damageCooldown = 0;
    bool underwater = false, effectsOnScreen = false;
    std::vector<Effect> effects;
    float mountHealth = 0, mountMaxHealth = 0;
    bool jumpable = false;
    int jumpCooldown = 0;
    float jump = 0, experience = 0;
    int level = 0, ticksSinceExperience = 100;
    bool needsExperience = true;
    std::vector<Waypoint> waypoints;
    std::vector<Boss> bosses;
    std::optional<Sidebar> sidebar;  // 팀별 표시 칸이 있으면 그 점수판
    bool tab = false, onlineMode = false;
    Objective objective = Objective::None;
    std::optional<Component> header, footer;
    std::vector<Team> teams;
    std::vector<Player> players;
    std::function<void(GuiGraphics&, const Player&, int x, int y, int size, std::uint32_t color)> head;
    std::array<const StyledText*, 9> hotbarKeys{};
    ChatOptions chat;
    bool showSubtitles = false;
    Position listener{}, forward{0, 0, -1}, right{1, 0, 0};
    std::uint32_t background(float fallback) const;
};

class Hud {
public:
    std::function<void(int)> popBubble;
    enum Part : unsigned {
        Camera = 1, Crosshair = 2, Hotbar = 4, Health = 8, Bars = 16, Effects = 32, Boss = 64, Sleep = 128,
        Sidebar = 256, Action = 512, Titles = 1024, Chat = 2048, Tab = 4096, Subtitles = 8192, All = 16383
    };
    void tick(const HudInput& in);
#if MC >= 260400
    void tickHealth(const HudInput& in);  // tickPlayerHealth
#endif
    void draw(GuiGraphics& g, const HudInput& in, unsigned parts = All);
    int guiTicks() const { return ticks; }
    void setTitle(Component text);
    void setSubtitle(Component text);
    void setTimes(int fadeIn, int stay, int fadeOut);
    void clearTitles();
    void setOverlayMessage(Component text, bool animate = false);
    enum class ChatSource { Client, Server, Player };
    struct ChatLine {
        Component text;
        std::uint64_t serial;
        std::string kind, sender;
        std::optional<Uuid> uuid;
        ChatShade shades = {};
    };
    static std::uint64_t chatSerial();
    const ChatLine* chatLine(std::uint64_t serial) const;
    std::uint64_t serialAt(int row);
    bool editChat(std::uint64_t serial, std::optional<Component> text);
    bool shadeChat(std::uint64_t serial, const void* who, std::optional<float> opacity);
    void addChat(Component text, std::optional<HudInput::Tag> tag = {}, std::uint64_t id = 0, ChatSource source = ChatSource::Client, const ChatInfo* info = nullptr);
    void overlayChat(Component text);
    bool chatPoint(float& x, float& y) const;
    std::unique_ptr<HudParts> custom;
    bool drawing = false, outdated = false;  // 그리는 동안에는 custom 을 고치지 않는다. 그사이 애드온이 바꾼 것은 다음 프레임에 (Running::updateHud)
    void chatVisibility(int visibility);
    int chatLimit = 100;  // 두는 말의 수이자 보이는 줄의 수
    bool logged = true;   // 온 말을 로그에도 적는다. 다시 보기에서는 적지 않는다
    const Language* language = nullptr;                         // 채팅을 로그에 적을 때. 장면이 없는 동안은 nullptr
    std::vector<std::unique_ptr<ChatGuest>> guests;             // 채팅에 붙는 애드온들. 없으면 빈 것
    void hoverChat(GuiGraphics& g, int row, int x, int y);      // 채팅창에서 맨 아래에서 row 번째 줄을 가리킬 때
    bool pressChat(const MousePress& e, int row);               // 채팅창에서 눌렀다. 붙은 것이 가져갔으면 참
    void relayChat();                                           // 모든 말을 처음부터 다시 줄로 나눈다
    void replaceChat(std::uint64_t id, Component text, std::optional<HudInput::Tag> tag);  // 지워진 말을 그 자리에서 바꾼다
    void prepareChat(GuiGraphics& g, const HudInput& in);
    void scrollChat(int lines);
    void resetChatScroll();
    // 애드온의 스크롤 (chat.scroll). 줄의 수이고 소수도 된다: 모자란 만큼 내려 그리고 넘친 줄은 자른다
    // page: 열린 채팅의 한 쪽에 드는 줄의 수 (ChatScreen::page)
    void placeChat(double rows, int page);
    bool revealChat(std::uint64_t serial, int page);   // 이 말이 다 보이게. 이미 보이면 그대로. 보일 수 없으면 거짓
    std::pair<double, int> chatPlace(int page) const { const int most = std::max(0, chatCount - page); return {std::min(chatScroll + double(chatSlide), double(most)), most}; }  // 지금과 가장 위
    float chatShift(int height, float scale) const { return chatSlide > 0 ? std::round(chatSlide * float(height) * scale * chatDots) / (scale * chatDots) : 0; }  // 글줄이 내려간 만큼. 화면의 점에 맞춘다
    struct ChatRow { std::uint64_t serial; int part; const StyledText* text; };  // 보이는 줄 하나: 어느 말의 몇째 줄인가
    std::vector<ChatRow> chatRows(int most) const;     // 보이는 줄. 맨 아래부터. 글이 아닌 줄(링크 미리보기의 자리)이면 text 가 없다
    const StyledText* chatPart(std::uint64_t serial, int part) const;
    bool chatSpot(float& x, float& y, float& scale) const;  // chatPoint 의 반대: 채팅의 자리가 화면의 어디인가
    void clearChat();
    const StyledText* visibleChatLine(int row) const;  // 채팅창을 열었을 때 맨 아래에서 row 번째 줄
    void onSound(Component text, HudInput::Position position, float range, bool looping, std::int64_t millis);
    void loadWaypoints(const Resources& resources);
    bool spectatorActive() const { return menu != Closed; }
    std::optional<Uuid> selectSpectator(const HudInput& in, int slot = -1);  // -1 은 동작 키, 반환값은 이동할 선수
    void scrollSpectator(const HudInput& in, int wheel);

private:
    enum Portion { Whole, First, Last, Middle };  // 다른 요소를 사이에 두고 나눠 그리는 것이 있다 (단축 바의 바탕과 아이템). 앞에 그리는 것은 First 에, 뒤에 그리는 것은 Last 에 붙고 Middle 에는 붙지 않는다
    struct Layer {  // 요소 하나를 그리는 동안. 거짓이면 그리지 않는다. 끝나면 옮긴 것을 되돌리고 바로 뒤에 붙은 것을 그린다
        GuiGraphics* g = nullptr;  // 애드온이 끼어든 것이 없으면 비어 있다
        const HudInput* in = nullptr;
        const HudParts::Entry* part = nullptr;
        int id = 0;
        bool draw = true, moved = false, faded = false, last = false;
        Layer() = default;
        Layer(Layer&& o) noexcept : g(std::exchange(o.g, nullptr)), in(o.in), part(o.part), id(o.id), draw(o.draw), moved(o.moved), faded(o.faded), last(o.last) {}
        explicit operator bool() const { return draw; }
        ~Layer() noexcept(false) { if (g) close(); }
        void close();
    };
    Layer layer(GuiGraphics& g, const HudInput& in, HudParts::Id id, GuiRect box, Portion portion = Whole);
    void rows(GuiGraphics& g, const HudInput& in);
    bool shown(HudParts::Id id) const { return custom && custom->entries[id].show && !custom->entries[id].hidden; }
    bool filter(Component& text, const ChatInfo& info, ChatEdit& edit, std::optional<HudInput::Tag>* tag = nullptr);
    void crosshair(GuiGraphics& g, const HudInput& in);
    void hotbar(GuiGraphics& g, const HudInput& in);
    void effects(GuiGraphics& g, const HudInput& in);
    void bosses(GuiGraphics& g, const HudInput& in);
    int ticks = 0, titleTime = 0, fadeIn = 10, stay = 70, fadeOut = 20, actionTime = 0;
    std::optional<Component> title, subtitle, action;
    bool animateAction = false;
    int highlight = 0;
    std::string held;
    Component heldName, heldDisplay;
    float vignette = 1, scope = 0;
    int lastHealth = 0, displayHealth = 0, blinkUntil = 0;
    int lastBubble = 0;
    std::int64_t healthTime = 0;
    struct WayStyle {
        int nearDistance = 128, farDistance = 332;
        std::vector<std::string> sprites;
    };
    std::map<std::string, WayStyle> styles;
    struct TabHealth { int last, displayed, update = 0, until = 0; };
    std::map<Uuid, TabHealth> tabHearts;
    struct Message : ChatLine {
        std::optional<HudInput::Tag> tag;
        int tick;
        std::vector<StyledText> lines;
        std::uint64_t id = 0;
        ChatSource source;
        bool secure, stale = false, dead = false;  // 서명된 말 · 애드온이 고쳤다 · 지웠다. 화면에는 다음에 줄을 나눌 때 옮긴다 (그리는 도중에도 고친다)
        std::vector<std::shared_ptr<ChatGuest::Note>> notes;  // 붙은 애드온마다 이 말에 딸려 둔 것 (guests 의 차례). 붙은 것이 없으면 비어 있다
        int tail = 0, host = 0;                  // 줄의 끝에 비워 둔 줄의 수와 그 줄의 주인 (guests 의 차례)
        bool laid = false;                       // 줄로 나눈 적이 있다
    };
    Message* messageAt(int row, bool* tail = nullptr);
    std::deque<Message> messages;
    bool chatEdited = false;
    std::size_t chatReady = 0;  // 앞에서부터 이만큼은 줄로 나누어 세었다. 새로 온 말만 나눈다
    int chatLines = 0;
    int chatScroll = 0, chatWidth = 0, chatCount = 0, visibility = 0;
    float chatSlide = 0, chatDots = 1;  // 줄의 소수 · 지난번에 그린 GUI 배율
    bool chatChanged = false, chatColors = true;
    const Font* chatFont = nullptr;
    const Language* chatLanguage = nullptr;
    struct Sound {
        struct Played { HudInput::Position position; std::int64_t time; };
        Component text;
        float range;
        bool looping;
        std::vector<Played> positions;
    };
    std::vector<Sound> sounds;
    enum Menu { Closed, Root, Players, Teams, TeamPlayers } menu = Closed;
    struct MenuItem {
        enum Kind { Empty, ToPlayers, ToTeams, Player, Team, Previous, Next, Close } kind = Empty;
        Component name;
        const HudInput::Player* player = nullptr;
        const HudInput::Team* team = nullptr;
        bool enabled = true;
    };
    int menuSlot = -1, menuPage = 0;
    std::int64_t menuTime = 0;
    std::string menuTeam;
    std::vector<HudInput::Player> menuPeople;  // 고르는 목록을 열 때의 사람들. 누가 나가도 자리가 밀리지 않는다 (TeleportToPlayerMenuCategory)
    std::array<MenuItem, 9> menuItems(const HudInput& in) const;

    static bool same(const Component& a, const Component& b);
    static void backdrop(GuiGraphics& g, const HudInput& in, const Component& text, int x, int y, int width, std::uint32_t color);
    void camera(GuiGraphics& g, const HudInput& in);
    void health(GuiGraphics& g, const HudInput& in);
    void bars(GuiGraphics& g, const HudInput& in);
    void titles(GuiGraphics& g, const HudInput& in, unsigned parts);
    void sidebar(GuiGraphics& g, const HudInput& in);
    void tabList(GuiGraphics& g, const HudInput& in);
    void tabScore(GuiGraphics& g, const HudInput::Player& player, int x, int y, int width);
    void spectatorMenu(GuiGraphics& g, const HudInput& in, bool label);
    void chat(GuiGraphics& g, const HudInput& in);
    void subtitles(GuiGraphics& g, const HudInput& in);
};

}  // namespace mc
