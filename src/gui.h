#pragma once
// 창이나 장치 없이 추출할 수 있게 프레임의 수집, 정점 준비, GPU 제출을 나눈다.
#include "entity_models.h"
#include "font.h"
#include "item_models.h"
#include "textures.h"

namespace mc {

class ModelDrawer;
// 블록 엔티티 렌더러와 콜백은 이 어댑터보다 오래 살아야 한다.
struct GuiSpecialModels {
    std::function<std::vector<Float3>(const SpecialModel&)> extents;
    std::function<void(Features&, const SpecialModel&, const ItemStack&, const EntityPose&, bool)> draw;
    std::function<std::string(const Nbt& profile)> skin;  // 지금 입은 스킨의 그림
    GuiSpecialModels() = default;
    template<class Renderer, class Callbacks>
    GuiSpecialModels(Renderer& renderer, Callbacks& callbacks) {
        extents = [&renderer](const SpecialModel& model) { return renderer.getExtents(model); };
        draw = [&renderer, &callbacks](Features& out, const SpecialModel& model, const ItemStack& stack, const EntityPose& pose, bool foil) {
            renderer.special(model, stack, pose, ItemDisplayContext::Gui, kFullBright, kNoOverlay, foil, &out, callbacks);
        };
        skin = [&callbacks](const Nbt& profile) { return callbacks.skin ? callbacks.skin(profile) : std::string(); };
    }
};

struct GuiRect {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool operator==(const GuiRect& r) const { return x == r.x && y == r.y && w == r.w && h == r.h; }
};

class GuiGraphics {
public:
    using Color = std::uint32_t;
    using Submit = std::function<void(Features&, const Mat4&)>;
    GuiGraphics(int pixelWidth, int pixelHeight, int scale, const Atlas& gui, FontManager& fonts, Font& font,
                const Language& language, const ItemModels* items = nullptr);
    ~GuiGraphics();

    Font& font;
    const Language& language;
    int width() const;
    int height() const;
    int guiScale() const;
    int cursor = 0;     // 마우스의 모양 (SDL_SystemCursor: 1 글자, 7·8 끌기, 10 금지, 11 손). 가리키는 것이 그려질 때 정한다 (requestCursor)
    bool live = false;  // 프레임마다 달라지는 글자(§k)를 그렸다. 다음 프레임에 다시 만들어야 한다
    void push();
    void pop();
    void translate(float x, float y);
    void scale(float x, float y);
    void rotate(float radians);
    void opacity(float amount);  // 이제부터 그리는 것을 비치게 한다 (0~1). push 와 pop 이 되돌린다
    Mat4 pose() const;
    void enableScissor(int x0, int y0, int x1, int y1);
    void disableScissor();
    bool containsPointInScissor(int x, int y) const;
    void nextStratum();
    void up();
    void blurBeforeThisStratum();

    void fill(int x0, int y0, int x1, int y1, Color color, std::string pipeline = "gui");
    void fillGradient(int x0, int y0, int x1, int y1, Color top, Color bottom, std::string pipeline = "gui");
    void outline(int x, int y, int w, int h, Color color, const std::string& pipeline = "gui");
    void horizontalLine(int x0, int x1, int y, Color color);
    void verticalLine(int x, int y0, int y1, Color color);
    void blit(std::string texture, int x0, int y0, int x1, int y1, float u0, float u1, float v0, float v1,
              Color color = 0xffffffff, std::string pipeline = "gui_textured");
    void atlasSprite(const Sprite& s, int x, int y, int w, int h, Color color = 0xffffffff, std::string pipeline = "gui_textured");
    void sprite(const std::string& id, int x, int y, int w, int h, Color color = 0xffffffff, std::string pipeline = "gui_textured");
    void spritePart(const std::string& id, int sw, int sh, int sx, int sy, int x, int y, int w, int h,
                    Color color = 0xffffffff, std::string pipeline = "gui_textured");

    void text(const StyledText& value, int x, int y, Color color, bool shadow = true, Color background = 0);
    void text(const Component& value, int x, int y, Color color, bool shadow = true);
    void text(const std::string& value, int x, int y, Color color, bool shadow = true);
    void centeredText(const StyledText& value, int x, int y, Color color, bool shadow = true);
    void centeredText(const Component& value, int x, int y, Color color, bool shadow = true);
    void centeredText(const std::string& value, int x, int y, Color color, bool shadow = true);
    int wrappedText(const Component& value, int x, int y, int w, Color color, bool shadow = true);
    // 화면이 별도 모델을 공급할 때 쓴다. 비어 있으면 생성자에서 받은 ItemModels로 해석한다.
    std::function<void(const ItemStack&, const ItemContext&, ItemRender&)> resolveItem;
    const GuiSpecialModels* special = nullptr;
    void item(const ItemStack& stack, int x, int y, const ItemContext& ctx = {});
    void resolvedItem(const ItemRender& model, int x, int y, const ItemStack& stack = {});
    void itemDecorations(const ItemStack& stack, int x, int y, float cooldown = 0, std::optional<std::string> count = {});
    void picture(GuiRect box, float scale, Submit submit);

    struct TooltipLine {
        StyledText text;
        int width = 0, height = 10;
        std::function<void(GuiGraphics&, int, int, int, int)> image;
    };
    // gap: 앞의 몇 줄 다음을 2 띄운다 (linesBeforeExtraSpace). around: 마우스 곁이 아니라 이 위젯의 아래나 위에 (BelowOrAboveWidgetTooltipPositioner)
    void tooltip(const std::vector<TooltipLine>& lines, int x, int y, const std::string& style = {}, int gap = 0, const std::optional<GuiRect>& around = {});
    void deferTooltip(std::vector<StyledText> lines, int x, int y, std::string style = {}, int gap = 0, bool replace = false, const std::optional<GuiRect>& around = {});
    void extractDeferredElements();

    struct Element { int stratum, layer; std::string kind; GuiRect bounds; };
    std::vector<Element> elements() const;

private:
    friend class GuiRenderer;
    struct Impl;
    std::unique_ptr<Impl> impl;
    void rect(GuiRect box, Color top, Color bottom, std::string pipeline, const std::string& texture = {},
              float u0 = 0, float u1 = 0, float v0 = 0, float v1 = 0, int tw = 0, int th = 0);
};

// 아이템 아틀라스의 자리가 여러 프레임에 걸쳐 유지된다. 팩이 바뀌면 GuiGpu와 함께 다시 만든다.
class GuiRenderer {
public:
    struct Draw {
        std::string pipeline, texture;
        std::optional<GuiRect> scissor;
        std::vector<std::uint8_t> vertices;
        int quads = 0;
        bool lightmap = false;
    };
    struct Slot { int left, top; ItemRender item; bool clear; ItemStack stack; };
    struct Picture {
        std::string texture;
        int width = 0, height = 0;
        float scale = 1;
        GuiGraphics::Submit submit;
        ItemRender item;
        float offsetX = 0, offsetY = 0;
        ItemStack stack;
    };
    struct Frame {
        int scale = 1, atlasSize = 0, firstAfterBlur = 0;
        bool resetAtlas = false;
        std::vector<Draw> draws;
        std::vector<Slot> slots;
        std::vector<Slot> again;  // 같은 화면을 다음 프레임에 또 그릴 때 새로 그려야 하는 칸 (반짝이는 아이템)
        std::vector<Picture> pictures;
    };
    explicit GuiRenderer(int maxTextureSize = 16384);
    ~GuiRenderer();
    Frame prepare(const GuiGraphics& graphics);
    static std::vector<Draw> itemDraws(const ItemRender& item, const JomlMatrix& pose);

    // Java의 TextureSetup 순서는 뷰와 샘플러의 객체 해시라 실행마다 다르다.
    std::function<int(const std::string&)> textureSortKey;
    std::function<std::string(const FontDescription&)> playerTexture;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class GuiGpu {
public:
    struct Assets {
        RenderContext& gfx;
        ModelDrawer& models;
        Textures& textures;
        FontManager& fonts;
        const AtlasTexture& gui;
        const gpu::Texture& overlay;
        std::function<LoadedTexture(const std::string&)> other;  // minecraft:blocks, minecraft:items 등 아틀라스
        std::function<void()> blur;
        const GuiSpecialModels* special = nullptr;
    };
    explicit GuiGpu(Assets assets);
    ~GuiGpu();
    void render(const GuiRenderer::Frame& frame, const gpu::TexturePtr& color, const gpu::TexturePtr& depth);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace mc
