#include "teams.h"

#include "game.h"
#include "gen/packet_ids.h"

#include <fstream>

namespace mc {
namespace {

// 실제 팀 패킷을 거쳐 이름·UUID와 주인 연결을 확인한다. 자바 대조 행 수에는 넣지 않는다.
void verifyOwners(Game& g) {
    constexpr int base = 100001;
    for (int i = 0; i < 3; ++i)
        if (g.entities.find(base + i)) throw std::runtime_error("검사용 엔티티 번호가 겹침");
    struct Restore {
        Game& game;
        int oldId = game.playerId;
        Scoreboard board = std::move(game.scoreboard);
        std::map<Uuid, packet::PlayerInfo> players = std::move(game.players);
        ~Restore() {
            game.playerId = oldId;
            game.scoreboard = std::move(board);
            game.players = std::move(players);
            game.entities.handle(packets::play_in::REMOVE_ENTITIES, Reader(Writer().varint(3).varint(base).varint(base+1).varint(base+2).data));
        }
    } restore{g};
    g.playerId = base;
    auto& player = g.entities.add(base, g.registries.id("minecraft:entity_type", "player"));
    player.uuid[15] = 1;
    g.players[player.uuid].profile = parseSnbt("{name:'owner'}");
    const int wolf = g.registries.id("minecraft:entity_type", "wolf");
    auto& a = g.entities.add(base+1, wolf);
    auto& b = g.entities.add(base+2, wolf);
    a.uuid[15] = 2;
    b.uuid[15] = 3;
    const int flags = entityField("TamableAnimal.DATA_FLAGS_ID"), owner = entityField("TamableAnimal.DATA_OWNERUUID_ID");
    a.data.at(flags) = b.data.at(flags) = 4;
    a.data.at(owner) = b.uuid;
    b.data.at(owner) = player.uuid;
    auto join = [&](const char* team, const char* member) {
        Writer w;
        w.utf(team).u8(packet::SetPlayerTeam::Join).varint(1).utf(member);
        g.scoreboard.handle(packets::play_in::SET_PLAYER_TEAM, Reader(w.data), g.registries);
    };
    for (const char* team : {"red", "blue"}) g.scoreboard.teams[team];  // 만들지 않은 팀에는 넣을 수 없다
    join("red", "owner");
    auto* red = &g.scoreboard.teams.at("red");
    red->collision = 3;
    if (teams::teamOf(g,a) != red || teams::pushesPlayer(g,a)) throw std::runtime_error("주인 팀 상속");
    a.data.at(flags) = 0;
    if (teams::teamOf(g,a) || !teams::pushesPlayer(g,a)) throw std::runtime_error("길들지 않은 엔티티");
    a.data.at(flags) = 4;
    b.data.at(owner) = a.uuid;
    if (teams::teamOf(g,a)) throw std::runtime_error("주인 순환");
    b.data.at(owner) = player.uuid;
    join("blue", "00000000-0000-0000-0000-000000000003");
    if (teams::teamOf(g,a) != red) throw std::runtime_error("중간 주인의 팀");
    join("blue", "00000000-0000-0000-0000-000000000002");
    if (teams::teamOf(g,a) != &g.scoreboard.teams.at("blue") || !teams::pushesPlayer(g,a)) throw std::runtime_error("직접 지정된 팀");

    // 서버가 접속자 목록에서 뺀 사람(Citizens 의 NPC): 몸이 있는 동안에는 프로필과 팀이 그대로다. 목록에 다시 넣은 것은 새 몸부터 쓴다
    const auto name = [&](const Entity& e) { const auto* info = g.infoOf(e); return info ? info->profile.string("name") : std::string("없음"); };
    const auto id = player.uuid;
    g.handle(State::Play, {packets::play_in::PLAYER_INFO_REMOVE, Writer().varint(1).uuid(id).data});
    if (g.players.count(id) || name(player) != "owner" || teams::teamOf(g,player) != red) throw std::runtime_error("목록에서 빠진 사람의 프로필");
    g.players[id].profile = parseSnbt("{name:'other'}");
    if (name(player) != "owner") throw std::runtime_error("다시 넣은 목록은 있던 몸을 바꾸지 않는다");
    auto& reborn = g.entities.add(base, player.type);
    reborn.uuid = id;
    if (name(reborn) != "other" || teams::teamOf(g,reborn)) throw std::runtime_error("새 몸은 지금 목록의 것을 쓴다");
}

}  // namespace

// 플러그인은 가짜 엔티티에 음수 번호를 주기도 하고, 글을 바꾸려고 같은 번호와 UUID 로 다시 소환하기도 한다
static void verifyFakes(Game& g) {
    namespace in = packets::play_in;
    constexpr int stand = -1, text = -77;
    const int player = g.registries.id("minecraft:entity_type", "player"), display = g.registries.id("minecraft:entity_type", "text_display");
    auto& mount = g.entities.add(stand, g.registries.id("minecraft:entity_type", "armor_stand"));
    mount.pos = {100, 70, 100};
    g.entities.add(text, player);
    g.entities.handle(in::SET_PASSENGERS, Reader(Writer().varint(stand).varint(1).varint(text).data));
    const Entity* rider = g.entities.find(text);
    if (!rider || !rider->rides() || rider->vehicle != stand || g.entities.root(*rider) != stand) throw std::runtime_error("번호가 음수인 것에 태움");
    g.entities.tick();
    if (rider->pos[0] != 100 || rider->pos[2] != 100) throw std::runtime_error("번호가 음수인 것에 탄 자리");
    g.entities.handle(in::SET_PASSENGERS, Reader(Writer().varint(stand).varint(0).data));
    if (rider->rides()) throw std::runtime_error("번호가 음수인 것에서 내림");
    int last = -1;
    for (int i = 0; i < 3; i++) {
        auto& e = g.entities.add(text, display);
        g.entities.handle(in::SET_ENTITY_DATA, Reader(Writer().varint(text).u8(0xFF).data)), e.display->contentChanged = e.display->changed = true, g.entities.tick();
        if (!e.display || e.display->contents == last) throw std::runtime_error("같은 번호로 다시 소환한 디스플레이의 내용을 가린다");
        last = e.display->contents;
    }
    if (BlockEntity{}.revision == BlockEntity{}.revision) throw std::runtime_error("새로 생긴 블록 엔티티끼리 가린다");
    g.entities.handle(in::REMOVE_ENTITIES, Reader(Writer().varint(2).varint(stand).varint(text).data));
}

int verifyDetailTeams(const std::string& path, Game& game) {
    std::ifstream file(path);
    Scoreboard::Team a, b;
    int checks = 0, same = 0, flags = 0;
    bool expected = false;
    while (file >> a.collision >> b.collision >> same >> flags >> expected) {
        const auto* source = a.collision < 0 ? nullptr : &a;
        const auto* target = b.collision < 0 ? nullptr : same ? &a : &b;
        const bool value = teams::pushableBy(source, target, (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0);
        if (value != expected) throw std::runtime_error(path + " 줄 " + std::to_string(checks + 1));
        ++checks;
    }
    if (!file.eof() || checks != 232) throw std::runtime_error(path + " 팀 검사 행 수");
    verifyOwners(game), verifyFakes(game);
    return checks;
}

}  // namespace mc
