#pragma once

#include "bytes.h"
#include "camera.h"

namespace mc {

class Entities;
struct Entity;
struct HudInput;

class Waypoints {
public:
    enum class Bar { Empty, Experience, Locator, Jump };

    // Game::handle 다음에 모든 플레이 패킷을 넣는다. WAYPOINT만 직접 소비한다.
    bool handle(int packet, Reader r);
    void tick(const Entities& entities);  // 내 플레이어의 틱마다
    bool empty() const { return points.empty(); }
    bool canJump() const { return jumpable; }
    Bar bar(const HudInput& in) const;

    // HudFeed::input 마지막에. 시점 엔티티와 실제 카메라 위치는 다를 수 있다.
    // camera.projection은 화면 흔들림을 적용하기 전, fov는 그때의 세로 시야각(도).
    Bar fill(HudInput& in, const Entities& entities, const Entity* viewer, const Camera& camera, float fov, bool running = true);

private:
    enum Kind { Empty, Vec3i, Chunk, Azimuth };
    struct Target {
        Uuid uuid{};
        std::string name, style;
        bool named = false, tree = false;
        std::uint32_t hash = 0, color = 0;
        int kind = Empty, entity = -1;
        Double3 center{};
        float angle = 0;
        double distance = 0;
        unsigned slot(unsigned mask) const { return (hash ^ (hash >> 16)) & mask; }
    };
    std::vector<Target> points;
    std::vector<std::size_t> order;
    unsigned mask = 15;
    Double3 from{};
    bool bind = false, seenXp = false, changedXp = false, jumpable = false;
    float experience = 0, jump = 0;
    int xpAge = 100, level = 0, cooldown = 0;

    void change(int op, Target t);
    void grow();
    void sort(const Double3& position);
    void link(const Uuid& uuid, int id);
};

}  // namespace mc
