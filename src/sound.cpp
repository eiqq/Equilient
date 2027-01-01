#include "sound.h"
#include "log.h"
#include "addons/addon_api.h"

#include "json.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#pragma warning(push, 0)
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_INTEGER_CONVERSION
#define STB_VORBIS_NO_COMMENTS
#include "../third_party/stb/stb_vorbis.c"
#pragma warning(pop)

namespace mc {

SoundRandom::SoundRandom(std::int64_t seed) : state(std::uint64_t(seed) ^ 25214903917ull) {}
unsigned SoundRandom::next(int bits) {
    state = (state * 25214903917ull + 11) & ((1ull << 48) - 1);
    return unsigned(state >> (48 - bits));
}
int SoundRandom::nextInt(int bound) {
    if (bound <= 0) throw std::invalid_argument("잘못된 소리 가중치");
    const unsigned n = unsigned(bound);
    if (!(n & (n - 1))) return int((std::uint64_t(n) * next(31)) >> 31);
    for (;;) {
        const unsigned x = next(31), m = x % n;
        if (x - m + (n - 1) <= INT_MAX) return int(m);
    }
}
float SoundRandom::nextFloat() { return float(next(24)) * 0x1p-24f; }

float SoundRequest::range() const { return fixedRange.value_or(volume > 1 ? volume * 16 : 16); }

namespace {
struct Variant {
    SoundChoice sound;
    std::string target;
    int weight = 1;
};
struct Event {
    std::optional<std::string> subtitle;
    std::vector<Variant> variants;
    int total = -1;
};
using Events = std::unordered_map<std::string, Event>;

bool flag(const Json& j, const char* name) {
    const Json* value = j.find(name);
    if (!value || value->is(Json::Type::Number)) return false;
    if (value->is(Json::Type::String)) return _stricmp(value->string().c_str(), "true") == 0;
    return value->boolean();
}

Variant variant(const Json& j) {
    Variant v;
    auto& s = v.sound;
    const bool simple = j.is(Json::Type::String);
    const auto [ns, path] = splitId(simple ? j.string() : j.at("name").string());
    if (!validNamespace(ns) || !validPath(path)) throw JsonError("소리 이름 오류");
    if (!simple) {
        // 26.3 등록기는 숫자만 받는다. event 참조가 MultipliedFloats를 만든다.
        s.volume = j.f32("volume", 1);
        s.pitch = j.f32("pitch", 1);
        v.weight = j.integer("weight", 1);
        if (s.volume <= 0 || s.pitch <= 0 || v.weight <= 0) throw JsonError("소리 값 오류");
        s.stream = flag(j, "stream");
        s.preload = flag(j, "preload");
        s.distance = j.integer("attenuation_distance", 16);
        const auto type = j.string("type", "file");
        if (type == "event") v.target = ns + ":" + path;
        else if (type != "file") throw JsonError("소리 종류 오류");
    }
    if (v.target.empty()) s.file = ns + ":sounds/" + path + ".ogg";
    return v;
}

void merge(Events& events, const std::vector<std::string>& files, const std::string& ns, const std::string& json) {
    const Json root = Json::first(json);
    struct Registration { std::string id; Event event; bool replace; };
    std::vector<Registration> parsed;
    std::set<std::string> seen;
    for (const auto& [key, j] : root.fields()) {
        if (!j.is(Json::Type::Object) || !seen.insert(key).second) throw JsonError("소리 등록 오류");
        Event event;
        if (const auto* sub = j.find("subtitle")) event.subtitle = sub->word();
        if (const auto* sounds = j.find("sounds")) {
            for (const auto& item : sounds->items()) {
                Variant v = variant(item);
                if (!v.target.empty() || std::binary_search(files.begin(), files.end(), v.sound.file))
                    event.variants.push_back(std::move(v));
            }
        }
        parsed.push_back({key, std::move(event), flag(j, "replace")});
    }
    // 한 문서의 역직렬화가 끝난 뒤에만 등록한다. 덧붙일 때는 기존 자막을 유지한다.
    for (auto& r : parsed) {
        if (!validPath(r.id)) break;
        auto [it, added] = events.try_emplace(ns + ":" + r.id);
        if (added || r.replace) it->second = std::move(r.event);
        else for (auto& v : r.event.variants) it->second.variants.push_back(std::move(v));
    }
}

int weigh(Events& events, Event& event, int depth = 0) {
    if (event.total >= 0) return event.total;
    if (depth >= 256) return 0;
    event.total = 0;  // 순환 참조로 재귀가 끝나지 않는 일을 막는다.
    unsigned sum = 0;
    for (auto& v : event.variants) {
        if (!v.target.empty()) {
            auto it = events.find(v.target);
            v.weight = it == events.end() ? 0 : weigh(events, it->second, depth + 1);
        }
        sum += unsigned(v.weight);
    }
    return event.total = sum <= INT_MAX ? int(sum) : 0;
}

SoundChoice selectSound(const Events& events, const Event& event, SoundRandom& random, int depth) {
    if (event.total <= 0 || depth >= 256) return {};
    int index = random.nextInt(event.total);
    for (const auto& v : event.variants) {
        if ((index -= v.weight) >= 0) continue;
        if (v.target.empty()) return v.sound;
        SoundChoice s = selectSound(events, events.at(v.target), random, depth + 1);
        s.volume *= v.sound.volume;
        s.pitch *= v.sound.pitch;
        s.stream |= v.sound.stream;
        return s;
    }
    return {};
}

}  // namespace

struct SoundBank::Data {
    Resources resources;
    Events events;
    std::set<std::string> preloads;

    Data(Resources packs, const std::vector<std::string>& namespaces) : resources(std::move(packs)) {
        const auto files = resources.list("sounds", ".ogg");
        std::set<std::string> all(namespaces.begin(), namespaces.end());
        // 다른 팩의 파일만 가리키는 이름공간도 있다.
        for (const auto& id : resources.list("", "sounds.json")) {
            auto [ns, path] = splitId(id);
            if (path == "sounds.json") all.insert(std::move(ns));
        }
        for (const auto& ns : all) {
            if (!validNamespace(ns)) continue;
            for (const auto& json : resources.readStack(ns + ":sounds.json")) {
                try { merge(events, files, ns, json); }
                catch (const JsonError&) {}  // 잘못된 팩 하나가 다음 팩까지 막지는 않는다.
            }
        }
        for (auto& entry : events) {
            weigh(events, entry.second);
            for (const auto& v : entry.second.variants)
                if (v.target.empty() && v.sound.preload) preloads.insert(v.sound.file);
        }
    }
    SoundChoice choose(const std::string& id, SoundRandom& random) const {
        const auto it = events.find(id);
        if (it == events.end()) return {};
        SoundChoice result;
#if MC < 260400
        if (id != "minecraft:intentionally_empty")
#endif
            result = selectSound(events, it->second, random, 0);
        result.subtitle = it->second.subtitle;
        return result;
    }
};

SoundBank::SoundBank(Resources r, std::vector<std::string> ns) : data(std::make_shared<Data>(std::move(r), ns)) {}
SoundBank::SoundBank(const std::vector<std::shared_ptr<Pack>>& packs) : SoundBank(Resources(packs)) {}
SoundChoice SoundBank::choose(std::string_view id, std::int64_t seed) const {
    SoundRandom random(seed);
    return data->choose(fullId(id), random);
}
std::vector<std::string> SoundBank::events() const {
    std::vector<std::string> ids;
    for (const auto& pair : data->events) ids.push_back(pair.first);
    std::sort(ids.begin(), ids.end());
    return ids;
}

namespace {
using Pcm = std::vector<short>;
using namespace std::chrono_literals;

// SoundEngine::offer 로 맡긴 파일들. 푸는 스레드도 읽는다
struct Offered {
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<const std::string>> files;
    std::shared_ptr<const std::string> find(const std::string& file) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = files.find(file);
        return it == files.end() ? nullptr : it->second;
    }
};
Offered& offered() {
    static Offered all;
    return all;
}

class Vorbis {
    std::string bytes;
    std::vector<char> room;  // 애드온의 소리만: stb 가 쓰는 메모리를 여기에 가둔다. 작은 머리가 수 GB 의 표를 달라고 할 수 있다. decoder 보다 늦게 없어져야 한다
    std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> decoder{nullptr, stb_vorbis_close};
    std::array<float, 8192> samples;
    std::int64_t left = INT64_MAX;  // 더 풀어도 되는 프레임
public:
    int channels, rate;
    std::int64_t length;

    explicit Vorbis(std::string data, bool guest = false) : bytes(std::move(data)), room(guest ? 4u << 20 : 0) {
        if (bytes.empty() || bytes.size() > INT_MAX) throw std::runtime_error("Ogg 크기 오류");
        // stb가 열 때마다 공용 CRC 표를 쓰므로 마지막 페이지를 찾을 때까지 직렬화한다.
        static std::mutex crc;
        std::lock_guard<std::mutex> lock(crc);
        const stb_vorbis_alloc within{room.data(), int(room.size())};
        decoder.reset(stb_vorbis_open_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), nullptr, guest ? &within : nullptr));
        if (!decoder) throw std::runtime_error("Vorbis 열기 실패");
        const auto info = stb_vorbis_get_info(decoder.get());
        channels = info.channels;
        rate = int(info.sample_rate);
        length = stb_vorbis_stream_length_in_samples64(decoder.get());
        if (channels < 1 || channels > 2 || rate <= 0 || length <= 0) throw std::runtime_error("Vorbis 형식 오류");
        // 애드온의 소리: 4 MB 의 파일이 적힌 길이보다 길게, 몇 GB 로 풀리지 않게. 10분까지 (docs/ADDONS.md)
        if (guest && (rate > 192000 || length > 600LL * rate)) throw std::runtime_error("Vorbis 형식 오류");
        if (guest) left = length;
    }

    bool read(Pcm& out, int frames) {
        out.clear();
        while (frames > 0 && left > 0) {
            const int count = int(std::min<std::int64_t>({frames, std::int64_t(samples.size()) / channels, left}));
            const int n = stb_vorbis_get_samples_float_interleaved(decoder.get(), channels, samples.data(), count * channels);
            if (stb_vorbis_get_error(decoder.get())) throw std::runtime_error("Vorbis 디코딩 실패");
            // ChunkedSampleByteBuf는 반올림하지 않고 0 방향으로 자른다.
            for (int i = 0; i < n * channels; ++i)
                out.push_back(short(std::clamp(samples[i] * 32767.5f - .5f, -32768.f, 32767.f)));
            frames -= n, left -= n;
            if (n < count) break;
        }
        return !out.empty();
    }
    bool rewind() {
        if (!room.empty()) left = length;
        return stb_vorbis_seek_start(decoder.get()) != 0;
    }
};
}  // namespace

SoundInfo decodeSound(std::string_view ogg) {
    Vorbis decoder{std::string(ogg)};
    SoundInfo info{0, decoder.rate, decoder.channels};
    Pcm pcm;
    while (decoder.read(pcm, 16384)) info.frames += pcm.size() / decoder.channels;
    return info;
}

namespace {
struct Chunk {
    Pcm pcm;
    int rate = 0, channels = 0;
    std::shared_ptr<Vorbis> stream;
    unsigned buffer = 0;
};
using Audio = std::shared_ptr<Chunk>;
using Decode = std::future<Audio>;

// 읽기와 디코딩은 OpenAL 작업도 기다리게 하지 않는다. 재생 중인 소리를 미리 읽기보다 우선한다.
struct CacheStats {
    std::atomic<int> count{0};
    std::atomic<std::int64_t> bytes{0};
};

class DecodeQueue {
    Resources resources;
    CacheStats& stats;
    std::unordered_map<std::string, Audio> cache;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::packaged_task<Audio()>> work;
    bool quit = false;
    std::thread worker;

    void run() {
        for (;;) {
            std::packaged_task<Audio()> task;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return quit || !work.empty(); });
                if (quit) return;
                task = std::move(work.front());
                work.pop_front();
            }
            task();
        }
    }

    Audio read(const std::string& file, bool streaming, bool loop, std::shared_ptr<Vorbis> decoder, bool preload) {
        if (!decoder) {
            const auto it = cache.find(file);
            if (!streaming && it != cache.end()) return it->second;
            const auto given = offered().find(file);
            auto bytes = given ? std::optional<std::string>(*given) : resources.read(file);
            if (!bytes) throw std::runtime_error("Ogg 없음");
            decoder = std::make_shared<Vorbis>(std::move(*bytes), given != nullptr);
        }
        auto chunk = std::make_shared<Chunk>();
        chunk->channels = decoder->channels;
        chunk->rate = decoder->rate;
        // stream 표시가 없는 긴 곡도 PCM 전체를 쌓지 않는다. 풀은 원래 표시대로 고른다.
        if (streaming || (!preload && decoder->length > 4LL * decoder->rate)) {
            if (!decoder->read(chunk->pcm, decoder->rate) && loop && decoder->rewind())
                decoder->read(chunk->pcm, decoder->rate);
            chunk->stream = std::move(decoder);
        } else {
            decoder->read(chunk->pcm, INT_MAX);
            cache[file] = chunk;
            stats.bytes += std::int64_t(chunk->pcm.size() * sizeof(short));
            ++stats.count;
        }
        return chunk;
    }
public:
    DecodeQueue(Resources r, CacheStats& counters) : resources(std::move(r)), stats(counters), worker([this] { run(); }) {}
    ~DecodeQueue() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            quit = true;
        }
        wake.notify_one();
        worker.join();
    }
    Decode request(const std::string& file, bool stream, bool loop, std::shared_ptr<Vorbis> decoder = {}, bool preload = false) {
        std::packaged_task<Audio()> task([=] { return read(file, stream, loop, decoder, preload); });
        auto result = task.get_future();
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (preload) work.push_back(std::move(task));
            else work.push_front(std::move(task));
        }
        wake.notify_one();
        return result;
    }
};

SoundLimits poolSizes(int mono) {
    mono = std::max(mono, 0);
    const int streaming = std::clamp(int(std::sqrt(float(mono))), 2, 8);
    return {std::clamp(mono - streaming, 8, 255), streaming};
}

constexpr int AL_SOURCE_DISTANCE_MODEL = 0x200, AL_SOURCE_RELATIVE = 0x202;
constexpr int AL_PITCH = 0x1003, AL_POSITION = 0x1004, AL_LOOPING = 0x1007, AL_BUFFER = 0x1009;
constexpr int AL_GAIN = 0x100A, AL_ORIENTATION = 0x100F, AL_SOURCE_STATE = 0x1010;
constexpr int AL_PLAYING = 0x1012, AL_STOPPED = 0x1014, AL_BUFFERS_PROCESSED = 0x1016;
constexpr int AL_REFERENCE_DISTANCE = 0x1020, AL_ROLLOFF_FACTOR = 0x1021, AL_MAX_DISTANCE = 0x1023;
constexpr int AL_FORMAT_MONO16 = 0x1101, AL_FORMAT_STEREO16 = 0x1103;
constexpr int AL_DISTANCE_MODEL = 0xD000, AL_LINEAR_DISTANCE = 0xD003;
constexpr int ALC_ATTRIBUTES_SIZE = 0x1002, ALC_ALL_ATTRIBUTES = 0x1003, ALC_MONO_SOURCES = 0x1010;
constexpr int ALC_HRTF_SOFT = 0x1992, ALC_NUM_HRTF_SPECIFIERS_SOFT = 0x1994;
constexpr int ALC_HRTF_ID_SOFT = 0x1996, ALC_OUTPUT_LIMITER_SOFT = 0x199A;
constexpr int ALC_FREQUENCY = 0x1007, ALC_FORMAT_CHANNELS_SOFT = 0x1990, ALC_FORMAT_TYPE_SOFT = 0x1991, ALC_STEREO_SOFT = 0x1501, ALC_SHORT_SOFT = 0x1402;
constexpr int ALC_DEFAULT_ALL_DEVICES_SPECIFIER = 0x1012, ALC_ALL_DEVICES_SPECIFIER = 0x1013, ALC_CONNECTED = 0x313;

struct Devices {  // DeviceList
    std::string standard;           // 윈도우의 기본 장치
    std::vector<std::string> all;
    bool has(const std::string& name) const { return std::find(all.begin(), all.end(), name) != all.end(); }
    bool operator==(const Devices& o) const { return standard == o.standard && all == o.all; }
};

struct OpenAL {
    HMODULE dll = nullptr;
    void *device = nullptr, *context = nullptr;
    template<class F> void bind(F& f, const char* name) {
        const auto proc = GetProcAddress(dll, name);
        if (!proc) throw std::runtime_error(name);
        static_assert(sizeof(f) == sizeof(proc));
        std::memcpy(&f, &proc, sizeof f);
    }
    void* (*alcOpenDevice)(const char*) = nullptr;
    char (*alcCloseDevice)(void*) = nullptr;
    void* (*alcCreateContext)(void*, const int*) = nullptr;
    void (*alcDestroyContext)(void*) = nullptr;
    char (*alcSetThreadContext)(void*) = nullptr;  // 뒤에 있는 세션도 제 엔진으로 소리를 낸다. 프로그램에 하나뿐인 alcMakeContextCurrent 로는 서로 빼앗는다
    void (*alcGetIntegerv)(void*, int, int, int*) = nullptr;
    char (*alIsExtensionPresent)(const char*) = nullptr;
    char (*alcIsExtensionPresent)(void*, const char*) = nullptr;
    const char* (*alcGetString)(void*, int) = nullptr;
    void* (*alcLoopbackOpenDeviceSOFT)(const char*) = nullptr;
    void (*alcRenderSamplesSOFT)(void*, void*, int) = nullptr;
    std::string current;            // 지금 연 장치의 이름
    bool notices = false;           // 장치가 뽑힌 것을 알려 준다
    void (*alEnable)(int) = nullptr;
    int (*alGetError)() = nullptr;
    void (*alListener3f)(int, float, float, float) = nullptr;
    void (*alListenerfv)(int, const float*) = nullptr;
    void (*alGenSources)(int, unsigned*) = nullptr;
    void (*alDeleteSources)(int, const unsigned*) = nullptr;
    void (*alSourcei)(unsigned, int, int) = nullptr;
    void (*alSourcef)(unsigned, int, float) = nullptr;
    void (*alSourcefv)(unsigned, int, const float*) = nullptr;
    void (*alGetSourcei)(unsigned, int, int*) = nullptr;
    void (*alSourcePlay)(unsigned) = nullptr;
    void (*alSourcePause)(unsigned) = nullptr;
    void (*alSourceStop)(unsigned) = nullptr;
    void (*alGenBuffers)(int, unsigned*) = nullptr;
    void (*alDeleteBuffers)(int, const unsigned*) = nullptr;
    void (*alBufferData)(unsigned, int, const void*, int, int) = nullptr;
    void (*alSourceQueueBuffers)(unsigned, int, const unsigned*) = nullptr;
    void (*alSourceUnqueueBuffers)(unsigned, int, unsigned*) = nullptr;

    ~OpenAL() {
        if (context) {
            alcSetThreadContext(nullptr);
            alcDestroyContext(context);
        }
        if (device) alcCloseDevice(device);
        if (dll) FreeLibrary(dll);
    }
    void check() const {
        if (const int code = alGetError()) throw std::runtime_error("OpenAL " + std::to_string(code));
    }

    Devices devices() const {
        Devices d;
        if (const char* s = alcGetString(nullptr, ALC_ALL_DEVICES_SPECIFIER)) for (; *s; s += std::strlen(s) + 1) d.all.emplace_back(s);
        if (const char* s = alcGetString(nullptr, ALC_DEFAULT_ALL_DEVICES_SPECIFIER)) d.standard = s;
        return d;
    }
    bool unplugged() const {
        int connected = 1;
        if (notices) alcGetIntegerv(device, ALC_CONNECTED, 1, &connected);
        return !connected;
    }

    int open(const SoundDevice& options) {
        dll = LoadLibraryW(std::filesystem::absolute(options.dll).c_str());
        if (!dll) throw std::runtime_error("OpenAL DLL 열기 실패");
#define BIND_AL(name) bind(name, #name)
        BIND_AL(alcOpenDevice); BIND_AL(alcCloseDevice); BIND_AL(alcCreateContext); BIND_AL(alcDestroyContext);
        BIND_AL(alcSetThreadContext); BIND_AL(alcGetIntegerv); BIND_AL(alIsExtensionPresent);
        BIND_AL(alcIsExtensionPresent); BIND_AL(alcGetString);
        BIND_AL(alEnable); BIND_AL(alGetError); BIND_AL(alListener3f); BIND_AL(alListenerfv);
        BIND_AL(alGenSources); BIND_AL(alDeleteSources); BIND_AL(alSourcei); BIND_AL(alSourcef);
        BIND_AL(alSourcefv); BIND_AL(alGetSourcei); BIND_AL(alSourcePlay); BIND_AL(alSourcePause); BIND_AL(alSourceStop);
        BIND_AL(alGenBuffers); BIND_AL(alDeleteBuffers); BIND_AL(alBufferData);
        BIND_AL(alSourceQueueBuffers); BIND_AL(alSourceUnqueueBuffers);
        if (options.tape) {
            BIND_AL(alcLoopbackOpenDeviceSOFT); BIND_AL(alcRenderSamplesSOFT);
            device = alcLoopbackOpenDeviceSOFT(nullptr);
        } else if (!options.name.empty()) device = alcOpenDevice(options.name.c_str());
#undef BIND_AL
        if (!device && !options.tape) device = alcOpenDevice(nullptr);
        if (!device) throw std::runtime_error("OpenAL 장치 없음");
        if (const char* name = alcGetString(device, ALC_ALL_DEVICES_SPECIFIER)) current = name;
        logFile("OpenAL initialized on device %s", current.c_str());
        notices = alcIsExtensionPresent(device, "ALC_EXT_disconnect");
        int hrtfs = 0;
        alcGetIntegerv(device, ALC_NUM_HRTF_SPECIFIERS_SOFT, 1, &hrtfs);
        const int attributes[] = {ALC_HRTF_SOFT, options.hrtf ? 1 : 0, ALC_HRTF_ID_SOFT, 0, ALC_OUTPUT_LIMITER_SOFT, 1,
                                  options.tape ? ALC_FORMAT_CHANNELS_SOFT : 0, ALC_STEREO_SOFT, ALC_FORMAT_TYPE_SOFT, ALC_SHORT_SOFT, ALC_FREQUENCY, SoundEngine::kTape, 0};
        context = alcCreateContext(device, attributes + (hrtfs > 0 ? 0 : 4));
        if (!context || !alcSetThreadContext(context)) throw std::runtime_error("OpenAL 컨텍스트 오류");
        if (!alIsExtensionPresent("AL_EXT_source_distance_model") || !alIsExtensionPresent("AL_EXT_LINEAR_DISTANCE"))
            throw std::runtime_error("OpenAL 거리 모델 없음");
        alEnable(AL_SOURCE_DISTANCE_MODEL);
        check();
        int size = 0;
        alcGetIntegerv(device, ALC_ATTRIBUTES_SIZE, 1, &size);
        std::vector<int> attrs(std::size_t(size), 0);
        if (size > 0) alcGetIntegerv(device, ALC_ALL_ATTRIBUTES, size, attrs.data());
        for (int i = 0; i + 1 < size && attrs[i]; i += 2)
            if (attrs[i] == ALC_MONO_SOURCES) return attrs[i + 1];
        return 30;
    }
    void listen(const SoundListener& t) {
        alListener3f(AL_POSITION, float(t.position[0]), float(t.position[1]), float(t.position[2]));
        const float orientation[] = {float(t.forward[0]), float(t.forward[1]), float(t.forward[2]),
                                     float(t.up[0]), float(t.up[1]), float(t.up[2])};
        alListenerfv(AL_ORIENTATION, orientation);
        check();
    }
    int get(unsigned source, int param) {
        int value = 0;
        alGetSourcei(source, param, &value);
        return value;
    }
    void parameters(unsigned source, const SoundPlayback& p) {
        alSourcef(source, AL_PITCH, p.pitch);
        alSourcef(source, AL_GAIN, p.gain);
        const bool linear = p.attenuation == Attenuation::LINEAR;
        alSourcei(source, AL_DISTANCE_MODEL, linear ? AL_LINEAR_DISTANCE : 0);
        if (linear) {
            alSourcef(source, AL_MAX_DISTANCE, p.maxDistance);
            alSourcef(source, AL_ROLLOFF_FACTOR, p.rolloff);
            alSourcef(source, AL_REFERENCE_DISTANCE, p.referenceDistance);
        }
        alSourcefv(source, AL_POSITION, p.position.data());
        alSourcei(source, AL_SOURCE_RELATIVE, p.relative);
        check();
    }
};

struct Control {
    std::atomic<bool> stopped{false}, cancel{false}, started{false};
    std::mutex mutex;
    std::optional<SoundPlayback> pending;

    void update(const SoundPlayback& p) {
        std::lock_guard<std::mutex> lock(mutex);
        pending = p;
    }
    bool poll(SoundPlayback& p) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!pending) return false;
        p = std::move(*pending);
        pending.reset();
        return true;
    }
};

struct Channel {
    std::shared_ptr<Control> control;
    SoundPlayback p;
    unsigned source = 0;
    std::vector<unsigned> queued;
    Decode pending;
    std::shared_ptr<Vorbis> stream;
    bool attached = false;

    explicit Channel(std::shared_ptr<Control> c) : control(std::move(c)) {}
    bool hungry() const { return pending.valid() && (!control->started || queued.size() < 3); }  // 읽는 중인 것이 와야 제때 난다
    void release(OpenAL& al) {
        if (source) {
            al.alSourceStop(source);
            al.alDeleteSources(1, &source);
            if (!queued.empty()) al.alDeleteBuffers(int(queued.size()), queued.data());
            al.alGetError();
        }
        control->stopped = true;
    }

    bool update(OpenAL& al, DecodeQueue& queue, std::vector<unsigned>& buffers) {
        if (control->cancel) return false;
        if (!source) {
            al.alGenSources(1, &source);
            al.check();
            control->poll(p);
            al.parameters(source, p);
            pending = queue.request(p.sound.file, p.sound.stream, p.loop);
        } else if (control->poll(p)) {
            al.parameters(source, p);
        }
        if (!queued.empty()) {
            int count = al.get(source, AL_BUFFERS_PROCESSED);
            while (count-- > 0) {
                unsigned b = 0;
                al.alSourceUnqueueBuffers(source, 1, &b);
                al.alDeleteBuffers(1, &b);
                al.check();
                queued.erase(queued.begin());
            }
        }

        if (pending.valid() && pending.wait_for(0ms) == std::future_status::ready) {
            auto chunk = pending.get();
            stream = chunk->stream;
            unsigned& buffer = chunk->buffer;
            if (!buffer && !chunk->pcm.empty()) {
                al.alGenBuffers(1, &buffer);
                al.check();
                (stream ? queued : buffers).push_back(buffer);
                al.alBufferData(buffer, chunk->channels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16, chunk->pcm.data(),
                                int(chunk->pcm.size() * sizeof(short)), chunk->rate);
                al.check();
                Pcm{}.swap(chunk->pcm);
            }
            if (!buffer) {
                stream.reset();
                if (!attached) return false;
            } else {
                if (stream) al.alSourceQueueBuffers(source, 1, &buffer);
                else {
                    al.alSourcei(source, AL_LOOPING, p.loop);
                    al.alSourcei(source, AL_BUFFER, int(buffer));
                }
                al.check();
                attached = true;
            }
        }
        if (stream && queued.size() < 4 && !pending.valid())
            pending = queue.request(p.sound.file, true, p.loop, stream);

        if (!attached || (!control->started && stream && queued.size() < 4)) return true;
        const int state = al.get(source, AL_SOURCE_STATE);
        if (control->started && state == AL_STOPPED && !stream && queued.empty()) return false;
        if (p.paused) {
            if (state == AL_PLAYING) al.alSourcePause(source);
        } else if (state != AL_PLAYING && (!stream || !queued.empty())) {
            al.alSourcePlay(source);
            al.check();
            control->started = true;
        }
        return true;
    }
};

class Mixer {
    std::mutex mutex;
    std::condition_variable wake;
    bool quit = false;
    std::vector<std::shared_ptr<Control>> incoming;
    std::optional<SoundListener> listener = SoundListener{};
    std::string problem;
    int wanted = 0;  // render 가 기다리는 표본
    std::vector<std::int16_t> taped;
    std::condition_variable done;
    Devices seen;
    std::thread worker;

    // SoundEngine.shouldChangeDevice: 뽑혔거나, 기본 장치가 바뀌었거나, 고른 장치가 다시 꽂혔다
    bool shouldReopen(const OpenAL& al, const SoundDevice& wanted, std::future<Devices>& probing) {
        if (al.unplugged()) return true;
        if (!probing.valid()) probing = std::async(std::launch::async, [&al] { return al.devices(); });  // 장치를 훑는 데 몇십 ms 가 걸리기도 한다
        if (probing.wait_for(0ms) != std::future_status::ready) return false;
        Devices now = probing.get();
        const bool same = now == seen;
        {
            std::lock_guard<std::mutex> lock(mutex);
            seen = now;
        }
        if (same) return false;
        if (!now.has(al.current)) return true;
        return wanted.name.empty() ? al.current != now.standard : al.current != wanted.name && now.has(wanted.name);
    }

    void fail(std::string message) {
        std::lock_guard<std::mutex> lock(mutex);
        problem = std::move(message);
    }
    void run(const SoundDevice& device, const Resources& resources, const std::set<std::string>& preloads) {
        OpenAL al;
        DecodeQueue queue(resources, cacheStats);
        std::vector<Channel> channels;
        std::vector<unsigned> buffers;
        try {
            mono = al.open(device);
            Devices first = al.devices();
            {
                std::lock_guard<std::mutex> lock(mutex);
                seen = std::move(first);
            }
            auto checked = std::chrono::steady_clock::now();
            std::future<Devices> probing;
            for (const auto& file : preloads) queue.request(file, false, false, {}, true);
            for (;;) {
                std::optional<SoundListener> transform;
                int frames = 0;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    wake.wait_for(lock, 5ms, [&] { return quit || !incoming.empty() || listener || wanted; });
                    if (quit) break;
                    transform.swap(listener);
                    for (auto& c : incoming) channels.emplace_back(std::move(c));
                    incoming.clear(), frames = wanted;  // 함께 받는다. 그사이 난 소리가 다음 장으로 밀리지 않게
                }
                if (transform) al.listen(*transform);
                if (const auto now = std::chrono::steady_clock::now(); !device.tape && !stale && now - checked >= (probing.valid() ? 10ms : 1000ms)) checked = now, stale = shouldReopen(al, device, probing);
                const auto update = [&] {
                    for (auto it = channels.begin(); it != channels.end();) {
                        try {
                            if (it->update(al, queue, buffers)) { ++it; continue; }
                        } catch (const std::exception& e) {
                            fail(it->p.sound.file + " " + e.what());
                        }
                        it->release(al);
                        it = channels.erase(it);
                    }
                };
                update();
                if (!device.tape || !frames) continue;
                std::vector<std::int16_t> out(std::size_t(frames) * 2);
                const auto patience = std::chrono::steady_clock::now() + 2s;
                for (int at = 0; at < frames;) {  // 소리가 끝나거나 다음 조각을 물려야 하는 것을 놓치지 않게 잘게
                    while (std::any_of(channels.begin(), channels.end(), [](const Channel& c) { return c.hungry(); }) && std::chrono::steady_clock::now() < patience) std::this_thread::sleep_for(1ms), update();
                    const int n = std::min(frames - at, 1024);
                    al.alcRenderSamplesSOFT(al.device, &out[std::size_t(at) * 2], n);
                    at += n, update();
                }
                std::lock_guard<std::mutex> lock(mutex);
                taped = std::move(out), wanted = 0, done.notify_all();
            }
        } catch (const std::exception& e) {
            fail(e.what());
            mono = -1;
        }
        for (auto& c : channels) c.release(al);
        if (!buffers.empty()) al.alDeleteBuffers(int(buffers.size()), buffers.data());
    }
public:
    std::atomic<int> mono{0};
    std::atomic<bool> stale{false};  // 장치를 다시 열어야 한다
    std::vector<std::string> devices() {
        std::lock_guard<std::mutex> lock(mutex);
        return seen.all;
    }
    CacheStats cacheStats;
    Mixer(const SoundDevice& device, const Resources& resources, const std::set<std::string>& preloads) {
        worker = std::thread([this, device, &resources, &preloads] { run(device, resources, preloads); });
    }
    ~Mixer() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            quit = true;
        }
        wake.notify_one();
        worker.join();
    }
    std::string error() {
        std::lock_guard<std::mutex> lock(mutex);
        return problem;
    }
    std::vector<std::int16_t> render(int frames) {
        std::unique_lock<std::mutex> lock(mutex);
        wanted = frames, taped.clear(), wake.notify_one();
        for (int i = 0; i < 100 && wanted && mono >= 0; i++) done.wait_for(lock, 50ms);
        return std::move(taped);
    }
    void submit(const std::shared_ptr<Control>& c) {
        std::lock_guard<std::mutex> lock(mutex);
        incoming.push_back(c);
        wake.notify_one();
    }
    void listen(SoundListener t) {
        std::lock_guard<std::mutex> lock(mutex);
        listener = t;
        wake.notify_one();
    }
};

struct Instance {
    SoundRequest request;
    SoundRandom random;
    SoundPlayback p;
    std::shared_ptr<Control> channel;
    std::int64_t due = 0, earliestDelete = 0;

    explicit Instance(SoundRequest r) : request(std::move(r)), random(request.seed) {}
    bool locate() {
        if (!request.entity) return true;
        auto xyz = request.entity();
        if (!xyz) return false;
        request.position = *xyz;
        return true;
    }
    float volume() { return (request.volumeSampler ? request.volumeSampler(random) : request.volume) * p.sound.volume; }
    float pitch() { return (request.pitchSampler ? request.pitchSampler(random) : request.pitch) * p.sound.pitch; }
    bool going() const { return channel && !channel->cancel && !channel->stopped; }
};

std::array<float, 3> narrow(SoundPosition pos) { return {float(pos[0]), float(pos[1]), float(pos[2])}; }
float unit(float v) { return std::clamp(v, 0.f, 1.f); }
}  // namespace

struct SoundEngine::Impl {
    SoundBank bank;
    SoundListener listener;
    std::unique_ptr<Mixer> mixer;
    int silentChannels;
    bool tape = false;
    std::array<float, int(SoundSource::UI) + 1> sliders, gains, ducks, levels;  // levels: gains 와 ducks 를 곱해 둔 것
    std::map<SoundHandle, Instance> instances;
    std::vector<SoundPlayback> starts;
    static inline SoundHandle next = 0;  // 장면이 바뀌어 엔진이 새로 생겨도 번호는 겹치지 않는다
    SoundHandle first = next;            // 이 번호까지는 앞 엔진이나, 다시 열기 전의 장치에서 난 것이다
    std::int64_t time = 0;

    Impl(SoundBank b, const SoundDevice& device) : bank(std::move(b)), silentChannels(device.silentChannels), tape(device.tape) {
        sliders.fill(1);
        gains.fill(1);
        ducks.fill(1);
        levels.fill(1);
        if (!device.dll.empty()) mixer = std::make_unique<Mixer>(device, bank.data->resources, bank.data->preloads);
    }
    SoundLimits limits() const { return poolSizes(mixer ? mixer->mono.load() : silentChannels); }
    float gain(float volume, const SoundRequest& r) const {
        const auto i = int(r.source);
        const float slider = r.source == SoundSource::MASTER ? sliders[0] : sliders.at(i) * sliders[0];
        return unit(volume) * unit(slider) * (r.guest ? 1 : levels[i]);
    }
    void level() { for (std::size_t i = 0; i < levels.size(); i++) levels[i] = gains[i] * ducks[0] * (i ? ducks[i] : 1); }
    void send(Instance& s) {  // 자리와 크기와 높이를 다시 재서 채널에
        s.p.position = narrow(s.request.position);
        s.p.gain = gain(s.volume(), s.request);
        s.p.pitch = std::clamp(s.pitch(), .5f, 2.f);
        s.channel->update(s.p);
    }
    void refresh(SoundSource source) {
        for (auto& entry : instances) {
            auto& s = entry.second;
            if (s.channel && !s.channel->stopped && (source == SoundSource::MASTER || source == s.request.source)) {
                s.p.gain = gain(s.volume(), s.request);
                s.channel->update(s.p);
            }
        }
    }
    void params(SoundPlayback& p, const SoundRequest& r, float raw) const {
        p.id = fullId(r.id);
        p.source = r.source;
        p.position = narrow(r.position);
        p.gain = gain(raw, r);
        p.maxDistance = r.guest && r.guest->reach > 0 ? r.guest->reach : std::max(raw, 1.f) * float(p.sound.distance);
        p.attenuation = r.attenuation;
        p.relative = r.relative;
        p.loop = r.looping && r.loopDelay <= 0;
        p.subtitleRange = r.relative || r.attenuation == Attenuation::NONE ?
            std::numeric_limits<float>::infinity() : p.maxDistance;
    }
    bool start(Instance& s, SoundHandle handle, const Subtitle& subtitle) {
        const bool deaf = mixer && mixer->mono <= 0;  // 소리 장치를 못 열었다
        if ((MC < 260400 && deaf) || !s.locate()) return false;
        auto& r = s.request;
        auto& p = s.p;
        if (addons::Controls::sound && !p.handle && !addons::Controls::acting && !addons::Controls::sound(r)) return false;
        p = {};
        p.handle = handle;
        p.sound = bank.data->choose(r.id, s.random);
        if (p.sound.file.empty() && offered().find(r.id)) p.sound.file = r.id;
        if (p.sound.file.empty()) return false;
        if (r.guest && !r.guest->caption.empty()) p.sound.subtitle = r.guest->caption;
        params(p, r, s.volume());
        if (subtitle && p.sound.subtitle) subtitle(p, r.position);
        if (deaf) return false;  // SoundEngine.play: 26.4 부터는 장치가 없어도 자막까지는 나온다
        if (p.gain == 0 && !r.canStartSilent && r.source != SoundSource::MUSIC) return false;
        const auto pools = limits();
        int slots = p.sound.stream ? pools.streaming : pools.fixed;
        for (const auto& entry : instances) {
            const auto& other = entry.second;
            if (other.channel && !other.channel->stopped && p.sound.stream == other.p.sound.stream && --slots <= 0)
                return false;
        }
        if (r.guest) {  // 애드온들이 게임의 소리를 밀어내지 못하게
            const auto guests = std::count_if(instances.begin(), instances.end(), [&](const auto& one) {
                const Instance& other = one.second;
                return other.request.guest && other.channel && !other.channel->stopped && p.sound.stream == other.p.sound.stream;
            });
            if (guests >= std::max(1, (p.sound.stream ? pools.streaming : pools.fixed) / 3)) return false;
        }
        p.pitch = std::clamp(s.pitch(), .5f, 2.f);
        s.earliestDelete = time + 20;
        s.channel = std::make_shared<Control>();
        if (mixer) {
            s.channel->update(p);
            mixer->submit(s.channel);
        } else {
            s.channel->started = true;
            starts.push_back(p);
        }
        return true;
    }
    void stop(Instance& s) {
        if (!s.channel) return;
        s.channel->cancel = true;
        if (!mixer) s.channel->stopped = true;
    }
};

SoundEngine::SoundEngine(SoundBank bank, SoundDevice device) : impl(std::make_unique<Impl>(std::move(bank), device)) {}
SoundEngine::~SoundEngine() = default;
bool SoundEngine::ready() const { return !impl->mixer || impl->mixer->mono > 0; }
std::string SoundEngine::error() const { return impl->mixer ? impl->mixer->error() : std::string{}; }
SoundLimits SoundEngine::limits() const { return impl->limits(); }
SoundEngine::Stats SoundEngine::stats() const {
    Stats result;
    if (const auto& mixer = impl->mixer) {
        result.buffers = mixer->cacheStats.count.load();
        result.bytes = mixer->cacheStats.bytes.load();
    }
    for (const auto& [id, s] : impl->instances)
        if (s.channel && !s.channel->stopped) ++(s.p.sound.stream ? result.streams : result.fixed);
    return result;
}
bool SoundEngine::deviceChanged() const { return impl->mixer && impl->mixer->stale; }
std::vector<std::string> SoundEngine::devices() const { return impl->mixer ? impl->mixer->devices() : std::vector<std::string>{}; }
void SoundEngine::restart(const SoundDevice& device) {
    // 기존 손잡이를 재사용하면 이전 루프가 새 소리를 멈출 수 있다.
    stop();
    impl->instances.clear();
    impl->first = impl->next;
    impl->mixer.reset();
    impl->silentChannels = device.silentChannels, impl->tape = device.tape;
    if (!device.dll.empty()) {
        const auto& data = *impl->bank.data;
        impl->mixer = std::make_unique<Mixer>(device, data.resources, data.preloads);
        impl->mixer->listen(impl->listener);
        for (int i = 0; device.tape && i < 400 && !impl->mixer->mono; i++) std::this_thread::sleep_for(5ms);  // 첫 장의 소리부터 들어가게
    }
}
bool SoundEngine::taping() const { return impl->tape; }
std::vector<std::int16_t> SoundEngine::render(int frames) {
    return impl->tape && impl->mixer && frames > 0 ? impl->mixer->render(frames) : std::vector<std::int16_t>();
}
SoundListener SoundEngine::listener() const { return impl->listener; }
void SoundEngine::setListener(SoundListener listener) {
    impl->listener = listener;
    if (impl->mixer) impl->mixer->listen(listener);
}
void SoundEngine::setVolume(SoundSource source, float slider) {
    if (impl->sliders.at(int(source)) == unit(slider)) return;
    impl->sliders.at(int(source)) = unit(slider);
    impl->refresh(source);
}
void SoundEngine::updateCategoryVolume(SoundSource source, float gain) {
    impl->gains.at(int(source)) = unit(gain);
    impl->level();
    impl->refresh(source);
}
SoundPlayback SoundEngine::preview(const SoundRequest& request, const SoundChoice& sound) const {
    SoundPlayback p;
    p.sound = sound;
    impl->params(p, request, request.volume * sound.volume);
    p.pitch = std::clamp(request.pitch * sound.pitch, .5f, 2.f);
    return p;
}
void SoundEngine::offer(const std::string& file, std::string ogg) {
    Offered& all = offered();
    std::lock_guard<std::mutex> lock(all.mutex);
    if (ogg.empty()) all.files.erase(file);
    else all.files[file] = std::make_shared<const std::string>(std::move(ogg));
}

SoundHandle SoundEngine::play(SoundRequest request, int delayTicks) {
    if (unsigned(request.source) > unsigned(SoundSource::UI)) return 0;
    request.id = fullId(request.id);
    const auto handle = ++impl->next;
    Instance s(std::move(request));
    if (delayTicks > 0) s.due = impl->time + delayTicks;
    else if (!impl->start(s, handle, onSubtitle)) return 0;
    impl->instances.emplace(handle, std::move(s));
    return handle;
}

void SoundEngine::tick(bool paused) {
    auto& e = *impl;
    if (!paused) ++e.time;
    std::vector<SoundHandle> due;
    // 자막 처리기가 소리를 정지해도 순회 중인 인스턴스가 사라지지 않게 한다.
    std::vector<std::pair<SoundPlayback, SoundPosition>> subtitles;
    auto notify = [&](const SoundPlayback& p, const SoundPosition& pos) { if (onSubtitle) subtitles.emplace_back(p, pos); };
    for (auto it = e.instances.begin(); it != e.instances.end();) {
        Instance& s = it->second;
        auto& r = s.request;
        if (!s.channel) {
            if (!paused && s.due <= e.time) due.push_back(it->first);
        } else {
            if (!paused && r.entity && !s.channel->stopped) {
                if (!s.locate()) {
                    r.looping = false;
                    e.stop(s);
                } else {
                    e.send(s);
                    if (r.looping && e.time % 10 == 0 && s.p.gain > 0 && !s.p.paused && s.p.sound.subtitle && onSubtitle) {
                        auto caption = s.p;
                        e.params(caption, r, s.volume());
                        notify(caption, r.position);
                    }
                }
            }
            // 채널은 즉시 돌려주지만 인스턴스는 적어도 20틱 유지한다.
            if (s.channel->stopped && (paused ? r.source == SoundSource::MUSIC : e.time >= s.earliestDelete)) {
                if (!paused && r.looping && r.loopDelay > 0) {
                    s.due = e.time + r.loopDelay;
                    s.channel.reset();
                } else {
                    it = e.instances.erase(it);
                    continue;
                }
            }
        }
        ++it;
    }
    for (auto handle : due) {
        auto it = e.instances.find(handle);
        if (it != e.instances.end() && !e.start(it->second, handle, notify)) e.instances.erase(it);
    }
    for (const auto& p : subtitles) if (onSubtitle) onSubtitle(p.first, p.second);
}
void SoundEngine::pauseAllExcept(std::initializer_list<SoundSource> except) {
    for (auto& entry : impl->instances) {
        auto& s = entry.second;
        if (s.channel && std::find(except.begin(), except.end(), s.request.source) == except.end()) {
            s.p.paused = true;
            s.channel->update(s.p);
        }
    }
}
void SoundEngine::resume() {
    for (auto& entry : impl->instances) {
        auto& s = entry.second;
        if (s.channel && s.p.paused) {
            s.p.paused = false;
            s.channel->update(s.p);
        }
    }
}
void SoundEngine::stop(std::optional<std::string_view> id, std::optional<SoundSource> source) {
    const std::string key = id ? fullId(*id) : "";
    for (auto& entry : impl->instances) {
        auto& s = entry.second;
        if (!s.request.guest && (!id || s.request.id == key) && (!source || s.request.source == *source)) impl->stop(s);
    }
    if (!id && !source) {
        for (auto it = impl->instances.begin(); it != impl->instances.end();) it = it->second.request.guest ? std::next(it) : impl->instances.erase(it);
        impl->gains.fill(1), impl->level();
    }
}
void SoundEngine::stop(SoundHandle handle) {
    auto it = impl->instances.find(handle);
    if (it != impl->instances.end()) impl->stop(it->second);
}
bool SoundEngine::active(SoundHandle handle) const {
    const auto it = impl->instances.find(handle);
    return it != impl->instances.end() && it->second.channel;
}
std::string_view SoundEngine::selectedFile(SoundHandle handle) const {
    const auto it = impl->instances.find(handle);
    if (it == impl->instances.end() || !it->second.channel || it->second.channel->cancel) return {};
    return it->second.p.sound.file;
}
std::optional<SoundPlayback> SoundEngine::playing(SoundHandle handle) const {
    const auto it = impl->instances.find(handle);
    if (it == impl->instances.end()) return {};
    const auto& s = it->second;
    if (!s.channel || !s.channel->started || s.channel->stopped || s.channel->cancel) return {};
    return s.p;
}
std::vector<SoundPlayback> SoundEngine::takeStarts() {
    std::vector<SoundPlayback> result;
    result.swap(impl->starts);
    return result;
}
void SoundEngine::finish(SoundHandle handle) {
    if (!impl->mixer) stop(handle);
}

SoundEngine::State SoundEngine::state(SoundHandle handle) const {
    const auto it = impl->instances.find(handle);
    if (it == impl->instances.end()) return handle <= impl->first ? State::Lost : State::None;
    return it->second.going() ? State::Playing : State::None;
}
void SoundEngine::change(SoundHandle handle, const std::function<void(SoundRequest&, bool&)>& edit) {
    const auto it = impl->instances.find(handle);
    if (it == impl->instances.end() || !it->second.going()) return;
    edit(it->second.request, it->second.p.paused);
    impl->send(it->second);
}
void SoundEngine::duck(SoundSource source, float factor) {
    float& now = impl->ducks.at(int(source));
    if (now == factor) return;
    now = factor;
    impl->level();
    impl->refresh(source);
}
void SoundEngine::each(const std::function<void(SoundHandle, const SoundRequest&)>& visit) const {
    for (const auto& [handle, s] : impl->instances) if (!s.request.guest && s.going()) visit(handle, s.request);
}
std::vector<std::string> SoundEngine::names() const { return impl->bank.events(); }

}  // namespace mc
