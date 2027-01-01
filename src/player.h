#pragma once
// 내 플레이어: 키와 마우스로 움직이고 서버에 알린다 (LocalPlayer.tick, sendChanges). 움직임의 계산은 physics.h
#include "connection.h"
#include "game.h"
#include "interaction.h"
#include "physics.h"

namespace mc {

struct RecordedBody;
class PlayerControl : private PhysicsWorld {
public:
    PlayerControl(Game& game, const std::filesystem::path& data);
    static constexpr float kTurn = 0.15f;              // 마우스 거리 1 이 도는 각도
    void turn(double dx, double dy);                   // Entity.turn. 마우스 거리에 감도를 곱한 값
    const PlayerPhysics& body() const { return physics; }
    bool shiftDown() const { return life == game.lives && (lastKeys & PlayerPhysics::Shift); }
    void tick(Connection& net, std::uint8_t keys, const Interaction& play);  // Game::tick 다음에. keys 는 PlayerPhysics::Key 의 합
    void mirror(const RecordedBody& body);             // 다시 보기: tick 대신. 셈하지 않고 적힌 자리와 자세로 옮긴다
    static double mouseScale(double sensitivity);      // MouseHandler.turnPlayer
    bool struck(Entity& target, int attackTicks);      // 밀치기를 적용하고 치명타인지 돌려준다
    void riptide(float strength);                      // 급류 삼지창을 놓았다
    bool autoJump = false;                             // 설정
    int sprintWindow = 7;
    std::function<void(const PlayerPhysics&)> moved;   // 움직임을 셈한 직후, 내 엔티티로 옮기기 전 (발소리와 입자)
    std::vector<Box> obstacles() const;                // F3 의 충돌 상자: 6칸 안에서 부딪히는 것
    std::vector<std::pair<int, Bytes>> riding;         // 이번 틱에 탈것이 보낼 것 (MotionContext::send). 바닐라의 차례에 맞춰 tick 이 보낸다

private:
    Game& game;
    BlockPhysics table;
    int tagRevision = 0;
    PlayerPhysics physics;
    int life = -1;
    enum Contact { Boat = 1, Shulker = 2, Ghast = 4, Living = 8, HurtClient = 16 };
    std::vector<unsigned char> contacts;
    std::uint8_t lastKeys = 0;

    int block(int x, int y, int z) const override { return game.world.block(x, y, z); }
    bool loaded(int x, int z) const override { return game.world.loaded(x >> 4, z >> 4); }
    int minY() const override { return game.world.dimension().minY; }
    bool fastLava() const override { return game.world.dimension().fastLava; }
#if MC >= 260400
    bool swimmable(int fluid) const override { return game.registries.tagged("minecraft:fluid", "swimmable", game.registries.id("minecraft:fluid", fluid == 1 ? "water" : "lava")); }
#endif
    PhysicsBox border() const override;
    std::vector<PhysicsBox> movingPiston(int x, int y, int z) const override { return game.world.pistonShape({x, y, z}); }
    void beforeSend(PlayerPhysics& player) const override;
    std::vector<PhysicsBox> entities(const PhysicsBox& near) const override;
    bool spinHit(const PhysicsBox& near) const override;
    std::vector<PhysicsVec> pushers(const PhysicsBox& near) const override;
    void send(Connection& net, const PhysicsEvent& e) const;
    void heed(const Entity& me);  // 서버가 돌려준 상태를 받아들인다 (바닐라에서는 몸의 상태가 곧 메타데이터다)
    void show(Entity& me) const;  // 자세와 상태를 메타데이터에 적는다 (LocalPlayer 는 서버를 기다리지 않는다)
};

}  // namespace mc
