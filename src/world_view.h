#pragma once
// 세계 하나와, 그것을 보여 주고 들려주는 것과, 그 위에 뜨는 화면. 접속한 서버마다 하나, 로비에도 빈 세계로 하나 (Minecraft 의 게임 쪽 절반)
#include "debug_screen.h"
#include "effects.h"
#include "gui_pictures.h"
#include "hud_feed.h"
#include "loading_overlay.h"
#include "renderer.h"
#include "screen_stack.h"
#include "sound_feed.h"
#include "toasts.h"
#include <future>

namespace mc {

class WorldView;
struct Shell {  // 서버가 바뀌어도 그대로인 것
    Window& window;
    gpu::Device& device;
    const ShaderCompiler& compiler;
    Options& options;
    std::shared_ptr<Pack> jar;                  // 바닐라 클라이언트
    std::vector<std::shared_ptr<Pack>> packs;   // 아래부터: 바닐라, 에셋, 사용자가 켠 팩
    std::filesystem::path home;                 // options.txt, servers.dat, resourcepacks, screenshots 가 있는 폴더
    Account account;
    std::function<std::int64_t()> millis;
    bool silent = false;                        // 대본 시험
    std::function<void()> save, reload;         // 설정을 적는다, 켠 팩을 처음부터 다시 읽는다
    std::shared_ptr<Baked> baked;               // 지난번에 읽은 팩
    std::function<bool()> dropPacks;            // 사용자가 켠 팩을 모두 끄고 설정에 적는다. 켠 것이 없었으면 거짓
    // F3 이 적는 것. 프레임마다 client.cpp 가 채운다
    int frameLimit = 260;                       // 지금 걸린 상한 (FramerateLimitTracker)
    const char* presentMode = "";
    double frameSeconds = 0;
    std::function<void(GuiGraphics&, const WorldView&)> over;  // 화면 맨 위에 더 그릴 것 (탭 줄). 없으면 비어 있다
};

class WorldView {
public:
    explicit WorldView(Shell& shell);
    ~WorldView();
    WorldView(const WorldView&) = delete;

    Shell& shell;
    Game game;
    Interaction play;
    HudFeed hud;
    ScreenStack ui;
    ThirdPerson eyes;
    Maps maps;
    ToastManager toasts;
    DebugScreen debug;                                // F3
    DebugKeys debugKeys;
    std::string brand = "vanilla";                    // 서버의 이름
    std::string clientBrand = Session::brand;
    int received = 0, sent = 0;                       // 오간 패킷의 수
    bool debugKey(const KeyPress& key, bool down);
    void apply(const DebugKeyResult& result);

    // 팩이 바뀌면 통째로 다시 만든다. extra: 서버가 준 팩
    struct Scene {
        const Resources& resources;
        RenderContext& gfx;
        Renderer renderer;
        SoundEngine sound;
        SoundFeed sounds;
        ParticleEngine particles;
        std::unique_ptr<Effects> effects;  // 세계가 있을 때만
        std::unique_ptr<Ambience> music;   // 로비의 음악
        bool confirmAudio = false;         // 장치가 준비되면 확인음을 낸다
        GuiPictures pictures;              // 화면 속 3D 그림과 파노라마
        GuiPictures::Background backdrop;
        FirstPerson* self = nullptr;
        explicit Scene(WorldView& v);  // shell.baked 로
    };
    std::unique_ptr<Scene> scene;
    void load(const std::vector<std::shared_ptr<Pack>>& extra = {}, bool mine = false);  // extra: 서버가 준 팩. mine: 못 읽으면 내 팩부터 끈다. 아니면 서버 팩의 탓으로 보고 던진다
    void build(const std::vector<std::shared_ptr<Pack>>& extra);  // load 의 몸통. 팩이 잘못되면 던진다
    void reload(std::vector<std::shared_ptr<Pack>> extra);  // 노는 중에: 바닐라처럼 로고로 덮고 나서 읽는다
    void whenCovered(std::function<void()> action);
    void unseen() { if (waiting) std::exchange(waiting, nullptr)(); }  // 창이 보이지 않아 그리지 않는다. 그래도 기다리던 팩은 적용한다: 최소화해 둔 사이에 온 팩에 답하지 않으면 서버가 내보내기도 한다
    // 다른 탭이 앞으로 나왔다: 그림, 지형, 소리를 버리고 읽어 둔 팩의 글꼴과 말만 쥔다 (서버가 화면을 열면 그것으로 만든다). load 하면 돌아온다
    void rest(std::shared_ptr<Baked> words);
    bool reloading() const { return bool(waiting); }
    std::string skinOf(const Uuid& id);  // 이 접속자의 스킨 그림 이름. 다 받기 전이면 기본 스킨
    void volumes();  // 설정의 음량을 소리에 옮긴다

    void tick();     // 화면과 소리. 세계의 틱은 부르는 쪽이 먼저
    // 세계(있으면)와 그 위의 화면을 그린다
    void render(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds);
    bool stale = true;  // HUD 를 다시 만들어야 한다. 틱이나 패킷이 있었다
    bool texturesMoved = false;  // 이번 프레임에 움직이는 그림을 이미 한 틱 보냈다

private:
    std::shared_ptr<Baked> kept;
    std::unique_ptr<Font> keptFont;
    std::optional<LoadingOverlay> overlay;
    std::function<void()> waiting;  // 로고가 다 덮일 때까지 서버가 팩을 취소할 수 있다
    std::uint64_t toastsShown = 0;
    const HudInput* deferredSubtitles = nullptr;
    SoundHandle playing = 0;
    DebugScreen::Input looked;
    std::future<std::filesystem::path> dumping;
    void dumpTextures();
    struct Recording;
    std::shared_ptr<Recording> recording;
    void profile(bool start);
    void debugTick();
    int fps = 0, frames = 0;
    std::int64_t counted = 0;
    float sentRate = 0, receivedRate = 0;
    struct { int id = -1; Double3 at{}; double speed = 0; } known;  // Entity.getKnownSpeed
    void inspect(float partial);                      // F3 화면에 넣을 값을 모은다
    void above(GuiGraphics& g, float ticks);          // 화면 위: 로고, 알림, F3
    struct { bool tab = false, hidden = false; std::int64_t until = 0; } last;
};

}  // namespace mc
