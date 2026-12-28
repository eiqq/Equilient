#pragma once
#include "entity_render.h"
#include "hands.h"
#include "gui.h"

namespace mc {
struct Packet;
class Skins;

class Maps {
public:
    struct Assets {
        gpu::Device& device;
        Textures& textures;
        const Atlas& decorations;  // atlases.at("minecraft:map_decorations").atlas
        FontManager& fonts;
        Font& font;
        const Language& language;
        const Atlases* atlases = nullptr; // 글자 안의 그림
        Skins* skins = nullptr;
    };
    struct Icon { const char* sprite; bool onFrame; };
    static const std::array<std::uint32_t, 256> rgba; // 메모리 순서
    static const Icon icons[];
    static const int iconCount;

    // 한 접속 동안 유지한다. 차원을 바꿔도 지도 번호는 같다.
    void clear();
    bool handle(const Packet& packet); // play
    int apply(Reader body);            // MAP_ITEM_DATA 본문 → 지도 번호
    std::optional<std::pair<int, bool>> info(int id) const; // ItemTooltipContext::mapInfo
    void reload(Assets assets); // 팩이나 글꼴이 바뀔 때
    void beginFrame(Features& world) { ++frameNumber; target = &world; }
    void bind(FirstPersonHands::Callbacks& callbacks);
    void bind(EntityCallbacks& callbacks);
    // entity_render_objects.cpp에서 framedMap 호출 직전. true면 그 호출을 건너뛴다.
    static bool submitFrame(Features* out, const EntityCallbacks& cb, int id, const EntityPose& pose, int light);
    const FirstPersonHands::Map& hand(int id);
    const EntityMap& frame(int id);
    void picture(GuiGraphics& gui, const ItemStack& stack, GuiRect box, float scale);
    std::uint64_t uploads() const { return uploadCount; }

private:
    struct Label {
        Component component;
        StyledText text;
        PreparedText prepared;
        bool ready = false;
    };
    struct Marker {
        int type, x, y, rotation;
        std::unique_ptr<Label> label;
    };
    using Pixels = std::array<std::uint8_t, 128 * 128>;
    struct Sheet {
        int scale = 0;
        bool locked = false;
        Pixels pixels{};
        std::unique_ptr<Pixels> sent;
        const gpu::Texture* texture = nullptr; // Textures가 소유한다
        int left = 0, top = 0, right = 128, bottom = 128;
        std::uint64_t lastUpload = 0;
        std::string name;
        Bytes markerBytes;
        std::vector<Marker> markers;
        bool madeFrame = false, madeHand = false;
        EntityMap framed;
        FirstPersonHands::Map held;
    };
    std::unordered_map<int, Sheet> sheets;
    std::optional<Assets> assets;
    Features* target = nullptr;
    std::uint64_t frameNumber = 1, uploadCount = 0;
    Image scratch;
    struct Page { gpu::TexturePtr texture; int revision = -1; };
    std::vector<Page> pages;
    struct Framed {
        Maps* maps;
        EntityMap operator()(int id) const { return maps->frame(id); }
    };
    struct Turn { float a = 0, b = 0; };
    float guiScale = 0;
    std::array<Turn, 16> turns{};
    void prepareTurns(float scale);

    Sheet* prepare(int id);
    void decorate(Sheet& sheet, int id, bool onFrame);
    void drawLabel(Features* out, const std::string& key, const EntityPose& pose, int light, int order);
    const gpu::Texture* glyph(const TextQuad& q);
};
}  // namespace mc
