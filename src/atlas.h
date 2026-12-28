#pragma once
// 텍스처 아틀라스 (바닐라 SpriteLoader, Stitcher, SpriteContents, MipmapGenerator).
// 그림이 놓이는 자리와 밉 픽셀까지 바닐라와 같아야 한다. 팩 셰이더가 텍셀을 자리로 읽기 때문이다.
#include "image.h"
#include "json.h"
#include "pack.h"

#include <functional>
#include <map>

namespace mc {

// 바닐라 codec 과 같은 엄격함으로 json 을 읽는다. 틀리면 JsonError
namespace codec {
std::string id(std::string_view s);                          // Identifier.parse
inline std::string id(const Json& j) { return id(std::string_view(j.string())); }
int i32(const Json& j);                                      // 큰 수는 자바처럼 아래 32비트만 (색 0xFFFFFFFF 등)
int atLeast(const Json& j, int min);
const Json* find(const Json& object, std::string_view key);  // 없거나 null 이면 nullptr. 객체가 아니면 오류
const Json& at(const Json& object, std::string_view key);
}  // namespace codec

inline unsigned loadThreads = 4;  // 팩을 읽을 때 쓰는 스레드 수 (코어의 절반을 넘지 않는다)
void parallelFor(std::size_t count, const std::function<void(std::size_t)>& body);  // loadThreads 개로 나눠 한다. 예외는 하나만 다시 던진다

struct Transparency {
    bool transparent = false;  // 알파 0 이 있다
    bool translucent = false;  // 알파 1~254 가 있다
};

struct Sprite {
    struct Frame { int index = 0, time = 1; };  // 원본 그림 안의 칸 번호, 머무는 틱
    struct Scaling {                            // gui 아틀라스 그림의 .mcmeta "gui.scaling"
        enum Type { Stretch, Tile, NineSlice } type = Stretch;
        int width = 0, height = 0, left = 0, top = 0, right = 0, bottom = 0;
        bool stretchInner = false;
    };

    std::string name;           // "minecraft:block/stone"
    std::string atlas;          // "minecraft:blocks"
    int x = 0, y = 0;           // 여백을 포함한 칸의 왼쪽 위. 그림은 (x + Atlas::padding, y + Atlas::padding) 부터
    int width = 0, height = 0;  // 한 장면
    float u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    Transparency transparency;  // 원본 그림 전체
    std::vector<Image> mips;    // 밉 단계별 원본 그림. 움직이는 것은 모든 장면이 한 장에 들어 있다
    std::vector<Frame> frames;  // 비어 있으면 움직이지 않는다
    int framesPerRow = 1;
    bool interpolate = false;
    Scaling scaling;

    float u(float t) const { return u0 + (u1 - u0) * t; }
    float v(float t) const { return v0 + (v1 - v0) * t; }
    std::vector<int> uniqueFrames() const;                                        // 쓰이는 칸 번호, 처음 나온 순서
    bool clearAt(int frame, int px, int py) const;                                // 그 장면의 그 픽셀이 알파 0 인가
    Transparency transparencyIn(float minU, float minV, float maxU, float maxV) const;  // 그 부분만(0~1). 면의 층을 이것으로 정한다
};

// 바닐라 AtlasManager 가 만드는 것 전부
constexpr const char* kAtlasIds[] = {"minecraft:banner_patterns", "minecraft:blocks", "minecraft:items", "minecraft:chests", "minecraft:decorated_pot",
                                     "minecraft:gui", "minecraft:map_decorations", "minecraft:paintings", "minecraft:particles", "minecraft:shield_patterns",
                                     "minecraft:shulker_boxes", "minecraft:celestials"};

class Atlas {
public:
    // mipmapLevels 는 설정값이고 blocks 에만 쓰인다. anisotropyBit 는 이방성 필터를 켰을 때만 설정값(1~3), 아니면 0.
    // maxSize 는 GPU 의 최대 텍스처 크기. 다 들어가지 않으면 바닐라처럼 실패한다(runtime_error)
    Atlas(const Resources& resources, std::string_view id, int mipmapLevels = 4, int anisotropyBit = 0, int maxSize = 16384);
    Atlas(Atlas&&) = default;  // Sprite 주소는 옮겨도 그대로다
    Atlas& operator=(Atlas&&) = default;

    std::string id;  // "minecraft:blocks"
    int width = 0, height = 0, padding = 1;
    int mipLevel = 0;  // 마지막 단계 번호. 그림은 mipLevel + 1 장

    const Sprite* get(std::string_view name) const;                                                                // 없으면 nullptr
    const Sprite& find(std::string_view name) const { const Sprite* s = get(name); return s ? *s : missing(); }  // 없으면 자주·검정 바둑판
    const Sprite& missing() const { return all[missingIndex]; }
    const std::vector<Sprite>& sprites() const { return all; }

    // 아틀라스 그림 한 단계. 바닐라가 core/animate_sprite 셰이더로 찍는 결과와 같다(움직이는 것은 첫 장면, 여백은 가장자리 픽셀을 늘인 것)
    Image image(int level) const;
    std::vector<Image> images() const;  // 모든 단계. 큰 팩은 수백 MB 라서, 한 단계씩 올릴 수 있으면 image 를 쓴다

    // 그래픽 카드에 올리고 모델까지 다 구운 뒤에 부르면 Sprite::mips 를 비워 메모리를 돌려준다 (큰 팩은 수백 MB)
    void dropPixels() { for (Sprite& s : all) s.mips = {}; }

private:
    std::vector<Sprite> all;
    std::map<std::string, std::size_t, std::less<>> byName;
    std::size_t missingIndex = 0;
};

}  // namespace mc
