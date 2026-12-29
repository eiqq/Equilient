#pragma once
// 채팅에 올라온 유튜브, X, Imgur 링크의 썸네일 (바닐라에는 없다).
// 정해 둔 사이트만 본다: 링크의 주소를 그대로 열면, 올린 사람이 자기 서버로 보는 사람들의 IP 를 모을 수 있다.
// 그래서 링크에서는 번호만 꺼내고, 여는 주소는 모두 여기서 짓는다
#include "../../bytes.h"
#include "../../component.h"
#include "../../image.h"

#include <cstdint>
#include <functional>
#include <future>
#include <map>

namespace mc {

class LinkPreviews {
public:
    struct Link { std::string key, url, text; };  // "youtube/dQw4w9WgXcQ", 누르면 열 주소, 링크가 든 말
    struct Picture { Image image; Bytes file; };  // file: 받은 그대로
    struct Preview {
        enum State { Loading, Ready, Failed } state = Loading;
        std::string texture;
        int width = 0, height = 0;
    };
    LinkPreviews();
    static Link find(const Component& message, const Language& language);  // 미리 볼 수 있는 첫 링크. 없으면 key 가 비어 있다
    static std::string keyOf(std::string_view url);
    const Preview& get(const std::string& key);  // 처음 부르면 받기 시작한다. 앞에 + 를 붙이면 큰 것
    const Picture* large(const std::string& key) const;  // 다 받은 큰 것. 저장하고 복사할 때
    std::filesystem::path folder;                        // 저장할 곳
    bool busy() const { return pending; }
    bool poll(const std::function<void(const std::string& id, const Image& image)>& upload);  // busy 인 동안 프레임마다. 달라진 것이 있으면 참
    void clear();                                // 텍스처가 모두 버려졌을 때
    std::function<std::optional<Picture>(const std::string& key)> download;  // 다른 스레드에서 부른다

private:
    struct Entry {
        Preview preview;
        bool started = false;
        std::future<std::optional<Picture>> image;
        std::optional<Picture> kept;  // 큰 것만
        std::uint64_t used = 0;
        int slot = 0;  // 텍스처의 자리. 32장을 돌려쓴다
    };
    std::map<std::string, Entry> all;
    std::uint64_t clock = 0;
    bool pending = false;
};

}  // namespace mc
