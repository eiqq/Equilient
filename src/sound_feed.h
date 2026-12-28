#pragma once
// 서버가 보낸 소리를 튼다 (ClientPacketListener.handleSoundEvent 등, EntityBoundSoundInstance)
#include "game.h"
#include "sound.h"

namespace mc {

class SoundFeed {
public:
    SoundFeed(const Game& game, SoundEngine& engine) : game(game), engine(engine) {}
    bool handle(int packet, Reader r);  // 게임 단계 패킷. 소리에 관한 것이 아니면 거짓
    void listen(const Camera& camera);  // 프레임마다

private:
    const Game& game;
    SoundEngine& engine;
};

}  // namespace mc
