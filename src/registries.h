#pragma once
// 번호 <-> 이름. 게임에 박힌 것(data/registries.tsv)과 접속할 때 서버가 주는 것(차원, 바이옴, 마법 부여 등)을 함께 다룬다.
#include "nbt.h"
#include "pack.h"

#include <map>
#include <set>

namespace mc {

class Registries {
public:
    // vanillaData 는 클라이언트 jar. 서버가 "바닐라와 같다"며 내용을 생략한 항목을 그 안의 data/ 에서 채운다
    Registries(const std::filesystem::path& builtinTsv, std::shared_ptr<Pack> vanillaData);

    void readRegistryData(Reader r);  // configuration/registry_data
    void readTags(Reader r);          // configuration, play 의 update_tags
    void collectRegistry(Reader r);
    void collectTags(Reader r);
    void selectKnownPacks(Reader r, bool any = false);  // any: 버전의 이름이 달라도 (26.4 의 녹화를 26.4.1 에서. 기본 데이터는 같다)
    Writer knownPacks() const;
    void finishConfiguration();
    void dropPending() { pending.clear(); }  // 설정하던 도중에 그만둔다 (다시 보기를 되감을 때)

    int size(const std::string& registry) const;
    int id(const std::string& registry, std::string_view name) const;     // 없으면 -1. 이름에 minecraft: 를 빼도 된다
    const std::string& name(const std::string& registry, int id) const;   // 없으면 빈 문자열
    const Nbt* value(const std::string& registry, int id) const;          // 서버가 주는 레지스트리의 내용. 없으면 nullptr
    bool tagged(const std::string& registry, std::string_view tag, int id) const;
    const std::set<int>* tag(const std::string& registry, std::string_view tag) const;
    std::vector<std::string> tagsOf(const std::string& registry, int id) const;  // 이것이 든 태그 모두, 이름 순
    int tagRevision = 0;  // 서버가 태그를 새로 줄 때마다 커진다
    struct Features {
        // 26.3의 블록과 아이템은 모두 vanilla를 요구한다.
        bool vanilla = true, minecarts = false, redstone = false, trades = false;
    } features;

private:
    struct Registry {
        std::vector<std::string> names;
        std::map<std::string, int, std::less<>> ids;
        std::vector<Nbt> values;
        std::map<std::string, std::set<int>, std::less<>> tags;
    };
    using Table = std::map<std::string, Registry>;
    Table all, pending;
    std::set<std::string> replacing, remote;
    std::vector<std::string> selected;
    bool negotiated = false;
    static void readTagsInto(Reader r, Table& table);
    void append(Reader r, const std::string& key, Registry& reg);
    std::shared_ptr<Pack> vanilla;
};

}  // namespace mc
