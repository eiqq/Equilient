#pragma once
// 접속한 뒤의 상태 전부: 월드, 엔티티, 시간과 날씨, 나 (바닐라 ClientPacketListener + ClientLevel + LocalPlayer).
// 받은 패킷을 넣고 20틱으로 돌리면 된다. 그리기와 소켓은 모른다.
#include "camera.h"
#include "entities.h"
#include "environment.h"
#include "leashes.h"
#include "scoreboard.h"
#include "session.h"
#include "sight.h"
#include "view_tweaks.h"
#include "world.h"
#include "world_border.h"

namespace mc {

class Game {
public:
    // data: 프로젝트의 data 폴더. clientJar: 서버가 내용을 생략한 레지스트리를 채울 곳
    Game(const std::filesystem::path& data, std::shared_ptr<Pack> clientJar);

    void handle(State state, const Packet& packet);
    void tick();  // 서버가 /tick freeze 로 멈춰 두었으면 플레이어만 움직인다
    void see(Sight::PlayerInput in);  // 내 몸까지 움직인 다음에 틱마다. 여기서 모르는 것(차원문에 닿음, 불러오는 화면, 설정)만 채워 준다
    bool running() const { return running_; }
    Camera camera(float partial) const;  // 보고 있는 엔티티의 눈. 투영은 비어 있다
    void settleEyes() { eyeHeight = oldEyeHeight = eyeTarget(); }  // 다가가지 않고 바로 (다시 보기의 시작)
    std::function<Camera(float partial)> eyes;  // 있으면 camera 를 대신한다 (3인칭)
    const Entity* cameraEntity() const { return entities.find(cameraId); }
    bool cameraSpectator() const { return cameraId == playerId ? ghost() : watchingSpectator; }
    void cameraDeath(bool& dead, float& duration, float partial) const;
#if MC >= 260400
    bool belowWorld(float partial) const;  // 내 눈이 세계의 바닥보다 아래인가 (SkyRenderer.isBelowMinY)
#else
    bool darkDisc(float partial) const;
#endif
    const EntitySize& playerSize(const Entity& me) const;

    const Blocks blocks;
    Registries registries;
    World world;
    Entities entities;
    Leashes leashes;                         // 끈으로 이어진 짝
    Clocks clocks;
    Weather weather;
    WorldBorder border;
    Scoreboard scoreboard;
    std::optional<Environment> environment;  // 월드에 들어가면 생긴다
    Sight sight;
    std::string skybox = "overworld";        // 이 차원의 하늘: none, overworld, end

    int epoch = 0;          // 월드에 새로 들어갈 때마다 커진다
    int lives = 0;          // 내 몸이 새로 생길 때마다 커진다. 같은 차원에서 되살아나면 월드는 그대로이고 이것만 바뀐다
    bool keepInput = false;
    int registryEpoch = 0;  // 서버가 레지스트리를 새로 줄 때마다 커진다 (설정 단계가 끝날 때)
    int playerId = -1, gameMode = 0, previousMode = -1;
    int permission = 0;         // 서버가 알려 준 내 명령 권한 (0~4)
    bool textFiltering = false; // 표지판과 책에도 같은 계정 설정을 쓴다
    bool chatAllowed = true;    // 계정의 설정이 채팅을 막지 않았다
    bool reducedDebug = false;  // F3 에서 좌표를 감춘다
    int simulationDistance = 0;
    bool ready = true;          // 내 몸이 움직이기 시작했다. 직접 노는 쪽은 불러오는 화면이 걷힐 때까지 거짓으로 둔다 (LocalPlayer.hasClientLoaded)
    Uuid myUuid{};
    std::string myName;         // 서버가 확인해 준 이름
    std::vector<std::string> postEffects;    // 서버가 나에게 건 것
    std::map<Uuid, packet::PlayerInfo> players;
    // 몸이 있는 플레이어의 프로필과 게임 모드. 서버가 목록에서 뺀 뒤에도(Citizens 의 NPC) 몸이 사라질 때까지 남는다. players 를 직접 찾는 것은 목록 자체를 볼 때만
    const packet::PlayerInfo* infoOf(const Entity& e) const;
    const packet::PlayerInfo* myInfo() const { const Entity* me = entities.find(playerId); return me ? infoOf(*me) : nullptr; }
    int playersChanges = 0;                  // 접속자 목록의 무엇이든(핑, 보이는 이름) 바뀔 때마다 커진다
    int playersRevision = 0;                 // 접속자가 들고 나거나 프로필, 게임 모드가 바뀔 때마다 커진다
    // 서버가 바꾸라고 한 모드 (MultiPlayerGameMode.getPlayerMode): 손, 단축바, 조준점, 블록을 캐고 쓰는 것
    bool spectator() const { return gameMode == 3; }
    // 몸은 접속자 목록에 적힌 모드를 따른다 (Player.isSpectator): 벽을 지나는지, 물과 불, 밀리는 것, 바꿔 들기. 서버는 둘을 다르게 보내 화면만 관전자처럼 꾸미기도 한다
    int listedMode() const { const packet::PlayerInfo* info = myInfo(); return info ? info->gameMode : -1; }
    bool ghost() const { return listedMode() == 3; }
    bool flying = false, mayFly = false;
    float flySpeed = 0.05f, health = 20;
    bool replaying = false;     // 녹화를 다시 보는 중이다 (play_replay.cpp). 여기의 나는 내가 아니라 녹화한 사람이다
    bool dead() const { return health <= 0 && !replaying; }  // 내가 죽어서 할 수 없는 것이 있나
    // 시야각에 더 곱해지는 것 (AbstractClientPlayer.getFieldOfViewModifier). 직접 노는 쪽이 틱 전에 채운다
    float fovEffectScale = 1;    // 설정
    int drawingBow = 0;          // 활을 당긴 틱
    bool scoping = false;        // 망원경을 보는 중
    double zoom = 1;             // 줌 키로 당긴 배율. 바닐라에는 없다
    ViewTweaks tweaks;           // 애드온의 camera 가 화면에 시키는 것
    bool firstPerson = true;
    const PlayerPhysics* playerPhysics = nullptr;  // 직접 움직이는 동안의 수중 판정과 받친 블록
    int food = 20;
    std::map<std::string, int> effects;      // 나에게 걸린 효과: "minecraft:speed" -> 세기(0부터)
    float fovModifier(float partial) const { return mth::lerp(partial, oldFov, fov); }
    bool flat = false;                       // 완전한 평지 월드 (지평선과 공허 어둠의 높이)
    int seaLevel = 63;                       // 높이에 따른 기온이 본다 (비와 눈)
    std::optional<GlobalPos> spawn, lastDeath;     // 나침반과 만회 나침반이 가리키는 곳
    std::vector<packet::BlockEvent> blockEvents;   // 이번 틱에 처리할 것 (상자가 열림, 종이 울림)
    std::unordered_map<std::int64_t, int> cracks;  // 부서지는 중인 블록: World::packed(자리) -> 금 0~9. 여럿이 부수면 가장 많이 부순 것
    void destroyProgress(int id, BlockPos pos, int stage);

private:
    struct Mining { std::int64_t pos = 0; int stage = 0; std::int64_t since = 0; };
    std::map<int, Mining> mining;  // 부수는 엔티티 번호
    std::vector<packet::BlockEvent> nextEvents;
    bool running_ = true;
    std::uint64_t cameraLife = 0;  // SET_CAMERA 가 고른 그 몸. 같은 번호로 새로 나타난 것은 아니다
    int cameraId = -1, dying = 0;  // dying: 죽은 뒤로 흐른 틱
    bool receivedHealth = false;
    bool watchingSpectator = false;
    mutable EntitySize localSize{};
    mutable int sizeLife = -1, sizeData = -1, sizeLooks = -1;
    float targetFov() const;
    float eyeHeight = 0, oldEyeHeight = 0;
    float eyeTarget() const;  // 보는 엔티티의 자세에 맞는 눈높이. 틱마다 반씩 다가간다
    float fov = 1, oldFov = 1, walkSpeed = 0.1f;

    void play(const Packet& packet);
    void enter(const packet::SpawnInfo& info, int keep, bool newWorld);  // keep 비트 1 속성, 2 메타데이터
    void abilities();  // 게임 모드가 정하는 능력 (GameType.updatePlayerAbilities)
    void placeSelf(const packet::PlayerPosition& p);
    void refreshCrack(std::int64_t pos);
};

}  // namespace mc
