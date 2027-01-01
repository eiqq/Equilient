#pragma once
#include "features.h"
#include "game.h"
#include "interaction.h"
#include "particles.h"
#include "physics.h"
#include "sound.h"
#include "version.h"

namespace mc {

class Ambience;
class EntityModels;
struct EntityCallbacks;

class Effects {
public:
    struct BlockSound {
        float volume = 1, pitch = 1;
        std::string destroy, step, place, hit, fall;
#if MC >= 260400
        std::string set;  // BlockState.getSounds 의 이름. 있으면 나머지 칸을 서버가 준 block_sound_set 에서 채운다. 소리가 없는 칸(Optional)은 비어 있다
#endif
    };
    // 모델과 팩은 ParticleEngine::bind, reload 로 먼저 연결한다.
    Effects(Game&, ParticleEngine&, SoundEngine&, const Interaction* = nullptr,
            const std::filesystem::path& data = "data", std::int64_t seed = 0);
    ~Effects();
    Effects(const Effects&) = delete;
    Effects& operator=(const Effects&) = delete;

    bool handle(int packet, Reader r);  // play, Game::handle 다음. SoundFeed 는 별도로 유지한다
    void interaction(const InteractionEvent&);
    void inventorySound(Inventory::Feedback);
    void restart();         // 세계에 방금 들어온 것처럼: 입자와 이어지던 소리, 세던 것을 비운다
    bool inPortal() const;  // 지난 이동 때 네더 차원문에 닿았다
    void triggerPortal(float pitch);
    void popBubble(int empty);
    void playerTick(const PlayerPhysics&);  // 이동 계산 직후, 내 엔티티로 결과를 옮기기 전에
    void tick();  // Game, PlayerControl 다음. SoundEngine::tick 도 여기서 한다
    void submit(Features&, const Camera&, float partial);
    const BlockSound& blockSound(int state) const;
    Ambience& ambience();
    void models(const Resources&, const EntityModels&, const EntityCallbacks&, int biomeBlend = 2);
    void shadows(const EntityCallbacks& of);  // 주워지는 아이템의 그림자. 프레임마다 submit 전에 부른다
    void blend(int radius);  // 놀면서 바이옴 혼합 반경을 바꿨다. 파편의 색에 쓴다

    std::array<const gpu::Texture*, 3> textures{};  // particles, blocks, items
    int weatherRadius = 10;
    std::function<void(const Nbt&)> onRecord;
    std::function<void(const SoundRequest&)> onSound;  // 팩에서 파일을 고르기 전의 값

private:
    Game& game;
    SoundEngine& sound;
    ParticleEngine& particles;
    const Interaction* play;
    LegacyRandom soundRandom;
    std::vector<BlockSound> blockSounds;
    struct Binding;
    std::unique_ptr<Binding> binding;
    struct PlayerSounds;
    std::shared_ptr<PlayerSounds> ps;
    struct EntitySounds;
    std::shared_ptr<EntitySounds> es;

    void sync();
    void predictedBlock(Int3, int state);
    void playerParticles(Entity&);
    bool localMotion(ParticleEngine::Entity* out = nullptr) const;
    void initPlayer(const std::filesystem::path& data);
    const ItemStack& consumingItem() const;
    void finishedUse();
    void resetPlayer();
    void initEntities(const std::filesystem::path& data);
    void resetEntitySounds();
    bool entityPacket(int packet, Reader r);
    void entitySounds(const Entity& e);
    void finishEntitySounds();
    SoundSource entitySource(int type) const;
    void boundUseSound(const InteractionEvent&);
    std::int64_t nextSeed();
    SoundHandle start(SoundRequest request, int delay = 0);
    void emit(std::string id, SoundSource source, Double3 pos, float volume, float pitch, bool delay = false, bool relative = false);
};

}  // namespace mc
