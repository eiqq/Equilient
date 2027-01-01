#pragma once
#include "pack.h"

#include <array>
#include <initializer_list>

namespace mc {

enum class SoundSource { MASTER, MUSIC, RECORDS, WEATHER, BLOCKS, HOSTILE, NEUTRAL, PLAYERS, AMBIENT, VOICE, UI };
enum class Attenuation { NONE, LINEAR };
using SoundPosition = std::array<double, 3>;
using SoundHandle = std::uint64_t;

struct SoundListener {
    SoundPosition position{}, forward{0, 0, -1}, up{0, 1, 0};
};

class SoundRandom {
    std::uint64_t state;
    unsigned next(int bits);
public:
    explicit SoundRandom(std::int64_t seed);
    int nextInt(int bound);
    float nextFloat();
};

struct SoundGuest {  // 애드온이 낸 소리에만 있는 것
    std::string caption;  // 자막. 비면 소리 표에 적힌 것
    float reach = 0;      // 들리는 거리. 0 이면 파일에 적힌 대로
};

struct SoundRequest {
    std::string id;
    SoundSource source = SoundSource::MASTER;
    SoundPosition position{};
    float volume = 1, pitch = 1;
    std::int64_t seed = 0;
    std::optional<float> fixedRange;
    Attenuation attenuation = Attenuation::LINEAR;
    bool relative = false, looping = false, canStartSilent = false;
    int loopDelay = 0;
    std::shared_ptr<const SoundGuest> guest;  // 있으면 애드온이 낸 소리: 서버와 차원 이동이 멈추지 않고, duck 이 줄이지 않고, 채널은 셋 가운데 하나까지만 쓴다
    // 게임 스레드에서 호출한다. 사라졌거나 소리를 내지 않는 엔티티면 nullopt.
    std::function<std::optional<SoundPosition>()> entity;
    std::function<float(SoundRandom&)> volumeSampler, pitchSampler;
    float range() const;  // 서버의 전송 거리. 클라이언트의 감쇠 거리는 파일마다 다르다.
};

struct SoundChoice {
    std::string file;  // 예: minecraft:sounds/random/click.ogg. 빈 문자열이면 재생하지 않는다.
    std::optional<std::string> subtitle;
    float volume = 1, pitch = 1;
    int distance = 16;
    bool stream = false, preload = false;
};

struct SoundPlayback {
    SoundHandle handle = 0;
    std::string id;
    SoundChoice sound;
    SoundSource source = SoundSource::MASTER;
    std::array<float, 3> position{};
    float gain = 0, pitch = 1, maxDistance = 0, subtitleRange = 0;
    float rolloff = 1, referenceDistance = 0;
    Attenuation attenuation = Attenuation::LINEAR;
    bool relative = false, loop = false, paused = false;
};

// 팩을 다시 읽을 때 로딩 스레드에서 만든다. 복사본도 같은 자원을 소유한다.
class SoundBank {
    struct Data;
    std::shared_ptr<const Data> data;
    friend class SoundEngine;
public:
    explicit SoundBank(Resources resources, std::vector<std::string> namespaces = {});
    explicit SoundBank(const std::vector<std::shared_ptr<Pack>>& packs);
    std::vector<std::string> events() const;
    SoundChoice choose(std::string_view id, std::int64_t seed) const;
};

struct SoundDevice {
    std::filesystem::path dll;  // 비우면 무음. 예: dev/natives/OpenAL.dll
    std::string name;
    bool hrtf = false;
    int silentChannels = 30;
    bool tape = false;          // 장치로 내지 않고 render 로 받는다. 시간도 받은 만큼만 간다
};
struct SoundLimits { int fixed, streaming; };

class SoundEngine {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit SoundEngine(SoundBank bank, SoundDevice device = {});
    ~SoundEngine();
    bool ready() const;
    std::string error() const;
    SoundLimits limits() const;
    struct Stats { int fixed = 0, streams = 0, buffers = 0; std::int64_t bytes = 0; };
    Stats stats() const;
    void restart(const SoundDevice& device);
    static constexpr int kTape = 48000;        // render 의 초당 표본. 왼쪽과 오른쪽이 번갈아 온다
    bool taping() const;
    std::vector<std::int16_t> render(int frames);  // tape 로 열었을 때: 다음 이만큼을 섞는다. 읽는 중인 소리를 기다린다. 못 하면 빈 것
    bool deviceChanged() const;                // 장치가 뽑혔거나 기본 장치가 바뀌었다. restart 하면 새 장치로 연다
    std::vector<std::string> devices() const;  // 고를 수 있는 장치
    void setListener(SoundListener listener);
    SoundListener listener() const;
    void setVolume(SoundSource source, float slider);
    void updateCategoryVolume(SoundSource source, float gain);
    SoundPlayback preview(const SoundRequest& request, const SoundChoice& sound) const;
    SoundHandle play(SoundRequest request, int delayTicks = 0);  // 0이면 시작하지 못함
    // 팩에 없는 소리(애드온의 것)를 맡긴다. 그 이름을 play 의 id 로 주면 소리 표에 없을 때 이 파일을 튼다. 빈 것을 주면 치운다. 프로그램 전체가 함께 본다
    static void offer(const std::string& file, std::string ogg);
    void tick(bool paused = false);
    void pauseAllExcept(std::initializer_list<SoundSource> except = {});
    void resume();
    void stop(std::optional<std::string_view> id = {}, std::optional<SoundSource> source = {});
    void stop(SoundHandle handle);
    bool active(SoundHandle handle) const;
    std::string_view selectedFile(SoundHandle handle) const;
    std::optional<SoundPlayback> playing(SoundHandle handle) const;
    std::vector<SoundPlayback> takeStarts();  // 무음 모드의 재생 기록
    void finish(SoundHandle handle);          // 무음 모드에서 버퍼 끝을 알린다
    // 애드온이 쓴다 (addons/lua/script_sound.cpp)
    enum class State { None, Playing, Lost };        // 끝났다(읽지 못한 것도), 나고 있다(읽는 중이어도), 팩을 다시 읽거나 장치가 바뀌어 사라졌다
    State state(SoundHandle handle) const;
    void change(SoundHandle handle, const std::function<void(SoundRequest&, bool& paused)>& edit);  // 나고 있는 소리의 자리, 크기, 높이를 고치고 멈춰 둔다
    void duck(SoundSource source, float factor);     // 게임의 소리를 설정과 따로 이만큼 줄인다. MASTER 는 모두
    void each(const std::function<void(SoundHandle, const SoundRequest&)>& visit) const;  // 지금 나는 게임의 소리
    std::vector<std::string> names() const;
    using Subtitle = std::function<void(const SoundPlayback&, const SoundPosition&)>;
    Subtitle onSubtitle;  // 자막은 OpenAL에 맞춰 반올림하기 전의 위치를 쓴다.
};

struct SoundInfo { std::uint64_t frames; int rate, channels; };
SoundInfo decodeSound(std::string_view ogg);  // 검사 전용. 끝까지 디코딩하므로 게임 스레드에서 호출하지 않는다.

}  // namespace mc
