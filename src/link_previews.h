#pragma once
// 채팅에 올라온 유튜브, X, Imgur 링크의 썸네일 (바닐라에는 없다).
// 정해 둔 사이트만 본다: 링크의 주소를 그대로 열면, 올린 사람이 자기 서버로 보는 사람들의 IP 를 모을 수 있다.
// 그래서 링크에서는 번호만 꺼내고, 여는 주소는 모두 여기서 짓는다
#include "component.h"
#include "image.h"

#include <cstdint>
#include <functional>
#include <future>
#include <map>

namespace mc {

class LinkPreviews {
public:
    struct Link { std::string key, url; };  // "youtube/dQw4w9WgXcQ" 와 누르면 열 주소
    struct Preview {
        enum State { Loading, Ready, Failed } state = Loading;
        std::string texture;
        int width = 0, height = 0;
    };
    LinkPreviews();
    static Link find(const Component& message, const Language& language);  // 미리 볼 수 있는 첫 링크. 없으면 key 가 비어 있다
    static std::string keyOf(std::string_view url);
    const Preview& get(const std::string& key);  // 처음 부르면 받기 시작한다. 앞에 + 를 붙이면 큰 것
    const Preview* ready(const std::string& key) const {  // 다 받아 둔 것만. 새로 받지 않는다
        const auto it = all.find(key);
        return it != all.end() && it->second.preview.state == Preview::Ready ? &it->second.preview : nullptr;
    }
    bool busy() const { return pending; }
    bool poll(const std::function<void(const std::string& id, const Image& image)>& upload);  // busy 인 동안 프레임마다. 달라진 것이 있으면 참
    void clear();                                // 텍스처가 모두 버려졌을 때
    int revision = 0;                            // 그림이 생길 때마다 커진다
    std::function<std::optional<Image>(const std::string& key)> download;  // 다른 스레드에서 부른다

private:
    struct Entry {
        Preview preview;
        bool started = false;
        std::future<std::optional<Image>> image;
        std::uint64_t used = 0;
        int slot = 0;  // 텍스처의 자리. 64장을 돌려쓴다
    };
    std::map<std::string, Entry> all;
    std::uint64_t clock = 0;
    bool pending = false;
};

}  // namespace mc
