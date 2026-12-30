#pragma once
// 클라이언트 입자. 팩과 월드가 바뀌면 각각 reload, clear 를 부른다.
#include "atlas.h"
#include "blocks.h"
#include "camera.h"
#include "particle_codec.h"
#include "random.h"

namespace mc {

class World;
class BlockModels;
class ItemModels;

class ParticleEngine {
public:
    enum class Setting { All, Decreased, Minimal };
    enum Layer { Opaque, Translucent, Terrain, TranslucentTerrain, Items, TranslucentItems, LayerCount };
    using Layers = std::array<std::vector<std::uint8_t>, LayerCount>;  // core/particle 28바이트. 짝수 층을 먼저, 홀수 층을 투명 단계에
    using DrawPickup = std::function<void(Double3)>;  // 카메라 기준
    struct Box { Double3 min{}, max{}; };
    struct Firework {
        int shape = 0;
        std::vector<int> colors, fade;
        bool trail = false, twinkle = false;
    };
    struct Entity {
        Double3 pos{}, vel{};
        float width = 0.6f, height = 1.8f, eyeHeight = 1.62f, yaw = 0, pitch = 0;
        std::string type, action;
        int age = 0, color = -1, state = 0, target = -1;
        bool onGround = false, inWater = false, onFire = false, sprinting = false, invisible = false, critical = false, silent = false;
        ItemStack item;
        std::vector<Particle> effects;
        std::vector<Firework> fireworks;
        std::optional<Double3> prev;
        bool ambient=false, inGround=false, baby=false, shaking=false, charged=false;
        bool landed=false, enteredWater=false;
#if MC >= 260400
        float waterTop=0;  // 들어간 물의 윗면
#endif
        float scale=1, shakeAnim=0;
        int gameTime=0;
        float bodyYaw = NAN;
        std::optional<Int3> support;
        std::optional<Double3> head;
        bool passenger=false, raider=false, spectator=false, crouching=false, inLava=false, alive=true;
        int controllingPassenger=-1;
        LegacyRandom* random = nullptr;
    };
    struct BlockTick {
        std::int64_t time=0;
        int age=0, slots=0, target=-1, resonance=-1;  // 모닥불 칸 비트, 전달체 표적, 종이 울린 틱
        bool active=false;
        double range=0;  // 0 이면 생성기 16, 금고 4.5
        std::vector<Int3> frame;
        std::vector<int> nearby;
    };
    struct Secondary { Particle particle; float scale, speed; int weight; };
    struct Explosion { Double3 pos; float radius; int count; std::vector<Secondary> particles; };
    struct Callbacks {
        const Blocks* blocks = nullptr;
        int localPlayer = -1;
        int thunderTick = -1;
        std::function<int(int,int)> worldSurface, rainHeight;
        std::function<int(Int3)> brightness;
        std::function<bool(Int3)> evaporates, creaking, fireflySounds;
        std::function<Particle(Int3)> dripstone;
        std::function<bool(int)> burnable;
        std::function<std::optional<std::vector<int>>(Int3)> vault;  // 금고가 없는 곳과 연결된 사람이 없는 금고를 구별한다
        std::function<int(Int3)> block, light, fluid;  // 유체 0 없음, 1 물, 2 용암, 흐르면 +2
        std::function<int(int)> fluidOf;               // 이미 아는 상태의 유체. 비우면 fluid 로 묻는다
        std::function<float(Int3)> fluidHeight;
        std::function<double(Double3)> surface;
        std::function<bool(Int3)> air, raining;
        std::function<bool(int)> terrain, invisible;
        std::function<bool(Int3,Double3)> gas;
        std::function<int(int,Int3,bool)> tint;
        std::function<std::string(int,std::string)> property;
        std::function<bool(int,std::string)> tag;
        std::function<std::vector<Box>(int,Int3)> shapes, outline;  // 블록 기준 좌표
        std::function<Double3(const Box&,Double3)> collide;  // 있으면 shapes 대신 전체 충돌을 맡긴다
        std::function<std::vector<std::pair<Particle,float>>(Int3)> ambient;
        std::function<const Sprite*(int)> blockSprite;
        std::function<const Sprite*(const ItemStack&,LegacyRandom&)> itemSprite;
        std::function<std::optional<Entity>(int)> entity;
        std::function<ItemStack(int,std::string)> equipment;
        std::function<std::optional<Entity>(Double3,double)> nearestPlayer;
        std::function<bool(Double3)> scoping, visible;
        std::function<void(std::string,Double3,float,float,bool,std::int64_t)> sound;  // 이름, 위치, 음량, 음높이, 거리 지연, 시드
        std::function<std::int64_t()> soundSeed;
        void play(const std::string& id, Double3 pos, float volume, float pitch, bool delay) const;
        std::function<void(int,Int3,bool)> blockSound;
        std::function<void(const Mat4&,std::uint32_t)> guardian;  // 최대 밝기, 덧씌움 없음
        std::function<DrawPickup(int)> capturePickup;  // 엔티티가 사라지기 전에 그릴 상태를 저장한다
        std::function<void(int,Double3)> pickupModel;  // 외부 캐시를 쓸 때
        std::function<std::int64_t()> particleSeed;
        std::function<bool(const Particle&,Double3,Double3)> intercept;  // true 면 월드가 생성을 맡는다
    };
    struct Tune {  // 애드온이 종류의 것 대신 정하는 것
        std::optional<int> color, toColor;  // RGB. toColor: 사라지며 바뀌는 색
        float alpha = 1, size = 1;
        int life = 0;                       // 틱. 0 이면 종류대로
        const Sprite* sprite = nullptr;     // picture 가 준 것
    };
    struct Snapshot {
        std::string type;
        Double3 pos{}, prev{}, vel{};
        Float3 color{1,1,1};
        float alpha = 1, size = 0, roll = 0, oldRoll = 0, gravity = 0, friction = 0.98f;
        int age = 0, life = 0, frame = 0;
        bool ground = false, physics = true, dead = false;
        LegacyRandom random{0};
    };
    explicit ParticleEngine(std::int64_t seed = 0, const std::filesystem::path& table = "data/particles.tsv");
    ~ParticleEngine();
    ParticleEngine(const ParticleEngine&) = delete;
    ParticleEngine& operator=(const ParticleEngine&) = delete;
    void bindBlocks(const Blocks&, const std::filesystem::path& states = "data/block_states.tsv");
    void bind(const World&, const Blocks&, const BlockModels&, const ItemModels&, const Atlas* itemAtlas = nullptr);
    void reload(const Resources&, const Atlas& particles);
    void sprites(std::string_view type, std::vector<const Sprite*> frames);
    const std::vector<const Sprite*>& sprites(std::string_view type) const;
    const Sprite* picture(std::string_view id) const;  // 팩의 textures/particle 에 있는 그림. 없으면 자주·검정 바둑판
    void seed(std::int64_t engine, std::int64_t level, std::int64_t spell, std::int64_t packet);
    LegacyRandom& levelRandom();
    LegacyRandom& engineRandom();
    LegacyRandom& spellRandom();
    Callbacks cb;
    Double3 camera{};
    Setting setting = Setting::All;
    const int* clientSetting = nullptr;  // 틱 사이에 오는 패킷도 현재 설정으로 거른다
    Setting particleSetting() const { return clientSetting ? Setting(*clientSetting) : setting; }

    bool create(const Particle&, Double3, Double3 = {});  // 엔진에 직접
    bool add(const Particle&, Double3, Double3 = {}, bool force = false, bool always = false);  // 거리와 설정 적용
    bool add(const Particle&, Double3, Double3, bool force, const Tune&);
    bool addAlwaysVisible(const Particle&, Double3, Double3 = {});
    void track(int entity, const Particle&, int ticks = 3);
    void pickup(int item, int target);
    void firework(Double3 pos, Double3 velocity, const std::vector<Firework>&, bool sound = true);
    void clear();
    void tick();
    Layers extract(const Camera&, float partial);
    std::size_t count() const;
    std::vector<std::pair<std::string, int>> groups() const;  // ParticleEngine.countParticles
    void visit(const std::function<void(const Snapshot&)>& each) const;
    std::optional<Snapshot> lastRemoved() const;

    bool handle(int packet, Reader r, const Registries& reg);
    void levelParticles(const Particle&, Double3 pos, Float3 spread, Float3 speed, int count, int mode = 0, bool force = false, bool always = false);
    void levelEvent(int id, Int3 pos, int data);
    void destroy(Int3 pos, int state);
    void crack(Int3 pos, int face, bool sound = false);
    void brush(Int3 block, int face, Double3 hit, Double3 view, bool rightHand = true);
    void entityEvent(int id, int event);
    void entityTick(int id, LegacyRandom& random);
    void blockEntityTick(Int3 pos, const BlockTick& tick);
    void animateTick(Int3 center, LegacyRandom& animationRandom, int markerState = -1);
    void animateBlock(Int3 pos, LegacyRandom& animationRandom, int markerState = -1);
    void explode(const Explosion&, const Particle&, std::string sound = {});
    void tickExplosions();
    void weatherTick(std::int64_t gameTime, float rain, int radius = 10);

private:
    bool filtered(const Particle&, Double3, Double3, bool force, bool always);
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
