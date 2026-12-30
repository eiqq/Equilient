// 검사: 아틀라스 자리와 밉 픽셀, 블록 상태마다의 면, 아이템마다의 층이 진짜 바닐라(dev/tools/oracle/Models.java)와 비트까지 같은가.
// 사용: verify_models build/models [팩...]               하나라도 다르면 종료 코드 1. 팩을 적으면 그것만 본다
//       verify_models build/models detail 팩 A|B|I 이름   하나만 자세히 적는다 (build/models/detail_cpp.txt, 자바 쪽 detail_java.txt 와 diff)
// 환경 변수 THREADS 로 스레드 수를 정한다 (기본 2)
#include "../item_codec.h"
#include "../item_models.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <unordered_map>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace mc;

using Clock = std::chrono::steady_clock;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

// ---- 해시. Models.java 와 똑같이 셈한다 ----

static std::uint64_t mix(std::uint64_t h, std::uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 32);
}
static std::uint32_t bits(float f) {
    std::uint32_t i;
    std::memcpy(&i, &f, 4);
    return i;
}
static std::uint64_t mix(std::uint64_t h, float f) { return mix(h, std::uint64_t(bits(f))); }
static std::uint64_t mix(std::uint64_t h, int v) { return mix(h, std::uint64_t(std::int64_t(v))); }
static std::uint64_t mix(std::uint64_t h, const std::string& s) {
    for (const char c : s) h = mix(h, std::uint64_t(std::uint8_t(c)));
    return mix(h, std::uint64_t(0xFFFF));
}
static std::string hex(std::uint64_t h) {
    char buffer[17];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(h));
    return buffer;
}

static std::string trace;  // detail 일 때만
static bool tracing = false;
template <class... A>
static void note(const char* format, A... a) {
    char buffer[512];
    std::snprintf(buffer, sizeof buffer, format, a...);
    trace += buffer;
}

static std::uint64_t hashOf(const Sprite* s) { return mix(mix(std::uint64_t(7), s->name), s->atlas); }

class QuadHash {  // 그림 이름의 해시를 기억해 둔다. 스레드마다 하나
public:
    std::uint64_t sprite(const Sprite* s) {
        const auto [it, fresh] = names.try_emplace(s, 0);
        if (fresh) it->second = hashOf(s);
        return it->second;
    }
    std::uint64_t operator()(const Quad& q) {
        std::uint64_t h = 1;
        for (int i = 0; i < 4; i++) {
            for (const float f : q.pos[i]) h = mix(h, f);
            for (const float f : q.uv[i]) h = mix(h, f);
        }
        for (const int v : {int(q.direction), q.shadeDirection ? int(*q.shadeDirection) : -1, int(q.layer), q.tintIndex, q.lightEmission}) h = mix(h, v);
        return mix(h, sprite(q.sprite));
    }

private:
    std::unordered_map<const Sprite*, std::uint64_t> names;
};

static void noteQuad(const Quad& q) {
    static const char* kNames[] = {"down", "up", "north", "south", "west", "east"};
    for (int i = 0; i < 4; i++) note("(%08x %08x %08x|%08x %08x)", bits(q.pos[i][0]), bits(q.pos[i][1]), bits(q.pos[i][2]), bits(q.uv[i][0]), bits(q.uv[i][1]));
    note(" %s 밝기 %d 층 %d 색 %d 빛 %d %s\n", kNames[int(q.direction)], q.shadeDirection ? int(*q.shadeDirection) : -1, int(q.layer), q.tintIndex, q.lightEmission, q.sprite->name.c_str());
}

// ---- 아틀라스 ----

static std::uint64_t hashOf(const Sprite& s, int padding) {
    std::uint64_t h = 0;
    for (const int v : {s.x, s.y, padding, s.width, s.height}) h = mix(h, v);
    for (const float f : {s.u0, s.u1, s.v0, s.v1}) h = mix(h, f);
    h = mix(h, int(s.transparency.transparent) + int(s.transparency.translucent) * 2);
    h = mix(h, int(s.frames.size()));
    for (const Sprite::Frame& f : s.frames) h = mix(mix(h, f.index), f.time);
    if (!s.frames.empty()) h = mix(mix(h, s.framesPerRow), int(s.interpolate));
    const Sprite::Scaling& g = s.scaling;
    if (g.type == Sprite::Scaling::Tile)
        for (const int v : {1, g.width, g.height}) h = mix(h, v);
    if (g.type == Sprite::Scaling::NineSlice)
        for (const int v : {2, g.width, g.height, g.left, g.top, g.right, g.bottom, int(g.stretchInner)}) h = mix(h, v);
    for (const Image& im : s.mips) {
        h = mix(mix(h, im.width), im.height);
        for (std::size_t i = 0; i < im.rgba.size(); i += 4) {
            std::uint32_t p;
            std::memcpy(&p, &im.rgba[i], 4);
            h = mix(h, std::uint64_t(p));
        }
    }
    return h;
}

static void noteAtlas(const Atlas& atlas, const std::string& only) {
    for (const Sprite& s : atlas.sprites()) {
        if (!only.empty() && only != s.name) continue;
        note("%s %d,%d %dx%d 투명 %d 장면 [", s.name.c_str(), s.x, s.y, s.width, s.height, int(s.transparency.transparent) + int(s.transparency.translucent) * 2);
        for (std::size_t i = 0; i < s.frames.size(); i++) note("%s[%d, %d]", i ? ", " : "", s.frames[i].index, s.frames[i].time);
        note("]\n");
        if (only.empty()) continue;
        for (const Image& im : s.mips) {
            for (std::size_t i = 0; i < im.rgba.size(); i += 4) note("%02x%02x%02x%02x%s", im.rgba[i + 3], im.rgba[i + 2], im.rgba[i + 1], im.rgba[i], (i / 4 + 1) % std::size_t(im.width) ? " " : "\n");
            note("\n");
        }
    }
}

// ---- 블록 ----

static constexpr std::int64_t kSeeds[] = {0, 42, 1, -1, 123456789, 987654321987, -5555555555555, std::int64_t(1) << 47};

// [차례까지 본 해시, layerN 모델의 옆면만 차례를 무시한 해시]
using Hashes = std::pair<std::uint64_t, std::uint64_t>;

static Hashes hashOf(const std::vector<Quad>& all, QuadHash& quads) {
    std::uint64_t a = 0, b = 0, sides = 0;
    int tint = INT_MIN, at = 0;
    for (const Quad& q : all) {
        const std::uint64_t h = quads(q);
        a = mix(a, h);
        if (q.tintIndex != tint) b = mix(b, sides), sides = 0, at = 0, tint = q.tintIndex;
        if (at++ < 2) b = mix(b, h);
        else sides += h;
    }
    return {a, mix(b, sides)};
}

static Hashes hashOf(const ModelPart& p, QuadHash& quads) {
    const std::uint64_t h = mix(mix(std::uint64_t(3), int(p.ambientOcclusion)), quads.sprite(p.particle));
    Hashes out{h, h};
    for (const int d : {6, 0, 1, 2, 3, 4, 5}) {
        const Hashes one = hashOf(p.faces[d], quads);
        out = {mix(out.first, one.first), mix(out.second, one.second)};
    }
    return out;
}

struct Block { std::string name; std::vector<int> states; };

static std::vector<Block> readBlocks(const BlockModels& models) {
    std::vector<Block> out;
    std::ifstream in("data/block_states.tsv", std::ios::binary);
    int id = 0;
    for (std::string line; std::getline(in, line); id++) {
        const auto a = line.find('\t');
        const std::string name = line.substr(a + 1, line.find('\t', a + 1) - a - 1);
        if (out.empty() || out.back().name != name) out.push_back({name, {}});
        out.back().states.push_back(id);
    }
    for (const bool glow : {false, true}) out.push_back({glow ? "minecraft:glow_item_frame" : "minecraft:item_frame", {models.itemFrame(glow, false), models.itemFrame(glow, true)}});
    return out;
}

static Hashes hashBlock(const Block& b, const BlockModels& models, QuadHash& quads, std::unordered_map<const ModelPart*, Hashes>& known) {
    Hashes h{0, 0};
    const auto both = [&](std::uint64_t x, std::uint64_t y) { h = {mix(h.first, x), mix(h.second, y)}; };
    std::vector<const ModelPart*> parts;
    for (std::size_t s = 0; s < b.states.size(); s++) {
        both(quads.sprite(models.particle(b.states[s])), quads.sprite(models.particle(b.states[s])));
        for (const std::int64_t seed : kSeeds) {
            parts.clear();
            models.parts(b.states[s], seed, parts);
            both(parts.size(), parts.size());
            for (const ModelPart* p : parts) {
                const auto [it, fresh] = known.try_emplace(p);
                if (fresh) it->second = hashOf(*p, quads);
                both(it->second.first, it->second.second);
            }
            if (!tracing) continue;
            note("상태 %d 씨앗 %lld 조각 %d\n", int(s), static_cast<long long>(seed), int(parts.size()));
            for (const ModelPart* p : parts) {
                note(" ao %d 입자 %s\n", int(p->ambientOcclusion), p->particle->name.c_str());
                for (const int d : {6, 0, 1, 2, 3, 4, 5})
                    for (const Quad& q : p->faces[d]) note("  %d ", d == 6 ? -1 : d), noteQuad(q);
            }
        }
    }
    return h;
}

// ---- 아이템 ----

struct TestStack {
    ItemStack stack;
    int bundleSelected = -1, useDuration = 0, crossbowCharge = 0;
};

static TestStack readStack(Reader& r) {
    TestStack out;
    out.stack.item = r.utf();
    out.stack.count = r.varint();
    out.bundleSelected = r.varint() - 1;
    out.useDuration = r.varint();
    out.crossbowCharge = r.varint();
    for (auto& [type, value] : readTag(r).fields) out.stack.components[type] = std::move(value);
    return out;
}

static Bytes readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("파일을 열 수 없음: " + path.u8string());
    return Bytes{std::istreambuf_iterator<char>(in), {}};
}

struct TestItems {
    std::map<std::string, TestStack> own;  // 아이템마다 기본형
    std::vector<TestStack> common;
    int tracker = 0;
    std::vector<int> withOwner;
};

static TestItems readTestItems(const std::filesystem::path& file, Registries& registries) {
    const Bytes bytes = readFile(file);
    Reader r(bytes);
    for (int n = r.varint(); n-- > 0;) {
        const int size = r.varint();
        registries.readRegistryData(Reader(r.take(std::size_t(size)), std::size_t(size)));
    }
    const int size = r.varint();
    registries.readTags(Reader(r.take(std::size_t(size)), std::size_t(size)));
    TestItems out;
    for (int n = r.varint(); n-- > 0;) {
        TestStack s = readStack(r);
        std::string name = s.stack.item;
        out.own.emplace(std::move(name), std::move(s));
    }
    for (int n = r.varint(); n-- > 0;) out.common.push_back(readStack(r));
    out.tracker = r.varint();
    for (int n = r.varint(); n-- > 0;) out.withOwner.push_back(r.varint());
    return out;
}

class Evaluator {  // Models.java 의 Evaluator 와 같은 순서로 같은 것을 그려 본다. 스레드마다 하나
public:
    Evaluator(const ItemModels& models, const TestItems& items) : models(models), items(items), common(items.common) {
        base.shiftDown = true;
        base.keyDown = [](const std::string& k) { return k == "key.jump"; };
        overworld = base, overworld.level = true, overworld.dimension = "minecraft:overworld", overworld.sunAngle = 90, overworld.moonPhase = 3, overworld.spawn = {"minecraft:overworld", 100, 64, -200};
        mob = base, mob.level = true, mob.dimension = "minecraft:the_nether", mob.sunAngle = 200.5f, mob.moonPhase = 5, mob.spawn = {"minecraft:the_nether", 10, 70, 20}, mob.gameTime = 205;
        mob.owner = mob.living = true, mob.x = 1.5, mob.y = 64, mob.z = 2.25, mob.yaw = 135, mob.entityType = "minecraft:zombie", mob.leftHanded = true, mob.teamColor = 0x55FF55, mob.usingItem = true, mob.useTicksRemaining = 10;
        frame = overworld, frame.gameTime = 400, frame.owner = true, frame.x = 8.5, frame.y = 65.5, frame.z = 8.96875, frame.yaw = 90;
        player = overworld, player.owner = player.living = player.player = player.localPlayer = true, player.x = -30.25, player.y = 70, player.z = 12.75, player.yaw = -400, player.entityType = "minecraft:player";
        player.usingItem = player.fishing = player.selected = player.carried = player.viewEntity = true, player.useTicksRemaining = 13, player.lastDeath = {"minecraft:overworld", -500, 20, 77}, player.cooldown = 0.4f;
        overworld.gameTime = 100;
    }

    std::uint64_t ordered = 0, grouped = 0;
    std::size_t count = 0;

    // thorough 가 아니면 (바닐라와 같은 정의) 몇 가지 아이템으로만 그려 본다. 조건은 바닐라 팩에서 다 따졌고, 모델마다의 면은 M 줄이 따로 비교한다
    void definition(const std::string& id, const std::string& json, std::vector<TestStack>* extra, bool thorough) {
        ordered = grouped = 0;
        const auto own = items.own.find(id);
        if (own != items.own.end()) all(own->second, base);
        for (std::vector<TestStack>* list : {&common, extra})
            for (std::size_t i = 0; list && i < list->size(); i++) {
                if (!thorough && !std::binary_search(items.withOwner.begin(), items.withOwner.end(), int(i))) continue;
                setModel((*list)[i], id);
                all((*list)[i], base);
            }
        const auto has = [&](const char* word) { return json.find(word) != std::string::npos; };
        if (!thorough || has("\"random\"") || has("\"none\"")) return;
        std::vector<TestStack> some;
        if (own != items.own.end()) some.push_back(own->second);
        for (const int i : items.withOwner) some.push_back(common[std::size_t(i)]);
        for (TestStack& s : some) {
            s.stack.components["minecraft:lodestone_tracker"] = *common[std::size_t(items.tracker)].stack.component("minecraft:lodestone_tracker");
            if (!has("\"recovery\"")) {
                all(s, overworld);
                if (!has("\"lodestone\"")) all(s, mob);
                all(s, frame);
            }
            for (const int time : {300, 301, 302, 305, 350}) {
                player.gameTime = time;
                all(s, player);
            }
        }
    }

private:
    const ItemModels& models;
    const TestItems& items;
    std::vector<TestStack> common;
    ItemContext base, overworld, mob, frame, player;
    ItemRender out;
    QuadHash quads;
    std::unordered_map<const ItemGeometry*, Hashes> known;

    static void setModel(TestStack& s, const std::string& id) {
        Nbt& model = s.stack.components["minecraft:item_model"];
        model.type = Nbt::String, model.text = id;
    }

    void all(const TestStack& s, const ItemContext& where) {
        ItemContext context = where;
        context.bundleSelected = s.bundleSelected, context.useDuration = s.useDuration, context.crossbowChargeDuration = s.crossbowCharge;
        for (int d = 0; d < 10; d++) {
            context.seed = 1234 + d;
            models.resolve(s.stack, ItemDisplayContext(d), context, out);
            add(s, d);
        }
    }

    void add(const TestStack& s, int display) {
        count++;
        std::uint64_t a = mix(mix(mix(std::uint64_t(0), int(out.layers.size())), int(out.animated)), int(out.oversizedInGui)), b = a;
        if (tracing) note("%s %s 층 %d 움직임 %d\n", s.stack.item.c_str(), kItemDisplayContexts[display], int(out.layers.size()), int(out.animated));
        for (const ItemLayer& l : out.layers) {
            const auto [it, fresh] = known.try_emplace(l.model);
            if (fresh) it->second = hashOf(l.model->quads, quads);
            std::uint64_t h = mix(mix(std::uint64_t(5), int(l.model->usesBlockLight)), quads.sprite(l.model->particle));
            for (const float f : l.transform.m) h = mix(h, f);
            for (const float f : l.local->m) h = mix(h, f);
            h = mix(mix(h, int(l.foil)), int(l.tints.size()));
            for (const std::uint32_t t : l.tints) h = mix(h, std::uint64_t(t));
            h = mix(h, l.special ? l.special->type : std::string());
            a = mix(mix(a, h), it->second.first);
            b = mix(mix(b, h), it->second.second);
            if (!tracing) continue;
            note("  면 %d 반짝임 %d 색", int(l.model->quads.size()), int(l.foil));
            for (const std::uint32_t t : l.tints) note(" %08x", t);
            note(" %s 자리", l.special ? l.special->type.c_str() : "");
            for (const float f : l.transform.m) note(" %08x", bits(f));
            note("\n");
            if (display == 0)
                for (const Quad& q : l.model->quads) note("    "), noteQuad(q);
        }
        ordered = mix(ordered, a), grouped = mix(grouped, b);
    }
};

// ---- 비교 ----

struct Tally { int total = 0, same = 0, unordered = 0; };

static std::uint64_t hashOf(const Atlas& atlas) {  // 완성된 그림의 모든 단계
    std::uint64_t h = 0;
    for (int level = 0; level <= atlas.mipLevel; level++) {
        const Image im = atlas.image(level);
        for (std::size_t i = 0; i < im.rgba.size(); i += 4) {
            std::uint32_t p;
            std::memcpy(&p, &im.rgba[i], 4);
            h = mix(h, std::uint64_t(p));
        }
    }
    return h;
}

static Hashes hashOf(const Models& models, const std::string& id, QuadHash& quads) {  // 아이템으로 쓰는 모델 하나
    try {
        const auto g = models.item(id);
        const Hashes h = hashOf(g->quads, quads);
        std::uint64_t more = mix(mix(std::uint64_t(1), int(g->usesBlockLight)), quads.sprite(g->particle));
        for (const ItemTransform& t : g->display) {
            more = mix(more, int(t.present));
            for (const Float3& v : {t.rotation, t.translation, t.scale})
                for (const float f : v) more = mix(more, f);
        }
        return {mix(h.first, more), mix(h.second, more)};
    } catch (const std::runtime_error&) {
        return {0, 0};  // 굽지 못한다
    }
}

static std::vector<std::pair<std::string, std::string>> itemDefinitions(const Resources& resources) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const std::string& file : resources.list("items", ".json")) {
        const auto [ns, path] = splitId(file);
        out.emplace_back(ns + ":" + path.substr(6, path.size() - 11), resources.read(file).value_or(""));
    }
    return out;
}

int wmain(int argc, wchar_t** argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) return std::puts("사용: verify_models build/models [팩...]  또는  verify_models build/models detail 팩 A|B|I 이름"), 2;
    const auto start = Clock::now();
    const std::filesystem::path dir = argv[1];
    std::vector<std::string> args;
    for (int i = 2; i < argc; i++) args.push_back(std::filesystem::path(argv[i]).u8string());
    tracing = args.size() == 4 && args[0] == "detail";
    const std::string wantKind = tracing ? args[2] : "", wantName = tracing ? args[3] : "";
    if (tracing) args = {args[1]};
    wchar_t threads[8] = {};
    loadThreads = GetEnvironmentVariableW(L"THREADS", threads, 8) ? unsigned(std::max(1, _wtoi(threads))) : 2;

    // 팩 -> "종류 이름" -> 해시들
    std::map<std::string, std::map<std::string, std::vector<std::string>>> wanted;
    if (!tracing) {
        std::ifstream in(dir / "oracle.tsv", std::ios::binary);
        if (!in) throw std::runtime_error("정답지가 없음. dev/tools/oracle.sh Models check dev/packs.txt build/models 를 먼저 돌린다");
        for (std::string line; std::getline(in, line);) {
            std::vector<std::string> c(1);
            for (const char ch : line)
                if (ch == '\t') c.emplace_back();
                else if (ch != '\r') c.back() += ch;
            if (c.size() >= 4) wanted[c[1]][c[0] + " " + c[2]] = {c.begin() + 3, c.end()};
        }
    }

    loadItems("data/item_components.tsv");
    Registries registries("data/registries.tsv", nullptr);
    const TestItems items = readTestItems(dir / "stacks.bin", registries);

    int bad = 0, shown = 0, index = -1, packs = 0;
    std::size_t evaluations = 0;
    std::map<std::string, std::string> vanillaItems;
    for (const NamedResources& pack : loadPackList(dir / "packs.txt")) {
        index++;
        std::vector<std::pair<std::string, std::string>> definitions = itemDefinitions(pack.resources);
        if (index == 0) vanillaItems = {definitions.begin(), definitions.end()};
        if (!args.empty() && std::find(args.begin(), args.end(), pack.name) == args.end()) continue;
        packs++;
        std::map<std::string, Tally> tallies;
        std::mutex lock;
        std::size_t seen = 0;
        const auto& want = wanted[pack.name];
        // 정답지에 해시가 둘이면 layerN 모델이 낀 것이라 옆면의 차례만 빼고 비교한다. 무엇이 그런지는 바닐라 쪽이 정한다
        const auto check = [&](const std::string& key, std::uint64_t ordered, std::uint64_t grouped = 0) {
            if (tracing) return;
            std::lock_guard guard(lock);
            seen++;
            Tally& t = tallies[key.substr(0, 1)];
            t.total++;
            const auto it = want.find(key);
            const bool layered = it != want.end() && it->second.size() > 1, ok = it != want.end() && it->second[0] == hex(layered ? grouped : ordered);
            t.same += ok, t.unordered += ok && layered;
            if (!ok && (bad++, shown++ < 15)) std::printf("다름  [%s] %s%s\n", pack.name.c_str(), key.c_str(), it == want.end() ? " (바닐라에는 없음)" : "");
        };

        const auto begin = Clock::now();
        std::vector<Atlas> atlases;
        for (const char* id : kAtlasIds) atlases.emplace_back(pack.resources, id);
        const double atlasTime = since(begin);
        const Atlas &blockAtlas = atlases[1], &itemAtlas = atlases[2];
        auto models = std::make_unique<Models>(pack.resources, blockAtlas, itemAtlas);
        const BlockModels blocks(pack.resources, *models, "data/block_states.tsv");
        const double blockTime = since(begin);
        const ItemModels itemModels(pack.resources, *models, registries);
        const double loadTime = since(begin);
        QuadHash modelQuads;
        for (const auto& [key, hashes] : want)
            if (key[0] == 'M') {
                const Hashes h = hashOf(*models, key.substr(2), modelQuads);
                check(key, h.first, h.second);
            }
        models.reset();  // 구운 뒤에는 없어도 된다

        for (Atlas& a : atlases) {
            if (tracing) {
                if (wantKind == "A" && wantName.compare(0, a.id.size(), a.id) == 0) noteAtlas(a, wantName.size() > a.id.size() ? wantName.substr(a.id.size() + 1) : "");
                continue;
            }
            check("A " + a.id + " " + std::to_string(a.width) + "x" + std::to_string(a.height) + "x" + std::to_string(a.mipLevel), hashOf(a));
            for (const Sprite& s : a.sprites()) check("S " + a.id + " " + s.name, hashOf(s, a.padding));
            a.dropPixels();
        }
        for (const auto& [key, hashes] : want) {  // 설정(밉 단계, 이방성, 텍스처 크기 한도)을 바꾼 블록 아틀라스
            int mips = 0, anisotropy = 0, size = 0;
            if (key[0] != 'O' || !(std::istringstream(key.substr(2)) >> mips >> anisotropy >> size)) continue;
            std::uint64_t h = 0;
            try {
                const Atlas a(pack.resources, "blocks", mips, anisotropy, AtlasLimits{size, size});
                if (!a.squeezed.empty()) throw std::runtime_error("바닐라는 실패한다");  // 우리는 줄여서라도 넣는다 (verify_atlas_fit)
                h = hashOf(a);
                std::vector<const Sprite*> sorted;  // 자바의 Identifier 순서: 경로, 이름공간
                for (const Sprite& s : a.sprites()) sorted.push_back(&s);
                std::sort(sorted.begin(), sorted.end(), [](const Sprite* x, const Sprite* y) { return std::pair(splitId(x->name).second, x->name) < std::pair(splitId(y->name).second, y->name); });
                for (const Sprite* s : sorted) h = mix(h, hashOf(*s, a.padding));
            } catch (const std::runtime_error&) {
                h = 0;  // 다 들어가지 않는다
            }
            check(key, h);
        }

        const std::vector<Block> blockList = readBlocks(blocks);
        const std::size_t kThreads = loadThreads;
        if (!tracing || wantKind == "B")
            parallelFor(tracing ? 1 : kThreads, [&](std::size_t t) {
                QuadHash quads;
                std::unordered_map<const ModelPart*, Hashes> known;
                for (std::size_t i = t; i < blockList.size(); i += tracing ? 1 : kThreads) {
                    if (tracing && blockList[i].name != wantName) continue;
                    const Hashes h = hashBlock(blockList[i], blocks, quads, known);
                    check("B " + blockList[i].name, h.first, h.second);
                }
            });

        std::map<std::string, std::vector<TestStack>> extra;
        const Bytes extraBytes = readFile(dir / ("extra_" + std::to_string(index) + ".bin"));
        Reader r(extraBytes);
        for (int n = r.varint(); n-- > 0;) {
            std::vector<TestStack>& list = extra[r.utf()];
            for (int k = r.varint(); k-- > 0;) list.push_back(readStack(r));
        }
        definitions.emplace_back("nothing:here", "{}");
        if (!tracing || wantKind == "I")
            parallelFor(tracing ? 1 : kThreads, [&](std::size_t t) {
                Evaluator e(itemModels, items);
                for (std::size_t i = t; i < definitions.size(); i += tracing ? 1 : kThreads) {
                    const auto& [id, json] = definitions[i];
                    if (tracing && id != wantName) continue;
                    const auto own = extra.find(id);
                    const auto same = vanillaItems.find(id);
                    e.definition(id, json, own == extra.end() ? nullptr : &own->second, index == 0 || tracing || same == vanillaItems.end() || same->second != json);
                    ItemStack probe;
                    probe.components["minecraft:item_model"].type = Nbt::String, probe.components["minecraft:item_model"].text = id;
                    const ItemModels::Properties& p = itemModels.properties(probe);
                    const std::uint64_t h = mix(mix(mix(std::uint64_t(0), int(p.handAnimationOnSwap)), int(p.oversizedInGui)), p.swapAnimationScale);
                    check("I " + id, mix(e.ordered, h), mix(e.grouped, h));
                }
                std::lock_guard guard(lock);
                evaluations += e.count;
            });
        if (tracing) break;
        if (seen != want.size()) bad++, std::printf("다름  [%s] 바닐라는 %zu개인데 C++ 는 %zu개\n", pack.name.c_str(), want.size(), seen);
        const auto show = [&](const char* kind) { return tallies[kind]; };
        const Tally a = show("A"), o = show("O"), s = show("S"), b = show("B"), m = show("M"), i = show("I");
        std::printf("%s: 아틀라스 %d/%d, 그림 %d/%d, 블록 %d/%d, 아이템 모델 %d/%d (옆면 차례 빼고 본 것 %d), 아이템 정의 %d/%d (%d) | 읽기 %.2f초 (아틀라스 %.2f, 블록 %.2f, 아이템 %.2f)\n", pack.name.c_str(), a.same + o.same, a.total + o.total,
                    s.same, s.total, b.same, b.total, m.same, m.total, m.unordered, i.same, i.total, i.unordered, loadTime, atlasTime, blockTime - atlasTime, loadTime - blockTime);
        std::fflush(stdout);
    }
    if (tracing) {
        std::ofstream(dir / "detail_cpp.txt", std::ios::binary) << trace;
        return 0;
    }
    std::printf("%s: 팩 %d개, 아이템을 그려 본 횟수 %zu, 다른 것 %d개, %.1f초\n", bad || !packs ? "실패" : "통과", packs, evaluations, bad, since(start));
    return !packs || bad ? 1 : 0;
} catch (const std::exception& e) {
    std::printf("오류: %s\n", e.what());
    return 2;
}
