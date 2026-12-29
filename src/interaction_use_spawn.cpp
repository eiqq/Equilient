#include "interaction.h"
#include "rows.h"

#include <algorithm>
#include <cmath>

namespace mc {
namespace {

enum SpawnKind { Stand, Frame, Painting, Cushion, Crystal, Cart, Boat };
enum EntityFlag {
    Pickable=1, Radius=2, Projectile=4, Living=8, IsBoat=16, IsCart=32, IsStand=64, IsFrame=128,
    IsPainting=256, Horse=512, Bat=1024, Shulker=2048, Creaking=4096, Warden=8192, Parrot=16384, Player=32768
};
enum BlockFlag { Support=1, CrystalBase=2, Ascending=4, North=8, South=16, East=32, West=64, Trapdoor=128, Ladder=256, Rail=512 };
constexpr double eps=1e-7;

bool intersects(const Box& a,const Box& b,double margin=0) {
    for (int i=0;i<3;++i)
        if (a.min[i]>=b.max[i]+margin || a.max[i]<=b.min[i]-margin) return false;
    return true;
}

bool border(const Game& g,const Box& b) {
    auto d=g.border.edges(1);
    const double size=std::max({b.max[0]-b.min[0],b.max[2]-b.min[2],1.});
    const double x=(b.min[0]+b.max[0])*.5,z=(b.min[2]+b.max[2])*.5;
    if (x<d[0]-size || x>=d[1]+size || z<d[2]-size || z>=d[3]+size) return false;
    return b.min[0]+eps<std::floor(d[0]) || b.max[0]-eps>std::ceil(d[1]) ||
           b.min[2]+eps<std::floor(d[2]) || b.max[2]-eps>std::ceil(d[3]);
}

Box spawnBox(int type,Double3 at) {
    const auto& t=entityType(type);
    double w=t.width*.5;
    return {{at[0]-w,at[1],at[2]-w},{at[0]+w,at[1]+t.height,at[2]+w}};
}

// 옆 칸까지 나온 울타리·피스톤도 포함한다. 움직이는 모양만 상황에 맞춰 다시 얻는다.
template<class F>
bool colliders(const Game& g,const Box& box,bool entity,F test) {
    for (int x=mth::floor(box.min[0]-eps)-1;x<=mth::floor(box.max[0]+eps)+1;++x)
        for (int z=mth::floor(box.min[2]-eps)-1;z<=mth::floor(box.max[2]+eps)+1;++z)
            for (int y=mth::floor(box.min[1]-eps)-1;y<=mth::floor(box.max[1]+eps)+1;++y) {
                const int state=g.world.block(x,y,z);
                const auto& f=g.blocks[state];
                if (f.is(BlockFacts::Air)) continue;
                if (f.shapeOffset || (entity && f.is(BlockFacts::DynamicShape))) {
                    const RayContext context{{},box.min[1]};
                    for (auto& b:context.collision(g.blocks,{x,y,z},state,false))
                        if (intersects(b,box,-eps) && test(b)) return true;
                } else {
                    for (const auto& local:g.blocks.shape(f.collision)) {
                        Box b{{x+local.min[0],y+local.min[1],z+local.min[2]},
                              {x+local.max[0],y+local.max[1],z+local.max[2]}};
                        if (intersects(b,box,-eps) && test(b)) return true;
                    }
                }
            }
    return false;
}

bool blocked(const Game& g,const Box& b,bool entity=true) {
    return (entity && border(g,b)) || colliders(g,b,entity,[](const Box&){return true;});
}

Box hanging(Double3 center,int face,double width,double height) {
    double half[3]={width*.5,height*.5,width*.5};
    half[face<2?1:face<4?2:0]=.03125;
    return {{center[0]-half[0],center[1]-half[1],center[2]-half[2]},
            {center[0]+half[0],center[1]+half[1],center[2]+half[2]}};
}

Box actualBox(const Game& g,const Entity& e,int flags) {
    if (!(flags&IsPainting)) return entityBox(e);
    static const int key=entityField("Painting.DATA_PAINTING_VARIANT_ID");
    auto* info=e.get<Nbt>(key);
    if (auto* id=e.get<std::string>(key))
        info=g.registries.value("minecraft:painting_variant",g.registries.id("minecraft:painting_variant",*id));
    return hanging(e.pos,e.spawnData,info?info->i32("width",1):1,info?info->i32("height",1):1);
}

bool spectator(const Game& g,const Entity& e,int flags) {
    if (e.id==g.playerId) return g.spectator();
    if (!(flags&Player)) return false;
    auto i=g.players.find(e.uuid);
    return i!=g.players.end() && i->second.gameMode==3;
}

bool canPush(const Game& g,const Entity& e,int flags,const std::vector<int>& states) {
    if (flags&(IsBoat|IsCart|Parrot)) return true;
    if (!(flags&Living) || (flags&(IsStand|Bat))) return false;
    if (flags&Horse) return e.passengers.empty();
    static const int health=entityField("LivingEntity.DATA_HEALTH_ID"), pose=entityField("Entity.DATA_POSE"),
        move=entityField("Creaking.CAN_MOVE"), shared=entityField("Entity.DATA_SHARED_FLAGS_ID");
    if (auto* value=e.get<float>(health);value && *value<=0) return false;
    if (flags&Shulker) return true;
    if (flags&Warden) {
        auto* p=e.get<std::string>(pose);
        if (p && (*p=="digging" || *p=="emerging")) return false;
    }
    if (flags&Creaking) if (auto* moving=e.get<bool>(move);moving && !*moving) return false;
    int x=mth::floor(e.pos[0]),y=mth::floor(e.pos[1]),z=mth::floor(e.pos[2]);
    int state=g.world.block(x,y,z),block=g.blocks[state].block;
    if (auto* f=e.get<int>(shared);f && (*f&128) && g.registries.tagged("minecraft:block","can_glide_through",block)) return true;
    if (g.registries.tagged("minecraft:block","climbable",block)) return false;
    if (states[state]&Trapdoor) {
        int below=states[g.world.block(x,y-1,z)];
        if ((below&Ladder) && (below&states[state])) return false;
    }
    return true;
}

bool eyeBlocked(const Game& g,const Entity& me,const std::vector<int>& flags) {
    const auto eye=eyePosition(me),look=viewVector(me.yRot,me.xRot);
    auto sweep=entityBox(me);
    for (int i=0;i<3;++i) {
        sweep.min[i]+=std::min(0.,5*look[i])-1;
        sweep.max[i]+=std::max(0.,5*look[i])+1;
    }
    static const int stand=entityField("ArmorStand.DATA_CLIENT_FLAGS"), ground=entityField("AbstractArrow.IN_GROUND");
    bool found=false;
    g.entities.each([&](const Entity& e) {
        if (found || e.removed || e.id==me.id) return;
        int f=flags[e.type];
        double radius=(f&Radius)?1.:0.;
        if (f&Projectile) {
            auto* types=g.registries.tag("minecraft:entity_type","redirectable_projectile");
            if (types?!types->count(e.type):!(f&Pickable)) return;
            if (auto* down=e.get<bool>(ground);down && *down) return;
            radius=1;
        } else if (!(f&Pickable) || spectator(g,e,f)) return;
        if (f&IsStand) if (auto* data=e.get<int>(stand);data && (*data&16)) return;
        auto b=actualBox(g,e,f);
        if (!intersects(b,sweep)) return;
        for (int i=0;i<3;++i) if (eye[i]<b.min[i]-radius || eye[i]>=b.max[i]+radius) return;
        found=true;
    });
    return found;
}

// 가마솥·퇴비통처럼 선택과 충돌 모양이 다른 블록은 클릭한 블록만 다시 자른다.
bool cushionHit(const Game& g,const Entity& me,const HitResult& hit,int state,double& y) {
    int face=hit.face;
    y=hit.location[1];
    if (g.registries.tagged("minecraft:block","cushion_uses_collision_shape",g.blocks[state].block)) {
        auto from=eyePosition(me);
        Double3 d{};
        double length=0;
        for (int i=0;i<3;++i) {
            d[i]=hit.location[i]-from[i];
            length+=d[i]*d[i];
        }
        length=std::sqrt(length);
        if (length<1e-4) return face==1;
        for (int i=0;i<3;++i) d[i]=(hit.location[i]+d[i]/length*.001)-from[i];
        const int p[]={hit.pos.x,hit.pos.y,hit.pos.z}, low[]={4,0,2};
        double t=1;
        for (const auto& b:g.blocks.shape(g.blocks[state].collision)) for (int i=0;i<3;++i) {
            if (std::abs(d[i])<=eps) continue;
            double at=((d[i]<0?b.max[i]:b.min[i])+p[i]-from[i])/d[i];
            if (at<=0 || at>=t) continue;
            auto inside=[&](int j) {
                double coord=from[j]+at*d[j];
                return p[j]+b.min[j]-eps<coord && coord<p[j]+b.max[j]+eps;
            };
            if (inside((i+1)%3) && inside((i+2)%3)) {
                t=at;
                face=low[i]+int(d[i]<0);
                y=from[1]+t*d[1];
            }
        }
    }
    return face==1;
}

bool cushionFits(const Game& g,int x,double y,int z) {
    bool anchor=false,exposed=false;
    for (int j=mth::floor(y-.140625);j<=mth::floor(y);++j) {
        const auto& f=g.blocks[g.world.block(x,j,z)];
        double lo=1e10,hi=-1e10;
        const auto offset=f.shapeOffset?blockOffset(f,x,j,z):Double3{};
        for (const auto& b:g.blocks.shape(f.outline)) {
            lo=std::min(lo,b.min[1]+offset[1]+j);
            hi=std::max(hi,b.max[1]+offset[1]+j);
        }
        if (lo<y && hi>y-.015625) anchor=true;
    }
    if (!anchor) return false;
    static const int type=g.registries.id("minecraft:entity_type","cushion");
    Box slice=spawnBox(type,{x+.5,y,z+.5});
    for (int j=mth::floor(y);j<=mth::floor(std::nextafter(slice.max[1],y));++j)
        if (!g.blocks[g.world.block(x,j,z)].is(BlockFacts::Suffocating)) exposed=true;
    if (!exposed) return false;
    slice.max[1]=y+.015625;
    // 바닥의 얇은 층이 모두 덮였을 때만 실패한다.
    std::vector<Box> uncovered;
    return !colliders(g,slice,false,[&](const Box& b) {
        if (uncovered.empty()) uncovered.push_back(slice);
        for (std::size_t n=uncovered.size();n>0;--n) {
            Box part=uncovered[n-1];
            if (!intersects(part,b,-eps)) continue;
            uncovered[n-1]=uncovered.back();
            uncovered.pop_back();
            for (int i=0;i<3;++i) {
                if (b.min[i]>part.min[i]+eps) {
                    uncovered.push_back(part);
                    uncovered.back().max[i]=part.min[i]=b.min[i];
                }
                if (b.max[i]<part.max[i]-eps) {
                    uncovered.push_back(part);
                    uncovered.back().min[i]=part.max[i]=b.max[i];
                }
            }
        }
        return uncovered.empty();
    });
}
}  // namespace

void Interaction::initSpawn(const std::filesystem::path& data) {
    spawnFlags.resize(g.registries.size("minecraft:entity_type"));
    Rows input(data/"interaction_shapes.tsv");
    for (std::string op;input>>op;input.ignore(10000,'\n')) if (op=="entity") {
        int type=0,pickable=0,projectile=0,living=0;
        double radius=0;
        input>>type>>pickable>>radius>>projectile>>living;
        auto& f=spawnFlags.at(type);
        const auto& t=entityType(type);
        const auto& name=t.name;
        f=(pickable?Pickable:0)|(radius>0?Radius:0)|(living?Living:0);
        if (projectile && name!="minecraft:shulker_bullet") f|=Projectile;
        if (name.find("_boat")!=name.npos || name.find("_raft")!=name.npos) f|=IsBoat;
        if (name.find("minecart")!=name.npos) f|=IsCart;
        if (name=="minecraft:item_frame" || name=="minecraft:glow_item_frame") f|=IsFrame;
        if (name=="minecraft:painting") f|=IsPainting;
        if (name=="minecraft:armor_stand") f|=IsStand;
        if (name=="minecraft:bat") f|=Bat;
        if (name=="minecraft:parrot") f|=Parrot;
        if (name=="minecraft:shulker") f|=Shulker;
        if (name=="minecraft:creaking") f|=Creaking;
        if (name=="minecraft:warden") f|=Warden;
        if (name=="minecraft:player") f|=Player;
        for (auto& field:t.fields) if (field.name=="AbstractHorse.DATA_ID_FLAGS") f|=Horse;
    }
    spawnStates.resize(g.blocks.size());
    for (int s=0;s<g.blocks.size();++s) {
        const auto& name=g.blocks.type(s).name;
        auto& f=spawnStates[s];
        if (name=="minecraft:obsidian" || name=="minecraft:bedrock") f|=CrystalBase;
        if (name=="minecraft:repeater" || name=="minecraft:comparator") f|=Support;
        const auto& props=states[s].props;
        if (name.find("rail")!=name.npos && props.find("shape=")!=props.npos) {
            f|=Rail;
            if (props.find("ascending_")!=props.npos) f|=Ascending;
            else if (props.find("shape=north_")!=props.npos || props.find("shape=south_")!=props.npos) {
                if (props.find("shape=north_south")==props.npos)
                    f|=(props.find("north_")!=props.npos?North:South)|(props.find("_east")!=props.npos?East:West);
            }
        } else if (name=="minecraft:ladder" || (name.find("_trapdoor")!=name.npos && props.find("open=true")!=props.npos)) {
            f|=name=="minecraft:ladder"?Ladder:Trapdoor;
            f|=props.find("north")!=props.npos?North:props.find("south")!=props.npos?South:props.find("east")!=props.npos?East:West;
        }
    }
}

bool Interaction::brushTarget() {
    if (brushHit.type==HitResult::Block) return true;
    // 솔은 지난 회전에서 현재 눈까지의 차이도 반영하고, 충돌 모양을 기준으로 가린다.
    auto& me=*g.entities.find(g.playerId);
    auto from=eyePosition(me);
    auto to=viewVector(me.oldYRot,me.oldXRot);
    const double reach=std::clamp(me.attribute("minecraft:block_interaction_range",4.5),0.,64.);
    for (int i=0;i<3;i++) to[i]=from[i]+to[i]*reach;
    RayContext context{inventory.hand().item,me.pos[1]};
    auto h=clip(g,from,to,RayBlock::Collider,RayFluid::None,&context);
    if (h.type!=HitResult::Block) return false;
    bool clear=true;
    g.entities.each([&](const Entity& e) {
        if (!clear || e.id==me.id || e.removed) return;
        int flags=spawnFlags[e.type];
        if (!(flags&Pickable) || spectator(g,e,flags)) return;
        auto box=actualBox(g,e,flags);
        double lo=0.,hi=1.;
        for (int i=0;i<3;i++) {
            double d=h.location[i]-from[i];
            if (std::abs(d)<eps) {
                if (from[i]<box.min[i]-eps || from[i]>box.max[i]+eps) return;
            } else {
                double a=(box.min[i]-from[i])/d,b=(box.max[i]-from[i])/d;
                lo=std::max(lo,std::min(a,b));
                hi=std::min(hi,std::max(a,b));
            }
        }
        if (lo>0 && lo<hi) clear=false;
    });
    if (clear) brushHit=h;
    return clear;
}

Interaction::Result Interaction::spawnItem(int hand,const HitResult& hit,bool sneak,bool creative,int kind) {
    if (hit.type!=HitResult::Block) return Pass;
    auto& held=inventory.hand(hand);
    const auto& reg=g.registries;
    auto state=[&](BlockPos p) { return g.world.block(p.x,p.y,p.z); };
    const auto clicked=hit.pos;
    const int s=state(clicked),face=hit.face;
    if (face<0 || face>=6) return Fail;
    const auto& d=kSteps[face];
    const BlockPos adjacent{clicked.x+d[0],clicked.y+d[1],clicked.z+d[2]};
    const auto* me=g.entities.find(g.playerId);
    auto occupied=[&](const Box& area) {
        bool found=false;
        g.entities.each([&](const Entity& e) {
            int f=spawnFlags[e.type];
            if (found || e.removed || spectator(g,e,f) || (kind==Cart && !(f&IsCart))) return;
            if (!intersects(area,actualBox(g,e,f),kind==Boat?eps:0)) return;
            if (kind!=Boat || canPush(g,e,f,spawnStates)) found=true;
        });
        return found;
    };
#if MC >= 260400  // 무엇이 나오는지는 아이템이 아니라 entity_data 가 정한다 (TypedEntityData.getType)
    const auto vehicle=[&](int flag) {
        const auto* data=held.component("minecraft:entity_data");
        const int type=data?reg.id("minecraft:entity_type",data->string("id")):-1;
        return type>=0 && (spawnFlags[type]&flag)?type:-1;
    };
#endif
    switch (kind) {
    case Boat: {
        if (!me || eyeBlocked(g,*me,spawnFlags)) return Pass;
#if MC >= 260400
        const int type=vehicle(IsBoat);
        if (type<0) return Fail;
#else
        static const int type=reg.id("minecraft:entity_type","oak_boat");
#endif
        auto box=spawnBox(type,hit.location);
        return blocked(g,box) || occupied(box)?Fail:Swing;
    }
    case Cart:
        if (!reg.tagged("minecraft:block","rails",g.blocks[s].block)) return Fail;
#if MC >= 260400
        if (vehicle(IsCart)<0) return Fail;
#endif
        if (g.entities.context.newMinecarts) {
            static const int type=reg.id("minecraft:entity_type","minecart");
            int f=spawnStates[s];
            Double3 pos{clicked.x+.5,clicked.y+((f&Rail)?(f&Ascending)?.6:.1:.0625),clicked.z+.5};
            if ((f&Rail) && (f&(East|West))) {
                pos[0]+=(f&East)?.25:-.25;
                pos[2]+=(f&South)?.25:-.25;
            }
            if (occupied(spawnBox(type,pos))) return Fail;
        }
        break;
    case Crystal: {
        if (!(spawnStates[s]&CrystalBase) || !g.blocks[g.world.block(clicked.x,clicked.y+1,clicked.z)].is(BlockFacts::Air)) return Fail;
        double x=clicked.x,y=clicked.y+1.,z=clicked.z;
        if (occupied({{x,y,z},{x+1,y+2,z+1}})) return Fail;
        break;
    }
    case Stand: {
        if (!face) return Fail;
        auto p=replaceable(s,itemId(held),hit,sneak,true)?clicked:adjacent;
        static const int type=reg.id("minecraft:entity_type","armor_stand");
        auto box=spawnBox(type,{p.x+.5,double(p.y),p.z+.5});
        if (blocked(g,box,false) || occupied(box)) return Fail;
        break;
    }
    case Cushion: {
        double y=0;
        if (!me || !cushionHit(g,*me,hit,s,y)) return Fail;
        return cushionFits(g,clicked.x,y,clicked.z)?Swing:Fail;
    }
    case Frame: case Painting: {
        const auto& dim=g.world.dimension();
        if (kind==Frame?(adjacent.y<dim.minY || adjacent.y>=dim.minY+dim.height):face<2) return Fail;
        if (!adventure(held,clicked,false)) return Fail;
        auto fits=[&](int width,int height) {
            Double3 center{adjacent.x+.5-d[0]*.46875,adjacent.y+.5-d[1]*.46875,adjacent.z+.5-d[2]*.46875};
            if (!(width&1)) center[0]+=.5*d[2],center[2]-=.5*d[0];
            if (!(height&1)) center[1]+=.5;
            double w=kind==Frame?.75:width,h=kind==Frame?.75:height;
            auto box=hanging(center,face,w,h);
            if (blocked(g,box)) return false;
            for (int x=mth::floor(box.min[0]-.5*d[0]+eps);x<=mth::floor(box.max[0]-.5*d[0]-eps);++x)
                for (int y=mth::floor(box.min[1]-.5*d[1]+eps);y<=mth::floor(box.max[1]-.5*d[1]-eps);++y)
                    for (int z=mth::floor(box.min[2]-.5*d[2]+eps);z<=mth::floor(box.max[2]-.5*d[2]-eps);++z) {
                        int support=g.world.block(x,y,z);
                        if (!g.blocks[support].is(BlockFacts::Solid) && !(face>=2 && (spawnStates[support]&Support))) return false;
                    }
            bool conflict=false;
            g.entities.each([&](const Entity& e) {
                int f=spawnFlags[e.type];
                if (conflict || e.removed || !(f&(IsPainting|IsFrame))) return;
                if (e.spawnData!=face && !(kind==Painting && (f&IsPainting))) return;
                if (intersects(box,actualBox(g,e,f))) conflict=true;
            });
            return !conflict;
        };
        if (kind==Frame) {
            if (!fits(1,1)) return Consume;
        } else {
            static const std::string variants="minecraft:painting_variant";
            auto test=[&](const Nbt* def) {
                return def && fits(def->i32("width",1),def->i32("height",1));
            };
            // 후보 중 하나라도 들어가면 최대 넓이와 난수 선택은 서버에 맡긴다.
            auto* tag=reg.tag(variants,"placeable");
            if (!tag || std::none_of(tag->begin(),tag->end(),[&](int id){return test(reg.value(variants,id));})) return Consume;
            if (auto* variant=held.component("minecraft:painting/variant")) {
                if (variant->type==Nbt::String) variant=reg.value(variants,reg.id(variants,variant->text));
                if (!test(variant)) return Consume;
            }
        }
        break;
    }
    default: return Pass;
    }
    if (!creative) --held.count;
    return Swing;
}

}  // namespace mc
