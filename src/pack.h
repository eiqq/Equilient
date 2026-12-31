#pragma once
// 리소스팩 읽기: 폴더나 zip, pack.mcmeta 의 overlays 와 filter, 팩 쌓기 (바닐라 MultiPackResourceManager 와 같은 규칙)
// 자원 이름은 "이름공간:경로" 로 쓴다. 예: "minecraft:textures/block/stone.png"
#include "version.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mc {

#if MC >= 260400
constexpr int kPackFormatMajor = 104, kPackFormatMinor = 0;
#else
constexpr int kPackFormatMajor = 97, kPackFormatMinor = 1;
#endif

std::pair<std::string, std::string> splitId(std::string_view id);  // 이름공간이 없으면 minecraft
std::string fullId(std::string_view id);                           // "stone" -> "minecraft:stone"
bool validNamespace(std::string_view s);
bool validPath(std::string_view s);

// 자바의 정규식을 읽는다. ponytail: 맨 앞의 (?i) 만 옮긴다. 뒤돌아보기와 \p{..} 따위는 ECMAScript 에 없어 std::regex_error 가 난다
std::regex javaPattern(const std::string& text);

class Pack {
public:
    // whole: 리소스팩이 아니라 꾸러미다 (애드온). 맨 위, assets, data 밖의 파일도 남기고 pack.mcmeta 를 보지 않는다
    static std::shared_ptr<Pack> open(const std::filesystem::path& folderOrZip, bool whole = false);
    std::shared_ptr<Pack> subtree(std::string_view prefix) const;
    static std::shared_ptr<Pack> fromZip(std::vector<std::uint8_t> bytes, bool whole = false);
    // 런처가 받아 둔 에셋(소리, 언어): assets/indexes/N.json 과 assets/objects. 바닐라에서는 클라이언트 jar 바로 위에 얹힌다
    static std::shared_ptr<Pack> fromAssetIndex(const std::filesystem::path& assetsFolder, const std::string& index);

    std::optional<std::string> read(const std::string& path) const;  // "assets/minecraft/..." (오버레이 적용됨)
    bool has(const std::string& path) const { return files.count(path) != 0; }
    std::uint64_t size(const std::string& path) const;               // 펴기 전에 아는 크기. 없으면 0
    void list(std::string_view prefix, const std::function<void(const std::string&)>& each) const;  // 이름순
    bool filters(std::string_view ns, std::string_view path) const;  // 이 팩이 아래 팩의 이 자원을 가리는가
    bool launcher = false;  // fromAssetIndex 로 만든 것

private:
    struct Entry { std::filesystem::path file; std::uint32_t offset = 0, packed = 0, size = 0; int method = 0; bool folder = false; };  // folder: 이름이 / 로 끝나는데 내용이 있다
    bool strict = false;  // 애드온의 꾸러미: 적힌 크기가 거짓이면 읽지 않는다
    struct Bytes {  // zip 전체. 파일은 메모리에 펴지 않고 윈도우가 필요한 곳만 읽게 한다 (팩 하나가 수십~수백 MB 다)
        const std::uint8_t* at = nullptr;
        std::size_t length = 0;
        std::shared_ptr<const void> owner;
        const std::uint8_t& operator[](std::size_t i) const { return at[i]; }
        const std::uint8_t* data() const { return at; }
        std::size_t size() const { return length; }
    } zip;
    std::unordered_map<std::string, Entry> files;
    std::vector<std::string> names;  // 정렬됨
    struct Blocked;
    std::shared_ptr<const Blocked> blocked;  // filter: 가리는 이름공간과 경로의 정규식. 팩을 열 때 한 번만 짠다. 파일마다 물어보므로 그때그때 짜면 파일 수만 개인 팩에서 몇 초가 걸린다

    std::string load(const Entry& e) const;
    void indexZip();
    void applyMetadata(bool whole = false);
};

class Resources {
public:
    explicit Resources(std::vector<std::shared_ptr<Pack>> bottomToTop) : packs(std::move(bottomToTop)) {}

    std::optional<std::string> read(std::string_view id) const;      // 맨 위 팩의 것
    std::optional<std::string> read(std::string_view id, std::uint64_t most) const;
    std::optional<std::string> readMeta(std::string_view id) const;  // 그 자원의 .mcmeta. 자원보다 아래 팩의 것은 쓰지 않는다
    std::vector<std::string> readStack(std::string_view id, std::size_t* builtIn = nullptr) const;  // 모든 팩의 것, 아래 팩부터. builtIn: 그 가운데 앞의 몇 개가 게임에 든 것인가 (맨 아래 팩과 런처의 에셋)
    // 모든 이름공간에서 directory 아래의 자원 이름 (끝이 suffix 인 것만, 이름순). .mcmeta 는 suffix 로 달라고 할 때만 나온다
    std::vector<std::string> list(std::string_view directory, std::string_view suffix = {}) const;
    std::size_t namespaces() const;  // 이름공간이 몇 개인가

private:
    std::vector<std::shared_ptr<Pack>> packs;
};

// 시험용 팩 목록(dev/packs.txt): 이름<TAB>폴더. 첫 줄은 바닐라이고 나머지는 바닐라 위에 얹는다
struct NamedResources { std::string name; Resources resources; };
std::vector<NamedResources> loadPackList(const std::filesystem::path& list);

}  // namespace mc
