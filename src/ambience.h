#pragma once
#include "game.h"
#include "sound.h"

namespace mc {

class Ambience {
public:
    enum class Frequency { Default, Frequent, Constant };
    struct Music {
        std::string id;
        int minDelay = 0, maxDelay = 0;
        bool replace = false;
    };
    Ambience(const Game&, SoundEngine&, std::int64_t seed = 0);
    ~Ambience();
    bool handle(int packet, Reader r);
    void underwater(bool wet);  // 이번 틱의 PlayerPhysics::underWater. 생략하면 엔티티의 눈으로 판정
    void camera(Double3 position);  // 음악과 엔드 섬광은 직전에 그린 화면의 눈을 쓴다
    void tick();                // SoundEngine::tick 직전에
    void lightning(const Entity&);  // 소리를 내는 번개의 첫 틱
    void clear();

    void setFrequency(Frequency);  // 첫 틱 전에는 초기 설정. 플레이 도중 바꾸면 다음 곡까지의 시간을 다시 뽑는다
    void stopMusic();
    void setVolume(SoundSource, float slider);
    float moodiness() const;
    float loopVolume(std::string_view id) const;
    float musicGain() const;
    int musicDelay() const;
    std::string_view currentMusic() const;
    SoundHandle currentHandle() const;
    std::string currentFile() const;  // 지금 나오는 음악의 파일 (minecraft:music/game/calm1). 없으면 빈 글자
    std::optional<Music> screenMusic;
    bool loading = false;

    std::vector<std::pair<Particle, float>> ambient(Int3) const;
    Particle dripstone(Int3) const;
    bool fireflySounds(Int3) const;
    bool evaporates(Int3) const;
    bool creaking(Int3) const;

    LegacyRandom* levelRandom = nullptr;  // ParticleEngine과 같은 월드 난수
    std::function<void(const SoundRequest&)> onSound;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
