#pragma once
#include "gui.h"
#include "model_drawer.h"

namespace mc {
class EntityScene;
class Game;
class Maps;
struct ScreenHost;

// 팩과 함께 갈아 낀다. 화면이 모은 콜백은 GuiGpu::render가 끝날 때까지 이 객체를 쓴다.
class GuiPictures {
public:
    GuiPictures(RenderContext&, ModelDrawer&, Textures&, const EntityScene* scene = nullptr,
                Maps* maps = nullptr, const ItemModels* items = nullptr);
    GuiPictures(const EntityModels&, const BlockEntityCallbacks&);  // 장치 없이 추출할 때
    GuiPictures(const GuiPictures&) = delete;
    void picture(ScreenHost&, GuiGraphics&, const std::string& kind, GuiRect, float scale, float x, float y, float partial);
    void book(GuiGraphics&, GuiRect, float scale, float open, float flip);
    void banner(GuiGraphics&, GuiRect, const ItemStack&);
    std::optional<FontManager::Uv> bannerSprite(const std::string&) const;
    void map(GuiGraphics&, GuiRect, float scale, const ItemStack&);
    static void sign(GuiGraphics&, const std::string& wood, bool hanging, bool wall);

    // 별도 화면에서도 쓴다. view는 제출이 끝날 때까지 살아 있어야 한다.
    void entity(GuiGraphics&, GuiRect, float scale, EntityView& view, float x, float y, float turn = .025f);  // turn: 마우스를 따라 도는 정도 (26.4)
    void skin(GuiGraphics&, GuiRect, const PlayerSkin&, float rotationX = -5, float rotationY = 30);
    static void dragSkin(float& rotationX, float& rotationY, double dx, double dy);
    PlayerSkin profile(const Game&, const Uuid&) const;
    static void face(GuiGraphics&, const std::string& texture, int x, int y, int size, bool hat = true, bool flip = false,
                     std::uint32_t color = 0xffffffff);

    // 로비는 각도와 덧그림을 직접 관리한다. 다른 메뉴에서는 background가 둘 다 맡는다.
    struct Background {
        gpu::TexturePtr cube;
        gpu::BufferPtr vertices;
        gpu::PipelinePtr panorama, portal;
        const gpu::Texture *sky = nullptr, *gate = nullptr;
    };
    void panorama(GuiGraphics&, float yaw);
    void background(GuiGraphics&, float realtimeTicks, double speed);
    void portal(GuiGraphics&);
    void drawBackground(Background&, const gpu::TexturePtr& color, const gpu::TexturePtr& depth);
    float panoramaAngle() const { return panoramaYaw; }
    struct Portal {
        const char* pipeline = "end_portal";
        const char* sky = "minecraft:textures/environment/end_sky.png";
        const char* gate = "minecraft:textures/entity/end_portal/end_portal.png";
        std::array<Float3, 4> vertices{};
    };
    Portal portalQuad(int pixelWidth, int pixelHeight) const;
    static Mat4 panoramaView(float yaw);
    static Mat4 panoramaProjection(int width, int height);
    static const std::array<Float3, 24>& panoramaVertices();
    static std::optional<Image> panoramaFace(const Resources&, int layer);

    // GuiGpu::offscreen에서 반환값을 Features::draw의 view로 넘긴다.
    static Mat4 submit(const GuiGraphics::Submit&, Features&, const Mat4&);
    enum class Light { Entity, Skin, Flat };
    static const Std140& lighting(Light);
    Light lastLight() const { return selected; }

private:
    struct Actors;
    struct Objects;
    struct Skin;
    RenderContext* gfx = nullptr;
    ModelDrawer* drawer = nullptr;
    Textures* textures = nullptr;
    const EntityScene* scene = nullptr;
    Maps* maps = nullptr;
    const ItemModels* items = nullptr;
    const EntityModels& models;
    const BlockEntityCallbacks& callbacks;
    std::shared_ptr<Actors> actors;
    std::shared_ptr<Objects> objects;
    float spin = 0, panoramaYaw = 0;
    int backdropScale = 0;
    Light selected = Light::Entity;
    void light(Light);
    Actors& cast();
    void held(const ItemStack&, ItemDisplayContext, const EntityPose&, int lightCoords, int overlay);
};

}  // namespace mc
