#include "container_screen.h"
#include "item_tooltip.h"
#include "recipe_book.h"
#include "gen/packet_ids.h"
#include <algorithm>
#include <fstream>
#include <sstream>

namespace mc {
namespace containers {
Hooks& hooks(ScreenHost& host) {
    if (!host.containerHooks) host.containerHooks=std::make_shared<Hooks>();
    return *host.containerHooks;
}
void picture(ScreenHost& host,GuiGraphics& g,const std::string& kind,GuiRect box,float scale,float x,float y,float partial) {
    auto& render=hooks(host).picture;
    if (render) render(host,g,kind,box,scale,x,y,partial);
}
} // namespace containers

void containerPacket(ScreenHost& host,const Packet& p) {
    using namespace packets::play_in;
    auto& reg=host.game.registries;
    auto& ctx=itemTooltipContext(reg);
    ctx.gameMaster=host.game.permission>=2;  // NBT 경고는 즉시 건설 능력이 없어도 표시한다
    if (p.id==LOGIN || p.id==RESPAWN) {
        ctx.attackDamage=1; ctx.attackSpeed=4;
    } else if (p.id==CHANGE_DIFFICULTY) ctx.peaceful=Reader(p.body).u8()==0;
    else if (p.id==UPDATE_ATTRIBUTES) {
        Reader r(p.body);
        if (r.varint()==host.game.playerId) {
            Reader input(p.body);
            for (auto& attr:packet::UpdateAttributes::read(input,reg).attributes) {
                if (attr.name=="minecraft:attack_speed") ctx.attackSpeed=attr.base;
                if (attr.name=="minecraft:attack_damage") ctx.attackDamage=attr.base;
            }
        }
    }
    containers::menuPacket(host,p);
    recipeBook(host).handle(host,p);
}

namespace {
struct SlotLayout {
    GuiRect box;
    std::string icon;
    bool highlight=true, fake=false, collect=true, drag=true, any=true;
    int group=0, limit=99;
    std::vector<int> allowed;
};
using Layout=std::vector<SlotLayout>;
const Layout* layoutFor(const std::string& type) {
    static const auto layouts=[] {
        std::map<std::string,Layout> out;
        std::ifstream slots("data/container_slots.tsv"), rules("data/interaction_menus.tsv");
        if (!slots || !rules) throw std::runtime_error("컨테이너 표가 없습니다");
        std::string line,name,token;
        while (std::getline(slots,line)) {
            std::istringstream row(line);
            row>>name;
            auto& list=out[name];
            while (row>>token) {
                std::replace(token.begin(),token.end(),',',' ');
                std::istringstream spec(token);
                auto& p=list.emplace_back();
                p.box.w=p.box.h=16;
                if (!(spec>>p.box.x>>p.box.y>>p.icon>>p.highlight>>p.group>>p.fake)) throw ProtocolError("컨테이너 칸 좌표 오류");
                if (p.icon=="-") p.icon.clear();
            }
        }
        // 드래그 중에는 메뉴를 바꾸지 않고 표시용 한도와 배치 가능 여부만 본다.
        while (std::getline(rules,line)) {
            std::istringstream row(line);
            char op=0;
            row>>op;
            if (op=='M') row>>name;
            if (op!='S') continue;
            int index=0,playerSlot=0;
            row>>index>>playerSlot;
            auto& p=out.at(name).at(index);
            row>>p.limit>>p.collect>>p.drag>>token;
            p.any=token=="*";
            if (p.any || token=="-") continue;
            std::replace(token.begin(),token.end(),',',' ');
            std::istringstream ids(token);
            for (int id;ids>>id;) p.allowed.push_back(id);
            std::sort(p.allowed.begin(),p.allowed.end());
        }
        return out;
    }();
    auto it=layouts.find(type);
    return it==layouts.end() ? nullptr : &it->second;
}

bool sameTag(const Nbt& a,const Nbt& b) {
    if (a.type!=b.type || a.integer!=b.integer || a.real!=b.real || a.text!=b.text || a.numbers!=b.numbers ||
        a.fields.size()!=b.fields.size() || a.list.size()!=b.list.size()) return false;
    for (auto& [key,field]:a.fields) {
        const auto* v=b.find(key);
        if (!v || !sameTag(field,*v)) return false;
    }
    return std::equal(a.list.begin(),a.list.end(),b.list.begin(),sameTag);
}
bool sameItem(const ItemStack& a,const ItemStack& b) {
    return a.item==b.item && a.components.size()==b.components.size() &&
        std::equal(a.components.begin(),a.components.end(),b.components.begin(),[](auto& l,auto& r){
            return l.first==r.first && sameTag(l.second,r.second);
        });
}
int limit(const ItemStack& s) {
    auto* n=s.component("minecraft:max_stack_size");
    return n ? std::max(1,n->i32()) : 1;
}
int button(int b) { return b==1 ? 0 : b==3 ? 1 : b; }

class Container final : public Screen {
    Inventory& inv;
    containers::Menu menu;
    const Layout* slots;
    Layout mount;
    Component title, label=Component::translatable("container.inventory");
    std::unique_ptr<RecipePanel> panel;
    int id,hover=-1,last=-1,drag=-1,dragButton=0,bundle=-1,oldX=0,oldY=0;
    double wheelX=0,wheelY=0;
    bool player,skip=true,twice=false,closedByUser=false,shift=false;
    std::vector<int> targets;
    ItemStack lastQuick,preview;
    ItemContext context,fake;
    struct TooltipCache {
        ItemStack stack;
        const Resources* resources=nullptr;
        const Language* language=nullptr;
        std::vector<StyledText> lines;
        int epoch=-1;
        double damage=0,speed=0;
        float tickRate=0;
        bool advanced=false,peaceful=false,gameMaster=false;
    } tip;
    bool valid() const { return id==inv.containerId() && int(menu.slots.size())==inv.size() && !closedByUser; }
    bool creative() const { return containers::hooks(host).infinite.value_or(host.game.gameMode==1); }
    bool covered() const { return panel && panel->covered(); }
    int hit(double x,double y) const {
        if (covered()) return -1;
        x-=menu.left; y-=menu.top;
        for (int i=0;i<int(menu.slots.size());++i) {
            const auto& p=menu.slots[i];
            if (x>=p.x-1 && x<p.x+17 && y>=p.y-1 && y<p.y+17 && menu.active(i)) return i;
        }
        return -1;
    }
    bool outside(double x,double y) const {
        return (x<menu.left || y<menu.top || x>=menu.left+menu.w || y>=menu.top+menu.h) && (!panel || panel->outside(x,y));
    }
    void unselect(int index) {
        if (index>=0 && itemInfo(inv.slot(index).item).components.count("minecraft:bundle_contents")) inv.selectBundle(host.send,index,-1);
        if (index==hover) bundle=-1;
    }
    void close() {
        if (closedByUser) return;
        closedByUser=true;
        bool clear=hover>=0 && hover<inv.size() && itemInfo(inv.slot(hover).item).components.count("minecraft:bundle_contents");
        if (inv.containerId()==id) {
            inv.close(host.send);
            if (clear) {
                if (player) inv.selectBundle(host.send,hover,-1);
                else host.send(packets::play_out::BUNDLE_ITEM_SELECTED,Writer{}.varint(hover).varint(-1));
            }
        }
        if (host.open) host.open(nullptr);
    }
    void click(int i,int b,int action) {
        if (menu.beforeClick(i,b,action)) return;
        if (action==Inventory::QuickMove || action==Inventory::Swap) unselect(i);
        inv.click(host.send,i,b,action,creative()?1:host.game.gameMode==1?0:host.game.gameMode);
        if (panel) panel->slotClicked(i);
    }
    bool fits(int i,const ItemStack& cursor) const {
        auto& stack=inv.slot(i);
        return stack.empty() || (stack.count<=limit(cursor) && sameItem(stack,cursor));
    }
    bool accepts(int i,const ItemStack& s) const {
        auto& p=(*slots)[i];
        if (!p.drag || !fits(i,s)) return false;
        auto& name=inv.type();
        const auto& reg=host.game.registries;
        int key=reg.id("minecraft:item",s.item);
        if ((player && i>=5 && i<=8) || (!mount.empty() && i<2)) {
            const auto* gear=s.component("minecraft:equippable");
            if (!gear || gear->string("slot")!=(player ? wire::enumName("EquipmentSlot",9-i) : i ? "body" : "saddle")) return false;
            if (auto* targetsTag=gear->find("allowed_entities")) {
                const auto& type=player?"minecraft:player":name;
                int entity=reg.id("minecraft:entity_type",type);
                auto match=[&](const Nbt& v) {
                    return v.text==type || (!v.text.empty() && v.text.front()=='#' && reg.tagged("minecraft:entity_type",v.text.substr(1),entity));
                };
                return match(*targetsTag) || std::any_of(targetsTag->list.begin(),targetsTag->list.end(),match);
            }
            return true;
        }
        if (name=="minecraft:crafter_3x3" && i<9) return inv.data(i)!=1;
        if (name=="minecraft:cartography_table" && !i) return s.component("minecraft:map_id");
        if (name=="minecraft:grindstone" && i<2) {
            auto enchanted=[&](const char* field){ auto* n=s.component(field); return n && !n->fields.empty(); };
            return (s.component("minecraft:max_damage") && s.component("minecraft:damage") && !s.component("minecraft:unbreakable")) ||
                    enchanted("minecraft:enchantments") || enchanted("minecraft:stored_enchantments");
        }
        if (name=="minecraft:brewing_stand" && i==4) return s.component("minecraft:brewing_fuel");
        if (name=="minecraft:beacon" && i==0 && reg.tag("minecraft:item","beacon_payment_items"))
            return reg.tagged("minecraft:item","beacon_payment_items",key);
        if (panel && !player && name!="minecraft:crafting" && i==1) return s.component("minecraft:cooking_fuel") || s.item=="minecraft:bucket";
        return p.any || std::binary_search(p.allowed.begin(),p.allowed.end(),key);
    }
    int capacity(int i,const ItemStack& s) const {
        if (i==1 && panel && !player && inv.type()!="minecraft:crafting" && s.item=="minecraft:bucket") return 1;
        return std::min((*slots)[i].limit,limit(s));
    }
    void background(GuiGraphics& g,int x,int y,float partial) {
        host.transparentBackground(g);
        if (player) {
            g.blit("minecraft:textures/gui/container/inventory.png",menu.left,menu.top,menu.left+176,menu.top+166,0,176.f/256,0,166.f/256);
            containers::picture(host,g,"player",{menu.left+26,menu.top+8,49,70},30,float(oldX),float(oldY),partial);
        } else menu.background(g,x,y,partial);
    }
    void updateContext(float partial) {
        auto& game=host.game;
        context.level=game.world.dimension().type>=0;
        context.dimension=game.world.dimension().name;
        context.gameTime=game.clocks.gameTime;
        context.tickRateNormal=game.running();
        context.shiftDown=shift;
        if (game.environment) {
            context.sunAngle=game.environment->number("visual/sun_angle",partial);
            context.moonPhase=int(game.environment->number("visual/moon_phase",partial));
        }
        auto place=[](std::optional<ItemContext::Place>& out,const std::optional<GlobalPos>& p) {
            if (!p) { out.reset(); return; }
            if (!out) out.emplace();
            out->dimension=p->dimension;
            out->x=p->pos[0]; out->y=p->pos[1]; out->z=p->pos[2];
        };
        place(context.spawn,game.spawn);
        place(context.lastDeath,game.lastDeath);
        if (auto* entity=game.entities.find(game.playerId)) {
            context.owner=context.living=context.player=context.localPlayer=true;
            context.entityType="minecraft:player";
            context.x=entity->pos[0]; context.y=entity->pos[1]; context.z=entity->pos[2];
            context.yaw=entity->yRot;
            context.viewEntity=game.cameraEntity()==entity;
        }
    }
    void drawStack(GuiGraphics& g,const ItemStack& stack,int i,int x,int y,float partial,std::optional<std::string> count={}) {
        auto& ctx=i>=0 && (*slots)[i].fake ? fake : context;
        ctx.seed=i<0 ? 0 : x+y*menu.w;
        ctx.bundleSelected=i>=0 && i==hover ? bundle : -1;
        ctx.carried=i<0;
        ctx.selected=&stack==&inv.hand();
        ctx.cooldown=inv.cooldownPercent(stack);
        ctx.usingItem=host.play.usingItem() && &inv.hand(host.play.usedHand())==&stack;
        ctx.crossbowChargeDuration=ctx.usingItem?host.play.useChargeDuration():25;
        ctx.useTicksRemaining=host.play.useRemaining();
        ctx.useDuration=host.play.useDuration();
        auto& customize=containers::hooks(host).itemContext;
        if (customize) customize(ctx,stack,partial);
        g.item(stack,x,y,ctx);
        g.itemDecorations(stack,x,y,inv.cooldownPercent(stack,partial),std::move(count));
    }
    void highlight(GuiGraphics& g,bool front) const {
        if (hover<0 || !(*slots)[hover].highlight) return;
        auto& p=menu.slots[hover];
        g.sprite(front?"container/slot_highlight_front":"container/slot_highlight_back",p.x-4,p.y-4,24,24);
    }
    int drawSlots(GuiGraphics& g,float partial) {
        const auto& cursor=inv.carried();
        bool dragging=drag>=0 && !cursor.empty() && !targets.empty();
        int remaining=drag==2 ? limit(cursor) : cursor.count;
        if (dragging) {
            targets.erase(std::remove_if(targets.begin(),targets.end(),[&](int i){return !fits(i,cursor);}),targets.end());
            if (targets.empty()) dragging=false;
        }
        if (dragging && !sameItem(cursor,preview)) preview=cursor;
        for (int i=0;i<inv.size();++i) {
            if (!menu.active(i) || menu.slotOverlay(g,i)) continue;
            const auto& pos=menu.slots[i];
            const auto& item=inv.slot(i);
            if (dragging && std::find(targets.begin(),targets.end(),i)!=targets.end()) {
                if (targets.size()==1) continue;
                int extra=drag==2 ? limit(cursor) : drag==1 ? 1 : cursor.count/int(targets.size());
                int cap=capacity(i,cursor);
                preview.count=std::min(cap,extra+item.count);
                if (drag!=2) remaining-=preview.count-item.count;
                std::optional<std::string> count;
                if (extra+item.count>cap) count="§e"+std::to_string(cap);
                g.fill(pos.x,pos.y,pos.x+16,pos.y+16,0x80ffffff);
                drawStack(g,preview,i,pos.x,pos.y,partial,std::move(count));
            } else if (!item.empty()) drawStack(g,item,i,pos.x,pos.y,partial);
            else {
                const auto& icon=(*slots)[i].icon;
                if (!icon.empty()) g.sprite(icon,pos.x,pos.y,16,16);
            }
        }
        if (panel) panel->drawGhost(g,menu.slots,partial);
        return remaining;
    }
    void tooltip(GuiGraphics& g,int x,int y) {
        const auto& stack=inv.slot(hover);
        if (stack.empty()) return;
        bool image=hasBundleTooltip(stack);
        if (!image && !inv.carried().empty()) return;
        auto& reg=host.game.registries;
        bool advanced=containers::advanced(host);
        if (image || stack.component("minecraft:map_id")) {
            drawItemTooltip(g,stack,x,y,advanced,&reg,bundle);
            return;
        }
        // 서버가 상태 번호를 바꾸지 않고 칸을 덮을 수도 있어 내용까지 비교한다.
        const auto& ctx=itemTooltipContext(reg);
        if (tip.resources!=host.resources || tip.language!=&g.language || tip.epoch!=host.game.registryEpoch ||
            tip.advanced!=advanced || tip.damage!=ctx.attackDamage || tip.speed!=ctx.attackSpeed ||
            tip.tickRate!=ctx.tickRate || tip.peaceful!=ctx.peaceful || tip.gameMaster!=ctx.gameMaster || !sameItem(stack,tip.stack)) {
            tip.stack=stack; tip.resources=host.resources; tip.language=&g.language; tip.epoch=host.game.registryEpoch;
            tip.advanced=advanced; tip.damage=ctx.attackDamage; tip.speed=ctx.attackSpeed;
            tip.tickRate=ctx.tickRate; tip.peaceful=ctx.peaceful; tip.gameMaster=ctx.gameMaster;
            tip.lines.clear();
            for (const auto& line:itemTooltip(stack,advanced,&reg)) tip.lines.push_back(visualOrder(flatten(line,g.language)));
        }
        const auto* style=stack.component("minecraft:tooltip_style");
        g.deferTooltip(tip.lines,x,y,style?style->text:"",true);
    }

public:
    explicit Container(ScreenHost& owner) : Screen(owner), inv(owner.play.inventory), menu(owner), slots(layoutFor(inv.type())),
        id(inv.containerId()), player(id==0) {
        if (slots) for (auto& p:*slots) menu.slots.push_back(p.box);
        menu.init();
        if (!slots) {
            mount.resize(menu.slots.size());
            for (int i=0;i<int(mount.size());++i) {
                mount[i].group=i>=inv.size()-36;
                mount[i].icon=menu.icon(i);
                if (i<2) mount[i].limit=1;
            }
            slots=&mount;
        }
        if (int(slots->size())!=inv.size() || slots->size()!=menu.slots.size()) throw ProtocolError("메뉴 칸 수 불일치");
        if (player) {
            title=Component::translatable("container.crafting");
            menu.titleX=97; menu.showLabel=false;
        } else if (inv.title()) title=Component::fromNbt(inv.title());
        else if (!mount.empty()) {
            title=Component::translatable("entity.minecraft."+splitId(inv.type()).second);
            if (auto* entity=host.game.entities.find(containers::hooks(host).mountEntity))
                if (auto* name=entity->get<Nbt>(entityField("Entity.DATA_CUSTOM_NAME")); name && *name) title=Component::fromNbt(*name);
        }
        auto& type=inv.type();
        if (player || type=="minecraft:crafting" || type=="minecraft:furnace" || type=="minecraft:smoker" || type=="minecraft:blast_furnace")
            panel=std::make_unique<RecipePanel>(host);
        targets.reserve(menu.slots.size());
    }
    void layout(int w,int h) override {
        Screen::layout(w,h);
        if (panel) panel->layout(w,h);
        menu.left=panel?panel->left():(w-menu.w)/2;
        menu.top=(h-menu.h)/2;
        if (menu.controls) menu.controls->layout(w,h);
    }
    void tick() override {
        if (!valid()) return;
        if (host.game.health<=0) { close(); return; }
        if (player && creative() && host.open) { host.open(creativeScreen(host)); return; }
        if (panel) { panel->tick(); menu.left=panel->left(); }
        if (menu.controls) menu.controls->tick();
    }
    bool inGameUi() const override { return true; }
    Portal inPortal() const override { return Portal::Container; }
    bool showsActiveEffects() const override { return player && width-(panel?panel->left():menu.left)-menu.w-2>=32; }
    void draw(GuiGraphics& g,int x,int y,float partial) override {
        if (!valid()) return;
        if (panel) menu.left=panel->left();
        background(g,x,y,partial);
        g.nextStratum();
        if (player) containers::effects(host,g,menu.left+menu.w,menu.top,x,y);
        updateContext(partial);
        int remaining=inv.carried().count;
        if (covered()) background(g,x,y,partial);
        else {
            if (menu.controls) menu.controls->draw(g,x,y,partial);
            if (panel) panel->drawButton(g,x,y);
            int tx=menu.left+menu.titleX;
            if (menu.showTitle) {
                if (menu.titleX<0) tx=menu.left+(menu.w-g.font.width(visualOrder(flatten(title,g.language))))/2;
                g.text(title,tx,menu.top+menu.titleY,0xff404040,false);
            }
            if (menu.showLabel) g.text(label,menu.left+menu.labelX,menu.top+menu.labelY,0xff404040,false);
            menu.labels(g,title);
            g.push();
            g.translate(float(menu.left),float(menu.top));
            int previous=hover;
            hover=hit(x,y);
            if (previous!=hover) bundle=-1;
            highlight(g,false);
            remaining=drawSlots(g,partial);
            highlight(g,true);
            if (previous!=hover) unselect(previous);
            g.pop();
            menu.foreground(g,x,y,partial);
        }
        if (panel) {
            g.nextStratum();
            panel->draw(g,x,y,partial);
            g.nextStratum();
        }
        if (!inv.carried().empty()) {
            g.nextStratum();
            if (drag>=0 && targets.size()>1) {
                preview.count=remaining;
                if (remaining>0) drawStack(g,preview,-1,x-8,y-8,partial);
            } else drawStack(g,inv.carried(),-1,x-8,y-8,partial);
        }
        if (hover>=0 && !covered()) tooltip(g,x,y);
        menu.tooltip(g,x,y);
        if (panel) panel->tooltip(g,x,y,hover);
        oldX=x; oldY=y;
    }
    void moved(double x,double y) override {
        if (menu.controls) menu.controls->moved(x,y);
    }
    const Component* screenTitle() const override { return &title; }
    const ItemStack* slotItem(int i) const override { return valid() && i>=0 && i<inv.size() ? &inv.slot(i) : nullptr; }
    bool slot(int i,int b,bool quick) override {
        if (!slotItem(i) || drag>=0 || (b!=1 && b!=3)) return false;
        const MousePress e{double(menu.left+menu.slots[i].x+8),double(menu.top+menu.slots[i].y+8),b,{quick?1:0},false};
        if (hit(e.x,e.y)!=i || !pressed(e)) return false;
        return released(e),true;
    }
    bool pressed(const MousePress& e) override {
        if (!valid()) return false;
        shift=e.mods.shift();
        if (panel && (panel->pressed(e) || covered())) {
            menu.left=panel->left();
            skip=true;
            return true;
        }
        if (menu.controls && menu.controls->pressed(e)) return true;
        const int i=hit(e.x,e.y);
        twice=last==i && e.twice; last=i; skip=false;
        const containers::Bindings keys{host.options.keys,-e.button};
        bool clone=keys.pick() && creative();
        if (e.button!=1 && e.button!=3 && !clone) {
            if (hover>=0 && inv.carried().empty()) keys.swap([&](int slot){ click(hover,slot,Inventory::Swap); });
            return true;
        }
        int target=outside(e.x,e.y) ? -999 : i;
        if (target!=-1 && drag<0) {
            if (inv.carried().empty()) {
                auto action=clone ? Inventory::Clone : target==-999 ? Inventory::Throw : shift ? Inventory::QuickMove : Inventory::Pickup;
                if (action==Inventory::QuickMove) lastQuick=inv.slot(i);
                click(target,button(e.button),action);
                skip=true;
            } else {
                dragButton=e.button;
                drag=std::min(2,button(e.button));
                targets.clear();
            }
        }
        return true;
    }
    bool dragged(const MousePress& e,double dx,double dy) override {
        if (!valid()) return false;
        if (panel && panel->dragged(e,dx,dy)) return true;
        if (menu.controls && menu.controls->dragged(e,dx,dy)) return true;
        int i=hit(e.x,e.y);
        auto& cursor=inv.carried();
        if (i>=0 && drag>=0 && !cursor.empty() && (drag==2 || int(targets.size())<cursor.count) &&
            std::find(targets.begin(),targets.end(),i)==targets.end() && accepts(i,cursor)) targets.push_back(i);
        return i>=0 || !cursor.empty();
    }
    bool released(const MousePress& e) override {
        if (!valid()) return false;
        shift=e.mods.shift();
        int i=hit(e.x,e.y), b=button(e.button);
        if (twice && i>=0 && b==0 && (*slots)[i].collect) {
            if (!shift) click(i,b,Inventory::PickupAll);
            else if (!lastQuick.empty()) {
                for (int j=0;j<inv.size();++j)
                    if ((*slots)[i].group==(*slots)[j].group && !inv.slot(j).empty() && fits(j,lastQuick))
                        click(j,b,Inventory::QuickMove);
            }
            twice=false;
        } else if (drag>=0 && dragButton!=e.button) {
            drag=-1; targets.clear(); skip=true;
            return true;
        } else if (skip) {
            skip=false;
            if (menu.controls) menu.controls->released(e);
            return true;
        } else if (drag>=0 && !targets.empty()) {
            click(-999,4*drag,Inventory::QuickCraft);
            for (int j:targets) click(j,4*drag+1,Inventory::QuickCraft);
            click(-999,4*drag+2,Inventory::QuickCraft);
        } else if (!inv.carried().empty()) {
            int target=outside(e.x,e.y) ? -999 : i;
            auto action=containers::Bindings{host.options.keys,-e.button}.pick() ? Inventory::Clone : shift && target!=-999 ? Inventory::QuickMove : Inventory::Pickup;
            if (action==Inventory::QuickMove) lastQuick=i>=0?inv.slot(i):ItemStack{};
            click(target,b,action);
        }
        drag=-1; targets.clear();
        return menu.controls && menu.controls->released(e);
    }
    bool scrolled(double x,double y,double dx,double dy) override {
        if (!valid()) return false;
        if (menu.controls && menu.controls->scrolled(x,y,dx,dy)) return true;
        if (hover<0 || !itemInfo(inv.slot(hover).item).components.count("minecraft:bundle_contents")) return false;
        int n=bundleShown(inv.slot(hover));
        if (n<=0) return false;
        auto accumulate=[](double& sum,double delta) {
            if (sum*delta<=0) sum=0;
            sum+=delta;
            int ticks=int(sum); sum-=ticks;
            return ticks;
        };
        int sx=accumulate(wheelX,dx),sy=accumulate(wheelY,dy);
        int wheel=sy ? sy : -sx;
        if (wheel) {
            int next=(std::max(-1,bundle-(wheel>0 ? 1 : -1))+n)%n;
            if (next!=bundle) inv.selectBundle(host.send,hover,bundle=next);
        }
        return true;
    }
    bool key(const KeyPress& e) override {
        if (!valid()) return false;
        shift=e.mods.shift();
        if (panel && panel->key(e)) { menu.left=panel->left(); return true; }
        if (menu.controls && menu.controls->key(e)) return true;
        const containers::Bindings keys{host.options.keys,e.key};
        if (e.key==41 || e.code==27 || keys.inventory()) { close(); return true; }
        if (hover<0 || covered()) return false;
        if (inv.carried().empty()) keys.swap([&](int slot){ click(hover,slot,Inventory::Swap); });
        if (!inv.slot(hover).empty()) {
            if (keys.pick()) click(hover,0,Inventory::Clone);
            else if (keys.drop()) click(hover,e.mods.control()?1:0,Inventory::Throw);
        }
        return false;
    }
    bool keyUp(const KeyPress& e) override {
        shift=e.mods.shift();
        return (panel && panel->keyUp(e)) || (menu.controls && menu.controls->keyUp(e));
    }
    bool typed(std::uint32_t cp) override { return (panel && panel->typed(cp)) || (menu.controls && menu.controls->typed(cp)); }
    void preedit(const std::optional<Preedit>& ime) override {
        if (panel) panel->preedit(ime);
        if (menu.controls) menu.controls->preedit(ime);
    }
    std::optional<GuiRect> textArea() const override {
        if (panel) return panel->textArea();
        return menu.controls ? menu.controls->textArea() : std::nullopt;
    }
    void closed() override {
        if (menu.controls) menu.controls->closed();
        if (panel) panel->closed();
    }
};
} // namespace

std::unique_ptr<Screen> containerScreen(ScreenHost& host) {
    if (!host.play.inventory.containerId() && containers::hooks(host).infinite.value_or(host.game.gameMode==1))
        return creativeScreen(host);
    return std::make_unique<Container>(host);
}
} // namespace mc
