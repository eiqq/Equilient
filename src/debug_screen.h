#pragma once
#include "version.h"
#include "widgets.h"

namespace mc {

class ModelDrawer;

class DebugScreen {
public:
#if MC >= 260400
    enum class Id {
        Crosshair, Biome, ChunkBorders, ChunkGenerationStats, ChunkLoadStatus, ChunkRenderStats, ChunkSectionOctree,
        ChunkSectionPaths, ChunkSectionStatus, ChunkSectionVisibility, ChunkSourceStats, DayCount, DetailedMemory, EntityHitboxes,
        EntityRenderStats, EntitySpawnCounts, EnvironmentAttribute, Fps, GameVersion, GpuUtilization, Heightmap, LightLevels, LightmapTexture,
        LocalDifficulty, LookingAtBlockState, LookingAtBlockTags, LookingAtEntity, LookingAtEntityTags,
        LookingAtFluidState, LookingAtFluidTags, Memory, ParticleRenderStats, PlayerPosition,
        PlayerSectionPosition, PlayerSpeed, PostEffects, SimplePerformanceImpactors, SoundCache, SoundMood,
        SystemSpecs, Tps, VisualizeBlockLightLevels, VisualizeChunksOnServer, VisualizeCollisionBoxes,
        VisualizeEntitySupportingBlocks, VisualizeEnvironmentAttribute, VisualizeHeightmap, VisualizeSkyLightLevels, VisualizeSkyLightSections,
        VisualizeSolidFaces, VisualizeWaterLevels, Count
    };
#else
    enum class Id {
        Crosshair, Biome, ChunkBorders, ChunkGenerationStats, ChunkRenderStats, ChunkSectionOctree,
        ChunkSectionPaths, ChunkSectionVisibility, ChunkSourceStats, DayCount, DetailedMemory, EntityHitboxes,
        EntityRenderStats, EntitySpawnCounts, Fps, GameVersion, GpuUtilization, Heightmap, LightLevels,
        LocalDifficulty, LookingAtBlockState, LookingAtBlockTags, LookingAtEntity, LookingAtEntityTags,
        LookingAtFluidState, LookingAtFluidTags, Memory, ParticleRenderStats, PlayerPosition,
        PlayerSectionPosition, PlayerSpeed, PostEffects, SimplePerformanceImpactors, SoundCache, SoundMood,
        SystemSpecs, Tps, VisualizeBlockLightLevels, VisualizeChunksOnServer, VisualizeCollisionBoxes,
        VisualizeEntitySupportingBlocks, VisualizeHeightmap, VisualizeSkyLightLevels, VisualizeSkyLightSections,
        VisualizeSolidFaces, VisualizeWaterLevels, Count
    };
#endif
    enum class Status { Never, InOverlay, AlwaysOn };
    enum class Profile { Default, Performance, Custom };
    enum class Chart { None, Fps, Network, Lightmap };
    struct Input {
        const Options* options = nullptr;
        const Language* language = nullptr;
        bool level = true, camera = true, connected = true, player = true, chunk = true;
        std::string version = MC_NAME, launchedVersion = MC_NAME, clientBrand = "vanilla", serverBrand = "vanilla";
        int fps = 0, fpsLimit = 260, ping = 0;
        std::string presentMode, refreshRate = "0";
        float tickRate = 20, tx = 0, rx = 0;
        bool frozen = false, stepping = false;
        double gpuUtilization = 0;
        struct Memory { std::int64_t init = 0, used = 0, committed = 0, max = 0; } heap, nonHeap; // 바이트
        std::int64_t allocationRate = 0;
        int pixelWidth = 0, pixelHeight = 0, windowWidth = 0, windowHeight = 0;
        float pixelDensity = 1;
        std::string javaVersion, cpu = "<unknown>", vendor, gpu, gpuType, backend, driver;
        bool multiDrawIndirect = false, smartCull = true;
        int renderedSections = 0, totalSections = 0, viewDistance = 12, queueSize = 0, freeBuffers = 0;
        int chunkCapacity = 0, loadedChunks = 0, entitySections = 0, tickingChunks = 0;
        int renderedEntities = 0, entities = 0, simulationDistance = 0;
        std::vector<std::pair<std::string,int>> particles;
        std::vector<std::string> postEffects;
        double x = 0, y = 0, z = 0, speed = 0;
        float yaw = 0, pitch = 0;
        std::string dimension = "minecraft:overworld", biome;
        std::optional<std::int64_t> day;
        int rawLight = 0, skyLight = 0, blockLight = 0, surfaceHeight = 0, motionHeight = 0, motionNoLeavesHeight = 0;
        struct Target {
            int x = 0, y = 0, z = 0;
            std::string id;
            std::vector<std::pair<std::string,std::string>> properties;
            std::vector<std::string> tags;
            Double3 at{};  // 엔티티의 자리 (26.4)
        } block, fluid, entity;
        std::vector<std::pair<bool, std::uint32_t>> sections;  // 26.4 의 chunk_section_status (Terrain::columns)
        float mood = 0;
        int staticSounds = 0, maxStaticSounds = 0, streams = 0, maxStreams = 0, soundBuffers = 0;
        std::int64_t soundBytes = 0;
    };
    struct Lines { std::vector<std::string> left, right; };
    explicit DebugScreen(std::string path = "debug-profile.json");
    void load();
    bool save() const;
    void loadProfile(Profile profile);
    Profile profile() const { return profile_; }
    static const std::string& name(Id id);
    Status status(Id id) const { return statuses_[int(id)]; }
    bool allowed(Id id) const;
    void setStatus(Id id, Status status);
    bool toggle(std::string_view id);
    void setReduced(bool reduced);
    bool enabled(Id id) const { return enabled(int(id)); }
    bool enabled(int index) const { return index >= 0 && index < int(Id::Count) && (mask_ & (1ULL << index)); }
    bool enabled(std::string_view id) const;
    // 늘 켜 둔 항목이 있으면 프레임마다 다시 그린다. EntitySpawnCounts 는 혼자 하기에서만 글을 내므로 세지 않는다
#if MC >= 260400
    bool visible() const { return overlay_ || (mask_ & ~(1ULL << int(Id::EntitySpawnCounts) | 1ULL << int(Id::ChunkLoadStatus))); }
#else
    bool visible() const { return overlay_ || (mask_ & ~(1ULL << int(Id::EntitySpawnCounts))); }
#endif
    std::uint64_t revision() const { return revision_; }
    bool overlay() const { return overlay_; }
    void toggleOverlay();
    void toggleChart(Chart chart);
    void toggleProfiler();
    Chart chart() const { return chart_; }
    bool profiler() const { return profiler_; }

    // HUD를 숨기고 열린 화면도 없을 때는 호출하지 않는다.
#if MC >= 260400
    void toggleLightmap();  // F3+4. 이제 차트가 아니라 켜고 끄는 항목이다
#else
    const Lines& lines(const Input& in);
#endif
    void draw(GuiGraphics& g, const Input& in);
    void beginFrame(double seconds);
    void profilerKey(int digit);
    void logFrame(std::int64_t nanos);
    void logBandwidth(std::int64_t bytesPerTick);
    void logPing(std::int64_t millis);
    void logTick(std::array<std::int64_t,4> nanos);
    void tick(ScreenHost& host);
    bool handle(const Packet&, std::int64_t millis);
    void reset();
    void resourcesChanged() {
        lastFont_ = nullptr; lastLanguage_ = nullptr;
        for (auto& m : markers_) m.text.reset();
    }
    bool hasMarkers() const { return !markers_.empty(); }
    void clearMarkers() { markers_.clear(); }
    void drawMarkers(Features&, const Camera&, ModelDrawer&, Font&, std::int64_t millis);
    std::function<void(GuiGraphics&)> behindOptions;
    std::function<void()> saveOptions;
    static constexpr const char* lightmapTexture = "minecraft:debug/lightmap";
private:
    struct Pie;
    std::shared_ptr<Pie> pie_;
    int pieNode_ = 0;
    std::int64_t frameNanos_ = -1;
    void drawPie(GuiGraphics& g, int w, int bottom);
    struct Marker {
        Int3 pos;
        std::int64_t expires;
        StyledText label;
        std::optional<PreparedText> text;
    };
    std::vector<Marker> markers_;
    std::string path_;
    Profile profile_ = Profile::Default;
    std::array<Status, int(Id::Count)> statuses_{};
    std::uint64_t mask_ = 0, present_ = 0, revision_ = 0;
    std::vector<std::pair<std::string, Status>> extra_;
    bool reduced_ = false, overlay_ = false, profiler_ = false, subscribed_ = false;
    Chart chart_ = Chart::None;
    void rebuild();
    Lines lines_;
    struct CachedLine { std::string value; StyledText text; int width = 0; };
    std::vector<CachedLine> lineCache_;
    const Font* lastFont_ = nullptr;
    const Language* lastLanguage_ = nullptr;
    std::array<int,6> lastKeys_{};
    std::array<std::string,6> keyLabels_;
    void nameKeys(const Options&, const Language*);
    std::string keyName(int i) const { return (lastKeys_[0] ? "[" + keyLabels_[0] + "+" : std::string("[")) + keyLabels_[i] + "]"; }
#if MC >= 260400
    enum class Kind { TopLeft, TopRight, Position, Impactors, Memory, Specs, Light, Block, Fluid, Entity, Rendering, Heights, Misc, Help, Count };
    struct Group {  // DebugGroupContents
        std::vector<std::pair<std::string, std::string>> facts;  // 값 안의 \1 뒤는 값(흰색), \2 뒤는 사이의 글, \3 은 초록, \4 는 빨강
        std::vector<std::string> lines;
        bool lightmap = false, sections = false;
        bool empty() const { return facts.empty() && lines.empty() && !lightmap && !sections; }
    };
    std::array<Group, int(Kind::Count)> groups_;
    std::vector<Kind> order_;  // 이번에 생긴 차례
    struct Side { std::vector<Kind> before, now; int height = 2; } sides_[2];  // DebugColumn. 지난번에 있던 쪽에 그대로 둔다
    std::uint64_t arranged_ = 0;
    std::size_t texts_ = 0;    // lineCache_ 에서 쓴 칸
    void gather(const Input&, const Language*);
    void drawGroups(GuiGraphics&, const Input&, int w, int h);
#else
    const Lines& makeLines(const Input&, const Language*);
    void drawLines(GuiGraphics&, const Input&, int);
#endif
    template<int N> struct History {
        std::array<std::array<std::int64_t,N>,240> data{};
        int first = 0, size = 0;
        void add(std::array<std::int64_t,N> sample) {
            data[(first + size) % 240] = sample;
            if (size < 240) ++size;
            else first = (first + 1) % 240;
        }
        const auto& operator[](int i) const { return data[(first + i) % 240]; }
        void clear() { first = size = 0; }
    };
    History<1> frames_, pings_, bandwidth_;
    History<4> ticks_;
    void drawCharts(GuiGraphics&, const Input&, int w, int h);
};

class DebugOptionsScreen final : public WidgetScreen {
public:
    DebugOptionsScreen(ScreenHost&, DebugScreen&);
    ~DebugOptionsScreen() override;
    void layout(int w, int h) override;
    void draw(GuiGraphics&, int, int, float) override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

struct DebugKeyResult {
    enum Action { ReloadChunks, Hitboxes, ClearChat, ChunkBorders, SaveOptions, ToggleOptions, DumpTextures,
                  ReloadPacks, Profiling, Pause, Transparency, Crash };
    bool handled = false;
    std::vector<Action> actions;
    std::vector<Component> messages;
};
struct DebugKeyInput {
    bool gameMaster = false, reduced = false, screenOpen = false, profiling = false;
    bool optionsOpen = false, interruptible = true;
    int previousMode = -1;
    std::optional<HitResult> hit;
    const Nbt* localTag = nullptr;  // Shift+I로 복사할 때 클라이언트에 있는 저장용 태그
};
class DebugKeys {
public:
    DebugKeyResult key(ScreenHost&, DebugScreen&, const KeyPress&, bool down, const DebugKeyInput&);
    DebugKeyResult tick(ScreenHost&);
    static DebugKeyResult profilingStopped(double seconds, int ticks, const std::filesystem::path& archive);
    static DebugKeyResult texturesSaved(const std::filesystem::path& dir);
    DebugKeyResult handle(ScreenHost&, const Packet&);
    void reset();
private:
    bool held = false, used = false, crashing = false, reported = false;
    std::int64_t start = -1, last = -1;
    int transaction = -1, entity = -1;
    std::string pending;
    Double3 previousPos{};
};
class GameModeSwitcherScreen final : public Screen {
public:
    explicit GameModeSwitcherScreen(ScreenHost&, int previousMode = -1, bool gameMaster = true);
    void layout(int w, int h) override;
    void draw(GuiGraphics&, int, int, float) override;
    bool key(const KeyPress&) override;
    bool keyUp(const KeyPress&) override;
    bool released(const MousePress&) override;
    bool gameMaster;
private:
    void choose();
    int initial, selected, firstX = 0, firstY = 0;
    bool started = false;
    std::array<bool,4> marked{};
    std::array<ItemStack,4> icons;
    std::array<StyledText,4> names;
    StyledText selectTip;
};

}  // namespace mc
