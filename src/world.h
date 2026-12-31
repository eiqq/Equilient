#pragma once
// 클라이언트가 아는 월드 하나(차원 하나): 청크, 바이옴, 빛, 블록 엔티티, 다시 그릴 구역
// 바닐라 ClientLevel + ClientChunkCache + LevelLightEngine. 한 스레드에서만 쓰고, 그리는 스레드에는 snapshot() 을 넘긴다.
#include "blocks.h"
#include "registries.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace mc {

struct BlockPos { int x = 0, y = 0, z = 0; };

class PlayerPhysics;
struct PhysicsWorld;
struct PhysicsBox;
struct PhysicsVec;
struct PistonMotion {
    int state = 0, facing = 0;  // 밀리는 블록과 피스톤이 보는 쪽
    bool extending = false, source = false;
    int age = 0;
    int direction() const { return extending ? facing : opposite(facing); }
    std::vector<PhysicsBox> shape(const Blocks&, BlockPos, int noClip) const;
    void push(const Blocks&, BlockPos, PlayerPhysics&, const PhysicsWorld&, PhysicsVec& total) const;
};

struct SectionPos {
    int x = 0, y = 0, z = 0;
    std::int64_t node() const { return std::int64_t(std::uint64_t(x & 0x3FFFFF) << 42 | std::uint64_t(z & 0x3FFFFF) << 20 | std::uint64_t(y & 0xFFFFF)); }  // 바닐라 asLong
    static SectionPos of(std::int64_t node) { return {int(node >> 42), int(std::int64_t(std::uint64_t(node) << 44) >> 44), int(std::int64_t(std::uint64_t(node) << 22) >> 42)}; }
};

constexpr int cellIndex(int x, int y, int z) { return (y & 15) << 8 | (z & 15) << 4 | (x & 15); }  // 구역 안의 칸 번호

// 한 구역의 블록 상태 4096칸. 쓰인 종류 수에 따라 칸당 0, 4, 8, 16비트
class BlockStorage {
public:
    int get(int cell) const {
        const std::size_t i = std::size_t(cell);
        switch (bits) {
            case 0: return palette[0];
            case 4: return palette[std::size_t(cells[i >> 1] >> (i & 1) * 4 & 15)];
            case 8: return palette[cells[i]];
            default: return cells[i * 2] | cells[i * 2 + 1] << 8;
        }
    }
    void set(int cell, int state);
    void read(Reader& r, int stateCount);
#if MC >= 260400
    void readBiomes(Reader& r, int count);           // 바이옴도 칸마다 온다 (Strategy.createForBiomes)
    int only() const { return bits ? -1 : palette[0]; }  // 한 가지뿐이면 그것
#endif
    const std::vector<std::uint16_t>& states() const { return palette; }  // 비었으면 칸에 상태 번호가 바로 든다
    void copy(int cell, int count, std::uint16_t* out) const {  // cell 부터 count 칸. 둘 다 짝수
        const std::uint16_t* const names = palette.data();
        const std::uint8_t* const c = cells.data();
        if (bits == 4)
            for (int i = 0; i < count; i += 2, cell += 2) out[i] = names[c[cell >> 1] & 15], out[i + 1] = names[c[cell >> 1] >> 4];
        else
            for (int i = 0; i < count; i++) out[i] = std::uint16_t(get(cell + i));
    }

private:
    int bits = 0;
    std::vector<std::uint16_t> palette{0};
    std::vector<std::uint8_t> cells;
    void grow();
};

struct Section {
    BlockStorage blocks;
#if MC >= 260400
    BlockStorage biomes;                     // 칸마다. 경계를 흔드는 셈(BiomeManager)은 서버가 다 해서 보낸다
#else
    std::array<std::uint16_t, 64> biomes{};  // 4칸 단위 [x + z*4 + y*16]
#endif
    int nonEmpty = 0, fluids = 0;            // 공기가 아닌 칸 수, 유체 칸 수. 처음 값은 서버가 준다
    bool onlyAir() const { return nonEmpty == 0; }  // 참이면 바닐라는 안의 값을 보지 않고 공기로 친다
};

struct Nibbles {  // 밝기 4096칸 (DataLayer). 자료가 비면 모두 value
    std::vector<std::uint8_t> data;
    std::uint8_t value = 0;
    int get(int cell) const { return data.empty() ? value : data[std::size_t(cell >> 1)] >> (cell & 1) * 4 & 15; }
    void set(int cell, int level);
};

struct BlockEntity {
    BlockPos pos;
    int type = 0;  // minecraft:block_entity_type 번호
    Nbt data;      // 서버가 마지막으로 준 내용. 없으면 빈 값
    int revision = next();  // 새로 생기거나 내용이 올 때마다 다른 값이 된다. 같은 자리의 상자가 바로 머리로 바뀌어도 다르다
    static int next() { static std::atomic<int> last{0}; return ++last; }
    PistonMotion piston;
};

// 한 구역을 정점으로 바꾸는 데 필요한 것 전부. 만든 뒤에는 바뀌지 않으므로 다른 스레드에서 읽어도 된다
struct Region {
    struct Light {
        std::shared_ptr<const Nibbles> data;
        std::uint8_t value = 0;  // 자료가 없을 때
        bool flat = false;       // 자료의 맨 아래 층이 구역 전체로 이어진다 (위 구역의 하늘빛이 내려온 것)
    };
    SectionPos at;
    std::array<std::shared_ptr<const Section>, 27> sections;  // [x + y*3 + z*9]. 공기뿐이거나 청크가 없으면 비어 있음
    std::array<Light, 27> blockLight, skyLight;
#if MC >= 260400
    std::array<std::shared_ptr<const Section>, 18> climate;   // 바이옴을 볼 구역 [x + z*3], 바로 아래층은 +9. 공기뿐인 구역도 든다. 청크가 없으면 비어 있고 plains 로 친다
    int plains = 0;
#else
    std::array<std::uint16_t, 600> biomes{};                  // 4칸 단위 [x+3 + (z+3)*10 + (y+1)*100]: 가운데 구역에서 가로 -3~6, 세로 -1~4
    std::int64_t biomeSeed = 0;
#endif
    bool netherShade = false;                                 // 면의 밝기를 네더 표로 (dimension_type 의 cardinal_light)
    std::shared_ptr<const Dyes> dyes;                         // 애드온이 정한 블록의 색. 거의 늘 비어 있다
    std::vector<std::uint16_t> blockEntities;                 // 가운데 구역에서 블록 엔티티가 있는 칸, 오름차순
};

#if MC < 260400
// 4칸 단위 바이옴을 블록 자리로 옮기는 흔들림 (BiomeManager)
std::array<double, 3> biomeFiddle(std::int64_t seed, int quartX, int quartY, int quartZ);
#endif

struct Dimension {
    std::string name;  // "minecraft:overworld"
    int type = -1;     // minecraft:dimension_type 번호
    int minY = 0, height = 0;
    bool skyLight = false, netherShade = false, fastLava = false;
    float ambientLight = 0;
#if MC < 260400
    std::int64_t biomeSeed = 0;
#endif
};

class LightEngine;
class LevelLight;

class World {
public:
    World(const Registries& registries, const Blocks& blocks);
    ~World();

    // 게임 단계 패킷 하나. 월드와 상관없는 것이면 거짓. login 과 respawn 도 넣어야 한다 (차원이 바뀌면 월드를 비운다)
    bool handle(int packet, Reader r);
    // 청크 패킷의 본문을 미리 푼다. 월드를 고치지 않으므로 받는 스레드가 부른다. 다음 handle 이 그 청크일 때 prepared 에 넣어 두면 끼우기만 한다
    std::shared_ptr<void> prepare(Reader r) const;
    std::shared_ptr<void> prepared;
    // 프레임마다 한 번, 패킷을 다 처리한 뒤 그리기 전에: 밀린 빛을 몇 개씩 적용하고 빛을 퍼뜨린다 (ClientLevel.update)
    void update();

    const Dimension& dimension() const { return dim; }  // login 전이면 type == -1
    int minSection() const { return dim.minY >> 4; }
    int sectionCount() const { return dim.height >> 4; }
    int effectiveDistance(int requested) const { return serverDistance > 0 && serverDistance < requested ? serverDistance : requested; }
    int chunkCapacity() const { return int(chunks.size()); }
    int loadedChunks() const { return chunkCount; }
    template<class F> void eachChunk(F visit) const {
        for (const auto& c : chunks) if (c && inRange(c->x, c->z)) visit(c->x, c->z);
    }
    int viewCenterX = 0, viewCenterZ = 0;
    std::uint32_t biomeChanges = 0;  // 청크가 오가거나 바이옴이 바뀔 때마다 커진다. 그대로면 biome 의 답도 그대로다

    int block(int x, int y, int z) const;               // 상태 번호. 없는 청크와 높이 밖은 0 (공기)
    int biome(int x, int y, int z) const;               // minecraft:worldgen/biome 번호
    int noiseBiome(int quartX, int quartY, int quartZ) const;  // 4칸 단위. 26.4 부터는 그 가운데 칸의 것 (SpatialAttributeInterpolator.sampleBiomes)
    int blockLight(int x, int y, int z) const;
    int skyLight(int x, int y, int z) const;
    int skySection(SectionPos s) const;  // 하늘빛 없음 -1, 블록과 빛 0, 빛만 1, 비었음 2
    enum Height { Surface, OceanFloor, Motion, NoLeaves };
    int heightAt(Height type, int x, int z) const;
    int rainHeight(int x, int z) const;                 // 비나 눈이 멎는 높이 (MOTION_BLOCKING 의 첫 빈 칸). 청크가 없으면 minY
    const BlockEntity* blockEntity(BlockPos pos) const;
    std::vector<BlockPos> globalBlockEntities() const;  // 구역이 안 보여도 그리는 것(신호기, 구조물 블록)의 자리 (Level.getGloballyRenderedBlockEntities)
    const std::map<int, BlockEntity>* blockEntities(int chunkX, int chunkZ) const;  // 아래부터 차례로. 청크가 없으면 nullptr
    bool loaded(int chunkX, int chunkZ) const { return chunk(chunkX, chunkZ) != nullptr; }
    const Section* section(SectionPos p) const {  // 월드를 고치기 전까지만
        const Chunk* c = chunk(p.x, p.z);
        const auto i = std::size_t(p.y - minSection());
        return c && i < c->sections.size() ? c->sections[i].get() : nullptr;
    }
    bool empty(SectionPos s) const;                     // 공기뿐이거나 없는 구역
    const std::uint8_t* solid(int chunkX, int chunkZ) const { const Chunk* c = chunk(chunkX, chunkZ); return c ? c->solid.data() : nullptr; }  // 아래 구역부터 차례로. 없는 청크면 비었다
    bool readyToMesh(int chunkX, int chunkZ) const;     // 처음 그릴 때의 조건: 둘레 청크 여덟이 빛까지 와 있다 (SectionUpdateTracker.hasAllNeighbors)

    // 블록 하나를 바꾼다 (Level.setBlock). 서버의 것도, 내가 놓거나 캔 것을 미리 보이는 것도 이리로
    bool setBlock(BlockPos pos, int state, bool playerChanged = false);
    void pistonEvent(BlockPos pos, int action, int param, bool sticky);
    void tickPistons(PlayerPhysics* player = nullptr, const PhysicsWorld* scene = nullptr);
    std::vector<PhysicsBox> pistonShape(BlockPos pos) const;

    std::vector<SectionPos> takeDirty();                // 다시 그려야 하는 구역. 부르면 비워진다. 높이 안의 것만
    template<class F> void consumeDirty(F visit) {
        for (const auto& [node, player] : dirty) visit(SectionPos::of(node), player);
        dirty.clear();
    }
    std::shared_ptr<const Region> snapshot(SectionPos section) const;
    std::shared_ptr<const Dyes> dyes;                   // 지금 지형에 바른 색 (world.tint)
    void dye(std::shared_ptr<const Dyes> next);         // 색이 달라진 블록이 든 구역만 다시 만들게 한다

    static std::int64_t packed(BlockPos p);             // 바닐라 BlockPos.asLong
    static BlockPos unpacked(std::int64_t v);

private:
    friend class LightEngine;
    struct Chunk {
        int x = 0, z = 0;
        std::vector<std::shared_ptr<Section>> sections;           // 스냅샷이 잡고 있으면 고치기 전에 베낀다
        std::vector<std::uint8_t> solid;                          // 구역마다: 공기뿐이 아니다. 시야 전체를 훑을 때 구역을 하나씩 찾아가지 않으려고 따로 둔다
        std::array<int, 256> skySource{};                         // 하늘빛이 그대로 닿는 가장 낮은 y (ChunkSkyLightSources) [x + z*16]
        std::array<std::uint16_t, 256> heights[4]{};  // minY부터 첫 빈 칸까지
        std::map<int, BlockEntity> entities;                      // [entityKey]. 한 구역의 것이 이어져 있다
    };
    struct LightData { std::vector<std::uint8_t> has[2], blank[2]; std::vector<std::shared_ptr<Nibbles>> data[2]; };  // [0] 하늘 [1] 블록
    struct Shape { int minY = 0, height = 0, biomes = 0; bool operator==(const Shape& o) const { return minY == o.minY && height == o.height && biomes == o.biomes; } };  // 청크를 푸는 데 필요한 것
    struct Decoded { Shape shape; std::unique_ptr<Chunk> chunk; bool hasHeights[4]{}; std::vector<BlockEntity> entities; LightData light; };
    struct LightTask { enum Kind { Chunk, Update, Forget } kind; int x, z; LightData data; };

    const Registries& registries;
    const Blocks& blocks;
    Dimension dim;
    int plains = 0, bedrock = 0, mobSpawner = -1, trialSpawner = -1;
    int serverDistance = 0, chunkRadius = 0, viewRange = 0;       // 캐시의 여유분은 시야에 넣지 않는다
    int middleX = 0, middleZ = 0;                                 // 가운데 청크의 나머지. 다른 청크의 자리는 여기서 더하고 뺀다
    int chunkCount = 0;
    std::vector<std::unique_ptr<Chunk>> chunks;                   // 좌표를 viewRange 로 나눈 나머지 자리에
    std::vector<LightTask> lightQueue;
    std::size_t lightQueueAt = 0;
    std::unique_ptr<LevelLight> light;
    std::unordered_map<std::int64_t, bool> dirty;  // 빛 갱신이 뒤따라도 플레이어 변경 표시는 남긴다
    std::set<int> globalTypes;
    std::unordered_set<std::int64_t> globals;  // 찾으려고 시야 안의 청크를 틱마다 훑지 않게 넣고 뺄 때 적어 둔다
    std::vector<std::pair<BlockPos, int>> pistons;  // 블록 엔티티가 교체됐는지 revision으로 확인
    int pistonType = -1, pistonNoClip = -1;

    void enter(Reader& r, bool login);
    Shape shape;                   // 받는 스레드도 본다: shapeLock 을 잡고 고친다
    mutable std::mutex shapeLock;
    Decoded decode(Reader r, const Shape& shape) const;  // 아무 스레드에서나. 바뀌지 않는 blocks 만 본다
    void place(Decoded d);
    static void readBiomes(Section& s, Reader& r, int count);
    static LightData readLight(Reader& r);
    void apply(LightTask& task);
    void setRadius(int serverRadius);
    void unload(Chunk& c);
    void forgetGlobals(const Chunk& c);
    void load(BlockEntity& e, Nbt data);
    std::size_t slot(int chunkX, int chunkZ) const;
    void findMiddle();
    bool inRange(int chunkX, int chunkZ) const;
    Chunk* chunk(int chunkX, int chunkZ) const;
    int entityKey(BlockPos p) const { return (p.y - dim.minY) * 256 + (p.z & 15) * 16 + (p.x & 15); }
    Section& own(Chunk& c, std::size_t index);
    int blockIn(const Chunk& c, int x, int y, int z) const;
    void setSkySources(Chunk& c, int minY) const;
    bool updateSkySource(Chunk& c, int x, int y, int z) const;
    bool skyBlocked(int above, int below) const;
    int heightTags = -1;
    std::vector<std::uint8_t> heightMask;
    void updateHeights(Chunk& c, int x, int y, int z, int state);
    void markDirty(int sx, int sy, int sz, bool player = false);
    void markAround(int sx, int sy, int sz);
    void markBlock(BlockPos p, bool player = false);
};

}  // namespace mc
