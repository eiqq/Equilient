#pragma once
// 계정의 스킨과 망토 (모장의 프로필 API, https://minecraft.wiki/w/Mojang_API). 모두 기다리는 함수라 뒤에서 부른다
//   토큰은 부르는 쪽이 준 것을 그 요청에만 싣는다. 어디에도 적거나 찍지 않고 예외에도 담지 않는다
#include "image.h"
#include "login.h"

#include <filesystem>

namespace mc::wardrobe {

struct Trouble : std::runtime_error { using std::runtime_error::runtime_error; };  // 사람에게 그대로 보일 한 문장

struct Cape {
    std::string id, name, url;
    bool on = false;
};
struct Look {  // 지금 입은 것
    std::string skin;  // 그림의 주소. 비었으면 기본 스킨이다
    bool slim = false;
    std::vector<Cape> capes;  // 가진 것들
};
std::string textures(const std::string& skin, bool slim, const std::string& cape);  // 이 주소들로 프로필의 textures 속성을 만든다 (Skins 가 읽는 것)

Look look(const login::Transport& send, const std::string& token);

struct Standard {  // 게임에 든 기본 스킨 하나
    std::string name;  // "steve"
    bool slim = false;
    Bytes png;
    Image image;       // 적힌 그대로
};
constexpr const char* kStandard[] = {"steve", "alex", "ari", "efe", "kai", "makena", "noor", "sunny", "zuri"};

struct Change {
    std::optional<Bytes> png;         // 새 스킨
    bool bare = false;                // 기본 스킨으로
    std::string seen;                 // 화면이 지금 입은 것으로 알던 주소. 팔만 바꿀 때 다른 곳에서 갈아입은 것을 건드리지 않게
    std::optional<bool> slim;         // 팔. png 가 있으면 그것의, 없으면 지금 스킨을 이 팔로 다시 올린다
    std::optional<std::string> cape;  // 망토의 번호. 빈 글이면 벗는다
};
struct Outcome {
    Look look;
    std::string trouble;  // 스킨은 바꿨는데 망토에서 안 된 까닭
};
using Fetch = std::function<Bytes(const std::string& url)>;
Bytes fetch(const std::string& url);  // textures.minecraft.net 의 것만. 1 MB 까지
// 입던 스킨을 folder 에 먼저 적고 바꾼다 (standard 에 있는 것은 언제든 다시 고를 수 있으니 적지 않는다). 적지 못하면 바꾸지 않는다. 스킨과 망토를 올리는 것은 저절로 다시 보내지 않는다 (벗는 것만 연결이 끊겼을 때 한 번 더. http.cpp): 모장은 잦은 요청을 막고, 심하면 계정도 잠시 막는다
Outcome apply(const login::Transport& send, const Fetch& fetch, const std::string& token, const Change& change, const std::filesystem::path& folder, const std::string& name, const std::vector<Standard>& standard = {});

// 보관함: 폴더에 든 png 들. 쓴 스킨이 여기 쌓인다. 탐색기로 넣고 빼도 된다
struct Kept {
    std::filesystem::path file;
    std::string name;   // 파일 이름에서 팔의 표시를 뺀 것
    bool slim = false;  // 그림으로 알 수 있다. 그것과 다르게 입었으면 이름 끝에 -slim 이나 -wide 가 붙는다
    Image image;        // 적힌 그대로 (read). 그릴 때는 modernSkin 으로 편다
};
std::vector<Kept> kept(const std::filesystem::path& folder);  // 새것부터. 스킨이 아닌 파일은 뺀다
std::filesystem::path keep(const Bytes& png, bool slim, const std::filesystem::path& folder, const std::string& name, bool sure = false, const std::vector<Kept>* shelf = nullptr);  // 넣는다. 같은 그림이 있으면 그것을 돌려준다. sure: 이 팔로 입은 것이 틀림없다. 있던 것의 팔도 고쳐 적는다. shelf: 이미 읽어 둔 보관함
std::filesystem::path arms(const Kept& one, bool slim);       // 이 팔로 입었다고 이름에 적는다. 새 파일 이름을 돌려준다
bool same(const Image& a, const Image& b);                    // 적힌 그림 둘이 같은가. 비치는 점의 색은 보지 않는다

Image read(const Bytes& png);   // 스킨으로 쓸 수 있는 그림인가. 적힌 그대로. 아니면 Trouble
bool thin(const Image& skin);   // 팔이 얇은 그림인가: 오른팔의 넷째 줄이 비어 있다. read 가 준 것으로 본다 (modernSkin 은 그곳을 막는다)

}  // namespace mc::wardrobe
