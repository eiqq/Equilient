#pragma once
// 플레이어 스킨: 프로필의 textures 속성에서 주소를 꺼내 받아 온다 (SkinManager, SkinTextureDownloader, DefaultPlayerSkin)
#include "bytes.h"
#include "nbt.h"
#include "textures.h"

#include <filesystem>
#include <future>

namespace mc {

struct PlayerSkin {
    const gpu::Texture *body = nullptr, *cape = nullptr, *elytra = nullptr;
    bool slim = false;
    std::string bodyId;  // body 를 Textures 에서 찾는 이름
};

class Skins {
public:
    explicit Skins(Textures& textures) : textures(textures) {}
    // profile: minecraft:profile 구성요소와 같은 모양. 다 받기 전이거나 없으면 기본 스킨이다.
    // signedOnly: 접속자의 스킨은 서명된 것만 쓴다 (머리와 마네킹은 가리지 않는다)
    PlayerSkin get(const Nbt& profile, const Uuid& id, bool signedOnly);
    void worn(const Uuid& id, const std::string& textures);  // 이 사람이 방금 갈아입었다. 모장의 답은 바로 새로워지지 않는다
    void poll();  // 렌더패스 밖에서 프레임마다: 다 받은 그림을 올린다
    bool offline = false;  // 받아 둔 것만 쓴다 (다시 보기). 없는 것은 풀린 다음에 받는다
    int revision = 0;  // 새 그림이 올라갈 때마다 커진다. get 의 답이 달라졌을 수 있다
    static inline std::filesystem::path folder = "build/skins";  // 받은 그림을 두는 곳 (.minecraft/assets/skins)

private:
    struct Parsed { std::string body, cape, elytra; bool slim = false, any = false; };  // 주소
    struct Download { std::future<Image> image; const gpu::Texture* texture = nullptr; bool stored = false; };  // stored: 받아 둔 것만 찾아보았다
    Textures& textures;
    std::unordered_map<std::string, Parsed> parsed;    // textures 속성 값 -> 주소들
    std::unordered_map<std::string, Download> images;  // 주소 -> 그림
    struct Lookup { std::future<std::string> answer; std::string value; bool started = false; };
    std::unordered_map<std::string, Lookup> lookups;   // 이름이나 번호만 있는 프로필 (ResolvableProfile.Dynamic) -> 모장이 준 textures 속성

    const Parsed& parse(const std::string& value);
    const gpu::Texture* image(const std::string& url, bool body);
};

Uuid uuidOf(const Nbt& profile, const Uuid& otherwise = {});

}  // namespace mc
