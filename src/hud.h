#pragma once
// 네트워크·창과 독립된 HUD 입력. 시간은 일시정지하지 않는 단조 시계(ms), partial 은 게임 틱의 소수부.
#include "gui.h"
#include "link_previews.h"

#include <array>
#include <deque>
#include <map>
#include <set>

namespace mc {

struct Options;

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
    void draw(GuiGraphics& g, const HudInput& in, unsigned parts = All);
    int guiTicks() const { return ticks; }
    void setTitle(Component text);
    void setSubtitle(Component text);
    void setTimes(int fadeIn, int stay, int fadeOut);
    void clearTitles();
    void setOverlayMessage(Component text, bool animate = false);
    enum class ChatSource { Client, Server, Player };
    void addChat(Component text, std::optional<HudInput::Tag> tag = {}, std::uint64_t id = 0, ChatSource source = ChatSource::Client);
    void chatVisibility(int visibility);
    int chatLimit = 100;  // 두는 말의 수이자 보이는 줄의 수
    LinkPreviews previews;
    struct PreviewOptions { int mode = 0, lines = 8, size = 250, x = 75, y = 50, seconds = 30; bool sound = true, autoplay = false; };
    void previewOptions(const PreviewOptions& o);
    void previewOptions(const Options& options);                // 애드온의 설정에서 (addon_previews.cpp)
    bool previewKeys(Options& options);                         // 켜고 끄는 키와 닫는 키. 설정이 바뀌었으면 참
    std::function<void()> chime;                                // 링크가 올라왔을 때의 소리
    void hoverPreview(GuiGraphics& g, int row, int x, int y);   // 채팅창에서 맨 아래에서 row 번째 줄을 가리킬 때
    const LinkPreviews::Link* pictureOn(int row);               // 그 줄이 채팅에 끼워 넣은 그림이면 그 링크
    bool clickPopup(double x, double y, LinkPreviews::Link& open);  // 팝업을 눌렀으면 참. 그림을 눌렀으면 open 을 채운다
    bool dragPopup(double x, double y);                         // 머리줄을 잡은 채 움직인다
    void dropPopup() { grabbed.reset(); }
    bool playVideo(const LinkPreviews::Link& link);             // 유튜브면 팝업에서 재생한다. 한 번에 하나. 재생할 수 없는 것이면 거짓
    struct Video { std::string id; int start, volume; GuiRect box; };  // start: 초
    std::optional<Video> video();                               // 지금 재생할 유튜브 영상과 자리
    void videoOver(bool failed);                                // 끝났거나 못 띄웠다. 썸네일로 돌아간다
    void closePopup();
    void replaceChat(std::uint64_t id, Component text, std::optional<HudInput::Tag> tag);  // 지워진 말을 그 자리에서 바꾼다
    void prepareChat(GuiGraphics& g, const HudInput& in);
    void scrollChat(int lines);
    void resetChatScroll();
    void clearChat();
    const StyledText* visibleChatLine(int row) const;  // 채팅창을 열었을 때 맨 아래에서 row 번째 줄
    void onSound(Component text, HudInput::Position position, float range, bool looping, std::int64_t millis);
    void loadWaypoints(const Resources& resources);
    bool spectatorActive() const { return menu != Closed; }
    std::optional<Uuid> selectSpectator(const HudInput& in, int slot = -1);  // -1 은 동작 키, 반환값은 이동할 선수
    void scrollSpectator(const HudInput& in, int wheel);

private:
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
    struct Message {
        Component text;
        std::optional<HudInput::Tag> tag;
        int tick;
        std::vector<StyledText> lines;
        std::uint64_t id = 0;
        ChatSource source;
        std::optional<LinkPreviews::Link> link;  // 미리 볼 링크. 한 번만 찾는다
        int picture = 0;                         // 그림이 차지하는, 줄의 끝에 덧붙인 빈 줄의 수
        bool popped = false;                     // 알렸거나 알릴 때가 지났다
        std::int64_t arrived = 0, pictured = 0;  // 자리를 둔 때와 그림이 나온 때 (밀리초)
    };
    struct Popup {
        LinkPreviews::Link link;
        int slot = 0;                            // 온 차례. 그만큼 비스듬히 어긋나게 쌓인다
        std::int64_t born = 0, appeared = 0, until = 0;
        bool video = false;                      // 재생 중
        int x = 0, y = 0;                        // 가운데
        std::optional<std::pair<int, int>> moved;  // 끌어 옮긴 가운데
        GuiRect frame, picture, close;           // 마지막으로 그린 자리
        std::u32string title;
        int room = -1;                           // title 을 줄인 너비
    };
    std::vector<Popup> popups;                   // 온 차례대로. 뒤의 것이 위에 그려진다
    int slots = 0;
    std::optional<int> grabbed;                  // 잡고 있는 팝업의 slot
    std::pair<int, int> grip;                    // 잡은 자리에서 가운데까지
    std::set<std::string> unplayable;            // 퍼가기를 막아 둔 영상
    PreviewOptions shown;
    int previewed = 3, videoVolume = 50;         // 키로 끈 것을 다시 켤 때의 방식. 처음에는 팝업
    std::int64_t clock = 0;                      // 마지막으로 그린 때
    const LinkPreviews::Preview* preview(Message& m);
    void announce(Message& m);
    void embed(GuiGraphics& g, const HudInput& in, Message& m, int row, int top, int from, int to, float opacity);
    void add(const LinkPreviews::Link& link);
    Popup* playing();
    void dismiss(Popup& p);
    void drawPopups(GuiGraphics& g, const HudInput& in);
    std::deque<Message> messages;
    std::size_t chatReady = 0;  // 앞에서부터 이만큼은 줄로 나누어 세었다. 새로 온 말만 나눈다
    int chatLines = 0;
    void relayChat() { chatReady = 0, chatLines = 0; }
    int chatScroll = 0, chatWidth = 0, chatCount = 0, visibility = 0;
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
