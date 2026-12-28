#include "entity_models.h"
#include "bytes.h"
#include "image.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace mc {
namespace {
float cosFromSin(float s, float angle) {
    const float c = std::sqrt(1 - s * s), a = angle + kPi * 0.5f;
    float b = a - float(int(a / (2 * kPi))) * (2 * kPi);
    if (b < 0) b += 2 * kPi;
    return b >= kPi ? -c : c;
}

// Axis 회전과 Quaternion 회전은 JOML의 반올림 위치가 다르다.
EntityPose& rotateAxis(EntityPose& p, int a, int b, float angle) {
    const float s = float(std::sin(double(angle))), c = cosFromSin(s, angle);
    for (Mat4* m : {&p.pose, &p.normal}) {
        const __m128 x = m->column(a), y = m->column(b);
        m->set(a, _mm_add_ps(Mat4::times(x, c), Mat4::times(y, s))), m->set(b, _mm_add_ps(Mat4::times(x, -s), Mat4::times(y, c)));
    }
    return p;
}

std::string readName(Reader& in) {
    const auto n = in.u16();
    return {reinterpret_cast<const char*>(in.take(n)), n};
}

Float3 vec(Reader& in) { return {in.f32(), in.f32(), in.f32()}; }

void readPart(Reader& in, EntityLayer& layer, int parent, int depth) {
    if (depth > 128 || layer.nodes.size() >= 65536) throw ProtocolError("엔티티 부위 수 초과");
    EntityLayer::Node node;
    node.parent = parent;
    node.name = readName(in);
    node.initial = {in.f32(), in.f32(), in.f32(), in.f32(), in.f32(), in.f32(), in.f32(), in.f32(), in.f32(), in.boolean(), in.boolean()};
    node.cubes.resize(in.u16());
    for (auto& cube : node.cubes) {
        cube.min = vec(in);
        cube.max = vec(in);
        cube.faces.resize(in.u8());
        for (auto& face : cube.faces) {
            face.normal = vec(in);
            for (auto& vertex : face.vertices) vertex = {vec(in), in.f32(), in.f32()};
        }
    }
    const int id = int(layer.nodes.size());
    layer.nodes.push_back(std::move(node));
    for (int n = in.u16(); n > 0; --n) readPart(in, layer, id, depth + 1);
    layer.nodes[id].end = int(layer.nodes.size());
}

// createPartLookup은 직계 자식을 모두 넣고 나서 한 단계씩 내려간다.
void indexChildren(EntityLayer& layer, int parent) {
    int end = layer.nodes[parent].end;
    for (int i = parent + 1; i < end; i = layer.nodes[i].end) layer.index.emplace(layer.nodes[i].name, i);
    for (int i = parent + 1; i < end; i = layer.nodes[i].end) indexChildren(layer, i);
}

int indexOf(const EntityLayer& layer, std::string_view name) {
    const int found = layer.index.find(name);
    if (found < 0) throw std::out_of_range("엔티티 부위 없음 " + std::string(name));
    return found;
}

void renderPart(const EntityModel& model, int id, EntityPose pose, Bytes& out, const QuadWriter& writer, int light, int overlay, std::uint32_t color) {
    const auto& part = model.parts[id];
    if (!part.visible) return;
    const auto& node = model.layer->nodes[id];
    part.apply(pose);
    if (!part.skipDraw) {
        for (const auto& cube : node.cubes) for (const auto& face : cube.faces) {
            const auto n = pose.transformNormal(face.normal);
            for (const auto& v : face.vertices) writer.vertex(out, pose.point(v.pos), color, v.u, v.v, overlay, light, n);
        }
    }
    for (int i = id + 1; i < node.end; i = model.layer->nodes[i].end) renderPart(model, i, pose, out, writer, light, overlay, color);
}
}  // namespace

EntityPose& EntityPose::translate(float x, float y, float z) {
    pose.translate(x, y, z);
    return *this;
}

EntityPose& EntityPose::scale(float x, float y, float z) {
    pose.scale(x, y, z);
    if (std::abs(x) == std::abs(y) && std::abs(y) == std::abs(z)) {
        if (x < 0 || y < 0 || z < 0) normal.scale(std::copysign(1.f, x), std::copysign(1.f, y), std::copysign(1.f, z));
    } else {
        trusted = false;
        normal.scale(1 / x, 1 / y, 1 / z);
    }
    return *this;
}

EntityPose& EntityPose::rotateX(float rad) { return rotateAxis(*this, 1, 2, rad); }
EntityPose& EntityPose::rotateY(float rad) { return rotateAxis(*this, 2, 0, rad); }
EntityPose& EntityPose::rotateZ(float rad) { return rotateAxis(*this, 0, 1, rad); }

EntityPose& EntityPose::rotate(const Quat& q) {
    // JOML의 아핀 회전은 일반 행렬 곱과 덧셈 순서가 다르다.
    const Mat4 r = Mat4::rotation(q);
    pose.turnBy(r);
    normal.turnBy(r);
    return *this;
}

EntityPose& EntityPose::rotateZYX(float z, float y, float x) {
    x *= 0.5f; y *= 0.5f; z *= 0.5f;
    const float sx = float(std::sin(double(x))), sy = float(std::sin(double(y))), sz = float(std::sin(double(z)));
    const float cx = cosFromSin(sx, x), cy = cosFromSin(sy, y), cz = cosFromSin(sz, z);
    return rotate({cy * cz * sx - sy * sz * cx, sy * cz * cx + cy * sz * sx, cy * sz * cx - sy * cz * sx, cy * cz * cx + sy * sz * sx});
}

Float3 EntityPose::point(Float3 v) const {
    // JOML 1.10.9의 중첩 fma는 뒤 항부터 더한다.
    Float3 result;
    const auto* m = pose.m;
    for (int i = 0; i < 3; ++i) result[i] = m[i]*v[0] + (m[i+4]*v[1] + (m[i+8]*v[2] + m[i+12]));
    return result;
}

Float3 EntityPose::transformNormal(Float3 n) const {
    n = normal.direction(n);
    if (!trusted) {
        const float inverse = 1 / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (float& x : n) x *= inverse;
    }
    return n;
}

void EntityPart::apply(EntityPose& p) const {
    if (x || y || z) p.translate(x / 16, y / 16, z / 16);
    if (xRot || yRot || zRot) p.rotateZYX(zRot, yRot, xRot);
    if (xScale != 1 || yScale != 1 || zScale != 1) p.scale(xScale, yScale, zScale);
}

EntityPart& EntityModel::operator[](std::string_view name) { return parts[indexOf(*layer, name)]; }
const EntityPart& EntityModel::operator[](std::string_view name) const { return parts[indexOf(*layer, name)]; }
EntityPart* EntityModel::find(std::string_view name) {
    const int i = layer->index.find(name);
    return i < 0 ? nullptr : &parts[std::size_t(i)];
}

void EntityModel::apply(EntityPose& p, std::string_view name) const {
    const auto applyPath = [&](const auto& self, int id) -> void {
        const int parent = layer->nodes[id].parent;
        if (parent >= 0) self(self, parent);
        parts[id].apply(p);
    };
    applyPath(applyPath, indexOf(*layer, name));
}

void EntityModel::render(Bytes& out, const EntityPose& pose, int light, int overlay, std::uint32_t color) const {
    renderPart(*this, 0, pose, out, QuadWriter(pose.pose), light, overlay, color);
}

const EntityModels& EntityModels::shared(const std::filesystem::path& file) {
    static const EntityModels all = load(file);
    return all;
}

EntityModels EntityModels::load(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("엔티티 모델을 열 수 없음 " + file.u8string());
    Bytes bytes{std::istreambuf_iterator<char>(input), {}};
    Reader header(bytes);
    if (header.i32() != 0x454d3201) throw ProtocolError("엔티티 모델 버전 오류");
    const int size = header.i32();
    if (size <= 0 || size > 64 * 1024 * 1024) throw ProtocolError("엔티티 모델 크기 오류");
    Bytes raw(size);
    if (!inflateZlib(bytes.data() + 8, bytes.size() - 8, raw)) throw ProtocolError("엔티티 모델 압축 오류");
    Reader in(raw);
    EntityModels result;
    for (int n = in.u16(); n > 0; --n) {
        auto& layer = result.layers[readName(in)];
        readPart(in, layer, -1, 0);
        layer.index.emplace("root", 0);
        indexChildren(layer, 0);
        const char* const kLimbs[] = {"head", "body", "right_arm", "left_arm", "right_leg", "left_leg"};
        for (int i = 0; i < 6; i++) layer.limbs[i] = layer.index.find(kLimbs[i]);
        for (auto& node : layer.nodes)
            for (const auto& cube : node.cubes)
                for (const auto& face : cube.faces) {
                    const auto& out = face.normal;
                    const int axis = out[0] != 0 ? 0 : out[1] != 0 ? 1 : 2;
                    if (std::abs(out[0]) + std::abs(out[1]) + std::abs(out[2]) != 1) throw ProtocolError("상자의 면이 축을 따르지 않음");
                    constexpr int kFace[3][2] = {{4, 5}, {0, 1}, {2, 3}};  // Direction: 서 동, 아래 위, 북 남
                    QuadMesh::Face f{};
                    for (int i = 0; i < 4; i++) f.x[i] = face.vertices[i].pos[0], f.y[i] = face.vertices[i].pos[1], f.z[i] = face.vertices[i].pos[2], f.uv[i * 2] = face.vertices[i].u, f.uv[i * 2 + 1] = face.vertices[i].v;
                    f.direction = std::uint8_t(kFace[axis][out[std::size_t(axis)] > 0]);
                    node.mesh.faces.push_back(f);
                }
    }
    for (int n = in.u16(); n > 0; --n) {
        auto& anim = result.animations[readName(in)];
        anim.length = in.f32();
        anim.loop = in.boolean();
        anim.channels.resize(in.u16());
        for (auto& c : anim.channels) {
            c.bone = readName(in);
            c.target = in.u8();
            c.frames.resize(in.u16());
            if (c.frames.empty() || c.target > 2) throw ProtocolError("엔티티 키프레임 오류");
            for (auto& frame : c.frames) frame = {in.f32(), vec(in), vec(in), in.boolean()};
        }
    }
    for (auto& dye : result.colors) for (auto& color : dye) color = std::uint32_t(in.i32());
    if (in.remaining()) throw ProtocolError("엔티티 모델 뒤에 남는 데이터");
    for (const auto& [name, layer] : result.layers) result.quick.emplace(name, &layer);
    return result;
}

bool EntityModels::has(std::string_view layer) const { return quick.find(layer) != quick.end(); }

namespace {

}  // namespace

void ModelPlacement::place(const EntityModel& model, const EntityPose& root) {
    const auto& nodes = model.layer->nodes;
    spots.clear(), spots.reserve(nodes.size()), where.resize(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); i++) {  // 부모가 늘 앞에 있다
        const int parent = nodes[i].parent;
        if (parent >= 0 && model.parts[i].still()) {
            where[i] = where[std::size_t(parent)];
            continue;
        }
        where[i] = int(spots.size());
        spots.push_back({parent >= 0 ? (*this)[parent].pose : root, {}});
        Spot& s = spots.back();
        model.parts[i].apply(s.pose);
        faceNormals(s.pose, s.normals);
    }
}

void EntityModel::submit(Features::Submit& to, const RenderType& type, const ModelPlacement& placed, int light, int overlay, std::uint32_t color, const EntityModels* models, const Float4* uv) const {
    const auto& nodes = layer->nodes;
    std::vector<MeshInstance>* out = nullptr;
    for (std::size_t i = 0; i < nodes.size();) {
        if (!parts[i].visible) {
            i = std::size_t(nodes[i].end);
            continue;
        }
        if (!parts[i].skipDraw && !nodes[i].mesh.faces.empty()) {
            const ModelPlacement::Spot& s = placed[int(i)];
            if (!out) out = &to.meshes(type);
            MeshInstance& m = out->emplace_back();
            m.mesh = uv ? &models->inAtlas(nodes[i].mesh, *uv) : &nodes[i].mesh, m.pose = s.pose.pose, m.light = light, m.overlay = overlay, m.tints[0] = color;
            std::copy_n(s.normals, 6, m.normals);
        }
        i++;
    }
}

void EntityModel::submit(Features::Submit& to, const RenderType& type, const EntityPose& pose, int light, int overlay, std::uint32_t color) const {
    static ModelPlacement placed;
    placed.place(*this, pose);
    submit(to, type, placed, light, overlay, color);
}

const QuadMesh& EntityModels::inAtlas(const QuadMesh& mesh, const Float4& uv) const {
    const auto [it, fresh] = remapped.try_emplace({&mesh, uv});
    if (fresh) {
        it->second.faces = mesh.faces;
        for (QuadMesh::Face& f : it->second.faces)
            for (int i = 0; i < 8; i++) f.uv[i] = mth::lerp(f.uv[i], uv[std::size_t(i % 2)], uv[std::size_t(i % 2 + 2)]);
    }
    return it->second;
}

void faceNormals(const EntityPose& pose, std::uint32_t (&out)[6]) {
    constexpr int kAxis[3] = {4, 0, 2};  // x: 서 동, y: 아래 위, z: 북 남
    for (int a = 0; a < 3; a++) {  // 축에 나란한 법선은 행렬의 한 열이고, 반대쪽은 부호만 다르다
        Float3 n{pose.normal.m[a * 4], pose.normal.m[a * 4 + 1], pose.normal.m[a * 4 + 2]};
        if (!pose.trusted) {
            const float k = 1 / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (float& v : n) v *= k;
        }
        out[kAxis[a] + 1] = packNormal(n);
        out[kAxis[a]] = packNormal({-n[0], -n[1], -n[2]});
    }
}

EntityModel EntityModels::bake(std::string_view layer) const {
    const auto it = quick.find(layer);
    if (it == quick.end()) throw std::out_of_range("엔티티 레이어 없음 " + std::string(layer));
    EntityModel model{it->second, {}};
    model.parts.reserve(model.layer->nodes.size());
    for (const auto& node : model.layer->nodes) model.parts.push_back(node.initial);
    return model;
}

void EntityModels::animate(EntityModel& model, std::string_view animation, float time, float weight) const {
    const auto it = animations.find(animation);
    if (it == animations.end()) throw std::out_of_range("애니메이션 없음 " + std::string(animation));
    const auto& anim = it->second;
    if (anim.loop) time = std::fmod(time, anim.length);
    for (const auto& ch : anim.channels) {
        const auto& frames = ch.frames;
        const auto at = std::lower_bound(frames.begin(), frames.end(), time, [](const Frame& f, float t) { return f.time < t; });
        const int i = std::max(0, int(at - frames.begin()) - 1), last = int(frames.size()) - 1, j = std::min(i + 1, last);
        const auto& a = frames[i];
        const auto& b = frames[j];
        const float t = i == j ? 0 : std::clamp((time - a.time) / (b.time - a.time), 0.f, 1.f);
        Float3 delta;
        for (int k = 0; k < 3; ++k) {
            if (!b.spline) delta[k] = mth::lerp(t, a.post[k], b.pre[k]) * weight;
            else {
                const float p = frames[std::max(i - 1, 0)].post[k], q = a.post[k], r = b.post[k], s = frames[std::min(j + 1, last)].post[k];
                delta[k] = 0.5f * (2*q + (r-p)*t + (2*p-5*q+4*r-s)*t*t + (3*q-p-3*r+s)*t*t*t) * weight;
            }
        }
        auto& part = model[ch.bone];
        if (ch.target == 0) part.x += delta[0], part.y += delta[1], part.z += delta[2];
        if (ch.target == 1) part.xRot += delta[0], part.yRot += delta[1], part.zRot += delta[2];
        if (ch.target == 2) part.xScale += delta[0], part.yScale += delta[1], part.zScale += delta[2];
    }
}
}  // namespace mc
