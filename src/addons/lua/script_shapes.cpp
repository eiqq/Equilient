#include "script.h"

#include "../../block_group.h"
#include "../../gizmos.h"
#include "../../model_drawer.h"
#include "../../picture_file.h"
#include "../../screen.h"

#include <cstring>
#include <future>
#include <thread>
#include <new>

namespace mc::addons::lua {

struct PictureData {
    std::string bytes;
    std::optional<Image> image;
    std::promise<void> complete;
    std::future<void> ready = complete.get_future();
    bool done(int ms = 0) const {
        return ready.wait_for(std::chrono::milliseconds(ms)) == std::future_status::ready;
    }
    void decode() {
        try { image = decodePicture(Bytes(bytes.begin(), bytes.end()), kPicture, kPicture); }
        catch (const std::exception&) {}
        complete.set_value();
    }
};
static bool encoded(std::string_view data) {
    return data.substr(0, 8) == "\x89PNG\r\n\x1a\n" || data.substr(0, 3) == "\xff\xd8\xff";
}
std::shared_ptr<PictureData> decodeReceived(const std::string& bytes) {
    if (!encoded(bytes)) return {};
    auto job = std::make_shared<PictureData>();
    job->bytes = bytes;
    job->decode();
    return job;
}

struct Thing {  // w:item 하나. 모델은 처음 그릴 때 고른다
    ItemStack stack;
    ItemRender look;
    bool ready = false;
};
struct Stacked {  // w:block 들. 새로 받은 것이 지난번과 같으면 version 이 그대로라 본체는 올려 둔 것을 또 그린다
    std::vector<GhostBlock> shown, next;
    unsigned version = 1;
};

namespace {

constexpr const char *kBrush = "equilient.w", *kImage = "equilient.picture", *kGroup = "equilient.blocks";

void methods(lua_State* l, const char* type, std::initializer_list<Entry> entries) {
    luaL_newmetatable(l, type);
    lua_createtable(l, 0, int(entries.size()));
    for (const auto& e : entries) lua_pushcfunction(l, e.call), lua_setfield(l, -2, e.name);
    lua_setfield(l, -2, "__index");
    lua_pushboolean(l, 0), lua_setfield(l, -2, "__metatable");
}

// ---- 그림 ----
int pixel(lua_State* l, int index, int high, int low = 0) {
    const auto v = luaL_checkinteger(l, index);
    if (v < low || v > high) luaL_argerror(l, index, "pixel out of range");
    return int(v);
}
Picture* keepPicture(lua_State* l, int w, int h) {
    Script& s = script(l);
    if (s.drawn >= kPictures) luaL_error(l, "client.picture: too many pictures");
    Picture* const made = newPicture(l, w, h);
    lua_pushvalue(l, -1), luaL_ref(l, LUA_REGISTRYINDEX);  // 메모리가 모자라면 여기서 그만둔다
    return s.pictures.push_back(made), s.drawn++, made;
}
int make(lua_State* l) {
    if (lua_gettop(l) != 1 || lua_type(l, 1) != LUA_TSTRING) return keepPicture(l, pixel(l, 1, kPicture, 1), pixel(l, 2, kPicture, 1)), 1;
    std::size_t size;
    const char* bytes = lua_tolstring(l, 1, &size);
    const std::string_view data(bytes, size);
    if (size > kRead || !encoded(data)) return lua_pushnil(l), 1;
    Script& s = script(l);
    if (s.drawn >= kPictures) return lua_pushnil(l), 1;
    // 웹 응답은 미리 풀어 둔다. 파일에서 읽은 큰 그림 때문에 게임이 멈추지 않게 한다.
    auto& jobs = s.decoding;
    auto job = s.received && s.received->bytes == data ? s.received : nullptr;
    if (!job) {
        auto it = std::find_if(jobs.begin(), jobs.end(), [&](const auto& j) { return j->bytes == data; });
        if (it == jobs.end()) {
            if (jobs.size() >= 4) jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [](const auto& j) { return j->done(); }), jobs.end());  // 다시 찾지 않은 것
            if (jobs.size() >= 4) return lua_pushnil(l), 1;
            auto next = std::make_shared<PictureData>();
            next->bytes.assign(data);
            std::thread([next] { next->decode(); }).detach();
            it = jobs.insert(jobs.end(), std::move(next));
        }
        if (!(*it)->done(2)) return lua_pushnil(l), 1;
        job = std::move(*it), jobs.erase(it);
    }
    if (!job->image) return lua_pushnil(l), 1;
    const auto& image = *job->image;
    auto* p = keepPicture(l, image.width, image.height);
    return std::memcpy(p->pixels(), image.rgba.data(), image.rgba.size()), 1;
}
constexpr const char* kShot = "equilient.shot";
const Image* currentShot(lua_State* l) {
    const auto id = *static_cast<std::uint64_t*>(luaL_checkudata(l, 1, kShot));
    return script(l).shotNumber == id ? script(l).shot : nullptr;
}
int copyShot(lua_State* l) {
    if (lua_gettop(l) != 1) return luaL_error(l, "shot:copy takes no arguments");
    const auto* shot = currentShot(l);
    if (!shot) return lua_pushboolean(l, 0), 1;
    Image image = *shot;
    image.flipVertically();
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
    return lua_pushboolean(l, copyPicture(image)), 1;
}
int shotPicture(lua_State* l) {
    if (lua_gettop(l) != 2) return luaL_error(l, "shot:picture expects a width");
    const auto* shot = currentShot(l);
    const int limit = integer(l, 2, 1, kPicture);
    if (!shot || script(l).drawn >= kPictures) return lua_pushnil(l), 1;
    const double scale = std::min({1., double(limit) / shot->width, double(kPicture) / shot->height});
    const int w = std::max(1, int(shot->width * scale)), h = std::max(1, int(shot->height * scale));
    auto* to = keepPicture(l, w, h)->pixels();
    for (int y = 0; y < h; ++y) {
        const int row = shot->height - 1 - y * shot->height / h;
        for (int x = 0; x < w; ++x, to += 4) {
            const auto offset = (std::size_t(row) * shot->width + x * shot->width / w) * 4;
            std::memcpy(to, shot->rgba.data() + offset, 3);
            to[3] = 255;
        }
    }
    return 1;
}
int shotBytes(lua_State* l) {  // 그림을 베껴 뒤에서 만들고, 다 되면 다음 틱에 알린다
    if (lua_gettop(l) != 3) return luaL_error(l, "shot:bytes expects options and a function");
    const auto* shot = currentShot(l);
    luaL_checktype(l, 2, LUA_TTABLE), luaL_checktype(l, 3, LUA_TFUNCTION);
    static const char* const kinds[] = {"png", "jpg", nullptr};
    int kind = 1, quality = 85, width = 16384;
    if (option(l, 2, "kind")) kind = luaL_checkoption(l, -1, nullptr, kinds), lua_pop(l, 1);
    if (option(l, 2, "quality")) quality = integer(l, -1, 1, 100), lua_pop(l, 1);
    if (option(l, 2, "width")) width = integer(l, -1, 1, 16384), lua_pop(l, 1);
    Script& s = script(l);
    if (!shot || s.encoding.size() >= 2) return lua_pushboolean(l, 0), 1;
    std::packaged_task<std::optional<std::string>()> job([image = *shot, kind, quality, width]() mutable -> std::optional<std::string> {
        try {
            image.flipVertically();
            for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
            return encodePicture(image, kind == 1, quality, width);
        } catch (const std::exception&) { return {}; }
    });
    lua_settop(l, 3);
    Script::Encoding one{job.get_future().share(), luaL_ref(l, LUA_REGISTRYINDEX)};
    try { std::thread(std::move(job)).detach(); } catch (const std::exception&) { return s.forget(one.fn), lua_pushboolean(l, 0), 1; }
    s.encoding.push_back(std::move(one));
    return lua_pushboolean(l, 1), 1;
}
Picture& need(lua_State* l) {
    auto& p = *static_cast<Picture*>(luaL_checkudata(l, 1, kImage));
    return p;
}
std::uint8_t* at(lua_State* l, Picture& p) {
    const int x = pixel(l, 2, p.width - 1), y = pixel(l, 3, p.height - 1);
    return p.pixels() + (y * p.width + x) * 4;
}
std::uint32_t swapRB(std::uint32_t v) { return (v & 0xff00ff00u) | (v & 255) << 16 | (v >> 16 & 255); }
bool put(std::uint8_t* to, std::uint32_t rgba) {
    if (!std::memcmp(to, &rgba, 4)) return false;
    return std::memcpy(to, &rgba, 4), true;
}
int set(lua_State* l) {
    auto& p = need(l);
    auto* to = at(l, p);
    p.dirty |= put(to, swapRB(tint(l, 4)));
    return 0;
}
int get(lua_State* l) {
    std::uint32_t rgba;
    std::memcpy(&rgba, at(l, need(l)), 4);
    return lua_pushinteger(l, swapRB(rgba)), 1;
}
int fill(lua_State* l) {
    auto& p = need(l);
    const int x = pixel(l, 2, p.width - 1), y = pixel(l, 3, p.height - 1);
    const int w = pixel(l, 4, p.width - x), h = pixel(l, 5, p.height - y);
    const auto rgba = swapRB(tint(l, 6));
    for (int j = 0; j < h; j++) {
        if (!(j & 63)) script(l).check(l);
        auto* to = p.pixels() + ((y + j) * p.width + x) * 4;
        for (int i = 0; i < w; i++) p.dirty |= put(to + i * 4, rgba);
    }
    return 0;
}

// ---- 블록 묶음 (client.blocks) ----
std::shared_ptr<BlockGroup>& holding(lua_State* l, int index) { return script(l).groups.at(*static_cast<int*>(luaL_checkudata(l, index, kGroup))); }  // 손잡이에는 번호만 있다. 살아 있는 동안은 sweep 이 치우지 않는다
void sweep(lua_State* l) {  // Lua 가 버린 묶음을 놓는다. __gc 는 돌지 않으니(lua_library.cpp) 약한 표에 남아 있는지로 안다
    auto& s = script(l);
    lua_rawgeti(l, LUA_REGISTRYINDEX, s.handles);
    for (auto i = s.groups.begin(); i != s.groups.end();) {
        const bool gone = lua_rawgeti(l, -1, i->first) == LUA_TNIL;
        lua_pop(l, 1), i = gone ? s.groups.erase(i) : std::next(i);
    }
    lua_pop(l, 1);
}
template <class Full> void room(lua_State* l, Full full) {  // 자리가 없으면 버린 묶음부터 치워 보고, 그래도 없으면 어느 한도인지 말한다
    if (!full()) return;
    lua_gc(l, LUA_GCCOLLECT), sweep(l);
    if (const char* why = full()) luaL_error(l, "%s", why);
}
int gather(lua_State* l) {
    Script& s = script(l);
    room(l, [&] { return s.groups.size() >= kGroups ? "too many groups of blocks, 64 at most" : nullptr; });
    static int made = 0;
    const int id = *static_cast<int*>(lua_newuserdatauv(l, sizeof(int), 0)) = ++made;
    luaL_setmetatable(l, kGroup);
    lua_rawgeti(l, LUA_REGISTRYINDEX, s.handles), lua_pushvalue(l, -2), lua_rawseti(l, -2, id), lua_pop(l, 1);
    return s.groups.emplace(id, std::make_shared<BlockGroup>()), 1;
}
int put(lua_State* l) {
    BlockGroup& g = *holding(l, 1);
    BlockPos p;
    int* const to[] = {&p.x, &p.y, &p.z};
    for (int i = 0; i < 3; i++) *to[i] = integer(l, 2 + i, -BlockGroup::kReach, BlockGroup::kReach - 1);
    luaL_checkany(l, 5);
    Script& s = script(l);
    int state = lua_isnil(l, 5) ? 0 : blockState(l, 5);
    if (const View* now = s.owner.view(); state && now && now->at.ui.game.blocks[state].is(BlockFacts::Air)) state = 0;  // 아는 글이면 월드 밖에서도 된다
    if (state && !g.get(p)) room(l, [&]() -> const char* {
        std::size_t blocks = 0, sections = 0;
        for (const auto& [id, one] : s.groups) blocks += std::size_t(one->count()), sections += std::size_t(one->sectionCount());
        return blocks >= kGrouped ? "too many blocks in groups, 1048576 at most" : sections >= kGroupSections && !g.find({p.x >> 4, p.y >> 4, p.z >> 4}) ? "the blocks in groups are too far apart, at most 4096 sections of 16 x 16 x 16 can hold any" : nullptr;
    });
    return g.set(p, state), 0;
}
int empty(lua_State* l) { return holding(l, 1)->clear(), 0; }

// ---- 세계의 도형 ----
Script& painting(lua_State* l) {
    luaL_checkudata(l, 1, kBrush);
    Script& s = script(l);
    if (!s.sketch) luaL_error(l, "w works only inside a world handler");
    return s;
}
void position(lua_State* l, int first, double* p) {
    for (int i = 0; i < 3; i++) {
        p[i] = luaL_checknumber(l, first + i);
        if (!(p[i] >= -32000000 && p[i] <= 32000000)) luaL_argerror(l, first + i, "coordinate out of range");
    }
}
float size(lua_State* l, int index, float fallback) {
    const double v = luaL_optnumber(l, index, fallback);
    if (!(v >= 0.01 && v <= 32)) luaL_argerror(l, index, "size out of range");
    return float(v);
}
int lightAt(lua_State* l, const Double3& at) {  // 그 자리의 빛. 꽉 찬 블록 속이면 둘레에서 가장 밝은 것
    const Game& game = script(l).owner.view()->at.ui.game;
    const World& w = game.world;
    const int x = mth::floor(at[0]), y = mth::floor(at[1]), z = mth::floor(at[2]);
    int block = w.blockLight(x, y, z), sky = w.skyLight(x, y, z);
    if (game.blocks[w.block(x, y, z)].is(BlockFacts::SolidRender))
        for (const auto& d : kSteps) block = std::max(block, w.blockLight(x + d[0], y + d[1], z + d[2])), sky = std::max(sky, w.skyLight(x + d[0], y + d[1], z + d[2]));
    return block << 4 | sky << 20;
}
int lightField(lua_State* l, int table, const Double3& at) {  // light = 0~15. 적지 않으면 그 자리의 빛
    const int level = int(std::lround(numberField(l, table, "light", 0, 15, -1)));
    return level < 0 ? lightAt(l, at) : level << 4 | level << 20;
}
bool options(lua_State* l, int index) {
    if (lua_isnoneornil(l, index)) return false;
    return luaL_checktype(l, index, LUA_TTABLE), true;
}
std::uint32_t shade(lua_State* l, int table) {  // color 와 alpha 를 합친 색
    std::uint32_t argb = 0xffffffff;
    if (option(l, table, "color")) {
        if (!lua_isinteger(l, -1)) luaL_error(l, "color: a colour such as 0xff8000 is expected");
        argb = tint(l, -1), lua_pop(l, 1);
    }
    return (argb & 0xffffff) | std::uint32_t(std::lround(double(argb >> 24) * numberField(l, table, "alpha", 0, 1, 1))) << 24;
}
int block(lua_State* l) {
    Script& s = painting(l);
    if (s.stack->size() >= kStacked) return luaL_error(l, "too many blocks in the world drawing");
    GhostBlock b;
    b.state = blockState(l, 2), b.top = s.through;
    position(l, 3, b.at.data());
    const Double3 middle{b.at[0] + 0.5, b.at[1] + 0.5, b.at[2] + 0.5};
    if (options(l, 6)) {
        b.color = shade(l, 6);
        b.scale = float(numberField(l, 6, "scale", 0.01, 32, 1));
        b.light = lightField(l, 6, middle);
    } else b.light = lightAt(l, middle);
    const BlockFacts& f = s.owner.view()->at.ui.game.blocks[b.state];
    if (!f.is(BlockFacts::Air) && b.color >> 24) s.stack->push_back(b);
    return 0;
}
int blocks(lua_State* l) {
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = Mark::Group, m.top = s.through, m.color = 0xffffffff, m.bottom = -BlockGroup::kReach, m.high = BlockGroup::kReach - 1;
    m.group = holding(l, 2);
    position(l, 3, m.a);
    if (options(l, 6)) {
        m.color = shade(l, 6);
        m.bottom = int(std::floor(numberField(l, 6, "bottom", -BlockGroup::kReach, BlockGroup::kReach - 1, m.bottom)));
        m.high = int(std::floor(numberField(l, 6, "top", -BlockGroup::kReach, BlockGroup::kReach - 1, m.high)));
    }
    if (m.color >> 24) s.sketch->push_back(std::move(m));
    return 0;
}
std::size_t stowed = 0;  // 이번에 세계에 놓은 아이템들의 크기 (g:item 의 retain 과 같은 한도)
int item(lua_State* l) {
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = Mark::Item, m.top = s.through, m.facing = -1, m.size = 1;
    m.thing = std::make_shared<Thing>();
    m.thing->stack = stackAt(l, 2);
    const std::size_t bytes = stackBytes(m.thing->stack);
    if (stowed + bytes > (16u << 20)) return luaL_error(l, "the items in the world drawing are too large");
    position(l, 3, m.a);
    const Double3 at{m.a[0], m.a[1], m.a[2]};
    if (options(l, 6)) {
        static const char* const kTurns[] = {"yaw", "pitch", "roll"};
        for (int i = 0; i < 3; i++) if (const double turn = numberField(l, 6, kTurns[i], -1e6, 1e6, 1e9); turn <= 1e6) m.facing = 0, m.uv[i] = float(std::fmod(turn, 360));
        m.size = float(numberField(l, 6, "scale", 0.01, 32, 1));
        m.light = lightField(l, 6, at);
    } else m.light = lightAt(l, at);
    return stowed += bytes, s.sketch->push_back(std::move(m)), 0;
}
template <Mark::Kind kind> int mark(lua_State* l) {
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = kind, m.top = s.through;
    if constexpr (kind == Mark::Text) {
        std::size_t length;
        auto value = styled(l, 2, 1024, &length);
        auto* language = s.owner.view()->at.ui.language;
        static const Language empty;
        m.text = visualOrder(flatten(value, language ? *language : empty));
        if (s.letters + length > kLetters) return luaL_error(l, "too much world text");
        position(l, 3, m.a), m.color = tint(l, 6), m.size = size(l, 7, 1);
        s.letters += length;
    } else {
        position(l, 2, m.a), position(l, 5, m.b), m.color = tint(l, 8);
        if constexpr (kind == Mark::Line) m.size = size(l, 9, 3);
        else {
            m.fill = tint(l, 9, 0);
            for (int i = 0; i < 3; i++) if (m.a[i] > m.b[i]) std::swap(m.a[i], m.b[i]);
        }
    }
    return s.sketch->push_back(std::move(m)), 0;
}
int image(lua_State* l) {
    static const char* const kSides[] = {"down", "up", "north", "south", "west", "east", nullptr};  // Direction 의 차례
    Script& s = painting(l);
    if (s.sketch->size() >= kMarks) return luaL_error(l, "too many world drawings");
    Mark m{};
    m.kind = Mark::Image, m.top = s.through, m.color = 0xffffffff;
    position(l, 3, m.a);
    m.facing = lua_isnoneornil(l, 6) ? -1 : luaL_checkoption(l, 6, nullptr, kSides);
    m.size = float(range(l, 7, 0.01, 256)), m.height = float(range(l, 8, 0.01, 256));
    for (int i = 0; i < 4; i++) m.uv[i] = lua_isnoneornil(l, 9 + i) ? float(i / 2) : float(range(l, 9 + i, -64, 64));
    m.image = drawable(l, 2);
    if (!m.image.empty()) s.sketch->push_back(std::move(m));
    return 0;
}
int through(lua_State* l) {
    luaL_checktype(l, 2, LUA_TBOOLEAN);
    return painting(l).through = lua_toboolean(l, 2) != 0, 0;
}
int smooth(lua_State* l) { return painting(l).smooth = true, 0; }

}  // namespace

void tidy(Script& s) {
    s.call([](lua_State* l) { lua_gc(l, LUA_GCSTEP, 0), sweep(l); });  // 표를 새로 만들지 않는 애드온도 버린 것을 알게 조금씩 치운다
}

Picture* newPicture(lua_State* l, int w, int h) {
    static int made = 0;  // 올릴 때의 이름에 든다
    const auto bytes = std::size_t(w * h) * 4;
    auto* p = new (lua_newuserdatauv(l, sizeof(Picture) + bytes, 0)) Picture{w, h, ++made, 0, 0, true};
    std::memset(p->pixels(), 0, bytes);
    luaL_setmetatable(l, kImage);
    return p;
}
Picture* picture(lua_State* l, int index) { return static_cast<Picture*>(luaL_testudata(l, index, kImage)); }

void Script::pollShots() {
    hear();
    for (std::size_t i = 0; i < encoding.size() && !off && !stopping && !owner.stale;) {
        if (encoding[i].data.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { i++; continue; }
        const Encoding one = encoding[i];
        encoding.erase(encoding.begin() + std::ptrdiff_t(i));
        if (!owner.joined) stopped = false;
        const auto& data = one.data.get();
        call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, one.fn), forget(one.fn);
            if (data && data->size() <= kRead) return lua_pushlstring(l, data->data(), data->size()), lua_call(l, 1, 0);
            lua_pushnil(l), lua_pushstring(l, data ? "picture too large" : "could not make the picture"), lua_call(l, 2, 0);
        });
    }
}
bool screenshot(const Image& picture) {
    bool save = true;
    for (auto* r = runningHead; r; r = r->next) if (attached(*r) && r->script->wants(Script::Screenshot)) {
        auto& s = *r->script;
        const auto since = Script::now();
        const auto& handlers = s.handlers[Script::Screenshot];
        for (std::size_t i = 0, n = handlers.size(); i < n && !s.off; ++i) {
            bool no = false;
            const bool ok = s.call([&](lua_State* l) {
                lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[i]);
                *static_cast<std::uint64_t*>(lua_newuserdatauv(l, sizeof s.shotNumber, 0)) = ++s.shotNumber;
                luaL_setmetatable(l, kShot);
                s.shot = &picture;
                struct Reset { Script& s; ~Reset() { s.shot = nullptr; } } reset{s};
                lua_call(l, 1, 1);
                no = lua_isboolean(l, -1) && !lua_toboolean(l, -1);
            }, Script::left(since));
            if (ok && no) save = false;
        }
    }
    return save;
}
void screenshotSaved(const std::string& path) {
    for (auto* r = runningHead; r; r = r->next) if (attached(*r) && r->script->wants(Script::ScreenshotSaved))
        r->script->fire(Script::ScreenshotSaved, [&](lua_State* l) { return lua_pushlstring(l, path.data(), path.size()), 1; });
}
void openShapes(lua_State* l) {
    methods(l, kShot, {{"copy", safe<copyShot>}, {"picture", safe<shotPicture>}, {"bytes", safe<shotBytes>}});
    lua_pop(l, 1);
    methods(l, kImage, {{"set", safe<set>}, {"get", safe<get>}, {"fill", safe<fill>}});
    lua_pop(l, 1);
    methods(l, kGroup, {{"set", safe<put>}, {"clear", safe<empty>}});
    lua_pop(l, 1);
    lua_newtable(l), lua_createtable(l, 0, 1), lua_pushliteral(l, "v"), lua_setfield(l, -2, "__mode"), lua_setmetatable(l, -2);
    script(l).handles = luaL_ref(l, LUA_REGISTRYINDEX);
    library(l, "client", {{"picture", safe<make>}, {"blocks", safe<gather>}});
    lua_newuserdatauv(l, 0, 0);
    methods(l, kBrush, {{"line", safe<mark<Mark::Line>>}, {"box", safe<mark<Mark::Box>>}, {"text", safe<mark<Mark::Text>>}, {"image", safe<image>}, {"block", safe<block>}, {"blocks", safe<blocks>}, {"item", safe<item>},
                        {"through", safe<through>}, {"smooth", safe<smooth>}});
    lua_setmetatable(l, -2);
    script(l).brush = luaL_ref(l, LUA_REGISTRYINDEX);
}

const std::vector<GhostBlock>& View::ghosts() const {
    static const std::vector<GhostBlock> none;
    return stacked ? stacked->shown : none;
}
unsigned View::ghostVersion() const { return stacked ? stacked->version : 0; }

const std::vector<Mark>& View::sketch(float partial) {
    Script* s = on.script.get();
    if (!stacked) stacked = std::make_shared<Stacked>();
    auto &shown = stacked->shown, &next = stacked->next;
    const auto settle = [&] { if (shown != next) shown.swap(next), ++stacked->version; };
    if (!s || !on.joined || !s->wants(Script::World)) return marks.clear(), next.clear(), settle(), marks;
    if (marked == on.ticks && !smoothWorld) return marks;
    marks.clear(), next.clear(), marked = on.ticks;
    s->sketch = &marks, s->stack = &next, s->smooth = false, s->letters = 0, s->partial = partial, stowed = 0;
    const auto& handlers = s->handlers[Script::World];
    const auto since = Script::now();
    for (std::size_t i = 0; i < handlers.size() && !s->off; i++) {
        const auto start = marks.size(), blocks = next.size(), items = stowed;
        s->through = false;
        if (!s->call([&](lua_State* l) {
            lua_rawgeti(l, LUA_REGISTRYINDEX, handlers[i]), lua_rawgeti(l, LUA_REGISTRYINDEX, s->brush), lua_call(l, 1, 0);
        }, Script::left(since))) marks.resize(start), next.resize(blocks), stowed = items;
    }
    s->sketch = nullptr, s->stack = nullptr, s->partial = 1, smoothWorld = s->smooth;
    if (s->off) marks.clear(), next.clear();
    return settle(), marks;
}

void View::world(Gizmos& shapes, ModelDrawer& drawer, float partial) {
    sketch(partial);
    if (on.script) uploads(*on.script);
    shapes.blocks(drawer, serial, ghostVersion(), ghosts());
    for (const auto& m : marks) {
        shapes.onTop = m.top;
        const Double3 a{m.a[0], m.a[1], m.a[2]};
        if (m.kind == Mark::Text) {
            auto& font = *drawer.callbacks.font;
            shapes.label(drawer, a, font.prepare(m.text, -float(font.width(m.text))/2, 0, m.color, false), m.color, m.size * 0.32f, m.top);
        }
        else if (m.kind == Mark::Image) shapes.image(drawer, a, m.facing, m.size, m.height, m.uv, m.image);
        else if (m.kind == Mark::Group) shapes.group(drawer, m.group, a, m.color, m.bottom, m.high);
        else if (m.kind == Mark::Item) {
            Thing& t = *m.thing;
            if (!std::exchange(t.ready, true) || t.look.contextual) {  // 시계와 나침반은 그 자리에서 본다
                ItemContext here = *shapes.context;
                here.owner = true, here.x = a[0], here.y = a[1], here.z = a[2];
                drawer.resolve(t.stack, m.facing < 0 ? ItemDisplayContext::Gui : ItemDisplayContext::Fixed, here, t.look);
            }
            // 방향을 적으면 그쪽을 보는 아이템 디스플레이와 같다 (Fixed 의 모델은 등을 돌리고 있다)
            const Quat turn = Quat::yxz(-kDegToRad * m.uv[0], kDegToRad * m.uv[1], -kDegToRad * m.uv[2]) * Quat::axis(0, 1, 0, kPi);
            shapes.item(drawer, a, t.stack, t.look, m.facing < 0 ? nullptr : &turn, m.size, m.light);
        }
        else if (m.kind == Mark::Line) shapes.line(a, {m.b[0], m.b[1], m.b[2]}, m.color, m.size);
        else {
            const Box box{{m.a[0], m.a[1], m.a[2]}, {m.b[0], m.b[1], m.b[2]}};
            if (m.fill) shapes.cuboid(box, m.fill, true);
            shapes.cuboid(box, m.color);
        }
    }
    shapes.onTop = false;
}

}  // namespace mc::addons::lua
