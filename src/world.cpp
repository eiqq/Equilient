#include "world.h"
#include "addons/addon_api.h"

#include "gen/packet_ids.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <utility>

namespace mc {
namespace {

constexpr int kDown = int(Direction::Down), kUp = int(Direction::Up);

int bitsFor(int count) {  // Mth.ceillog2
    int bits = 0;
    while (1 << bits < count) bits++;
    return bits;
}

std::int64_t columnKey(int x, int z) { return std::int64_t(std::uint64_t(std::uint32_t(x)) | std::uint64_t(std::uint32_t(z)) << 32); }

std::int64_t varlong(Reader& r) {
    std::uint64_t out = 0;
    for (int i = 0; i < 10; i++) {
        const std::uint8_t b = r.u8();
        out |= std::uint64_t(b & 127) << (i * 7);
        if (!(b & 128)) return std::int64_t(out);
    }
    throw ProtocolError("VarLong 이 너무 김");
}

// 바이트 수 없이 이어지는 long 배열에서 bits 비트짜리 값을 count 개 꺼낸다. 값은 long 사이에 걸치지 않는다 (SimpleBitStorage)
template <class F>
void readPacked(Reader& r, int bits, int count, F each) {
    const int perLong = 64 / bits;
    const std::uint64_t mask = (std::uint64_t(1) << bits) - 1;
    for (int i = 0; i < count;) {
        std::uint64_t v = std::uint64_t(r.i64());
        for (int k = 0; k < perLong && i < count; k++, i++, v >>= bits) each(i, int(v & mask));
    }
}

std::uint64_t scramble(std::uint64_t r, std::uint64_t c) {  // LinearCongruentialGenerator.next
    return r * (r * 6364136223846793005ull + 1442695040888963407ull) + c;
}

}  // namespace

// ---- 블록 담는 곳 ----

void BlockStorage::read(Reader& r, int stateCount) {
    const int wire = r.u8();
    const auto known = [&](int state) {
        if (state < 0 || state >= stateCount) throw ProtocolError("모르는 블록 상태");
        return std::uint16_t(state);
    };
    palette.clear();
    cells.clear();
    bits = wire == 0 ? 0 : wire <= 4 ? 4 : wire <= 8 ? 8 : 16;
    if (wire == 0) {
        palette.push_back(known(r.varint()));
        return;
    }
    if (bits != 16) {
        const int n = r.varint();
        if (n < 0 || n > 1 << (bits == 4 ? 4 : wire)) throw ProtocolError("팔레트가 너무 큼");
        for (int i = 0; i < n; i++) palette.push_back(known(r.varint()));
    }
    cells.resize(std::size_t(512 * bits));
    const std::size_t size = palette.size();
    if (bits == 4) {
        for (std::size_t i = 0; i < 2048; i += 8) {
            std::uint64_t v = std::uint64_t(r.i64());
            for (std::size_t k = 0; k < 8; k++, v >>= 8) cells[i + k] = std::uint8_t(v);
        }
        if (size < 16)
            for (const std::uint8_t c : cells)
                if (std::size_t(c & 15) >= size || std::size_t(c >> 4) >= size) throw ProtocolError("팔레트에 없는 블록");
    } else if (bits == 8) {
        readPacked(r, wire, 4096, [&](int i, int v) {
            if (std::size_t(v) >= size) throw ProtocolError("팔레트에 없는 블록");
            cells[std::size_t(i)] = std::uint8_t(v);
        });
    } else {
        readPacked(r, bitsFor(stateCount), 4096, [&](int i, int v) { cells[std::size_t(i * 2)] = std::uint8_t(known(v)), cells[std::size_t(i * 2 + 1)] = std::uint8_t(v >> 8); });
    }
}

#if MC >= 260400
void BlockStorage::readBiomes(Reader& r, int count) {
    const int wire = r.u8();
    const auto known = [&](int biome) {
        if (biome < 0 || biome >= count) throw ProtocolError("모르는 바이옴");
        return std::uint16_t(biome);
    };
    palette.clear();
    cells.clear();
    bits = wire == 0 ? 0 : wire <= 4 ? 4 : wire <= 8 ? 8 : 16;
    if (wire == 0) {
        palette.push_back(known(r.varint()));
        return;
    }
    if (bits != 16) {
        const int n = r.varint();
        if (n < 0 || n > 1 << wire) throw ProtocolError("팔레트가 너무 큼");
        for (int i = 0; i < n; i++) palette.push_back(known(r.varint()));
    }
    cells.resize(std::size_t(512 * bits));
    readPacked(r, bits == 16 ? bitsFor(count) : wire, 4096, [&](int i, int v) {  // 블록과 달리 1~3비트도 그 너비 그대로 온다
        const std::size_t at = std::size_t(i);
        if (bits == 16) cells[at * 2] = std::uint8_t(known(v)), cells[at * 2 + 1] = std::uint8_t(v >> 8);
        else if (std::size_t(v) >= palette.size()) throw ProtocolError("팔레트에 없는 바이옴");
        else if (bits == 4) cells[at >> 1] = std::uint8_t(cells[at >> 1] | v << (i & 1) * 4);
        else cells[at] = std::uint8_t(v);
    });
}
#endif

void BlockStorage::grow() {
    const BlockStorage old = *this;
    bits = bits ? bits * 2 : 4;
    cells.assign(std::size_t(512 * bits), 0);
    if (bits == 16) palette.clear();
    for (int i = 0; i < 4096; i++) set(i, old.get(i));
}

void BlockStorage::set(int cell, int state) {
    const std::size_t i = std::size_t(cell);
    if (bits == 16) {
        cells[i * 2] = std::uint8_t(state), cells[i * 2 + 1] = std::uint8_t(state >> 8);
        return;
    }
    std::size_t at = std::size_t(std::find(palette.begin(), palette.end(), std::uint16_t(state)) - palette.begin());
    if (at == palette.size()) {
        if (at == std::size_t(1) << bits) {
            grow();
            return set(cell, state);
        }
        palette.push_back(std::uint16_t(state));
    }
    if (bits == 4) cells[i >> 1] = std::uint8_t((cells[i >> 1] & ~(15 << (i & 1) * 4)) | at << (i & 1) * 4);
    else if (bits == 8) cells[i] = std::uint8_t(at);
}

void Nibbles::set(int cell, int level) {
    if (data.empty()) data.assign(2048, std::uint8_t(value * 17));
    std::uint8_t& b = data[std::size_t(cell >> 1)];
    b = std::uint8_t((b & ~(15 << (cell & 1) * 4)) | level << (cell & 1) * 4);
}

// ---- 빛 ----

// 바닐라 BlockLightEngine, SkyLightEngine 과 그 저장소. 서버가 준 빛 위에, 블록이 바뀐 자리만 스스로 다시 퍼뜨린다.
// 고치는 자료(updating)와 보이는 자료(visible)가 따로 있고, 보이는 것은 run() 끝에서만 바뀐다.
class LightEngine {
public:
    LightEngine(World& world, bool sky) : w(world), sky(sky), minY(world.minSection() - 1), count(world.sectionCount() + 2) {}

    int value(int x, int y, int z) const;
    void views(SectionPos middle, std::array<Region::Light, 27>& out) const;  // 둘레 27구역의 보이는 빛 [dx+1 + (dy+1)*3 + (dz+1)*9]
    void checkBlock(BlockPos p) { toCheck.insert(World::packed(p)); }
    void updateSection(SectionPos s, bool empty);
    void setEnabled(int cx, int cz, bool on);
    void queue(SectionPos s, std::shared_ptr<Nibbles> data);
    bool enabled(int cx, int cz) const { const Column* c = find(cx, cz); return c && c->on; }
    int sectionType(SectionPos p) const {
        const auto* c = find(p.x, p.z);
        if (!c || p.y < minY || p.y >= minY + count) return 2;
        const int state = c->slots[std::size_t(p.y - minY)].state;
        return state & 32 ? 0 : state ? 1 : 2;
    }
    void run();

private:
    using Layer = std::shared_ptr<Nibbles>;
    struct Slot {
        Layer updating, visible, queued;
        SectionPos at;
        std::uint32_t affected = 0;  // 비트 [dx+1 + (dy+1)*3 + (dz+1)*9]: 다시 그려야 하는 이웃
        std::uint8_t state = 0;      // 자료가 있는 이웃 수 + 자기 것이 있으면 32 (SectionState)
        bool changed = false, removing = false;
    };
    static constexpr int kNoTop = INT_MIN;
    struct Column {
        std::vector<Slot> slots;
        bool on = false;
        int top = kNoTop, visibleTop = kNoTop;  // 자료가 있는 맨 위 구역 + 1 (하늘빛만)
    };
    struct Step { int x, y, z, data; };  // data: 밝기 4비트, 방향 6비트, 표시들 (LightEngine.QueueEntry)
    enum { kAll = 1008, kFromEmptyShape = 1024, kFromEmission = 2048 };
    static int only(int direction) { return 1 << (direction + 4); }
    static int except(int direction) { return kAll & ~only(direction); }

    World& w;
    const bool sky;
    const int minY, count;
    int lowest = INT_MAX;                    // 자료가 있던 가장 낮은 구역 (하늘빛만)
    std::unordered_map<std::int64_t, Column> columns;
    std::unordered_set<std::int64_t> toCheck;
    std::vector<Step> decreases, increases;
    std::vector<Slot*> changed, touched, toRemove, queued;
    std::vector<std::int64_t> stale;         // 비었을지도 모르는 기둥
    bool inconsistent = false;
    std::int64_t lastKey[2]{};
    Column* lastColumn[2]{};
    std::uint64_t epoch = nextEpoch();       // find 가 기억한 기둥이 아직 있는가. 기둥을 지울 때마다, 그리고 엔진마다 다르다
    static std::uint64_t nextEpoch() { static std::atomic<std::uint64_t> last{0}; return ++last; }
    std::int64_t chunkKey = 0;               // run() 안에서만: 방금 본 청크
    const World::Chunk* lastChunk = nullptr;
    bool chunkKnown = false;

    const Layer* visible(const Column* c, int sy, bool& flat) const;
    const Column* find(int cx, int cz) const {
        struct Recent { std::uint64_t epoch = 0; std::int64_t key = 0; const Column* column = nullptr; };
        thread_local Recent recent[2];  // 블록빛과 하늘빛 하나씩. 가까운 자리를 이어서 묻는 일이 많다. 스레드마다 따로라 고치지 않는 동안에는 여럿이 함께 물어도 된다
        Recent& r = recent[sky];
        const std::int64_t key = columnKey(cx, cz);
        if (r.epoch == epoch && r.key == key) return r.column;
        const auto it = columns.find(key);
        if (it == columns.end()) return nullptr;
        r = {epoch, key, &it->second};
        return r.column;
    }
    Column* column(int cx, int cz);
    Column& make(int cx, int cz);
    Slot* slot(int sx, int sy, int sz) {
        if (sy < minY || sy >= minY + count) return nullptr;
        Column* c = column(sx, sz);
        return c ? &c->slots[std::size_t(sy - minY)] : nullptr;
    }
    Slot* storing(int sx, int sy, int sz) { Slot* s = slot(sx, sy, sz); return s && s->updating ? s : nullptr; }
    Slot* storingAt(int x, int y, int z) { return storing(x >> 4, y >> 4, z >> 4); }

    void setState(int sx, int sy, int sz, std::uint8_t state);
    void initialize(Slot& s);
    Layer create(const Slot& s);
    void onRemoved(const Slot& s);
    Nibbles& writable(Slot& s);
    void store(Slot& s, int x, int y, int z, int level);
    void touch(Slot& s, std::uint32_t mask) { if (!s.affected) touched.push_back(&s); s.affected |= mask; }
    int topOf(const Column* c) const { return c && c->top != kNoTop ? c->top : lowest; }

    const World::Chunk* chunkAt(int x, int z);
    const BlockFacts& facts(int x, int y, int z);
    int emission(const BlockFacts& f, int x, int z) { return f.lightEmission && enabled(x >> 4, z >> 4) ? f.lightEmission : 0; }
    int lowestSource(int x, int z, int otherwise);
    void checkNode(int x, int y, int z);
    void updateSources(int x, int z, int lowestSourceY);
    void increase(const Step& e);
    void decrease(const Step& e);
    int emptyBelow(int x, int y, int z);
    void throughEmpty(int x, int y, int z, int direction, int level, bool up, int emptySections);
    void settle();
    void swap();
};

class LevelLight {
public:
    LevelLight(World& w, bool hasSky) : block(w, false), sky(w, true), hasSky(hasSky) {}
    LightEngine block, sky;
    const bool hasSky;
    template <class F> void each(F f) { f(block); if (hasSky) f(sky); }
};

LightEngine::Column* LightEngine::column(int cx, int cz) {
    const std::int64_t key = columnKey(cx, cz);
    for (int i = 0; i < 2; i++)
        if (lastColumn[i] && lastKey[i] == key) return lastColumn[i];
    const auto it = columns.find(key);
    if (it == columns.end()) return nullptr;
    lastKey[1] = lastKey[0], lastColumn[1] = lastColumn[0];
    lastKey[0] = key, lastColumn[0] = &it->second;
    return lastColumn[0];
}

LightEngine::Column& LightEngine::make(int cx, int cz) {
    Column& c = columns[columnKey(cx, cz)];
    if (c.slots.empty()) {
        c.slots.resize(std::size_t(count));
        for (int i = 0; i < count; i++) c.slots[std::size_t(i)].at = {cx, minY + i, cz};
    }
    return c;
}

// 보이는 빛. 하늘빛은 자료가 없는 구역이면 위로 올라가며 처음 만난 자료의 맨 아래 층(flat)을 쓴다. 끝까지 없으면 nullptr
const LightEngine::Layer* LightEngine::visible(const Column* c, int sy, bool& flat) const {
    const int top = !c ? sy : !sky ? sy + 1 : c->visibleTop != kNoTop ? c->visibleTop : sy;
    for (int y = sy; y < top; y++) {
        if (y < minY || y >= minY + count) continue;
        flat = y != sy;
        if (const Layer& l = c->slots[std::size_t(y - minY)].visible) return &l;
    }
    return nullptr;
}

void LightEngine::views(SectionPos middle, std::array<Region::Light, 27>& out) const {
    for (std::size_t i = 0; i < 9; i++) {  // 기둥은 하나에 한 번만 찾는다
        const Column* c = find(middle.x + int(i % 3) - 1, middle.z + int(i / 3) - 1);
        for (std::size_t y = 0; y < 3; y++) {
            bool flat = false;
            const Layer* l = visible(c, middle.y + int(y) - 1, flat);
            Region::Light& to = out[i % 3 + y * 3 + i / 3 * 9];
            if (l) to = {*l, 0, flat};
            else to = {nullptr, std::uint8_t(sky ? 15 : 0), false};
        }
    }
}

int LightEngine::value(int x, int y, int z) const {
    bool flat = false;
    const Layer* l = visible(find(x >> 4, z >> 4), y >> 4, flat);
    return l ? (*l)->get(cellIndex(x, flat ? 0 : y, z)) : sky ? 15 : 0;
}

void LightEngine::updateSection(SectionPos s, bool empty) {
    const Slot* own = slot(s.x, s.y, s.z);
    const std::uint8_t state = own ? own->state : std::uint8_t(0), next = std::uint8_t(empty ? state & ~32 : state | 32);
    if (state == next) return;
    setState(s.x, s.y, s.z, next);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
            for (int dz = -1; dz <= 1; dz++)
                if (dx || dy || dz) {
                    const std::uint8_t old = make(s.x + dx, s.z + dz).slots[std::size_t(s.y + dy - minY)].state;
                    setState(s.x + dx, s.y + dy, s.z + dz, std::uint8_t((old & 32) | ((old & 31) + (empty ? -1 : 1))));
                }
}

void LightEngine::setState(int sx, int sy, int sz, std::uint8_t state) {
    Slot& s = make(sx, sz).slots[std::size_t(sy - minY)];
    const std::uint8_t old = std::exchange(s.state, state);
    if (state && !old) initialize(s);
    if (!state && old) s.removing = true, toRemove.push_back(&s), inconsistent = true;
}

void LightEngine::initialize(Slot& s) {
    if (std::exchange(s.removing, false)) return;  // 없애기로 했던 것이 되살아났다: 옛 자료를 그대로 쓴다
    s.updating = create(s);
    if (!s.changed) s.changed = true, changed.push_back(&s);
    if (sky) {
        lowest = std::min(lowest, s.at.y);
        Column& c = *column(s.at.x, s.at.z);
        if (topOf(&c) < s.at.y + 1) c.top = s.at.y + 1;
    }
    touch(s, (1u << 27) - 1);
    inconsistent = true;
}

LightEngine::Layer LightEngine::create(const Slot& s) {
    if (s.queued) return s.queued;
    if (!sky) return std::make_shared<Nibbles>();
    Column& c = *column(s.at.x, s.at.z);
    const int top = topOf(&c);
    if (top == lowest || s.at.y >= top) return std::make_shared<Nibbles>(Nibbles{{}, std::uint8_t(c.on ? 15 : 0)});
    int y = s.at.y + 1;
    while (!c.slots[std::size_t(y - minY)].updating) y++;
    auto out = std::make_shared<Nibbles>(*c.slots[std::size_t(y - minY)].updating);
    for (std::size_t i = 128; i < out->data.size(); i += 128) std::copy_n(out->data.begin(), 128, out->data.begin() + std::ptrdiff_t(i));
    return out;
}

void LightEngine::onRemoved(const Slot& s) {
    Column& c = *column(s.at.x, s.at.z);
    int y = s.at.y;
    if (!sky || topOf(&c) != y + 1) return;
    while (y >= lowest && !storing(s.at.x, y, s.at.z)) y--;
    c.top = storing(s.at.x, y, s.at.z) ? y + 1 : kNoTop;
}

void LightEngine::queue(SectionPos s, std::shared_ptr<Nibbles> data) {
    if (data) {
        Slot& to = make(s.x, s.z).slots[std::size_t(s.y - minY)];
        if (!to.queued) queued.push_back(&to);
        to.queued = std::move(data);
        inconsistent = true;
    } else if (Slot* to = slot(s.x, s.y, s.z)) {
        to->queued.reset();
    }
}

Nibbles& LightEngine::writable(Slot& s) {
    if (!s.changed) {
        s.changed = true;
        changed.push_back(&s);
        s.updating = std::make_shared<Nibbles>(*s.updating);
    }
    return *s.updating;
}

void LightEngine::store(Slot& s, int x, int y, int z, int level) {
    writable(s).set(cellIndex(x, y, z), level);
    std::uint32_t mask = 0;
    const auto range = [](int v) { return std::pair((v & 15) == 0 ? 0 : 1, (v & 15) == 15 ? 2 : 1); };
    const auto [x0, x1] = range(x);
    const auto [y0, y1] = range(y);
    const auto [z0, z1] = range(z);
    for (int k = z0; k <= z1; k++)
        for (int j = y0; j <= y1; j++)
            for (int i = x0; i <= x1; i++) mask |= 1u << (i + j * 3 + k * 9);
    touch(s, mask);
}

void LightEngine::setEnabled(int cx, int cz, bool on) {
    if (Column* c = column(cx, cz)) c->on = on;
    else if (on) make(cx, cz).on = true;
    if (!on) stale.push_back(columnKey(cx, cz));
    if (!sky || !on) return;
    // 하늘이 그대로 닿는 구역 중 서버가 빈 자료를 준 것은 꽉 찬 빛으로 본다
    int highest = INT_MIN;
    if (const World::Chunk* c = w.chunk(cx, cz)) {
        highest = *std::max_element(c->skySource.begin(), c->skySource.end());
        if (highest == w.dim.minY - 1) highest = INT_MIN;
    }
    const int fullFrom = (int(std::uint32_t(highest) - 1u) >> 4) + 1;  // 아무것도 없으면 자바의 넘침 때문에 아주 큰 값이 되어 아무 일도 안 한다
    Column& c = *column(cx, cz);
    for (int y = topOf(&c) - 1; y >= std::max(lowest, fullFrom); y--)
        if (Slot* s = storing(cx, y, cz)) {
            Nibbles& n = writable(*s);
            if (n.data.empty() && n.value == 0) n.value = 15;
        }
}

const World::Chunk* LightEngine::chunkAt(int x, int z) {
    const std::int64_t key = columnKey(x >> 4, z >> 4);
    if (!std::exchange(chunkKnown, true) || chunkKey != key) chunkKey = key, lastChunk = w.chunk(x >> 4, z >> 4);
    return lastChunk;
}

const BlockFacts& LightEngine::facts(int x, int y, int z) {
    const World::Chunk* c = chunkAt(x, z);
    return w.blocks[c ? w.blockIn(*c, x, y, z) : w.bedrock];
}

int LightEngine::lowestSource(int x, int z, int otherwise) {
    const World::Chunk* c = chunkAt(x, z);
    if (!c) return otherwise;
    const int y = c->skySource[std::size_t((x & 15) + (z & 15) * 16)];
    return y == w.dim.minY - 1 ? INT_MIN : y;
}

void LightEngine::checkNode(int x, int y, int z) {
    int lowestY = INT_MAX;
    if (sky && enabled(x >> 4, z >> 4)) {
        lowestY = lowestSource(x, z, INT_MAX);
        if (lowestY != INT_MAX) updateSources(x, z, lowestY);
    }
    Slot* s = storingAt(x, y, z);
    if (!s) return;
    if (sky && y >= lowestY) {
        decreases.push_back({x, y, z, except(kUp) | 15});
        increases.push_back({x, y, z, except(kUp) | 15});
        return;
    }
    const int old = s->updating->get(cellIndex(x, y, z));
    const BlockFacts* f = sky ? nullptr : &facts(x, y, z);
    const int own = sky ? 0 : emission(*f, x, z);
    if (sky ? old > 0 : own < old) {
        store(*s, x, y, z, 0);
        decreases.push_back({x, y, z, kAll | old});
    } else {
        decreases.push_back({x, y, z, kAll | 1});  // 이웃의 빛을 끌어온다
    }
    if (own > 0) increases.push_back({x, y, z, kAll | kFromEmission | (f->is(BlockFacts::LightShape) ? 0 : kFromEmptyShape) | own});
}

// 하늘이 그대로 닿는 높이가 바뀐 기둥: 아래는 끄고 위는 켠다
void LightEngine::updateSources(int x, int z, int lowestY) {
    const int sx = x >> 4, sz = z >> 4, bottom = int(std::uint32_t(lowest) << 4);
    if (lowestY > bottom) {
        const int start = lowestY - 1;
        bool done = false;
        for (int sy = start >> 4; sy >= lowest && !done; sy--)
            if (Slot* s = storing(sx, sy, sz))
                for (int y = std::min(sy * 16 + 15, start); y >= sy * 16; y--) {
                    if (s->updating->get(cellIndex(x, y, z)) != 15) { done = true; break; }
                    store(*s, x, y, z, 0);
                    decreases.push_back({x, y, z, (y == start ? int(kAll) : except(kUp)) | 15});
                }
    }
    const int neighbors = std::max({lowestSource(x - 1, z, INT_MIN), lowestSource(x + 1, z, INT_MIN), lowestSource(x, z - 1, INT_MIN), lowestSource(x, z + 1, INT_MIN)});
    const int start = std::max(lowestY, bottom), top = topOf(column(sx, sz));
    for (int sy = start >> 4; top != lowest && sy < top; sy++)
        if (Slot* s = storing(sx, sy, sz))
            for (int y = std::max(sy * 16, start); y <= sy * 16 + 15; y++) {
                if (s->updating->get(cellIndex(x, y, z)) == 15) return;
                store(*s, x, y, z, 15);
                if (y < neighbors || y == lowestY) increases.push_back({x, y, z, except(kUp) | 15});
            }
}

void LightEngine::increase(const Step& e) {
    const int level = e.data & 15, below = sky ? emptyBelow(e.x, e.y, e.z) : 0;
    const BlockFacts* from = nullptr;
    for (int d = 0; d < 6; d++) {
        if (!(e.data & only(d))) continue;
        const int x = e.x + kSteps[d][0], y = e.y + kSteps[d][1], z = e.z + kSteps[d][2];
        Slot* s = storingAt(x, y, z);
        if (!s) continue;
        const int old = s->updating->get(cellIndex(x, y, z));
        if (level - 1 <= old) continue;
        const BlockFacts& to = facts(x, y, z);
        const int next = level - std::max(1, int(to.lightDampening));
        if (next <= old) continue;
        if (!from) from = e.data & kFromEmptyShape ? &w.blocks[0] : &facts(e.x, e.y, e.z);
        if (w.blocks.facesOcclude(from->lightFace(d), to.lightFace(opposite(d)))) continue;
        store(*s, x, y, z, next);
        if (next > 1) increases.push_back({x, y, z, except(opposite(d)) | (to.is(BlockFacts::LightShape) ? 0 : kFromEmptyShape) | next});
        if (sky) throughEmpty(x, y, z, d, next, true, below);
    }
}

void LightEngine::decrease(const Step& e) {
    const int level = e.data & 15, below = sky ? emptyBelow(e.x, e.y, e.z) : 0;
    for (int d = 0; d < 6; d++) {
        if (!(e.data & only(d))) continue;
        const int x = e.x + kSteps[d][0], y = e.y + kSteps[d][1], z = e.z + kSteps[d][2];
        Slot* s = storingAt(x, y, z);
        if (!s) continue;
        const int old = s->updating->get(cellIndex(x, y, z));
        if (old == 0) continue;
        if (old > level - 1) {  // 더 밝은 이웃: 꺼진 자리를 이쪽에서 다시 밝힌다
            increases.push_back({x, y, z, only(opposite(d)) | old});
            continue;
        }
        const BlockFacts* f = sky ? nullptr : &facts(x, y, z);
        const int own = sky ? 0 : emission(*f, x, z);
        store(*s, x, y, z, 0);
        if (own < old) decreases.push_back({x, y, z, except(opposite(d)) | old});
        if (own > 0) increases.push_back({x, y, z, kAll | kFromEmission | (f->is(BlockFacts::LightShape) ? 0 : kFromEmptyShape) | own});
        if (sky) throughEmpty(x, y, z, d, old, false, below);
    }
}

// 구역 바닥 가장자리의 칸이면, 그 아래로 자료가 없는 구역이 몇 개 이어지는가
int LightEngine::emptyBelow(int x, int y, int z) {
    const int lx = x & 15, lz = z & 15;
    if ((y & 15) != 0 || (lx != 0 && lx != 15 && lz != 0 && lz != 15)) return 0;
    int n = 0;
    while (!storing(x >> 4, (y >> 4) - n - 1, z >> 4) && (y >> 4) - n - 1 >= lowest) n++;
    return n;
}

// 자료가 없는 구역은 위 구역의 바닥 빛이 그대로 내려온 것으로 치므로, 옆 기둥에는 그 높이 전체에서 빛이 들어간다
void LightEngine::throughEmpty(int x, int y, int z, int direction, int level, bool up, int emptySections) {
    static constexpr int kEdge[6][2] = {{-1, -1}, {-1, -1}, {-1, 15}, {-1, 0}, {15, -1}, {0, -1}};  // 방향마다 막 넘어온 x, z
    if (emptySections == 0 || direction < 2 || (kEdge[direction][0] >= 0 ? (x & 15) != kEdge[direction][0] : (z & 15) != kEdge[direction][1])) return;
    const int above = y >> 4;
    for (int sy = above - 1; sy >= above - emptySections; sy--) {
        Slot* s = storing(x >> 4, sy, z >> 4);
        if (!s) continue;
        for (int ly = 15; ly >= 0; ly--) {
            const int ny = sy * 16 + ly;
            store(*s, x, ny, z, up ? level : 0);
            if (!up) decreases.push_back({x, ny, z, except(opposite(direction)) | level});
            else if (level > 1) increases.push_back({x, ny, z, except(opposite(direction)) | kFromEmptyShape | level});
        }
    }
}

void LightEngine::run() {
    chunkKnown = false;
    for (const std::int64_t node : toCheck) {
        const BlockPos p = World::unpacked(node);
        checkNode(p.x, p.y, p.z);
    }
    toCheck.clear();
    for (std::size_t i = 0; i < decreases.size(); i++) decrease(Step(decreases[i]));
    decreases.clear();
    for (std::size_t i = 0; i < increases.size(); i++) {
        const Step e = increases[i];
        Slot* s = storingAt(e.x, e.y, e.z);
        if (!s) continue;
        int level = s->updating->get(cellIndex(e.x, e.y, e.z));
        if (e.data & kFromEmission && level < (e.data & 15)) store(*s, e.x, e.y, e.z, level = e.data & 15);
        if (level == (e.data & 15)) increase(e);
    }
    increases.clear();
    settle();
    swap();
}

// 없어진 구역을 치우고, 서버가 준 자료를 제자리에 놓는다 (markNewInconsistencies)
void LightEngine::settle() {
    if (!std::exchange(inconsistent, false)) return;
    toRemove.erase(std::remove_if(toRemove.begin(), toRemove.end(), [](Slot* s) { return !std::exchange(s->removing, false); }), toRemove.end());
    for (Slot* s : toRemove) s->queued.reset(), s->updating.reset();
    for (Slot* s : toRemove) {
        onRemoved(*s);
        if (!s->changed) s->changed = true, changed.push_back(s);
    }
    std::vector<Slot*> waiting;
    for (Slot* s : queued) {
        if (!s->queued) continue;
        if (!s->updating) {
            waiting.push_back(s);
            continue;
        }
        if (s->updating != s->queued) {
            s->updating = s->queued;
            if (!s->changed) s->changed = true, changed.push_back(s);
        }
        s->queued.reset();
    }
    queued = std::move(waiting);
}

void LightEngine::swap() {
    for (Slot* s : changed) {
        s->visible = s->updating;
        s->changed = false;
        Column& c = *column(s->at.x, s->at.z);
        c.visibleTop = c.top;
    }
    changed.clear();
    for (Slot* s : touched) {
        for (int i = 0; i < 27; i++)
            if (s->affected >> i & 1) w.markDirty(s->at.x + i % 3 - 1, s->at.y + i / 3 % 3 - 1, s->at.z + i / 9 - 1);
        s->affected = 0;
    }
    touched.clear();
    // 멀어져서 아무것도 안 남은 기둥은 버린다
    for (const Slot* s : toRemove) stale.push_back(columnKey(s->at.x, s->at.z));
    toRemove.clear();
    if (stale.empty()) return;
    queued.erase(std::remove_if(queued.begin(), queued.end(), [](const Slot* s) { return !s->queued; }), queued.end());
    for (const std::int64_t key : stale) {
        const auto c = columns.find(key);
        if (c == columns.end() || c->second.on) continue;
        const auto& slots = c->second.slots;
        if (std::any_of(slots.begin(), slots.end(), [](const Slot& s) { return s.state || s.updating || s.visible || s.queued; })) continue;
        columns.erase(c);
        lastColumn[0] = lastColumn[1] = nullptr;
        epoch = nextEpoch();
    }
    stale.clear();
}

// ---- 월드 ----

World::World(const Registries& r, const Blocks& b) : registries(r), blocks(b), bedrock(b.defaultState("minecraft:bedrock")) {}
World::~World() = default;

std::int64_t World::packed(BlockPos p) {
    return std::int64_t(std::uint64_t(p.x & 0x3FFFFFF) << 38 | std::uint64_t(p.z & 0x3FFFFFF) << 12 | std::uint64_t(p.y & 0xFFF));
}
BlockPos World::unpacked(std::int64_t v) {
    return {int(v >> 38), int(std::int64_t(std::uint64_t(v) << 52) >> 52), int(std::int64_t(std::uint64_t(v) << 26) >> 38)};
}

bool World::handle(int packet, Reader r) {
    namespace in = packets::play_in;
    if (dim.type < 0 && packet != in::LOGIN) return false;
    switch (packet) {
        case in::LOGIN: enter(r, true); return true;
        case in::RESPAWN: enter(r, false); return true;
        case in::LEVEL_CHUNK_WITH_LIGHT: {
            const auto ready = std::static_pointer_cast<Decoded>(std::exchange(prepared, nullptr));
            place(ready && ready->shape == shape ? std::move(*ready) : decode(r, shape));  // 다른 차원의 높이로 풀어 두었으면 다시 푼다
            return true;
        }
        case in::LIGHT_UPDATE: {
            const int x = r.varint(), z = r.varint();
            lightQueue.push_back({LightTask::Update, x, z, readLight(r)});
            return true;
        }
        case in::BLOCK_UPDATE: {
            const BlockPos p = unpacked(r.i64());
            setBlock(p, r.varint());
            return true;
        }
        case in::SECTION_BLOCKS_UPDATE: {
            const SectionPos s = SectionPos::of(r.i64());
            for (int n = r.varint(); n-- > 0;) {
                const std::int64_t v = varlong(r);
                setBlock({s.x * 16 + int(v >> 8 & 15), s.y * 16 + int(v & 15), s.z * 16 + int(v >> 4 & 15)}, int(v >> 12));
            }
            return true;
        }
        case in::FORGET_LEVEL_CHUNK: {
            const std::int64_t v = r.i64();
            const int x = int(std::uint32_t(v)), z = int(v >> 32);
            if (chunk(x, z)) {
                auto& at = chunks[slot(x, z)];
                unload(*at);
                at.reset();
                --chunkCount;
            }
            lightQueue.push_back({LightTask::Forget, x, z, {}});
            return true;
        }
        case in::CHUNKS_BIOMES: {
            biomeChanges++;
            std::vector<std::pair<int, int>> changed;
            for (int n = r.varint(); n-- > 0;) {
                const std::int64_t v = r.i64();
                changed.emplace_back(int(std::uint32_t(v)), int(v >> 32));
                const int size = r.varint();
                Reader body(r.take(std::size_t(size)), std::size_t(size));
                if (Chunk* c = chunk(changed.back().first, changed.back().second))
                    for (std::size_t i = 0; i < c->sections.size(); i++) readBiomes(own(*c, i), body, shape.biomes);
            }
            for (const auto& [x, z] : changed)
                for (int y = minSection(); y < minSection() + sectionCount(); y++)
                    for (int d = 0; d < 9; d++) markDirty(x + d % 3 - 1, y, z + d / 3 - 1);
            return true;
        }
        case in::SET_CHUNK_CACHE_CENTER: {
            const int oldX = viewCenterX, oldZ = viewCenterZ;
            viewCenterX = r.varint(), viewCenterZ = r.varint();
            findMiddle();
            if (auto change = addons::Controls::chunk) for (auto& c : chunks) if (c) {
                const bool was = std::abs(c->x-oldX)<=chunkRadius && std::abs(c->z-oldZ)<=chunkRadius;
                const bool now = inRange(c->x,c->z);
                if (was!=now) change(*this, now ? addons::ChunkEvent::Load : addons::ChunkEvent::Unload, c->x, c->z);
            }
            return true;
        }
        case in::SET_CHUNK_CACHE_RADIUS: setRadius(r.varint()); return true;
        case in::BLOCK_ENTITY_DATA: {
            const BlockPos p = unpacked(r.i64());
            const int type = r.varint();
            Chunk* c = chunk(p.x >> 4, p.z >> 4);
            if (!c) return true;
            auto e = c->entities.find(entityKey(p));
            const bool late = e == c->entities.end();
            if (late) {  // Level.getBlockEntity 는 없으면 만든다. Paper 는 청크에 아주 많으면 넘친 것을 청크 뒤에 따로 보낸다
                if (type < 0 || blocks.type(block(p.x, p.y, p.z)).blockEntity != type) return true;
                e = c->entities.emplace(entityKey(p), BlockEntity{p, type, {}}).first;
                if (globalTypes.count(type)) globals.insert(packed(p));
                markBlock(p);
            }
            if (e->second.type != type) return true;
            load(e->second, Nbt::read(r));
            if (late) if (auto change = addons::Controls::block) change(*this, p, -1, type);
            return true;
        }
        default: return false;
    }
}

// ClientPacketListener.handleLogin, handleRespawn 에서 월드를 만드는 부분 + CommonPlayerSpawnInfo
void World::enter(Reader& r, bool login) {
    int radius = serverDistance;
    if (login) {
        r.i32();
        r.boolean();
        for (int n = r.varint(); n-- > 0;) r.utf();
        r.varint();
        radius = r.varint();
        r.varint();
        r.take(3);
    }
    Dimension next;
    next.type = r.varint();
    next.name = fullId(r.utf());
#if MC < 260400
    next.biomeSeed = r.i64();
#endif
    if (!login && next.name == dim.name) return;  // 같은 차원에서 되살아나면 월드는 그대로다
    const Nbt* type = registries.value("minecraft:dimension_type", next.type);
    if (!type) throw ProtocolError("모르는 차원 종류");
    next.minY = type->i32("min_y"), next.height = type->i32("height");
    next.skyLight = type->i32("has_skylight") != 0;
    next.ambientLight = float(type->number("ambient_light"));
    next.netherShade = type->string("cardinal_light", "default") == "nether";
    if (const Nbt* rules = type->find("attributes"))
        if (const Nbt* lava = rules->find("minecraft:gameplay/fast_lava")) next.fastLava = (lava->type == Nbt::Compound ? lava->number("argument") : lava->number()) != 0;
    dim = std::move(next);
    plains = registries.id("minecraft:worldgen/biome", "plains");
    mobSpawner = registries.id("minecraft:block_entity_type", "mob_spawner"), trialSpawner = registries.id("minecraft:block_entity_type", "trial_spawner");
    pistonType = registries.id("minecraft:block_entity_type", "piston");
    globals.clear(), globalTypes.clear();
    for (const char* t : {"beacon", "structure_block", "test_instance_block"}) globalTypes.insert(registries.id("minecraft:block_entity_type", t));
    pistons.clear();
    viewCenterX = viewCenterZ = 0;
    chunks.clear();
    chunkRadius = 0;
    setRadius(radius);
    dirty.clear();
    lightQueue.clear();
    lightQueueAt = 0;
    light = std::make_unique<LevelLight>(*this, dim.skyLight);
    std::lock_guard guard(shapeLock);
    shape = {dim.minY, dim.height, registries.size("minecraft:worldgen/biome")};
}

void World::setRadius(int serverRadius) {
    serverDistance = serverRadius;
    const int radius = std::max(2, serverRadius) + 3;
    if (radius == chunkRadius) return;
    auto old = std::move(chunks);
    chunkRadius = radius;
    viewRange = radius * 2 + 1;
    biomeChanges++;
    findMiddle();
    chunks.clear();
    chunks.resize(std::size_t(viewRange) * std::size_t(viewRange));
    chunkCount = 0;
    for (auto& c : old) {
        if (!c) continue;
        if (inRange(c->x, c->z)) chunks[slot(c->x, c->z)] = std::move(c), ++chunkCount;
        else {
            if (auto change = addons::Controls::chunk) change(*this, addons::ChunkEvent::Unload, c->x, c->z);
            forgetGlobals(*c);
        }
    }
}

bool World::inRange(int x, int z) const { return std::abs(x - viewCenterX) <= chunkRadius && std::abs(z - viewCenterZ) <= chunkRadius; }

void World::findMiddle() {
    const auto mod = [this](int v) { return (v % viewRange + viewRange) % viewRange; };
    middleX = mod(viewCenterX), middleZ = mod(viewCenterZ);
}

std::size_t World::slot(int x, int z) const {  // 범위 안(inRange)의 것만. 좌표를 viewRange 로 나눈 나머지와 같다
    const auto wrap = [this](int v) { return std::size_t(v < 0 ? v + viewRange : v >= viewRange ? v - viewRange : v); };
    return wrap(middleZ + z - viewCenterZ) * std::size_t(viewRange) + wrap(middleX + x - viewCenterX);
}

World::Chunk* World::chunk(int x, int z) const {
    if (!inRange(x, z) || chunks.empty()) return nullptr;
    Chunk* c = chunks[slot(x, z)].get();
    return c && c->x == x && c->z == z ? c : nullptr;
}

Section& World::own(Chunk& c, std::size_t index) {
    auto& s = c.sections[index];
    if (s.use_count() > 1) s = std::make_shared<Section>(*s);
    else std::atomic_thread_fence(std::memory_order_acquire);  // 다른 스레드가 방금 놓은 것이면 그 읽기가 끝난 뒤에 고친다
    return *s;
}

#if MC >= 260400
void World::readBiomes(Section& s, Reader& r, int count) { s.biomes.readBiomes(r, count); }
#else
void World::readBiomes(Section& s, Reader& r, int count) {
    const int bits = r.u8();
    const auto known = [&](int biome) {
        if (biome < 0 || biome >= count) throw ProtocolError("모르는 바이옴");
        return std::uint16_t(biome);
    };
    if (bits == 0) {
        s.biomes.fill(known(r.varint()));
        return;
    }
    std::vector<std::uint16_t> palette;
    if (bits <= 3)
        for (int n = r.varint(); n-- > 0;) palette.push_back(known(r.varint()));
    readPacked(r, bits <= 3 ? bits : bitsFor(count), 64, [&](int i, int v) {
        if (bits <= 3 && std::size_t(v) >= palette.size()) throw ProtocolError("팔레트에 없는 바이옴");
        s.biomes[std::size_t(i)] = bits <= 3 ? palette[std::size_t(v)] : known(v);
    });
}
#endif

World::LightData World::readLight(Reader& r) {
    LightData out;
    const auto mask = [&](std::vector<std::uint8_t>& to) {
        const std::size_t n = std::size_t(r.varint());
        const std::uint8_t* b = r.take(n);
        to.assign(b, b + n);
    };
    mask(out.has[0]), mask(out.has[1]), mask(out.blank[0]), mask(out.blank[1]);
    for (auto& list : out.data)
        for (int n = r.varint(); n-- > 0;) {
            if (r.varint() != 2048) throw ProtocolError("빛 자료의 크기가 이상함");
            const std::uint8_t* b = r.take(2048);
            // 하늘 위쪽처럼 모두 같은 값이면 값만 둔다. 모두 0 인 것은 "빈 자료"와 뜻이 달라서(setEnabled) 그대로 둔다
            const bool flat = b[0] != 0 && b[0] % 17 == 0 && std::equal(b + 1, b + 2048, b);
            list.push_back(std::make_shared<Nibbles>(flat ? Nibbles{{}, std::uint8_t(b[0] & 15)} : Nibbles{{b, b + 2048}, 0}));
        }
    return out;
}

std::shared_ptr<void> World::prepare(Reader r) const {
    Shape s;
    {
        std::lock_guard guard(shapeLock);
        s = shape;
    }
    return s.height ? std::make_shared<Decoded>(decode(r, s)) : nullptr;
}

World::Decoded World::decode(Reader r, const Shape& s) const {
    Decoded out{s, std::make_unique<Chunk>()};
    Chunk& c = *out.chunk;
    c.x = r.i32(), c.z = r.i32();
    const int bits = bitsFor(s.height + 1), perLong = 64 / bits;
    for (int maps = r.varint(); maps-- > 0;) {
        const int type = r.varint(), n = r.varint(), h = type == 1 ? Surface : type == 3 ? OceanFloor : type == 4 ? Motion : type == 5 ? NoLeaves : -1;
        const auto* packed = r.take(std::size_t(n) * 8);
        if (n != (256 + perLong - 1) / perLong || h < 0) continue;
        out.hasHeights[h] = true;
        Reader values(packed, std::size_t(n) * 8);
        for (int i = 0; i < 256;) {
            auto word = std::uint64_t(values.i64());
            for (int j = 0; j < perLong && i < 256; ++j, ++i, word >>= bits) c.heights[h][std::size_t(i)] = std::uint16_t(word & ((1u << bits) - 1));
        }
    }
    const int size = r.varint();
    Reader body(r.take(std::size_t(size)), std::size_t(size));
    for (int i = 0; i < s.height >> 4; i++) {
        auto section = std::make_shared<Section>();
        section->nonEmpty = std::int16_t(body.u16());
        section->fluids = std::int16_t(body.u16());
        section->blocks.read(body, blocks.size());
        readBiomes(*section, body, s.biomes);
        c.solid.push_back(!section->onlyAir());
        c.sections.push_back(std::move(section));
    }
    setSkySources(c, s.minY);
    for (int n = r.varint(); n-- > 0;) {
        const int xz = r.u8(), y = std::int16_t(r.u16()), type = r.varint(), at = (y - s.minY) >> 4;
        Nbt data = Nbt::read(r);
        BlockEntity e;
        e.pos = {c.x * 16 + (xz >> 4), y, c.z * 16 + (xz & 15)};
        const int state = at >= 0 && at < int(c.sections.size()) && c.solid[std::size_t(at)] ? c.sections[std::size_t(at)]->blocks.get(cellIndex(e.pos.x, y, e.pos.z)) : 0;
        e.type = blocks.type(state).blockEntity;  // 종류는 블록이 정하고, 같을 때만 내용을 받는다
        if (e.type < 0) continue;
        if (e.type == type && data) e.data = std::move(data);
        out.entities.push_back(std::move(e));
    }
    out.light = readLight(r);
    return out;
}

void World::place(Decoded d) {
    biomeChanges++;
    const int x = d.chunk->x, z = d.chunk->z;
    if (inRange(x, z)) {
        auto& at = chunks[slot(x, z)];
        const bool replace = at && at->x == x && at->z == z;
        if (!at) ++chunkCount;
        else if (at->x != x || at->z != z) unload(*at);
        else {
            forgetGlobals(*at);
            for (int h = 0; h < 4; h++)
                if (!d.hasHeights[h]) d.chunk->heights[h] = at->heights[h];
        }
        at = std::move(d.chunk);
        for (BlockEntity& e : d.entities) {
            if (e.data) load(e, std::move(e.data));
            if (globalTypes.count(e.type)) globals.insert(packed(e.pos));
            at->entities.insert_or_assign(entityKey(e.pos), std::move(e));
        }
        if (auto change = addons::Controls::chunk) change(*this, replace ? addons::ChunkEvent::Replace : addons::ChunkEvent::Load, x, z);
    }
    lightQueue.push_back({LightTask::Chunk, x, z, std::move(d.light)});
}

void World::load(BlockEntity& e, Nbt data) {
    // 소환기 둘은 내용이 올 때마다 스스로 다시 그려 달라고 한다 (BaseSpawner.setNextSpawnData, TrialSpawnerBlockEntity.loadAdditional)
    if (e.type == trialSpawner || (e.type == mobSpawner && data.find("SpawnData"))) markBlock(e.pos);
    e.data = std::move(data);
    e.revision = BlockEntity::next();
}

void World::forgetGlobals(const Chunk& c) {
    if (globals.empty()) return;
    for (const auto& [key, e] : c.entities) globals.erase(packed(e.pos));
}

std::vector<BlockPos> World::globalBlockEntities() const {
    std::vector<BlockPos> out;
    for (const std::int64_t p : globals) out.push_back(unpacked(p));
    return out;
}

void World::unload(Chunk& c) {
    if (auto change = addons::Controls::chunk) change(*this, addons::ChunkEvent::Unload, c.x, c.z);
    biomeChanges++;
    forgetGlobals(c);
    c.entities.clear();
    light->each([&](LightEngine& e) { e.setEnabled(c.x, c.z, false); });
}

void World::update() {
    if (!light) return;
    const std::size_t waiting = lightQueue.size() - lightQueueAt;
    // 1,000개가 넘으면(멀리 순간이동했을 때) 바닐라는 한 프레임에 모두 해서 그동안 멈춘다. 우리는 4 ms 까지만 하고 나머지는 다음 프레임에
    const auto begun = std::chrono::steady_clock::now();
    for (std::size_t n = waiting < 1000 ? std::min(waiting, std::max<std::size_t>(10, waiting / 10)) : waiting; n-- > 0;) {
        apply(lightQueue[lightQueueAt++]);
        if (waiting >= 1000 && std::chrono::steady_clock::now() - begun > std::chrono::milliseconds(4)) break;
    }
    if (lightQueueAt == lightQueue.size() || lightQueueAt > 4096) lightQueue.erase(lightQueue.begin(), lightQueue.begin() + std::ptrdiff_t(lightQueueAt)), lightQueueAt = 0;
    light->each([](LightEngine& e) { e.run(); });
}

void World::apply(LightTask& t) {
    const int minLight = minSection() - 1, lightSections = sectionCount() + 2;
    if (t.kind == LightTask::Forget) {
        light->each([&](LightEngine& e) {
            e.setEnabled(t.x, t.z, false);
            for (int i = 0; i < lightSections; i++) e.queue({t.x, minLight + i, t.z}, nullptr);
            for (int i = 0; i < sectionCount(); i++) e.updateSection({t.x, minSection() + i, t.z}, true);
        });
        return;
    }
    for (int layer = 0; layer < 2; layer++) {
        std::size_t next = 0;
        const auto bit = [](const std::vector<std::uint8_t>& m, int i) { return std::size_t(i >> 3) < m.size() && (m[std::size_t(i >> 3)] >> (i & 7) & 1); };
        for (int i = 0; i < lightSections; i++) {
            const bool has = bit(t.data.has[layer], i);
            if (!has && !bit(t.data.blank[layer], i)) continue;
            auto data = has ? t.data.data[layer].at(next++) : std::make_shared<Nibbles>();
            if (layer == 1) light->block.queue({t.x, minLight + i, t.z}, std::move(data));
            else if (light->hasSky) light->sky.queue({t.x, minLight + i, t.z}, std::move(data));
            if (t.kind == LightTask::Update) markAround(t.x, minLight + i, t.z);
        }
    }
    light->each([&](LightEngine& e) { e.setEnabled(t.x, t.z, true); });
    if (t.kind == LightTask::Update) return;
    const Chunk* c = chunk(t.x, t.z);
    if (!c) return;
    for (int i = 0; i < sectionCount(); i++) {
        const bool empty = c->sections[std::size_t(i)]->onlyAir();
        light->each([&](LightEngine& e) { e.updateSection({t.x, minSection() + i, t.z}, empty); });
    }
    for (int y = minSection(); y < minSection() + sectionCount(); y++)
        for (int d = 0; d < 9; d++) markDirty(t.x + d % 3 - 1, y, t.z + d / 3 - 1);
}

void World::markDirty(int sx, int sy, int sz, bool player) {
    if (sy >= minSection() && sy < minSection() + sectionCount()) dirty[SectionPos{sx, sy, sz}.node()] |= player;
}

void World::markBlock(BlockPos p, bool player) {
    for (int z = (p.z - 1) >> 4; z <= (p.z + 1) >> 4; z++)
        for (int y = (p.y - 1) >> 4; y <= (p.y + 1) >> 4; y++)
            for (int x = (p.x - 1) >> 4; x <= (p.x + 1) >> 4; x++) markDirty(x, y, z, player);
}

void World::markAround(int sx, int sy, int sz) {
    for (int i = 0; i < 27; i++) markDirty(sx + i % 3 - 1, sy + i / 3 % 3 - 1, sz + i / 9 - 1);
}

std::vector<SectionPos> World::takeDirty() {
    std::vector<SectionPos> out;
    out.reserve(dirty.size());
    consumeDirty([&](SectionPos s, bool) { out.push_back(s); });
    return out;
}

// ---- 블록 ----

int World::blockIn(const Chunk& c, int x, int y, int z) const {
    const int i = (y - dim.minY) >> 4;
    if (i < 0 || i >= int(c.sections.size())) return 0;
    const Section& s = *c.sections[std::size_t(i)];
    return s.onlyAir() ? 0 : s.blocks.get(cellIndex(x, y, z));
}

int World::block(int x, int y, int z) const {
    const Chunk* c = chunk(x >> 4, z >> 4);
    return c ? blockIn(*c, x, y, z) : 0;
}

bool World::setBlock(BlockPos p, int state, bool playerChanged) {
    Chunk* c = chunk(p.x >> 4, p.z >> 4);
    const int index = (p.y - dim.minY) >> 4;
    if (!c || index < 0 || index >= sectionCount() || state < 0 || state >= blocks.size()) return false;
    const BlockFacts& now = blocks[state];
    const bool wasEmpty = c->sections[std::size_t(index)]->onlyAir();
    if (wasEmpty && now.is(BlockFacts::Air)) return false;
    Section& s = own(*c, std::size_t(index));
    const int cell = cellIndex(p.x, p.y, p.z), oldState = s.blocks.get(cell);
    if (oldState == state) return false;
    const BlockFacts& old = blocks[oldState];
    s.blocks.set(cell, state);
    s.nonEmpty += int(!now.is(BlockFacts::Air)) - int(!old.is(BlockFacts::Air));
    s.fluids += int(now.fluid != Fluid::None) - int(old.fluid != Fluid::None);
    c->solid[std::size_t(index)] = !s.onlyAir();
    updateHeights(*c, p.x, p.y, p.z, state);
    if (wasEmpty != s.onlyAir()) light->each([&](LightEngine& e) { e.updateSection({p.x >> 4, p.y >> 4, p.z >> 4}, s.onlyAir()); });
    if (now.lightDampening != old.lightDampening || now.lightEmission != old.lightEmission || (now.flags | old.flags) & BlockFacts::UsesLightShape) {  // hasDifferentLightProperties
        updateSkySource(*c, p.x, p.y, p.z);
        light->each([&](LightEngine& e) { e.checkBlock(p); });
    }
    const BlockType &nowType = blocks.types[now.block], &oldType = blocks.types[old.block];
    const int key = entityKey(p);
    if (now.block != old.block && oldType.hasBlockEntity && std::find(nowType.keepsEntityOf.begin(), nowType.keepsEntityOf.end(), int(old.block)) == nowType.keepsEntityOf.end())
        c->entities.erase(key);
    if (nowType.blockEntity >= 0)
        if (const auto [e, fresh] = c->entities.try_emplace(key); fresh || e->second.type != nowType.blockEntity) e->second = {p, nowType.blockEntity, {}};
    if (const auto e = c->entities.find(key); e != c->entities.end() && globalTypes.count(e->second.type)) globals.insert(packed(p));
    else globals.erase(packed(p));
    // 마지막 블록을 동굴 공기로 바꾸면 구역이 "공기뿐"이 되어 다시 읽은 값이 달라지고, 바닐라는 그때 다시 그리지 않는다
    if (blockIn(*c, p.x, p.y, p.z) == state) markBlock(p, playerChanged);
    if (auto change = addons::Controls::block) change(*this, p, oldType.blockEntity, nowType.blockEntity);
    return true;
}

bool World::empty(SectionPos s) const {
    const Chunk* c = chunk(s.x, s.z);
    const int i = s.y - minSection();
    return !c || i < 0 || i >= sectionCount() || !c->solid[std::size_t(i)];
}

const BlockEntity* World::blockEntity(BlockPos p) const {
    const auto* all = blockEntities(p.x >> 4, p.z >> 4);
    if (!all) return nullptr;
    const auto e = all->find(entityKey(p));
    return e == all->end() ? nullptr : &e->second;
}

const std::map<int, BlockEntity>* World::blockEntities(int cx, int cz) const {
    const Chunk* c = chunk(cx, cz);
    return c ? &c->entities : nullptr;
}

// ---- 하늘빛이 닿는 높이, 비가 멎는 높이 ----

bool World::skyBlocked(int above, int below) const {  // ChunkSkyLightSources.isEdgeOccluded
    const BlockFacts& b = blocks[below];
    return b.lightDampening != 0 || blocks.facesOcclude(blocks[above].lightFace(kDown), b.lightFace(kUp));
}

void World::setSkySources(Chunk& c, int minY) const {
    int top = int(c.sections.size()) - 1;
    while (top >= 0 && c.sections[std::size_t(top)]->onlyAir()) top--;
    for (int i = 0; i < 256; i++) {
        int edge = minY - 1, above = 0;
        for (int s = top; s >= 0 && edge < minY; s--) {
            const Section& section = *c.sections[std::size_t(s)];
            if (section.onlyAir()) {
                above = 0;
                continue;
            }
            for (int y = 15; y >= 0; y--) {
                const int below = section.blocks.get(y << 8 | i);
                if (skyBlocked(above, below)) {
                    edge = minY + s * 16 + y + 1;
                    break;
                }
                above = below;
            }
        }
        c.skySource[std::size_t(i)] = edge;
    }
}

bool World::updateSkySource(Chunk& c, int x, int y, int z) const {
    int& edge = c.skySource[std::size_t((x & 15) + (z & 15) * 16)];
    const int old = edge;
    if (y + 1 < old) return false;
    for (int top = y + 1; top >= y; top--) {  // 바뀐 칸의 윗면과 아랫면
        const int above = blockIn(c, x, top, z), below = blockIn(c, x, top - 1, z);
        if (skyBlocked(above, below)) {
            if (top > old) return edge = top, true;
        } else if (top == old) {
            int upper = below, at = top - 1;
            for (; at - 1 >= dim.minY - 1; at--) {
                const int lower = blockIn(c, x, at - 1, z);
                if (skyBlocked(upper, lower)) return edge = at, true;
                upper = lower;
            }
            return edge = dim.minY - 1, true;
        }
    }
    return false;
}

void World::updateHeights(Chunk& c, int x, int y, int z, int state) {
    if (heightTags != registries.tagRevision) {
        heightTags = registries.tagRevision;
        heightMask.assign(blocks.types.size(), 0);
        const auto add = [&](const char* name, int flags) {
            if (const auto* tag = registries.tag("minecraft:block", name))
                for (int id : *tag) if (std::size_t(id) < heightMask.size()) heightMask[id] |= std::uint8_t(flags);
        };
        add("blocks_motion_in_heightmap", 1 << OceanFloor);
        add("blocks_motion_in_heightmap_no_leaves", 1 << NoLeaves);
    }
    const auto mask = [&](const BlockFacts& b) {
        return heightMask[b.block] | (!b.is(BlockFacts::Air) << Surface) | (b.is(BlockFacts::MotionBlocking) << Motion) |
               ((b.fluid != Fluid::None) << NoLeaves);
    };
    const int flags = mask(blocks[state]);
    for (int h = 0; h < 4; ++h) {
        auto& first = c.heights[h][(x & 15) + (z & 15) * 16];
        if (y < dim.minY + first - 1) continue;
        if (flags & (1 << h)) first = std::uint16_t(y + 1 - dim.minY);
        else if (y == dim.minY + first - 1) {
            int below = y;
            while (--below >= dim.minY && !(mask(blocks[blockIn(c, x, below, z)]) & (1 << h))) {}
            first = std::uint16_t(below + 1 - dim.minY);
        }
    }
}

int World::rainHeight(int x, int z) const { return heightAt(Motion, x, z); }

int World::heightAt(Height type, int x, int z) const {
    const Chunk* c = chunk(x >> 4, z >> 4);
    return dim.minY + (c ? c->heights[type][(x & 15) + (z & 15) * 16] : 0);
}

// ---- 바이옴 ----

#if MC >= 260400
int World::noiseBiome(int qx, int qy, int qz) const { return biome(qx * 4 + 2, qy * 4 + 2, qz * 4 + 2); }

int World::biome(int x, int y, int z) const {  // LevelReader.getBiome, ChunkAccess.getBiome
    const Chunk* c = chunk(x >> 4, z >> 4);
    if (!c) return plains;
    y = std::clamp(y, dim.minY, dim.minY + dim.height - 1);
    return c->sections[std::size_t((y - dim.minY) >> 4)]->biomes.get(cellIndex(x, y, z));
}
#else
int World::noiseBiome(int qx, int qy, int qz) const {
    const Chunk* c = chunk(qx >> 2, qz >> 2);
    if (!c) return plains;
    const int y = std::clamp(qy, dim.minY >> 2, ((dim.minY + dim.height) >> 2) - 1) - (dim.minY >> 2);
    return c->sections[std::size_t(y >> 2)]->biomes[std::size_t((qx & 3) + (qz & 3) * 4 + (y & 3) * 16)];
}

std::array<double, 3> biomeFiddle(std::int64_t zoomSeed, int qx, int qy, int qz) {
    const std::uint64_t seed = std::uint64_t(zoomSeed), at[3] = {std::uint64_t(std::int64_t(qx)), std::uint64_t(std::int64_t(qy)), std::uint64_t(std::int64_t(qz))};
    std::uint64_t r = seed;
    for (int i = 0; i < 6; i++) r = scramble(r, at[i % 3]);
    std::array<double, 3> out{};
    for (double& v : out) {
        v = (double((std::int64_t(r) >> 24) & 1023) / 1024.0 - 0.5) * 0.9;
        r = scramble(r, seed);
    }
    return out;
}

int World::biome(int x, int y, int z) const {
    const int a[3] = {x - 2, y - 2, z - 2};
    int best = 0;
    double nearest = 1e300;
    for (int i = 0; i < 8; i++) {
        const int side[3] = {i >> 2 & 1, i >> 1 & 1, i & 1};
        const auto fiddle = biomeFiddle(dim.biomeSeed, (a[0] >> 2) + side[0], (a[1] >> 2) + side[1], (a[2] >> 2) + side[2]);
        double d[3];
        for (std::size_t k = 0; k < 3; k++) {
            const double v = (a[k] & 3) / 4.0 - side[k] + fiddle[k];
            d[k] = v * v;
        }
        if (const double sum = d[2] + d[1] + d[0]; nearest > sum) nearest = sum, best = i;
    }
    return noiseBiome((a[0] >> 2) + (best >> 2 & 1), (a[1] >> 2) + (best >> 1 & 1), (a[2] >> 2) + (best & 1));
}
#endif

// ---- 읽기 ----

int World::blockLight(int x, int y, int z) const { return light ? light->block.value(x, y, z) : 0; }
int World::skyLight(int x, int y, int z) const { return light && light->hasSky ? light->sky.value(x, y, z) : 0; }
int World::skySection(SectionPos s) const { return light && light->hasSky ? light->sky.sectionType(s) : -1; }

bool World::readyToMesh(int cx, int cz) const {
    for (int d = 0; d < 9; d++) {
        const int x = cx + d % 3 - 1, z = cz + d / 3 - 1;
        if (d != 4 && (!chunk(x, z) || !light->block.enabled(x, z) || (light->hasSky && !light->sky.enabled(x, z)))) return false;
    }
    return true;
}

void World::dye(std::shared_ptr<const Dyes> next) {
    const auto old = std::exchange(dyes, std::move(next));
    const auto differs = [&](int state) {
        const BlockDye a = old ? (*old)[std::size_t(state)] : BlockDye{}, b = dyes ? (*dyes)[std::size_t(state)] : BlockDye{};
        return a.color != b.color;
    };
    std::vector<std::uint8_t> changed(std::size_t(blocks.size()));
    for (int i = 0; i < blocks.size(); i++) changed[std::size_t(i)] = (blocks[i].is(BlockFacts::HasModel) && differs(i)) || (blocks[i].fluid != Fluid::None && differs(blocks.fluidBlock(i)));
    for (const auto& c : chunks) if (c)
        for (int y = 0; y < sectionCount(); y++) {
            const Section& s = *c->sections[std::size_t(y)];
            if (s.onlyAir()) continue;
            const auto& palette = s.blocks.states();
            bool any = std::any_of(palette.begin(), palette.end(), [&](std::uint16_t state) { return changed[state] != 0; });
            for (int i = 0; palette.empty() && !any && i < 4096; i++) any = changed[std::size_t(s.blocks.get(i))] != 0;  // 종류가 아주 많은 구역은 칸을 직접 본다
            if (any) markDirty(c->x, minSection() + y, c->z);
        }
}

std::shared_ptr<const Region> World::snapshot(SectionPos at) const {
    auto out = std::make_shared<Region>();
    out->at = at;
    out->dyes = dyes;
#if MC >= 260400
    out->plains = plains;
#else
    out->biomeSeed = dim.biomeSeed;
#endif
    out->netherShade = dim.netherShade;
    const Chunk* near[9];  // [x + z*3]
    for (int i = 0; i < 9; i++) near[i] = chunk(at.x + i % 3 - 1, at.z + i / 3 - 1);
    for (int i = 0; i < 27; i++) {
        const SectionPos s{at.x + i % 3 - 1, at.y + i / 3 % 3 - 1, at.z + i / 9 - 1};
        const Chunk* c = near[i % 3 + i / 9 * 3];
        if (const int y = s.y - minSection(); c && y >= 0 && y < sectionCount() && !c->sections[std::size_t(y)]->onlyAir()) out->sections[std::size_t(i)] = c->sections[std::size_t(y)];
    }
    light->block.views(at, out->blockLight);
    if (light->hasSky) light->sky.views(at, out->skyLight);
#if MC >= 260400
    const int layer = std::clamp(at.y - minSection(), 0, sectionCount() - 1);
    for (std::size_t i = 0; i < 9; i++)
        if (const Chunk* c = near[i]) {
            out->climate[i] = c->sections[std::size_t(layer)];
            if (layer > 0) out->climate[i + 9] = c->sections[std::size_t(layer - 1)];
        }
#else
    for (int i = 0; i < 60; i++) {  // 가로 한 줄(쿼트 -3~6)을 청크마다 끊어 한꺼번에 옮긴다
        const int z = i % 10 - 3, y = std::clamp(at.y * 4 + i / 10 - 1 - (dim.minY >> 2), 0, (dim.height >> 2) - 1);
        std::uint16_t* const row = &out->biomes[std::size_t(i * 10)];
        static constexpr std::size_t kTo[] = {0, 3, 7}, kFrom[] = {1, 0, 0}, kCount[] = {3, 4, 3};
        for (std::size_t k = 0; k < 3; k++) {
            const Chunk* c = near[k + std::size_t((z >> 2) + 1) * 3];
            if (c) std::copy_n(&c->sections[std::size_t(y >> 2)]->biomes[kFrom[k] + std::size_t(z & 3) * 4 + std::size_t(y & 3) * 16], kCount[k], row + kTo[k]);
            else std::fill_n(row + kTo[k], kCount[k], std::uint16_t(plains));
        }
    }
#endif
    if (const Chunk* c = near[4]) {
        const int first = entityKey({0, at.y * 16, 0});
        for (auto e = c->entities.lower_bound(first); e != c->entities.end() && e->first < first + 4096; ++e) out->blockEntities.push_back(std::uint16_t(e->first - first));
    }
    return out;
}

}  // namespace mc
