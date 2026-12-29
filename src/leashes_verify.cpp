#include "leashes.h"
#include "entity_render.h"
#include "gen/packet_ids.h"

#include <charconv>
#include <fstream>
#include <sstream>

namespace mc {
int verifyDetailLeashes(const std::string& path, const Registries& reg) {
    namespace in = packets::play_in;
    Leashes ropes(path);
    std::ifstream file(path);
    Bytes attach, detach;
    int tested = 0, lineNumber = 0, quads = 0;
    std::vector<bool> seen(ropes.rules.size());
    auto expect = [&](bool pass, const char* what) {
        if (!pass) throw std::runtime_error("고삐 " + std::to_string(lineNumber) + "행 " + what);
    };
    auto packet = [&](std::string hex) {
        expect(hex.size() == 16, "패킷 길이");
        Bytes b(8);
        for (int i = 0; i < 8; ++i) {
            const char* p = hex.data() + 2*i;
            expect(std::from_chars(p,p+2,b[i],16).ptr == p+2,"패킷");
        }
        return b;
    };
    const auto light = [](const World*, int x, int y, int z) {
        return (((x+3*y-z)&15)<<20) | (((3*z+y-x)&15)<<4);
    };
    expect(int(ropes.rules.size()) == reg.size("minecraft:entity_type"), "종류 수");
    for (std::string line; std::getline(file,line);) {
        ++lineNumber;
        std::istringstream inLine(line);
        char tag = 0;
        inLine >> tag;
        if (tag == 'T') {
            int id = 0;
            std::string name;
            expect(bool(inLine >> id >> name) && reg.name("minecraft:entity_type",id) == name, "종류 번호");
            continue;
        }
        if (tag == 'P') {
            std::string a,b;
            inLine >> a >> b;
            attach = packet(a); detach = packet(b);
            continue;
        }
        int src = 0, dest = 0, mode = 0, changed = 0, count = 0;
        expect(tag == 'S' && bool(inLine >> src >> dest >> mode >> changed >> count), "표본");
        if (count == 4) ++quads;
        else if (mode == 0 && changed == 0) seen.at(std::size_t(src)) = true;
        Entities entities(reg);
        auto& e = entities.add(301,src);
        e.old = {-2.25,63.5,1.25}; e.pos = {-0.5,64.25,2.75};
        e.oldYRot = 27; e.yRot = 59; e.oldBodyYRot = -154; e.bodyYRot = 52;
        e.gameTime = 1000;
        if (changed) e.data[entityField("Camel.LAST_POSE_CHANGE_TICK")] = std::int64_t(changed);
        if (mode == 8) e.data[entityField("Entity.DATA_SHARED_FLAGS_ID")] = 1;
        if (mode == 9) e.data[entityField("AgeableMob.DATA_BABY_ID")] = true;
        if (mode == 10) e.data[entityField("Entity.DATA_POSE")] = std::string("sitting");
        if (mode == 11) e.attributes["minecraft:scale"] = 1.6875;
        expect(ropes.handle(in::SET_ENTITY_LINK,Reader(attach),entities), "연결 처리");
        expect(!ropes.holder(301,entities), "늦게 오는 주인");
        entities.playerId = mode == 2 || mode == 12 ? 302 : -1;
        auto& h = entities.add(302,dest);
        h.old = {4.5,69.375,-3.5}; h.pos = {5.5,70.375,-1.5};
        h.oldYRot = -38; h.yRot = -25; h.oldXRot = -21; h.xRot = 5;
        h.oldBodyYRot = 88; h.bodyYRot = 123;
        if (mode == 1 || mode == 2) h.data[entityField("Avatar.DATA_PLAYER_MAIN_HAND")] = std::string("left");
        if (mode >= 3 && mode <= 7) {
            h.data[entityField("Entity.DATA_POSE")] = std::string(mode == 3 ? "swimming" : mode == 4 ? "crouching" :
                                                                 mode == 6 ? "spin_attack" : "fall_flying");
            if (mode == 5) h.data[entityField("Entity.DATA_SHARED_FLAGS_ID")] = 128;
            if (mode == 6) h.data[entityField("LivingEntity.DATA_LIVING_ENTITY_FLAGS")] = 4;
            h.oldHeadYRot = 173; h.headYRot = -142;
            h.motion = {0.25,-0.125,0.375};
        }
        expect(ropes.holder(301,entities) == &h, "주인 확인");
        EntityView v;
        v.partialTick = 0.375f;
        ropes.extract(v,e,h,true,nullptr,light);
        expect(int(v.leashes.size()) == count, "줄 수");
        for (const auto& rope : v.leashes) {
            for (double a : rope.offset) {
                double b = 0;
                expect(bool(inLine >> b) && a == b,"시작점");
            }
            for (double a : rope.end) {
                double b = 0;
                expect(bool(inLine >> b) && a == b,"끝점");
            }
            int start = 0, end = 0;
            bool slack = false;
            expect(bool(inLine >> start >> end >> slack), "빛");
            expect(rope.startLight == start && rope.endLight == end, "양 끝의 빛");
            expect(rope.slack == slack,"늘어짐");
        }
        std::string extra;
        expect(!(inLine >> extra), "남은 열");
        expect(ropes.handle(in::SET_ENTITY_LINK,Reader(detach),entities) && !ropes.holder(301,entities), "연결 해제");
        ++tested;
    }
    for (std::size_t i = 0; i < seen.size(); ++i)
        expect(seen[i] == bool(ropes.rules[i].flags & 1), "종류별 표본 누락");
    expect(tested == (MC >= 260400 ? 209 : 208) && quads == 64, "표본 수");
    return tested;
}
}  // namespace mc
