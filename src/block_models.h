#pragma once
// 모델 json 을 바닐라와 비트까지 같은 면으로 굽고, 블록 상태마다 어떤 모델을 쓸지 고른다
// (바닐라 ModelDiscovery, ModelBakery, FaceBakery, ItemModelGenerator, BlockStateModelLoader)
#include "atlas.h"
#include "matrix.h"
#include "quad.h"

#include <array>
#include <memory>
#include <optional>

namespace mc {

// JOML Matrix4f 와 Quaternionf. 더하는 순서와 지름길(properties)까지 같아야 비트가 맞아서 그리기용 Mat4 와 따로 둔다
struct JomlMatrix {
    enum { Perspective = 1, Affine = 2, Identity = 4, Translation = 8, Orthonormal = 16 };
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // m[열*4 + 행]
    int properties = Affine | Identity | Translation | Orthonormal;

    static float sin(float radians);
    static float cosFromSin(float sin, float radians);
    static JomlMatrix rotation(int axis, float radians);              // 0 x, 1 y, 2 z
    static JomlMatrix rotationZYX(float z, float y, float x);
    static JomlMatrix rotation(const Quat& q);
    static Quat rotationXYZ(float x, float y, float z);

    JomlMatrix& translate(float x, float y, float z);
    JomlMatrix& rotate(const Quat& q);
    JomlMatrix& scale(float x, float y, float z);
    JomlMatrix operator*(const JomlMatrix& right) const;
    JomlMatrix invertAffine() const;
    void determineProperties();
    bool isIdentity();                                                // MatrixUtil.isIdentity: 알아낸 성질을 남긴다
    Float3 position(const Float3& v) const;
    Float3 direction(const Float3& v) const;
    Mat4 mat4() const;
};

enum class ItemDisplayContext { None, ThirdPersonLeftHand, ThirdPersonRightHand, FirstPersonLeftHand, FirstPersonRightHand, Head, Gui, Ground, Fixed, OnShelf };
constexpr const char* kItemDisplayContexts[] = {"none", "thirdperson_lefthand", "thirdperson_righthand", "firstperson_lefthand", "firstperson_righthand",
                                                "head", "gui", "ground", "fixed", "on_shelf"};  // json 에 쓰는 이름

struct ItemTransform {  // 모델의 display 한 칸
    bool present = false;  // 없으면 바닐라 NO_TRANSFORM (가운데 맞추기만 한다)
    Float3 rotation{}, translation{}, scale{1, 1, 1};
    mutable std::optional<Quat> turns[2]{};  // turn 이 채운다
    const Quat& turn(bool leftHand) const;   // 손에 맞춘 회전. 처음 물을 때 한 번만 셈한다. 그리는 스레드에서만
};

struct ItemGeometry {  // 아이템으로 쓸 때의 모델
    std::vector<Quad> quads;     // 바닐라가 그리는 차례 (layerN 그림의 옆면만은 바닐라도 켤 때마다 차례가 다르다). 모두 같은 아틀라스다
    bool usesBlockLight = true;  // gui_light: side
    bool animated = false;       // 움직이는 그림이 있다
    const Sprite* particle = nullptr;
    std::array<ItemTransform, 10> display;  // [ItemDisplayContext]
};

// models/*.json 전부. 굽는 동안만 있으면 된다 (구운 것은 받은 쪽이 갖는다). 여러 스레드에서 불러도 된다
class Models {
public:
    Models(const Resources& resources, const Atlas& blocks, const Atlas& items);
    ~Models();

    // 없는 모델과 부모가 맴도는 모델은 missing. 굽다가 실패하면 예외이고, 그 모델을 쓰는 상태나 아이템은 missing 이 된다
    std::shared_ptr<const ModelPart> block(const std::string& id, int rotation, bool uvLock) const;  // rotation: x | y<<2 | z<<4 (90도 단위)
    std::shared_ptr<const ItemGeometry> item(const std::string& id) const;
    std::shared_ptr<const ItemGeometry> itemBase(const std::string& id) const;  // 면은 굽지 않고 display, particle, gui_light 만 (특별한 모델의 base)
    std::shared_ptr<const ModelPart> missingBlock() const { return missingPart; }
    std::shared_ptr<const ItemGeometry> missingItem() const { return missingGeometry; }

private:
    struct Model;
    std::map<std::string, std::unique_ptr<Model>, std::less<>> all;
    std::unique_ptr<Model> missing, generated;
    std::shared_ptr<const ModelPart> missingPart;
    std::shared_ptr<const ItemGeometry> missingGeometry;
    const Atlas &blocks, &items;

    const Model& get(const std::string& id) const;
    struct Material;
    const Sprite& sprite(const Material& material) const;
    void bake(const Model& model, int rotation, bool uvLock, std::vector<Quad> (&faces)[7]) const;
    ModelPart bakePart(const Model& model, int rotation, bool uvLock) const;
    ItemGeometry bakeItem(const Model& model, bool quads) const;
};

class BlockModels {
public:
    BlockModels(const Resources& resources, const Models& models, const std::filesystem::path& blockStatesTsv);

    // 이 상태의 모델 조각들. seed 는 바닐라 BlockState.getSeed(pos). 모르는 번호는 missing
    void parts(int stateId, std::int64_t seed, std::vector<const ModelPart*>& out) const;
    const Sprite* particle(int stateId) const;  // 부술 때 튀는 그림
    std::vector<bool> culledOnly(int states) const;  // [상태] 어느 씨앗에서도 여섯 방향에 붙은 면뿐인가 (Mesher::Options)
    int itemFrame(bool glowing, bool map) const { return firstFrame + (glowing ? 2 : 0) + (map ? 1 : 0); }  // 액자 엔티티의 모델도 blockstates 에 있다. parts 에 넘길 번호

private:
    struct Choice {  // 하나를 뽑는 목록 (WeightedVariants). weighted 가 아니면 하나뿐이고 난수를 쓰지 않는다
        std::vector<std::pair<std::shared_ptr<const ModelPart>, int>> options;
        int total = 0;
        bool weighted = false;
    };
    struct State {
        std::vector<const Choice*> choices;  // 비었고 multipart 도 아니면 missing
        bool multipart = false;
        const Sprite* particle = nullptr;
    };
    std::vector<std::unique_ptr<Choice>> choices;
    std::vector<State> states;
    std::shared_ptr<const ModelPart> missing;
    int firstFrame = 0;
};

}  // namespace mc
