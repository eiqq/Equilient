#include "block_models.h"

#include "random.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>

namespace mc {

// ---- JOML ----

float JomlMatrix::sin(float r) { return float(std::sin(double(r))); }

float JomlMatrix::cosFromSin(float sin, float angle) {
    constexpr float kHalf = float(3.14159265358979323846 / 2), kFull = float(3.14159265358979323846 * 2), kHalfTurn = float(3.14159265358979323846);
    const float cos = std::sqrt(1.0f - sin * sin), a = angle + kHalf;
    float b = a - float(int(a / kFull)) * kFull;
    if (b < 0) b += kFull;
    return b >= kHalfTurn ? -cos : cos;
}

JomlMatrix JomlMatrix::rotation(int axis, float angle) {
    const float s = sin(angle), c = cosFromSin(s, angle);
    JomlMatrix o;
    if (axis == 0) o.m[5] = c, o.m[6] = s, o.m[9] = -s, o.m[10] = c;
    else if (axis == 1) o.m[0] = c, o.m[2] = -s, o.m[8] = s, o.m[10] = c;
    else o.m[0] = c, o.m[1] = s, o.m[4] = -s, o.m[5] = c;
    o.properties = Affine | Orthonormal;
    return o;
}

JomlMatrix JomlMatrix::rotationZYX(float z, float y, float x) {
    const float sx = sin(x), cx = cosFromSin(sx, x), sy = sin(y), cy = cosFromSin(sy, y), sz = sin(z), cz = cosFromSin(sz, z);
    const float m20 = cz * sy, m21 = sz * sy;
    JomlMatrix o;
    o.m[0] = cz * cy, o.m[1] = sz * cy, o.m[2] = -sy;
    o.m[4] = -sz * cx + m20 * sx, o.m[5] = cz * cx + m21 * sx, o.m[6] = cy * sx;
    o.m[8] = -sz * -sx + m20 * cx, o.m[9] = cz * -sx + m21 * cx, o.m[10] = cy * cx;
    o.properties = Affine | Orthonormal;
    return o;
}

JomlMatrix JomlMatrix::rotation(const Quat& q) {
    const float w2 = q.w * q.w, x2 = q.x * q.x, y2 = q.y * q.y, z2 = q.z * q.z;
    const float zw = q.z * q.w, dzw = zw + zw, xy = q.x * q.y, dxy = xy + xy, xz = q.x * q.z, dxz = xz + xz;
    const float yw = q.y * q.w, dyw = yw + yw, yz = q.y * q.z, dyz = yz + yz, xw = q.x * q.w, dxw = xw + xw;
    JomlMatrix o;
    o.m[0] = w2 + x2 - z2 - y2, o.m[1] = dxy + dzw, o.m[2] = dxz - dyw;
    o.m[4] = -dzw + dxy, o.m[5] = y2 - z2 + w2 - x2, o.m[6] = dyz + dxw;
    o.m[8] = dyw + dxz, o.m[9] = dyz - dxw, o.m[10] = z2 - y2 - x2 + w2;
    o.properties = Affine | Orthonormal;
    return o;
}

const Quat& ItemTransform::turn(bool leftHand) const {
    auto& q = turns[leftHand];
    const float side = leftHand ? -1.0f : 1.0f;
    if (!q) q = JomlMatrix::rotationXYZ(rotation[0] * kDegToRad, side * rotation[1] * kDegToRad, side * rotation[2] * kDegToRad);
    return *q;
}

Quat JomlMatrix::rotationXYZ(float x, float y, float z) {
    const float sx = sin(x * 0.5f), cx = cosFromSin(sx, x * 0.5f), sy = sin(y * 0.5f), cy = cosFromSin(sy, y * 0.5f), sz = sin(z * 0.5f), cz = cosFromSin(sz, z * 0.5f);
    const float cycz = cy * cz, sysz = sy * sz, sycz = sy * cz, cysz = cy * sz;
    return {sx * cycz + cx * sysz, cx * sycz - sx * cysz, cx * cysz + sx * sycz, cx * cycz - sx * sysz};
}

JomlMatrix& JomlMatrix::translate(float x, float y, float z) {
    if (properties & Identity) {
        m[12] = x, m[13] = y, m[14] = z;
        properties = Affine | Translation | Orthonormal;
    } else {
        for (int r = 0; r < 4; r++) m[12 + r] = m[r] * x + (m[4 + r] * y + (m[8 + r] * z + m[12 + r]));
        properties &= ~(Perspective | Identity);
    }
    return *this;
}

JomlMatrix& JomlMatrix::rotate(const Quat& q) {
    const JomlMatrix r = rotation(q);
    if (properties & Identity) return *this = r;
    if (properties & Translation) {
        std::copy_n(r.m, 12, m);
    } else {
        const JomlMatrix l = *this;
        for (int c = 0; c < 3; c++)
            for (int i = 0; i < 4; i++) {
                const float a = l.m[i] * r.m[c * 4], b = l.m[4 + i] * r.m[c * 4 + 1], d = l.m[8 + i] * r.m[c * 4 + 2];
                m[c * 4 + i] = properties & Affine ? (i == 3 ? 0.0f : a + b + d) : a + (b + d);
            }
    }
    properties &= ~(Perspective | Identity | Translation);
    return *this;
}

JomlMatrix& JomlMatrix::scale(float x, float y, float z) {
    const bool one = std::fabs(x) == 1 && std::fabs(y) == 1 && std::fabs(z) == 1;
    if (properties & Identity) {
        m[0] = x, m[5] = y, m[10] = z;
        properties = Affine | (one ? Orthonormal : 0);
        return *this;
    }
    for (int r = 0; r < 4; r++) m[r] *= x, m[4 + r] *= y, m[8 + r] *= z;
    properties &= ~(Perspective | Identity | Translation | (one ? 0 : Orthonormal));
    return *this;
}

JomlMatrix JomlMatrix::operator*(const JomlMatrix& r) const {
    if (properties & Identity) return r;
    if (r.properties & Identity) return *this;
    JomlMatrix o = *this;
    if ((properties & Translation) && (r.properties & Affine)) {
        for (int c = 0; c < 3; c++) std::copy_n(r.m + c * 4, 3, o.m + c * 4);
        for (int i = 0; i < 3; i++) o.m[12 + i] = r.m[12 + i] + m[12 + i];
        o.properties = Affine | (r.properties & Orthonormal);
    } else if (r.properties & Affine) {
        const bool affine = properties & Affine;
        for (int i = 0; i < (affine ? 3 : 4); i++) {
            for (int c = 0; c < 3; c++) o.m[c * 4 + i] = m[i] * r.m[c * 4] + (m[4 + i] * r.m[c * 4 + 1] + m[8 + i] * r.m[c * 4 + 2]);
            o.m[12 + i] = m[i] * r.m[12] + (m[4 + i] * r.m[13] + (m[8 + i] * r.m[14] + m[12 + i]));
        }
        o.properties = affine ? Affine | (properties & r.properties & Orthonormal) : 0;
    } else {
        for (int c = 0; c < 4; c++)
            for (int i = 0; i < 4; i++) o.m[c * 4 + i] = m[i] * r.m[c * 4] + (m[4 + i] * r.m[c * 4 + 1] + (m[8 + i] * r.m[c * 4 + 2] + m[12 + i] * r.m[c * 4 + 3]));
        o.properties = 0;
    }
    return o;
}

JomlMatrix JomlMatrix::invertAffine() const {
    const float m00 = m[0], m01 = m[1], m02 = m[2], m10 = m[4], m11 = m[5], m12 = m[6], m20 = m[8], m21 = m[9], m22 = m[10], m30 = m[12], m31 = m[13], m32 = m[14];
    const float m11m00 = m00 * m11, m10m01 = m01 * m10, m10m02 = m02 * m10, m12m00 = m00 * m12, m12m01 = m01 * m12, m11m02 = m02 * m11;
    const float s = 1.0f / ((m11m00 - m10m01) * m22 + (m10m02 - m12m00) * m21 + (m12m01 - m11m02) * m20);
    const float m10m22 = m10 * m22, m10m21 = m10 * m21, m11m22 = m11 * m22, m11m20 = m11 * m20, m12m21 = m12 * m21, m12m20 = m12 * m20;
    const float m20m02 = m20 * m02, m20m01 = m20 * m01, m21m02 = m21 * m02, m21m00 = m21 * m00, m22m01 = m22 * m01, m22m00 = m22 * m00;
    JomlMatrix o;
    o.m[0] = (m11m22 - m12m21) * s, o.m[1] = (m21m02 - m22m01) * s, o.m[2] = (m12m01 - m11m02) * s;
    o.m[4] = (m12m20 - m10m22) * s, o.m[5] = (m22m00 - m20m02) * s, o.m[6] = (m10m02 - m12m00) * s;
    o.m[8] = (m10m21 - m11m20) * s, o.m[9] = (m20m01 - m21m00) * s, o.m[10] = (m11m00 - m10m01) * s;
    o.m[12] = (m10m22 * m31 - m10m21 * m32 + m11m20 * m32 - m11m22 * m30 + m12m21 * m30 - m12m20 * m31) * s;
    o.m[13] = (m20m02 * m31 - m20m01 * m32 + m21m00 * m32 - m21m02 * m30 + m22m01 * m30 - m22m00 * m31) * s;
    o.m[14] = (m11m02 * m30 - m12m01 * m30 + m12m00 * m31 - m10m02 * m31 + m10m01 * m32 - m11m00 * m32) * s;
    o.properties = Affine;
    return o;
}

void JomlMatrix::determineProperties() {
    properties = 0;
    if (m[3] != 0 || m[7] != 0) return;
    if (m[11] == 0 && m[15] == 1) {
        properties |= Affine;
        if (m[0] == 1 && m[1] == 0 && m[2] == 0 && m[4] == 0 && m[5] == 1 && m[6] == 0 && m[8] == 0 && m[9] == 0 && m[10] == 1) {
            properties |= Translation | Orthonormal;
            if (m[12] == 0 && m[13] == 0 && m[14] == 0) properties |= Identity;
        }
    } else if (m[1] == 0 && m[2] == 0 && m[4] == 0 && m[6] == 0 && m[8] == 0 && m[9] == 0 && m[12] == 0 && m[13] == 0 && m[15] == 0) {
        properties |= Perspective;
    }
}

bool JomlMatrix::isIdentity() {
    if (!(properties & Identity)) {
        const int before = properties;
        determineProperties();
        properties |= before;
    }
    return properties & Identity;
}

Float3 JomlMatrix::position(const Float3& v) const {
    if (properties & Identity) return v;
    if (properties & Translation) return {v[0] + m[12], v[1] + m[13], v[2] + m[14]};
    Float3 o;
    for (std::size_t i = 0; i < 3; i++) o[i] = m[i] * v[0] + (m[4 + i] * v[1] + (m[8 + i] * v[2] + m[12 + i]));
    return o;
}

Float3 JomlMatrix::direction(const Float3& v) const {
    Float3 o;
    for (std::size_t i = 0; i < 3; i++) o[i] = m[i] * v[0] + (m[4 + i] * v[1] + m[8 + i] * v[2]);
    return o;
}

Mat4 JomlMatrix::mat4() const {
    Mat4 o;
    std::copy_n(m, 16, o.m);
    return o;
}

// ---- 모델 json (CuboidModel) ----

struct Models::Material {
    std::string sprite;
    bool forceTranslucent = false;
};

namespace {

constexpr float kDegrees = float(3.14159265358979323846 / 180.0);
constexpr const char* kDirectionNames[] = {"down", "up", "north", "south", "west", "east"};
constexpr float kNormals[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
constexpr const char *kMissingSprite = "minecraft:missingno", *kMissingModel = "minecraft:builtin/missing", *kGeneratedModel = "minecraft:builtin/generated";

struct Face {
    int facing = 0, cull = -1, tint = -1, rotation = 0;
    std::string texture;
    bool hasUv = false;
    std::array<float, 4> uv{};  // minU, minV, maxU, maxV (0~16)
};

struct Element {
    Float3 from{}, to{};
    std::vector<Face> faces;  // 방향 번호 순
    bool rotated = false;
    Float3 origin{};
    JomlMatrix transform;
    std::optional<Direction> shade;
    int lightEmission = 0;
};

int directionByName(std::string_view name) {
    for (int i = 0; i < 6; i++)
        if (name == kDirectionNames[i]) return i;
    return -1;
}

// 모델 json 은 codec 이 아니라 Gson 으로 읽어서 조금 더 너그럽다: 글자 자리에 숫자가 와도 되고, null 은 "없음"이 아니라 오류다
std::string text(const Json& j) {
    if (j.is(Json::Type::Bool)) return j.boolean() ? "true" : "false";
    if (j.is(Json::Type::Number)) return std::to_string(codec::i32(j));
    return j.string();
}

bool truth(const Json& j) {
    if (j.is(Json::Type::Bool)) return j.boolean();
    std::string s = text(j);
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
    return s == "true";
}

Float3 vector(const Json& j) {
    const auto& v = j.items();
    if (v.size() != 3) throw JsonError("숫자가 3개여야 함");
    return {v[0].f32(), v[1].f32(), v[2].f32()};
}

Face parseFace(const Json& j, int facing) {
    j.fields();
    Face f;
    f.facing = facing;
    if (const Json* c = j.find("cullface")) f.cull = directionByName(text(*c));
    if (const Json* t = j.find("tintindex")) f.tint = codec::i32(*t);
    f.texture = text(j.at("texture"));
    if (const Json* uv = j.find("uv")) {
        const auto& v = uv->items();
        if (v.size() != 4) throw JsonError("uv 는 숫자 4개");
        f.hasUv = true;
        for (std::size_t i = 0; i < 4; i++) f.uv[i] = v[i].f32();
    }
    if (const Json* r = j.find("rotation")) {
        const int degrees = (codec::i32(*r) % 360 + 360) % 360;
        if (degrees % 90 != 0) throw JsonError("면의 rotation 은 90도 단위");
        f.rotation = degrees / 90;
    }
    return f;
}

void parseRotation(const Json& j, Element& e) {
    j.fields();
    e.rotated = true;
    e.origin = vector(j.at("origin"));
    for (float& v : e.origin) v *= 0.0625f;
    if (j.find("axis") || j.find("angle")) {
        std::string axis = text(j.at("axis"));
        if (axis.size() == 1 && axis[0] >= 'A' && axis[0] <= 'Z') axis[0] = char(axis[0] + 32);
        if (axis != "x" && axis != "y" && axis != "z") throw JsonError("모르는 회전축: " + axis);
        if (const float angle = j.at("angle").f32(); angle != 0) e.transform = JomlMatrix::rotation(axis[0] - 'x', angle * kDegrees);
    } else {
        if (!j.find("x") && !j.find("y") && !j.find("z")) throw JsonError("회전값이 없음");
        const float x = j.f32("x", 0), y = j.f32("y", 0), z = j.f32("z", 0);
        e.transform = JomlMatrix::rotationZYX(z * kDegrees, y * kDegrees, x * kDegrees);
    }
    const Json* rescale = j.find("rescale");
    if (rescale && truth(*rescale) && !e.transform.isIdentity()) {
        float s[3];
        for (int i = 0; i < 3; i++) {
            const Float3 v = e.transform.direction({float(i == 0), float(i == 1), float(i == 2)});
            s[i] = 1.0f / std::max(std::max(std::fabs(v[0]), std::fabs(v[1])), std::fabs(v[2]));
        }
        e.transform.scale(s[0], s[1], s[2]);
    }
}

Element parseElement(const Json& j) {
    j.fields();
    Element e;
    for (auto [key, to] : {std::pair{"from", &e.from}, std::pair{"to", &e.to}}) {
        *to = vector(j.at(key));
        for (const float v : *to)
            if (v < -16.0f || v > 32.0f) throw JsonError("from, to 는 -16~32");
    }
    if (const Json* r = j.find("rotation")) parseRotation(*r, e);
    std::array<std::optional<Face>, 6> faces;
    for (const auto& [name, face] : j.at("faces").fields()) {
        const int facing = directionByName(name);
        if (facing < 0) throw JsonError("모르는 방향: " + name);
        faces[std::size_t(facing)] = parseFace(face, facing);
    }
    for (auto& f : faces)
        if (f) e.faces.push_back(std::move(*f));
    if (e.faces.empty()) throw JsonError("면이 없음");
    if (const Json* s = j.find("shade_direction_override")) {
        const int d = directionByName(text(*s));
        if (d < 0) throw JsonError("모르는 방향: " + text(*s));
        e.shade = Direction(d);
    }
    if (const Json* l = j.find("light_emission")) {
        e.lightEmission = codec::i32(*l);
        if (e.lightEmission < 0 || e.lightEmission > 15) throw JsonError("light_emission 은 0~15");
    }
    return e;
}

ItemTransform parseTransform(const Json& j) {
    j.fields();
    const auto clamp = [](Float3 v, float limit) {
        for (float& f : v) f = f < -limit ? -limit : std::min(f, limit);
        return v;
    };
    ItemTransform t;
    t.present = true;
    if (const Json* r = j.find("rotation")) t.rotation = vector(*r);
    if (const Json* p = j.find("translation")) {
        t.translation = vector(*p);
        for (float& f : t.translation) f *= 0.0625f;
        t.translation = clamp(t.translation, 5);
    }
    if (const Json* s = j.find("scale")) t.scale = clamp(vector(*s), 4);
    return t;
}

// ---- 면 굽기 (FaceBakery, BlockModelRotation, BlockMath) ----

int nearest(const Float3& v) {  // Direction.getApproximateNearest
    int best = int(Direction::North);
    float highest = MC >= 260400 ? -1e38f : 1.4e-45f;  // 26.4 부터는 -무한대에서 시작한다: 길이가 0 이면 북쪽이 아니라 아래
    for (int i = 0; i < 6; i++)
        if (const float dot = v[0] * kNormals[i][0] + v[1] * kNormals[i][1] + v[2] * kNormals[i][2]; dot > highest) highest = dot, best = i;
    return best;
}

struct ModelState {
    JomlMatrix transform;
    bool identity = true;
    std::array<int, 6> cull{};             // 돌린 뒤의 방향
    std::array<JomlMatrix, 6> uvLocked{};  // 면마다 uv 를 되돌리는 행렬
};

const ModelState& modelState(int rotation) {
    static const std::array<ModelState, 64> kStates = [] {
        std::array<JomlMatrix, 6> toGlobal, toLocal;
        const float quarter = float(3.14159265358979323846 / 2);
        const auto around = [](int axis, float angle) {
            const float s = JomlMatrix::sin(angle * 0.5f), c = JomlMatrix::cosFromSin(s, angle * 0.5f);
            return JomlMatrix::rotation(axis == 0 ? Quat{s, 0, 0, c} : Quat{0, s, 0, c});
        };
        toGlobal[int(Direction::East)] = around(1, quarter), toGlobal[int(Direction::West)] = around(1, -quarter);
        toGlobal[int(Direction::North)] = around(1, float(3.14159265358979323846));
        toGlobal[int(Direction::Up)] = around(0, -quarter), toGlobal[int(Direction::Down)] = around(0, quarter);
        for (std::size_t i = 0; i < 6; i++)
            if (i != std::size_t(Direction::South)) toLocal[i] = toGlobal[i].invertAffine();
        std::array<ModelState, 64> out;
        for (int r = 0; r < 64; r++) {
            // x 를 먼저 돌리고 y, z. 90도마다 x: (x, z, -y), y: (-z, y, x), z: (y, -x, z)
            int axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // [행][열]
            const auto turn = [&](int times, int a, int b, bool negateFirst) {
                for (; times > 0; times--)
                    for (int c = 0; c < 3; c++) {
                        const int was = axes[a][c];
                        axes[a][c] = negateFirst ? -axes[b][c] : axes[b][c], axes[b][c] = negateFirst ? was : -was;
                    }
            };
            turn(r & 3, 1, 2, false), turn(r >> 2 & 3, 0, 2, true), turn(r >> 4 & 3, 0, 1, false);
            ModelState& s = out[std::size_t(r)];
            for (int row = 0; row < 3; row++)
                for (int c = 0; c < 3; c++) s.transform.m[c * 4 + row] = float(axes[row][c]), s.identity &= axes[row][c] == int(row == c);
            if (!s.identity) s.transform.properties = JomlMatrix::Affine;
            for (std::size_t i = 0; i < 6; i++) {
                s.cull[i] = nearest(s.transform.direction({kNormals[i][0], kNormals[i][1], kNormals[i][2]}));
                if (s.identity) continue;
                const JomlMatrix action = s.transform * toGlobal[i];
                s.uvLocked[i] = (toLocal[std::size_t(nearest(action.direction({0, 0, 1})))] * action).invertAffine();
                s.uvLocked[i].isIdentity();
            }
        }
        return out;
    }();
    return kStates[std::size_t(rotation)];
}

// 꼭짓점마다 min(0~2), max(3~5) 가운데 어느 좌표를 쓰는가 (FaceInfo)
constexpr int kCorners[6][4][3] = {{{0, 1, 5}, {0, 1, 2}, {3, 1, 2}, {3, 1, 5}}, {{0, 4, 2}, {0, 4, 5}, {3, 4, 5}, {3, 4, 2}}, {{3, 4, 2}, {3, 1, 2}, {0, 1, 2}, {0, 4, 2}},
                                   {{0, 4, 5}, {0, 1, 5}, {3, 1, 5}, {3, 4, 5}}, {{0, 4, 2}, {0, 1, 2}, {0, 1, 5}, {0, 4, 5}}, {{3, 4, 5}, {3, 1, 5}, {3, 1, 2}, {3, 4, 2}}};

void recalculateWinding(Quad& q) {
    float bounds[6] = {999, 999, 999, -999, -999, -999};
    for (const auto& p : q.pos)
        for (int i = 0; i < 3; i++) bounds[i] = std::min(bounds[i], p[i]), bounds[3 + i] = std::max(bounds[3 + i], p[i]);
    for (int v = 0; v < 4; v++) {
        const auto& corner = kCorners[int(q.direction)][v];
        int found = v;
        while (found < 4 && !(q.pos[found][0] == bounds[corner[0]] && q.pos[found][1] == bounds[corner[1]] && q.pos[found][2] == bounds[corner[2]])) found++;
        if (found == 4) throw std::runtime_error("면의 꼭짓점을 맞출 수 없음");
        if (found != v) std::swap(q.pos[found], q.pos[v]), std::swap(q.uv[found], q.uv[v]);
    }
}

Quad bakeQuad(const Float3& from, const Float3& to, const std::array<float, 4>& uv, int uvRotation, int facing, const ModelState& state, bool uvLock, const Element* rotated, const Sprite& sprite) {
    Quad q;
    q.sprite = &sprite;
    const float extent[6] = {from[0], from[1], from[2], to[0], to[1], to[2]};
    const JomlMatrix* uvTransform = uvLock && !(state.uvLocked[std::size_t(facing)].properties & JomlMatrix::Identity) ? &state.uvLocked[std::size_t(facing)] : nullptr;
    for (int i = 0; i < 4; i++) {
        Float3 p;
        for (std::size_t a = 0; a < 3; a++) p[a] = extent[kCorners[facing][i][a]] * 0.0625f;
        if (rotated) {
            for (std::size_t a = 0; a < 3; a++) p[a] -= rotated->origin[a];
            p = rotated->transform.position(p);
            for (std::size_t a = 0; a < 3; a++) p[a] += rotated->origin[a];
        }
        if (!state.identity) {
            for (float& v : p) v -= 0.5f;
            p = state.transform.position(p);
            for (float& v : p) v += 0.5f;
        }
        std::copy_n(p.data(), 3, q.pos[i]);
        const int corner = (i + uvRotation) % 4;
        float u = (corner == 0 || corner == 1 ? uv[0] : uv[2]) / 16.0f, v = (corner == 0 || corner == 3 ? uv[1] : uv[3]) / 16.0f;
        if (uvTransform) {
            const Float3 t = uvTransform->position({u - 0.5f, v - 0.5f, 0});
            u = t[0] + 0.5f, v = t[1] + 0.5f;
        }
        q.uv[i][0] = sprite.u(u), q.uv[i][1] = sprite.v(v);
    }
    const float ax = q.pos[1][0] - q.pos[0][0], ay = q.pos[1][1] - q.pos[0][1], az = q.pos[1][2] - q.pos[0][2];
    const float bx = q.pos[2][0] - q.pos[0][0], by = q.pos[2][1] - q.pos[0][1], bz = q.pos[2][2] - q.pos[0][2];
    float n[3] = {ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx};
    const float scalar = 1.0f / std::sqrt(n[0] * n[0] + (n[1] * n[1] + n[2] * n[2]));
    for (float& f : n) f *= scalar;
    int best = -1;
    if (std::isfinite(n[0]) && std::isfinite(n[1]) && std::isfinite(n[2])) {
        float closest = 0;
        for (int d = 0; d < 6; d++)
            if (const float dot = n[0] * kNormals[d][0] + (n[1] * kNormals[d][1] + n[2] * kNormals[d][2]); dot > closest) closest = dot, best = d;
    }
    q.direction = best < 0 ? Direction::Up : Direction(best);
    if (!rotated && best >= 0) recalculateWinding(q);
    return q;
}

Layer layerOf(Transparency t) { return t.translucent ? Layer::Translucent : t.transparent ? Layer::Cutout : Layer::Solid; }

// layerN 그림을 두께 1칸으로 세운다 (ItemModelGenerator)
void bakeLayer(const Sprite& sprite, int layer, const ModelState& state, bool uvLock, std::vector<Quad>& out) {
    const auto add = [&](const Float3& from, const Float3& to, const std::array<float, 4>& uv, Direction facing) {
        Quad q = bakeQuad(from, to, uv, 0, int(facing), state, uvLock, nullptr, sprite);
        q.layer = layerOf(sprite.transparency), q.tintIndex = layer;
        out.push_back(q);
    };
    constexpr float inset = MC >= 260400 ? 0.01f : 0;  // 26.4 는 앞뒤 면이 옆면보다 0.01 안쪽에 있다
    add({0, 0, 7.5f + inset}, {16, 16, 8.5f - inset}, {0, 0, 16, 16}, Direction::South);
    add({0, 0, 7.5f + inset}, {16, 16, 8.5f - inset}, {16, 0, 0, 16}, Direction::North);

    const int w = sprite.width, h = sprite.height;
    const float sx = 16.0f / float(w), sy = 16.0f / float(h);
    const std::vector<int> frames = sprite.uniqueFrames();
    const auto clear = [&](int frame, int x, int y) { return x < 0 || y < 0 || x >= w || y >= h || sprite.clearAt(frame, x, y); };
#if MC >= 260400  // 이어진 변을 한 면으로 잇고, 층마다 0.001 씩 바깥으로 민다. 프레임마다 모은 면을 합친다 (getSideFaces)
    const float gap = 0.001f * float(layer), z0 = 7.5f - gap, z1 = 8.5f + gap;
    std::set<std::array<int, 4>> sides;  // 위 아래 왼쪽 오른쪽, 줄, 시작, 끝
    for (const int f : frames)
        for (int side = 0; side < 4; side++)
            for (int line = 0; line < (side < 2 ? h : w); line++)
                for (int i = 0, length = side < 2 ? w : h, start = -1; i <= length; i++) {
                    const int x = side < 2 ? i : line, y = side < 2 ? line : i;
                    const bool edge = i < length && !clear(f, x, y) && clear(f, x + (side == 3) - (side == 2), y + (side == 1) - (side == 0));
                    if (edge && start < 0) start = i;
                    if (!edge && start >= 0) sides.insert({side, line, start, i - 1}), start = -1;
                }
    for (const auto& [side, line, first, last] : sides) {
        const float a0 = float(first), a1 = float(last), b = float(line);
        if (side < 2) {
            const float x0 = a0 * sx, x1 = (a1 + 1) * sx, y = 16.0f - (side == 0 ? b * sy - gap : (b + 1) * sy + gap);
            add({x0, y, z0}, {x1, y, z1}, {(a0 + 0.01f) * sx, (b + 0.01f) * sy, (a1 + 1.0f - 0.01f) * sx, (b + 1.0f - 0.01f) * sy}, side == 0 ? Direction::Up : Direction::Down);
        } else {
            const float x = side == 2 ? b * sx - gap : (b + 1) * sx + gap, y0 = 16.0f - a0 * sy, y1 = 16.0f - (a1 + 1) * sy;
            add({x, y0, z0}, {x, y1, z1}, {(b + 0.01f) * sx, (a1 + 1.0f - 0.01f) * sy, (b + 1.0f - 0.01f) * sx, (a0 + 0.01f) * sy}, side == 2 ? Direction::East : Direction::West);
        }
    }
#else
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            bool up = false, down = false, left = false, right = false;
            for (const int f : frames) {
                if (clear(f, x, y)) continue;
                up |= clear(f, x, y - 1), down |= clear(f, x, y + 1), left |= clear(f, x - 1, y), right |= clear(f, x + 1, y);
            }
            const float px = float(x), py = float(y);
            const float u0 = (px + 0.1f) * sx, u1 = (px + 1.0f - 0.1f) * sx, near = py + 0.1f, far = py + 1.0f - 0.1f;
            const float x0 = px * sx, x1 = (px + 1) * sx, y0 = 16.0f - py * sy, y1 = 16.0f - (py + 1) * sy;
            if (up) add({x0, y0, 7.5f}, {x1, y0, 8.5f}, {u0, near * sy, u1, far * sy}, Direction::Up);
            if (down) add({x0, y1, 7.5f}, {x1, y1, 8.5f}, {u0, near * sy, u1, far * sy}, Direction::Down);
            if (left) add({x0, y0, 7.5f}, {x0, y1, 8.5f}, {u0, far * sy, u1, near * sy}, Direction::East);
            if (right) add({x1, y0, 7.5f}, {x1, y1, 8.5f}, {u0, far * sy, u1, near * sy}, Direction::West);
        }
#endif
}

}  // namespace

struct Models::Model {
    struct Slot { std::string reference; Material material; };  // reference 가 있으면 다른 칸을 가리킨다

    std::optional<std::vector<Element>> elements;
    bool generated = false;
    std::optional<bool> ambientOcclusion, sideLit;
    std::array<ItemTransform, 10> display;
    std::map<std::string, Slot> textures;
    std::string parentId;
    const Model* parent = nullptr;
    bool valid = false;  // 부모를 따라가면 끝이 있다
    mutable std::once_flag itemOnce;
    mutable std::exception_ptr itemError;  // 못 구운 것도 기억한다. 원본 그림을 버린 뒤에 다시 물어 온다 (Baked)
    mutable std::shared_ptr<const ItemGeometry> item;

    void parse(const Json& j) {
        j.fields();
        if (const Json* e = j.find("elements")) {
            elements.emplace();
            for (const Json& one : e->items()) elements->push_back(parseElement(one));
        }
        if (const Json* p = j.find("parent"))
            if (const std::string name = text(*p); !name.empty()) parentId = codec::id(name);
        if (const Json* t = j.find("textures"))
            for (const auto& [slot, value] : t->fields()) {
                if (t->find(slot) != &value) continue;  // 같은 칸이 두 번이면 뒤의 것만 본다 (JsonObject.add)
                Slot s;
                if (value.is(Json::Type::String)) {
                    if (value.string().empty()) throw JsonError("그림 이름이 빔");
                    if (value.string()[0] == '#') s.reference = value.string();
                    else s.material.sprite = codec::id(value);
                } else {
                    s.material.sprite = codec::id(codec::at(value, "sprite"));
                    if (const Json* f = codec::find(value, "force_translucent")) s.material.forceTranslucent = f->boolean();
                }
                textures[slot] = std::move(s);
            }
        if (const Json* a = j.find("ambientocclusion")) ambientOcclusion = truth(*a);
        if (const Json* g = j.find("gui_light")) {
            const std::string name = text(*g);
            if (name != "front" && name != "side") throw JsonError("모르는 gui_light: " + name);
            sideLit = name == "side";
        }
        if (const Json* d = j.find("display")) {
            d->fields();
            for (std::size_t i = 1; i < display.size(); i++)
                if (const Json* t = d->find(kItemDisplayContexts[i])) display[i] = parseTransform(*t);
            for (const std::size_t left : {std::size_t(1), std::size_t(3)})
                if (!display[left].present) display[left] = display[left + 1];
        }
    }

    template <class F>
    const Model* findUp(F has) const {  // 자신부터 부모 쪽으로 처음 맞는 것
        const Model* m = this;
        while (m && !has(*m)) m = m->parent;
        return m;
    }

    const Material* material(std::string name) const {  // TextureSlots.getMaterial. 못 찾으면 nullptr
        if (name.empty()) throw std::runtime_error("그림 칸 이름이 빔");
        if (name[0] == '#') name.erase(0, 1);
        for (int steps = 0; steps < 256; steps++) {
            const Model* owner = findUp([&](const Model& m) { return m.textures.count(name) != 0; });
            if (!owner) return nullptr;
            const Slot& s = owner->textures.at(name);
            if (s.reference.empty()) return &s.material;
            name = s.reference.substr(1);
        }
        return nullptr;  // 서로 가리킨다
    }
};

Models::Models(const Resources& resources, const Atlas& blocks, const Atlas& items) : blocks(blocks), items(items) {
    missing = std::make_unique<Model>();
    missing->valid = true;
    missing->textures["particle"].reference = "#missingno";
    missing->textures["missingno"].material.sprite = kMissingSprite;
    Element cube;
    cube.to = {16, 16, 16};
    for (int d = 0; d < 6; d++) cube.faces.push_back({d, d, -1, 0, "missingno", true, {0, 0, 16, 16}});
    missing->elements.emplace().push_back(cube);
    generated = std::make_unique<Model>();
    generated->valid = generated->generated = true;
    generated->sideLit = false;
    generated->textures["particle"].reference = "#layer0";

    const std::vector<std::string> files = resources.list("models", ".json");
    std::vector<std::unique_ptr<Model>> parsed(files.size());
    parallelFor(files.size(), [&](std::size_t i) {
        auto model = std::make_unique<Model>();
        try {
            model->parse(Json::first(resources.read(files[i]).value_or("")));
        } catch (const JsonError&) {
            return;  // 바닐라도 이 파일만 없는 것으로 친다
        }
        parsed[i] = std::move(model);
    });
    for (std::size_t i = 0; i < files.size(); i++)
        if (parsed[i]) {
            const auto [ns, path] = splitId(files[i]);
            all.emplace(ns + ":" + path.substr(7, path.size() - 12), std::move(parsed[i]));
        }
    for (const auto& [id, model] : all) {
        if (model->parentId.empty()) continue;
        const auto found = all.find(model->parentId);
        model->parent = model->parentId == kMissingModel ? missing.get() : model->parentId == kGeneratedModel ? generated.get() : found == all.end() ? missing.get() : found->second.get();
    }
    for (const auto& [id, model] : all) {
        std::size_t steps = 0;
        const Model* m = model.get();
        while (m->parent && steps++ <= all.size()) m = m->parent;
        model->valid = !m->parent;
    }
    missingPart = std::make_shared<const ModelPart>(bakePart(*missing, 0, false));
    missingGeometry = std::make_shared<const ItemGeometry>(bakeItem(*missing, true));
}

Models::~Models() = default;

const Models::Model& Models::get(const std::string& id) const {
    if (id == kGeneratedModel) return *generated;
    const auto it = all.find(id);
    return id == kMissingModel || it == all.end() || !it->second->valid ? *missing : *it->second;
}

const Sprite& Models::sprite(const Material& material) const {
    if (material.sprite == kMissingSprite) return blocks.missing();
    if (const Sprite* s = items.get(material.sprite)) return *s;  // 아이템 아틀라스가 먼저다
    return blocks.find(material.sprite);
}

void Models::bake(const Model& model, int rotation, bool uvLock, std::vector<Quad> (&faces)[7]) const {
    const ModelState& state = modelState(rotation);
    const Model* shape = model.findUp([](const Model& m) { return m.generated || m.elements; });
    if (!shape) return;
    if (shape->generated) {
        for (int layer = 0; layer < 5; layer++) {
            const Material* m = model.material("layer" + std::to_string(layer));
            if (!m) break;
            bakeLayer(sprite(*m), layer, state, uvLock, faces[6]);
        }
        return;
    }
    for (const Element& e : *shape->elements) {
        const bool flat[3] = {e.from[0] == e.to[0], e.from[1] == e.to[1], e.from[2] == e.to[2]};
        for (const Face& f : e.faces) {
            const int axis = f.facing < 2 ? 1 : f.facing < 4 ? 2 : 0;
            if ((flat[0] && axis != 0) || (flat[1] && axis != 1) || (flat[2] && axis != 2)) continue;  // 납작한 상자는 넓은 두 면만
            const Material* m = model.material(f.texture);
            const Sprite& s = m ? sprite(*m) : blocks.missing();
            std::array<float, 4> uv = f.uv;
            if (!f.hasUv) {
                const Float3 &a = e.from, &b = e.to;
                switch (Direction(f.facing)) {
                    case Direction::Down: uv = {a[0], 16.0f - b[2], b[0], 16.0f - a[2]}; break;
                    case Direction::Up: uv = {a[0], a[2], b[0], b[2]}; break;
                    case Direction::North: uv = {16.0f - b[0], 16.0f - b[1], 16.0f - a[0], 16.0f - a[1]}; break;
                    case Direction::South: uv = {a[0], 16.0f - b[1], b[0], 16.0f - a[1]}; break;
                    case Direction::West: uv = {a[2], 16.0f - b[1], b[2], 16.0f - a[1]}; break;
                    case Direction::East: uv = {16.0f - b[2], 16.0f - b[1], 16.0f - a[2], 16.0f - a[1]}; break;
                }
            }
            const Layer layer = m && m->forceTranslucent ? Layer::Translucent
                                                         : layerOf(s.transparencyIn(std::min(uv[0], uv[2]) / 16.0f, std::min(uv[1], uv[3]) / 16.0f, std::max(uv[0], uv[2]) / 16.0f, std::max(uv[1], uv[3]) / 16.0f));
            Quad q = bakeQuad(e.from, e.to, uv, f.rotation, f.facing, state, uvLock, e.rotated ? &e : nullptr, s);
            q.layer = layer, q.tintIndex = f.tint, q.shadeDirection = e.shade, q.lightEmission = e.lightEmission;
            faces[f.cull < 0 ? 6 : state.cull[std::size_t(f.cull)]].push_back(q);
        }
    }
}

ModelPart Models::bakePart(const Model& model, int rotation, bool uvLock) const {
    ModelPart part;
    const Model* ao = model.findUp([](const Model& m) { return m.ambientOcclusion.has_value(); });
    part.ambientOcclusion = ao ? *ao->ambientOcclusion : true;
    const Material* particle = model.material("particle");
    part.particle = particle ? &sprite(*particle) : &blocks.missing();
    bake(model, rotation, uvLock, part.faces);
    return part;
}

std::shared_ptr<const ModelPart> Models::block(const std::string& id, int rotation, bool uvLock) const {
    auto part = std::make_shared<const ModelPart>(bakePart(get(id), rotation, uvLock));
    for (const auto& face : part->faces)
        for (const Quad& q : face)
            if (q.sprite->atlas != blocks.id) return missingPart;  // 블록은 블록 아틀라스만 쓸 수 있다
    return part;
}

ItemGeometry Models::bakeItem(const Model& model, bool quads) const {
    ItemGeometry out;
    std::vector<Quad> faces[7];
    if (quads) bake(model, 0, false, faces);
    for (const int i : {6, 2, 3, 5, 4, 1, 0}) out.quads.insert(out.quads.end(), faces[i].begin(), faces[i].end());
    for (const Quad& q : out.quads) {
        if (q.sprite->atlas != out.quads[0].sprite->atlas) throw std::runtime_error("한 모델이 두 아틀라스를 씀");
        out.animated |= !q.sprite->frames.empty();
    }
    const Model* light = model.findUp([](const Model& m) { return m.sideLit.has_value(); });
    out.usesBlockLight = light ? *light->sideLit : true;
    const Material* particle = model.material("particle");
    out.particle = particle ? &sprite(*particle) : &blocks.missing();
    for (std::size_t i = 1; i < out.display.size(); i++)
        if (const Model* owner = model.findUp([&](const Model& m) { return m.display[i].present; })) out.display[i] = owner->display[i];
    return out;
}

std::shared_ptr<const ItemGeometry> Models::item(const std::string& id) const {
    const Model& model = get(id);
    if (&model == missing.get()) return missingGeometry;
    std::call_once(model.itemOnce, [&] {
        try { model.item = std::make_shared<const ItemGeometry>(bakeItem(model, true)); }
        catch (...) { model.itemError = std::current_exception(); }
    });
    if (model.itemError) std::rethrow_exception(model.itemError);
    return model.item;
}

std::shared_ptr<const ItemGeometry> Models::itemBase(const std::string& id) const { return std::make_shared<const ItemGeometry>(bakeItem(get(id), false)); }

// ---- blockstates/*.json (BlockStateModelDispatcher, VariantSelector, multipart) ----

namespace {

struct Block {
    int first = 0;  // 첫 상태 번호
    std::vector<std::string> properties;
    std::vector<std::vector<std::string>> values;  // [속성]
    std::vector<std::vector<int>> states;          // [상태][속성] -> 값 번호

    int property(std::string_view name) const {
        const auto it = std::find(properties.begin(), properties.end(), name);
        return it == properties.end() ? -1 : int(it - properties.begin());
    }
    int value(int property, std::string_view name) const {
        const auto& v = values[std::size_t(property)];
        const auto it = std::find(v.begin(), v.end(), name);
        return it == v.end() ? -1 : int(it - v.begin());
    }
    void add(std::string_view assignments) {  // "a=b,c=d"
        std::vector<int> state;
        while (!assignments.empty()) {
            const std::string_view one = assignments.substr(0, assignments.find(','));
            assignments.remove_prefix(std::min(assignments.size(), one.size() + 1));
            const auto eq = one.find('=');
            int p = property(one.substr(0, eq));
            if (p < 0) p = int(properties.size()), properties.emplace_back(one.substr(0, eq)), values.emplace_back();
            int v = value(p, one.substr(eq + 1));
            if (v < 0) v = int(values[std::size_t(p)].size()), values[std::size_t(p)].emplace_back(one.substr(eq + 1));
            state.push_back(v);
        }
        states.push_back(std::move(state));
    }
};

struct Variant {
    std::string model;
    int rotation = 0, weight = 1;
    bool uvLock = false;
};

struct Apply {
    std::vector<Variant> variants;
    bool weighted = false;
};

Variant parseVariant(const Json& j) {
    Variant v;
    v.model = codec::id(codec::at(j, "model"));
    for (const auto& [key, shift] : {std::pair{"x", 0}, std::pair{"y", 2}, std::pair{"z", 4}})
        if (const Json* r = codec::find(j, key)) {
            const int degrees = (codec::i32(*r) % 360 + 360) % 360;
            if (degrees % 90 != 0) throw JsonError("회전은 90도 단위");
            v.rotation |= degrees / 90 << shift;
        }
    if (const Json* u = codec::find(j, "uvlock")) v.uvLock = u->boolean();
    return v;
}

Apply parseApply(const Json& j) {
    Apply a;
    a.weighted = j.is(Json::Type::Array);
    if (!a.weighted) return a.variants.push_back(parseVariant(j)), a;
    for (const Json& one : j.items()) {
        a.variants.push_back(parseVariant(one));
        if (const Json* w = codec::find(one, "weight")) a.variants.back().weight = codec::atLeast(*w, 1);
    }
    if (a.variants.empty()) throw JsonError("고를 모델이 없음");
    return a;
}

struct Condition {
    enum Kind { All, Any, Is } kind = All;
    std::vector<Condition> terms;
    std::string property, value;  // Is
    bool negated = false;
    int propertyIndex = 0, valueIndex = 0;

    static Condition parse(const Json& j) {
        const auto& fields = j.fields();
        if (fields.empty()) throw JsonError("조건이 빔");
        Condition c;
        if (fields.size() == 1 && (fields[0].first == "OR" || fields[0].first == "AND") && fields[0].second.is(Json::Type::Array)) {
            c.kind = fields[0].first == "OR" ? Any : All;
            for (const Json& t : fields[0].second.items()) c.terms.push_back(parse(t));
            return c;
        }
        for (const auto& [name, value] : fields) {
            std::string rest = value.is(Json::Type::Bool) || value.is(Json::Type::Number) ? text(value) : value.string();
            Condition any;
            any.kind = Any;
            for (bool more = true; more;) {
                const auto bar = rest.find('|');
                Condition is;
                is.kind = Is, is.property = name, is.value = rest.substr(0, bar);
                if (!is.value.empty() && is.value[0] == '!') is.negated = true, is.value.erase(0, 1);
                if (is.value.empty()) throw JsonError("조건 값이 빔");
                any.terms.push_back(std::move(is));
                more = bar != std::string::npos;
                if (more) rest.erase(0, bar + 1);
            }
            c.terms.push_back(std::move(any));
        }
        return c;
    }

    void resolve(const Block& block) {  // 없는 속성이나 값이면 예외. 바닐라는 이 블록의 정의를 통째로 버린다
        for (Condition& t : terms) t.resolve(block);
        if (kind != Is) return;
        propertyIndex = block.property(property);
        valueIndex = propertyIndex < 0 ? -1 : block.value(propertyIndex, value);
        if (valueIndex < 0) throw std::runtime_error("모르는 속성이나 값: " + property + "=" + value);
    }

    bool test(const std::vector<int>& state) const {
        if (kind == Is) return (state[std::size_t(propertyIndex)] == valueIndex) != negated;
        const auto pass = [&](const Condition& t) { return t.test(state); };
        return kind == All ? std::all_of(terms.begin(), terms.end(), pass) : std::any_of(terms.begin(), terms.end(), pass);
    }
};

struct Plan {  // 블록 하나의 상태마다 무엇을 쓰는가
    struct State {
        std::vector<std::size_t> applies;
        std::size_t groupBegin = 0, groupEnd = 0;  // multipart 는 고르지 않은 조각까지 함께 구워지고, 하나라도 실패하면 모두 missing
        bool used = false, multipart = false;
    };
    std::vector<Apply> applies;
    std::vector<State> states;
};

void instantiate(const Json& file, const Block& block, Plan& plan) {
    const Json *variants = codec::find(file, "variants"), *multipart = codec::find(file, "multipart");
    if (!variants && !multipart) throw JsonError("variants 도 multipart 도 없음");
    // 파일을 다 읽어 본 뒤에 적용한다
    std::vector<std::pair<std::string, Apply>> simple;
    std::vector<std::pair<Condition, Apply>> selectors;
    if (variants) {
        for (const auto& [key, value] : variants->fields())
            if (&value == variants->find(key)) simple.emplace_back(key, parseApply(value));
        if (simple.empty()) throw JsonError("variants 가 빔");
    }
    if (multipart) {
        for (const Json& s : multipart->items()) {
            const Json* when = codec::find(s, "when");
            selectors.emplace_back(when ? Condition::parse(*when) : Condition{}, parseApply(codec::at(s, "apply")));
        }
        if (selectors.empty()) throw JsonError("multipart 가 빔");
    }
    std::vector<Plan::State> states(block.states.size());
    for (auto& [key, apply] : simple) {
        std::vector<std::pair<int, int>> want;
        bool known = true;
        for (std::size_t at = 0; at <= key.size() && known;) {
            const std::string one = key.substr(at, key.find(',', at) - at);
            at += one.size() + 1;
            const auto eq = one.find('=');
            const std::string name = one.substr(0, eq);
            if (const int p = name.empty() ? -1 : block.property(name); p >= 0 && eq != std::string::npos) {
                const int v = block.value(p, one.substr(eq + 1));
                known = v >= 0;
                want.erase(std::remove_if(want.begin(), want.end(), [&](const auto& w) { return w.first == p; }), want.end());
                want.emplace_back(p, v);
            } else {
                known = name.empty();
            }
        }
        if (!known) continue;
        for (std::size_t s = 0; s < states.size(); s++) {
            if (!std::all_of(want.begin(), want.end(), [&](const auto& w) { return block.states[s][std::size_t(w.first)] == w.second; })) continue;
            const bool overlap = states[s].used;
            states[s] = {{plan.applies.size()}, 0, 0, true, false};
            if (overlap) break;  // 바닐라는 덮어쓴 다음 오류를 내고 이 변형의 나머지 상태를 건너뛴다
        }
        plan.applies.push_back(std::move(apply));
    }
    if (!selectors.empty()) {
        const std::size_t begin = plan.applies.size();
        for (auto& [when, apply] : selectors) when.resolve(block), plan.applies.push_back(std::move(apply));
        for (std::size_t s = 0; s < states.size(); s++) {
            if (states[s].used) continue;
            states[s].used = states[s].multipart = true;
            states[s].groupBegin = begin, states[s].groupEnd = plan.applies.size();
            for (std::size_t i = 0; i < selectors.size(); i++)
                if (selectors[i].first.test(block.states[s])) states[s].applies.push_back(begin + i);
        }
    }
    for (std::size_t s = 0; s < states.size(); s++)
        if (states[s].used) plan.states[s] = std::move(states[s]);
}

}  // namespace

BlockModels::BlockModels(const Resources& resources, const Models& models, const std::filesystem::path& blockStatesTsv) : missing(models.missingBlock()) {
    std::map<std::string, Block> blocks;
    std::ifstream in(blockStatesTsv, std::ios::binary);
    if (!in) throw std::runtime_error("블록 상태 표를 열 수 없음: " + blockStatesTsv.u8string());
    int count = 0;
    Block* last = nullptr;
    std::string lastName;
    for (std::string line; std::getline(in, line); count++) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        const auto a = line.find('\t'), b = line.find('\t', a + 1);
        if (std::string name = line.substr(a + 1, b - a - 1); !last || name != lastName) {
            last = &blocks[name];
            last->first = count;
            lastName = std::move(name);
        }
        last->add(std::string_view(line).substr(b + 1));
    }
    firstFrame = count;
    for (const char* name : {"minecraft:item_frame", "minecraft:glow_item_frame"}) {
        Block& frame = blocks[name];
        frame.first = count, count += 2;
        frame.add("map=false"), frame.add("map=true");
    }

    std::vector<std::pair<const Block*, std::string>> files;
    for (const std::string& file : resources.list("blockstates", ".json")) {
        const auto [ns, path] = splitId(file);
        if (const auto it = blocks.find(ns + ":" + path.substr(12, path.size() - 17)); it != blocks.end()) files.emplace_back(&it->second, file);
    }
    std::vector<Plan> plans(files.size());
    parallelFor(files.size(), [&](std::size_t i) {
        const Block& block = *files[i].first;
        Plan& plan = plans[i];
        plan.states.resize(block.states.size());
        for (const std::string& json : resources.readStack(files[i].second)) {
            try {
                instantiate(Json::parse(json), block, plan);
            } catch (const JsonError&) {  // 이 팩의 파일만 버린다
            } catch (const std::runtime_error&) {
                plan = {};
                return;
            }
        }
    });

    // 같은 모델을 같은 방향으로 쓰는 것은 한 번만 굽는다
    using Key = std::tuple<std::string, int, bool>;
    std::map<Key, std::size_t> indexOf;
    std::vector<const Key*> keys;
    for (const Plan& plan : plans)
        for (const Apply& apply : plan.applies)
            for (const Variant& v : apply.variants)
                if (const auto [it, fresh] = indexOf.try_emplace({v.model, v.rotation, v.uvLock}, keys.size()); fresh) keys.push_back(&it->first);
    std::vector<std::shared_ptr<const ModelPart>> baked(keys.size());
    parallelFor(keys.size(), [&](std::size_t i) {
        const auto& [model, rotation, uvLock] = *keys[i];
        try {
            baked[i] = models.block(model, rotation, uvLock);
        } catch (const std::runtime_error&) {  // 빈 채로 두면 missing
        }
    });

    states.resize(std::size_t(count));
    for (std::size_t f = 0; f < files.size(); f++) {
        std::vector<const Choice*> built;
        for (const Apply& apply : plans[f].applies) {
            auto choice = std::make_unique<Choice>();
            choice->weighted = apply.weighted;
            for (const Variant& v : apply.variants) {
                choice->options.emplace_back(baked[indexOf.at({v.model, v.rotation, v.uvLock})], v.weight);
                choice->total += v.weight;
            }
            const bool ok = std::all_of(choice->options.begin(), choice->options.end(), [](const auto& o) { return o.first != nullptr; });
            built.push_back(ok ? choice.get() : nullptr);
            choices.push_back(std::move(choice));
        }
        for (std::size_t s = 0; s < plans[f].states.size(); s++) {
            const Plan::State& plan = plans[f].states[s];
            const auto failed = [&](std::size_t i) { return built[i] == nullptr; };
            bool ok = plan.used && std::none_of(plan.applies.begin(), plan.applies.end(), failed);
            for (std::size_t i = plan.groupBegin; i < plan.groupEnd; i++) ok &= !failed(i);
            if (!ok) continue;
            State& state = states[std::size_t(files[f].first->first) + s];
            for (const std::size_t i : plan.applies) state.choices.push_back(built[i]);
            state.multipart = plan.multipart;
            state.particle = built[plan.multipart ? plan.groupBegin : plan.applies[0]]->options[0].first->particle;
        }
    }
}

const Sprite* BlockModels::particle(int stateId) const {
    const Sprite* p = stateId >= 0 && stateId < int(states.size()) ? states[std::size_t(stateId)].particle : nullptr;
    return p ? p : missing->particle;
}

std::vector<bool> BlockModels::culledOnly(int count) const {
    std::vector<bool> out(std::size_t(count), missing->faces[6].empty());
    for (std::size_t i = 0; i < std::min(states.size(), out.size()); i++)
        if (states[i].particle)
            out[i] = std::all_of(states[i].choices.begin(), states[i].choices.end(), [](const Choice* c) { return std::all_of(c->options.begin(), c->options.end(), [](const auto& o) { return o.first->faces[6].empty(); }); });
    return out;
}

void BlockModels::parts(int stateId, std::int64_t seed, std::vector<const ModelPart*>& out) const {
    if (stateId < 0 || stateId >= int(states.size()) || !states[std::size_t(stateId)].particle) return out.push_back(missing.get());
    const State& state = states[std::size_t(stateId)];
    LegacyRandom random(seed);
    std::int64_t shared = 0;
    if (state.multipart) shared = std::int64_t(std::uint64_t(random.nextInt()) << 32), shared += random.nextInt();  // nextLong
    for (const Choice* c : state.choices) {
        if (state.multipart) random.setSeed(shared);  // 조각마다 같은 난수로 다시 시작한다
        std::size_t picked = 0;
        if (c->weighted)
            for (int selection = random.nextInt(c->total) - c->options[0].second; selection >= 0; selection -= c->options[++picked].second) {}
        out.push_back(c->options[picked].first.get());
    }
}

}  // namespace mc
