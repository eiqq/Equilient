#pragma once
// 하늘색, 안개, 빛 색처럼 차원·바이옴·시간·날씨로 정해지는 값 (바닐라 EnvironmentAttributeSystem + Probe), 세계 시계
#include "matrix.h"
#include "registries.h"
#include "view_tweaks.h"

#include <functional>

namespace mc {

struct Weather {
    float rain = 0, thunder = 0;  // 서버가 준 값
    float rainLevel() const { return rain; }
    float thunderLevel() const { return thunder * rain; }
    Weather seen(const ViewTweaks& t) const { return t.weather < 0 ? *this : Weather{float(t.weather > 0), float(t.weather > 1)}; }  // 화면에 보일 날씨 (camera.weather)
};

class Clocks {  // ClientClockManager
public:
    std::int64_t gameTime = 0;

    void setTime(Reader packet);  // play/set_time
    void tick() { advance(gameTime + 1); }
    std::int64_t total(int clockId) const;
    std::int64_t seen(int clockId, const ViewTweaks& t) const { return t.time ? *t.time : total(clockId); }  // 화면에 보일 시각 (camera.time)

private:
    struct Clock { std::int64_t total = 0; float partial = 0, rate = 1; };
    mutable std::map<int, Clock> clocks;
    std::int64_t last = 0;
    void advance(std::int64_t now);
};

class Environment {
public:
    using BiomeAt = std::function<int(int, int, int)>;  // 4칸 단위 좌표의 바이옴 번호 (BiomeManager.getNoiseBiomeAtQuart)

    Environment(const Registries& registries, int dimensionType, bool weatherHere, const Clocks& clocks, const Weather& weather, const ViewTweaks& tweaks);

    void tick(double x, double y, double z, const BiomeAt& biomeAt, int standing = 0);  // 매 틱, 카메라 위치로. standing: 그 칸의 바이옴. 공간 보간을 안 하는 값이 본다
    Float4 get(const std::string& attribute, float partial);          // "visual/sky_color" 등. 색은 r,g,b,a
    float number(const std::string& attribute, float partial) { return get(attribute, partial)[0]; }
    std::pair<Float4, Float4> ends(const std::string& attribute) { return {get(attribute, 0), get(attribute, 1)}; }  // 지난 틱과 이번 틱의 값
    Float3 rgb(const std::string& attribute, float partial) { const Float4 v = get(attribute, partial); return {v[0], v[1], v[2]}; }

private:
    enum class Kind { Float, Angle, Rgb, Argb, MoonPhase, Flag };
    enum class Op { Override, AlphaBlend, Add, Subtract, Multiply, BlendToGray, Minimum, Maximum, And, Nand, Or, Nor, Xor, Xnor };
    struct Modifier { Op op = Op::Override; Float4 argument{}; };
    struct Track { Op op = Op::Override; std::vector<std::pair<int, Float4>> frames; Float4 bezier{}; bool curved = false, constant = false; int period = 0, clock = 0; };
    struct Attribute { Kind kind; Float4 value; float min, max; bool spatial; };
    struct Probe { Float4 last{}, now{}; bool fresh = false; };

    static const std::map<std::string, Attribute>& table();
    static Float4 parse(Kind kind, Op op, const Nbt& value);
    static Modifier parseEntry(Kind kind, const Nbt& value);
    static Float4 apply(Kind kind, Op op, const Float4& subject, const Float4& argument);
    static Float4 sample(const Track& track, Kind kind, std::int64_t ticks);

    const Clocks& clocks;
    const Weather& weather;
    const ViewTweaks& tweaks;
    bool canHaveWeather;
    std::map<std::string, Modifier> dimension;
    std::vector<std::map<std::string, Modifier>> biomes;  // 바이옴 번호 순
    std::map<std::string, std::vector<Track>> timelines;
    std::vector<std::pair<int, double>> biomeWeights;     // 처음 나온 순서
    int here = 0;                                         // 카메라가 있는 칸의 바이옴
    std::map<std::string, Probe> probes;

    Float4 compute(const std::string& name, const Attribute& a) const;
};

}  // namespace mc
