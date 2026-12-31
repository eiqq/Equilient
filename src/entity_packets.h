#pragma once
// 엔티티와 플레이어에 관한 play 패킷. 구조체 하나가 패킷 하나이고 칸은 바닐라 Clientbound...Packet 을 따른다.
// 각도는 도, 글(Component)은 NBT 로 두고 없으면 Nbt::End 다. 바닐라 enum 은 따로 적지 않으면 그 순서 번호다.
#include "entity_data.h"

namespace mc::packet {

// ---- 움직임 ----

struct PositionStep {
    Double3 position{};
    int ticks = 0;  // 앞 자리에서 여기까지 걸린 틱
};
struct PositionPath {
    Double3 end{};
    std::vector<PositionStep> steps;  // 여러 틱을 모아 보냈을 때 지나온 자리(마지막이 end). 비어 있으면 곧바로 end 로
#if MC >= 260400
    bool immediate = false;           // 밀려 있던 보간을 버리고 지금 자리에서 시작한다 (startImmediately)
#endif
};
struct VecDelta {  // 1/4096 칸 단위
    struct Step { int x = 0, y = 0, z = 0, ticks = 0; };
    int x = 0, y = 0, z = 0;
    std::vector<Step> steps;  // 있으면 x, y, z 대신 이것
#if MC >= 260400
    bool immediate = false;
#endif
    // base 는 서버가 마지막으로 알린 자리(VecDeltaCodec). 화면의 자리가 아니라 엔티티마다 따로 기억하고, 결과의 end 로 바꾼다
    PositionPath decode(const Double3& base) const;
};
struct PositionMoveRotation {
    Double3 position{}, movement{};
    float yRot = 0, xRot = 0;
    Double3 velocity(Double3 current, int flags, float pitchDiff, float yawDiff) const;
};
enum Relative { kX = 1, kY = 2, kZ = 4, kYRot = 8, kXRot = 16, kDeltaX = 32, kDeltaY = 64, kDeltaZ = 128, kRotateDelta = 256 };  // 이 비트가 있으면 지금 값에 더한다

struct AddEntity {
    int id = 0;
    Uuid uuid{};
    int type = 0;  // entityType(type)
    Double3 position{}, movement{};
    float xRot = 0, yRot = 0, yHeadRot = 0;
    int data = 0;  // 떨어지는 블록: 블록 상태 / 액자·그림: 방향 / 투사체: 주인의 번호(0 이면 없음) / 워든: 1 이면 땅에서 나오는 중
    static AddEntity read(Reader& r, const Registries& reg);
};
struct RemoveEntities { std::vector<int> ids; static RemoveEntities read(Reader& r, const Registries& reg); };
struct SetEntityData { int id = 0; std::vector<EntityDatum> values; static SetEntityData read(Reader& r, const Registries& reg); };
struct MoveEntity {
    int id = 0;
    VecDelta delta;
    float yRot = 0, xRot = 0;
    bool onGround = false, hasRot = false, hasPos = false;
    static MoveEntity readPos(Reader& r, const Registries& reg);     // move_entity_pos
    static MoveEntity readPosRot(Reader& r, const Registries& reg);  // move_entity_pos_rot
    static MoveEntity readRot(Reader& r, const Registries& reg);     // move_entity_rot
};
#if MC >= 260400
struct EntityPositionSync { int id = 0; PositionPath path; float yRot = 0, xRot = 0, yHeadRot = 0; bool onGround = false; static EntityPositionSync read(Reader& r, const Registries& reg); };
#else
struct EntityPositionSync { int id = 0; PositionPath path; float yRot = 0, xRot = 0; bool onGround = false; static EntityPositionSync read(Reader& r, const Registries& reg); };
#endif
struct TeleportEntity { int id = 0; PositionMoveRotation change; int relatives = 0; bool onGround = false; static TeleportEntity read(Reader& r, const Registries& reg); };
struct RotateHead { int id = 0; float yHeadRot = 0; static RotateHead read(Reader& r, const Registries& reg); };
struct SetEntityMotion { int id = 0; Double3 movement{}; static SetEntityMotion read(Reader& r, const Registries& reg); };  // 26.4 의 add_entity_motion 도 이 모양이다 (movement 를 지금 속도에 더한다)
struct MoveMinecart {  // move_minecart_along_track
    struct Step { Double3 position{}, movement{}; float yRot = 0, xRot = 0, weight = 0; };
    int id = 0;
    std::vector<Step> steps;
    static MoveMinecart read(Reader& r, const Registries& reg);
};
struct ProjectilePower { int id = 0; double power = 0; static ProjectilePower read(Reader& r, const Registries& reg); };
struct MoveVehicle { Double3 position{}; float yRot = 0, xRot = 0; static MoveVehicle read(Reader& r, const Registries& reg); };

// ---- 엔티티 상태 ----

struct SetEquipment {
    struct Slot { std::string slot; ItemStack item; };  // "mainhand" "offhand" "feet" "legs" "chest" "head" "body" "saddle"
    int id = 0;
    std::vector<Slot> slots;
    static SetEquipment read(Reader& r, const Registries& reg);
};
struct SetPassengers { int vehicle = 0; std::vector<int> passengers; static SetPassengers read(Reader& r, const Registries& reg); };
struct SetEntityLink { int leashed = 0, holder = 0; static SetEntityLink read(Reader& r, const Registries& reg); };  // holder 0 이면 풀림
struct UpdateAttributes {
    struct Modifier { std::string id; double amount = 0; int operation = 0; };  // 0 더하기, 1 기본값의 배수, 2 전체의 배수
    struct Attribute { std::string name; double base = 0; std::vector<Modifier> modifiers; };
    int id = 0;
    std::vector<Attribute> attributes;
    static UpdateAttributes read(Reader& r, const Registries& reg);
};
struct EntityEvent { int id = 0, event = 0; static EntityEvent read(Reader& r, const Registries& reg); };
struct Animate { int id = 0, action = 0; static Animate read(Reader& r, const Registries& reg); };  // 0 일어나기, 1 치명타, 2 마법 치명타. 팔 휘두르기는 SwingAnimation
struct SwingAnimation {
    struct Swing { std::string type; int duration = 0; };  // "none" "whack" "stab"
    int id = 0, hand = 0;                                  // 0 주로 쓰는 손, 1 다른 손
    Swing swing;
    static SwingAnimation read(Reader& r, const Registries& reg);
};
struct HurtAnimation { int id = 0; float yaw = 0; static HurtAnimation read(Reader& r, const Registries& reg); };
struct DamageEvent { int id = 0; std::string type; int cause = -1, direct = -1; std::optional<Double3> position; static DamageEvent read(Reader& r, const Registries& reg); };
struct TakeItemEntity { int item = 0, player = 0, amount = 0; static TakeItemEntity read(Reader& r, const Registries& reg); };
struct SetCamera { int id = 0; static SetCamera read(Reader& r, const Registries& reg); };
struct UpdateMobEffect {
    int id = 0;
    std::string effect;
    int amplifier = 0, duration = 0;  // -1 이면 끝없음
    bool ambient = false, visible = false, showIcon = false, blend = false;
    static UpdateMobEffect read(Reader& r, const Registries& reg);
};
struct RemoveMobEffect { int id = 0; std::string effect; static RemoveMobEffect read(Reader& r, const Registries& reg); };

// ---- 접속자 목록과 플레이어 ----

struct PlayerInfo {
    struct ChatSession { Uuid id{}; std::int64_t expiresAt = 0; Bytes key, signature; };
    Uuid id{};
    Nbt profile;  // {id, name, properties}: minecraft:profile 구성요소와 같은 모양. AddPlayer 가 없으면 End
    bool listed = false;
    int latency = 0, gameMode = 0;
    Nbt displayName;
    bool showHat = false;
    int listOrder = 0;
    std::optional<ChatSession> chatSession;
};
struct PlayerInfoUpdate {
    enum Action { AddPlayer = 1, InitializeChat = 2, UpdateGameMode = 4, UpdateListed = 8, UpdateLatency = 16, UpdateDisplayName = 32, UpdateListOrder = 64, UpdateHat = 128 };
    int actions = 0;  // 여기 든 것만 players 의 칸이 뜻이 있다
    std::vector<PlayerInfo> players;
    static PlayerInfoUpdate read(Reader& r, const Registries& reg);
};
struct PlayerInfoRemove { std::vector<Uuid> ids; static PlayerInfoRemove read(Reader& r, const Registries& reg); };
struct SpawnInfo {  // CommonPlayerSpawnInfo
    int dimensionType = 0;  // minecraft:dimension_type 번호
    std::string dimension;
#if MC < 260400
    std::int64_t seed = 0;  // 바이옴 섞기용 해시
#endif
    int gameMode = 0;       // 0 생존, 1 크리에이티브, 2 모험, 3 관전
    std::optional<int> previousGameMode;
#if MC < 260400
    bool debug = false;
#endif
    bool flat = false;
    std::optional<GlobalPos> lastDeath;
    int portalCooldown = 0, seaLevel = 0;
};
struct Login {
    int id = 0;
    bool hardcore = false;
    std::set<std::string> dimensions;
    int maxPlayers = 0, viewDistance = 0, simulationDistance = 0;
    bool reducedDebugInfo = false, showDeathScreen = false, limitedCrafting = false;
    SpawnInfo spawn;
    bool onlineMode = false, enforcesSecureChat = false;
    static Login read(Reader& r, const Registries& reg);
};
struct Respawn { SpawnInfo spawn; int keep = 0; static Respawn read(Reader& r, const Registries& reg); };  // keep 비트 1 능력치, 2 메타데이터
struct PlayerPosition { int teleport = 0; PositionMoveRotation change; int relatives = 0; static PlayerPosition read(Reader& r, const Registries& reg); };
struct PlayerRotation { float yRot = 0; bool relativeY = false; float xRot = 0; bool relativeX = false; static PlayerRotation read(Reader& r, const Registries& reg); };
struct PlayerLookAt {  // 닻: 0 발, 1 눈
    int fromAnchor = 0;
    Double3 position{};
    std::optional<std::pair<int, int>> entity;  // 엔티티 번호, 그 엔티티의 닻
    static PlayerLookAt read(Reader& r, const Registries& reg);
};
struct PlayerAbilities {
    bool invulnerable = false, flying = false, canFly = false, instabuild = false;
    float flyingSpeed = 0, walkingSpeed = 0;
    static PlayerAbilities read(Reader& r, const Registries& reg);
};
struct SetHealth { float health = 0; int food = 0; float saturation = 0; static SetHealth read(Reader& r, const Registries& reg); };
struct SetExperience { float progress = 0; int level = 0, total = 0; static SetExperience read(Reader& r, const Registries& reg); };
struct Cooldown { std::string group; int duration = 0; static Cooldown read(Reader& r, const Registries& reg); };
struct PlayerCombatKill { int player = 0; Nbt message; static PlayerCombatKill read(Reader& r, const Registries& reg); };
struct SetDefaultSpawnPosition { GlobalPos position; float yaw = 0, pitch = 0; static SetDefaultSpawnPosition read(Reader& r, const Registries& reg); };

// ---- 가방과 창 ----

struct ContainerSetContent { int container = 0, state = 0; std::vector<ItemStack> items; ItemStack carried; static ContainerSetContent read(Reader& r, const Registries& reg); };
struct ContainerSetSlot { int container = 0, state = 0, slot = 0; ItemStack item; static ContainerSetSlot read(Reader& r, const Registries& reg); };
struct ContainerSetData { int container = 0, id = 0, value = 0; static ContainerSetData read(Reader& r, const Registries& reg); };
struct ContainerClose { int container = 0; static ContainerClose read(Reader& r, const Registries& reg); };
struct OpenScreen { int container = 0; std::string menu; Nbt title; static OpenScreen read(Reader& r, const Registries& reg); };
struct MountScreenOpen { int container = 0, columns = 0, entity = 0; static MountScreenOpen read(Reader& r, const Registries& reg); };
struct SetHeldSlot { int slot = 0; static SetHeldSlot read(Reader& r, const Registries& reg); };
struct SetCursorItem { ItemStack item; static SetCursorItem read(Reader& r, const Registries& reg); };
struct SetPlayerInventory { int slot = 0; ItemStack item; static SetPlayerInventory read(Reader& r, const Registries& reg); };

// ---- 소리, 입자, 블록 연출 ----

struct SoundEvent { std::string name; std::optional<float> range; };  // range 는 서버가 이름 없는 소리를 직접 보낼 때만. 클라이언트는 쓰지 않는다
struct Sound { SoundEvent sound; int source = 0; Double3 position{}; float volume = 1, pitch = 1; std::int64_t seed = 0; static Sound read(Reader& r, const Registries& reg); };
struct SoundEntity { SoundEvent sound; int source = 0, entity = 0; float volume = 1, pitch = 1; std::int64_t seed = 0; static SoundEntity read(Reader& r, const Registries& reg); };
struct StopSound { std::optional<std::string> name; std::optional<int> source; static StopSound read(Reader& r, const Registries& reg); };
struct LevelParticles {
    Particle particle;
    bool overrideLimiter = false, alwaysShow = false;
    Double3 position{};
    Float3 spread{}, maxSpeed{};
    int count = 0;
    int randomization = 0;  // 0 보통, 1 다른 방식, 2 다른 방식 + 속도 (RandomizationType)
    static LevelParticles read(Reader& r, const Registries& reg);
};
struct LevelEvent { int type = 0; Int3 position{}; int data = 0; bool global = false; static LevelEvent read(Reader& r, const Registries& reg); };
struct Explode {
    struct BlockParticle { Particle particle; float scaling = 1, speed = 1; };
    struct Weighted { BlockParticle value; int weight = 0; };
    Double3 center{};
    float radius = 0;
    int blockCount = 0;
#if MC >= 260400  // 밀려남은 add_entity_motion 으로 따로 온다
    std::optional<Particle> particle;
    std::optional<SoundEvent> sound;
    std::vector<Weighted> blockParticles;
#else
    std::optional<Double3> knockback;
    Particle particle;
    SoundEvent sound;
    std::vector<Weighted> blockParticles;
    bool playSound = false;
#endif
    static Explode read(Reader& r, const Registries& reg);
};
struct BlockEvent { Int3 position{}; int b0 = 0, b1 = 0; std::string block; static BlockEvent read(Reader& r, const Registries& reg); };
struct BlockDestruction { int id = 0; Int3 position{}; int progress = 0; static BlockDestruction read(Reader& r, const Registries& reg); };  // 0~9 금, 그 밖은 지움
struct AddTransientBlock { Int3 position{}; int state = 0; static AddTransientBlock read(Reader& r, const Registries& reg); };

// ---- 세계 ----

struct SetTime {
    struct Clock { std::int64_t ticks = 0; float partial = 0, rate = 0; };
    std::int64_t gameTime = 0;
    std::map<int, Clock> clocks;  // minecraft:world_clock 번호
    static SetTime read(Reader& r, const Registries& reg);
};
struct TickingState { float tickRate = 20; bool frozen = false; static TickingState read(Reader& r, const Registries& reg); };
struct TickingStep { int steps = 0; static TickingStep read(Reader& r, const Registries& reg); };
struct GameEvent {
    enum Type { NoRespawnBlock, StartRaining, StopRaining, ChangeGameMode, WinGame, Demo, ArrowHit, RainLevel, ThunderLevel, PufferFishSting, ElderGuardian, ImmediateRespawn, LimitedCrafting, ChunksLoadStart };
    int event = 0;
    float param = 0;
    static GameEvent read(Reader& r, const Registries& reg);
};
struct PostEffects { std::vector<std::string> ids; static PostEffects read(Reader& r, const Registries& reg); };  // 늘 목록 전체를 새로 준다. configuration 에서도 온다
struct InitializeBorder {
    double centerX = 0, centerZ = 0, oldSize = 0, newSize = 0;
    std::int64_t lerpTicks = 0;
    int absoluteMaxSize = 0, warningBlocks = 0, warningTime = 0;
    static InitializeBorder read(Reader& r, const Registries& reg);
};
struct SetBorderCenter { double x = 0, z = 0; static SetBorderCenter read(Reader& r, const Registries& reg); };
struct SetBorderLerpSize { double oldSize = 0, newSize = 0; std::int64_t lerpTicks = 0; static SetBorderLerpSize read(Reader& r, const Registries& reg); };
struct SetBorderSize { double size = 0; static SetBorderSize read(Reader& r, const Registries& reg); };
struct SetBorderWarningDelay { int time = 0; static SetBorderWarningDelay read(Reader& r, const Registries& reg); };
struct SetBorderWarningDistance { int blocks = 0; static SetBorderWarningDistance read(Reader& r, const Registries& reg); };
struct ResourcePackPush { Uuid id{}; std::string url, hash; bool required = false; Nbt prompt; static ResourcePackPush read(Reader& r, const Registries& reg); };  // configuration 에서도 온다
struct ResourcePackPop { std::optional<Uuid> id; static ResourcePackPop read(Reader& r, const Registries& reg); };                                               // 없으면 모두

// ---- 화면의 글 ----

struct SetText { Nbt text; static SetText read(Reader& r, const Registries& reg); };  // set_title_text, set_subtitle_text, set_action_bar_text
struct SetTitlesAnimation { int fadeIn = 0, stay = 0, fadeOut = 0; static SetTitlesAnimation read(Reader& r, const Registries& reg); };
struct ClearTitles { bool resetTimes = false; static ClearTitles read(Reader& r, const Registries& reg); };
struct ChatBound { Nbt type, name, target; };  // type: minecraft:chat_type 의 이름(String). 내용째 오면 그 묶음
struct SystemChat { Nbt content; bool overlay = false; static SystemChat read(Reader& r, const Registries& reg); };
Nbt chatDecoration(Reader& r);  // ChatTypeDecoration.STREAM_CODEC. 레지스트리에 있는 것과 같은 모양으로
struct DisguisedChat { Nbt message; ChatBound chat; static DisguisedChat read(Reader& r, const Registries& reg); };
struct PlayerChat {
    struct Signature { int id = -1; std::optional<Bytes> full; };  // id 는 서명 캐시의 자리, -1 이면 full
    struct Body { std::string content; std::int64_t timestamp = 0, salt = 0; std::vector<Signature> lastSeen; };
    struct Filter { int type = 0; Bytes mask; };                   // 0 그대로, 1 모두 가림, 2 mask 의 비트(글자 자리, 낮은 비트부터)만 가림
    int globalIndex = 0;
    Uuid sender{};
    int index = 0;
    std::optional<Bytes> signature;
    Body body;
    Nbt unsignedContent;
    Filter filter;
    ChatBound chat;
    static PlayerChat read(Reader& r, const Registries& reg);
};
struct TabList { Nbt header, footer; static TabList read(Reader& r, const Registries& reg); };
struct BossEvent {
    enum Operation { Add, Remove, Progress, Name, Style, Properties };
    Uuid id{};
    int operation = 0;
    // Add 는 모두, 나머지는 이름이 같은 칸만 뜻이 있다
    Nbt name;
    float progress = 0;
    int color = 0, overlay = 0;
    bool darkenScreen = false, playMusic = false, worldFog = false;
    static BossEvent read(Reader& r, const Registries& reg);
};

// ---- 점수판 ----
// numberFormat 은 NumberFormatTypes.CODEC 의 모양: {type: "minecraft:blank"} / {type: "minecraft:styled", 스타일...} / {type: "minecraft:fixed", value: 글}. 없으면 End

struct SetObjective {
    enum Method { Add, Remove, Change };
    std::string name;
    int method = 0;
    Nbt displayName;
    int renderType = 0;  // 0 숫자, 1 하트
    Nbt numberFormat;
    static SetObjective read(Reader& r, const Registries& reg);
};
struct SetDisplayObjective { int slot = 0; std::string objective; static SetDisplayObjective read(Reader& r, const Registries& reg); };  // 0 목록, 1 옆, 2 이름 아래, 3+팀 색. "" 이면 비움
struct SetScore { std::string owner, objective; int score = 0; Nbt display, numberFormat; static SetScore read(Reader& r, const Registries& reg); };
struct ResetScore { std::string owner; std::optional<std::string> objective; static ResetScore read(Reader& r, const Registries& reg); };
struct SetPlayerTeam {
    enum Method { Add, Remove, Change, Join, Leave };
    struct Parameters {
        Nbt displayName, prefix, suffix;
        int nameTagVisibility = 0, collisionRule = 0;  // Team.Visibility, Team.CollisionRule
        std::optional<int> color;                      // TeamColor (0 검정 ~ 15 하양)
        int options = 0;                               // 1 아군 공격, 2 투명한 아군 보기
    };
    std::string name;
    int method = 0;
    std::optional<Parameters> parameters;  // Add, Change
    std::vector<std::string> players;      // Add, Join, Leave
    static SetPlayerTeam read(Reader& r, const Registries& reg);
};

}  // namespace mc::packet
