#include "model_drawer.h"
#include "scene_look.h"

#include "text_objects.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mc {
namespace {

constexpr gpu::SamplerInfo kNearestClamp{false, false, false, false, 1, 0};
constexpr gpu::SamplerInfo kNearestRepeat{false, false, true, true, 1, 0};
constexpr const char* kItemGlint = "minecraft:textures/misc/enchanted_glint_item.png";

// 나침반과 시계의 반짝임은 화면에 맞춰 흐른다 (SheetedDecalTextureGenerator). 1인칭과 화면에서는 무늬가 커 보이도록 행렬을 줄여서 뒤집는다
Mat4 decalInverse(Mat4 pose, ItemDisplayContext context) {
    const float k = context == ItemDisplayContext::Gui ? 0.5f : context == ItemDisplayContext::FirstPersonLeftHand || context == ItemDisplayContext::FirstPersonRightHand ? 0.75f : 1.0f;
    if (k == 1) {
        JomlMatrix m;
        std::copy_n(pose.m, 16, m.m);
        m.properties = JomlMatrix::Affine;
        return m.invertAffine().mat4();
    }
    for (float& x : pose.m) x *= k;
    const float* m = pose.m;
    const float a = m[0] * m[5] - m[1] * m[4], b = m[0] * m[6] - m[2] * m[4], d = m[1] * m[6] - m[2] * m[5];
    const float g = m[8] * m[13] - m[9] * m[12], h = m[8] * m[14] - m[10] * m[12], j = m[9] * m[14] - m[10] * m[13];
    const float i = m[8] * m[15], n = m[9] * m[15], l = m[10] * m[15], s = 1 / (a * l - b * n + d * i);
    return Mat4{{(m[5] * l - m[6] * n) * s, (-m[1] * l + m[2] * n) * s, m[15] * d * s, 0,
                 (-m[4] * l + m[6] * i) * s, (m[0] * l - m[2] * i) * s, -m[15] * b * s, 0,
                 (m[4] * n - m[5] * i) * s, (-m[0] * n + m[1] * i) * s, m[15] * a * s, 0,
                 (-m[4] * j + (m[5] * h - m[6] * g)) * s, (m[0] * j + (-m[1] * h + m[2] * g)) * s, (-m[12] * d + (m[13] * b - m[14] * a)) * s, 1}};
}

std::array<float, 2> decal(Float3 p, Direction face, float scale) {
    const float half = kPi / 2;
    const float x = face == Direction::Down ? kPi : face == Direction::Up ? 0 : half;
    const float z = face == Direction::North ? kPi : face == Direction::West ? half : face == Direction::East ? -half : 0;
    p = JomlMatrix::rotation(1, kPi).direction(p);
    p = JomlMatrix::rotation(0, -half).direction(p);
    p = JomlMatrix::rotationXYZ(x, 0, z).rotate(p);
    return {-p[0] * scale, -p[1] * scale};
}

void decalUv(std::vector<std::uint8_t>& bytes, const Float3& p, Direction face) {  // 정점 끝에 무늬 좌표를 끼워 넣는다 (44바이트 정점)
    const auto uv = decal(p, face, 0.0078125f);
    const std::size_t at = bytes.size() - 4;
    bytes.resize(at + 12);
    std::memcpy(&bytes[at + 8], &bytes[at], 4);
    std::memcpy(&bytes[at], uv.data(), 8);
}

}  // namespace

void PoseSteps::op(const Mat4& m, float x, float y, float z) {
    if (count + 3 > 12) return void(whole = false);
    const float by[] = {z, y, x};
    for (int k = 0; k < 3; k++) _mm_storeu_ps(add[count++], _mm_mul_ps(_mm_loadu_ps(m.m + (2 - k) * 4), _mm_set1_ps(by[k])));
}

void PoseSteps::apply(float (&at)[4]) const {
    __m128 t = _mm_loadu_ps(at);
    for (int i = 0; i < count; i++) t = _mm_add_ps(_mm_loadu_ps(add[i]), t);
    _mm_storeu_ps(at, t);
}

EntityPose layerPose(EntityPose p, const ItemLayer& l, bool leftHand, PoseSteps* steps) {
    JomlMatrix local;
    if (l.display && l.local) {
        const ItemTransform& t = *l.display;
        if (t.present) {
            const float side = leftHand ? -1.0f : 1.0f;
            if (steps) steps->op(p.pose, side * t.translation[0], t.translation[1], t.translation[2]);
            p.translate(side * t.translation[0], t.translation[1], t.translation[2]);
            p.rotate(t.turn(leftHand));
            p.scale(t.scale[0], t.scale[1], t.scale[2]);
        }
        if (steps) steps->op(p.pose, -0.5f, -0.5f, -0.5f);
        p.translate(-0.5f, -0.5f, -0.5f);
        local = *l.local;
    } else {
        std::copy_n(l.transform.m, 16, local.m);
        local.determineProperties();
    }
    if (local.properties & JomlMatrix::Identity) return p;
    if (steps && local.properties & JomlMatrix::Affine) steps->op(p.pose, local.m[12], local.m[13], local.m[14]);
    else if (steps) steps->whole = false;
    JomlMatrix pose;
    std::copy_n(p.pose.m, 16, pose.m);
    pose.properties = JomlMatrix::Affine;
    pose = pose * local;
    p.pose = pose.mat4();
    if (local.properties & JomlMatrix::Translation) return p;
    if (local.properties & JomlMatrix::Orthonormal) p.normal.mul(local.mat4());
    else p = poseOf(p.pose);
    return p;
}

EntityPose poseOf(const Mat4& matrix) {
    EntityPose p;
    p.pose = matrix;
    JomlMatrix pose;
    std::copy_n(matrix.m, 16, pose.m);
    pose.properties = JomlMatrix::Affine;
    p.normal = pose.invertAffine().mat4();
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < i; j++) std::swap(p.normal.m[4 * i + j], p.normal.m[4 * j + i]);
    p.trusted = false;
    return p;
}

ModelDrawer::ModelDrawer(gpu::Device& dev, Assets assets)
    : models(EntityModels::shared(assets.data / "entity_models.bin")), skins(assets.textures), blockEntities(models, assets.data), device(dev), a(std::move(assets)) {
    const auto png = a.resources.read("minecraft:textures/colormap/grass.png");
    const auto map = png ? Image::decode(png->data(), png->size()) : std::nullopt;
    if (map && map->rgba.size() >= 65536 * 4) {
        const std::uint8_t* c = &map->rgba[(127 << 8 | 127) * 4];  // 온도 0.5, 강수 1
        grass = int(std::uint32_t(c[3]) << 24 | std::uint32_t(c[0]) << 16 | std::uint32_t(c[1]) << 8 | c[2]);
    }
    callbacks.resources = &a.resources;
    callbacks.registries = &a.registries;
    callbacks.blocks = &a.blocks;
    callbacks.font = &a.font;
    callbacks.language = &a.language;
    callbacks.texture = [this](const std::string& path) -> const gpu::Texture* {
        const std::string id = fullId(path);
        const AtlasTexture* atlas = a.atlases.byTexture(id);
        return atlas ? &atlas->texture() : a.textures.get(id).texture.get();
    };
    callbacks.atlasSprite = [this](const std::string& atlas, const std::string& sprite) -> const Sprite& { return a.atlases.at(atlas).atlas.find(sprite); };
    callbacks.sprite = [this](const std::string& sprite) {
        const std::string id = fullId(sprite);
        const Sprite* s = a.atlases.at("minecraft:blocks").atlas.get(id);
        if (!s) s = &a.atlases.at("minecraft:paintings").atlas.find(id);
        return Float4{s->u0, s->v0, s->u1, s->v1};
    };
    callbacks.skin = [this](const Nbt& profile) { return skins.get(profile, {}, false).bodyId; };
    callbacks.glint = [this](float scale) { return glint(scale); };
    callbacks.block = [this](int state, const EntityPose& pose, int light, int overlay) { faces(state, pose, light, overlay); };
    callbacks.text = [this](const PreparedText& t, const EntityPose& pose, int light, TextMode mode, bool solid) { text(*target, t, pose.pose, light, mode, solid ? Features::Solid : Features::Texts); };
    callbacks.drawItem = [this](const ItemStack& stack, ItemDisplayContext where, const ItemContext& context, const EntityPose& pose, int light, int overlay) {
        ItemRender render;
        a.itemModels.resolve(stack, where, context, render);
        item(*target, stack, render, pose, light, overlay);
    };
    callbacks.itemBounds = [this](const ItemStack& stack, ItemDisplayContext where, const ItemContext& context) {
        ItemRender render;
        a.itemModels.resolve(stack, where, context, render);
        return bounds(render);
    };
}

int ModelDrawer::tint(const TintSource& t) const {
    switch (t.kind) {
        case TintSource::Grass: return grass;
        case TintSource::Foliage: return -12012264;
        case TintSource::DryFoliage: return -10732494;
        case TintSource::Water: return -1;
        default: return t.value;
    }
}

void ModelDrawer::begin(double seconds, float glintSpeed) {
    millis = std::floor(seconds * 1000 * glintSpeed * 8);
    if (++frame % 600 == 0)  // 오래 안 보인 것은 잊는다
        for (auto it = looks.begin(); it != looks.end();) it = frame - it->second.frame > 600 ? looks.erase(it) : std::next(it);
}

Mat4 ModelDrawer::glint(float scale) const {
    const float x = float(std::fmod(millis, 110000.0)) / 110000.0f, y = float(std::fmod(millis, 30000.0)) / 30000.0f;
    return Mat4().translate(-x, y, 0).rotateZ(kPi / 18).scale(scale, scale, scale);
}

void ModelDrawer::item(Features& out, const ItemStack& stack, const ItemRender& item, const EntityPose& pose, int light, int overlay) {
    struct Restore { Features& f; int value; ~Restore() { f.material = value; } } restore{out, out.material};
    if (out.scene) out.material = out.scene->material("item",0,stack.item);
    const QuadWriter writer(Mat4{});
    target = &out;
    for (const ItemLayer& l : item.layers) {
        PoseSteps steps;
        if (record) steps = record->steps;
        const EntityPose p = layerPose(pose, l, isLeftHand(item.context), record ? &steps : nullptr);
        if (l.special) {
            blockEntities.special(*l.special, stack, p, item.context, light, overlay, l.foil != FoilType::None, &out, callbacks, edge);
            continue;
        }
        if (!l.model || l.model->quads.empty()) continue;
        const bool decal = l.foil == FoilType::Special;
        const Mat4 inverse = decal ? decalInverse(p.pose, item.context) : Mat4{};
        constexpr Float3 kUnit[] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
        const auto [flat, fresh] = flatItems.try_emplace(l.model);
        if (fresh) {
            for (const Quad& q : l.model->quads) (q.layer == Layer::Translucent ? flat->second.clear : flat->second.solid).add(q);
            flat->second.texture = &a.atlases.at(l.model->quads.front().sprite->atlas).texture();
        }
        if (edge) glow(out, Features::Item, p.pose, distanceSqOf(p.pose), {&flat->second.clear, &flat->second.solid}, flat->second.texture);
        if (!decal && l.tints.size() <= std::size_t(MeshInstance::kTints)) {
            for (const bool clear : {true, false}) {
                const QuadMesh& mesh = clear ? flat->second.clear : flat->second.solid;
                if (mesh.faces.empty()) continue;
                static const PipelineName kSolid = "item_cutout", kClear = "item_translucent";
                RenderType type;
                type.pipeline = clear ? kClear : kSolid;
                type.texture = flat->second.texture;
                type.sampler = kNearestClamp;
                type.sort = clear;
                if (l.foil != FoilType::None) type.pipeline += "_glint", type.glint = a.textures.get(kItemGlint).texture.get(), type.textureMatrix = glint(8);
                MeshInstance& m = out.submit(clear ? Features::TranslucentBlocksAndItems : Features::Solid, Features::Item, clear ? distanceSqOf(p.pose) : 0).mesh(type);
                m.mesh = &mesh, m.pose = p.pose, m.light = light, m.overlay = overlay;
                faceNormals(p, m.normals);
                for (std::size_t i = 0; i < std::size_t(MeshInstance::kTints); i++) m.tints[i] = i < l.tints.size() ? l.tints[i] : 0xFFFFFFFFu;
                if (record) keep(type, m, clear ? Features::TranslucentBlocksAndItems : Features::Solid, Features::Item, clear, {}, 0, steps), record->kept.back().shiny = l.foil != FoilType::None;
            }
            continue;
        }
        // 불투명한 면과 비치는 면은 단계가 다르다 (SubmitNodeCollection.submitItem). 한 모델의 면은 모두 같은 아틀라스에 있다
        for (const bool clear : {true, false}) {
            std::vector<std::uint8_t>* bytes = nullptr;
            for (const Quad& q : l.model->quads) {
                if ((q.layer == Layer::Translucent) != clear) continue;
                if (!bytes) {
                    RenderType type;
                    type.pipeline = clear ? "item_translucent" : "item_cutout";
                    type.texture = &a.atlases.at(q.sprite->atlas).texture();
                    type.sampler = kNearestClamp;
                    type.sort = clear;
                    if (l.foil != FoilType::None) {
                        type.pipeline += decal ? "_glint_special" : "_glint";
                        type.glint = a.textures.get(kItemGlint).texture.get();
                        type.textureMatrix = glint(8);
                        if (decal) type.vertexSize = 44;
                    }
                    bytes = &out.submit(clear ? Features::TranslucentBlocksAndItems : Features::Solid, Features::Item, clear ? distanceSqOf(p.pose) : 0).vertices(type);
                    bytes->reserve(bytes->size() + l.model->quads.size() * std::size_t(4 * type.vertexSize));
                }
                const Float3 normal = p.transformNormal(kUnit[int(q.direction)]);
                const std::uint32_t color = q.tintIndex == -1 ? 0xFFFFFFFFu : l.tint(q.tintIndex);
                const int lit = lightWithEmission(light, q.lightEmission);
                for (int i = 0; i < 4; i++) {
                    const Float3 at = p.point({q.pos[i][0], q.pos[i][1], q.pos[i][2]});
                    writer.vertex(*bytes, at, color, q.uv[i][0], q.uv[i][1], overlay, lit, normal);
                    if (decal) decalUv(*bytes, inverse.point(at), q.direction);
                }
            }
        }
    }
}

Box ModelDrawer::bounds(const ItemRender& item) const {
    Box box{{1e30, 1e30, 1e30}, {-1e30, -1e30, -1e30}};
    for (const ItemLayer& l : item.layers) {
        const EntityPose p = layerPose({}, l, isLeftHand(item.context));
        auto include = [&](const Float3& v) {
            const Float3 at = p.point(v);
            for (std::size_t i = 0; i < 3; i++) box.min[i] = std::min(box.min[i], double(at[i])), box.max[i] = std::max(box.max[i], double(at[i]));
        };
        if (l.special) {
            for (const Float3& v : blockEntities.getExtents(*l.special)) include(v);
        } else if (l.model) {
            for (const Quad& q : l.model->quads)
                for (const auto& v : q.pos) include({v[0], v[1], v[2]});
        }
    }
    return box.min[0] > box.max[0] ? Box{} : box;
}

void ModelDrawer::block(Features& out, int state, const EntityPose& pose, int light, int overlay, BlockDisplayContext context) {
    target = &out;
    blockEntities.block(state, context, pose, light, overlay, &out, callbacks, edge);
}

void ModelDrawer::faces(int state, const EntityPose& pose, int light, int overlay) {
    static const BlockFacts kFrame;  // 액자의 모델은 블록이 아니다 (BlockModels::itemFrame)
    const bool hung = state >= a.blocks.size();
    const BlockFacts& f = hung ? kFrame : a.blocks[state];
    if (!hung && !f.is(BlockFacts::HasModel)) return;
    const auto [flat, fresh] = flatBlocks.try_emplace(state);
    auto& [mesh, clear] = flat->second;
    if (fresh) {
        parts.clear();
        a.blockModels.parts(state, 42, parts);
        for (const ModelPart* p : parts)
            for (const auto& face : p->faces)
                for (const Quad& q : face) mesh.add(q), clear = clear || q.layer == Layer::Translucent;
    }
    if (mesh.faces.empty()) return;
    const int own = f.is(BlockFacts::Emissive) ? kFullBright : f.lightEmission << 4;
    RenderType type;
    type.pipeline = clear ? "item_translucent" : "item_cutout";
    type.texture = &a.atlases.at("minecraft:blocks").texture();
    type.sampler = kNearestClamp;
    type.sort = clear;
    if (edge) glow(*target, Features::BlockModel, pose.pose, distanceSqOf(pose.pose, {0.5f, 0.5f, 0.5f}), {&mesh}, type.texture);
    if (hollow) return;
    MeshInstance& m = target->submit(clear ? Features::TranslucentBlocksAndItems : Features::Solid, Features::BlockModel, clear ? distanceSqOf(pose.pose, {0.5f, 0.5f, 0.5f}) : 0).mesh(type);
    m.mesh = &mesh, m.pose = pose.pose, m.overlay = overlay;
    m.light = std::max(light & 0xFFFF, own & 0xFFFF) | std::max(light >> 16, own >> 16) << 16;
    const QuadWriter writer(pose.pose);
    for (int i = 0; i < 6; i++) m.normals[i] = packNormal(writer.normal(Direction(i)));
    const auto& tints = a.blocks.tints(f.tint);
    for (std::size_t i = 0; i < std::size_t(MeshInstance::kTints); i++) m.tints[i] = i < tints.size() ? multiply(0xFFFFFFFFu, std::uint32_t(tint(tints[i]))) : 0xFFFFFFFFu;
    if (record && std::memcmp(pose.pose.m, record->pose.m, sizeof pose.pose.m) == 0) {
        const int own2 = f.is(BlockFacts::Emissive) ? kFullBright : f.lightEmission << 4;  // BlockEntityRenderer::block 이 먼저 섞은 것까지 같다
        keep(type, m, clear ? Features::TranslucentBlocksAndItems : Features::Solid, Features::BlockModel, clear, {0.5f, 0.5f, 0.5f}, own2, record->steps);
    }
}

void ModelDrawer::keep(const RenderType& type, const MeshInstance& m, Features::Phase phase, Features::Kind kind, bool far, const Float3& center, int own, const PoseSteps& steps) {
    Kept& k = record->kept.emplace_back();
    k.submit.mesh(type) = m;
    k.phase = phase, k.kind = kind, k.far = far, k.center = center, k.own = own, k.steps = steps;
}

// 자리와 빛만 새로 넣어 또 낸다. 나머지는 지난번과 똑같다
void ModelDrawer::again(Features& out, Kept& k, const Float3& origin, int light) const {
    MeshInstance& m = k.mesh();
    float at[4] = {origin[0], origin[1], origin[2], 1};
    k.steps.apply(at);
    std::copy_n(at, 4, m.pose.m + 12);
    m.light = std::max(light & 0xFFFF, k.own & 0xFFFF) | std::max(light >> 16, k.own >> 16) << 16;
    if (k.shiny) k.submit.type().textureMatrix = glint(8);
    out.again(k.phase, k.kind, k.submit, k.far ? distanceSqOf(m.pose, k.center) : 0);
}

// 검사: 다시 쓴 것과 처음부터 만든 것이 비트까지 같은가
void ModelDrawer::compare(std::vector<Kept>& kept, std::vector<Kept>& fresh) {
    bool same = kept.size() == fresh.size();
    for (std::size_t i = 0; same && i < kept.size(); i++) {
        Kept &x = kept[i], &y = fresh[i];
        const MeshInstance &p = x.mesh(), &q = y.mesh();
        same = x.phase == y.phase && x.kind == y.kind && x.submit.type() == y.submit.type() && p.mesh == q.mesh && std::memcmp(p.pose.m, q.pose.m, sizeof p.pose.m) == 0 && std::memcmp(p.normals, q.normals, sizeof p.normals) == 0 &&
               std::memcmp(p.tints, q.tints, sizeof p.tints) == 0 && p.light == q.light && p.overlay == q.overlay;
    }
    still.different += !same;
}

void ModelDrawer::glow(Features& out, Features::Kind kind, const Mat4& pose, float distance, std::initializer_list<const QuadMesh*> meshes, const gpu::Texture* texture) {
    static const PipelineName kOutline = "outline_cull", kBoth = "outline_no_cull";
    RenderType type;
    type.pipeline = hollow ? kBoth : kOutline, type.texture = texture, type.vertexSize = 24;
    auto& list = out.submit(Features::Outline, kind, distance).meshes(type);
    for (const QuadMesh* mesh : meshes) {
        if (mesh->faces.empty()) continue;
        MeshInstance& m = list.emplace_back();
        m.mesh = mesh, m.pose = pose, m.light = kFullBright, m.tints[0] = edge;
    }
}

bool ModelDrawer::translucent(int state) {
    parts.clear();
    a.blockModels.parts(state, 42, parts);
    for (const ModelPart* p : parts)
        for (const auto& face : p->faces)
            for (const Quad& q : face)
                if (q.layer == Layer::Translucent) return true;
    return false;
}

std::uint32_t ModelDrawer::hue(int state, int tint, BlockPos at) const {
    if (tint == Stamp::kBare) return 0xffffffff;
    const bool wet = tint == Stamp::kWet;
    return Stamp::rgba(std::uint32_t(moving.hue(wet ? a.blocks.fluidBlock(state) : state, wet ? 0 : tint, at)) | 0xff000000u);  // 서버가 수로 적은 바이옴의 색에는 비침이 없다
}

bool ModelDrawer::covered(int state, int neighbor, int side, bool wet) const {
    const BlockFacts &f = a.blocks[state], &o = a.blocks[neighbor];
    return wet ? o.fluid == f.fluid || a.blocks.occludesFluid(o.face[std::size_t(opposite(side))], side, f.fluidHeight) : !a.blocks.shouldRenderFace(f, o, side);
}

const ModelDrawer::Stamp& ModelDrawer::stamp(int state) {
    const auto [at, fresh] = stamps.try_emplace(state);
    Stamp& out = at->second;
    if (!fresh) return out;
    const BlockFacts& f = a.blocks[state];
    const Atlas& atlas = a.atlases.at("minecraft:blocks").atlas;
    const gpu::Texture* const blocks = &a.atlases.at("minecraft:blocks").texture();
    const auto add = [&](const gpu::Texture* texture, const gpu::SamplerInfo& sampler, bool clear) -> Stamp::Face& {
        for (auto& s : out.sheets) if (s.texture == texture && s.clear == clear) return s.faces.emplace_back();
        return out.sheets.emplace_back(Stamp::Sheet{texture, sampler, clear, {}}).faces.emplace_back();
    };
    const auto shaded = [](std::uint32_t rgba, float shade) {
        for (int bit : {0, 8, 16}) rgba = (rgba & ~(255u << bit)) | std::uint32_t(float(rgba >> bit & 255) * shade) << bit;
        return rgba;
    };
    const auto quad = [&](const Quad& q, int side) {
        Stamp::Face& to = add(blocks, {true, false, false, false, 1, 1000}, q.layer == Layer::Translucent);
        to.side = side, to.tint = q.tintIndex;
        const auto color = shaded(0xffffffff, a.blocks.dayShade[int(q.shadeDirection.value_or(q.direction))]);
        const int own = lightWithEmission(f.is(BlockFacts::Emissive) ? kFullBright : f.lightEmission << 4, q.lightEmission);
        for (int i = 0; i < 4; i++) to.at[i] = {q.pos[i][0], q.pos[i][1], q.pos[i][2], color, q.uv[i][0], q.uv[i][1], std::uint32_t(own)};
    };
    if (f.is(BlockFacts::HasModel)) {
        parts.clear();
        a.blockModels.parts(state, 42, parts);
        for (const ModelPart* p : parts)
            for (int side = 0; side < 7; side++)
                for (const Quad& q : p->faces[side]) quad(q, side < 6 ? side : -1);
    }
    if (f.fluid != Fluid::None) {  // 물과 용암은 그 높이까지 찬 네모로, 계단에 든 물도. 흐르는 모양은 이웃을 보는 지형에만 있다
        static constexpr float kCorners[6][4][3] = {{{0,0,0},{1,0,0},{1,0,1},{0,0,1}}, {{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,1,0},{1,1,0},{1,0,0},{0,0,0}},
                                                    {{1,1,1},{0,1,1},{0,0,1},{1,0,1}}, {{0,1,1},{0,1,0},{0,0,0},{0,0,1}}, {{1,1,0},{1,1,1},{1,0,1},{1,0,0}}};
        const Sprite& s = atlas.find(f.fluid == Fluid::Water ? "minecraft:block/water_still" : "minecraft:block/lava_still");
        for (int side = 0; side < 6; side++) {
            if (side != 1 && a.blocks.occludesFluid(f.face[std::size_t(side)], opposite(side), 1)) continue;  // 제 모양에 가린다 (FluidRenderer.isFaceOccludedBySelf)
            Quad q;
            q.direction = Direction(side), q.tintIndex = Stamp::kWet;
            q.layer = f.fluid == Fluid::Water ? Layer::Translucent : Layer::Solid;
            for (int i = 0; i < 4; i++) {
                for (int k = 0; k < 3; k++) q.pos[i][k] = kCorners[side][i][k] * (k == 1 ? f.fluidHeight : 1);
                q.pos[i][side < 2 ? 1 : side < 4 ? 2 : 0] += side & 1 ? -0.001f : 0.001f;  // 함께 있는 블록의 면과 겹치지 않게 지형처럼 조금 들인다
                q.uv[i][0] = i < 2 ? s.u0 : s.u1, q.uv[i][1] = i == 0 || i == 3 ? s.v0 : s.v1;
            }
            quad(q, side);
        }
    }
    // 상자, 침대, 머리처럼 코드가 그리는 것. 엔티티의 정점에서 옮겨 적고, 밝기는 법선으로 블록처럼 셈한다
    auto bare = callbacks;
    bare.block = nullptr;
    if (!scratch) scratch = std::make_unique<Features>(device);
    scratch->clear();
    blockEntities.block(state, BlockDisplayContext::Display, {}, 0, kNoOverlay, scratch.get(), bare);
    scratch->inspect([&](int, Features::Phase, Features::Kind, float, const RenderType& type, const std::vector<std::uint8_t>& bytes) {
        if (type.vertexSize != 36 || !type.texture || type.glint || type.pipeline.shape() != PipelineName::Shape::Quads) return;
        struct Vertex { float x, y, z; std::uint32_t color; float u, v; std::uint32_t overlay, light; std::int8_t n[4]; } v[4];
        static_assert(sizeof v == 4 * 36);
        for (std::size_t i = 0; i + sizeof v <= bytes.size(); i += sizeof v) {
            std::memcpy(v, &bytes[i], sizeof v);
            Stamp::Face& to = add(type.texture, type.sampler.value_or(type.texture->sampler), type.pipeline.blended());
            to.tint = Stamp::kBare;
            for (int k = 0; k < 4; k++) {
                const float x = float(v[k].n[0]) / 127, y = float(v[k].n[1]) / 127, z = float(v[k].n[2]) / 127;
                to.at[k] = {v[k].x, v[k].y, v[k].z, shaded(v[k].color, std::min(1.0f, x * x * 0.6f + y * y * (3 + y) / 4 + z * z * 0.8f)), v[k].u, v[k].v, v[k].light};
            }
        }
    });
    scratch->clear();
    return out;
}

void ModelDrawer::crack(Features& out, int state, std::int64_t seed, const Float3& origin, int stage) {
    if (!a.blocks[state].is(BlockFacts::HasModel)) return;
    parts.clear();
    a.blockModels.parts(state, seed, parts);
    bool clear = false;
    for (const ModelPart* p : parts)
        for (const auto& face : p->faces)
            for (const Quad& q : face) clear = clear || q.layer == Layer::Translucent;
    RenderType type;
    type.pipeline = "crumbling";
    type.texture = a.textures.get(std::string(clear && improved ? "minecraft:textures/block/destroy_oit_stage_" : "minecraft:textures/block/destroy_stage_") + std::to_string(stage) + ".png").texture.get();
    type.sort = true;
    type.vertexSize = 28;
    const Mat4 pose = Mat4().translate(origin[0], origin[1], origin[2]);
    const int previous = out.material;
    if (out.scene) out.material = out.scene->material("block", state);
    auto& bytes = out.submit(clear ? Features::BreakingOverlay : Features::Solid, Features::BlockModel, distanceSqOf(pose, {0.5f, 0.5f, 0.5f})).vertices(type);
    out.material = previous;
    struct Vertex { Float3 at; std::uint32_t color; std::array<float, 2> uv; int light; };
    static_assert(sizeof(Vertex) == 28);
    for (const ModelPart* p : parts)
        for (const auto& face : p->faces)
            for (const Quad& q : face)
                for (const auto& c : q.pos) {
                    const Float3 at = pose.point({c[0], c[1], c[2]});
                    const Vertex v{at, 0xFFFFFFFFu, decal({at[0] - origin[0], at[1] - origin[1], at[2] - origin[2]}, q.direction, 1), kFullBright};
                    const auto* b = reinterpret_cast<const std::uint8_t*>(&v);
                    bytes.insert(bytes.end(), b, b + sizeof v);
                }
}

namespace {

// VoxelShape.forAllEdges: 상자들을 격자에 놓고, 안과 밖이 갈리는 모서리를 이어 붙인다
std::vector<std::array<double, 6>> edges(const std::vector<Box>& boxes) {
    std::vector<double> at[3];
    for (std::size_t a = 0; a < 3; a++) {
        for (const Box& b : boxes) at[a].push_back(b.min[a]), at[a].push_back(b.max[a]);
        std::sort(at[a].begin(), at[a].end());
        at[a].erase(std::unique(at[a].begin(), at[a].end()), at[a].end());
    }
    auto full = [&](const std::array<int, 3>& cell) {
        double middle[3];
        for (std::size_t a = 0; a < 3; a++) {
            if (cell[a] < 0 || cell[a] + 1 >= int(at[a].size())) return false;
            middle[a] = (at[a][std::size_t(cell[a])] + at[a][std::size_t(cell[a]) + 1]) / 2;
        }
        return std::any_of(boxes.begin(), boxes.end(), [&](const Box& b) { return middle[0] > b.min[0] && middle[0] < b.max[0] && middle[1] > b.min[1] && middle[1] < b.max[1] && middle[2] > b.min[2] && middle[2] < b.max[2]; });
    };
    std::vector<std::array<double, 6>> out;
    for (std::size_t axis = 0; axis < 3; axis++) {
        const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
        for (int i = 0; i < int(at[u].size()); i++)
            for (int j = 0; j < int(at[v].size()); j++) {
                int start = -1;
                for (int k = 0; k < int(at[axis].size()); k++) {
                    int count = 0, odd = 0;
                    for (int m = 0; m < 4; m++) {
                        std::array<int, 3> cell{};
                        cell[axis] = k, cell[u] = i + (m & 1) - 1, cell[v] = j + (m >> 1) - 1;
                        if (full(cell)) count++, odd ^= (m & 1) ^ (m >> 1);
                    }
                    const bool edge = count == 1 || count == 3 || (count == 2 && odd == 0);
                    if (edge && start < 0) start = k;
                    if (edge || start < 0) continue;
                    std::array<double, 6> line{};
                    line[axis] = at[axis][std::size_t(start)], line[axis + 3] = at[axis][std::size_t(k)];
                    line[u] = line[u + 3] = at[u][std::size_t(i)], line[v] = line[v + 3] = at[v][std::size_t(j)];
                    out.push_back(line);
                    start = -1;
                }
            }
    }
    return out;
}

}  // namespace

void ModelDrawer::outline(Features& out, const Float3& origin, const std::vector<Box>& shape, std::uint32_t argb, float width, bool afterTerrain) {
    RenderType type;
    type.pipeline = "lines_translucent";
    type.vertexSize = 24;
    auto& bytes = out.submit(afterTerrain ? Features::AfterTerrain : Features::ShapeOutlines, Features::ShapeOutline).vertices(type);
    struct Vertex { Float3 at; std::uint8_t color[4]; std::int8_t normal[4]; float width; };
    static_assert(sizeof(Vertex) == 24);
    for (const auto& e : edges(shape)) {
        Vertex v{{}, {std::uint8_t(argb >> 16), std::uint8_t(argb >> 8), std::uint8_t(argb), std::uint8_t(argb >> 24)}, {std::int8_t(e[3] != e[0] ? 127 : 0), std::int8_t(e[4] != e[1] ? 127 : 0), std::int8_t(e[5] != e[2] ? 127 : 0), 0}, width};
        for (int i = 0; i < 4; i++) {  // LINES 는 끝점마다 정점을 둘씩 둔다
            const std::size_t from = i < 2 ? 0 : 3;
            v.at = {origin[0] + float(e[from]), origin[1] + float(e[from + 1]), origin[2] + float(e[from + 2])};
            const auto* b = reinterpret_cast<const std::uint8_t*>(&v);
            bytes.insert(bytes.end(), b, b + sizeof v);
        }
    }
}

RenderType ModelDrawer::textType(int page, bool colored, TextMode mode) {
    while (pages.size() <= std::size_t(page)) {
        const GlyphPage& g = *a.fonts.pages()[pages.size()];
        pages.push_back({device.createTexture(g.colored ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM, GlyphPage::kSize, GlyphPage::kSize, 0), -1});
    }
    static const auto names = [] {
        std::array<std::array<PipelineName, 2>, 4> out;
        for (int m = 0; m < 4; m++) for (int c = 0; c < 2; c++) out[std::size_t(m)][std::size_t(c)] = textPipeline(TextMode(m), c);
        return out;
    }();
    RenderType type;
    type.pipeline = names[std::size_t(mode)][colored];
    type.texture = pages[std::size_t(page)].texture.get();
    type.sampler = kNearestRepeat;
    type.vertexSize = mode == TextMode::SeeThrough || mode == TextMode::Gui ? 24 : 28;
    type.sort = mode == TextMode::PolygonOffset || (mode == TextMode::SeeThrough && !colored);
    return type;
}

void ModelDrawer::text(Features& out, const PreparedText& text, const Mat4& pose, int light, TextMode mode, Features::Phase phase) {
    if (text.quads.empty()) return;
    Features::Submit& submit = out.submit(phase, Features::Text, distanceSqOf(pose));
    TextObjects objects(a.atlases, skins);  // 글자 사이의 아틀라스 그림과 플레이어 얼굴
    std::vector<std::uint8_t>* to = nullptr;  // 같은 그림의 글자가 이어지는 동안 그대로 쓴다
    const TextQuad* last = nullptr;
    const bool moves = TextQuad::onlyMoves(pose);
    for (const TextQuad& q : text.quads) {
        if (q.page < 0) {
            objects.write(submit, q, pose, light, mode);
            to = nullptr;
            continue;
        }
        if (!to || q.page != last->page || q.colored != last->colored) to = &submit.vertices(textType(q.page, q.colored, mode));
        last = &q;
        q.write(*to, pose, light, mode, moves);
    }
}

void ModelDrawer::image(Features& out, const std::string& id, const std::array<Float3, 4>& corners, const float (&uv)[4], Features::Phase phase) {
    const LoadedTexture& t = a.textures.get(id);
    RenderType type;
    type.pipeline = "text", type.texture = t.texture.get(), type.sampler = t.sampler, type.vertexSize = 28;
    struct Vertex { Float3 at; float u, v; int light; std::uint32_t color; } four[4];
    static_assert(sizeof four == 4 * 28);
    Float3 middle{};
    for (std::size_t i = 0; i < 4; i++) {
        four[i] = {corners[i], uv[i < 2 ? 0 : 2], uv[i == 0 || i == 3 ? 1 : 3], kFullBright, 0xffffffff};
        for (std::size_t j = 0; j < 3; j++) middle[j] += corners[i][j] / 4;
    }
    auto& bytes = out.submit(phase, Features::Text, middle[0] * middle[0] + middle[1] * middle[1] + middle[2] * middle[2]).vertices(type);
    const auto* from = reinterpret_cast<const std::uint8_t*>(four);
    bytes.insert(bytes.end(), from, from + sizeof four);
}

void ModelDrawer::upload() {
    for (std::size_t i = 0; i < pages.size(); i++) {
        const GlyphPage& g = *a.fonts.pages()[i];
        if (pages[i].revision == g.revision) continue;
        pages[i].revision = g.revision;
        device.upload(*pages[i].texture, g.pixels.data(), GlyphPage::kSize, GlyphPage::kSize);
    }
}

void ModelDrawer::display(Features& out, const Entity& e, const Camera& camera, const Float3& origin, float partial, int light, const ItemContext& context) {
    const DisplayState& d = *e.display;
    if (!d.ready) return;
    const float t = d.progress(e.age, partial);
    const std::string& kind = entityType(e.type).name;

    Look& look = looks[e.id];
    if (look.contents != d.contents || look.tags != a.registries.tagRevision || look.uuid != e.uuid) look = {}, look.uuid = e.uuid, look.contents = d.contents, look.tags = a.registries.tagRevision;
    look.frame = frame;

    Mat4 pose;
    pose.translate(origin[0], origin[1], origin[2]);
    const float yaw = d.billboard & 1 ? camera.yaw - 180 : e.yaw(partial), pitch = d.billboard & 2 ? -camera.pitch : e.pitch(partial);
    bool same = true;
    if (yaw != look.yaw || pitch != look.pitch) look.yaw = yaw, look.pitch = pitch, look.turn = Quat::yxz(-kDegToRad * yaw, kDegToRad * pitch, 0), same = false;
    if (const Transform shape = d.transformation(t); std::memcmp(&shape, &look.shape, sizeof shape) != 0) look.shape = shape, look.matrix = shape.matrix(), same = false;
    if (!same || edge) look.kept.clear(), look.steady = look.vain = look.whole.made = false;
    static const bool check = [] {
        char value[2];
        std::size_t size = 0;
        return getenv_s(&size, value, "MC_CHECK_STILL") == 0 && size > 0;
    }();
    if (!look.kept.empty()) {
        for (Kept& k : look.kept) again(out, k, origin, light);
        still.reused++;
        if (!check) return;
    }
    const bool isItem = kind == "minecraft:item_display", isBlock = kind == "minecraft:block_display", isText = !isItem && !isBlock;
    const std::uint32_t background = !isText ? 0 : d.style & 4 ? textBackground : std::uint32_t(d.backgroundColor(t)), color = isText ? std::uint32_t(d.textOpacity(t) & 255) << 24 | 0xFFFFFF : 0;
    Look::Whole& all = look.whole;
    const bool settled = same && !edge && look.kept.empty() && all.origin == origin && all.light == light && all.skins == skins.revision && all.color == color && all.plate == background;
    if (settled && all.made && !check) {
        for (Features::Submit& s : all.submits)
            s.types([&](RenderType& r) { if (r.glint || r.vertexSize == 20) r.textureMatrix = glint(r.textureMatrix.m[0] > 2 ? 8.0f : 0.5f); });  // 마법 부여 무늬만 흐른다. 아이템은 8배, 코드가 그리는 모델은 0.5배
        out.replay(all.submits);
        still.reused++;
        return;
    }
    all.made = false, all.origin = origin, all.light = light, all.skins = skins.revision, all.color = color, all.plate = background;
    pose.rotate(look.turn);
    Recorder recorder;
    const std::size_t before = out.count();
    if ((isItem || isBlock) && look.steady && !look.vain && !edge) record = &recorder, recorder.steps.op(pose, look.matrix.m[12], look.matrix.m[13], look.matrix.m[14]);  // 두 프레임째 그대로일 때만 적어 둔다
    look.steady = !edge;
    pose.mul(look.matrix);
    Features* to = &out;
    if (!look.kept.empty()) {  // 검사하는 중: 화면에는 다시 쓴 것이 나가고, 새로 만든 것은 견주고 버린다
        if (!scratch) scratch = std::make_unique<Features>(device);
        scratch->clear(), to = scratch.get();
    }

    if (isItem) {
        if (d.item.empty()) return void(record = nullptr);
        if (!look.fixed) a.itemModels.resolve(d.item, ItemDisplayContext(d.itemContext), context, look.item), look.fixed = !look.item.contextual;
        item(*to, d.item, look.item, poseOf(pose.rotateY(kPi)), light);
    } else if (isBlock) {
        recorder.pose = pose;
        block(*to, d.blockState, poseOf(pose), light);
        target = &out;
    }
    if (record) {
        record = nullptr;
        still.made++;
        // 바깥 사정을 보는 모델, 코드가 그리는 모델(상자, 머리)이 섞이면 다시 쓰지 않는다
        bool whole = (isBlock || look.fixed) && !recorder.kept.empty() && (to == &out ? out.count() - before : to->count()) == recorder.kept.size();
        for (Kept& k : recorder.kept) whole = whole && k.steps.whole;
        if (to != &out) compare(look.kept, recorder.kept);
        else if (whole) look.kept = std::move(recorder.kept);
        else look.vain = true;
    }
    bool lasting = isBlock || (isItem && look.fixed);
    if (isText) {
        const int flags = d.style;
        const bool through = flags & 2, solid = color >> 24 == 255;
        const TextMode mode = through ? TextMode::SeeThrough : TextMode::PolygonOffset;
        lasting = true;
        if (look.lines.empty())
            for (StyledText& line : a.font.split(flatten(Component::fromNbt(d.text), a.language), d.lineWidth)) {
                const int w = a.font.width(line);
                look.width = std::max(look.width, w);
                look.lines.push_back({std::move(line), w, {}});
            }
        Look& l = look;
        constexpr int kSpacing = Font::kLineHeight + 1;
        const int height = int(l.lines.size()) * kSpacing - 1;
        pose.rotateY(kPi).scale(-0.025f, -0.025f, -0.025f).translate(1.0f - float(l.width) / 2.0f, float(-height), 0);
        if (background) {
            if (l.plate.quads.empty() || l.plateColor != background) l.plateColor = background, l.plate.quads.assign(1, a.font.background(-1, -1, float(l.width), float(height), background));
            text(out, l.plate, pose, light, mode, through ? Features::SeeThrough : Features::Texts);
        }
        float y = 0;
        for (Look::Line& line : l.lines) {
            const float x = flags & 8 ? 0.0f : flags & 16 ? float(l.width - line.width) : float(l.width) / 2.0f - float(line.width) / 2.0f;
            if (line.color != color || line.flags != flags || line.ready.obfuscated) {
                line.color = color, line.flags = flags, line.ready = a.font.prepare(line.text, x, y, color, (flags & 1) != 0);
                if (!through) groupByPage(line.ready);
            }
            lasting = lasting && !line.ready.obfuscated;
            text(out, line.ready, pose, light, mode, through ? Features::SeeThrough : solid ? Features::Solid : Features::Texts);
            y += float(kSpacing);
        }
    }
    // 두 프레임째 제자리인데 조각으로 적어 둘 수 없었던 것은 낸 것을 통째로 적어 둔다
    if (settled && lasting && look.kept.empty() && (isText || look.vain) && to == &out) all.submits = out.since(before), all.made = !all.submits.empty();
}

}  // namespace mc
