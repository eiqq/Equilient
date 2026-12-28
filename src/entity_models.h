#pragma once
#include "features.h"
#include "quick_hash.h"

#include <filesystem>
#include <map>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace mc {

class NameIndex {  // 이름 -> 번호. 수십 개짜리
public:
    void emplace(std::string name, int id) {
        if (find(name) < 0) hashes.push_back(quickHash(name)), names.emplace_back(std::move(name), id);
    }
    int find(std::string_view name) const {  // 없으면 -1
        const std::uint32_t h = quickHash(name);
        for (std::size_t i = 0; i < hashes.size(); i++)
            if (hashes[i] == h && names[i].first == name) return names[i].second;
        return -1;
    }
    int at(std::string_view name) const {
        const int i = find(name);
        if (i < 0) throw std::out_of_range("모델 마디 없음 " + std::string(name));
        return i;
    }

private:
    std::vector<std::uint32_t> hashes;
    std::vector<std::pair<std::string, int>> names;
};

// PoseStack은 균일 배율을 법선에 곱하지 않는다.
struct EntityPose {
    Mat4 pose, normal;
    bool trusted = true;
    EntityPose& translate(float x, float y, float z);
    EntityPose& scale(float x, float y, float z);
    EntityPose& rotateX(float rad);
    EntityPose& rotateY(float rad);
    EntityPose& rotateZ(float rad);
    EntityPose& rotate(const Quat& q);
    EntityPose& rotateZYX(float z, float y, float x);
    Float3 point(Float3 position) const;
    Float3 transformNormal(Float3 n) const;
};

enum class Limb { Head, Body, RightArm, LeftArm, RightLeg, LeftLeg };

struct EntityPart {
    float x = 0, y = 0, z = 0, xRot = 0, yRot = 0, zRot = 0, xScale = 1, yScale = 1, zScale = 1;
    bool visible = true, skipDraw = false;
    void apply(EntityPose& pose) const;
    bool still() const { return !(x || y || z || xRot || yRot || zRot) && xScale == 1 && yScale == 1 && zScale == 1; }  // 부모와 같은 자리
    bool sameAs(const EntityPart& o) const { return x == o.x && y == o.y && z == o.z && xRot == o.xRot && yRot == o.yRot && zRot == o.zRot && xScale == o.xScale && yScale == o.yScale && zScale == o.zScale; }
};

struct EntityCube {
    Float3 min, max;
    struct Face {
        Float3 normal;
        struct Vertex { Float3 pos; float u, v; };
        Vertex vertices[4];
    };
    std::vector<Face> faces;
};

struct EntityLayer {
    struct Node {
        std::string name;
        EntityPart initial;
        int parent = -1, end = 0;
        std::vector<EntityCube> cubes;
        QuadMesh mesh;  // cubes 를 편 것. 색은 0번 칸
    };
    std::vector<Node> nodes;
    NameIndex index;
    int limbs[6] = {-1, -1, -1, -1, -1, -1};  // [Limb]
};

void faceNormals(const EntityPose& pose, std::uint32_t (&out)[6]);  // 여섯 방향의 법선을 눌러 담는다 (MeshInstance::normals)

struct EntityModel;

// 모델 하나를 세계에 놓은 것: 마디마다의 행렬. 부모에게서 움직이지 않은 마디(모자, 소매)는 부모의 것을 함께 쓴다
class ModelPlacement {
public:
    struct Spot { EntityPose pose; std::uint32_t normals[6]; };
    void place(const EntityModel& model, const EntityPose& root);
    const Spot& operator[](int node) const { return spots[std::size_t(where[std::size_t(node)])]; }

private:
    std::vector<Spot> spots;
    std::vector<int> where;  // 마디 -> spots
};

// 레이어는 공유하고 매 프레임 바뀌는 자세만 복사한다.
struct EntityModel {
    const EntityLayer* layer;
    std::vector<EntityPart> parts;
    EntityPart& operator[](std::string_view name);
    const EntityPart& operator[](std::string_view name) const;
    EntityPart* find(std::string_view name);
    EntityPart& limb(Limb l) { return parts[std::size_t(limbId(l))]; }
    const EntityPart& limb(Limb l) const { return parts[std::size_t(limbId(l))]; }
    int limbId(Limb l) const {
        const int i = layer->limbs[int(l)];
        if (i < 0) throw std::out_of_range("팔다리가 없는 모델");
        return i;
    }
    void apply(EntityPose& pose, std::string_view name) const;
    void render(std::vector<std::uint8_t>& out, const EntityPose& pose, int light, int overlay = kNoOverlay, std::uint32_t color = 0xffffffff) const;
    void submit(Features::Submit& to, const RenderType& type, const EntityPose& pose, int light, int overlay, std::uint32_t color) const;  // render 와 같은 정점을 GPU 가 펴게
    void submit(Features::Submit& to, const RenderType& type, const ModelPlacement& placed, int light, int overlay, std::uint32_t color, const class EntityModels* models = nullptr, const Float4* uv = nullptr) const;  // uv: EntityModels::inAtlas
};

class EntityModels {
public:
    static EntityModels load(const std::filesystem::path& file);
    static const EntityModels& shared(const std::filesystem::path& file);  // 팩과 상관없는 표라 한 번만 읽는다
    EntityModel bake(std::string_view layer) const;  // "player", "player#helmet"
    bool has(std::string_view layer) const;
    std::size_t size() const { return layers.size(); }
    template <class F> void each(F f) const { for (const auto& [name, layer] : layers) f(name); }
    std::uint32_t dye(int index, bool sheep = false) const { return colors[index & 15][sheep]; }
    void animate(EntityModel& model, std::string_view animation, float time, float weight = 1) const; // 초
    const QuadMesh& inAtlas(const QuadMesh& mesh, const Float4& uv) const;  // 같은 면을 아틀라스의 한 칸(u0 v0 u1 v1)에 맞춘 것. 처음 부를 때 만들어 둔다

private:
    std::map<std::string, EntityLayer, std::less<>> layers;
    struct QuickHash { std::size_t operator()(std::string_view s) const { return quickHash(s); } };
    std::unordered_map<std::string_view, const EntityLayer*, QuickHash> quick;  // layers 를 가리킨다
    std::uint32_t colors[16][2]{};
    struct Frame { float time; Float3 pre, post; bool spline; };
    struct Channel { std::string bone; int target; std::vector<Frame> frames; };
    struct Animation { float length; bool loop; std::vector<Channel> channels; };
    std::map<std::string, Animation, std::less<>> animations;
    mutable std::map<std::pair<const QuadMesh*, Float4>, QuadMesh> remapped;
};

}  // namespace mc
