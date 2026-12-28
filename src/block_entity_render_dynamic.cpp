#include "block_entity_render.h"
#include "entity_data.h"
#include "gen/pistons.h"
#include "item_codec.h"

#include <algorithm>

namespace mc::ber {
namespace {

const Nbt& child(const Nbt& n, std::string_view key) {
    static const Nbt empty;
    const auto* value = n.find(key);
    return value ? *value : empty;
}

BlockPos relative(BlockPos p, int face) {
    return {p.x + kSteps[face][0], p.y + kSteps[face][1], p.z + kSteps[face][2]};
}

void beam(const Render& r, int start, int height, std::uint32_t color, float scale, float inner, float outer, bool gateway) {
    // 광선은 BLOCK 형식이라 overlay와 법선을 쓰지 않는다.
    struct Vertex { Float3 point; std::uint8_t rgba[4]; float u, v; int light; };
    static_assert(sizeof(Vertex) == 28);
    const float time = float((r.v.gameTime % 40 + 40) % 40) + r.v.partialTick;
    const float scroll = height < 0 ? time : -time;
    const float offset = scroll * .2f - std::floor(scroll * .1f);
    const float v0 = -1 + (offset - std::floor(offset));
    for (bool glow : {false, true}) {
        EntityPose p = r.pose;
        p.translate(.5f, 0, .5f);
        if (!glow) p.rotateY((time * 2.25f - 45) * kDegToRad);
        const float v1 = (glow ? float(height) * scale : float(height) * scale * (.5f / inner)) + v0;
        const std::uint8_t alpha = glow ? std::uint8_t(32) : std::uint8_t(color >> 24);
        Bytes bytes;
        bytes.reserve(16 * sizeof(Vertex));
        auto vertex = [&](float x, int y, float z, float u, float v) {
            const Vertex data{p.point({x, float(y), z}), {std::uint8_t(color >> 16), std::uint8_t(color >> 8), std::uint8_t(color), alpha}, u, v, kFullBright};
            const auto* b = reinterpret_cast<const std::uint8_t*>(&data);
            bytes.insert(bytes.end(), b, b + sizeof(data));
        };
        auto quad = [&](float x, float z, float x1, float z1) {
            vertex(x, start + height, z, 1, v1);
            vertex(x, start, z, 1, v0);
            vertex(x1, start, z1, 0, v0);
            vertex(x1, start + height, z1, 0, v1);
        };
        if (glow) {
            quad(-outer, -outer, outer, -outer);
            quad(outer, outer, -outer, outer);
            quad(outer, -outer, outer, outer);
            quad(-outer, outer, -outer, -outer);
        } else {
            quad(0, inner, inner, 0);
            quad(0, -inner, -inner, 0);
            quad(inner, 0, 0, -inner);
            quad(-inner, 0, 0, inner);
        }
        RenderType rt;
        rt.pipeline = glow ? "beacon_beam_translucent" : "beacon_beam_opaque";
        rt.sort = true;
        rt.vertexSize = sizeof(Vertex);
        r.submit(glow ? Features::TranslucentCustom : Features::Solid, Features::Custom, rt,
                 gateway ? "minecraft:textures/entity/end_portal/end_gateway_beam.png" : "minecraft:textures/entity/beacon/beacon_beam.png", std::move(bytes));
    }
}

void gatewayBeam(const Render& r) {
    const auto& v = r.v;
    const double age = v.data.number("Age") + v.anim.ticks;
    const bool spawn = age < 200;
    if (!spawn && v.anim.cooldown <= 0) return;
    const float percent = spawn ? std::clamp((float(age) + v.partialTick) / 200, 0.f, 1.f)
                                : 1 - std::clamp((float(v.anim.cooldown) - v.partialTick) / 40, 0.f, 1.f);
    const float scale = mth::sin(percent * kPi);
    const int height = mth::floor(scale * double(spawn ? v.maxY : 50));
    if (height > 0) beam(r, -height, height * 2, r.models.dye(r.dye(spawn ? "magenta" : "purple")), scale, .15f, .175f, true);
}

using Sections = std::vector<std::pair<std::uint32_t, int>>;

// 완성된 구간이 없으면 월드 스냅샷에서 받침과 유리 색을 구한다.
Sections scanBeacon(const Render& r) {
    const auto& cb = r.cb;
    if (!cb.state || !cb.blocks) return {};
    const auto& blocks = *cb.blocks;
    const BlockPos p = r.v.pos;
    const auto* base = cb.registries ? cb.registries->tag("minecraft:block", "beacon_base_blocks") : nullptr;
    if (base) {
        for (int x = p.x - 1; x <= p.x + 1; ++x) for (int z = p.z - 1; z <= p.z + 1; ++z) {
            const int state = cb.state({x, p.y - 1, z});
            if (state < 0 || state >= blocks.size() || !base->count(blocks[state].block)) return {};
        }
    } else if (r.v.data.i32("Levels") <= 0) return {};
    Sections sections;
    for (int y = p.y; y <= r.v.maxY; ++y) {
        const int state = y == p.y ? r.v.state : cb.state({p.x, y, p.z});
        if (state < 0 || state >= blocks.size()) return {};
        const auto color = r.beamColor(state);
        if (color) {
            if (sections.size() < 2) sections.emplace_back(color, 1);
            else if (sections.back().first == color) ++sections.back().second;
            else {
                const auto prev = sections.back().first;
                sections.emplace_back((prev & color) + (((prev ^ color) & 0xfefefefeu) >> 1), 1);
            }
        } else if (sections.empty() || (blocks[state].lightDampening >= 15 && blocks.type(state).name != "minecraft:bedrock")) return {};
        else ++sections.back().second;
    }
    return sections;
}

void beacon(const Render& r, const Sections& sections) {
    const auto& v = r.v;
    const double x = v.camera[0] - (v.pos.x + .5), z = v.camera[2] - (v.pos.z + .5);
    const float radius = v.scoping ? 1.f : std::max(1.f, float(std::sqrt(x * x + z * z)) / 96);
    int start = 0;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const auto& section = sections[i];
        beam(r, start, i + 1 == sections.size() ? 2048 : section.second, section.first, 1, .2f * radius, .25f * radius, false);
        start += section.second;
    }
}

void spawner(const Render& r) {
    if (!r.cb.spawn) return;
    const bool trial = r.type == "trial_spawner";
    if (trial) {
        const auto mode = r.prop("trial_spawner_state");
        if (mode != "active" && mode != "waiting_for_players") return;
    }
    const auto& v = r.v;
    const auto& entity = child(child(v.data, trial ? "spawn_data" : "SpawnData"), "entity");
    const auto name = entity.string("id");
    if (name.empty()) return;
    float size = 1;
    if (r.cb.spawnSize) {
        const auto dims = r.cb.spawnSize(entity);
        size = std::max({size, dims[0], dims[1]});
    } else if (r.cb.registries) {
        const int id = r.cb.registries->id("minecraft:entity_type", name);
        if (id < 0) return;
        const auto& info = entityType(id);
        size = std::max({size, info.width, info.height});
    }
    const float scale = .53125f / size, spin = float(mth::lerp(double(v.partialTick), v.anim.prevSpin, v.anim.spin)) * 10;
    EntityPose p = r.pose;
    p.translate(.5f, .4f, .5f).rotateY(spin * kDegToRad).translate(0, -.2f, 0).rotateX(-30 * kDegToRad).scale(scale, scale, scale);
    r.cb.spawn(entity, p, r.light);
}

Nbt textTag(std::string s) {
    Nbt n;
    n.type = Nbt::String;
    n.text = std::move(s);
    return n;
}

void piston(const Render& r) {
    if (!r.cb.moving && !r.cb.block) return;
    auto submit = [&](int id, BlockPos pos, const EntityPose& pose) {
        if (id <= 0 || (r.cb.blocks && (*r.cb.blocks)[id].is(BlockFacts::Air))) return;
        if (r.cb.moving) r.cb.moving(id, pos, pose);
        else r.cb.block(id, pose, r.cb.light ? r.cb.light(pos) : r.light, kNoOverlay);
    };
    // 사건으로 만든 피스톤은 충돌과 같은 틱을 쓴다. 늦게 보이기 시작해도 처음부터 움직이지 않는다.
    if (const auto& m = r.v.piston; m.state) {
        const float t = mth::lerp(std::min(1.f,r.v.partialTick),float(std::clamp(m.age-1,0,2))*.5f,float(std::min(m.age,2))*.5f);
        const auto& step = kSteps[m.direction()];
        EntityPose pose = r.pose;
        pose.translate(float(step[0])*(t-1),float(step[1])*(t-1),float(step[2])*(t-1));
        const BlockPos from = relative(r.v.pos,opposite(m.direction()));
        if (!m.source) submit(m.state,from,pose);
        else {
            const auto& sticky = mc::piston::parts[1][m.facing];
            const auto& part = m.state == sticky.base || m.state == sticky.head ? sticky : mc::piston::parts[0][m.facing];
            submit((m.extending ? t <= .5f : t >= .5f) ? part.shortHead : part.head,from,pose);
            if (!m.extending) submit(part.extended,r.v.pos,r.pose);
        }
        return;
    }
    const auto& data = r.v.data;
    const auto& moved = child(data, "blockState");
    if (!moved) return;
    // 26.3의 기본 상태는 이름만, 나머지는 id와 properties로 온다.
    auto name = moved.type == Nbt::String ? moved.text : moved.string("id");
    if (name.compare(0, 10, "minecraft:") == 0) name.erase(0, 10);
    const int dir = std::abs(int(std::int8_t(data.i32("facing"))) % 6);
    const bool extending = data.i32("extending") != 0;
    const auto& a = r.v.anim;
    const float t = a.type.empty() && a.prevProgress == 0 && a.progress == 0 ? float(data.number("progress")) :
        mth::lerp(std::min(1.f, r.v.partialTick), a.prevProgress, a.progress);
    const float offset = extending ? t - 1 : 1 - t;
    const BlockPos src = relative(r.v.pos, extending ? opposite(dir) : dir);
    EntityPose p = r.pose;
    p.translate(float(kSteps[dir][0]) * offset, float(kSteps[dir][1]) * offset, float(kSteps[dir][2]) * offset);
    auto draw = [&](const Nbt& state, BlockPos pos, const EntityPose& pose) {
        submit(r.stateId(state),pos,pose);
    };
    const auto& props = child(moved, "properties");
    Nbt block;
    block.type = Nbt::Compound;
    const bool retract = !extending && data.i32("source") && (name == "piston" || name == "sticky_piston");
    if (retract || (name == "piston_head" && t <= 4)) {
        // 되돌아갈 때는 머리만 움직이고 받침은 제자리에 남는다.
        const auto facing = textTag(props.string("facing", "north"));
        const auto head = textTag(retract ? (name == "sticky_piston" ? "sticky" : "normal") : props.string("type", "normal"));
        Nbt values;
        values.type = Nbt::Compound;
        values.fields = {{"facing", facing}, {"type", head}, {"short", textTag((retract ? t >= .5f : t <= .5f) ? "true" : "false")}};
        block.fields = {{"Name", textTag("minecraft:piston_head")}, {"Properties", values}};
        draw(block, src, p);
        if (retract) {
            values.fields = {{"facing", facing}, {"extended", textTag("true")}};
            block.fields = {{"Name", textTag("minecraft:" + name)}, {"Properties", values}};
            draw(block, r.v.pos, r.pose);
        }
    } else {
        block.fields.emplace_back("Name", textTag(name));
        if (props) block.fields.emplace_back("Properties", props);
        draw(block, src, p);
    }
}

struct HeldItem {
    const Render& r;
    ItemDisplayContext display;
    ItemStack stack;
    ItemContext ctx;

    HeldItem(const Render& owner, const Nbt& tag, ItemDisplayContext where, int seed = 0) : r(owner), display(where), ctx(r.v.itemContext) {
        if (tag.type != Nbt::String && tag.string("id").empty()) return;
        stack = r.cb.itemStack ? r.cb.itemStack(tag) : itemFromNbt(tag);
        if (stack.item == "minecraft:air") stack = {};
        ctx.level = true;
        ctx.gameTime = r.v.gameTime;
        ctx.seed = seed;
        ctx.living = ctx.player = ctx.localPlayer = ctx.viewEntity = false;
        ctx.bundleSelected = -1;
        ctx.owner = where == ItemDisplayContext::OnShelf;
        if (ctx.owner) {
            ctx.x = r.v.pos.x + .5;
            ctx.y = r.v.pos.y + .5;
            ctx.z = r.v.pos.z + .5;
            ctx.yaw = float(((horizontal(r.facing()) + 2) & 3) * 90);
        }
    }
    static int horizontal(int dir) {
        const int* step = kSteps[dir];
        return step[0] ? 2 + step[0] : 1 - step[2];
    }
    Box bounds() const {
        return r.cb.itemBounds ? r.cb.itemBounds(stack, display, ctx) : Box{{-.5, -.5, -.5}, {.5, .5, .5}};
    }
    void draw(const EntityPose& p, int light) const {
        if (r.cb.drawItem) r.cb.drawItem(stack, display, ctx, p, light, kNoOverlay);
        else if (r.cb.item) r.cb.item(stack, display, p, light, kNoOverlay);
    }
};

void containerItems(const Render& r, bool shelf) {
    const auto& v = r.v;
    const int count = shelf ? 3 : 4, dir = r.facing(), yaw = HeldItem::horizontal(dir);
    const auto packed = std::uint64_t(World::packed(v.pos));
    const auto seed = std::uint32_t(shelf ? packed ^ (packed >> 32) : packed);
    const Nbt* slots[4]{};
    for (const auto& tag : child(v.data, "Items").list) {
        const int i = tag.i32("Slot") & 255;
        if (i < count) slots[i] = &tag;
    }
    for (int i = 0; i < count; ++i) {
        if (!slots[i]) continue;
        HeldItem item(r, *slots[i], shelf ? ItemDisplayContext::OnShelf : ItemDisplayContext::Fixed, int(seed + std::uint32_t(i)));
        if (item.stack.empty()) continue;
        EntityPose p = r.pose;
        if (shelf) {
            const bool bottom = v.data.i32("align_items_to_bottom") != 0;
            p.translate(.5f, .5f, .5f).rotateY((dir < 2 ? 180.f : -float(yaw * 90)) * kDegToRad);
            p.translate(float(i - 1) * .3125f, bottom ? -.25f : 0, -.25f).scale(.25f, .25f, .25f);
            const auto box = item.bounds();
            double offset = -box.min[1];
            if (!bottom) offset -= (box.max[1] - box.min[1]) / 2;
            p.translate(0, float(offset), 0);
        } else {
            p.translate(.5f, .44921875f, .5f).rotateY(-float(((yaw + i) & 3) * 90) * kDegToRad).rotateX(90 * kDegToRad);
            p.translate(-.3125f, -.3125f, 0).scale(.375f, .375f, .375f);
        }
        item.draw(p, r.light);
    }
}

void brushable(const Render& r) {
    const auto& tag = r.v.data;
    const auto dust = r.prop("dusted");
    if (dust.empty() || dust[0] <= '0' || dust[0] > '3' || !tag.find("hit_direction")) return;
    HeldItem item(r, child(tag, "item"), ItemDisplayContext::Fixed);
    if (item.stack.empty()) return;
    const int dir = std::abs(int(std::int8_t(tag.i32("hit_direction"))) % 6);
    const float delta = float(dust[0] - '0') / 10 * .75f;
    Float3 t{.5f, 0, .5f};
    if (dir < 2) t[1] = dir ? .25f + delta : -.23f - delta;
    else t[dir >= 4 ? 0 : 2] = dir & 1 ? .73f + delta : .25f - delta;
    EntityPose p = r.pose;
    p.translate(0, .5f, 0).translate(t[0], t[1], t[2]).rotateY(75 * kDegToRad).rotateY((dir >= 4 ? 101 : 11) * kDegToRad);
    p.scale(.5f, .5f, .5f);
    item.draw(p, r.cb.light ? r.cb.light(relative(r.v.pos, dir)) : r.light);
}

void vault(const Render& r) {
    HeldItem item(r, child(child(r.v.data, "shared_data"), "display_item"), ItemDisplayContext::Ground);
    if (item.stack.empty()) return;
    const auto& a = r.v.anim;
    const int n = item.stack.count;
    const int copies = n <= 1 ? 1 : n <= 16 ? 2 : n <= 32 ? 3 : n <= 48 ? 4 : 5;
    const auto* damage = item.stack.component("minecraft:damage");
    const int id = r.cb.registries ? r.cb.registries->id("minecraft:item", item.stack.item) : 0;
    LegacyRandom random(int(std::uint32_t(id) + std::uint32_t(damage ? damage->i32() : 0)));
    auto jitter = [&] { return (random.nextFloat() * 2 - 1) * .15f; };
    const auto box = item.bounds();
    const float depth = float(box.max[2] - box.min[2]), spacing = depth * 1.5f;
    const bool flat = depth <= .0625f;
    EntityPose p = r.pose;
    p.translate(.5f, .4f, .5f).rotateY(mth::rotLerp(r.v.partialTick, float(a.prevSpin), float(a.spin)) * kDegToRad);
    if (flat) p.translate(0, 0, -(spacing * float(copies - 1) / 2));
    for (int i = 0; i < copies; ++i) {
        EntityPose q = p;
        if (i) {
            // 인자 평가 순서가 난수 순서를 바꾸지 않게 한다.
            const float x = jitter(), y = jitter();
            if (flat) q.translate(x * .5f, y * .5f, 0);
            else q.translate(x, y, jitter());
        }
        item.draw(q, r.light);
        if (flat) p.translate(0, 0, spacing);
    }
}

BlockPos readPos(const Nbt& n) {
    if (n.numbers.size() == 3) return {int(n.numbers[0]), int(n.numbers[1]), int(n.numbers[2])};
    if (n.list.size() == 3) return {n.list[0].i32(), n.list[1].i32(), n.list[2].i32()};
    return {};
}

void outline(const Render& r, BlockPos p, BlockPos size, bool showAir) {
    const auto& cb = r.cb;
    if (!r.v.gameMaster || !cb.cuboid || size.x < 1 || size.y < 1 || size.z < 1) return;
    const double x = p.x, y = p.y, z = p.z;
    cb.cuboid({{x, y, z}, {x + size.x, y + size.y, z + size.z}}, 0xffe5e5e5u, false, true);
    if (!showAir || !cb.blocks || !cb.state) return;
    const auto& blocks = *cb.blocks;
    for (int i = 0; i < size.x; ++i) for (int j = 0; j < size.y; ++j) for (int k = 0; k < size.z; ++k) {
        const BlockPos q{p.x + i, p.y + j, p.z + k};
        const int id = cb.state(q);
        if (id < 0 || id >= blocks.size()) continue;
        const auto& block = blocks.type(id).name;
        const bool air = blocks[id].is(BlockFacts::Air);
        const auto color = air ? 0xff7f7fffu : block == "minecraft:structure_void" ? 0xffffbfbfu :
            block == "minecraft:barrier" ? 0xffff0000u : block == "minecraft:light" ? 0xffffff00u : 0u;
        if (!color) continue;
        const float scale = air ? .05f : 0.f;
        auto lo = [&](int n) { return float(n) + .45f - scale; };
        auto hi = [&](int n) { return float(n) + .55f + scale; };
        cb.cuboid({{lo(q.x), lo(q.y), lo(q.z)}, {hi(q.x), hi(q.y), hi(q.z)}}, color, false, false);
    }
}

void structure(const Render& r) {
    const auto& n = r.v.data;
    const auto mode = n.string("mode");
    if (mode != "SAVE" && !(mode == "LOAD" && n.i32("showboundingbox", 1))) return;
    auto offset = [&](const char* field, int fallback = 0) { return std::clamp(n.i32(field, fallback), -48, 48); };
    auto size = [&](const char* field) { return std::clamp(n.i32(field), 0, 48); };
    const auto mirror = n.string("mirror"), rot = n.string("rotation");
    int dx = size("sizeX"), dz = size("sizeZ");
    if (mirror == "LEFT_RIGHT") dz = -dz;
    if (mirror == "FRONT_BACK") dx = -dx;
    if (rot == "CLOCKWISE_90") std::swap(dx, dz), dx = -dx;
    else if (rot == "COUNTERCLOCKWISE_90") std::swap(dx, dz), dz = -dz;
    else if (rot == "CLOCKWISE_180") dx = -dx, dz = -dz;
    BlockPos p = r.v.pos;
    p.x += offset("posX") + (dx < 0 ? 1 + dx : 0);
    p.y += offset("posY", 1);
    p.z += offset("posZ") + (dz < 0 ? 1 + dz : 0);
    outline(r, p, {std::abs(dx), size("sizeY"), std::abs(dz)}, mode == "SAVE" && n.i32("showair"));
}

void testInstance(const Render& r) {
    const auto& data = child(r.v.data, "data");
    const auto* reg = r.cb.registries;
    const auto* test = reg ? reg->value("minecraft:test_instance", reg->id("minecraft:test_instance", data.string("test"))) : nullptr;
    const auto status = data.string("status");
    if (!r.v.beamSections.empty()) beacon(r, r.v.beamSections);
    else if (status == "running" || status == "finished") {
        const bool required = !test || test->i32("required", 1);
        const auto color = status == "running" ? 0xff808080u : !data.find("error_message") ? 0xff00ff00u : required ? 0xffff0000u : 0xffff8000u;
        beacon(r, {{color, 1}});
    }
    auto size = readPos(child(data, "size"));
    auto swap = [](const Nbt& n) { const auto rot = n.string("rotation"); return rot == "clockwise_90" || rot == "counterclockwise_90"; };
    if (swap(data) != (test && swap(*test))) std::swap(size.x, size.z);
    const int pad = test ? std::clamp(test->i32("padding"), 0, 128) : 0;
    const auto base = r.v.pos;
    outline(r, {base.x + pad, base.y + 1 + pad, base.z + 1 + pad}, size, false);
    for (const auto& error : child(r.v.data, "errors").list) {
        const auto pos = readPos(child(error, "pos"));
        const double x = pos.x, y = pos.y, z = pos.z, d = .02f;
        if (r.cb.cuboid) r.cb.cuboid({{x - d, y - d, z - d}, {x + 1 + d, y + 1 + d, z + 1 + d}}, 0x5fff0000u, true, false);
        if (r.cb.marker && error.find("text")) r.cb.marker(pos, Component::fromNbt(child(error, "text")));
    }
}
}  // namespace

bool Render::dynamic() const {
    if (type == "end_gateway") gatewayBeam(*this);
    else if (type == "beacon") {
        if (v.beamSections.empty()) beacon(*this, scanBeacon(*this));
        else beacon(*this, v.beamSections);
    } else if (type == "mob_spawner" || type == "trial_spawner") spawner(*this);
    else if (type == "piston") piston(*this);
    else if (type == "campfire" || type == "shelf") containerItems(*this, type == "shelf");
    else if (type == "brushable_block") brushable(*this);
    else if (type == "vault") vault(*this);
    else if (type == "structure_block") structure(*this);
    else if (type == "test_instance_block") testInstance(*this);
    else return false;
    return true;
}
}  // namespace mc::ber
