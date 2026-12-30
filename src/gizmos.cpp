#include "gizmos.h"

#include "entity_motion.h"
#include "entity_render.h"
#include "model_drawer.h"
#include "raycast.h"

#include <algorithm>

namespace mc {
namespace {

namespace gd = gizmo_data;

RenderType pipeline(const char* id, int stride) {
    RenderType t;
    t.pipeline = id;
    t.vertexSize = stride;
    return t;
}

Float3 relative(const Double3& p, const Double3& eye) {
    return {float(p[0] - eye[0]), float(p[1] - eye[1]), float(p[2] - eye[2])};
}

std::uint32_t rgba(std::uint32_t argb) {
    return (argb & 0xff00ff00u) | ((argb & 255u) << 16) | ((argb >> 16) & 255u);
}

template<class T> void append(Bytes& out, const T& value) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), bytes, bytes + sizeof value);
}

// ArrowGizmo는 시선이 반대인 경우까지 +X 축에서 회전시킨다.
Quat tipRotation(Float3 d) {
    auto unit = [](float x, float y, float z) { return 1.0f / std::sqrt(x*x + (y*y + z*z)); };
    const float first = unit(d[0], d[1], d[2]);
    for (float& x : d) x *= first;
    const float second = unit(d[0], d[1], d[2]), dot = d[0] * second;
    if (dot < -1.0f + 1.0e-6f) return {0, -1, 0, 0};
    const float len = std::sqrt((1 + dot) * 2), inv = 1 / len;
    const float y = -d[2] * second * inv, z = d[1] * second * inv, w = len * 0.5f, k = unit(y, z, w);
    return {0, y * k, z * k, w * k};
}

struct Pen {
    Bytes& out;
    const Double3& eye;
    const Mat4& view;

    void line(Double3 from, Double3 to, gd::Stroke style) const {
        auto a = relative(from, eye), b = relative(to, eye);
        // 남은 끝점 사이의 차이가 셰이더의 법선이므로, 투영 전 근평면에서 먼저 자른다.
        const auto depth = [&](const Float3& p) {
            return view.m[2] * p[0] + (view.m[6] * p[1] + (view.m[10] * p[2] + view.m[14]));
        };
        const float nearZ = gd::nearPlane;
        const float az = depth(a), bz = depth(b);
        if (az > nearZ && bz > nearZ) return;
        if (az > nearZ || bz > nearZ) {
            const float diff = bz - az;
            if (std::abs(diff) < 1.0e-9f) return;
            const float t = std::clamp((nearZ - az) / diff, 0.0f, 1.0f);
            auto& clipped = az > nearZ ? a : b;
            for (int i = 0; i < 3; ++i) clipped[i] = mth::lerp(t, a[i], b[i]);
        }
        struct Vertex { Float3 p; std::uint32_t rgba, normal; float width; };
        static_assert(sizeof(Vertex) == 24);
        const auto normal = packNormal({b[0] - a[0], b[1] - a[1], b[2] - a[2]});
        const Vertex start{a, style.rgba, normal, style.width}, end{b, style.rgba, normal, style.width};
        append(out, std::array<Vertex, 4>{start, start, end, end});
    }

    void box(const Box& bounds, gd::Stroke style, bool colored = false) const {
        const auto corner = [&](int id) -> Double3 {
            return {(id & 1 ? bounds.max : bounds.min)[0], (id & 2 ? bounds.max : bounds.min)[1], (id & 4 ? bounds.max : bounds.min)[2]};
        };
        for (const auto& edge : gd::edges) {
            auto stroke = style;
            if (colored && edge[0] == 0) {
                // 원점에서 출발하는 세 변은 각 축의 색만 그대로 둔다.
                for (int i = 0; i < 3; ++i) if ((1 << i) != edge[1]) {
                    const int shift = 8*i;
                    const auto channel = ((stroke.rgba >> shift) & 255) * 119 / 255;
                    stroke.rgba = (stroke.rgba & ~(255u << shift)) | (channel << shift);
                }
            }
            line(corner(edge[0]), corner(edge[1]), stroke);
        }
    }

    void arrow(Double3 start, Double3 direction) const {
        Double3 end{};
        for (int i = 0; i < 3; ++i) end[i] = start[i] + direction[i] * 2;
        line(start, end, gd::arrow);
        const Quat rotation = tipRotation(relative(end, start));
        const double x = end[0] - start[0], y = end[1] - start[1], z = end[2] - start[2];
        const float len = float(std::sqrt(x*x + y*y + z*z) * 0.1f);
        for (const Float3& tip : {Float3{-len,len,0}, Float3{-len,0,len}, Float3{-len,-len,0}, Float3{-len,0,-len}}) {
            const auto d = rotation.rotate(tip);
            line({end[0] + d[0], end[1] + d[1], end[2] + d[2]}, end, gd::arrow);
        }
    }
};

Box bounds(const Double3& p, double radius, double height) {
    radius = std::abs(radius);
    return {{p[0] - radius, p[1] + std::min(0.0, height), p[2] - radius}, {p[0] + radius, p[1] + std::max(0.0, height), p[2] + radius}};
}

void shift(Box& b, const Double3& delta) {
    for (int i = 0; i < 3; ++i) b.min[i] += delta[i], b.max[i] += delta[i];
}

enum class Shape : std::uint8_t { Unknown, Normal, Living, Frame, Painting, Knot, Wind, Shulker, Dragon };

Shape shapeOf(int id) {
    static std::vector<Shape> types;
    if (types.size() <= std::size_t(id)) types.resize(std::size_t(id) + 1);
    auto& shape = types[std::size_t(id)];
    if (shape != Shape::Unknown) return shape;
    static const std::size_t health = std::size_t(entityField("LivingEntity.DATA_HEALTH_ID"));
    const auto& type = entityType(id);
    const auto& name = type.name;
    if (name == "minecraft:item_frame" || name == "minecraft:glow_item_frame") shape = Shape::Frame;
    else if (name == "minecraft:painting") shape = Shape::Painting;
    else if (name == "minecraft:leash_knot") shape = Shape::Knot;
    else if (name == "minecraft:wind_charge" || name == "minecraft:breeze_wind_charge") shape = Shape::Wind;
    else if (name == "minecraft:shulker") shape = Shape::Shulker;
    else if (name == "minecraft:ender_dragon") shape = Shape::Dragon;
    else if (type.fields.size() > health && type.fields[health].name == "LivingEntity.DATA_HEALTH_ID") shape = Shape::Living;
    else shape = Shape::Normal;
    return shape;
}

// 엔티티의 렌더링 보간치가 아니라 이번 틱의 실제 열림 정도로 상자를 늘린다.
Box shulkerBox(const Entity& e) {
    static const int face = entityField("Shulker.DATA_ATTACH_FACE_ID");
    const int dir = opposite(std::clamp(motion::value<int>(e, face), 0, 5));
    const double scale = e.scale(), movement = (0.5f - mth::sin((0.5f + e.standAnim) * kPi) * 0.5f) * scale;
    auto b = bounds({}, scale / 2, scale);
    for (int i = 0; i < 3; ++i) {
        const int step = kSteps[dir][i];
        (step < 0 ? b.min : b.max)[i] += step * movement;
    }
    shift(b, e.pos);
    return b;
}

double mountOffset(const Entity& rider, float width, float vehicleWidth) {
    const EntityType& type = entityType(rider.type);
    const auto& name = type.name;
    const float scale = rider.scale();
    if (vehicleWidth <= width && name == "minecraft:spider") return 0.3125 * scale;
    if (vehicleWidth <= width && name == "minecraft:cave_spider") return 0.21875 * scale;
    if (!type.vehiclePoint[1]) return 0;
    static const int poseId = entityField("Entity.DATA_POSE");
    const auto* pose = rider.get<std::string>(poseId);
    if (pose && *pose != "crouching" && type.poses.count(*pose)) return 0;
    if (name == "minecraft:phantom") {
        static const int field = entityField("Phantom.ID_SIZE");
        return type.vehiclePoint[1] * (1.0f + 0.15f * float(motion::value<int>(rider, field))) * scale;
    }
    if (width < type.width * scale) {
        if (name == "minecraft:happy_ghast") return type.vehiclePoint[1] * 0.2375f * scale;
        if (name == "minecraft:zombie_villager") return 0.125 * scale;
        return 0.1875 * scale;
    }
    return type.vehiclePoint[1] * scale;
}

// 몸통의 보간과 별개로 머리·꼬리도 직전 틱의 실제 자리에서 보간한다.
void dragonParts(const Pen& pen, const Entity::Dragon& dragon, float partial) {
    for (int i = 0; i < 8; ++i) {
        Double3 p{};
        for (int j = 0; j < 3; ++j) p[j] = mth::lerp(double(partial), dragon.old[i][j], dragon.pos[i][j]);
        pen.box(bounds(p, gd::partSize[i][0] * 0.5f, gd::partSize[i][1]), gd::dragon);
    }
}

}  // namespace

void Gizmos::begin(const Camera& camera, const Entity* watched, bool firstPerson, bool hitboxes, const Dimension* dim) {
    boxes = hitboxes;
    active = onTop = false;
    hidden = firstPerson ? watched : nullptr;
    eye = camera.position;
    rotation = camera.rotation;
    viewMatrix = camera.view;
    sight = &camera, waiting = 0;
    if (previews) beginBlocks();
    if (boxes || (dim && watched)) activate();
    if (dim && watched) borders(watched->pos, *dim);
}

void Gizmos::activate() {
    if (active) return;
    active = true;
    lines.clear();
    points.clear();
    opaque = dots = faintLines = quads[0] = quads[1] = frontLines = frontQuads = nullptr;
}

void Gizmos::line(const Double3& a, const Double3& b, std::uint32_t argb, float width) {
    activate();
    auto*& bytes = onTop ? frontLines : opaque;
    if (!bytes) {
        static const auto solid = pipeline("lines", 24);
        bytes = &lines.submit(onTop ? Features::SeeThrough : Features::Solid, Features::ShapeOutline).vertices(solid);
    }
    Pen{*bytes, eye, viewMatrix}.line(a, b, {rgba(argb), width});
}

void Gizmos::quad(const Double3& a, const Double3& b, const Double3& c, const Double3& d, std::uint32_t argb) {
    activate();
    const bool clear = (argb >> 24) != 255;
    auto*& bytes = onTop ? frontQuads : quads[clear];
    if (!bytes) {
        auto type = pipeline("debug_filled_box", 16);
        type.sort = true;
        bytes = &lines.submit(onTop ? Features::SeeThrough : clear ? Features::ShapeOutlines : Features::Solid, Features::Custom).vertices(type);
    }
    struct Vertex { Float3 pos; std::uint32_t color; };
    const auto color = rgba(argb);
    for (auto* p : {&a,&b,&c,&d}) append(*bytes, Vertex{relative(*p, eye), color});
}

void Gizmos::cuboid(const Box& box, std::uint32_t argb, bool filled, bool coloredEdges, float width) {
    if (filled) {
        Double3 p[8];
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 3; ++j) p[i][j] = (i & (1 << j) ? box.max : box.min)[j];
        for (const auto& face : {std::array<int,4>{1,3,7,5}, {0,4,6,2}, {0,2,3,1}, {4,5,7,6}, {2,6,7,3}, {0,1,5,4}})
            quad(p[face[0]], p[face[1]], p[face[2]], p[face[3]], argb);
        return;
    }
    activate();
    const bool clear = (argb >> 24) != 255;
    auto*& bytes = onTop ? frontLines : clear ? faintLines : opaque;
    if (!bytes) {
        static const RenderType solid = pipeline("lines", 24), alpha = pipeline("lines_translucent_no_depth_write", 24);
        bytes = &lines.submit(onTop ? Features::SeeThrough : clear ? Features::ShapeOutlines : Features::Solid, Features::ShapeOutline).vertices(clear && !onTop ? alpha : solid);
    }
    Pen{*bytes, eye, viewMatrix}.box(box, {rgba(argb), width}, coloredEdges);
}

void Gizmos::label(ModelDrawer& drawer, const Double3& pos, const PreparedText& text, std::uint32_t argb, float scale, bool top) {
    activate();
    const auto at = relative(pos, eye);
    Mat4 pose;
    pose.translate(at[0], at[1], at[2]).rotate(rotation).scale(scale/16, -scale/16, scale/16);
    const auto phase = top ? Features::SeeThrough : (argb >> 24) == 255 ? Features::Solid : Features::ShapeOutlines;
    drawer.text(points, text, pose, kFullBright, TextMode::Normal, phase);
}

void Gizmos::label(ModelDrawer& drawer, const Double3& pos, const std::string& text, std::uint32_t argb, float scale, bool top) {
    auto& font = *drawer.callbacks.font;
    const auto line = visualOrder({{{}, utf16(text)}});
    label(drawer, pos, font.prepare(line, -float(font.width(line))/2, 0, argb, false), argb, scale, top);
}

void Gizmos::label(ModelDrawer& drawer, const Double3& pos, int value, std::uint32_t argb, float scale, bool top) {
    if (value < 0) return label(drawer, pos, std::to_string(value), argb, scale, top);
    if (std::size_t(value) >= levels.size()) levels.resize(std::size_t(value)+1);
    auto& text = levels[std::size_t(value)];
    if (text.quads.empty()) {
        auto& font = *drawer.callbacks.font;
        const StyledText line{{{}, utf32(std::to_string(value))}};
        text = font.prepare(line, -float(font.width(line))/2, 0, argb, false);
    } else {
        for (auto& q : text.quads) q.color = argb;
    }
    label(drawer, pos, text, argb, scale, top);
}

void Gizmos::image(ModelDrawer& drawer, const Double3& pos, int facing, float width, float height, const float (&uv)[4], const std::string& id) {
    // 보는 사람의 오른쪽과 위. 바닥과 천장의 그림은 위가 북쪽이다
    static constexpr Float3 kRight[] = {{-1, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    activate();
    const Float3 at = relative(pos, eye), right = facing < 0 ? rotation.rotate({1, 0, 0}) : kRight[facing];
    const Float3 up = facing < 0 ? rotation.rotate({0, 1, 0}) : facing < 2 ? Float3{0, 0, -1} : Float3{0, 1, 0};
    std::array<Float3, 4> corners;  // 왼쪽 위에서 시계 반대쪽으로
    for (std::size_t i = 0; i < 4; ++i) {
        const float x = i < 2 ? -width / 2 : width / 2, y = i == 0 || i == 3 ? height / 2 : -height / 2;
        for (std::size_t j = 0; j < 3; ++j) corners[i][j] = at[j] + right[j] * x + up[j] * y;
    }
    drawer.image(points, id, corners, uv, onTop ? Features::SeeThrough : Features::Solid);
}

void Gizmos::borders(const Double3& center, const Dimension& dim) {
    const double x = mth::floor(center[0]) & ~15, y = mth::floor(center[1]) & ~15, z = mth::floor(center[2]) & ~15;
    const double lo = dim.minY, hi = dim.minY + dim.height;
    static const RenderType stroke = pipeline("lines", 24), alpha = pipeline("lines_translucent_no_depth_write", 24);
    opaque = &lines.submit(Features::Solid, Features::ShapeOutline).vertices(stroke);
    const Pen solid{*opaque, eye, viewMatrix};
    const Pen faint{lines.submit(Features::ShapeOutlines, Features::ShapeOutline).vertices(alpha), eye, viewMatrix};
    const Pen front{lines.submit(Features::SeeThrough, Features::ShapeOutline).vertices(stroke), eye, viewMatrix};
    for (int dx = -16; dx <= 32; dx += 16)
        for (int dz = -16; dz <= 32; dz += 16) faint.line({x+dx,lo,z+dz}, {x+dx,hi,z+dz}, gd::neighbor);
    for (int axis = 0; axis < 2; ++axis)
        for (int d = 2; d < 16; d += 2)
            for (int side : {0,16}) {
                const double xx = x + (axis ? side : d), zz = z + (axis ? d : side);
                solid.line({xx,lo,zz}, {xx,hi,zz}, d % 4 ? gd::grid : gd::cell);
            }
    auto ring = [&](double h, gd::Stroke style) {
        solid.line({x,h,z}, {x,h,z+16}, style);
        solid.line({x,h,z+16}, {x+16,h,z+16}, style);
        solid.line({x+16,h,z+16}, {x+16,h,z}, style);
        solid.line({x+16,h,z}, {x,h,z}, style);
    };
    for (int h = dim.minY; h <= hi; h += 2) ring(h, h % 8 ? gd::grid : gd::cell);
    for (int dx : {0,16})
        for (int dz : {0,16}) solid.line({x+dx,lo,z+dz}, {x+dx,hi,z+dz}, gd::major);
    front.box({{x,y,z}, {x+16,y+16,z+16}}, gd::section);
    for (int h = dim.minY; h <= hi; h += 16) ring(h, gd::major);
}

void Gizmos::entity(const Game& game, const Entity& e, float partial, const EntityView* view) {
    if (!boxes || &e == hidden) return;
    static const int flags = entityField("Entity.DATA_SHARED_FLAGS_ID");
    const bool local = e.id == game.playerId;
    if ((motion::value<int>(e, flags) & 32) || (local && (game.spectator() || (view && view->invisible)))) return;
    const Shape shape = shapeOf(e.type);
    const bool living = shape == Shape::Living || shape == Shape::Shulker || shape == Shape::Dragon;
    const auto size = local && view ? EntitySize{view->width, view->height, view->eyeHeight} : motion::size(e);
    Double3 at = e.at(partial), delta{};
    for (int i = 0; i < 3; ++i) delta[i] = at[i] - e.pos[i];
    float yaw = living && !local ? (partial == 1 ? e.headYRot : mth::rotLerp(partial, e.oldHeadYRot, e.headYRot)) : e.yaw(partial);
    float pitch = e.pitch(partial);
    Box b = bounds(e.pos, size.width * 0.5, size.height);
    if (shape == Shape::Knot) {
        at = {std::floor(e.pos[0])+0.5, std::floor(e.pos[1])+0.375, std::floor(e.pos[2])+0.5};
        b = bounds(at, size.width * 0.5, size.height);
    } else if (shape == Shape::Frame || shape == Shape::Painting) {
        b = entityBox(e);
        for (int i = 0; i < 3; ++i) at[i] = (b.min[i] + b.max[i]) * 0.5;
        const int dir = std::clamp(e.spawnData, 0, 5);
        yaw = gd::faceYaw[dir];
        pitch = dir == 0 ? 90.0f : dir == 1 ? -90.0f : 0.0f;
        if (shape == Shape::Painting) {
            static const int key = entityField("Painting.DATA_PAINTING_VARIANT_ID");
            if (const auto* id = e.get<std::string>(key)) {
                static const std::string table = "minecraft:painting_variant";
                if (const Nbt* variant = game.registries.value(table, game.registries.id(table, *id))) {
                    const int w = variant->i32("width", 1), h = variant->i32("height", 1);
                    const double x = dir < 4 ? w * 0.5 : 0.03125, z = dir < 4 ? 0.03125 : w * 0.5;
                    b = {{at[0]-x,at[1]-h*0.5,at[2]-z}, {at[0]+x,at[1]+h*0.5,at[2]+z}};
                }
            }
        }
    } else {
        if (shape == Shape::Shulker) b = shulkerBox(e);
        if (shape == Shape::Wind) b.min[1] -= 0.15f, b.max[1] = b.min[1] + size.height;
        shift(b, delta);
    }
    static const RenderType stroke = pipeline("lines", 24), point = pipeline("debug_points", 20);
    if (!opaque) opaque = &lines.submit(Features::Solid, Features::ShapeOutline).vertices(stroke);
    if (!dots) dots = &points.submit(Features::Solid, Features::ShapeOutline).vertices(point);
    const Pen pen{*opaque, eye, viewMatrix};
    pen.box(b, gd::body);
    struct Dot { Float3 p; std::uint32_t color; float width; };
    static_assert(sizeof(Dot) == 20);
    append(*dots, Dot{relative(at, eye), gd::dot.rgba, gd::dot.width});
    if (e.vehicle >= 0) {
        if (const auto* vehicle = game.entities.find(e.vehicle)) {
            const auto seat = std::find(vehicle->passengers.begin(), vehicle->passengers.end(), e.id);
            const auto width = motion::size(*vehicle).width;
            auto p = riderPosition(*vehicle, e, std::size_t(seat - vehicle->passengers.begin()));
            p[1] += mountOffset(e, size.width, width);
            for (int i = 0; i < 3; ++i) p[i] += delta[i];
            pen.box(bounds(p, std::min(width, size.width) / 2, gd::seatHeight), gd::saddle);
        }
    }
    if (living) {
        const double h = b.min[1] + size.eyeHeight;
        b.min[1] = h - gd::eyePad;
        b.max[1] = h + gd::eyePad;
        pen.box(b, gd::eyes);
    }
    if (e.dragon) dragonParts(pen, *e.dragon, partial);
    at[1] += size.eyeHeight;
    pen.arrow(at, viewVector(yaw, pitch));
}

void Gizmos::prepare(RenderContext& gfx) {
    if (previews) prepareBlocks(gfx);
    if (!active) return;
    if (lines.count()) lines.prepare();
    if (points.count()) points.prepare();
}

void Gizmos::draw(Features::Stage stage, gpu::RenderPass& pass, RenderContext& gfx) const {
    if (waiting && (stage == Features::Opaque || stage == Features::Clear)) drawBlocks(pass, gfx, false, stage == Features::Clear);
    if (!active) return;
    if (!lines.empty(stage)) lines.draw(stage, pass, gfx, viewMatrix);
    if (!points.empty(stage)) points.draw(stage, pass, gfx, viewMatrix);
}

void Gizmos::drawTop(RenderContext& gfx, const gpu::Texture& color, const gpu::Texture& worldDepth, const gpu::Texture& lightmap, const gpu::Texture& overlay, bool keepDepth) {
    if (empty(Features::OnTop) && !(waiting >> 2)) return;
    // 후처리가 깊이를 읽을 때만 별도 그림에 그린 뒤 세계 깊이에 합친다.
    if (keepDepth && (!depth || depth->width != color.width || depth->height != color.height))
        depth = gfx.device.createTexture(VK_FORMAT_D32_SFLOAT, color.width, color.height, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    {
        gpu::RenderPass pass(gfx.device, {{&color, {}}}, {keepDepth ? depth.get() : &worldDepth, 0.0f});
        pass.setTexture("Sampler2", lightmap, {true, true, false, false, 1, 0});  // 글자
        if (waiting >> 2) drawAhead(pass, gfx, overlay);
        draw(Features::OnTop, pass, gfx);
    }
    if (keepDepth) {
        gpu::RenderPass pass(gfx.device, {}, {&worldDepth, {}});
        pass.setPipeline(gfx.pipeline("integrate_depth"));
        pass.setTexture("InSampler", *depth, {false,false,false,false,1,0});
        pass.draw(3);
    }
}

}  // namespace mc
