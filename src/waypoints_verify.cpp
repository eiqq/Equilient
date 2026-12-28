#include "waypoints.h"

#include "entities.h"
#include "gen/packet_ids.h"
#include "hud.h"

#include <fstream>
#include <sstream>

namespace mc {

int verifyDetailWaypoints(const std::string& path) {
    std::ifstream data(path);
    if (!data) throw std::runtime_error(path);
    Registries reg("data/registries.tsv", nullptr);
    Entities world(reg);
    const int player = reg.id("minecraft:entity_type", "player");
    auto& viewer = world.add(1, player);
    auto& other = world.add(2, player);
    world.playerId = 1;
    viewer.uuid[7] = 5;
    viewer.uuid[15] = 7;
    viewer.pos = {2,64,-3};
    other.uuid = {255,255,255,255,255,255,255,254,0,0,0,0,0,0,0,88};
    other.pos = {1.25,66.75,9.5};
    other.old = {2,66,8};
    Waypoints manager;
    HudInput hud;
    hud.partial = .25f;
    Camera camera;
    camera.projection = Mat4::perspective(70, 800.f / 600, .05f, 512);
    const auto bits = [](double d) {
        std::int64_t b;
        std::memcpy(&b, &d, sizeof(b));
        return b;
    };
    const auto bar = [](Waypoints::Bar b) {
        constexpr const char* names[] = {"EMPTY", "EXPERIENCE", "LOCATOR", "JUMPABLE_VEHICLE"};
        return names[int(b)];
    };
    int checks = 0, frames = 0, packetsRead = 0, priorities = 0, xp = 0, dots = 0;
    std::size_t at = 0;
    const auto require = [&](bool ok) {
        if (!ok) throw std::runtime_error(path + " 줄 " + std::to_string(checks + 1));
    };
    const auto endFrame = [&] {
        if (!frames) return;
        require(at ? at == hud.waypoints.size() : (hud.waypoints.size() == 1 && hud.waypoints[0].camera));
        at = 0;
    };
    std::string line;
    while (std::getline(data, line)) {
        std::istringstream row(line);
        char op = 0;
        row >> op;
        if (op == 'P') {
            std::string hex;
            bool present = false;
            row >> hex >> present;
            require(!(hex.size() % 2));
            Bytes bytes;
            for (std::size_t i = 0; i < hex.size(); i += 2)
                bytes.push_back(std::uint8_t(std::stoul(hex.substr(i,2), nullptr, 16)));
            require(manager.handle(packets::play_in::WAYPOINT, Reader(bytes)) && !manager.empty() == present);
            ++packetsRead;
        } else if (op == 'B') {
            std::string expected;
            int mode = 0, mount = 0;
            row >> mode >> mount >> hud.ticksSinceExperience >> expected;
            hud.survival = mode == 0 || mode == 2;
            hud.spectator = mode == 3;
            hud.jumpable = mount != 0;
            hud.jump = mount == 2 ? .5f : 0;
            hud.jumpCooldown = mount == 3 ? 2 : 0;
            require(expected == bar(manager.bar(hud)));
            ++priorities;
        } else if (op == 'X') {
            std::string expected;
            float progress = 0;
            row >> progress >> expected;
            hud.survival = true;
            hud.spectator = false;
            for (int i = 0; i < 55; ++i) manager.tick(world);
            manager.handle(packets::play_in::SET_EXPERIENCE, Reader(Writer().f32(progress).varint(2).varint(12).data));
            require(expected == bar(manager.fill(hud,world,&viewer,camera,70)));
            require(hud.experience == progress && hud.level == 2 && hud.needsExperience);
            ++xp;
        } else if (op == 'F') {
            endFrame();
            if (!frames) for (int i = 0; i < 100; ++i) manager.tick(world);
            float yaw = 0, pitch = 0;
            row >> yaw >> pitch;
            camera.look({2.25,65.75,-3.125}, yaw, pitch);
            require(manager.fill(hud,world,&viewer,camera,70) == Waypoints::Bar::Locator);
            ++frames;
        } else if (op == 'W') {
            int hash = 0, color = 0, pitch = 0;
            std::int64_t yaw = 0, distance = 0;
            std::string style;
            row >> hash >> style >> color >> yaw >> distance >> pitch;
            require(at < hud.waypoints.size());
            const auto& p = hud.waypoints[at++];
            require(!p.camera && p.idHash == hash && p.style == style && p.color.value_or(0) == std::uint32_t(color)
                && bits(p.yaw) == yaw && bits(p.distanceSq) == distance && p.pitch == pitch);
            ++dots;
        } else require(false);
        require(!row.fail());
        ++checks;
    }
    endFrame();
    require(frames == 8 && priorities == 64 && xp == 6 && packetsRead == 35 && dots == 151);
    auto& horse = world.add(3, reg.id("minecraft:entity_type", "horse"));
    horse.passengers.push_back(viewer.id);
    horse.equipment["saddle"] = newItemStack("minecraft:saddle");
    viewer.vehicle = horse.id;
    manager.tick(world);
    require(manager.fill(hud,world,&viewer,camera,70) == Waypoints::Bar::Locator && hud.jumpable);
    horse.jumpScale = .5f;
    manager.tick(world);
    require(manager.fill(hud,world,&viewer,camera,70) == Waypoints::Bar::Jump && hud.jump == .5f);
    horse.jumpScale = 0;
    manager.handle(packets::play_in::SET_EXPERIENCE, Reader(Writer().f32(.7f).varint(3).varint(30).data));
    manager.tick(world);
    require(manager.fill(hud,world,&viewer,camera,70) == Waypoints::Bar::Experience && !hud.waypoints.empty());
    hud.hidden = true;
    manager.fill(hud,world,&viewer,camera,70);
    require(hud.waypoints.empty());
    return checks;
}

}  // namespace mc
