#pragma once
#include "camera.h"
#include "item_models.h"
#include "options.h"
#include "screen_effects.h"
#include "view_tweaks.h"

namespace mc {

struct FirstPersonView {
    // 카메라 개체의 보간을 끝낸 값. hurtTime은 부분 틱을 빼고 deathTime은 더한다.
    bool living = true, player = true, dead = false, fluid = false, panoramic = false;
    float hurtTime = -1, hurtDuration = 10, deathTime = 0, hurtDir = 0;
    float walk = 0, bob = 0;  // walk = -(현재 거리 + (현재 거리 - 이전 거리) * 부분 틱)
    float portal = 0, nausea = 0, angle = 0, depthFar = 768;

    void bobHurt(EntityPose& pose, float tilt) const;
    void bobView(EntityPose& pose) const;
    Mat4 levelProjection(const Mat4& base, const Options& options) const; // 컬링 후, 기본 원근 투영에 한 번만
    float modifiedFov(float fov, const Options& options) const;
    Mat4 hudProjection(float aspect, const Options& options) const;
    EntityPose handPose(const Mat4& view, const Options& options) const;
};

struct FirstPersonHands {
    struct Map {
        struct Decoration {
            int x = 0, y = 0, rotation = 0;
            std::string atlas, label;
            Float4 uv{0,0,1,1};
            float labelWidth = 0;
        };
        std::string texture;
        std::vector<Decoration> decorations;
    };
    struct Callbacks : ScreenEffects::Callbacks {
        std::function<Map(int)> map;
        std::function<void(Features*, const std::string&, const EntityPose&, int, int)> mapLabel;
    };
    enum Hand { Neither = -1, Main, Off };
    enum class Swing { None, Whack, Stab };
    struct Input {
        ItemStack items[2];
        const ItemModels* models = nullptr;
        ItemModels::Properties properties[2]; // models가 없을 때
        bool busy = false, controlled = true;
        float swapScale = 1, pitch = 0, yaw = 0; // getItemSwapScale(1), 보간 전 회전
        std::uint64_t identity[2]{};  // 같은 스택을 수정하는 경우에만 유지, 모르면 0
        float portal = 0, nausea = 0;
    };
    struct Frame {
        float partialTick = 0, viewX = 0, viewY = 0, xRot = 0; // 카메라와 지도 기울기용 플레이어 회전
        bool leftHanded = false, slim = false, leftSleeve = true, rightSleeve = true;
        bool invisible = false, spin = false, scoping = false;
        Hand use = Neither;
        int remaining = 0, charge[2]{25,25}, duration[2]{-1,-1}; // 빠른 장전, 악기 등 서버 값
        float feedback = 0;
        int light = kFullBright, playerId = 0;
        const gpu::Texture* skin = nullptr;
        ItemContext context[2]; // 월드, 소유자 위치·회전, 낚시, 꾸러미 선택, 재사용 시간 등
        const ViewTweaks::Grip* grips = nullptr;  // 손마다. 애드온이 바꾼 자리 (camera.hand)
    };
    struct Slot {
        ItemStack visible;
        std::uint64_t identity = 0;
        float previous = 0, height = 0, scale = 1;
        bool ranged = false, loaded = false, spyglass = false, current = false;
    } slots[2];
    struct Attack {
        Hand hand = Neither;
        Swing type = Swing::Whack;
        int ticks = 0, duration = 6;
        float previous = 0, value = 0;
    } attack;
    float oldXBob = 0, xBob = 0, oldYBob = 0, yBob = 0, spinTime = 0, spinSpeed = 0;

    void tick(const Input& input);
    void itemUsed(Hand hand);
    bool startSwing(Hand hand, Swing type, int duration); // 신속한 채굴·채굴 피로를 반영한 틱 수
    float swingAnimation(float partial) const;
    float spinAngle(float partial) const { return spinTime + partial * spinSpeed; }
    std::array<bool, 2> selection(Hand use) const;
    static int packedLight(const World& world, const Double3& eye, bool burning);
    void submit(const Frame& frame, const EntityModels& models, Features* out, const Callbacks& cb = {}, EntityPose pose = {}) const;
};

// 월드의 안개와 조명을 유지한 채 외곽선 합성 전에 호출한다.
struct Hud3d {
    struct Callbacks : FirstPersonHands::Callbacks {
        std::function<void(Features*, const SpecialModel&, const ItemStack&, const EntityPose&, ItemDisplayContext, int, int, bool)> special;
        std::function<Mat4(float)> glint;
        std::function<void()> upload;
        // ModelDrawer, BlockEntityRenderer와 그 콜백은 HUD보다 오래 살아야 한다.
        template<class Drawer> void bindDrawer(Drawer& drawer) {
            glint = [&drawer](float scale) { return drawer.glint(scale); };
            upload = [&drawer] { drawer.upload(); };
        }
        template<class Renderer, class Cb> void bindSpecial(Renderer& renderer, const Cb& cb) {
            special = [&renderer,&cb](Features* out, const SpecialModel& model, const ItemStack& itemStack, const EntityPose& p,
                                      ItemDisplayContext display, int light, int overlay, bool foil) {
                renderer.special(model,itemStack,p,display,light,overlay,foil,out,cb);
            };
        }
        void submitItem(const ItemStack& stack, const ItemRender& item, const EntityPose& pose, int light, int overlay, Features* out) const;
    };
    struct Assets {
        const EntityModels& models;
        const ItemModels& items;
        const gpu::Texture& overlay;
        const gpu::Texture& lightmap;
        Callbacks callbacks; // texture는 아틀라스, 스킨, 지도도 찾는다
    };
    struct Frame {
        FirstPersonView view;
        FirstPersonHands::Frame player;
        ScreenEffects::Input screen;
        bool keepDepth = false; // 포스트 효과가 깊이를 읽는 경우
        bool noHands = false;   // 손만 감춘다 (FirstPerson::noHands)
    };
    int crosshairScale = 0;
    void render3dHud(RenderContext& gfx, const Assets& assets, const Options& options, const Camera& camera,
                     const gpu::Texture& color, const gpu::Texture& depth, const Frame& frame,
                     const FirstPersonHands& hands, const ScreenEffects& effects);
private:
    gpu::TexturePtr hudDepth;
    std::unique_ptr<Features> handDraws;
    gpu::BufferPtr axes;
};

}  // namespace mc
