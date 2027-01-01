// dev/tools/oracle.sh Sounds dev/packs.txt build/sound/sounds.tsv
// build/sound/verify_sound.exe dev/packs.txt build/sound/sounds.tsv [dev/assets.txt] [--null]
#include "../sound.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace mc;
namespace fs = std::filesystem;
namespace {
using Row = std::vector<std::string>;

Row split(std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    Row result;
    for (std::size_t start = 0;;) {
        const auto tab = line.find('\t', start);
        result.push_back(line.substr(start, tab - start));
        if (tab == std::string::npos) return result;
        start = tab + 1;
    }
}

std::ifstream openFile(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("파일을 열 수 없음 " + path.u8string());
    return f;
}

struct Count {
    int total = 0, bad = 0;
    void check(bool ok, const std::string& name) {
        ++total;
        if (!ok && ++bad <= 10) std::printf("다름  %s\n", name.c_str());
    }
    void print(const char* label) const { std::printf("%s %d/%d\n", label, total - bad, total); }
};

struct Stack {
    Resources resources;
    SoundBank bank;
    SoundEngine silent;
    std::map<std::string, std::set<std::int64_t>> seen;
    std::set<std::string> files, provided;
    explicit Stack(const std::vector<std::shared_ptr<Pack>>& packs) : resources(packs), bank(packs), silent(bank) {
        if (packs.size() > 2)
            for (const auto& file : Resources({packs.back()}).list("sounds", ".ogg")) provided.insert(file);
    }
};

float number(const std::string& s) {
    char* end = nullptr;
    const float f = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end) throw std::runtime_error("실수 오류 " + s);
    return f;
}
bool same(float a, const std::string& expected) {
    const float b = number(expected);
    return !std::memcmp(&a, &b, sizeof a);
}

bool event(Stack& stack, const Row& r) {
    const auto seed = std::stoll(r[3]);
    const auto s = stack.bank.choose(r[2], seed);
    SoundRequest q;
    q.id = r[2];
    q.seed = seed;
    const auto h = stack.silent.play(q);
    const auto starts = stack.silent.takeStarts();
    stack.silent.stop();
    const bool played = s.file.empty() ? !h && starts.empty()
        : h && starts.size() == 1 && starts[0].handle == h && starts[0].sound.file == s.file
          && starts[0].sound.stream == s.stream && starts[0].gain == std::clamp(s.volume, 0.f, 1.f)
          && starts[0].pitch == std::clamp(s.pitch, .5f, 2.f)
          && starts[0].maxDistance == float(s.distance) * std::max(1.f, s.volume);
    return played && stack.seen[r[2]].insert(seed).second && (s.file.empty() ? "-" : s.file) == r[4]
        && same(s.volume, r[5]) && same(s.pitch, r[6]) && int(s.stream) == std::stoi(r[7])
        && s.distance == std::stoi(r[8]) && int(s.preload) == std::stoi(r[9]) && s.subtitle.value_or("-") == r[10];
}

bool math(SoundEngine& engine, const Row& r) {
    SoundRequest q;
    q.source = SoundSource(std::stoi(r[1]));
    engine.setVolume(q.source, number(r[3]));
    engine.setVolume(SoundSource::MASTER, number(r[2]));
    engine.updateCategoryVolume(q.source, number(r[4]));
    q.volume = number(r[5]);
    q.pitch = number(r[6]);
    q.position = {std::stod(r[7]), std::stod(r[8]), std::stod(r[9])};
    q.attenuation = r[10] == "1" ? Attenuation::LINEAR : Attenuation::NONE;
    q.relative = r[11] == "1";
    SoundChoice s;
    s.distance = std::stoi(r[12]);
    if (r[20] != "-") q.fixedRange = number(r[20]);
    const auto p = engine.preview(q, s);
    return same(p.gain, r[13]) && same(p.pitch, r[14]) && same(p.maxDistance, r[15])
        && same(p.subtitleRange, r[16]) && same(p.position[0], r[17]) && same(p.position[1], r[18])
        && same(p.position[2], r[19]) && same(q.range(), r[21]) && p.attenuation == q.attenuation && p.relative == q.relative
        && p.referenceDistance == 0 && p.rolloff == 1;
}

struct Job {
    const Resources* resources;
    std::string pack, file;
    SoundInfo expected;
    std::string error;
    void run() {
        try {
            auto bytes = resources->read(file);
            if (!bytes) throw std::runtime_error("Ogg 없음");
            auto s = decodeSound(*bytes);
            if (s.frames != expected.frames || s.rate != expected.rate || s.channels != expected.channels) {
                auto show = [](SoundInfo v) {
                    return std::to_string(v.frames) + "/" + std::to_string(v.rate) + "/" + std::to_string(v.channels);
                };
                error = "바닐라 " + show(expected) + " C++ " + show(s);
            }
        } catch (const std::exception& e) { error = e.what(); }
    }
};

void decode(std::vector<Job>& jobs, Count& count) {
    std::atomic<std::size_t> next{0};
    auto work = [&] {
        for (;;) {
            const auto i = next++;
            if (i >= jobs.size()) break;
            jobs[i].run();
        }
    };
    std::thread a(work), b(work);
    work();
    a.join();
    b.join();
    for (const auto& j : jobs) count.check(j.error.empty(), j.pack + " " + j.file + " " + j.error);
}

SoundRequest request(std::string id, SoundSource source) {
    SoundRequest r;
    r.id = std::move(id);
    r.source = source;
    return r;
}

void lifecycle(const SoundBank& bank, Count& c) {
    SoundEngine e(bank);
    auto click = request("ui.button.click", SoundSource::UI);
    auto song = request("music.menu", SoundSource::MUSIC);
    auto rock = request("block.stone.break", SoundSource::BLOCKS);
    auto step = [&](int ticks) { while (ticks-- > 0) e.tick(); };
    c.check(e.ready() && e.error().empty() && e.limits().fixed == 25 && e.limits().streaming == 5, "기본 채널 수");
    c.check(!e.play(request("unknown:test", SoundSource::UI)) && !e.play(request("intentionally_empty", SoundSource::UI))
            && !e.play(request("block.fungus.hit", SoundSource::BLOCKS)), "없는 소리와 빈 소리");
    e.setListener({{1, 2, 3}, {1, 0, 0}, {0, 1, 0}});
    c.check(e.listener().position[1] == 2 && e.listener().forward[0] == 1, "청자 변환");
    e.setVolume(SoundSource::MASTER, 0);
    c.check(!e.play(click), "무음 건너뛰기");
    auto music = e.play(song);
    c.check(music && e.playing(music).value().gain == 0, "무음 음악");
    c.check(e.selectedFile(music) == e.playing(music)->sound.file, "선택한 곡의 파일");
    e.setVolume(SoundSource::MASTER, .5f);
    c.check(e.playing(music).value().gain == .5f, "마스터 변경");
    auto a = e.play(click), b = e.play(rock);
    click.source = SoundSource::BLOCKS;
    auto d = e.play(click);
    e.updateCategoryVolume(SoundSource::BLOCKS, .5f);
    c.check(e.playing(d).value().gain == .25f && e.playing(a).value().gain == .5f, "카테고리 변경");
    e.pauseAllExcept({SoundSource::MUSIC});
    c.check(e.playing(a).value().paused && !e.playing(music).value().paused, "일시 정지");
    e.resume();
    c.check(!e.playing(a).value().paused, "재개");
    e.stop("ui.button.click", SoundSource::BLOCKS);
    c.check(!e.playing(d) && e.playing(a) && e.playing(b), "이름과 분류로 정지");
    e.stop("ui.button.click");
    c.check(!e.playing(a) && e.playing(b), "이름으로 정지");
    e.stop({}, SoundSource::BLOCKS);
    c.check(!e.playing(b) && e.playing(music), "분류로 정지");
    e.play(rock, 2);
    e.stop();
    step(2);
    c.check(!e.active(music) && e.takeStarts().size() == 4, "모두 정지와 예약 취소");
    e.setVolume(SoundSource::MASTER, 1);
    auto later = e.play(click, 2);
    e.stop(click.id);
    e.tick(true);
    e.tick();
    c.check(!e.active(later), "일시 정지 중 지연 유지");
    e.tick();
    c.check(e.playing(later).value().gain == 1, "지연 재생과 임시 볼륨 초기화");
    e.stop();
    bool available = true;
    SoundPosition xyz{3, 2, 1};
    int captions = 0;
    SoundPosition captionPosition{};
    e.onSubtitle = [&](const SoundPlayback&, const SoundPosition& pos) { ++captions; captionPosition = pos; };
    rock.entity = [&]() -> std::optional<SoundPosition> { if (!available) return {}; return xyz; };
    rock.looping = true;
    auto entity = e.play(rock);
    xyz[0] = 123.456789;
    step(10);
    c.check(e.playing(entity).value().position[0] == float(xyz[0]) && captions == 2, "엔티티 추적과 반복 자막");
    c.check(captionPosition == xyz, "반복 자막의 좌표 정밀도");
    available = false;
    e.tick();
    c.check(!e.playing(entity) && !e.play(rock), "엔티티 소멸");
    e.stop();
    rock.entity = {};
    rock.position = {20000000.25, 1, -20000000.5};
    e.play(rock, 1);
    e.tick();
    c.check(captionPosition == rock.position, "멀리 있는 위치음의 자막 좌표");
    e.stop();
    rock.loopDelay = 3;
    auto loop = e.play(rock);
    e.finish(loop);
    step(19);
    c.check(e.active(loop) && !e.playing(loop), "최소 수명");
    step(3);
    c.check(!e.active(loop), "반복 대기");
    e.tick();
    c.check(e.playing(loop) && !e.playing(loop)->loop, "지연 반복");
    e.stop();
    click.volumeSampler = [](SoundRandom& random) { return random.nextFloat(); };
    click.pitchSampler = [](SoundRandom& random) { return 1 + random.nextFloat(); };
    SoundRandom random(0);
    random.nextInt(1);
    auto sampled = e.playing(e.play(click)).value();
    c.check(sampled.gain == random.nextFloat() && sampled.pitch == 1 + random.nextFloat(), "샘플 순서");
    e.stop();
    bool full = true;
    for (int i = 0; i < 25; ++i) full &= e.play(click) != 0;
    for (int i = 0; i < 5; ++i) full &= e.play(song) != 0;
    c.check(full && !e.play(click) && !e.play(song), "정적·스트리밍 풀 독립");
}

void tapes(const SoundBank& bank, Count& c) {  // 영상에 넣을 소리: 장치 없이, 받은 만큼만 시간이 간다
    SoundDevice options;
    options.dll = "dev/natives/OpenAL.dll", options.tape = true;
    auto click = request("ui.button.click", SoundSource::UI);
    click.relative = true, click.attenuation = Attenuation::NONE;
    auto song = request("music.menu", SoundSource::MUSIC);
    const auto run = [&](int ms) {
        SoundEngine e(bank);
        e.restart(options);
        std::vector<std::int16_t> all;
        for (int i = 0; i < 90; i++) {
            if (i == 10) e.play(click);
            if (i == 40) e.play(song);
            e.tick(), std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            const auto one = e.render(i % 2 ? 799 : 801);
            all.insert(all.end(), one.begin(), one.end());
        }
        c.check(e.taping() && e.error().empty() && e.render(0).empty(), "영상의 소리 " + e.error());
        return all;
    };
    const auto a = run(0), b = run(12);
    if (a.size() != 90 * 1600 || b.size() != a.size()) return c.check(false, "영상의 소리를 받지 못함");
    const auto loud = [&](int from, int to) { int most = 0; for (int i = from * 1600; i < to * 1600; i++) most = std::max(most, std::abs(int(a[std::size_t(i)]))); return most; };
    c.check(a.size() == 90 * 1600 && loud(0, 10) < 4 && loud(10, 11) > 100 && loud(35, 40) < 4 && loud(40, 90) > 20, "낸 장부터 들린다 " + std::to_string(loud(0, 10)) + " " + std::to_string(loud(10, 11)) + " " + std::to_string(loud(35, 40)) + " " + std::to_string(loud(40, 90)));
    c.check(a == b, "그리는 빠르기가 달라도 같은 소리다");
    SoundEngine e(bank);
    c.check(!e.taping() && e.render(5).empty(), "장치가 없으면 빈 것을 준다");
}

void nullOutput(const SoundBank& bank, Count& c) {
    using namespace std::chrono_literals;
    if (_putenv_s("ALSOFT_DRIVERS", "null") || !SetEnvironmentVariableW(L"ALSOFT_DRIVERS", L"null"))
        throw std::runtime_error("무음 드라이버 설정 실패");
    SoundDevice options;
    options.dll = "dev/natives/OpenAL.dll";
    options.name = "OpenAL Soft on No Output";
    SoundEngine e(bank, options);
    for (int i = 0; !e.ready() && e.error().empty() && i < 500; ++i) std::this_thread::sleep_for(10ms);
    if (!e.ready()) throw std::runtime_error("OpenAL null 장치 실패 " + e.error());
    auto click = request("ui.button.click", SoundSource::UI);
    click.relative = true;
    click.attenuation = Attenuation::NONE;
    auto song = request("music.menu", SoundSource::MUSIC);
    song.looping = true;
    auto a = e.play(click), b = e.play(song);
    c.check(a && b, "OpenAL 재생 요청");
    c.check(!e.selectedFile(b).empty(), "스트리밍 요청 즉시 곡명 확인");
    e.setListener({{0, 1, 2}, {0, 0, -1}, {0, 1, 0}});
    for (int i = 0; i < 30; ++i) {
        std::this_thread::sleep_for(50ms);
        if (i == 10) e.pauseAllExcept();
        if (i == 12) e.resume();
        e.tick();
    }
    c.check(!e.active(a) && e.playing(b) && e.error().empty(), "OpenAL 정적 소리와 스트리밍 " + e.error());
    auto second = e.play(click);
    e.stop(b);
    for (int i = 0; i < 24; ++i) { std::this_thread::sleep_for(50ms); e.tick(); }
    c.check(second && !e.active(second) && !e.active(b) && e.error().empty(), "OpenAL 캐시 재생과 정지 " + e.error());
    const auto pending = e.play(song, 1);
    options.hrtf = true;
    e.restart(options);
    for (int i = 0; !e.ready() && e.error().empty() && i < 500; ++i) std::this_thread::sleep_for(10ms);
    e.tick();
    c.check(e.ready() && !e.active(pending) && e.play(click) > pending && e.listener().position[2] == 2,
            "방향성 오디오 변경 후 재초기화 " + e.error());
    // 애드온의 소리 (guest)
    using S = SoundEngine::State;
    const auto until = [&](auto&& done) {  // 길어도 10초
        for (int i = 0; i < 400 && !done(); ++i) std::this_thread::sleep_for(25ms), e.tick();
        return done();
    };
    click.guest = song.guest = std::make_shared<SoundGuest>();
    song.source = SoundSource::UI;
    const auto held = e.play(click), tune = e.play(song), once = e.play(click);
    c.check(e.state(tune) == S::Playing, "읽는 중이어도 나고 있는 것이다");
    e.change(held, [](SoundRequest&, bool& paused) { paused = true; });
    e.stop(), e.stop(song.id);
    c.check(until([&] { return e.state(once) == S::None; }) && e.state(held) == S::Playing && e.state(tune) == S::Playing, "멈춰 둔 것은 끝나지 않고, 서버는 애드온의 소리를 멈추지 못한다");
    e.change(held, [](SoundRequest&, bool& paused) { paused = false; });
    c.check(until([&] { return e.state(held) == S::None; }) && e.error().empty(), "이어서 끝까지 난다 " + e.error());
    SoundEngine::offer("equilient:addon/broken", "OggS");
    auto broken = request("equilient:addon/broken", SoundSource::UI);
    broken.guest = click.guest, broken.looping = true;
    const auto bad = e.play(broken);
    c.check(bad && until([&] { return e.state(bad) == S::None; }) && !e.error().empty(), "읽지 못한 파일은 스스로 끝난다");
    SoundEngine::offer("equilient:addon/broken", {});
    e.restart(options);
    c.check(e.state(tune) == S::Lost, "장치를 다시 열면 사라진 것으로 안다");
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    const bool null = argc > 1 && std::wstring_view(argv[argc - 1]) == L"--null";
    if (null) --argc;
    if (argc < 3 || argc > 4) return std::puts("verify_sound packs.txt sounds.tsv [assets.txt] [--null]"), 2;
    std::string line;
    auto assets = openFile(argc == 4 ? argv[3] : L"dev/assets.txt");
    std::getline(assets, line);
    auto asset = split(line);
    auto index = Pack::fromAssetIndex(fs::u8path(asset.at(0)), asset.at(1));
    auto list = openFile(argv[1]);
    std::map<std::string, Stack> stacks;
    std::vector<std::shared_ptr<Pack>> base;
    std::string vanilla;
    while (std::getline(list, line)) {
        if (line.empty() || line == "\r") continue;
        auto row = split(line);
        auto packs = base;
        packs.push_back(Pack::open(fs::u8path(row.at(1))));
        if (base.empty()) {
            packs.push_back(index);
            base = packs;
            vanilla = row[0];
        }
        stacks.try_emplace(row[0], packs);
    }
    auto& first = stacks.at(vanilla);
    SoundEngine engine(first.bank);
    Count events, table, files, checks, coverage;
    std::vector<Job> jobs;
    std::set<std::int64_t> seeds;
    bool trailer = false;
    auto tsv = openFile(argv[2]);
    while (std::getline(tsv, line)) {
        if (trailer) throw std::runtime_error("정답지 끝에 추가 행");
        auto r = split(line);
        if (r[0] == "E" && r.size() == 11) {
            seeds.insert(std::stoll(r[3]));
            events.check(event(stacks.at(r[1]), r), line);
        } else if (r[0] == "M" && r.size() == 22) {
            table.check(math(engine, r), line);
        } else if (r[0] == "D" && r.size() == 6) {
            auto& stack = stacks.at(r[1]);
            if (!stack.files.insert(r[2]).second) throw std::runtime_error("Ogg 중복 " + line);
            jobs.push_back({&stack.resources, r[1], r[2], {std::stoull(r[3]), std::stoi(r[4]), std::stoi(r[5])}, {}});
        } else if (r[0] == "T" && r.size() == 4) {
            trailer = events.total == std::stoi(r[1]) && table.total == std::stoi(r[2]) && jobs.size() == std::stoull(r[3]);
        } else throw std::runtime_error("잘못된 정답 행 " + line);
    }
    if (!trailer || seeds.size() < 5 || table.total < 396 || first.files.size() < 320)
        throw std::runtime_error("정답지가 불완전함");
    for (const auto& [name, stack] : stacks) {
        const auto ids = stack.bank.events();
        coverage.check(ids.size() == stack.seen.size(), name + " 이벤트 개수");
        for (const auto& id : ids) {
            const auto it = stack.seen.find(id);
            coverage.check(it != stack.seen.end() && it->second == seeds, name + " " + id);
        }
        for (const auto& path : stack.provided) coverage.check(stack.files.count(path) == 1, name + " " + path);
        std::printf("%s 이벤트 %zu, Ogg %zu\n", name.c_str(), ids.size(), stack.files.size());
    }
    lifecycle(first.bank, checks);
    base.push_back(Pack::open(MC >= 260400 ? "../../dev/tools/oracle/sound_test" : "dev/tools/oracle/sound_test"));
    const SoundBank alias{Resources(base)};
    for (const auto& kind : {"file", "event"}) {
        const auto choice = alias.choose(std::string("check:") + kind, 0);
        checks.check(!choice.file.empty() && choice.file == first.bank.choose("ui.button.click", 0).file &&
                     choice.subtitle == std::string("check.") + kind, std::string("다른 이름공간 참조 ") + kind);
    }
    decode(jobs, files);
    tapes(first.bank, checks);
    if (null) nullOutput(first.bank, checks);
    coverage.print("목록");
    events.print("선택");
    table.print("계산");
    files.print("Ogg");
    checks.print("재생");
    const int bad = coverage.bad + events.bad + table.bad + files.bad + checks.bad;
    std::printf("%s, 다른 것 %d개\n", bad ? "실패" : "통과", bad);
    return bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류 %s\n", e.what());
    return 2;
}
