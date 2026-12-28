#pragma once
#include "entities.h"

namespace mc {
struct EntityView;
struct Camera;

class Leashes {
public:
    explicit Leashes(const std::filesystem::path& table = "data/detail_leashes.tsv");
    // Entities::handle 직전에 호출한다. 연결 패킷만 소비한다.
    bool handle(int packet, Reader r, const Entities& entities);
    void clear() { links.clear(); buckets.fill(0); }
    // 거리 검사 통과 후 본체가 시야 밖일 때만 보탠다.
    bool visible(const Entity& e, const Entities& entities, const Camera& camera, float partial) const;
    void fill(EntityView& view, const Entity& e, const Entities& entities, const World& world, bool firstPerson = true) const;

private:
    struct Link {
        int id, dest;
        mutable bool resolved = false;
        std::shared_ptr<const Entity> removed;
    };
    struct Quad { double shift = 0, depth = 0, side = 0, height = 0; };
    struct Rule {
        enum Hand { Ordinary, Player, Villager, Knot } hand = Ordinary;
        enum Light { Normal, Full, GlowSquid, GlowFrame, Orb } light = Normal;
        int flags = 0;
        bool fireproof = false, camel = false;
        float extraWidth = 0, extraHeight = 0;
        double y = 0, z = 0;
        Quad attach, hold;
    };
    std::vector<Rule> rules;
    int knot = -1, happy = -1;
    std::vector<Link> links;
    // 번호가 아무리 커도 고정 크기다. 보통은 한 칸만 보고 끝난다.
    std::array<unsigned, 1024> buckets{};
    static unsigned bucket(int id) { return unsigned(id) & 1023u; }
    void unlink(int id);
    void remove(int id, const Entities& entities);
    const Entity* holder(int id, const Entities& entities) const;
    using Light = int (*)(const World*, int, int, int);
    void extract(EntityView&, const Entity&, const Entity&, bool, const World*, Light) const;
    friend int verifyDetailLeashes(const std::string&, const Registries&);
};
}  // namespace mc
