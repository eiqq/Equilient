// 내 몸과 손. 부활하거나 월드를 옮긴 뒤의 내 손: 바닐라는 그때마다 LocalPlayer 를 새로 만들어, 손의 기준각과 든 것과 휘두르기가 처음으로 돌아가고 불사의 토템 연출만 이어진다
// 사용: verify_self      dev/client.txt 와 dev/assets.txt 를 쓴다
#include "../connection.h"
#include "../entity_motion.h"
#include "../gen/packet_ids.h"
#include "../player.h"
#include "../renderer.h"
#include "crash.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

using namespace mc;
namespace fs = std::filesystem;
static int bad = 0, count = 0;
static void check(bool ok, const std::string& what) { count++, bad += !ok, ok ? 0 : std::printf("틀림: %s\n", what.c_str()); }
static std::string firstLine(const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    if (!std::getline(in, line)) throw std::runtime_error("읽을 수 없음: " + p.u8string());
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    return line;
}

static Writer spawn(Writer w, const char* dimension) {
    w.varint(0).utf(dimension);
    if constexpr (MC < 260400) w.i64(0);
    w.varint(0).varint(0);
    if constexpr (MC < 260400) w.boolean(false);
    return w.boolean(false).boolean(false).varint(0).varint(63);
}
static void send(Game& game, int id, const Writer& body) { game.handle(State::Play, {id, body.data}); }
static void join(Game& game) {
    Writer dim, biome, login;
    dim.utf("dimension_type").varint(1).utf("overworld").boolean(false), biome.utf("worldgen/biome").varint(1).utf("plains").boolean(false);  // 내용은 jar 에서
    game.registries.readRegistryData(Reader(dim.data)), game.registries.readRegistryData(Reader(biome.data));
    login.i32(1).boolean(false).varint(0).varint(1).varint(2).varint(2).boolean(false).boolean(true).boolean(false);
    send(game, packets::play_in::LOGIN, spawn(login, "lobby").boolean(true).boolean(false));
}

int main() try {
    SetConsoleOutputCP(CP_UTF8);
    reportCrashes();
    const auto jar = Pack::open(fs::u8path(firstLine("dev/client.txt")));
    const std::string assets = firstLine("dev/assets.txt");
    const std::size_t tab = assets.find('\t');
    Game game("data", jar);
    Options options;
    const ShaderCompiler compiler("dev/natives/shaderc.dll");
    gpu::Device device(false);
    const auto baked = std::make_shared<Baked>(device, compiler, std::vector<std::shared_ptr<Pack>>{jar, Pack::fromAssetIndex(fs::u8path(assets.substr(0, tab)), assets.substr(tab + 1))}, options, "data", "dev/natives");
    join(game);
    std::string here = "lobby";
    Renderer renderer(baked, game, options, "data");
    Interaction play(game, "data");
    play.inventory.item(0) = newItemStack("minecraft:diamond_sword"), play.inventory.item(40) = newItemStack("minecraft:shield");
    FirstPerson& self = *renderer.play(play);
    const FirstPersonHands& h = self.held();
    auto me = [&]() -> Entity& { return *game.entities.find(1); };
    auto look = [&](float yaw, float pitch) { me().yRot = me().oldYRot = yaw, me().xRot = me().oldXRot = pitch; };
    auto ticks = [&](int n) { while (n-- > 0) self.tick(); };
    auto bob = [&](float oldY, float y, float oldX, float x) { return h.oldYBob == oldY && h.yBob == y && h.oldXBob == oldX && h.xBob == x; };
    auto camera = [&](int id) { send(game, packets::play_in::SET_CAMERA, Writer().varint(id)); };
    auto lend = [&] { game.entities.add(2, game.registries.id("minecraft:entity_type", "minecraft:pig")), camera(2); };

    for (const bool newWorld : {true, false})
        for (const int keep : {0, 3}) {
            const std::string name = std::string(newWorld ? "월드 이동" : "같은 월드의 부활") + (keep ? ", 이어받기: " : ": ");
            look(170, 20), ticks(40);
            check(std::abs(h.yBob - 170) < 0.001f && std::abs(h.xBob - 20) < 0.001f && h.slots[1].height == 1 && h.slots[0].visible.item == "minecraft:diamond_sword" && h.slots[1].visible.item == "minecraft:shield", name + "떠나기 전");
            self.protect(1);
            check(self.activating(), name + "토템이 나온다");
            me().startSwing(false, "whack", 6), ticks(2);
            check(h.attack.hand == FirstPersonHands::Main, name + "휘두르는 중");

            if (newWorld) here = here == "lobby" ? "arena" : "lobby";
            send(game, packets::play_in::RESPAWN, spawn({}, here.c_str()).u8(std::uint8_t(keep))), game.ready = false;
            check(me().yRot == (keep ? 170.0f : -180.0f), name + "몸은 패킷대로 새로 생긴다");
            look(90, 45), ticks(3);
            check(bob(0, 0, 0, 0), name + "불러오는 동안 기준각은 0");
            check(h.slots[0].height == 0 && h.slots[0].visible.empty() && h.slots[1].visible.empty() && h.attack.hand == FirstPersonHands::Neither, name + "불러오는 동안은 빈손");
            check(self.activating(), name + "토템은 이어진다");

            game.ready = true, look(0, 0), ticks(1);
            lend(), ticks(1);
            check(bob(0, 0, 0, 0), name + "눈을 빌려준 뒤에도 기준각이 떨리지 않는다");
            camera(1), look(80, 40), ticks(1);
            check(bob(0, 40, 0, 20), name + "내 눈으로 돌아오면 반씩 따라간다");
            me().startSwing(true, "stab", 6), ticks(1);
            check(h.attack.hand == FirstPersonHands::Off && h.attack.type == FirstPersonHands::Swing::Stab, name + "새 몸의 첫 휘두르기");
            ticks(40);
            check(!self.activating(), name + "토템이 끝난다");
            send(game, packets::play_in::REMOVE_ENTITIES, Writer().varint(1).varint(2));
        }

    // 몸이 그대로면 아무것도 되돌리지 않는다
    look(170, 20), ticks(40), lend(), ticks(3);
    check(std::abs(h.yBob - 170) < 0.001f && h.slots[1].height == 1, "눈만 빌려주면 기준각과 손은 그대로");
    // 관전자인가는 둘이다. 화면과 캐고 쓰는 것은 서버가 바꾸라고 한 모드를, 몸은 접속자 목록에 적힌 모드를 따른다 (MultiPlayerGameMode.isSpectator, Player.isSpectator).
    // 앞의 것만 관전자로 보내 손과 단축바를 감추고, 몸은 걷게 두는 서버가 있다. 몸까지 관전자로 치면 바닥으로 빠지고 서버가 되돌려 놓아 공중에 묶인다
    PlayerControl control(game, "data");
    Connection nowhere;
    const auto list = [&](int mode) { send(game, packets::play_in::PLAYER_INFO_UPDATE, Writer().u8(packet::PlayerInfoUpdate::AddPlayer | packet::PlayerInfoUpdate::UpdateGameMode).varint(1).uuid(game.myUuid).utf("Tester").varint(0).varint(mode)); };
    const auto shown = [&](int mode) { send(game, packets::play_in::GAME_EVENT, Writer().u8(3).f32(float(mode))); };
    const auto abilities = [&](int flags) { send(game, packets::play_in::PLAYER_ABILITIES, Writer().u8(std::uint8_t(flags)).f32(.05f).f32(.1f)); };
    const auto swaps = [&] {  // 바꿔 들기를 눌렀을 때 보내는가
        int n = 0;
        InteractionInput in;
        in.swap = 1, in.hit = HitResult{};
        play.tick([&](int id, const Writer&) { n += id == packets::play_out::PLAYER_ACTION; }, in);
        return n == 1;
    };
    const auto stands = [&] { return control.tick(nowhere, 0, play), !control.body().spectator; };
    camera(1);
    check(!game.ghost() && stands(), "접속자 목록에 내가 없으면 관전자가 아니다");
    list(0), shown(0), abilities(0);
    check(!game.spectator() && !game.ghost() && stands() && swaps(), "서바이벌");
    shown(3), abilities(0);
    check(game.spectator() && !game.ghost() && stands() && !control.body().flying && swaps(), "화면만 관전자: 몸은 땅에 서고 바꿔 들기도 된다");
    list(3), abilities(7);
    check(game.spectator() && game.ghost() && !stands() && control.body().flying && !swaps(), "진짜 관전자: 벽을 지나고 날며, 바꿔 들지 못한다");
    shown(0), abilities(0);
    check(!game.spectator() && game.ghost() && !stands() && !control.body().flying, "목록에만 관전자: 화면은 그대로이고 몸은 벽을 지난다");
    // 나를 탄 액자도 블록 칸에 맞춰 붙는다 (HangingEntity.setPos). 내 머리를 그대로 따라오면 눈이 상자 안에 들어가 우클릭을 모두 가로챈다
    const int kFrame = 50;
    send(game, packets::play_in::ADD_ENTITY, Writer().varint(kFrame).uuid(Uuid{}).varint(game.registries.id("minecraft:entity_type", "item_frame")).f64(0).f64(64).f64(0).u8(0).u8(0).u8(0).u8(0).varint(3));
    send(game, packets::play_in::SET_PASSENGERS, Writer().varint(1).varint(1).varint(kFrame));
    me().pos = me().old = {8.3, 64.0, 8.7}, look(0, 0), game.entities.carry(me());
    const Double3 hung = game.entities.find(kFrame)->pos;
    check(hung == Double3{8.5, 65.5, 8.03125}, "나를 탄 액자의 자리: " + std::to_string(hung[0]) + " " + std::to_string(hung[1]) + " " + std::to_string(hung[2]));
    check(pick(game).entity != kFrame, "나를 탄 액자가 조준을 가로채지 않는다");
    list(0);
    check(!game.ghost() && stands() && swaps(), "돌아온다");
    // 디스플레이의 상자. 크기가 음수여도 위아래와 양옆이 뒤집히지 않는다 (new AABB)
    DisplayState d;
    const auto box = [&](float width, float height, const Double3& low, const Double3& high) {
        d.width = width, d.height = height;
        const Box b = motion::displayBox(d, {10, 70, 10});
        return std::equal(low.begin(), low.end(), b.min) && std::equal(high.begin(), high.end(), b.max);
    };
    check(box(4, 3, {8, 70, 8}, {12, 73, 12}), "디스플레이의 상자");
    check(box(4, -3, {8, 67, 8}, {12, 70, 12}), "높이가 음수면 아래로 뻗는다");
    check(box(-4, -3, {8, 67, 8}, {12, 70, 12}), "너비가 음수여도 같은 상자");
    std::printf("내 몸과 손 %d/%d\n", count - bad, count);
    return bad ? 1 : 0;
} catch (const std::exception& e) { return std::printf("실패: %s\n", e.what()), 1; }
