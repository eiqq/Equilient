#include "interaction.h"
#include "entity_motion.h"
#include "rows.h"

#include <algorithm>
#include <charconv>

namespace mc {
namespace interaction_detail { int plantClass(const std::string& cls); }
namespace {

enum BlockAction {
    StaticRule, Bed, Master, Gate, Door, Circuit, Comparator, Wire, Bell, RedOre, Note, Sign, Hanging, WallHanging,
    Shelf, Books, Pot, FirePit, Lectern, Jukebox, Hive, Cake, Candle, CandleCake, Composter, FlowerPot, Statue,
    WeatheringStatue, Anchor, Vault, Tnt, Pumpkin, Berry, Cauldron, LavaCauldron, WaterCauldron, SnowCauldron
};
enum BlockItemAction {
    Other, Bucket, WaterBucket, LavaBucket, SnowBucket, Potion, Bottle, Banner, DyedBox, HangingSign, Honeycomb,
    Shears, BoneMeal, Glowstone, Igniter
};
enum { Kind, Content, SupportsWire, PlantClass, AnalogType = 6 };
enum { ItemKind, Potted, SignTool, WithCandle, Tags };
enum { BookTag = 1, DouseTag = 2, LecternTag = 4, NoteTag = 8, CandleTag = 16, AxeTag = 32, WashTag = 64 };
enum { Facing, Value, Changed, WireFlags, WirePattern, Reverse, Partner };
enum { SolidSource = -1, Crafter = -2, Sensor = -3, Command = -4 };

const std::string kItem = "minecraft:item";
constexpr int horizontal[] = {3, 4, 2, 5};

std::string_view field(std::string_view props, std::string_view key) {
    while (!props.empty()) {
        const auto end = props.find(',');
        auto pair = props.substr(0, end);
        if (pair.size() > key.size() && pair[key.size()] == '=' && pair.substr(0, key.size()) == key)
            return pair.substr(key.size() + 1);
        if (end == props.npos) break;
        props.remove_prefix(end + 1);
    }
    return {};
}

int bookSlot(const HitResult& hit) {
    double x = hit.location[0] - hit.pos.x, z = hit.location[2] - hit.pos.z;
    float u = float(hit.face == 2 ? 1-x : hit.face == 3 ? x : hit.face == 4 ? z : 1-z);
    float v = 1.f - float(hit.location[1] - hit.pos.y);
    return std::clamp(mth::floor(u * 16.f / (16.f/3.f)), 0, 2) + 3 * std::clamp(mth::floor(v * 2.f), 0, 1);
}

int wireIndex(int power, int pattern) {
    for (int bit = 0; bit < 8; bit += 2) power = 3*power + ((pattern >> bit) & 3);
    return power;
}

bool clickCommand(const BlockEntity& sign, const Entity& player, int rotation) {
    double dx = player.pos[0] - (sign.pos.x + .5), dz = player.pos[2] - (sign.pos.z + .5);
    float angle = float(motion::atan2(dz, dx) * 180.f / kPi) - 90.f;
    bool front = std::abs(mth::wrapDegrees(rotation * 22.5f - angle)) <= 90.f;
    const auto* side = sign.data.find(front ? "front_text" : "back_text");
    const auto* lines = side ? side->find("messages") : nullptr;
    if (lines) for (const auto& line : lines->list) {
        auto* event = line.find("click_event");
        if (event && event->string("action") == "run_command") return true;
    }
    return false;
}

bool waterPotion(const ItemStack& stack) {
    auto c = stack.component("minecraft:potion_contents");
    if (!c) return false;
    auto effects = c->find("custom_effects");
    auto potion = c->type == Nbt::String ? c : c->find("potion");
    return (!effects || effects->list.empty()) && potion && (potion->text == "minecraft:water" || potion->text == "water");
}

int containerOutput(const Nbt& contents, int slots) {
    auto fullness = [](const Nbt& value) {
        auto stack = itemFromNbt(value);
        auto limit = stack.component("minecraft:max_stack_size");
        return stack.empty() ? 0.f : float(stack.count) / float(limit ? std::clamp(limit->i32(), 1, 64) : 64);
    };
    float fill = 0;
    if (auto one = contents.find("item")) fill = fullness(*one);
    if (auto list = contents.find("Items")) {
        for (const auto& stack : list->list) fill += slots == Crafter ? 1.f : fullness(stack);
    }
    if (slots == Crafter) {
        if (auto disabled = contents.find("disabled_slots")) fill += float(disabled->numbers.size());
        return int(fill);
    }
    return fill > 0 ? 1 + mth::floor(fill / float(slots) * 14.f) : 0;
}

int frameOutput(const Game& game, BlockPos p, int direction) {
    static const int regular = game.registries.id("minecraft:entity_type", "item_frame");
    static const int glow = game.registries.id("minecraft:entity_type", "glow_item_frame");
    static const int shown = entityField("ItemFrame.DATA_ITEM"), turn = entityField("ItemFrame.DATA_ROTATION");
    static const int facing = entityField("HangingEntity.DATA_DIRECTION");
    int count = 0, output = 0;
    game.entities.each([&](const Entity& e) {
        if ((e.type != regular && e.type != glow) || motion::value(e, facing, 3) != direction) return;
        auto b = entityBox(e);
        if (b.max[0] <= p.x || b.max[1] <= p.y || b.max[2] <= p.z || b.min[0] >= p.x+1 || b.min[1] >= p.y+1 || b.min[2] >= p.z+1) return;
        ++count;
        auto stack = e.get<ItemStack>(shown);
        if (stack && !stack->empty()) output = motion::value<int>(e, turn) % 8 + 1;
    });
    return count == 1 ? output : -1;
}

using Rows = std::vector<std::array<int,8>>;

int comparatorState(const Game& game, BlockPos p, int s, const Rows& use, const Rows& states, const Rows& placement) {
    auto state = [&](BlockPos q) { return game.world.block(q.x, q.y, q.z); };
    auto block = [&](int n) -> const auto& { return use[game.blocks[n].block]; };
    auto step = [](BlockPos q, int d) { return BlockPos{q.x+kSteps[d][0], q.y+kSteps[d][1], q.z+kSteps[d][2]}; };
    auto stored = [&](BlockPos q) {
        const auto* be = game.world.blockEntity(q);
        return be ? be->data.i32("OutputSignal") : 0;
    };
    auto signal = [&](BlockPos q, int d, bool direct, bool control) {
        const int n = state(q);
        if (block(n)[Kind] == Comparator)
            return states[n][Facing] == d && states[n][Partner] ? stored(q) : 0;
        if (control && block(n)[AnalogType] == SolidSource) return 15;
        if (block(n)[Kind] == Wire && control) return states[n][WirePattern] >> 8;
        return placement[n][1] & ((direct ? 64 : 1) << d) ? states[n][WirePattern] >> 8 : 0;
    };
    auto analog = [&](BlockPos q) {
        const int n = state(q), kind = block(n)[Kind], type = block(n)[AnalogType];
        int value = ((states[n][WireFlags] >> 6) & 31) - 1;
        if (value < 0) return value;
        auto be = game.world.blockEntity(q);
        if (!be) return value;
        if (type == Command) return be->data.i32("SuccessCount");
        if (type == Sensor) return states[n][Value] ? be->data.i32("last_vibration_frequency") : 0;
        if (kind == Shelf || kind == Books) return 0;
        if (kind == Jukebox) {
            auto item = be->data.find("RecordItem");
            if (!item) return 0;
            auto stack = itemFromNbt(*item);
            if (auto song = stack.component("minecraft:jukebox_playable")) {
                const auto& reg = game.registries;
                auto data = reg.value("minecraft:jukebox_song", reg.id("minecraft:jukebox_song", song->text));
                if (data) return data->i32("comparator_output");
            }
            return 0;
        }
        if (kind == Lectern && states[n][Value]) {
            auto book = be->data.find("Book");
            if (!book) return 14;
            auto stack = itemFromNbt(*book);
            auto content = stack.component("minecraft:written_book_content");
            if (!content) content = stack.component("minecraft:writable_book_content");
            if (!content) return 14;
            auto pages = content->find("pages");
            int last = pages ? int(pages->list.size())-1 : -1;
            return last > 0 ? 1 + mth::floor(float(std::clamp(be->data.i32("Page"), 0, last)) / float(last) * 14.f) : 15;
        }
        if (type > 0 || type == Crafter) return containerOutput(be->data, type);
        return value;
    };
    const auto& t = states[s];
    const int facing = t[Facing], side = facing < 4 ? 4 : 2;
    BlockPos q = step(p,facing);
    int input = analog(q);
    if (input < 0) {
        input = signal(q, facing, false, true);
        if (states[state(q)][WireFlags] & 1) {
            for (int d = 0; d < 6 && input < 15; ++d) input = std::max(input, signal(step(q,d), d, true, false));
            if (input < 15) {
                auto back = step(q,facing);
                int remote = std::max(analog(back), frameOutput(game,back,facing));
                if (remote >= 0) input = remote;
            }
        }
    }
    int alternate = std::max(signal(step(p,side), side, true, true), signal(step(p,side+1), side+1, true, true));
    bool subtract = t[Value] != 0;
    int output = input < alternate ? 0 : subtract ? input - alternate : input;
    // 빼기 모드에서는 출력값까지 같으면 기존 점등 상태를 유지한다.
    if (subtract && stored(p) == output) return t[Changed];
    return (output != 0) == (t[Partner] != 0) ? t[Changed] : t[Reverse];
}

}  // namespace

void Interaction::initBlockUse(const std::filesystem::path& data) {
    // 빈손 규칙에서 달라지는 것만 따로 분류한다. 이름과 속성은 로드할 때 한 번만 푼다.
    static const std::map<std::string, BlockAction> special{
        {"BedBlock", Bed}, {"StrawBedBlock", Bed}, {"JigsawBlock", Master}, {"StructureBlock", Master},
        {"CommandBlock", Master}, {"TestBlock", Master}, {"TestInstanceBlock", Master}, {"FenceGateBlock", Gate},
        {"DoorBlock", Door}, {"WeatheringCopperDoorBlock", Door}, {"RepeaterBlock", Circuit}, {"ComparatorBlock", Comparator},
        {"DaylightDetectorBlock", Circuit}, {"RedstoneWireBlock", Wire}, {"BellBlock", Bell}, {"RedStoneOreBlock", RedOre},
        {"NoteBlock", Note}, {"StandingSignBlock", Sign}, {"WallSignBlock", Sign}, {"CeilingHangingSignBlock", Hanging},
        {"WallHangingSignBlock", WallHanging}, {"ShelfBlock", Shelf}, {"ChiseledBookShelfBlock", Books},
        {"DecoratedPotBlock", Pot}, {"CampfireBlock", FirePit}, {"LecternBlock", Lectern}, {"JukeboxBlock", Jukebox},
        {"BeehiveBlock", Hive}, {"CakeBlock", Cake}, {"CandleBlock", Candle}, {"CandleCakeBlock", CandleCake},
        {"ComposterBlock", Composter}, {"FlowerPotBlock", FlowerPot}, {"CopperGolemStatueBlock", Statue},
        {"WeatheringCopperGolemStatueBlock", WeatheringStatue}, {"RespawnAnchorBlock", Anchor}, {"VaultBlock", Vault},
        {"TntBlock", Tnt}, {"PumpkinBlock", Pumpkin}, {"SweetBerryBushBlock", Berry}, {"CauldronBlock", Cauldron},
        {"LavaCauldronBlock", LavaCauldron}, {"LayeredCauldronBlock", WaterCauldron}
    };
    blockUse.resize(blocks.size());
    blockItems.resize(g.registries.size(kItem));
    blockStates.resize(states.size());
    mc::Rows file(data / "interaction_blocks.tsv");
    std::string cls;
    char tag;
    int id, arg, nb = 0, ni = 0, nw = 0;
    while (file >> tag >> id >> cls >> arg) {
        if (tag == 'S') {
            blockStates.at(id)[WireFlags] = arg;
            ++nw;
        } else if (tag == 'I') {
            auto& item = blockItems.at(id);
            item[SignTool] = arg;
            if (cls == "BannerItem") item[ItemKind] = Banner;
            if (cls == "HangingSignItem") item[ItemKind] = HangingSign;
            ++ni;
        } else if (tag == 'B') {
            auto& rule = blockUse.at(id);
            const auto& type = g.blocks.types[id];
            rule[PlantClass] = interaction_detail::plantClass(cls);
            if (cls == "PoweredBlock") rule[AnalogType] = SolidSource;
            else if (cls == "CommandBlock") rule[AnalogType] = Command;
            else if (cls == "CrafterBlock") rule[AnalogType] = Crafter;
            else if (cls == "SculkSensorBlock" || cls == "CalibratedSculkSensorBlock") rule[AnalogType] = Sensor;
            else if (cls != "FlowerPotBlock") rule[AnalogType] = arg;
            auto found = special.find(cls);
            if (found != special.end()) rule[Kind] = found->second;
            blocks[id].editor = rule[Kind] == Master;
            if (type.name == "minecraft:powder_snow_cauldron") rule[Kind] = SnowCauldron;
            rule[SupportsWire] = cls == "TrapDoorBlock" || cls == "WeatheringCopperTrapDoorBlock" || cls == "HopperBlock";
            if (rule[Kind] == FlowerPot && arg) {
                rule[Content] = arg;
                blockItems.at(arg)[Potted] = type.defaultState;
            }
            if (rule[Kind] == Candle) blockItems.at(g.registries.id(kItem, type.name))[WithCandle] = g.blocks.defaultState(type.name + "_cake");
            if (rule[Kind] == WeatheringStatue) rule[Content] = type.name == "minecraft:copper_golem_statue";
            if (cls == "ShulkerBoxBlock" && type.name != "minecraft:shulker_box")
                blockItems.at(g.registries.id(kItem, type.name))[ItemKind] = DyedBox;
            ++nb;
        } else throw ProtocolError("블록 상호작용 표 형식 오류");
    }
    if (nb != int(blockUse.size()) || ni != int(blockItems.size()) || !nw) throw ProtocolError("블록 상호작용 표 누락");
    auto mark = [&](const char* key, int kind) { blockItems.at(g.registries.id(kItem, key))[ItemKind] = kind; };
    mark("bucket", Bucket); mark("water_bucket", WaterBucket); mark("lava_bucket", LavaBucket); mark("powder_snow_bucket", SnowBucket);
    mark("potion", Potion); mark("glass_bottle", Bottle); mark("honeycomb", Honeycomb); mark("shears", Shears);
    mark("bone_meal", BoneMeal); mark("glowstone", Glowstone); mark("flint_and_steel", Igniter); mark("fire_charge", Igniter);
    const int cake = g.blocks.defaultState("minecraft:cake");
    for (int s = 0; s < int(states.size()); ++s) {
        const auto kind = blockUse[g.blocks[s].block][Kind];
        auto& t = blockStates[s];
        auto prop = [&](std::string_view key) { return field(states[s].props, key); };
        auto number = [&](std::string_view key) {
            int v = 0;
            auto str = prop(key);
            if (!str.empty()) std::from_chars(str.data(), str.data() + str.size(), v);
            return v;
        };
        t[WirePattern] = (prop("power").empty() ? 15 : number("power")) << 8;
        if (blockUse[g.blocks[s].block][AnalogType] == Sensor) t[Value] = prop("sculk_sensor_phase") == "active";
        if (kind == StaticRule) continue;
        const auto facing = prop("facing");
        for (int d : horizontal) if (facing == wire::enumName("Direction", d)) t[Facing] = d;
        switch (kind) {
            case RedOre: t[Changed] = property(s, "lit", "true"); break;
            case Comparator:
                t[Value] = prop("mode") == "compare";
                t[Partner] = prop("powered") == "true";
                t[Changed] = property(s, "mode", t[Value] ? "subtract" : "compare");
                t[Reverse] = property(t[Changed], "powered", t[Partner] ? "false" : "true");
                break;
            case WallHanging:
                for (int d = 0; d < 4; ++d) if (horizontal[d] == t[Facing]) t[Value] = d * 4;
                break;
            case Hanging: t[Value] = number("rotation"); break;
            case Gate:
                t[Value] = prop("open") == "true";
                t[Changed] = property(s, "open", t[Value] ? "false" : "true");
                t[Reverse] = property(t[Changed], "facing", wire::enumName("Direction", opposite(t[Facing])));
                break;
            case Door:
                t[Value] = prop("half") == "upper" ? -1 : 1;
                t[Partner] = property(states[s].after, "half", t[Value] > 0 ? "upper" : "lower");
                break;
            case Bell: t[Value] = prop("attachment") == "floor" ? 0 : prop("attachment") == "ceiling" ? 1 : 2; break;
            case Books:
                for (int j = 0; j < 6; ++j) if (prop("slot_" + std::to_string(j) + "_occupied") == "true") t[Value] |= 1 << j;
                break;
            case Hive:
                t[Value] = number("honey_level");
                t[Changed] = property(s, "honey_level", "0");
                break;
            case Jukebox: t[Value] = prop("has_record") == "true"; break;
            case Lectern: t[Value] = prop("has_book") == "true"; break;
            case Vault: t[Value] = prop("vault_state") == "active"; break;
            case Anchor:
                t[Value] = number("charges");
                t[Changed] = property(s, "charges", std::to_string(t[Value]+1));
                break;
            case Berry: t[Value] = number("age"); break;
            case WaterCauldron: case SnowCauldron: case Composter: t[Value] = number("level"); break;
            case Cake:
                t[Value] = number("bites");
                t[Changed] = t[Value] == 6 ? 0 : property(s, "bites", std::to_string(t[Value]+1));
                break;
            case FirePit: case Candle: case CandleCake:
                t[Value] = prop("lit") == "true";
                t[Changed] = property(s, "lit", "false");
                if (kind == CandleCake) t[Reverse] = property(cake, "bites", "1");
                break;
            case WeatheringStatue: case Statue: {
                const auto pose = prop("copper_golem_pose");
                t[Changed] = property(s, "copper_golem_pose", pose == "standing" ? "sitting" :
                    pose == "sitting" ? "running" : pose == "running" ? "star" : "standing");
                break;
            }
            case Wire:
                for (int d = 2; d < 6; ++d) {
                    auto side = prop(wire::enumName("Direction", d));
                    if (side != "none") ++t[Value];
                    t[WirePattern] |= (side == "up" ? 2 : side == "side" ? 1 : 0) << ((d-2)*2);
                }
                // 전선의 네 방향을 3진수로 묶으면 상태 수와 같아서 이 열을 역조회로 쓸 수 있다.
                blockStates.at(g.blocks.type(s).firstState + wireIndex(t[WirePattern] >> 8, t[WirePattern]))[Changed] = s;
                break;
        }
    }
}

int Interaction::attackState(int s) const {
    return blockUse[g.blocks[s].block][Kind] == RedOre ? blockStates[s][Changed] : -1;
}

void Interaction::oreParticles(BlockPos p) {
    // 노출된 면의 입자 좌표 두 개가 다음 덩굴의 배치 나이와 같은 난수열을 쓴다.
    for (const auto& d : kSteps) {
        int side = g.world.block(p.x+d[0], p.y+d[1], p.z+d[2]);
        if (!g.blocks[side].is(BlockFacts::SolidRender)) {
            placementRandom.nextFloat();
            placementRandom.nextFloat();
        }
    }
}

int Interaction::wireState(BlockPos p, int wire, bool dot) const {
    auto flags = [&](int x, int y, int z) { return blockStates[g.world.block(x, y, z)][WireFlags]; };
    const bool above = !(flags(p.x, p.y + 1, p.z) & 1);
    int pattern = 0;
    for (int d = 2; d < 6; ++d) {
        int x = p.x + kSteps[d][0], z = p.z + kSteps[d][2], y = p.y;
        int s = g.world.block(x, y, z), f = blockStates[s][WireFlags];
        auto& neighbor = g.blocks[s];
        int side = 0;
        if (above && ((neighbor.sturdy & 2) || blockUse[neighbor.block][SupportsWire]) && (flags(x, y+1, z) & 2))
            side = neighbor.sturdy & (1 << opposite(d)) ? 2 : 1;
        else if ((f & (1 << d)) || (!(f & 1) && (flags(x, y-1, z) & 2))) side = 1;
        pattern |= side << ((d-2)*2);
    }
    // 끊긴 축의 수직 방향으로만 남은 선을 늘린다.
    if (pattern || !dot) {
        int direct = pattern;
        for (int d = 0; d < 4; ++d) if (!(direct & (3 << (d*2))) && !(direct & (d < 2 ? 240 : 15)))
            pattern |= 1 << (d*2);
    }
    const int index = wireIndex(blockStates[wire][WirePattern] >> 8, pattern);
    return blockStates[g.blocks.type(wire).firstState + index][Changed];
}

Interaction::Result Interaction::useBlock(int hand, const HitResult& hit, bool sneak, bool creative, bool master, InteractionEvent& feedback) {
    const BlockPos p = hit.pos;
    const int s = g.world.block(p.x, p.y, p.z);
    const auto& rule = blockUse[g.blocks[s].block];
    const auto& r = states[s];
    auto change = [&](int next) { if (s != next) predict(p, next); return Swing; };
    auto fallback = [&] {
        if (hand) return Pass;
        return r.action == Swing ? change(r.after) : Result(r.action);
    };
    const int kind = rule[Kind];
    if (kind == StaticRule) return fallback();
    auto& held = inventory.hand(hand);
    const auto& t = blockStates[s];
    const int facing = t[Facing], val = t[Value];
    const auto main = [&](Result action) { return hand ? Pass : action; };
    const auto* be = g.blocks.type(s).hasBlockEntity ? g.world.blockEntity(p) : nullptr;
    switch (kind) {
        case Bed: return main(Server);
        case Master: return main(be && master && creative ? Swing : Pass);
        case Circuit: return mayBuild() ? fallback() : Pass;
        case Comparator: {
            if (hand || !mayBuild()) return Pass;
            int next = comparatorState(g,p,s,blockUse,blockStates,placeStates);
            change(t[Changed]);
            if (next != t[Changed]) predict(p,next);
            return Swing;
        }
        case Wire: {
            if (hand || !mayBuild() || (val != 0 && val != 4)) return Pass;
            int next = wireState(p, s, val == 4);
            return next == s ? Pass : change(next);
        }
        case Gate: {
            if (hand) return Pass;
            int dir = horizontal[mth::floor(g.entities.find(g.playerId)->yRot/90.f + .5f) & 3];
            return change(!val && dir == opposite(facing) ? t[Reverse] : t[Changed]);
        }
        case Door: {
            if (hand || r.action != Swing) return Pass;
            int other = g.world.block(p.x, p.y + val, p.z);
            change(r.after);
            if (g.blocks[other].block == g.blocks[s].block && blockStates[other][Value] == -val)
                predict({p.x, p.y + val, p.z}, t[Partner]);
            return Swing;
        }
        case Bell:
            if (hand || hit.face < 2 || hit.location[1] - p.y > .8124f) return Pass;
            return val == 1 || ((facing >> 1) == (hit.face >> 1)) == (val == 0) ? Swing : Pass;
        case RedOre:
            oreParticles(p);
            return canPlaceBlock(hand, hit, sneak) ? Pass : Swing;
        case Shelf: return be && !hand && !held.empty() && hit.face == facing ? Consume : Pass;
        case Pot: return be ? Swing : Pass;
        case Vault: return !held.empty() && val ? Server : Pass;
        case Jukebox: return val ? main(be ? Swing : Pass) : !held.empty() && held.component("minecraft:jukebox_playable") ? Swing : Pass;
        case Composter: return val < 8 && !held.empty() && held.component("minecraft:compostable") ? Swing : fallback();
        case Candle: return val && held.empty() && mayBuild() ? change(t[Changed]) : Pass;
    }
    const int id = std::max(0, itemId(held));
    const auto& item = blockItems[id];
    const int action = item[ItemKind];
    auto tagged = [&](int mask) {
        if (blockTagRevision != g.registries.tagRevision) {
            for (auto& row : blockItems) row[Tags] = 0;
            auto cache = [&](std::string_view key, int bit) {
                if (auto set = g.registries.tag(kItem, key)) for (int i : *set)
                    if (i > 0 && i < int(blockItems.size())) blockItems[i][Tags] |= bit;
            };
            cache("bookshelf_books", BookTag);
            cache("douses_campfires", DouseTag);
            cache("lectern_books", LecternTag);
            cache("noteblock_top_instruments", NoteTag);
            cache("candles", CandleTag);
            cache("axes", AxeTag);
            cache("cauldron_can_remove_dye", WashTag);
            blockTagRevision = g.registries.tagRevision;
        }
        return (item[Tags] & mask) != 0;
    };
    auto spend = [&] { if (!creative && --held.count == 0) held = {}; };
    switch (kind) {
        case Sign: case Hanging: case WallHanging: {
            if (!be) return Pass;
            const bool sealed = be->data.i32("is_waxed") != 0;
            if (action == HangingSign && ((kind == Hanging && !hit.face) || (kind == WallHanging && (hit.face >> 1) != (facing >> 1)))
                && (!sealed || !clickCommand(*be, *g.entities.find(g.playerId), val))) return Pass;
            return sealed || (item[SignTool] && mayBuild()) ? Swing : Consume;
        }
        case Books:
            if (!be || facing != hit.face) return Pass;
            if (val & (1 << bookSlot(hit))) return main(Swing);
            return tagged(BookTag) ? Swing : main(Consume);
        case FirePit:
            // 빈 자리와 내용물에 따른 교환은 서버만 한다.
            if (be && inventory.recipeAccepts("minecraft:campfire_input", id)) return Consume;
            return val && tagged(DouseTag) ? change(t[Changed]) : Pass;
        case Lectern:
            if (val) return main(Swing);
            return tagged(LecternTag) ? Swing : main(held.empty() ? Pass : Consume);
        case Note: return hit.face == 1 && tagged(NoteTag) ? Pass : main(Swing);
        case Hive:
            if (action != Bottle || val < 5) return Pass;
            feedback.use = Use::BottleHoney;
            // 벌통은 크리에이티브에서도 빈 병 하나를 꿀병으로 바꾼다.
            if (!--held.count) held = newItemStack("minecraft:honey_bottle");
            else inventory.putBack(newItemStack("minecraft:honey_bottle"));
            return change(t[Changed]);
        case Cake: case CandleCake:
            if (kind == Cake && !val && item[WithCandle] && tagged(CandleTag)) {
                spend();
                return change(item[WithCandle]);
            }
            if (kind == CandleCake) {
                if (action == Igniter) return Pass;
                if (held.empty() && val && hit.location[1] - p.y > .5) return change(t[Changed]);
            }
            if (hand) return Pass;
            if (g.food >= 20 && !invulnerable()) return kind == Cake && held.empty() ? Consume : Pass;
            g.food = std::min(20, g.food + 2);
            return change(kind == Cake ? t[Changed] : t[Reverse]);
        case FlowerPot:
            if (item[Potted]) {
                if (rule[Content]) return Consume;
                spend();
                return change(item[Potted]);
            }
            if (hand) return Pass;
            if (!rule[Content]) return Consume;
            inventory.putBack(newItemStack(g.registries.name(kItem, rule[Content])));
            return change(r.after);
        case WeatheringStatue: case Statue:
            if (kind == WeatheringStatue && !be) return Pass;
            if (tagged(AxeTag)) return rule[Content] ? change(r.fluid) : Pass;
            if (kind == WeatheringStatue && action == Honeycomb) return Pass;
            return change(t[Changed]);
        case Anchor:
            if (val < 4) {
                if (action == Glowstone) {
                    spend();
                    return change(t[Changed]);
                }
                const auto& off = inventory.hand(1);
                if (!hand && !off.empty() && blockItems[std::max(0, itemId(off))][ItemKind] == Glowstone) return Pass;
            }
            return main(val ? Consume : Pass);
        case Berry: return action == BoneMeal && val < 3 ? Pass : fallback();
        case Pumpkin: return action == Shears ? Swing : Pass;
        case Tnt: return action == Igniter ? Swing : Pass;
        case Cauldron: case LavaCauldron: case WaterCauldron: case SnowCauldron:
            if (kind == WaterCauldron) {
                if (tagged(WashTag)) return held.component("minecraft:dyed_color") ? Swing : Pass;
                if (action == DyedBox || action == Bottle) return Swing;
                if (action == Banner) {
                    auto layers = held.component("minecraft:banner_patterns");
                    return layers && !layers->list.empty() ? Swing : Pass;
                }
            }
            if (action == Potion && (kind == Cauldron || (kind == WaterCauldron && val < 3))) return waterPotion(held) ? Swing : Pass;
            if (action == WaterBucket) return Swing;
            if (action == Bucket) return kind == LavaCauldron || val == 3 ? Swing : Pass;
            if (action == SnowBucket || action == LavaBucket)
                return RayContext::water(g, g.blocks[g.world.block(p.x, p.y+1, p.z)]) ? Consume : Swing;
            return Pass;
    }
    return fallback();
}

}  // namespace mc
