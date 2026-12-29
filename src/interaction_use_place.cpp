#include "interaction.h"
#include "gen/packet_ids.h"
#include "rows.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace mc {
namespace {

enum Kind {
    Ordinary,
    Slab, SnowLayer, Vine, Multiface, Scaffolding, Candle, TurtleEgg, FlowerBed,
    LeafLitter, SeaPickle, Stair, Door, TrapDoor, FenceGate, Fence, Wall,
    IronBars, Chest, CopperChest, Hopper, AbstractBed, Lantern, Cake, Campfire,
    Bell, AbstractSkull, BaseTorch, StandingSign, Banner, CeilingHangingSign, WallHangingSign, BaseCoralPlantType,
    Conduit, Ladder, TripWireHook, ShelfMushroom, Cocoa, FaceAttachedHorizontalDirectional, Grindstone, AmethystCluster,
    Speleothem, SporeBlossom, HangingRoots, HangingMoss, RedstoneWire, BasePressurePlate, BaseRail, Diode,
    Repeater, Carpet, MossyCarpet, DoublePlant, PitcherCrop, SmallDripleaf, BigDripleaf, BigDripleafStem,
    CactusFlower, Cactus, Azalea, DryVegetation, Crop, Stem, SugarCane, BambooStalk,
    BambooSapling, NetherSprouts, NetherWart, NetherRoots, NetherFungus, WitherRose, MangrovePropagule, Mushroom,
    Seagrass, Frogspawn, LilyPad, Vegetation, GrowingPlantHead, GrowingPlantBody, ChorusFlower, ChorusPlant,
    Leaves, Snowy, HugeMushroom, EndRod, TripWire, Note, Shelf, Barrel,
    Dispenser, Observer, Command, PistonBase, Crafter, RedstoneLamp, ConcretePowder, Farmland,
    Path, PotentSulfur, CreakingHeart, Test, Jukebox, WallSign, AttachedStem, Fire
};
constexpr std::string_view typeNames[] = {
    "Block",
    "SlabBlock", "SnowLayerBlock", "VineBlock", "MultifaceBlock", "ScaffoldingBlock",
    "CandleBlock", "TurtleEggBlock", "FlowerBedBlock", "LeafLitterBlock", "SeaPickleBlock",
    "StairBlock", "DoorBlock", "TrapDoorBlock", "FenceGateBlock", "FenceBlock",
    "WallBlock", "IronBarsBlock", "ChestBlock", "CopperChestBlock", "HopperBlock",
    "AbstractBedBlock", "LanternBlock", "CakeBlock", "CampfireBlock", "BellBlock",
    "AbstractSkullBlock", "BaseTorchBlock", "StandingSignBlock", "BannerBlock", "CeilingHangingSignBlock",
    "WallHangingSignBlock", "BaseCoralPlantTypeBlock", "ConduitBlock", "LadderBlock", "TripWireHookBlock",
    "ShelfMushroomBlock", "CocoaBlock", "FaceAttachedHorizontalDirectionalBlock", "GrindstoneBlock", "AmethystClusterBlock",
    "SpeleothemBlock", "SporeBlossomBlock", "HangingRootsBlock", "HangingMossBlock", "RedstoneWireBlock",
    "BasePressurePlateBlock", "BaseRailBlock", "DiodeBlock", "RepeaterBlock", "CarpetBlock",
    "MossyCarpetBlock", "DoublePlantBlock", "PitcherCropBlock", "SmallDripleafBlock", "BigDripleafBlock",
    "BigDripleafStemBlock", "CactusFlowerBlock", "CactusBlock", "AzaleaBlock", "DryVegetationBlock",
    "CropBlock", "StemBlock", "SugarCaneBlock", "BambooStalkBlock", "BambooSaplingBlock",
    "NetherSproutsBlock", "NetherWartBlock", "NetherRootsBlock", "NetherFungusBlock", "WitherRoseBlock",
    "MangrovePropaguleBlock", "MushroomBlock", "SeagrassBlock", "FrogspawnBlock", "LilyPadBlock",
    "VegetationBlock", "GrowingPlantHeadBlock", "GrowingPlantBodyBlock", "ChorusFlowerBlock", "ChorusPlantBlock",
    "LeavesBlock", "SnowyBlock", "HugeMushroomBlock", "EndRodBlock", "TripWireBlock",
    "NoteBlock", "ShelfBlock", "BarrelBlock", "DispenserBlock", "ObserverBlock",
    "CommandBlock", "PistonBaseBlock", "CrafterBlock", "RedstoneLampBlock", "ConcretePowderBlock",
    "FarmlandBlock", "PathBlock", "PotentSulfurBlock", "CreakingHeartBlock", "TestBlock", "JukeboxBlock", "WallSignBlock",
    "AttachedStemBlock", "FireBlock"
};
static_assert(std::size(typeNames)==Fire+1);

Kind kindOf(std::string_view parents) {
    // 등록된 블록의 상속 목록에서 가장 구체적인 규칙을 한 번만 찾는다.
    while (!parents.empty()) {
        const auto end=parents.find(',');
        auto name=parents.substr(0,end);
        for (int i=1;i<int(std::size(typeNames));++i) if (typeNames[i]==name) return Kind(i);
#if MC >= 260400
        if (name=="AbstractCrystalClusterBlock") return AmethystCluster;  // 얼음 수정도 자수정처럼 붙는다
#endif
        if (end==parents.npos) break;
        parents.remove_prefix(end+1);
    }
    return Ordinary;
}

enum PlacementTag {
    TagWater, TagLava, TagAllHangingSigns, TagCannotSupportKelp,
    TagCannotSupportSeagrass, TagCannotSupportSnowLayer, TagCausesContinuousGeyserEruptions, TagCausesPeriodicGeyserEruptions,
    TagCopperChests, TagFences, TagMaintainsFarmland, TagOverridesMushroomLightRequirement,
    TagPaleOakLogs, TagPreventsNearbyLeafDecay, TagSnow, TagSpeleothems,
    TagSupportOverrideCactusFlower, TagSupportOverrideSnowLayer, TagSupportsAzalea, TagSupportsBamboo,
    TagSupportsBigDripleaf, TagSupportsCactus, TagSupportsChorusFlower, TagSupportsChorusPlant,
    TagSupportsCocoa, TagSupportsCrimsonFungus, TagSupportsCrimsonRoots, TagSupportsCrops,
    TagSupportsDryVegetation, TagSupportsFrogspawn, TagSupportsLilyPad, TagSupportsMangrovePropagule,
    TagSupportsMelonStem, TagSupportsNetherSprouts, TagSupportsNetherWart, TagSupportsPumpkinStem,
    TagSupportsSmallDripleaf, TagSupportsSugarCane, TagSupportsSugarCaneAdjacently, TagSupportsVegetation,
    TagSupportsWarpedFungus, TagSupportsWarpedRoots, TagSupportsWitherRose, TagUnstableBottomCenter,
    TagWallHangingSigns, TagWallPostOverride, TagWalls, TagWoodenFences, TagSupportsHangingMangrove, TagSoulFireBase,
#if MC >= 260400
    TagWallSideShapeOverride, TagJukeboxContainers,
#endif
    TagCount
};
constexpr std::string_view tagNames[]={
    "water", "lava", "all_hanging_signs", "cannot_support_kelp",
    "cannot_support_seagrass", "cannot_support_snow_layer", "causes_continuous_geyser_eruptions", "causes_periodic_geyser_eruptions",
    "copper_chests", "fences", "maintains_farmland", "overrides_mushroom_light_requirement",
    "pale_oak_logs", "prevents_nearby_leaf_decay", "snow", "speleothems",
    "support_override_cactus_flower", "support_override_snow_layer", "supports_azalea", "supports_bamboo",
    "supports_big_dripleaf", "supports_cactus", "supports_chorus_flower", "supports_chorus_plant",
    "supports_cocoa", "supports_crimson_fungus", "supports_crimson_roots", "supports_crops",
    "supports_dry_vegetation", "supports_frogspawn", "supports_lily_pad", "supports_mangrove_propagule",
    "supports_melon_stem", "supports_nether_sprouts", "supports_nether_wart", "supports_pumpkin_stem",
    "supports_small_dripleaf", "supports_sugar_cane", "supports_sugar_cane_adjacently", "supports_vegetation",
    "supports_warped_fungus", "supports_warped_roots", "supports_wither_rose", "unstable_bottom_center",
    "wall_hanging_signs", "wall_post_override", "walls", "wooden_fences", "supports_hanging_mangrove_propagule", "soul_fire_base_blocks",
#if MC >= 260400
    "wall_side_shape_override", "jukebox_containers",
#endif
};
static_assert(std::size(tagNames)<=62 && std::size(tagNames)==TagCount);
#if MC >= 260400  // 고인 것과 흐르는 것이 한 유체가 됐다
constexpr std::string_view liquidNames[]={"empty","water","water","lava","lava"};
#else
constexpr std::string_view liquidNames[]={"empty","water","flowing_water","lava","flowing_lava"};
#endif

enum ItemField { Base, WallType, OpOnly, Bucket, ClearAbove, Contents, Capacity };
enum ContentType { None, Text, Flag, Head, Pot, Hive, Storage, LootStorage, OpenStorage, Named, Beacon };
enum BlockField { KindId, AsItem, Variant, Paired, Waxed, Clean, TagLo, TagHi };
enum StateField { Mask, Signal, Instrument, Facing, Amount, Mode, Faces, Wet };
enum Support { Rigid=64, Conductor=128, Liquid=256, NoConnect=512, TopCollision=1024 };
enum ModeValue { Bottom=1, Top, Lower, Single, Tip, Merged, NoBase, Powered, Hanging };
enum { FireFlags=3, Burns=2048 };  // blockStates 의 칸 (interaction_use_fire.cpp)

constexpr int horizontal[4]={3,4,2,5}, clockwise[6]={0,1,5,4,2,3};
constexpr int leftOf(int d) { return opposite(clockwise[d]); }
BlockPos step(BlockPos p,int d) {
    return {p.x+kSteps[d][0],p.y+kSteps[d][1],p.z+kSteps[d][2]};
}

const std::string& side(int d) {
    static const auto names=[] {
        std::array<std::string,6> result;
        for (int i=0;i<6;++i) result[i]=wire::enumName("Direction",i);
        return result;
    }();
    return names[d];
}
const char* truth(bool b) { return b?"true":"false"; }
int rotationSegment(float degrees) { return mth::floor(double(degrees*(16.f/360.f))+.5)&15; }

// 월드의 블록 엔티티 자료는 읽기 전용이다. 서버와 같은 갱신 경로로 리비전도 함께 바꾼다.
void localString(Writer& w,std::string_view text) {
    if (text.size()>65535) throw ProtocolError("블록 엔티티 문자열이 너무 김");
    w.u16(int(text.size())).raw(text.data(),text.size());
}

void localValue(Writer& w,const Nbt& n) {
    switch (n.type) {
    case Nbt::End: break;
    case Nbt::Byte: w.u8(n.i32()); break;
    case Nbt::Short: w.u16(n.i32()); break;
    case Nbt::Int: w.i32(n.i32()); break;
    case Nbt::Long: w.i64(n.integer); break;
    case Nbt::Float: w.f32(float(n.real)); break;
    case Nbt::Double: w.f64(n.real); break;
    case Nbt::String: localString(w,n.text); break;
    case Nbt::ByteArray: case Nbt::IntArray: case Nbt::LongArray:
        w.i32(int(n.numbers.size()));
        for (auto a:n.numbers) {
            if (n.type==Nbt::ByteArray) w.u8(int(a));
            else if (n.type==Nbt::IntArray) w.i32(int(a));
            else w.i64(a);
        }
        break;
    case Nbt::Compound:
        for (const auto& [k,v]:n.fields) { localString(w.u8(v.type),k); localValue(w,v); }
        w.u8(0);
        break;
    case Nbt::List: {
        auto type=n.list.empty()?Nbt::End:n.list.front().type;
        for (auto& v:n.list) if (v.type!=type) type=Nbt::Compound;
        w.u8(type).i32(int(n.list.size()));
        for (auto& v:n.list) {
            const bool wrap=v.type!=type || (type==Nbt::Compound && v.fields.size()==1 && v.fields.front().first.empty());
            if (wrap) w.u8(v.type).u16(0);
            localValue(w,v);
            if (wrap) w.u8(0);
        }
        break;
    }
    }
}

void placedComponents(World& world,BlockPos p,const ItemStack& held,int kind,int slots) {
    const auto* be=world.blockEntity(p);
    if (!be) return;
    Writer w;
    auto put=[&](std::string_view name,const Nbt* value) {
        if (!value || value->type==Nbt::End) return;
        if (w.data.empty()) w.i64(World::packed(p)).varint(be->type).u8(Nbt::Compound);
        localString(w.u8(value->type),name);
        localValue(w,*value);
    };
    if (kind==Text) {
        put("front_text",held.component("minecraft:sign_text_front"));
        put("back_text",held.component("minecraft:sign_text_back"));
        if (held.component("minecraft:waxed")) {
            Nbt wax;
            wax.type=Nbt::Byte;
            wax.integer=1;
            put("is_waxed",&wax);
        }
    } else if (kind==Hive) {
        if (auto bees=held.component("minecraft:bees"); bees && !bees->list.empty()) put("bees",bees);
    } else if (kind==Head) {
        put("profile",held.component("minecraft:profile"));
        put("note_block_sound",held.component("minecraft:note_block_sound"));
        put("custom_name",held.component("minecraft:custom_name"));
    } else {
        const bool locked=kind==Storage || kind==LootStorage || kind==Beacon;
        if (kind==Flag || kind==Named || locked) put("CustomName",held.component("minecraft:custom_name"));
        if (locked) put("lock",held.component("minecraft:lock"));
        if (kind==Flag) {
            if (auto flags=held.component("minecraft:banner_patterns"); flags && !flags->list.empty()) put("patterns",flags);
        }
        if (kind==Pot) put("sherds",held.component("minecraft:pot_decorations"));
        if (slots>0) {
            if (auto loot=held.component("minecraft:container_loot"); loot && kind==LootStorage) {
                put("LootTable",loot->find("loot_table"));
                put("LootTableSeed",loot->find("seed"));
            } else if (auto list=held.component("minecraft:container"); list && !list->list.empty()) {
                Nbt items;
                items.type=Nbt::List;
                for (const auto& entry:list->list) {
                    const int slot=entry.i32("slot");
                    const auto* stack=entry.find("item");
                    if (!stack || slot<0 || slot>=slots) continue;
                    if (kind==Pot) { put("item",stack); break; }
                    Nbt index;
                    index.type=Nbt::Byte;
                    index.integer=slot;
                    items.list.push_back(*stack);
                    items.list.back().fields.emplace_back("Slot",std::move(index));
                }
                if (!items.list.empty()) put("Items",&items);
            }
        }
    }
    if (!w.data.empty()) world.handle(packets::play_in::BLOCK_ENTITY_DATA,Reader(w.u8(0).data));
}

// 삐걱이 심장이 양쪽 원목에 닿은 경우에만 서버가 정한 시간표를 읽는다.
bool creakingActive(const Game& game,BlockPos p) {
    const auto& reg=game.registries;
    const auto* dim=reg.value("minecraft:dimension_type",game.world.dimension().type);
    const auto* biome=reg.value("minecraft:worldgen/biome",game.world.biome(p.x,p.y,p.z));
    constexpr auto key="minecraft:gameplay/creaking_active";
    bool on=false;
    auto apply=[&](const Nbt& rule,bool value) {
        const auto op=rule.string("modifier");
        if (op=="or" || op=="nor") on=(on || value)!=(op=="nor");
        else if (op=="and" || op=="nand") on=(on && value)!=(op=="nand");
        else if (op=="xor" || op=="xnor") on=(on!=value)!=(op=="xnor");
        else on=value;
    };
    for (const Nbt* layer:{dim,biome}) if (auto attrs=layer?layer->find("attributes"):nullptr)
        if (auto rule=attrs->find(key)) apply(*rule,rule->i32("argument",rule->i32())!=0);
    const auto* lines=dim?dim->find("timelines"):nullptr;
    if (!lines) return on;
    auto sample=[&](int id) {
        auto line=reg.value("minecraft:timeline",id);
        auto tracks=line?line->find("tracks"):nullptr;
        auto rule=tracks?tracks->find(key):nullptr;
        auto frames=rule?rule->find("keyframes"):nullptr;
        if (!frames || frames->list.empty()) return;
        const auto time=game.clocks.total(reg.id("minecraft:world_clock",line->string("clock")));
        const int period=line->i32("period_ticks");
        const auto tick=period>0?(time%period+period)%period:time;
        const Nbt* frame=period>0?&frames->list.back():&frames->list.front();
        for (auto& f:frames->list) if (f.i32("ticks")<=tick) frame=&f;
        apply(*rule,frame->i32("value")!=0);
    };
    auto read=[&](std::string_view name) {
        if (name.empty()) return;
        if (name[0]!='#') sample(reg.id("minecraft:timeline",name));
        else if (auto ids=reg.tag("minecraft:timeline",name.substr(1))) for (int id:*ids) sample(id);
    };
    read(lines->text);
    for (auto& e:lines->list) read(e.text);
    return on;
}

std::array<int,6> order(const Entity& player,int first) {
    const float yaw=-player.yRot*kDegToRad, pitch=player.xRot*kDegToRad;
    const float x=mth::sin(yaw), z=mth::cos(yaw), y=-mth::sin(pitch), scale=mth::cos(pitch);
    const int dx=x>0?5:4, dz=z>0?3:2, dy=y>0?1:0;
    const bool eastWest=std::abs(x)>std::abs(z);
    int a=eastWest?dx:dz, b=dy, c=eastWest?dz:dx;
    if (std::abs(y)>std::max(std::abs(x),std::abs(z))*scale) std::swap(a,b);
    else if (std::min(std::abs(x),std::abs(z))*scale>std::abs(y)) std::swap(b,c);
    std::array<int,6> dirs{a,b,c,opposite(c),opposite(b),opposite(a)};
    // 보통은 클릭한 면부터, 교체할 때만 시선을 기준으로 검사한다.
    if (first>=0) {
        int n=0;
        while (dirs[n]!=first) ++n;
        for (;n>0;--n) dirs[n]=dirs[n-1];
        dirs[0]=first;
    }
    return dirs;
}

const char* amountKey(int kind) {
    switch (kind) {
    case SnowLayer: return "layers";
    case Candle: return "candles";
    case SeaPickle: return "pickles";
    case TurtleEgg: return "eggs";
    case FlowerBed: return "flower_amount";
    case LeafLitter: return "segment_amount";
    default: return "";
    }
}

}  // namespace

void Interaction::initPlaceUse(const std::filesystem::path& path) {
    placeItems.resize(g.registries.size("minecraft:item"));
    placeBlocks.resize(blocks.size());
    placeStates.resize(states.size());
    Rows in(path/"interaction_place.tsv");
    int id=0, count=0, first=-1;
    char row;
    std::string name;
    auto fill=[&](int next) {
        if (first>=0) std::fill(placeStates.begin()+first+1,placeStates.begin()+next,placeStates[first]);
        first=next;
    };
    while (in>>row>>id) {
        if (row=='I') {
            auto& r=placeItems.at(id);
            in>>r[Base]>>r[WallType]>>name;
            r[OpOnly]=name=="GameMasterBlockItem";
            r[Bucket]=name=="SolidBucketItem";
            r[ClearAbove]=name=="DoubleHighBlockItem";
        } else if (row=='B') {
            auto& r=placeBlocks.at(id);
            in>>r[AsItem]>>name;
            r[KindId]=kindOf(name);
            ++count;
        } else if (row=='C') {
            int slots=0;
            in>>slots;
            auto& r=placeItems.at(placeBlocks.at(id)[AsItem]);
            if (r[Base]==id) r[Capacity]=slots;
        } else if (row=='S') {
            auto& r=placeStates.at(id);
            if (id<=first) throw ProtocolError("배치 상태 순서 오류");
            fill(id);
            in>>r[Mask]>>r[Signal]>>r[Instrument];
        } else throw ProtocolError("배치 표 형식 오류");
        if (!in) throw ProtocolError("배치 표가 잘림");
    }
    if (count!=int(blocks.size()) || first<0) throw ProtocolError("배치 표 누락");
    fill(int(placeStates.size()));

    for (int b=0;b<count;b++) {
        auto& r=placeBlocks[b];
        const auto& type=g.blocks.types[b];
        const auto& key=type.name;
        const auto blockId=[&](const std::string& value) { return g.registries.id("minecraft:block",value); };
        if (type.blockEntity>=0 && r[AsItem]>0 && placeItems[r[AsItem]][Base]==b) {
            auto& item=placeItems[r[AsItem]];
            const auto& idName=g.registries.name("minecraft:block_entity_type",type.blockEntity);
            if (idName=="minecraft:sign" || idName=="minecraft:hanging_sign") item[Contents]=Text;
            else if (idName=="minecraft:banner") item[Contents]=Flag;
            else if (idName=="minecraft:skull") item[Contents]=Head;
            else if (idName=="minecraft:decorated_pot") item[Contents]=Pot;
            else if (idName=="minecraft:beehive") item[Contents]=Hive;
            else if (idName=="minecraft:beacon") item[Contents]=Beacon;
            else if (idName=="minecraft:enchanting_table" || idName=="minecraft:command_block") item[Contents]=Named;
            else if (idName=="minecraft:campfire") item[Contents]=OpenStorage,item[Capacity]=4;
            else if (idName=="minecraft:chiseled_bookshelf" || idName=="minecraft:shelf") item[Contents]=OpenStorage;
            else if (idName=="minecraft:furnace" || idName=="minecraft:blast_furnace" || idName=="minecraft:smoker" ||
                     idName=="minecraft:brewing_stand") item[Contents]=Storage;
            else if (item[Capacity]>0 && idName!="minecraft:jukebox" && idName!="minecraft:lectern") item[Contents]=LootStorage;
        }
        switch (r[KindId]) {
        case Ordinary: r[Variant]=key=="minecraft:hay_block"?1:key=="minecraft:light"?2:0; break;
        case ConcretePowder: r[Paired]=g.blocks.defaultState(key.substr(0,key.size()-7)); break;
        case Farmland: case Path: r[Paired]=g.blocks.defaultState("minecraft:dirt"); break;
        case BambooStalk: r[Paired]=g.blocks.defaultState("minecraft:bamboo_sapling"); break;
        case BambooSapling: r[Paired]=g.blocks.defaultState("minecraft:bamboo"); break;
        case Stem: r[Variant]=key=="minecraft:pumpkin_stem"; break;
        case AttachedStem: {  // 열매가 없어지면 다 자란 줄기로 돌아간다
            const std::string fruit=key=="minecraft:attached_pumpkin_stem"?"minecraft:pumpkin":"minecraft:melon";
            r[Variant]=blockId(fruit);
            r[Paired]=property(g.blocks.defaultState(fruit+"_stem"),"age","7");
            break;
        }
        case NetherRoots: case NetherFungus: r[Variant]=key.find("crimson")!=key.npos; break;
        case CopperChest: {
            r[Waxed]=key.find("waxed")!=key.npos;
            r[Variant]=key.find("oxidized")!=key.npos?3:key.find("weathered")!=key.npos?2:key.find("exposed")!=key.npos?1:0;
            r[Clean]=r[Waxed]?blockId(key.substr(16)):b;
            break;
        }
        case GrowingPlantHead:
            r[Paired]=blockId(key+"_plant");
            r[Variant]=key=="minecraft:kelp"?2:key=="minecraft:twisting_vines"?1:0;
            if (r[Paired]>=0) placeBlocks[r[Paired]][Paired]=b;
            break;
        }
        // 속성을 매번 풀지 않고 교체·연결에 쓰이는 값만 남긴다.
        for (int s=type.firstState;s<type.firstState+type.states;++s) {
            auto& v=placeStates[s];
            v[Facing]=-1;
            std::string_view props=states[s].props;
            while (!props.empty()) {
                const auto end=props.find(','), eq=props.find('=');
                if (eq==props.npos || eq>end) break;
                const auto k=props.substr(0,eq), val=props.substr(eq+1,end-eq-1);
                if (k=="facing" || k=="vertical_direction") {
                    for (int d=0;d<6;d++) if (side(d)==val) v[Facing]=d;
                } else if (k=="rotation" || k=="distance" || k=="age" || k==amountKey(r[KindId])) {
                    v[Amount]=0;
                    for (char c:val) v[Amount]=10*v[Amount]+(c-'0');
                } else if (k=="type" || k=="half") {
                    v[Mode]=val=="bottom"?Bottom:val=="top"?Top:val=="lower"?Lower:val=="single"?Single:0;
                } else if (k=="thickness") v[Mode]=val=="tip"?Tip:val=="tip_merge"?Merged:0;
                else if (k=="axis") v[Amount]=val=="x"?2:val=="y"?0:1;
                else if (k=="bottom" && val=="false") v[Mode]=NoBase;
                else if (k=="hanging" && val=="true") v[Mode]=Hanging;
                else if (k=="powered" && val=="true" && r[KindId]==Diode) v[Mode]=Powered;
                else if (k=="waterlogged") v[Wet]=val=="true"?1:-1;
                else if (val=="true" || val=="low" || val=="tall" || val=="up" || val=="side") {
                    for (int d=0;d<6;d++) if (side(d)==k) v[Faces]|=1<<d;
                }
                if (end==props.npos) break;
                props.remove_prefix(end+1);
            }
            if (r[KindId]==CopperChest && v[Mode]!=Single && v[Facing]>=2)
                states[s].waxNeighbor=states[s].props.find("type=left")!=std::string::npos?clockwise[v[Facing]]:leftOf(v[Facing]);
        }
    }
}

bool Interaction::replaceable(int state,int item,const HitResult& hit,bool sneak,bool direct) const {
    const auto& f=g.blocks[state];
    const auto& b=placeBlocks[f.block];
    const auto& s=placeStates[state];
    const bool same=b[AsItem]==item;
    switch (b[KindId]) {
    case Slab: {
        if (!same || (s[Mode]!=Bottom && s[Mode]!=Top)) return false;
        if (!direct) return true;
        const bool upper=hit.location[1]-hit.pos.y>.5;
        return s[Mode]==Bottom?hit.face==1 || (hit.face>=2 && upper):hit.face==0 || (hit.face>=2 && !upper);
    }
    case SnowLayer: return same && s[Amount]<8?!direct || hit.face==1:s[Amount]==1;
    case Scaffolding: return same;
    case PitcherCrop: return false;
    case Multiface: return !same || s[Faces]!=63;
    case Vine: return s[Faces]!=62;
    case GrowingPlantBody: return f.is(BlockFacts::Replaceable) && !same && b[Paired]!=placeItems[item][Base];
    case Candle: case TurtleEgg: case FlowerBed: case LeafLitter: case SeaPickle:
        if (same && !sneak && s[Amount]<4) return true;
        break;
    }
    return f.is(BlockFacts::Replaceable) && !same;
}

int Interaction::placementItem(int hand,const HitResult& hit,bool sneak,BlockPos& p) const {
    const auto& held=inventory.hand(hand);
    if (held.empty()) return 0;
    const int item=itemId(held);
    if (item<=0 || !placeItems[item][Base]) return 0;
    if (hit.face<0 || hit.face>5) return -1;
    p=hit.pos;
    if (!replaceable(g.world.block(p.x,p.y,p.z),item,hit,sneak,true)) {
        p=step(p,hit.face);
        if (!replaceable(g.world.block(p.x,p.y,p.z),item,hit,sneak,false)) return -1;
    }
    return item;
}

bool Interaction::canPlaceBlock(int hand,const HitResult& hit,bool sneak) const {
    BlockPos p;
    return placementItem(hand,hit,sneak,p)>0;
}

// 물을 퍼낸 직후에는 물이 빠진 월드와 원래 블록 상태로 지지 여부를 검사한다.
bool Interaction::survivesDrain(BlockPos p,int s) const {
    const auto& v=placeStates[s];
    const int b=g.blocks[s].block;
    auto near=[&](int d) { const auto q=step(p,d); return g.world.block(q.x,q.y,q.z); };
    auto same=[&](int n) { return g.blocks[n].block==b; };
    auto type=[&](int n) { return placeBlocks[g.blocks[n].block][KindId]; };
    auto has=[&](int n,int bit) { return (placeStates[n][Mask]&bit)!=0; };
    auto sturdy=[&](int d) { return (g.blocks[near(d)].sturdy&(1<<opposite(d)))!=0; };
    auto tagged=[&](int n,int tag) { return g.registries.tagged("minecraft:block",tagNames[tag],g.blocks[n].block); };
    const int down=near(0);
    switch (placeBlocks[b][KindId]) {
    case Lantern:
        return v[Mode]==Hanging?has(near(1),1) && !tagged(near(1),TagUnstableBottomCenter):has(down,2);
    case Candle: return has(down,2);
    case BaseRail: return has(down,Rigid);
    case StandingSign: return g.blocks[down].is(BlockFacts::Solid);
    case WallSign: return g.blocks[near(opposite(v[Facing]))].is(BlockFacts::Solid);
    case CeilingHangingSign: return has(near(1),1);
    case HangingRoots: return sturdy(1);
    case Ladder: case AmethystCluster: case BaseCoralPlantType:
        return sturdy(v[Facing]<0?0:opposite(v[Facing]));
    case SeaPickle: return has(down,TopCollision) || sturdy(0);
    case Scaffolding:
        if (same(down)?placeStates[down][Amount]<7:sturdy(0)) return true;
        for (int d:horizontal) if (same(near(d)) && placeStates[near(d)][Amount]<6) return true;
        return false;
    case Multiface:
        for (int d=0;d<6;++d) if ((v[Faces]&(1<<d)) && !has(near(d),4096<<opposite(d))) return false;
        return v[Faces]!=0;
    case Vine: {
        // 덩굴은 위에 붙일 때 윗블록의 아랫면을, 유지할 때 윗면을 본다.
        const int up=near(1);
        if ((v[Faces]&2) && has(up,4096<<1)) return true;
        for (int d:horizontal) if ((v[Faces]&(1<<d)) &&
            (has(near(d),4096<<opposite(d)) || (same(up) && (placeStates[up][Faces]&(1<<d))))) return true;
        return false;
    }
    case Speleothem: {
        const int d=opposite(v[Facing]), n=near(d);
        return sturdy(d) || (same(n) && placeStates[n][Facing]==v[Facing] && tagged(n,TagSpeleothems));
    }
    case BambooSapling: return tagged(down,TagSupportsBamboo);
    case GrowingPlantHead: case GrowingPlantBody: {
        const int head=type(s)==GrowingPlantHead?b:placeBlocks[b][Paired], variant=placeBlocks[head][Variant], from=variant?0:1, n=near(from);
        return !(variant==2 && tagged(n,TagCannotSupportKelp)) &&
            (g.blocks[n].block==head || g.blocks[n].block==placeBlocks[head][Paired] || sturdy(from));
    }
    case MossyCarpet: return v[Mode]!=NoBase?!g.blocks[down].is(BlockFacts::Air):same(down) && placeStates[down][Mode]!=NoBase;
    case ChorusPlant:
        for (int d:horizontal) if (same(near(d))) {
            if (!g.blocks[down].is(BlockFacts::Air) && !g.blocks[near(1)].is(BlockFacts::Air)) return false;
            const auto q=step(step(p,d),0);
            const int n=g.world.block(q.x,q.y,q.z);
            if (same(n) || tagged(n,TagSupportsChorusPlant)) return true;
        }
        return same(down) || tagged(down,TagSupportsChorusPlant);
    case MangrovePropagule: return v[Mode]==Hanging?tagged(near(1),TagSupportsHangingMangrove):tagged(down,TagSupportsMangrovePropagule);
    case BigDripleaf: return same(down) || type(down)==BigDripleafStem || tagged(down,TagSupportsBigDripleaf);
    case BigDripleafStem:
        return (same(down) || tagged(down,TagSupportsBigDripleaf)) && (same(near(1)) || type(near(1))==BigDripleaf);
    case SmallDripleaf:
        return v[Mode]==Lower?tagged(down,TagSupportsSmallDripleaf):same(down) && placeStates[down][Mode]==Lower;
    default: return true;
    }
}

// 잇따라 바뀔 때는 by 가 지금 월드의 것과 다를 수 있다. 바닐라의 updateShape 이 인자로 받는 것은 by, 월드에서 읽는 것은 near 다
int Interaction::refreshedState(BlockPos p,int s,int changedFace,int by) const {
    const auto& v=placeStates[s];
    auto near=[&](int d) { const auto q=step(p,d); return g.world.block(q.x,q.y,q.z); };
    auto type=[&](int n) { return placeBlocks[g.blocks[n].block][KindId]; };
    auto tagged=[&](int n,int tag) {
        const int b=g.blocks[n].block;
        if (placementTagRevision!=g.registries.tagRevision) return g.registries.tagged("minecraft:block",tagNames[tag],b);
        return (placeBlocks[b][TagLo+tag/31]&(1<<(tag%31)))!=0;
    };
    const int kind=type(s);
    const auto& rule=placeBlocks[g.blocks[s].block];
    auto same=[&](int n) { return g.blocks[n].block==g.blocks[s].block; };
    auto has=[&](int n,std::string_view value) { return states[n].props.find(value)!=std::string::npos; };
    auto sturdy=[&](int d) { return (g.blocks[near(d)].sturdy&(1<<opposite(d)))!=0; };
    auto attach=[&](int d) { return (placeStates[near(d)][Mask]&(4096<<opposite(d)))!=0; };
    switch (kind) {
    case Stair: {
        if (changedFace==0 || changedFace==1) return s;
        const int dir=v[Facing];
        auto similar=[&](int n) { return type(n)==Stair && placeStates[n][Mode]==v[Mode]; };
        for (int outer=1;outer>=0;--outer) {
            const int n=near(outer?dir:opposite(dir)), otherDir=placeStates[n][Facing];
            if (!similar(n) || otherDir/2==dir/2) continue;
            const int other=near(outer?opposite(otherDir):otherDir);
            if (similar(other) && placeStates[other][Facing]==dir) continue;
            const bool left=otherDir==leftOf(dir);
            return property(s,"shape",outer?(left?"outer_left":"outer_right"):(left?"inner_left":"inner_right"));
        }
        return property(s,"shape","straight");
    }
    case FenceGate: {
        const int d=changedFace<0?clockwise[v[Facing]]:changedFace;
        if (d/2!=clockwise[v[Facing]]/2) return s;
        return property(s,"in_wall",truth(tagged(changedFace<0?near(d):by,TagWalls) || tagged(near(opposite(d)),TagWalls)));
    }
    case Fence: case Wall: case IronBars: {
        if (changedFace==0 || (changedFace==1 && kind!=Wall)) return s;
        int joined=v[Faces]&60;
        for (int d:horizontal) {
            if (changedFace>=0 && changedFace!=d) continue;
            const int n=changedFace<0?near(d):by;
            bool join=(g.blocks[n].sturdy&(1<<opposite(d))) && !(placeStates[n][Mask]&NoConnect);
            if (kind==Fence) join|=tagged(n,TagFences) && tagged(n,TagWoodenFences)==tagged(s,TagWoodenFences);
            else join|=type(n)==IronBars || tagged(n,TagWalls);
            if (kind!=IronBars && type(n)==FenceGate && placeStates[n][Facing]/2!=d/2) join=true;
            if (join==bool(joined&(1<<d))) continue;
            joined^=1<<d;
            if (kind!=Wall) s=property(s,side(d),truth(join));
        }
        if (kind!=Wall) return s;
        const int up=changedFace==1?by:near(1);
        int mask=placeStates[up][Mask];
        if (const auto& f=g.blocks[up]; f.shapeOffset) {  // 점적석은 자리마다 흔들려서 표의 값(원점)과 다르게 덮는다
            mask&=(1<<24)-1;
            const auto shift=blockOffset(f,p.x,p.y+1,p.z);
            for (const auto& box:g.blocks.shape(f.collision)) for (int d:{0,2,3,4,5}) {
                double lo[2]{.4375,.4375},hi[2]{.5625,.5625};
                if (d) (d&1?hi:lo)[d<4]=d&1;
                bool covers=box.min[1]<=1e-7;
                for (int i:{0,1}) covers&=box.min[i*2]+shift[i*2]<=lo[i]+1e-7 && box.max[i*2]+shift[i*2]>=hi[i]-1e-7;
                if (covers) mask|=1<<(24+d);
            }
        }
#if MC >= 260400  // 꿀 블록은 윤곽의 아랫면으로 본다
        if (tagged(up,TagWallSideShapeOverride)) mask|=61<<24;
#endif
        const int tall=joined&(mask>>24);
        for (int d:horizontal) s=property(s,side(d),!(joined&(1<<d))?"none":(tall&(1<<d))?"tall":"low");
        const bool corner=!joined || (joined&12)==4 || (joined&12)==8 || (joined&48)==16 || (joined&48)==32;
        const bool high=(tall&12)==12 || (tall&48)==48;
        const bool post=corner || (type(up)==Wall && (placeStates[up][Faces]&2)) ||
            (!high && (tagged(up,TagWallPostOverride) || (mask&(1<<24))));
        return property(s,"up",truth(post));
    }
    case Snowy: return changedFace<0 || changedFace==1 ? property(s,"snowy",truth(tagged(changedFace<0?near(1):by,TagSnow))) : s;
    case Chest: case CopperChest: {  // 짝이 생기거나 없어지면 모양이, 구리 상자는 짝의 녹까지 따라간다 (ChestBlock, CopperChestBlock.updateShape)
        if (changedFace<2) return s;
        auto left=[&](int n) { return states[n].props.find("type=left")!=std::string::npos; };
        auto pair=[&](int n) { const int d=placeStates[n][Facing]; return left(n)?clockwise[d]:leftOf(d); };
        const int n=by, b=g.blocks[s].block, other=g.blocks[n].block;
        if (kind==CopperChest?(type(n)==Chest || type(n)==CopperChest) && tagged(n,TagCopperChests):other==b) {
            if (v[Mode]==Single && placeStates[n][Mode]!=Single && v[Facing]==placeStates[n][Facing] && pair(n)==opposite(changedFace))
                s=property(s,"type",left(n)?"right":"left");
            if (placeStates[s][Mode]!=Single && pair(s)==changedFace) s+=g.blocks.types[other].firstState-g.blocks.types[b].firstState;
        } else if (pair(s)==changedFace) s=property(s,"type","single");
        return s;
    }
    case Lantern: case AmethystCluster: case BaseCoralPlantType: case SeaPickle: case HangingRoots:
    case CeilingHangingSign: case StandingSign: case WallSign: case Ladder: case BigDripleaf: case BigDripleafStem:
        if (changedFace<0 && !survivesDrain(p,s)) return 0;
        if (kind==BigDripleaf && changedFace==1 && same(by)) {
            const int stem=property(g.blocks.defaultState("minecraft:big_dripleaf_stem"),"facing",side(v[Facing]));
            return property(stem,"waterlogged",truth(v[Wet]>0));
        }
        break;
#if MC >= 260400
    case Jukebox: {  // JukeboxBlockEntity.isInPlaylistMode: 위에 홑상자가 있으면 이어서 튼다
        const int up=near(1), above=type(up);
        const bool on=tagged(up,TagJukeboxContainers) && g.world.blockEntity(step(p,1)) &&
            placeItems[placeBlocks[g.blocks[up].block][AsItem]][Capacity]>0 && ((above!=Chest && above!=CopperChest) || placeStates[up][Mode]==Single);
        return property(s,"playlist_mode",truth(on));
    }
#endif
    case Note: {
        if (changedFace>1) return s;
        const int up=placeStates[near(1)][Instrument], under=placeStates[near(0)][Instrument];
        const auto& props=states[up<0?-up:std::max(g.blocks.types[g.blocks[s].block].defaultState,under)].props;
        const auto from=props.find("instrument=")+11;
        return property(s,"instrument",props.substr(from,props.find(',',from)-from));
    }
    case PotentSulfur: {
        const auto& above=g.blocks[near(1)];
        const int down=near(0);
        const char* next="dry";
        if (above.fluid==Fluid::Water && above.is(BlockFacts::FluidSource)) {
            const bool full=g.blocks[down].fluid==Fluid::None || g.blocks[down].is(BlockFacts::FluidSource);
            next=full && tagged(down,TagCausesContinuousGeyserEruptions)?"continuous":
                !full || !tagged(down,TagCausesPeriodicGeyserEruptions)?"wet":has(s,"=erupting")?"erupting":"dormant";
        }
        return property(s,"potent_sulfur_state",next);
    }
    case Speleothem: {
        if (changedFace>1) return s;
        auto aligned=[&](int n,int d) { return placeStates[n][Facing]==d && tagged(n,TagSpeleothems); };
        const int tip=v[Facing], front=near(tip), back=near(opposite(tip)), thickness=placeStates[front][Mode];
        if (changedFace==opposite(tip) && !survivesDrain(p,s)) return s;
        if (same(front) && aligned(front,opposite(tip))) return property(s,"thickness",v[Mode]==Merged || thickness==Merged?"tip_merge":"tip");
        return property(s,"thickness",!aligned(front,tip)?"tip":thickness==Tip || thickness==Merged?"frustum":aligned(back,tip)?"middle":"base");
    }
    }
    // 여기부터는 옆 칸이 바뀌었을 때만. 받침을 잃어 공기가 되는 것은 바닐라도 클라이언트에서는 무시한다 (Block.updateOrDestroy)
    if (changedFace<0) return s;
    const int d=changedFace;
    switch (kind) {
    case AbstractBed: {
        const bool foot=has(s,"part=foot");
        if (d!=(foot?v[Facing]:opposite(v[Facing])) || !same(by) || has(by,"part=foot")==foot) return s;
        return property(s,"occupied",truth(has(by,"occupied=true")));
    }
    case AttachedStem: return d==v[Facing] && g.blocks[by].block!=rule[Variant]?rule[Paired]:s;
    case BambooSapling: return d==1 && type(by)==BambooStalk && survivesDrain(p,s)?rule[Paired]:s;
    case BambooStalk: return d==1 && same(by) && placeStates[by][Amount]>v[Amount]?property(s,"age","1"):s;
    case Bell: {
        const bool two=has(s,"=double_wall");
        if (d/2!=v[Facing]/2) return s;
        if (two && !(g.blocks[by].sturdy&(1<<d))) return property(property(s,"attachment","single_wall"),"facing",side(opposite(d)));
        if (has(s,"=single_wall") && d==opposite(v[Facing]) && (g.blocks[by].sturdy&(1<<v[Facing]))) return property(s,"attachment","double_wall");
        return s;
    }
    case Campfire: return d?s:property(s,"signal_fire",truth(type(by)==Ordinary && placeBlocks[g.blocks[by].block][Variant]==1));
    case ChorusPlant:
        if (!survivesDrain(p,s)) return s;
        return property(s,side(d),truth(same(by) || type(by)==ChorusFlower || (d==0 && tagged(by,TagSupportsChorusPlant))));
    case ConcretePowder:
        for (int e=1;e<6;++e) if (g.blocks[near(e)].fluid==Fluid::Water && !sturdy(e)) return rule[Paired];
        return s;
    case Door: {
        const bool lower=v[Mode]==Lower;
        if (d>1 || lower!=(d==1) || type(by)!=Door || (placeStates[by][Mode]==Lower)==lower) return s;
        return property(by,"half",lower?"lower":"upper");
    }
    case Fire: {
        auto burns=[&](int n) { return (blockStates[n][FireFlags]&Burns)!=0; };
        const bool solid=sturdy(0), fuel=burns(near(0));
        int faces=0;
        for (int e=1;e<6;++e) if (burns(near(e))) faces|=1<<(e-1);
        if (!solid && !fuel && !faces) return s;
        if (tagged(near(0),TagSoulFireBase)) return fireStates[32];
        return property(fireStates[solid || fuel?0:faces],"age",std::to_string(v[Amount]));
    }
    case GrowingPlantHead: case GrowingPlantBody: {
        const bool body=kind==GrowingPlantBody;
        const int grow=(body?placeBlocks[rule[Paired]]:rule)[Variant]?1:0;
        auto family=[&](int n) { return same(n) || g.blocks[n].block==rule[Paired]; };
        if (body?d!=grow || family(by):d==grow?!family(by):d!=opposite(grow) || !survivesDrain(p,s) || !family(near(grow))) return s;
        // 새 머리의 나이는 바닐라도 저마다 무작위라 서버 답이 올 때까지는 0 으로 둔다
        const int next=g.blocks.types[rule[Paired]].defaultState;
        return has(s,"berries=true")?property(next,"berries","true"):next;
    }
    case HangingMoss: return property(s,"tip",truth(!same(near(0))));
    case HugeMushroom: return same(by)?property(s,side(d),"false"):s;
    case MossyCarpet: {
        if (!survivesDrain(p,s)) return s;
        const int up=near(1), down=near(0);
        const bool base=v[Mode]!=NoBase;
        int faces=0;
        for (int e:horizontal) {
            const auto& key=side(e);
            const char* next=!attach(e)?"none":base || has(s,key+"=low")?"low":has(s,key+"=tall")?"tall":"none";
            if (next[0]=='l') {
                if (same(up) && placeStates[up][Mode]==NoBase && (placeStates[up][Faces]&(1<<e))) next="tall";
                if (!base && same(down) && !(placeStates[down][Faces]&(1<<e))) next="none";
            }
            if (next[0]!='n') faces|=1<<e;
            s=property(s,key,next);
        }
        return base || faces?s:0;
    }
    case Multiface:
        if (!(v[Faces]&(1<<d)) || (placeStates[by][Mask]&(4096<<opposite(d)))) return s;
        return v[Faces]&~(1<<d)?property(s,side(d),"false"):0;
    case Vine: {
        if (!d) return s;
        const int up=near(1);
        int faces=v[Faces];
        if ((faces&2) && !(placeStates[up][Mask]&(4096<<1))) { faces&=~2; s=property(s,"up","false"); }
        for (int e:horizontal) if ((faces&(1<<e)) && !attach(e) && !(same(up) && (placeStates[up][Faces]&(1<<e)))) {
            faces&=~(1<<e);
            s=property(s,side(e),"false");
        }
        return faces?s:0;
    }
    case RedstoneWire: {
        if (!d) return s;
        const int joined=v[Faces]&60;
        if (d==1) return wireState(p,s,!joined);
        const int now=wireSide(p,d);
        if ((now!=0)==((joined&(1<<d))!=0) && joined!=60) return property(s,side(d),now==2?"up":now?"side":"none");
        return wireState(p,s,false);
    }
    case TripWire:
        return d<2?s:property(s,side(d),truth(same(by) || (type(by)==TripWireHook && placeStates[by][Facing]==opposite(d))));
    }
    return s;
}

// Level.setBlock 뒤의 updateIndirectNeighbourShapes 와 updateNeighbourShapes
void Interaction::nudgeNeighbours(BlockPos p,int old,int state,bool immediate,int limit) {
    auto at=[&](BlockPos q) { return g.world.block(q.x,q.y,q.z); };
    auto nudge=[&](BlockPos q,int face,int by) {
        const int s=at(q);
        if (g.blocks[s].is(BlockFacts::Air)) return;
        const int next=refreshedState(q,s,face,by);
        if (next!=s && next>=0 && !g.blocks[next].is(BlockFacts::Air)) predict(q,next,immediate,limit);
    };
    auto wire=[&](BlockPos q) { return placeBlocks[g.blocks[at(q)].block][KindId]==RedstoneWire; };
    auto indirect=[&](int s) {  // 가루는 비스듬히 위아래의 가루와도 이어진다
        if (placeBlocks[g.blocks[s].block][KindId]!=RedstoneWire) return;
        for (int d:{2,5,3,4}) {
            const auto q=step(p,d);
            if (!(placeStates[s][Faces]&(1<<d)) || wire(q)) continue;
            for (int e:{0,1}) if (wire(step(q,e))) nudge(step(q,e),opposite(d),at(step(p,e)));
        }
    };
    indirect(old);
    for (int d:{4,5,2,3,0,1}) nudge(step(p,d),opposite(d),state);
    indirect(state);
}

Interaction::Result Interaction::placeBlock(int hand,const HitResult& hit,bool sneak,bool creative,bool master,BlockPos& placedPos) {
    BlockPos p;
    const int item=placementItem(hand,hit,sneak,p);
    if (!item) return Pass;
    if (item<0) return Fail;
    const auto& ir=placeItems[item];
    if (ir[OpOnly] && !(master && creative)) return Fail;
    const auto* me=g.entities.find(g.playerId);
    if (!me) return Fail;
    const int b=ir[Base], face=hit.face;
    const auto& rule=placeBlocks[b];
    const int kind=rule[KindId], base=g.blocks.types[b].defaultState;
    const int rot=mth::floor(me->yRot/90.+.5)&3, forward=horizontal[rot];
    const bool direct=World::packed(p)==World::packed(hit.pos);
    auto at=[&](BlockPos pos) { return g.world.block(pos.x,pos.y,pos.z); };
    auto type=[&](int s) { return placeBlocks[g.blocks[s].block][KindId]; };
    auto same=[&](int s) { return g.blocks[s].block==b; };
    auto facing=[&](int s) { return placeStates[s][Facing]; };
    auto has=[&](int s,int bit) { return (placeStates[s][Mask]&bit)!=0; };
    // 서버가 태그를 갱신한 뒤 첫 배치 때만 소속을 다시 계산한다.
    if (placementTagRevision!=g.registries.tagRevision) {
        for (auto& row:placeBlocks) row[TagLo]=row[TagHi]=0;
        placementFluids.fill(0);
        for (int t=0;t<int(std::size(tagNames));++t) {
            if (const auto* set=g.registries.tag("minecraft:block",tagNames[t])) {
                for (int id:*set) if (id>=0 && id<int(placeBlocks.size()))
                    placeBlocks[id][TagLo+t/31]|=1<<(t%31);
            }
            if (const auto* set=g.registries.tag("minecraft:fluid",tagNames[t])) {
                for (int i=0;i<int(std::size(liquidNames));++i)
                    if (set->count(g.registries.id("minecraft:fluid",liquidNames[i]))) placementFluids[i]|=1ull<<t;
            } else if (t==TagWater || t==TagLava) {
                const int baseFluid=t==TagWater?1:3;
                placementFluids[baseFluid]|=1ull<<t;
                placementFluids[baseFluid+1]|=1ull<<t;
            }
        }
        placementTagRevision=g.registries.tagRevision;
    }
    auto tagged=[&](int s,int tag) { return (placeBlocks[g.blocks[s].block][TagLo+tag/31]&(1<<(tag%31)))!=0; };
    auto fluidTag=[&](int s,int tag) {
        const auto& f=g.blocks[s];
        const int idx=f.fluid==Fluid::None?0:(f.fluid==Fluid::Water?1:3)+int(!f.is(BlockFacts::FluidSource));
        return (placementFluids[idx]&(1ull<<tag))!=0;
    };
    auto water=[&](int s) { return fluidTag(s,TagWater); };
    auto sourceWater=[&](int s) { return g.blocks[s].fluid==Fluid::Water && g.blocks[s].is(BlockFacts::FluidSource); };
    auto sends=[&](BlockPos n,int s,int d,bool strong) {
        const auto& r=placeStates[s];
        if (type(s)==Diode && r[Mode]==Powered && facing(s)==d) {
            const auto* be=g.world.blockEntity(n);
            return be && be->data.i32("OutputSignal")>0;
        }
        if (type(s)==RedstoneWire && d>=2 && (r[Signal]&2)) {
            const int connected=wireState(n,s,!r[Faces]);
            return (placeStates[connected][Faces]&(1<<opposite(d)))!=0;
        }
        return (r[Signal]&((strong?64:1)<<d))!=0;
    };
    auto powered=[&](BlockPos pos) {
        for (int d=0;d<6;d++) {
            const auto n=step(pos,d);
            const int s=at(n);
            if (sends(n,s,d,false)) return true;
            if (has(s,Conductor)) for (int e=0;e<6;e++) {
                const auto q=step(n,e);
                if (sends(q,at(q),e,true)) return true;
            }
        }
        return false;
    };
    // 비계는 처음 클릭한 칸이 아닌 기둥 끝을 바꾼다.
    const bool extend=kind==Scaffolding && same(at(p));
    if (extend) {
        const int dir=sneak?(hit.inside?opposite(face):face):(face==1?forward:1);
        int n=0;
        do {
            p=step(p,dir);
            if (!same(at(p))) break;
            if (dir>=2 && ++n==7) return Fail;
        } while (true);
        if (!replaceable(at(p),item,hit,sneak,direct)) return Fail;
    }
    const auto& dim=g.world.dimension();
    if (p.y<dim.minY || p.y>=dim.minY+dim.height || !g.world.loaded(p.x>>4,p.z>>4)) return Fail;
    const int old=at(p);
    const bool wet=sourceWater(old);
    int s=blocks[b].placement[face*8+rot*2+int(hit.location[1]-p.y>.5)];
    auto set=[&](const std::string& key,const std::string& val) { s=property(s,key,val); };
    auto dirs=[&]() { return order(*me,direct?-1:opposite(face)); };
    auto near=[&](int d) { return at(step(p,d)); };
    auto sturdy=[&](int d) { return (g.blocks[near(d)].sturdy&(1<<opposite(d)))!=0; };
    auto attach=[&](int d) { return has(near(d),4096<<opposite(d)); };
    auto center=[&](int d) { return has(near(d),1<<opposite(d)) && (d!=1 || !tagged(near(d),TagUnstableBottomCenter)); };
    auto bright=[&]() { return std::max(g.world.skyLight(p.x,p.y,p.z),g.world.blockLight(p.x,p.y,p.z)); };

    if (kind!=Ordinary) {
        const int down=near(0), up=near(1);
        auto soil=[&](int tag) { return tagged(down,tag); };
        if (kind==Door || kind==DoublePlant || kind==SmallDripleaf) {
            if (p.y+1>=dim.minY+dim.height || !replaceable(up,item,hit,sneak,direct)) return Fail;
            if (kind==DoublePlant) s=base;
            else if (kind==SmallDripleaf) s=property(base,"facing",side(opposite(forward)));
        }
        // 같은 종류의 층을 쌓으면 방향·불·수분 등 기존 속성을 보존한다.
        if (same(old) && *amountKey(kind)) {
            s=old;
            set(amountKey(kind),std::to_string(placeStates[old][Amount]+1));
        }
        if (ir[WallType]>=0) {
            const int wall=g.blocks.types[ir[WallType]].defaultState;
            const auto look=dirs();
            const bool hanging=kind==CeilingHangingSign, skull=kind==AbstractSkull;
            int wallDir=-1;
            for (int dir:look) if (dir>=2) {
                bool ok=sturdy(dir);
                if (skull) ok=!replaceable(near(dir),item,hit,sneak,direct);
                else if (kind==StandingSign || kind==Banner) ok=g.blocks[near(dir)].is(BlockFacts::Solid);
                else if (hanging) {
                    auto support=[&](int d) {
                        const int n=near(d);
                        return tagged(n,TagWallHangingSigns)?facing(n)/2==dir/2:sturdy(d);
                    };
                    ok=face/2!=dir/2 && (support(clockwise[dir]) || support(leftOf(dir)));
                }
                if (ok) { wallDir=dir; break; }
            }
            s=-1;
            for (int dir:look) {
                if (dir>=2 && wallDir>=2) {
                    s=wall;
                    set("facing",side(opposite(wallDir)));
                    break;
                }
                if (dir!=int(hanging)) continue;
                if (hanging) {
                    if (!has(up,1)) continue;
                    bool middle=sneak || !has(up,1<<18);
                    if (!sneak && tagged(up,TagAllHangingSigns)) {
                        const int rotation=placeStates[up][Amount];
                        int d=facing(up);
                        if (d<0 && rotation%4==0) d=horizontal[(rotation/4)&3];
                        if (d/2==forward/2) middle=false;
                    }
                    s=base;
                    set("attached",truth(middle));
                    set("rotation",std::to_string(middle?rotationSegment(me->yRot+180.f):((rot+2)*4)&15));
                } else {
                    if (kind==BaseTorch && !center(0)) continue;
                    if (kind==BaseCoralPlantType && !sturdy(0)) continue;
                    if ((kind==Banner || kind==StandingSign) && !g.blocks[down].is(BlockFacts::Solid)) continue;
                    s=base;
                    if (skull || kind==Banner || kind==StandingSign)
                        set("rotation",std::to_string(rotationSegment(me->yRot+(skull?0.f:180.f))));
                }
                break;
            }
            if (s<0) return Fail;
            if (skull) set("powered",truth(powered(p)));
        } else switch (kind) {
        case Slab:
            if (same(old)) s=property(property(old,"type","double"),"waterlogged","false");
            break;
#if MC >= 260400
        case Jukebox:
#endif
        case Stair: case IronBars: case Note: case PotentSulfur: s=refreshedState(p,s); break;
        case AbstractBed: {
            const BlockPos end=step(p,forward);
            auto edges=g.border.edges(1);
            if (end.x<edges[0] || end.z<edges[2] || end.x>=edges[1] || end.z>=edges[3] ||
                !replaceable(at(end),item,hit,sneak,direct)) return Fail;
            s=property(base,"facing",side(forward));
            break;
        }
        case Door: {
            if (!sturdy(0)) return Fail;
            const int left=leftOf(forward), right=clockwise[forward];
            auto weight=[&](int d) {
                return int(g.blocks[near(d)].is(BlockFacts::FullCollision))+int(g.blocks[at(step(step(p,d),1))].is(BlockFacts::FullCollision));
            };
            const int balance=weight(right)-weight(left);
            auto door=[&](int d) { return type(near(d))==Door && placeStates[near(d)][Mode]==Lower; };
            const bool doorL=door(left),doorR=door(right);
            const bool rightHit=(hit.location[0]-p.x-.5)*kSteps[right][0]+(hit.location[2]-p.z-.5)*kSteps[right][2]>0;
            const bool hinge=(doorL && !doorR) || balance>0 || (doorL==doorR && !balance && rightHit);
            const bool open=powered(p) || powered(step(p,1));
            s=property(base,"facing",side(forward));
            set("hinge",hinge?"right":"left");
            set("powered",truth(open));
            set("open",truth(open));
            break;
        }
        case TrapDoor: case FenceGate: {
            if (kind==TrapDoor && direct) {
                s=property(base,"facing",side(opposite(forward)));
                set("half",face==1?"bottom":"top");
            } else if (kind==FenceGate) {
                set("in_wall",truth(tagged(near(leftOf(forward)),TagWalls) || tagged(near(clockwise[forward]),TagWalls)));
            }
            if (powered(p)) { set("powered","true"); set("open","true"); }
            break;
        }
        case Scaffolding: {
            int distance=same(down)?placeStates[down][Amount]:sturdy(0)?0:7;
            for (int d:horizontal) if (same(near(d))) distance=std::min(distance,placeStates[near(d)][Amount]+1);
            if (distance==7 && !extend) return Fail;
            s=base;
            set("distance",std::to_string(distance));
            set("bottom",truth(distance>0 && !same(down)));
            break;
        }
        case Lantern:
            s=-1;
            for (int d:dirs()) if (d<2 && center(d)) { s=property(base,"hanging",truth(d==1)); break; }
            break;
        case Bell:
            s=base;
            set("facing",side(face>=2?opposite(face):forward));
            if (face>=2 && sturdy(opposite(face))) set("attachment",sturdy(face)?"double_wall":"single_wall");
            else if (face!=0 && sturdy(0)) set("attachment","floor");
            else if (face!=1 && center(1)) set("attachment","ceiling");
            else return Fail;
            break;
        case Ladder: case TripWireHook: case ShelfMushroom: case Cocoa:
            if (kind==Ladder && !direct && same(near(opposite(face))) && facing(near(opposite(face)))==face) return Fail;
            s=-1;
            for (int d:dirs()) if (d>=2 && (kind==Cocoa?tagged(near(d),TagSupportsCocoa):sturdy(d))) {
                s=property(base,"facing",side(kind==Cocoa?d:opposite(d)));
                break;
            }
            break;
        case FaceAttachedHorizontalDirectional: case Grindstone:
            s=-1;
            for (int d:dirs()) if (kind==Grindstone || sturdy(d)) {
                s=property(base,"face",d==0?"floor":d==1?"ceiling":"wall");
                set("facing",side(d<2?forward:opposite(d)));
                break;
            }
            break;
        case AmethystCluster: if (!sturdy(opposite(face))) return Fail; break;
        case BaseCoralPlantType: case LeafLitter: if (!sturdy(0)) return Fail; break;
        case Cake: if (!g.blocks[down].is(BlockFacts::Solid)) return Fail; break;
        case Candle: if (!center(0)) return Fail; break;
        case Carpet: if (g.blocks[down].is(BlockFacts::Air)) return Fail; break;
        case BasePressurePlate: if (!has(down,Rigid) && !center(0)) return Fail; break;
        case BaseRail: case Repeater: case Diode:
            if (!has(down,Rigid)) return Fail;
            if (kind==Repeater) for (int d:{leftOf(forward),clockwise[forward]}) {
                int n=near(d);
                if ((type(n)==Repeater || type(n)==Diode) && sends(step(p,d),n,d,true)) set("locked","true");
            }
            break;
        case RedstoneWire:
            if (!sturdy(0) && type(down)!=Hopper) return Fail;
            s=wireState(p,s,false);
            break;
        case SnowLayer:
            if (soil(TagCannotSupportSnowLayer) || (!soil(TagSupportOverrideSnowLayer) &&
                !has(down,2<<18) && !(same(down) && placeStates[down][Amount]==8))) return Fail;
            break;
        case Multiface: case Vine: {
            const int previous=same(old)?placeStates[old][Faces]:0;
            if (kind==Multiface) for (int d=0;d<6;++d) if ((previous&(1<<d)) && !attach(d)) return Fail;
            s=-1;
            for (int d:dirs()) {
                if ((!d && kind==Vine) || (previous&(1<<d))) continue;
                if (attach(d) || (kind==Vine && d>=2 && same(up) && (placeStates[up][Faces]&(1<<d)))) {
                    s=property(same(old)?old:base,side(d),"true");
                    break;
                }
            }
            if (kind==Vine && s>=0 && !survivesDrain(p,s)) return Fail;
            break;
        }
        case Cactus:
            if ((!same(down) && !soil(TagSupportsCactus)) || has(up,Liquid)) return Fail;
            for (int d:horizontal) if (g.blocks[near(d)].is(BlockFacts::Solid) || fluidTag(near(d),TagLava)) return Fail;
            break;
        case CactusFlower: if (!has(down,2) && !soil(TagSupportOverrideCactusFlower)) return Fail; break;
        case HangingMoss: if (!same(up) && !attach(1)) return Fail; break;
        case HangingRoots: if (!sturdy(1)) return Fail; break;
        case SporeBlossom: if (!center(1) || water(old)) return Fail; break;
        case LilyPad: case Frogspawn: {
            const auto tag=kind==LilyPad?TagSupportsLilyPad:TagSupportsFrogspawn;
            // 26.4 는 흐르는 물도 같은 유체라 고인 것인지 따로 본다 (FluidState.isSourceOfType)
            const bool still=MC<260400 || g.blocks[down].is(BlockFacts::FluidSource);
            if (g.blocks[old].fluid!=Fluid::None || !((still && fluidTag(down,tag)) || soil(tag))) return Fail;
            break;
        }
        case SugarCane:
            if (!same(down)) {
                if (!soil(TagSupportsSugarCane)) return Fail;
                bool adjacent=false;
                for (int d:horizontal) {
                    const int n=at(step(step(p,0),d));
                    if (tagged(n,TagSupportsSugarCaneAdjacently) || fluidTag(n,TagSupportsSugarCaneAdjacently)) { adjacent=true; break; }
                }
                if (!adjacent) return Fail;
            }
            break;
        case BambooStalk:
            if (g.blocks[old].fluid!=Fluid::None || !soil(TagSupportsBamboo)) return Fail;
            if (type(down)==BambooSapling) s=base;
            else if (same(down) || same(up)) s=property(base,"age",std::to_string(placeStates[same(down)?down:up][Amount]));
            else s=rule[Paired];
            break;
        case Azalea: if (!soil(TagSupportsAzalea)) return Fail; break;
        case DryVegetation: if (!soil(TagSupportsDryVegetation)) return Fail; break;
        case WitherRose: if (!soil(TagSupportsWitherRose)) return Fail; break;
        case MangrovePropagule: if (!soil(TagSupportsMangrovePropagule)) return Fail; break;
        case Mushroom:
#if MC >= 260400  // 26.4 부터 빛을 보지 않고, 가운데만 받쳐 주면 된다 (퍼질 때만 빛을 본다)
            if (!center(0)) return Fail;
            break;
#endif
            if (!soil(TagOverridesMushroomLightRequirement) && (!g.blocks[down].is(BlockFacts::SolidRender) || bright()>=13)) return Fail;
            break;
        case NetherWart: if (!soil(TagSupportsNetherWart)) return Fail; break;
        case NetherSprouts: if (!soil(TagSupportsNetherSprouts)) return Fail; break;
        case NetherRoots: if (!soil(rule[Variant]?TagSupportsCrimsonRoots:TagSupportsWarpedRoots)) return Fail; break;
        case NetherFungus: if (!soil(rule[Variant]?TagSupportsCrimsonFungus:TagSupportsWarpedFungus)) return Fail; break;
        case Stem: if (!soil(rule[Variant]?TagSupportsPumpkinStem:TagSupportsMelonStem)) return Fail; break;
        case Crop: case PitcherCrop:
            if (!soil(TagSupportsCrops) || bright()<8) return Fail;
            break;
        case Vegetation: case DoublePlant: case FlowerBed:
            if (!soil(TagSupportsVegetation)) return Fail;
            break;
        case BigDripleaf:
            if (same(down) || type(down)==BigDripleafStem) set("facing",side(facing(down)));
            else if (!soil(TagSupportsBigDripleaf)) return Fail;
            break;
        case SmallDripleaf:
            if (!soil(TagSupportsSmallDripleaf) && !(wet && soil(TagSupportsVegetation))) return Fail;
            break;
        case SeaPickle: if (!has(down,TopCollision) && !sturdy(0)) return Fail; break;
        case Seagrass:
            if (!water(old) || g.blocks[old].fluidAmount!=8 || !sturdy(0) || soil(TagCannotSupportSeagrass)) return Fail;
            s=base;
            break;
        case GrowingPlantHead: {
            const int dir=rule[Variant]?1:0;
            if (rule[Variant]==2 && (!water(old) || g.blocks[old].fluidAmount!=8)) return Fail;
            auto family=[&](int n) { return same(n) || g.blocks[n].block==rule[Paired]; };
            // 나이는 생존 여부를 검사하기 전에 정해진다.
            if (family(near(dir))) s=g.blocks.types[rule[Paired]].defaultState;
            else s=property(base,"age",std::to_string(placementRandom.nextInt(25)));
            if (rule[Variant]==2 && soil(TagCannotSupportKelp)) return Fail;
            if (!family(near(opposite(dir))) && !sturdy(opposite(dir))) return Fail;
            break;
        }
        case ChorusFlower:
            if (type(down)!=ChorusPlant && !soil(TagSupportsChorusFlower)) {
                if (!g.blocks[down].is(BlockFacts::Air)) return Fail;
                int count=0;
                for (int d:horizontal) {
                    if (type(near(d))==ChorusPlant) ++count;
                    else if (!g.blocks[near(d)].is(BlockFacts::Air)) return Fail;
                }
                if (count!=1) return Fail;
            }
            break;
        case ChorusPlant: {
            bool supported=same(down) || soil(TagSupportsChorusPlant);
            s=base;
            for (int d=0;d<6;++d) {
                int n=near(d);
                set(side(d),truth(same(n) || type(n)==ChorusFlower || (d==0 && soil(TagSupportsChorusPlant))));
                if (d>=2 && same(n)) {
                    if (!g.blocks[down].is(BlockFacts::Air) && !g.blocks[up].is(BlockFacts::Air)) return Fail;
                    const int f=at(step(step(p,d),0));
                    supported|=same(f) || tagged(f,TagSupportsChorusPlant);
                }
            }
            if (!supported) return Fail;
            break;
        }
        case Leaves: {
            int distance=7;
            for (int d=0;d<6;d++) {
                const int n=near(d);
                if (tagged(n,TagPreventsNearbyLeafDecay)) { distance=1; break; }
                if (type(n)==Leaves) distance=std::min(distance,placeStates[n][Amount]+1);
            }
            if (distance!=7) set("distance",std::to_string(distance));
            break;
        }
        case Snowy: if (tagged(up,TagSnow)) set("snowy","true"); break;
        case HugeMushroom:
            for (int d=0;d<6;d++) if (same(near(d))) set(side(d),"false");
            break;
        case TripWire:
            for (int d:horizontal) {
                const int n=near(d);
                if (same(n) || (type(n)==TripWireHook && facing(n)==opposite(d))) set(side(d),"true");
            }
            break;
        case EndRod:
            if (same(near(opposite(face))) && facing(near(opposite(face)))==face) set("facing",side(opposite(face)));
            break;
        case Test:
            if (auto patch=inventory.hand(hand).component("minecraft:block_state"))
                if (auto mode=patch->find("mode")) set("mode",mode->text);
            break;
        case Shelf: if (powered(p)) set("powered","true"); break;
        case RedstoneLamp: if (powered(p)) set("lit","true"); break;
        case Command: case Observer: case Barrel: case PistonBase: case Dispenser: case Crafter: {
            const int dir=order(*me,-1)[0], front=opposite(dir);
            if (kind==Crafter) {
                const int top=front==0?opposite(forward):front==1?forward:1;
                set("orientation",side(front)+"_"+side(top));
                set("triggered",truth(powered(p)));
            } else set("facing",side(kind==Observer?dir:front));
            break;
        }
        case Campfire:
            if (type(down)==Ordinary && placeBlocks[g.blocks[down].block][Variant]==1) set("signal_fire","true");
            if (wet) set("lit","false");
            break;
        case ConcretePowder:
            if (water(old)) s=rule[Paired];
            else for (int d=1;d<6;++d) if (water(near(d)) && !sturdy(d)) { s=rule[Paired]; break; }
            break;
        case Farmland: case Path:
            if (g.blocks[up].is(BlockFacts::Solid) && !(kind==Path?type(up)==FenceGate:tagged(up,TagMaintainsFarmland))) s=rule[Paired];
            else s=base;
            break;
        case CreakingHeart: {
            const int a=near(face), c=near(opposite(face));
            if (placeStates[a][Amount]==face/2 && placeStates[c][Amount]==face/2 && tagged(a,TagPaleOakLogs) && tagged(c,TagPaleOakLogs))
                set("creaking_heart_state",creakingActive(g,p)?"awake":"dormant");
            break;
        }
        case Speleothem: {
            auto aligned=[&](int n,int d) { return facing(n)==d && tagged(n,TagSpeleothems); };
            auto supported=[&](int d) {
                const int n=near(opposite(d));
                return sturdy(opposite(d)) || (same(n) && aligned(n,d));
            };
            int tip=me->xRot<0?0:1;
            if (!supported(tip)) tip=opposite(tip);
            if (!supported(tip)) return Fail;
            s=property(base,"vertical_direction",side(tip));
            set("thickness",sneak?"tip":"tip_merge");
            s=refreshedState(p,s);
#if MC >= 260400  // 고드름은 줄기의 맨 끝인지도 적는다
            set("attached",truth(aligned(s,tip) && !same(near(opposite(tip)))));
#endif
            break;
        }
        case Chest: case CopperChest: {
            auto partner=[&](int d) {
                const int n=near(d);
                return (kind==CopperChest?tagged(n,TagCopperChests):same(n)) && placeStates[n][Mode]==Single?facing(n):-1;
            };
            int dir=opposite(forward), pair=-1;
            if (sneak && face>=2) {
                int candidate=partner(opposite(face));
                if (candidate>=2 && candidate/2!=face/2) { dir=candidate; pair=opposite(face); }
            } else if (!sneak) {
                if (partner(clockwise[dir])==dir) pair=clockwise[dir];
                else if (partner(leftOf(dir))==dir) pair=leftOf(dir);
            }
            if (pair<0) break;
            if (kind==CopperChest && type(near(pair))==CopperChest) {
                const int other=g.blocks[near(pair)].block;
                const auto& n=placeBlocks[other];
                int result=rule[Variant]<=n[Variant]?b:other;
                if (n[Waxed]!=rule[Waxed]) result=placeBlocks[result][Clean];
                s=g.blocks.types[result].defaultState;
            }
            set("facing",side(dir));
            set("type",pair==leftOf(dir)?"right":"left");
            break;
        }
        case Fence: case Wall: s=refreshedState(p,base); break;
        case MossyCarpet: {
            if (g.blocks[down].is(BlockFacts::Air)) return Fail;
            s=base;
            for (int d:horizontal) {
                if (!attach(d)) continue;
                const bool high=same(up) && placeStates[up][Mode]==NoBase && (placeStates[up][Faces]&(1<<d));
                set(side(d),high?"tall":"low");
            }
            break;
        }
        }
    }
    if (s<0) return Fail;
    if (placeStates[s][Wet] && !(kind==Ordinary && rule[Variant]==2) && !(same(old) && (kind==Candle || kind==SeaPickle || kind==Slab || kind==Multiface))) {
        const bool fill=kind==BaseCoralPlantType || kind==Conduit?water(old) && g.blocks[old].fluidAmount==8:wet;
        if (fill!=(placeStates[s][Wet]>0)) set("waterlogged",truth(fill));
    }
    if (s==old || obstructed(p,s,false)) return Fail;
    if (ir[ClearAbove]) {
        const int above=at(step(p,1));
        predict(step(p,1),water(above)?g.blocks.defaultState("minecraft:water"):0,false,kAlone);
    }
    predict(p,s,true);
    auto& held=inventory.hand(hand);
    if (auto patch=held.component("minecraft:block_state")) {
        for (const auto& [key,val]:patch->fields) set(key,val.text);
        if (s!=at(p)) predict(p,s);
    }
    if (ir[Contents]) placedComponents(g.world,p,held,ir[Contents],ir[Capacity]);
    // 문·침대는 클라이언트에서도 양쪽을 바꾸지만 작은 흘림잎은 서버에서만 자란다.
    if (kind==Door) predict(step(p,1),property(s,"half","upper"));
    else if (kind==DoublePlant) predict(step(p,1),property(base,"half","upper"));
    else if (kind==AbstractBed) predict(step(p,facing(s)),property(s,"part","head"));
    else if (kind==Jukebox) {
        const auto* data=held.component("minecraft:block_entity_data");
        if (data && data->find("RecordItem")) predict(p,property(s,"has_record","true"));
    }
    placedPos=p;
    if (!creative) {
        if (ir[Bucket]) held=newItemStack("minecraft:bucket");
        else --held.count;
    }
    return Swing;
}

}  // namespace mc
