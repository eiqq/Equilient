// GCB 애드온: 제작자의 페브릭 모드 GCB-mod (github.com/eiqq/GCB-mod) 4.2.0 이 하던 일. 서버와 minecraft:gcb 채널로 글 한 줄씩을 주고받는다
//   보내는 것: 판 번호, 할 수 있는 것(FEATURE), 키를 누르고 뗌(KEYINPUT), 시점(PERSPECTIVE). 깔린 모드의 이름은 보내지 않는다 (모드에서도 뺐다)
//   받는 것: 입자 도형(PARTICLE), 바꿀 시점(PERSPECTIVE), 내 스킨이 바뀌었다(SKIN), 모델 뼈대의 묶음(gcb:bulk_data)
//   SKIN: 서버가 리스폰 없이 접속자 목록에서 나를 뺐다가 새 스킨으로 다시 넣은 다음에 보낸다. 몸은 바닐라처럼 옛것을 쥐고 있으니 그것을 버린다
// 서버가 그 채널을 듣는다고 알렸거나 먼저 말을 건 곳에서만 대답한다. 다른 서버에는 아무것도 보내지 않는다 (바닐라와 같다)
#include "gcb.h"
#include "../../bytes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace mc::addons {
namespace {
using Double3 = std::array<double, 3>;

constexpr const char *kChannel = "minecraft:gcb", *kBulk = "gcb:bulk_data", *kVersion = "4.2.0";
constexpr const char* kLooks[] = {"FIRST_PERSON", "THIRD_PERSON_BACK", "THIRD_PERSON_FRONT"};  // Host::camera 의 차례
constexpr double kEpsilon = 0.000001, kDegree = 0.017453292519943295;
constexpr std::size_t kMost = 1000000;  // 한 도형의 점. 모드에는 한도가 없다

// ---- 모드의 Vector (버킷의 것) ----
Double3 plus(const Double3& a, const Double3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Double3 times(const Double3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const Double3& a, const Double3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Double3 cross(const Double3& a, const Double3& b) { return {a[1] * b[2] - b[1] * a[2], a[2] * b[0] - b[2] * a[0], a[0] * b[1] - b[0] * a[1]}; }
double length(const Double3& a) { return std::sqrt(dot(a, a)); }
bool zero(const Double3& a) { return a[0] == 0 && a[1] == 0 && a[2] == 0; }
Double3 unit(const Double3& a) { const double n = length(a); return {a[0] / n, a[1] / n, a[2] / n}; }
Double3 sized(const Double3& a, double n) { return zero(a) ? a : times(unit(a), n); }
Double3 spun(const Double3& v, Double3 axis, double angle) {  // rotateAroundAxis
    if (std::abs(dot(axis, axis) - 1) >= kEpsilon) axis = unit(axis);
    const double c = std::cos(angle), s = std::sin(angle), d = dot(v, axis);
    const auto [x, y, z] = v;
    const auto [x2, y2, z2] = axis;
    return {x2 * d * (1 - c) + x * c + (-z2 * y + y2 * z) * s, y2 * d * (1 - c) + y * c + (z2 * x - x2 * z) * s, z2 * d * (1 - c) + z * c + (-y2 * x + x2 * y) * s};
}
int rounded(double v) { return int(std::floor(v + 0.5)); }

std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out;
    for (std::size_t i = 0;;) {
        const std::size_t j = s.find(by, i);
        out.push_back(s.substr(i, j - i));
        if (j == s.npos) break;
        i = j + 1;
    }
    while (out.size() > 1 && out.back().empty()) out.pop_back();  // 자바의 split 은 끝의 빈 것을 버린다
    return out;
}
std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}
Double3 vec(const std::string& s) {
    const auto p = split(s, ',');
    return {std::stod(p.at(0)), std::stod(p.at(1)), std::stod(p.at(2))};
}
Uuid uuid(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
    if (s.size() != 32) throw std::runtime_error("UUID");
    Uuid id{};
    for (std::size_t i = 0; i < 16; i++) id[i] = std::uint8_t(std::stoi(s.substr(i * 2, 2), nullptr, 16));
    return id;
}

struct Words {  // 도형의 칸을 차례로 읽는다
    const std::vector<std::string>& all;
    std::size_t at;
    const std::string& next() { return all.at(at++); }
    double number() { return std::stod(next()); }
    int whole() { return std::stoi(next()); }
    bool flag() { return lower(next()) == "true"; }
    Double3 vector() { return vec(next()); }
};

std::string full(const std::string& name) { return name.find(':') == name.npos ? "minecraft:" + name : name; }

struct Shape {                                   // PARTICLE 한 줄
    Bytes particle;                              // ParticleTypes.STREAM_CODEC
    Double3 offset{};
    int count = 0;
    double speed = 0, expand = 0, time = 0;
    bool force = false;
    std::vector<Double3> points;                 // 찍는 차례
    Double3 center{};
    std::optional<Uuid> target;                  // 이 엔티티의 자리만큼 옮겨 찍는다
};

std::optional<Shape> shape(const std::string& line, const Host& host) {  // 틀린 글이면 예외, 모르는 도형이면 빈 것
    const std::vector<std::string> f = split(line, ':');
    Shape s;
    // 입자: 이름, 퍼짐, 수, 빠르기, 멀어도 보임, 옵션. 옵션이 있어야 하는데 여기에 없는 종류는 모드처럼 그리지 않는다 (본체가 모자라다고 거절한다)
    const std::string type = lower(f.at(1));
    s.offset = vec(f.at(2)), s.count = std::stoi(f.at(3)), s.speed = std::stod(f.at(4)), s.force = lower(f.at(5)) == "true";
    const std::vector<std::string> extra = split(f.at(6), ',');
    Writer w;
    w.varint(host.id("minecraft:particle_type", ("minecraft:" + type).c_str()));
    if (type == "dust_color_transition") w.i32(std::stoi(extra.at(0))).i32(std::stoi(extra.at(1))).f32(std::stof(extra.at(2)));
    else if (type == "tinted_leaves" || type == "entity_effect" || type == "flash") w.i32(std::stoi(extra.at(0)));
    else if (type == "sculk_charge") w.f32(std::stof(extra.at(0)));
    else if (type == "shriek") w.varint(std::stoi(extra.at(0)));
    else if (type == "block" || type == "block_crumble" || type == "block_marker" || type == "dust_pillar" || type == "falling_dust") w.varint(host.block(full(lower(extra.at(0))).c_str()));
    s.particle = std::move(w.data);

    // 도형: 저마다의 칸 다음에 퍼지는 배율, 걸리는 시간, 행렬의 세 축, 따라갈 엔티티, 자리들
    const std::string kind = lower(f.at(7));
    Words a{f, 8};
    Double3 axis{}, turn{};
    int points = 0;
    double angle = 0, period = 1, increment = 0, radius = 0, from = 0;
    bool converge = true, inverse = false;
    if (kind == "circle") axis = a.vector(), turn = a.vector(), points = a.whole(), angle = a.number();
    else if (kind == "line" || kind == "trail") period = a.number();
    else if (kind == "sphere") axis = a.vector(), points = a.whole();
    else if (kind == "spiral") axis = a.vector(), turn = a.vector(), points = a.whole(), period = a.number(), increment = a.number(), converge = a.flag();
    else if (kind == "spiralline") period = a.number(), radius = a.number(), points = a.whole(), from = a.number(), inverse = a.flag();
    else return std::nullopt;
    s.expand = a.number(), s.time = a.number();
    const Double3 mx = a.vector(), my = a.vector(), mz = a.vector();
    if (const std::string& who = a.next(); who != "0") s.target = uuid(who);
    std::vector<Double3> at;
    while (a.at < f.size()) at.push_back(a.vector());
    const auto bent = [&](const Double3& v) { return plus(times(mx, v[0]), plus(times(my, v[1]), times(mz, v[2]))); };
    if (zero(turn)) turn = {kEpsilon, 0, 0};
    std::vector<Double3>& out = s.points;
    const auto enough = [&](double n) { if (!(n <= double(kMost))) throw std::runtime_error("too many points"); };
    enough(points);
    if (at.size() < (kind == "circle" || kind == "sphere" || kind == "spiral" ? 1u : 2u)) return s;
    const Double3 center = s.center = at[0];

    if (kind == "circle") {
        const double step = angle / points * kDegree;
        for (int i = 0; i < points; i++) out.push_back(plus(bent(turn), center)), turn = spun(turn, axis, step);
    } else if (kind == "sphere") {  // 피보나치 구
        if (points <= 0) return s;
        const double r0 = length(axis), golden = 3.141592653589793 * (3 - std::sqrt(5.0));
        const Double3 ey = unit(unit(axis)), ez = unit(cross(ey, std::abs(ey[1]) > 0.9 ? Double3{1, 0, 0} : Double3{0, 1, 0})), ex = unit(cross(ez, ey));
        for (int i = 0; i < points; i++) {
            const double y = 1.0 - 2.0 * (i + 0.5) / points, ring = std::sqrt(std::max(0.0, 1 - y * y)), phi = golden * i;
            out.push_back(plus(bent(times(plus(plus(times(ex, std::cos(phi) * ring), times(ey, y)), times(ez, std::sin(phi) * ring)), r0)), center));
        }
    } else if (kind == "spiral") {
        if (points <= 0) return s;
        const double step = 360.0 / points * kDegree, inward = period / points, more = increment / (double(points) * points), whole = length(turn);
        enough(whole * points / period);
        const int loop = rounded(whole * points / period);
        double r0 = converge ? whole : kEpsilon, grown = 0;
        for (int i = 0; i < loop; i++) {
            if (!converge) {
                turn = sized(turn, r0);
                if (r0 > whole + kEpsilon) break;
            }
            out.push_back(plus(bent(turn), center));
            turn = spun(turn, axis, step);
            r0 += converge ? -inward : inward, r0 += converge ? -grown : grown, grown += more;
            if (converge) {
                if (r0 < 0) break;
                turn = sized(turn, r0);
            }
        }
    } else {
        Double3 pen = at[0], way = plus(at[1], times(at[0], -1));
        const double distance = length(way);
        if (kind == "spiralline") {
            if (distance < kEpsilon) return s;
            if (points <= 0) points = 1;
            if (period <= kEpsilon) period = kEpsilon;
            const double density = period / points;
            enough(distance / density);
            const int loop = int(std::floor(distance / density));
            const Double3 step = sized(way, density);
            const double c = std::cos(90 * kDegree), n = std::sin(90 * kDegree);
            Double3 side{c * way[0] + n * way[2], 0, -n * way[0] + c * way[2]};  // 눕힌 뒤 Y 축으로 90도
            if (zero(side)) side = {1, 0, 0};
            Double3 arm = spun(way, side, -90 * kDegree);
            if (!zero(arm)) arm = spun(sized(arm, radius), step, from * kDegree);
            const double each = 360.0 / points * kDegree * (inverse ? -1 : 1);
            for (int i = 0; i < loop; i++) out.push_back(plus(pen, bent(arm))), arm = spun(arm, step, each), pen = plus(pen, step);
        } else {
            const double density = std::max(period, kEpsilon);
            enough(distance / density);
            const int loop = rounded(distance / density);
            if (loop <= 0) return s;
            const Double3 step = bent(times(way, 1.0 / loop));
            for (int i = 0; i < loop + (kind == "line" ? 1 : 0); i++) out.push_back(pen), pen = plus(pen, step);
        }
    }
    return s;
}

class Gcb final : public Session {
public:
    explicit Gcb(const Host& h) : host(h) {
        std::vector<std::string> names{"key.keyboard.z", "key.keyboard.x", "key.keyboard.c", "key.keyboard.v", "key.keyboard.0"};
        for (int i = 1; i <= 9; i++) names.push_back("key.hotbar." + std::to_string(i));
        for (const char* n : {"key.attack", "key.use", "key.pickItem", "key.drop"}) names.push_back(n);
        for (const std::string& n : names) if (const int at = host.key(n.c_str()); at >= 0) watched.push_back({n, at});
    }

    void event(Event what) override {
        drawing.clear();
        if (what == Leave) playing = active = wanted = false;
        if (what != Join) return;
        playing = true, active = false;
        if (wanted) start();
    }

    void payload(const std::string& channel, const std::uint8_t* data, std::size_t size) override {
        if (channel == "minecraft:register") {  // 서버가 듣는 채널들. 0 으로 잇는다
            std::istringstream list(std::string(reinterpret_cast<const char*>(data), size));
            for (std::string one; std::getline(list, one, '\0');) wanted = wanted || full(one) == kChannel;
            if (wanted && playing && !active) start();
            return;
        }
        if (!playing) return;
        Reader r(data, size);
        if (channel == kBulk) return bulk(r);
        if (channel != kChannel) return;
        const std::string line = r.utf(), head = line.substr(0, line.find(':'));
        if (!active) start();
        else if (head != "PARTICLE" && head != "SKIN" && head != "PERSPECTIVE") say(kVersion), say("FEATURE:SKIN"), say("FEATURE:PERSPECTIVE");  // "Detecting GCBMOD"
        try {
            if (head == "SKIN") host.renew();
            else if (head == "PERSPECTIVE") {
                const std::string want = split(line, ':').at(1);
                for (int i = 0; i < 3; i++) if (want == kLooks[i]) host.look(i);
            } else if (head == "PARTICLE") {
                if (auto s = shape(line, host); s && !s->points.empty()) drawing.push_back({std::move(*s)});
            }
        } catch (const std::exception& e) {
            host.log(("GCB: 읽지 못한 글 (" + std::string(e.what()) + "): " + line.substr(0, 200)).c_str());
        }
    }

    void tick() override {
        if (!active) return;
        if (!host.screen()) for (Watched& k : watched) if (const bool down = host.down(k.index) != 0; down != k.down) {
            k.down = down;
            say("KEYINPUT:" + k.name + (down ? ":true" : ":false"));
        }
        if (const int now = host.camera(); now != told) say(std::string("PERSPECTIVE:") + kLooks[told = now]);
        host.lead(1, 1.0, 3);  // MountPrediction
    }

    void frame(double seconds) override {
        const auto done = [&](Drawing& d) {
            const Shape& s = d.shape;
            Double3 shift{};
            const bool there = !s.target || host.where(s.target->data(), shift.data());
            const std::size_t size = s.points.size();
            if (s.time <= 0 || size <= 1) {  // 한꺼번에
                if (there) for (const Double3& p : s.points) put(s, p, shift);
                return true;
            }
            if (d.begun < 0) d.begun = seconds;
            const double goal = double(size) / (s.time / 0.02) * (std::floor((seconds - d.begun) / 0.02) + 1);  // 모드는 0.02초마다 그만큼씩 더 찍는다
            for (; double(d.at) < goal; d.at++) {
                if (d.at >= size) return true;
                if (there) put(s, s.points[d.at], shift);
            }
            return false;
        };
        drawing.erase(std::remove_if(drawing.begin(), drawing.end(), done), drawing.end());
    }

private:
    const Host& host;
    bool wanted = false, playing = false, active = false;
    int told = 0;
    struct Watched { std::string name; int index; bool down = false; };
    std::vector<Watched> watched;
    struct Drawing { Shape shape; double begun = -1; std::size_t at = 0; };
    std::vector<Drawing> drawing;
    std::mt19937 random{std::random_device{}()};

    void say(const std::string& text) {
        const Bytes b = Writer().utf(text).data;
        host.send(kChannel, b.data(), b.size());
    }

    void start() {  // 모드의 JOIN 과 같은 차례. 채널을 알리는 것은 페브릭이 그다음에 한다
        active = true;
        say(kVersion), say("FEATURE:SKIN"), say("FEATURE:PERSPECTIVE");
        say(std::string("PERSPECTIVE:") + kLooks[told = host.camera()]);
        const std::string channels = std::string(kChannel) + '\0' + kBulk;
        host.send("minecraft:register", channels.data(), channels.size());
    }

    void bulk(Reader r) {  // 모델 하나의 뼈대들. 바닐라의 메타데이터로 바꾸어 넣는다
        const int INT = host.serializer("INT"), BYTE_ = host.serializer("BYTE"), FLOAT_ = host.serializer("FLOAT"), VECTOR = host.serializer("VECTOR3"), QUATERNION = host.serializer("QUATERNION");
        for (int n = r.varint(); n > 0; n--) {
            const int id = r.varint(), mask = r.u8();
            Writer w;
            const auto floats = [&](int field, int type, std::size_t count) { w.u8(field).varint(type).raw(r.take(count * 4), count * 4); };
            if (mask & 15) w.u8(8).varint(INT).varint(0);  // 변환이 하나라도 오면 이번 틱에서 보간을 시작한다
            if (mask & 1) floats(11, VECTOR, 3);
            if (mask & 2) floats(13, QUATERNION, 4);
            if (mask & 4) floats(12, VECTOR, 3);
            if (mask & 8) floats(14, QUATERNION, 4);
            if (mask & 16) w.u8(9).varint(INT).varint(r.varint());
            if (mask & 32) w.u8(0).varint(BYTE_).u8(r.u8()), w.u8(22).varint(INT).varint(r.i32());
            if (mask & 64) w.u8(16).varint(INT).varint(r.i32());
            if (mask & 128) w.u8(15).varint(BYTE_).u8(r.u8()), floats(17, FLOAT_, 1), w.u8(24).varint(BYTE_).u8(r.u8());
            w.u8(255);
            host.display(id, w.data.data(), w.data.size());
        }
    }

    void put(const Shape& s, const Double3& point, const Double3& shift) {
        const Double3 at = plus(point, shift), t = plus(s.offset, times(plus(point, times(s.center, -1)), s.expand));
        if (!std::isfinite(at[0] + at[1] + at[2])) return;
        const auto one = [&](const Double3& pos, const Double3& way) { host.particle(s.particle.data(), s.particle.size(), pos.data(), way.data(), s.force); };
        if (s.count == 0) return one(at, times(t, s.speed));
        std::normal_distribution<double> bell;
        for (int i = 0; i < s.count; i++) {
            const Double3 off{bell(random) * t[0], bell(random) * t[1], bell(random) * t[2]};
            one(plus(at, off), {bell(random) * s.speed, bell(random) * s.speed, bell(random) * s.speed});
        }
    }
};

constexpr const char* kCategory = "key.category.gcb.gcb";

}  // namespace

const Addon& gcb() {
    static const Addon addon{"gcb", {"GCB", "GCB"}, {"Keys, camera and effects for servers made for GCB-mod.", "GCB-mod 서버의 키, 시점, 효과를 지원합니다."},
        {{"key.keyboard.z", kCategory, 29}, {"key.keyboard.x", kCategory, 27}, {"key.keyboard.c", kCategory, 6}, {"key.keyboard.v", kCategory, 25}, {"key.keyboard.0", kCategory, 39}},
        {{kCategory, "GCB", "게임캐릭터배틀"}, {"key.keyboard.z", "Augment 1", "증강사용 1"}, {"key.keyboard.x", "Augment 2", "증강사용 2"}, {"key.keyboard.c", "Augment 3", "증강사용 3"}, {"key.keyboard.v", "Augment 4", "증강사용 4"}, {"key.keyboard.0", "Keyboard 0", "키보드 0"}},
        [](const Host& host) -> std::unique_ptr<Session> { return std::make_unique<Gcb>(host); },
        nullptr, {}, nullptr, {}, nullptr, nullptr, {{kChannel, "PARTICLE"}, {kBulk, ""}}};  // 입자 도형과 모델의 뼈대
    return addon;
}
static const Listed listed(gcb());

}  // namespace mc::addons
