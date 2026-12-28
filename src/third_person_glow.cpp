#include "third_person.h"
#include "dressing.h"
#include <cstring>

namespace mc {
namespace {

RenderType culled(const gpu::Texture* texture) {
    static const PipelineName kOutline = "outline_cull";
    RenderType type;
    type.pipeline = kOutline;
    type.texture = texture;
    type.vertexSize = 24;
    return type;
}

void meshGlow(Features::Submit& submit, const RenderType& type, const Mat4& pose, const QuadMesh& mesh, std::uint32_t color) {
    MeshInstance& m = submit.mesh(type);
    m.mesh = &mesh;
    m.pose = pose;
    m.light = kFullBright;
    m.tints[0] = color;
}

struct GlowVertex {
    Float3 at;
    float uv[2];
    std::uint8_t color[4];
};
static_assert(sizeof(GlowVertex) == 24);

GlowVertex painted(std::uint32_t c) {
    return {{}, {}, {std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c), std::uint8_t(c >> 24)}};
}

}  // namespace

std::uint32_t ModelGlow::color(const Entity& e, const Scoreboard& board) {
    static const int kFlags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    const int* flags = e.get<int>(kFlags);
    if (!flags || !(*flags & 64)) return 0;
    const auto& type = entityType(e.type).name;
    if (e.display) {
        // TextDisplayRenderer는 발광해도 배경과 글자에 외곽선을 넘기지 않는다.
        if (type == "minecraft:text_display") return 0;
        // 색만 바뀌면 Display의 보간 상태는 갱신되지 않는다. getTeamColor처럼 지금 값을 읽는다.
        static const int kOverride = entityField("Display.DATA_GLOW_COLOR_OVERRIDE_ID");
        const int* value = e.get<int>(kOverride);
        const int c = value ? *value : e.display->glowColor;
        if (c != -1) return 0xff000000u | std::uint32_t(c);
    } else if (type != "minecraft:item" && type != "minecraft:ominous_item_spawner" &&
               type != "minecraft:item_frame" && type != "minecraft:glow_item_frame") return 0;
    if (!board.teams.empty()) {
        static thread_local std::string member(36, '-');
        std::size_t at = 0;
        for (std::size_t i = 0; i < e.uuid.size(); ++i) {
            if (i == 4 || i == 6 || i == 8 || i == 10) ++at;
            member[at++] = "0123456789abcdef"[e.uuid[i] >> 4];
            member[at++] = "0123456789abcdef"[e.uuid[i] & 15];
        }
        if (const auto* team = board.teamOf(member); team && team->color) return 0xff000000u | Scoreboard::rgb(*team->color);
    }
    return 0xffffffffu;
}

ModelGlow::ModelGlow(EntityCallbacks& callbacks, Features& features, std::uint32_t argb)
    : cb(callbacks), out(features), edge(argb), saved(std::move(callbacks.observe)) {
    cb.observe = Hook{this};
}

ModelGlow::~ModelGlow() { cb.observe = std::move(saved); }

void ModelGlow::item(const Mat4& pose, const ItemGeometry& model, const gpu::Texture* atlas, const QuadMesh& solid, const QuadMesh& clear) const {
    if (!edge || model.quads.empty()) return;
    const RenderType type = culled(atlas);
    auto& submit = out.submit(Features::Outline, Features::Item, distanceSqOf(pose));
    if (clear.faces.empty() || solid.faces.empty()) {
        meshGlow(submit, type, pose, clear.faces.empty() ? solid : clear, edge);
        return;
    }
    // 두 층이 섞인 경우만 ItemQuads.all()의 원래 차례로 되돌린다.
    Bytes& data = submit.vertices(type);
    data.resize(model.quads.size() * 4 * sizeof(GlowVertex));
    auto* to = data.data();
    auto vertex = painted(edge);
    for (const Quad& q : model.quads) {
        for (int i = 0; i < 4; ++i) {
            vertex.at = pose.point({q.pos[i][0], q.pos[i][1], q.pos[i][2]});
            vertex.uv[0] = q.uv[i][0];
            vertex.uv[1] = q.uv[i][1];
            std::memcpy(to, &vertex, sizeof vertex);
            to += sizeof vertex;
        }
    }
}

void ModelGlow::block(const RenderType& type, const MeshInstance& instance) const {
    if (!edge || !instance.mesh || instance.mesh->faces.empty()) return;
    auto& submit = out.submit(Features::Outline, Features::BlockModel, distanceSqOf(instance.pose, {0.5f, 0.5f, 0.5f}));
    meshGlow(submit, culled(type.texture), instance.pose, *instance.mesh, edge);
}

// 상자나 방패처럼 코드로 만든 모델은 아틀라스 좌표를 적용한 뒤 원래 정점에서 바로 뽑는다.
void ModelGlow::Hook::operator()(Features::Phase phase, Features::Kind kind, const RenderType& type,
                                 const std::string& texture, const Bytes& data, int order) const {
    if (scope->saved) scope->saved(phase, kind, type, texture, data, order);
    if (!scope->edge || data.empty() || phase == Features::Outline) return;
    const auto& p = type.pipeline.str();
    const bool portal = kind == Features::Custom && (p == "end_portal" || p == "end_gateway");
    if (!portal && (kind != Features::Model || p.compare(0, 7, "entity_") != 0)) return;
    const std::size_t stride = std::size_t(type.vertexSize);
    if (stride < (portal ? 12u : 24u) || data.size() % stride) return;
    const RenderType outline = portal ? culled(type.texture) : entity::outlineOf(type);
    Bytes& result = scope->out.submit(Features::Outline, kind, 0, order).vertices(outline);
    result.resize(data.size() / stride * sizeof(GlowVertex));
    auto vertex = painted(scope->edge);
    auto* to = result.data();
    for (std::size_t i = 0; i < data.size(); i += stride) {
        std::memcpy(vertex.at.data(), &data[i], 12);
        if (!portal) std::memcpy(vertex.uv, &data[i + 16], sizeof vertex.uv);
        std::memcpy(to, &vertex, sizeof vertex);
        to += sizeof vertex;
    }
}

}  // namespace mc
