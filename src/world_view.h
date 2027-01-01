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
    gpu::TexturePtr shown;                      // 지난번에 그린 화면. 세션이 뒤로 갈 때 한 장 남긴다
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
        void hook(ScreenHost& ui);     // 화면 속 그림을 이 장면이 그린다
        void wake(WorldView& v);       // 재웠던 것을 깨운다: 내 손과 입자와 이어지던 효과는 새로 지은 장면처럼 처음부터
    };
    std::unique_ptr<Scene> scene;
    // 뒤로 간 장면. 그래픽 메모리가 넉넉하면 잠깐 재워 두었다가, 곧 돌아오고 그사이에 달라진 것이 없으면 새로 짓지 않고 깨운다 (이슈 40)
    // 재우는 동안에는 틱도 소리도 패킷도 받지 않는다: 창을 내려 그리지 않는 동안과 같다. 바뀐 구역은 World 가 적어 두므로 깨면 그것만 다시 만든다
    std::unique_ptr<Scene> asleep;
    static constexpr int kSleep = 30000;
    void doze(WorldView*& last);  // 프레임마다: 오래됐거나 메모리가 모자라면 버린다. last: 지금까지 본 것 가운데 가장 늦게 잠든 것. 나머지는 버린다
    void forget();
    // 뒤에 있는 동안의 소리와 그림. 둘 다 시킬 때만 있고, 앞으로 나오면 Scene 이 대신한다
    struct Quiet {  // 서버가 보낸 소리만 낸다
        std::string device;  // 지금 소리를 내는 장치 (chosenDevice)
        SoundEngine sound;
        SoundFeed sounds;
        Quiet(const Resources& packs, std::string chosen, const SoundDevice& to, const Game& game) : device(std::move(chosen)), sound(SoundBank(packs), to), sounds(game, sound) {}
    };
    std::unique_ptr<Quiet> quiet;
    double loudness = 0;      // 뒤에 있을 때의 크기. 0 이면 엔진도 없다
    void hum(double volume);
    struct Peek {  // 세계만 작게 그린다: 입자, HUD, 쉐이더팩, 후처리가 없다
        Options options;      // 내 설정에서 시야만 줄인 것
        Renderer renderer;
        const int registries;
        gpu::TexturePtr color, depth, picture;  // picture: 다 그린 것을 화면에 쓸 수 있게 옮긴 것
        bool ready = false;   // 처음 보이는 땅이 다 만들어졌다
        int ticks = 0;        // 지난번에 그린 뒤로 지난 틱
        explicit Peek(WorldView& v);
    };
    std::unique_ptr<Peek> peeking;
    void peek(int width, int height, int distance, double seconds, bool withHud = false);  // 한 장 그린다. 렌더패스 밖에서. withHud: color 에만 바닐라의 HUD 와 채팅을 얹는다
    void unpeek();
    // 다시 보기: 세계는 녹화의 시계로, 화면과 애드온과 놓아 둔 카메라는 이 시계로 늘 초당 20틱으로 돈다
    struct Reel {
        Sight::Timing steady;
        float partial = 1, passed = 0;  // 세계의 부분 틱 · 지난번에 그린 뒤로 세계에서 흐른 틱
        bool seen = false;              // 이 세계를 한 번이라도 그렸다
        bool veiled = false;            // 등록부가 바뀌었는데 장면은 아직 옛것이다. 세계를 그리지 않는다
    };
    std::unique_ptr<Reel> reel;
    Sight::Timing& timing() { return reel ? reel->steady : game.sight.timing; }
    Sight::Timing::Result frameTime();
    // 영상 한 장 (film.h). 화면과 알림은 빼고, hud 가 거짓이면 F1 을 누른 것처럼 세계만
    void tape(bool on);  // 소리를 장치 대신 영상으로 (SoundEngine::render)
    void film(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds, bool hud);
    // 그동안 창에는 방금 적은 장을 깔고 그 위에 화면을 그린다
    void monitor(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const gpu::TexturePtr& picture);
    const std::shared_ptr<Baked>& pack() const { return kept ? kept : shell.baked; }  // 이 세계가 쓰는 팩
    std::shared_ptr<const Language> words() const { return {pack(), &pack()->language}; }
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

    enum Half { OfScene = 1, OfHud = 2, OfWorld = OfScene | OfHud, OfScreens = 4 };
    void tick(int halves = OfWorld | OfScreens);  // 화면과 소리. 세계의 틱은 부르는 쪽이 먼저. 다시 보기에서는 반씩 따로 돈다
    // 세계(있으면)와 그 위의 화면을 그린다
    void render(const gpu::TexturePtr& color, const gpu::TexturePtr& depth, const Sight::Timing::Result& time, double seconds);
    bool filming = false;  // film 이 render 를 부르는 동안
    int fit(const gpu::TexturePtr& color);
    bool stale = true;  // HUD 를 다시 만들어야 한다. 틱이나 패킷이 있었다
    bool texturesMoved = false;  // 이번 프레임에 움직이는 그림을 이미 한 틱 보냈다

private:
    struct { int registries = 0, epoch = 0; std::int64_t since = 0, looked = 0; std::string options; } slept;  // looked: 메모리를 마지막으로 본 때
    std::string sleepOptions() const;
    bool roomy(double share) const;  // 쓰는 그래픽 메모리가 허락된 몫의 이만큼 아래다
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
