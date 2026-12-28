#pragma once
// 사람 모양이 입은 갑옷을 그리는 차례. 장비와 메타데이터가 그대로인 동안 되풀이해 쓴다: 갑옷의 마디는 몸의 팔다리와 자리가 같으므로 몸의 행렬만 있으면 된다
#include "entity_render.h"

namespace mc {

struct Dressing {
    struct Draw {
        RenderType type;
        Features::Phase phase;
        int order, overlay;
        std::uint32_t color;
        bool outlined;
        std::vector<std::pair<const QuadMesh*, int>> parts;  // 면과, 그것이 매달린 몸의 마디
    };
    std::vector<Draw> draws;
    const Json* chest = nullptr;  // 가슴 장비의 모양 (equipment/*.json)
    bool ready = false, usable = true;
    // 보이는 마디까지 정해 둔 채로, 그릴 때마다 움직인 자세만 되돌린다.
    const EntityModels* source = nullptr;
    EntityModel posed{};
    std::vector<EntityPart> initial;
    int plate = -1;

    // 무엇을 보고 골랐나. 하나라도 바뀌면 다시 고른다
    int data = -1, looks = -1;
    const gpu::Texture *skin = nullptr, *cape = nullptr, *elytra = nullptr;
    bool slim = false, baby = false, invisible = false;
    bool matches(const EntityView& v) const {
        return data == v.data.revision && looks == v.looks && skin == v.skin && cape == v.cape && elytra == v.elytra && slim == v.slim && baby == v.baby && invisible == v.invisible;
    }
    void start(const EntityView& v);

    const EntityModel* body = nullptr;  // 적는 동안: 갑옷과 견줄 몸
    void add(const EntityModels& models, const EntityModel& model, const RenderType& type, Features::Phase phase, int order, int overlay, std::uint32_t color, bool outlined, const Float4* uv);
};

namespace entity {
RenderType outlineOf(const RenderType& type);  // 빛나는(glowing) 엔티티의 테두리
}

}  // namespace mc
