#include "block_entity_render.h"
#include "dressing.h"
#include "rows.h"

#include <algorithm>

namespace mc {
namespace ber {
namespace {

struct Placement {
    JomlMatrix matrix;
    SpecialModel model;
};
struct Builtin {
    Placement special[2];
    JomlMatrix ordinary[2];
    bool empty = false;
    int other = -1;
};
struct Sign {
    int width, height;
    JomlMatrix matrix[2];
};
struct Properties {
    std::string name, pairs;
    std::string_view get(std::string_view key) const {
        const std::string_view s = pairs;
        for (std::size_t i = 0; i < s.size();) {
            const auto next = s.find(',', i);
            const auto part = s.substr(i, next - i);
            const auto eq = part.find('=');
            if (eq != s.npos && key == part.substr(0, eq)) return part.substr(eq + 1);
            if (next == s.npos) break;
            i = next + 1;
        }
        return {};
    }
};

void readMatrix(Rows& row, JomlMatrix& m) {
    row >> m.properties;
    for (auto& x : m.m) row >> x;
}

void applyMatrix(EntityPose& p, const JomlMatrix& m) {
    if (m.properties & JomlMatrix::Identity) return;
    JomlMatrix base;
    std::copy_n(p.pose.m, 16, base.m);
    base.determineProperties();
    const auto result = base * m;
    p.pose = result.mat4();
    if (m.properties & JomlMatrix::Translation) return;
    if (m.properties & JomlMatrix::Orthonormal) {
        const auto n = p.normal;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 12; j += 4)
            p.normal.m[j+i] = n.m[i]*m.m[j] + (n.m[i+4]*m.m[j+1] + n.m[i+8]*m.m[j+2]);
    } else {
        const auto inv = result.invertAffine();
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) p.normal.m[4*j+i] = inv.m[4*i+j];
        p.trusted = false;
    }
}

BlockPos shift(BlockPos p, int d) { return {p.x+kSteps[d][0], p.y+kSteps[d][1], p.z+kSteps[d][2]}; }
int maxLight(int a, int b) {
    return std::max(a & 0xf0, b & 0xf0) | std::max(a & 0xf00000, b & 0xf00000);
}
}  // namespace

struct Tables {
    std::vector<Properties> states;
    std::map<std::string, std::pair<int, int>, std::less<>> ranges;
    std::map<std::string, std::string, std::less<>> types, skins, pots;
    std::map<std::string, int, std::less<>> colors;
    std::map<std::string, std::uint32_t, std::less<>> beam;
    std::uint32_t text[16]{};
    std::array<Float3, 24> cube{};
    std::unordered_map<int, Builtin> displays;
    std::unordered_map<int, Sign> signs;
    std::unordered_map<int, float> lectern;

    explicit Tables(const std::filesystem::path& dir) {
        Rows statesFile(dir / "block_states.tsv"), input(dir / "block_entity_render.tsv");
        if (!input || !statesFile) throw std::runtime_error("블록 엔티티 렌더 표를 열 수 없음");
        std::string line;
        while (getline(statesFile, line)) {
            const auto a = line.find('\t'), b = line.find('\t', a+1);
            if (a == line.npos || b == line.npos || std::stoi(line) != int(states.size())) throw ProtocolError("블록 상태 번호 오류");
            states.push_back({line.substr(a+1,b-a-1), line.substr(b+1)});
            auto& range = ranges[states.back().name];
            if (!range.second) range.first = int(states.size()) - 1;
            range.second = int(states.size());
        }
        std::size_t vertex = 0;
        while (getline(input, line)) {
            Rows row{std::string_view(line)};
            std::string kind, name, value;
            int id = 0, variant = 0;
            row >> kind;
            if (kind == "dye") {
                int color = 0;
                row >> name >> id >> color;
                colors[name] = id;
                text[id & 15] = std::uint32_t(color);
            } else if (kind == "skin" || kind == "pot" || kind == "renderer") {
                row >> name >> value;
                (kind == "skin" ? skins : kind == "pot" ? pots : types)[name] = value;
            } else if (kind == "beam") {
                int color = 0;
                row >> name >> color;
                beam[name] = std::uint32_t(color);
            } else if (kind == "cube") {
                for (float& x : cube.at(vertex++)) row >> x;
            } else {
                row >> id;
                if (kind == "sign") {
                    auto& sign = signs[id];
                    row >> sign.width >> sign.height;
                    for (auto& m : sign.matrix) readMatrix(row, m);
                } else if (kind == "lectern") row >> lectern[id];
                else if (kind == "other") row >> displays[id].other;
                else if (kind == "empty") displays[id].empty = true;
                else if (kind == "ordinary") {
                    row >> variant;
                    readMatrix(row, displays[id].ordinary[variant == 2]);
                } else if (kind == "special") {
                    row >> variant;
                    auto& p = displays[id].special[variant == 1];
                    readMatrix(row, p.matrix);
                    getline(row, value);
                    p.model.data = Json::parse(value);
                    p.model.type = fullId(p.model.data.at("type").string());
                } else throw ProtocolError("알 수 없는 블록 엔티티 표 항목 " + kind);
            }
            if (!row) throw ProtocolError("블록 엔티티 표 오류 " + line);
        }
        if (vertex != cube.size() || colors.size() != 16 || signs.empty()) throw ProtocolError("블록 엔티티 표 누락");
    }

    const Builtin& builtin(int state) const {
        static const Builtin normal;
        const auto it = displays.find(state);
        return it == displays.end() ? normal : it->second;
    }
    const Placement& selected(int state, bool christmas) const {
        const auto& parts = builtin(state);
        return parts.special[christmas && !parts.special[1].model.type.empty()];
    }
};

std::string Render::prop(std::string_view key, std::string fallback) const {
    auto value = tables.states.at(v.state).get(key);
    return value.empty() ? std::move(fallback) : std::string(value);
}
int Render::facing() const {
    auto s = prop("facing");
    if (s == "down") return 0;
    if (s == "up") return 1;
    if (s == "south") return 3;
    if (s == "west") return 4;
    return s == "east" ? 5 : 2;
}
int Render::stateId(const Nbt& blockState) const {
    const auto it = tables.ranges.find(fullId(blockState.string("Name", "air")));
    if (it == tables.ranges.end()) return 0;
    const auto [first, end] = it->second;
    const int base = cb.blocks ? cb.blocks->type(first).defaultState : first;
    const auto* props = blockState.find("Properties");
    if (!props) return base;
    // 서버가 생략한 속성은 그 블록의 기본 상태를 따른다.
    for (int i = first; i < end; ++i) {
        std::string_view rest = tables.states[i].pairs;
        while (!rest.empty()) {
            const auto eq = rest.find('='), comma = rest.find(',');
            const auto key = rest.substr(0, eq);
            const auto* value = props->find(key);
            const auto desired = value ? std::string_view(value->text) : tables.states[base].get(key);
            if (rest.substr(eq+1,comma-eq-1) != desired) break;
            if (comma == rest.npos) return i;
            rest.remove_prefix(comma+1);
        }
    }
    return base;
}
int Render::dye(std::string_view name) const {
    const auto it = tables.colors.find(name);
    return it == tables.colors.end() ? -1 : it->second;
}
std::uint32_t Render::textColor(int index) const { return tables.text[index & 15]; }
std::uint32_t Render::beamColor(int state) const {
    const auto i = tables.beam.find(tables.states.at(state).name);
    return i == tables.beam.end() ? 0 : i->second;
}
std::string Render::sherd(std::string_view item) const {
    const auto i = tables.pots.find(item);
    return i == tables.pots.end() ? std::string{} : i->second;
}
std::string Render::skullTexture(std::string_view kind) const { return tables.skins.at(std::string(kind)); }
const std::array<Float3,24>& Render::cubeVertices() const { return tables.cube; }
int Render::lineWidth() const { return tables.signs.at(v.state).width; }
int Render::lineHeight() const { return tables.signs.at(v.state).height; }
void Render::transform(EntityPose& p, int index) const { applyMatrix(p, tables.signs.at(v.state).matrix[index]); }

void Render::submit(Features::Phase phase, Features::Kind kind, RenderType rt, const std::string& texture, Bytes bytes, float distance) const {
    if (!rt.texture && cb.texture && !texture.empty()) rt.texture = cb.texture(texture);
    if (cb.observe) cb.observe(phase, kind, rt, texture, bytes, order);
    if (features && !bytes.empty())
        features->submit(phase, kind, distance < 0 ? distanceSqOf(pose.pose) : distance, order).vertices(rt) = std::move(bytes);
}

void Render::draw(const EntityModel& model, const EntityPose& p, const std::string& texture, const std::string& pipeline,
                  std::uint32_t color, const std::string& sprite, bool foil) const {
    RenderType rt;
    rt.pipeline = pipeline;
    const bool translucent = pipeline == "entity_translucent", shine = foil && pipeline == "glint";
    rt.sort = translucent || pipeline == "banner_pattern";
    auto id = texture;
    std::optional<Float4> uv;
    if (!sprite.empty()) {
        id = "minecraft:textures/atlas/" + (texture == "minecraft:chests" ? "chest" : splitId(texture).second) + ".png";
        uv = Float4{0,0,1,1};
        if (cb.atlasSprite) {
            auto& s = cb.atlasSprite(texture, sprite);
            uv = Float4{s.u0,s.v0,s.u1,s.v1};
        } else if (cb.sprite) uv = cb.sprite(sprite);
    }
    if (foil) {
        const std::string glint = "minecraft:textures/misc/enchanted_glint_item.png";
        if (cb.glint) rt.textureMatrix = cb.glint(.5f);
        if (shine) id = glint, rt.vertexSize = 20;
        else if (cb.texture) rt.glint = cb.texture(glint);
    }
    const auto phase = translucent ? Features::TranslucentModels : Features::Solid;
    if (features && !cb.observe) {  // 펴 둔 조각과 행렬만 낸다. 정점은 GPU 가 펴고, 값은 아래에서 굽는 것과 비트까지 같다 (verify_mesh_bank)
        if (cb.texture && !id.empty()) rt.texture = cb.texture(id);
        static ModelPlacement placed;
        placed.place(model, p);
        model.submit(features->submit(phase, Features::Model, distanceSqOf(p.pose), order), rt, placed, light, overlay, color, &models, uv ? &*uv : nullptr);
        if (edge && !shine && pipeline != "banner_pattern")
            model.submit(features->submit(Features::Outline, Features::Model, distanceSqOf(p.pose), order), entity::outlineOf(rt), placed, light, overlay, edge, &models, uv ? &*uv : nullptr);
    } else {
        Bytes bytes;
        model.render(bytes, p, light, overlay, color);
        if (uv) for (std::size_t i = 16; i < bytes.size(); i += 36) {
            float t[2];
            std::memcpy(t, bytes.data()+i, sizeof(t));
            for (std::size_t j = 0; j < 2; ++j) t[j] = (*uv)[j] + ((*uv)[j+2]-(*uv)[j])*t[j];
            std::memcpy(bytes.data()+i, t, sizeof(t));
        }
        if (shine) {
            for (std::size_t i = 0; i < bytes.size()/36; ++i) {
                std::memmove(bytes.data()+20*i, bytes.data()+36*i, 12);
                std::memmove(bytes.data()+20*i+12, bytes.data()+36*i+16, 8);
            }
            bytes.resize(bytes.size()/36*20);
        }
        submit(phase, Features::Model, rt, id, std::move(bytes), distanceSqOf(p.pose));
    }
    // 깃발은 받침과 천을 둘 다 제출한 다음 무늬 위에 균열을 얹는다.
    if (breaking() && type != "banner" && type != "decorated_pot" &&
        (type != "conduit" || sprite == "minecraft:entity/conduit/base" || sprite == "minecraft:entity/conduit/cage"))
        crumbling(model, p, 1, translucent);
}

void Render::endCube(bool gateway, int mask) const {
    if (!mask) return;
    RenderType rt;
    rt.pipeline = gateway ? "end_gateway" : "end_portal";
    rt.vertexSize = 12;
    Bytes bytes;
    for (int i = 0; i < 24; ++i) if (mask & (1 << (i / 4))) {
        const auto pt = pose.point(cubeVertices()[i]);
        const auto* data = reinterpret_cast<const std::uint8_t*>(pt.data());
        bytes.insert(bytes.end(), data, data+12);
    }
    const std::string sky = "minecraft:textures/environment/end_sky.png";
    const std::string portal = "minecraft:textures/entity/end_portal/end_portal.png";
    if (cb.texture) rt.texture = cb.texture(sky);
    if (cb.observe) cb.observe(Features::Solid, Features::Custom, rt, sky + ",Sampler1=" + portal, bytes, order);
    if (edge && features) {  // AbstractEndPortalRenderer.submitSpecial: 무늬 자리는 모두 0 이다
        RenderType around;
        around.pipeline = "outline_cull", around.texture = rt.texture, around.vertexSize = 24;
        const std::uint8_t rest[12]{0, 0, 0, 0, 0, 0, 0, 0, std::uint8_t(edge >> 16), std::uint8_t(edge >> 8), std::uint8_t(edge), std::uint8_t(edge >> 24)};
        Bytes& to = features->submit(Features::Outline, Features::Custom, 0, order).vertices(around);
        for (std::size_t i = 0; i < bytes.size(); i += 12) to.insert(to.end(), &bytes[i], &bytes[i] + 12), to.insert(to.end(), rest, rest + 12);
    }
    if (cb.portal) cb.portal(rt, cb.texture ? cb.texture(portal) : nullptr, bytes);
    else if (features) features->submit(Features::Solid, Features::Custom, 0, order).vertices(rt) = std::move(bytes);
}

namespace {
void conduit(const Render& r) {
    const auto& v = r.v;
    const auto& a = v.anim;
    const float rot = (a.activeRotation + (a.active ? v.partialTick : 0)) * -.0375f;
    EntityPose p = r.pose;
    if (!a.active) {
        p.translate(.5f, .5f, .5f).rotateY(rot * kDegToRad);
        r.draw(r.models.bake("conduit#shell"), p, "minecraft:blocks", "entity_solid", 0xffffffff, "minecraft:entity/conduit/base");
        return;
    }
    auto emit = [&](const std::string& part, const std::string& sprite) {
        r.draw(r.models.bake("conduit#" + part), p, "minecraft:blocks", "entity_cutout", 0xffffffff, "minecraft:entity/conduit/" + sprite);
    };
    const float t = float(a.ticks) + v.partialTick, h = mth::sin(t * .1f) / 2 + .5f, y = .3f + (h*h+h) * .2f;
    const float angle = rot * (180 / kPi) * kDegToRad * .5f, s = JomlMatrix::sin(angle);
    const float inv = 1 / std::sqrt(1.5f), axis = inv * (1 / std::sqrt(inv*inv*.25f + inv*inv + inv*inv*.25f));
    p.translate(.5f, y, .5f).rotate({axis*.5f*s, axis*s, axis*.5f*s, JomlMatrix::cosFromSin(s, angle)});
    emit("cage", "cage");
    const int phase = a.ticks / 66 % 3;
    const auto wind = phase == 1 ? "wind_vertical" : "wind";
    p = r.pose;
    p.translate(.5f,.5f,.5f);
    if (phase == 1) p.rotateX(kPi / 2);
    if (phase == 2) p.rotateZ(kPi / 2);
    emit("wind", wind);
    p = r.pose;
    p.translate(.5f,.5f,.5f).scale(.875f,.875f,.875f).rotate(JomlMatrix::rotationXYZ(kPi,0,kPi));
    emit("wind", wind);
    p = r.pose;
    p.translate(.5f,y,.5f).scale(.5f,.5f,.5f).rotate(v.cameraRotation);
    p.rotate({-1,0,0,0}).scale(4.f/3,4.f/3,4.f/3);
    emit("eye", a.hunting ? "open_eye" : "closed_eye");
}

void wobble(EntityPose& p, float progress, [[maybe_unused]] bool positive) {
    if (!(progress >= 0 && progress <= 1)) return;
    auto turn = [&p](float Quat::*axis, float radians) {
        const float angle = radians * .5f;
        const float s = JomlMatrix::sin(angle);
        const auto center = p.pose.point({.5f,0,.5f});
        Quat q{0,0,0,JomlMatrix::cosFromSin(s, angle)};
        q.*axis = s;
        p.rotate(q);
        // rotateAround는 회전한 두 성분을 먼저 더하고 한 번만 뺀다.
        for (int i = 0; i < 3; ++i) p.pose.m[12+i] = center[i] - (p.pose.m[i]*.5f + p.pose.m[8+i]*.5f);
    };
#if MC >= 260400
    if (positive) {
        const float t = progress * (2 * kPi);
        turn(&Quat::x, 1.5f * (mth::cos(t) + .5f) * mth::sin(t / 2) * .015625f);
        turn(&Quat::z, mth::sin(t) * .015625f);
    } else turn(&Quat::y, mth::sin(progress * 3 * kPi) * .125f * (1-progress));
#else
    // 26.3의 extract는 진행도만 복사해 style이 null인 회전을 쓴다.
    turn(&Quat::y, mth::sin(-progress * 3 * kPi) * .125f * (1-progress));
#endif
}
}  // namespace

bool Render::entity() {
    const auto& a = v.anim;
    const float pt = v.partialTick, t = float(a.ticks)+pt;
    const auto& placement = tables.selected(v.state, cb.christmas);
    if (type == "sign" || type == "hanging_sign") return sign();
    if (type == "end_gateway" || type == "end_portal") {
        const bool gateway = type == "end_gateway";
        int mask = gateway ? 63 : 3;
        if (gateway) {
            dynamic();
            if (cb.state && cb.blocks) for (int i = 0; i < 6; ++i) {
                const auto& blocks = *cb.blocks;
                const int id = cb.state(shift(v.pos, i));
                if (id >= 0 && id < blocks.size() && !blocks.shouldRenderFace(blocks[v.state], blocks[id], i)) mask &= ~(1 << i);
            }
        } else applyMatrix(pose, placement.matrix);
        endCube(gateway, mask);
        return true;
    }
    if (type == "conduit") {
        conduit(*this);
        return true;
    }
    const float open = mth::lerp(pt,a.prevOpen,a.open);
    if (type == "enchanting_table" || type == "lectern") {
        if (type == "lectern") {
            if (prop("has_book") != "true") return true;
            pose.translate(.5f,1.0625f,.5f).rotateY(-tables.lectern.at(v.state)*kDegToRad).rotateZ(67.5f*kDegToRad).translate(0,-.125f,0);
            anim[0] = 1.25f*1.2f; anim[1] = .1f; anim[2] = .9f;
        } else {
            const float flip = mth::lerp(pt,a.prevFlip,a.flip);
            auto page = [](float f) { return std::clamp((f - std::floor(f))*1.6f - .3f, 0.f, 1.f); };
            float d = std::fmod(a.rot-a.prevRot, 2*kPi);
            if (d >= kPi) d -= 2*kPi;
            if (d < -kPi) d += 2*kPi;
            pose.translate(.5f,.75f,.5f).translate(0,.1f+mth::sin(t*.1f)*.01f,0).rotateY(-(a.prevRot+d*pt)).rotateZ(80*kDegToRad);
            anim[0] = (mth::sin(t*.02f)*.1f + 1.25f)*open;
            anim[1] = page(flip+.25f); anim[2] = page(flip+.75f);
        }
        return special({"minecraft:book",{}}, {}, ItemDisplayContext::None, false, nullptr);
    }
    if (placement.model.type.empty()) return dynamic();
    applyMatrix(pose, placement.matrix);
    ItemStack stack;
    auto copy = [&](const char* component, const char* key) {
        if (const auto* value = v.data.find(key)) stack.components.emplace(component,*value);
    };
    if (type == "chest" || type == "trapped_chest" || type == "ender_chest") {
        anim[0] = open;
        const int dir = tables.builtin(v.state).other;
        if (dir >= 0 && cb.state) {
            const auto other = shift(v.pos, dir);
            const int id = cb.state(other);
            if (tables.builtin(id).other == opposite(dir) && tables.states[id].name == tables.states[v.state].name &&
                tables.states[id].get("facing") == tables.states[v.state].get("facing")) {
                if (cb.light) light = maxLight(light,cb.light(other));
                if (cb.openness) anim[0] = std::max(open,cb.openness(other,pt));
            }
        }
    } else if (type == "shulker_box") anim[0] = open;
    else if (type == "skull") {
        anim[0] = a.powered ? t : float(a.ticks);
        copy("minecraft:profile", "profile");
    } else if (type == "bell") anim[0] = t, anim[1] = float(a.direction);
    else if (type == "banner") {
        const auto time = std::int64_t(v.pos.x)*7 + std::int64_t(v.pos.y)*9 + std::int64_t(v.pos.z)*13 + v.gameTime%100;
        anim[0] = (float((time%100+100)%100)+pt)/100;
        copy("minecraft:banner_patterns", "patterns");
    } else if (type == "decorated_pot") {
        if (a.wobble >= 0) wobble(pose, t / (a.wobble ? 10.f : 7.f), a.wobble == 0);
        copy("minecraft:pot_decorations", "sherds");
    }
    return special(placement.model, stack, ItemDisplayContext::None, false, nullptr);
}
}  // namespace ber

BlockEntityRenderer::BlockEntityRenderer(const EntityModels& m, const std::filesystem::path& data)
    : models(m), tables(std::make_shared<ber::Tables>(data)) {}

bool BlockEntityRenderer::render(const BlockEntityView& v, Features* features, const BlockEntityCallbacks& cb) const {
    if (v.state < 0 || v.state >= int(tables->states.size())) return false;
    const auto it = tables->types.find(tables->states[v.state].name);
    if (it == tables->types.end()) return false;
    const auto& type = it->second;
    if (v.type.empty()) {
        auto withType = v;
        withType.type = type;
        return render(withType, features, cb);
    }
    if ((v.type != type && v.type != "minecraft:"+type) || !shouldRenderBlockEntity(v)) return false;
    ber::Render r{*tables, models, v, features, cb, type, {}, v.light, kNoOverlay, true};
    r.pose.translate(v.origin[0],v.origin[1],v.origin[2]);
    return r.entity();
}

bool BlockEntityRenderer::special(const SpecialModel& model, const ItemStack& stack, const EntityPose& pose,
    ItemDisplayContext context, int light, int overlay, bool foil, Features* features, const BlockEntityCallbacks& cb, std::uint32_t edge) const {
    const BlockEntityView unused;
    ber::Render r{*tables,models,unused,features,cb,model.type,pose,light,overlay};
    r.edge = edge;
    return r.special(model,stack,context,foil,nullptr);
}

std::string BlockEntityRenderer::property(int state, std::string_view key) const {
    return std::string(tables->states.at(std::size_t(state)).get(key));
}

std::vector<Float3> BlockEntityRenderer::getExtents(const SpecialModel& model) const {
    const BlockEntityView unused;
    const BlockEntityCallbacks cb;
    std::vector<Float3> extents;
    ber::Render{*tables,models,unused,nullptr,cb,model.type,{},0,0}.special(model,{},ItemDisplayContext::None,false,&extents);
    return extents;
}

void BlockEntityRenderer::block(int state, BlockDisplayContext context, const EntityPose& pose, int light, int overlay,
                                Features* features, const BlockEntityCallbacks& cb, std::uint32_t edge) const {
    const auto& parts = tables->builtin(state);
    if (cb.blocks && state >= 0 && state < cb.blocks->size()) {
        const auto& facts = (*cb.blocks)[state];
        light = facts.is(BlockFacts::Emissive) ? kFullBright : ber::maxLight(light, facts.lightEmission << 4);
    }
    // 공기도 합성 모델의 두 번째 자식만 Empty다. 일반 면의 유무는 콜백이 결정한다.
    if (cb.block) {
        auto p = pose;
        ber::applyMatrix(p,parts.ordinary[context == BlockDisplayContext::CopperGolem]);
        cb.block(state,p,light,overlay);
    }
    if (parts.empty) return;
    const auto& chosen = tables->selected(state,cb.christmas);
    if (!chosen.model.type.empty()) {
        auto p = pose;
        ber::applyMatrix(p,chosen.matrix);
        special(chosen.model,{},p,ItemDisplayContext::None,light,overlay,false,features,cb,edge);
    }
}
}  // namespace mc
