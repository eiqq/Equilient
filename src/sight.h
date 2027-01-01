#pragma once
// 화면에 걸리는 것: 틱 속도와 부분 틱, 상태 효과의 안개와 빛, 차원문과 멀미, 보스, 번개와 엔드 섬광 (DeltaTracker, FogRenderer, Lightmap, LocalPlayer)
// timing.advance(ms) → play 패킷 handle → 반환된 횟수만큼 timing.tick, tick → timing.frame(ms).
// timing의 시작 ms와 입력 ms는 같은 단조 시계다. 접속 시계가 이미 돌고 있으면 생성자에 현재 ms를 준다.
#include "bytes.h"
#include "matrix.h"
#include "random.h"

#include <filesystem>

namespace mc {
class Registries;
class Entities;
namespace packet { struct TickingState; struct TickingStep; struct BossEvent; }

class Sight {
public:
    struct Timing {
        // camera는 일반 개체를 관전하는 경우. 플레이어 및 플레이어를 태운 개체는 player.
        struct Result { float player, entity, world, delta, realtime, camera; };
        explicit Timing(std::int64_t ms = 0) : last(ms), lastUi(ms) {}
        void resetLevel();
        void set(const packet::TickingState& state);
        void set(const packet::TickingStep& step);
        int advance(std::int64_t ms, bool gameTime = true);  // 패킷 처리 전, 돌릴 틱 수
        bool tick();
        Result frame(std::int64_t ms);  // 틱 처리 후 한 번. delta는 안개, realtime은 GUI용
        bool running() const { return normal; }
        bool isFrozen() const { return frozen; }
        bool stepping() const { return steps > 0; }
        float length() const { return normal ? target : 50.0f; }  // 한 틱의 ms
    private:
        std::int64_t last, lastUi;
        float target = 50, residual = 0, deltaTicks = 0;
        int steps = 0;
        bool frozen = false, normal = true, frozenFrame = false;
    } timing;

    enum class Effect { NightVision, Darkness, Blindness, ConduitPower, Nausea, Invisibility, FireResistance, Count };
    struct Active {
        int duration = 0, amplifier = 0;
        bool present = false, ambient = false, visible = false, showIcon = false;
        float previous = 0, factor = 0;
        float blend(float partial) const { return mth::lerp(partial, previous, factor); }
    };
    const Active& effect(int registryId) const { return active.at(std::size_t(registryId)); }
    const Active& effect(Effect e) const { return active[ids[std::size_t(e)]]; }
    bool has(Effect e) const { return effect(e).present; }
    int duration(Effect e) const { return effect(e).duration; }
    float blend(Effect e, float partial) const { return effect(e).blend(partial); }
    float nightVision(float partial) const { return nightScale(effect(Effect::NightVision), partial); }
    float waterVision() const { return player.waterVision; }
    float bossDarkening(float partial) const { return mth::lerp(partial, oldBoss, currentBoss); }
    bool worldFog() const { return bossFog; }

    struct PlayerInput {
        // inPortal은 직전 이동 때 전환 가능한 네더 차원문과 접촉했는지, loading은 월드 로딩 화면 여부.
        bool eyeInWater = false, spectator = false, sleeping = false, inPortal = false, loading = false;
        bool clientLoaded = true, removed = false;  // player_loaded 전이나 사망 후에는 몸의 틱이 멈춘다
        int frozenTicks = 0, skyLight = 15, blockLight = 0, skyDarken = 0;  // 빛은 카메라 개체의 눈 위치
        float ambientLight = 0;
        LegacyRandom* random = nullptr;
        bool portalProcessed = false;  // 직접 조작할 때는 이동 보고 전에 화면을 닫는다
        bool invisible = false, seeFriendlyInvisibles = false;  // 공유 플래그 0x20과 내 팀 설정
        bool endFlashes = false, hideLightningFlashes = false;  // skybox == end, Options::hideLightningFlash
        bool lightning = false;
        std::int64_t clock = 0;  // 해당 차원의 기본 시계
    };
    struct PlayerState {
        // Hud::tick 전 brightness, frozen, sleepTimer, portalOld, portal을 복사한다.
        // portalSprite는 팩을 바꿀 때 네더 차원문 블록의 입자 스프라이트로 갱신한다.
        float portalOld = 0, portal = 0, spinTime = 0, spinSpeed = 0, waterVision = 0, brightness = 0, frozen = 0, portalPitch = 0;
        int sleepTimer = 0, waterTicks = 0;
        int portalCooldown = 0;
        bool pendingPortal = false;
        bool invisible = false, trigger = false;  // block.portal.trigger, AMBIENT, 상대음, 음량 0.25
        void tick(const PlayerInput& in, float nausea);
        bool updatePortal(const PlayerInput& in);
        void respawn();
        float angle(float partial) const { return spinTime + partial * spinSpeed; }
        float intensity(float partial) const { return mth::lerp(partial, portalOld, portal); }
    } player;
    struct Overlay {
        float portal, nausea, angle;
        bool invisibleToSelf;
    };
    // world 부분 틱으로 구해 FirstPersonView의 동명 필드에 넣는다. 손은 player.invisible을 쓴다.
    // HUD에도 nausea를 넘기고, 오버레이가 보이며 농도가 바뀌는 동안 HudInput::moving()을 부른다.
    Overlay overlay(float partial) const {
        return {player.intensity(partial), blend(Effect::Nausea, partial), player.angle(partial), invisibleToSelf};
    }

    enum class Fluid { None, Water, Lava, PowderSnow };
    struct FogInput {
        // local은 카메라가 내 몸인지 표시한다. forwardX는 파노라마 모드를 반영한 시선이다.
        Fluid fluid = Fluid::None;
        bool spectator = false, local = true, flat = false, precipitation = true;
        int renderDistance = 12, cloudRange = 32, minY = -64, skyLight = 15;
        float y = 64, forwardX = 0, sunAngle = 0, rain = 0, thunder = 0, deltaTicks = 0;
        Float3 color{}, skyColor{};  // 물이면 color, start, end에 물 속성. thunder는 비가 곱해진 값
        Float4 sunrise{};
        float start = 0, end = 0, sky = 0, cloud = 0;
    };
    struct Fog {
        Float4 color{};
        float start = 0, end = 0, renderStart = 0, renderEnd = 0, sky = 0, cloud = 0;
        bool renderSky = false;
        bool blinded = false;  // 실명이나 어둠 효과가 만든 안개다
    };
    struct LightInput {
        float skyFactor = 1, flicker = 0, gamma = 0, darknessScale = 1;  // Renderer::flicker, Options::gamma·darknessEffectScale
        int tickCount = 0;  // 월드 시간이 아닌 내 개체의 나이
        float light = 0;    // 애드온이 더하는 빛 (ViewTweaks)
        float previousSkyFactor = -1;  // 두 원값이 있으면 번개 적용 뒤 보간. 없으면 skyFactor는 보간이 끝난 값
        Float3 blockTint{}, skyColor{}, ambientColor{}, nightColor{};
    };
    struct Lightmap {
        float skyFactor, blockFactor, nightVision, darknessScale, bossDarkening, brightness;
        Float3 blockTint, skyColor, ambientColor, nightColor;
    };
    Fog fog(const FogInput& in, float partial);  // world 부분 틱. 비의 강도를 누적하므로 프레임에 한 번
    Lightmap lightmap(const LightInput& in) const;  // GameRenderer는 부분 틱 1로 갱신
    struct EndFlash {
        float x = 0, y = 0, previous = 0, current = 0;
        float intensity(float partial) const { return mth::lerp(partial, previous, current); }
    } end;
    bool skyFlash() const { return skyFlashTime > 0; }
    // 번개가 없으면 기존 하늘색을 그대로 쓴다. 있으면 보간 전 두 색으로 하늘과 안개를 함께 갱신한다.
    bool skyChanged() const { return wasFlash || (skyFlash() && !hideLightning); }
    Float3 skyColor(Float3 previous, Float3 current, float partial) const;

    explicit Sight(const std::filesystem::path& data = "data", std::int64_t ms = 0);
    void handle(int packetId, Reader body, const Registries& reg, int playerId, int epoch, const Entities* entities = nullptr, int cameraId = -1);
    void tickObserved(const Entities& entities);
    void tick(const PlayerInput& input, bool running);  // running: 이번 틱의 timing.tick()

private:
    struct Rule { int fadeIn, fadeOut, advance; };
    std::vector<Rule> rules;
    std::vector<Active> active;
    std::array<std::size_t, std::size_t(Effect::Count)> ids{};
    std::uint64_t mask = 0;
    struct Observed {
        int id, age;
        std::array<Active, std::size_t(Effect::Count)> effects{};
    };
    std::vector<Observed> observed;
    std::size_t watched = 0;
    void selectCamera(int id);
    static float nightScale(const Active& night, float partial);
    static void advance(Active& effect, const Rule& rule);
    bool invisibleToSelf = false, wasRemoved = false;
    struct FixedFog { Float3 color; float start, end, spectatorStart, spectatorScale; };
    std::array<FixedFog,3> fixedFog;  // 가루눈, 용암, 화염 저항이 있는 용암
    struct Bar { Uuid id; bool dark, fog; };
    std::vector<Bar> bars;
    bool darken = false, bossFog = false;
    float oldBoss = 0, currentBoss = 0, rainFog = 0;
    int levelEpoch = -1, skyFlashTime = 0;
    bool wasFlash = false, hideLightning = false;
    std::int64_t endSeed = 0;
    int offset = 0, length = 0;

    void bossEvent(const packet::BossEvent& event);
    void tickEnd(std::int64_t time);
};

}  // namespace mc
