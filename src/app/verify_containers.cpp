// dev/tools/oracle.sh Containers build/containers
#include "../container_screen.h"
#include "../item_tooltip.h"
#include <iostream>
#include <fstream>
#include "../gen/packet_ids.h"
#include "../recipe_book.h"
#include <algorithm>
#include <sstream>

namespace mc { int guiPipelineOrder(std::string_view name); }

namespace container_checks {
using namespace mc;
using Row = std::vector<std::string>;
using Path = std::filesystem::path;
using Rows = std::vector<Row>;

Row fields(const std::string& line, char delimiter = '\t') {
    std::istringstream s(line);
    Row row;
    for (std::string field; std::getline(s,field,delimiter);) row.push_back(std::move(field));
    return row;
}
std::string hex(const Bytes& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string s;
    s.reserve(bytes.size()*2);
    for (auto c : bytes) { s += digits[c >> 4]; s += digits[c & 15]; }
    return s;
}
Packet decode(const std::string& line) {
    if (line.size()%2) throw std::runtime_error("패킷 바이트 길이");
    Bytes bytes;
    for (std::size_t i=0; i<line.size(); i+=2) bytes.push_back(std::uint8_t(std::stoi(line.substr(i,2),nullptr,16)));
    Reader in(bytes);
    int id = in.varint();
    auto n = in.remaining();
    const auto* first = in.take(n);
    return {id,Bytes(first,first+n)};
}

struct Count {
    int ok=0, n=0;
    void add(bool pass, int length=1) { n+=length; if (pass) ok+=length; }
    void report(const char* label) const { std::cout << label << " " << ok << "/" << n << "\n"; }
};
struct Assets {
    Resources resources;
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string,int> keys;

    explicit Assets(std::vector<std::shared_ptr<Pack>> stack)
        : resources(std::move(stack)), atlas(resources,"minecraft:gui"), fonts(resources,"dev/natives/freetype.dll"), font(fonts) {
        renderer.textureSortKey = [this](const std::string& id) {
            auto it = keys.find(id.empty() ? "-" : id);
            if (it == keys.end()) throw std::runtime_error("정렬 키가 없는 텍스처 "+id);
            return it->second;
        };
    }
};

struct Checks {
    Count frames, elements, draws, bytes, events, emitted, creativeEvents, creativePackets, recipePackets, recipeChecks, stoneInputs;
    Game game{"data",nullptr};
    Interaction play{game};
    Options options;
    ScreenHost host{game,play,options};
    std::unique_ptr<Assets> a;
    Row sent;
    struct Sound { std::string id; float volume, pitch; };
    std::vector<Sound> sounds;
    Count audio;
    std::int64_t millis=1000;
    int errors=0;
    std::string label;

    Checks() {
        host.send = [this](int id, const Writer& body) {
            Writer w;
            w.varint(id).raw(body.data.data(),body.data.size());
            sent.push_back(hex(w.data));
        };
        host.open = [](std::unique_ptr<Screen>){};
        host.sound = [this](const std::string& id,float volume,float pitch){ sounds.push_back({id,volume,pitch}); };
        host.millis = [this]{return millis;};
        containers::hooks(host).picture=[](ScreenHost&,GuiGraphics& g,const std::string&,GuiRect r,float scale,float,float,float) {
            g.picture(r,scale,[](Features&,const Mat4&){});
        };
    }
    void fail(const std::string& detail) {
        if (++errors <= 18) std::cerr << label << " " << detail << '\n';
    }
    void open(const std::string& menu) {
        play.inventory.handle({packets::play_in::LOGIN,{}});
        if (menu=="player") return;
        if (menu.rfind("mount_",0)==0) {
            const auto name=menu.substr(6);
            int columns=name=="donkey" ? 5 : name=="llama" ? 3 : 0;
            play.inventory.openMount(1,columns,game.registries.id("minecraft:entity_type",name));
            return;
        }
        Writer w;
        w.varint(1).varint(game.registries.id("minecraft:menu",menu));
        auto stringTag = [&](std::string_view s){w.u16(int(s.size())).raw(s.data(),s.size());};
        w.u8(Nbt::Compound).u8(Nbt::String);
        stringTag("translate");
        stringTag("container.chest");
        w.u8(Nbt::End);
        play.inventory.handle({packets::play_in::OPEN_SCREEN,std::move(w.data)});
    }
    void comparePackets(const Row& expected, Count& out) {
        for (std::size_t i=0; i<std::max(expected.size(),sent.size()); ++i) {
            auto want = i < expected.size() ? expected[i] : "-";
            auto got = i < sent.size() ? sent[i] : "-";
            out.add(want == got);
            if (want != got) fail("패킷 "+want+" / "+got);
        }
        sent.clear();
    }
    static GuiRect box(const Row& row) {
        return {std::stoi(row[4]),std::stoi(row[5]),std::stoi(row[6]),std::stoi(row[7])};
    }
    void compare(const GuiGraphics& g, const Rows& ee, const Rows& dd) {
        int before = errors;
        auto list = g.elements();
        if (list.size() != ee.size()) fail("요소 수 "+std::to_string(ee.size())+" / "+std::to_string(list.size()));
        for (std::size_t i=0; i<std::max(list.size(),ee.size()); ++i) {
            bool pass = false;
            if (i < list.size() && i < ee.size()) {
                const auto& e = list[i];
                const auto& r = ee[i];
                pass = e.stratum==std::stoi(r[1]) && e.layer==std::stoi(r[2]) && e.kind==r[3] && e.bounds==box(r);
                if (!pass) fail("요소 "+std::to_string(i)+" "+r[1]+":"+r[2]+" "+r[3]+" "+r[4]+","+r[5]+" / "+
                    std::to_string(e.stratum)+":"+std::to_string(e.layer)+" "+e.kind+" "+std::to_string(e.bounds.x)+","+std::to_string(e.bounds.y));
            }
            elements.add(pass);
        }
        const auto frame = a->renderer.prepare(g);
        if (frame.draws.size()!=dd.size()) fail("그리기 수 "+std::to_string(dd.size())+" / "+std::to_string(frame.draws.size()));
        for (std::size_t i=0; i<std::max(frame.draws.size(),dd.size()); ++i) {
            if (i>=dd.size() || i>=frame.draws.size()) {
                draws.add(false);
                bytes.add(false,int(i<dd.size() ? dd[i][8].size()/2 : frame.draws[i].vertices.size()));
                continue;
            }
            const auto& d = frame.draws[i];
            const auto& r = dd[i];
            auto tex = d.texture.empty() ? "-" : d.texture;
            bool pass = (int(i)>=frame.firstAfterBlur) == (r[1]=="1") && d.pipeline==r[2] && tex==r[3] &&
                        d.scissor.value_or(GuiRect{})==box(r) && r[9]==(d.lightmap ? "UI Lightmap" : "-");
            if (!pass) fail("그리기 "+std::to_string(i)+" "+r[2]+" "+r[3]+" / "+d.pipeline+" "+tex);
            auto data = hex(d.vertices);
            bool same = data==r[8];
            bytes.add(same,int(std::max(data.size(),r[8].size())/2));
            if (!same) {
                const auto at = std::size_t(std::mismatch(data.begin(),data.end(),r[8].begin(),r[8].end()).first-data.begin())/2;
                fail("정점 "+tex+" #"+std::to_string(i)+"+"+std::to_string(at)+" "+r[8].substr(at*2,40)+" / "+data.substr(at*2,40));
            }
            draws.add(pass && same);
        }
        frames.add(before==errors);
    }
    void clicks(const Path& path, bool creative=false, bool remap=false) {
        std::ifstream file(path);
        if (!file) throw std::runtime_error(path.u8string()+" 없음");
        if (remap) {
            auto& keys=options.keys;
            keys.bind(keys.find("key.hotbar.1"),-4);
            keys.bind(keys.find("key.swapOffhand"),-5);
            keys.bind(keys.find("key.drop"),21);
            keys.bind(keys.find("key.inventory"),12);
        }
        game.gameMode = creative ? 1 : 0;
        if (creative) play.inventory.handle({packets::play_in::LOGIN,{}});
        else {
            open("generic_9x3");
            play.inventory.slot(0) = newItemStack("minecraft:stone",16);
            play.inventory.slot(1) = newItemStack("minecraft:stone",3);
            play.inventory.slot(5) = itemFromNbt(parseSnbt(
                "{id:'minecraft:bundle',components:{'minecraft:bundle_contents':[{id:'minecraft:apple',count:3},{id:'minecraft:stone',count:2}]}}"));
        }
        auto& input=creative?creativeEvents:events;
        auto& output=creative?creativePackets:emitted;
        auto screen = containerScreen(host);
        screen->layout(400,300);
        int px=0, py=0;
        std::set<std::string> kinds;
        for (std::string line; std::getline(file,line);) {
            auto r = fields(line);
            if (r.size()!=8) throw std::runtime_error("잘못된 클릭 입력 "+line);
            kinds.insert(r[0]);
            int x=std::stoi(r[1]), y=std::stoi(r[2]);
            MousePress event{double(x),double(y),std::stoi(r[3]),{std::stoi(r[4])},r[5]=="1" || r[5]=="true"};
            label = path.filename().u8string()+" "+std::to_string(input.n+1)+" "+r[0]+"("+r[1]+","+r[2]+")";
            GuiGraphics g(400,300,1,a->atlas,a->fonts,a->font,a->language);
            g.resolveItem = [](const ItemStack&,const ItemContext&,ItemRender&){};
            g.nextStratum();
            screen->draw(g,x,y,.25f);
            g.extractDeferredElements();
            if (r[0]=="P") screen->pressed(event);
            else if (r[0]=="R") screen->released(event);
            else if (r[0]=="D") screen->dragged(event,x-px,y-py);
            else if (r[0]=="K") {
                // 같은 바닐라 패킷이 키를 옮긴 뒤에도 나가야 한다.
                if (remap && (event.button==30 || event.button==9)) {
                    event.button=event.button==30 ? 4 : 5;
                    screen->pressed(event);
                    screen->released(event);
                } else if (remap && event.button==20) screen->key({21,'r',event.mods});
                else if (remap && event.button==8) screen->key({12,'i',event.mods});
                else screen->key({event.button,std::stoi(r[6]),event.mods});
            }
            else if (r[0]=="W") screen->scrolled(x,y,event.button/4.,std::stoi(r[6])/4.);
            else throw std::runtime_error("알 수 없는 입력 "+line);
            Row expected = r[7]=="-" ? Row{} : fields(r[7],',');
            input.add(sent==expected);
            comparePackets(expected,output);
            px=x; py=y;
            millis+=50;
        }
        if (!kinds.count("P") || !kinds.count("R") || !kinds.count("K") ||
            (!creative && (!kinds.count("D") || !kinds.count("W"))) || !output.n)
            throw std::runtime_error("클릭 검사 누락");
        if (remap) options.keys.reset();
        game.gameMode=0;
    }
    void stone(const Path& path) {
        std::ifstream file(path);
        std::string line;
        if (!std::getline(file,line)) throw std::runtime_error("stone.tsv 없음");
        auto packet=decode(line);
        auto& book=recipeBook(host);
        book.handle(host,packet);
        play.inventory.handle(packet);
        std::map<std::string,Row> expected;
        while (std::getline(file,line)) {
            auto row=fields(line);
            if (row.size()<2 || !expected.emplace(row[0],Row(row.begin()+1,row.end())).second)
                throw std::runtime_error("돌 절단기 정답 행 오류");
        }
        if (packet.id!=packets::play_in::UPDATE_RECIPES || expected.empty()) throw std::runtime_error("돌 절단기 검사 누락");
        label="돌 절단기";
        for (int i=1; i<game.registries.size("minecraft:item"); ++i) {
            auto& name=game.registries.name("minecraft:item",i);
            Row actual;
            for (auto& item : book.stonecutter(newItemStack(name))) actual.push_back(item.item+"/"+std::to_string(item.count));
            bool same=actual==expected[name];
            stoneInputs.add(same);
            if (!same) fail(name+" 결과 차이");
            expected.erase(name);
        }
        if (!expected.empty()) fail("모르는 입력 아이템");
    }

    void recipes(const Path& path) {
        std::ifstream file(path);
        Row lines;
        for (std::string line; std::getline(file,line);) lines.push_back(line);
        if (lines.size()!=9) throw std::runtime_error("recipes.tsv 누락");
        label = "조합법";
        auto& inv = play.inventory;
        inv.handle({packets::play_in::LOGIN,{}});
        auto& book = recipeBook(host);
        book.reset();
        book.handle(host,decode(lines[0]));
        book.handle(host,decode(lines[1]));
        RecipePanel panel(host);
        panel.layout(500,300);
        sounds.clear();
        auto check = [&](bool ok, const char* why) { recipeChecks.add(ok); if (!ok) fail(why); };
        check(book.size()==1 && !book.isOpen(0) && !book.filtering(0),"초기 상태");
        panel.pressed({267,129,1});
        comparePackets({lines[2],lines[3]},recipePackets);
        check(book.isOpen(0) && panel.left()==239,"패널 열기");
        panel.pressed({110,105,1,{1}});
        comparePackets({lines[4]},recipePackets);
        book.handle(host,decode(lines[5]));
        GuiGraphics g(500,300,1,a->atlas,a->fonts,a->font,a->language);
        Row icons;
        g.resolveItem = [&](const ItemStack& s,const ItemContext&,ItemRender&){icons.push_back(s.item);};
        panel.drawGhost(g,{{154,28,16,16},{98,18,16,16}});
        check(icons==Row{"minecraft:oak_planks","minecraft:oak_log"} && g.elements().size()==6,"미리보기");
        panel.pressed({110,105,1});
        check(sent.empty(),"재료 부족 중복 요청");
        panel.pressed({205,83,1});
        comparePackets({lines[6]},recipePackets);
        panel.pressed({110,105,1});
        check(book.filtering(0) && sent.empty(),"제작 가능 필터");
        inv.item(2) = newItemStack("minecraft:oak_log");
        panel.tick();
        panel.key({23,'t'});
        panel.keyUp({23,'t'});
        for (char c : std::string("minecraft:oak_pla")) panel.typed(c);
        panel.pressed({110,105,1});
        comparePackets({lines[7]},recipePackets);
        book.handle(host,decode(lines[8]));
        panel.pressed({110,105,1});
        check(book.size()==0 && sent.empty(),"삭제");
        {   // 닫혔지만 아직 지워지지 않은 책 (ScreenStack::leaving) 은 새 조합법에 "봤다"고 답하지 않는다
            const Packet open{packets::play_in::RECIPE_BOOK_SETTINGS,{1,0,0,0,0,0,0,0}};
            auto fresh = decode(lines[1]);
            fresh.body[fresh.body.size()-2] = 2;  // 새것 표시
            const auto seen = [&] {
                Writer id;
                id.varint(packets::play_out::RECIPE_BOOK_SEEN_RECIPE);
                const std::string head = hex(id.data);
                const auto n = std::count_if(sent.begin(),sent.end(),[&](const std::string& p){return p.compare(0,head.size(),head)==0;});
                sent.clear();
                return int(n);
            };
            auto late = std::make_unique<RecipePanel>(host);
            book.handle(host,open), book.handle(host,fresh);
            check(seen()==0,"뜨기 전의 새 조합법");
            late->layout(500,300);
            check(seen()==1,"뜬 책은 새 조합법을 봤다고 한다");
            book.handle(host,fresh);
            check(seen()==1,"떠 있는 동안 온 새 조합법");
            late->closed();
            book.handle(host,fresh);
            check(seen()==0,"닫힌 책은 답하지 않는다");
            late->layout(500,300);
            check(seen()==1,"다시 뜨면 한 번");
            late->closed();
            RecipePanel next(host);
            next.layout(500,300);
            seen();
            late.reset();
            book.handle(host,fresh);
            check(seen()==1,"앞의 책이 지워져도 지금 책이 답한다");
        }
        std::ifstream soundFile(path.parent_path()/"sounds.tsv");
        if (!soundFile) throw std::runtime_error("sounds.tsv 없음");
        for (std::string line; std::getline(soundFile,line);) {
            auto r=fields(line);
            bool ok=false;
            if (audio.n<int(sounds.size())) {
                const auto& got=sounds[audio.n];
                ok=got.id==r.at(0) && got.volume==std::stof(r.at(1)) && got.pitch==std::stof(r.at(2));
                if (!ok) fail("소리 "+line+" / "+got.id+" "+std::to_string(got.volume)+" "+std::to_string(got.pitch));
            } else fail("빠진 소리 "+line);
            audio.add(ok);
        }
        if (!audio.n) throw std::runtime_error("소리 검사 누락");
        while (audio.n<int(sounds.size())) { fail("추가 소리 "+sounds[audio.n].id); audio.add(false); }
        sent.clear();
    }

    int run(const Path& dir) {
        std::ifstream file(dir/"gui.tsv"), packs("dev/packs.txt");
        if (!file) throw std::runtime_error("gui.tsv 없음");
        std::vector<Path> paths;
        for (std::string l; std::getline(packs,l);) paths.push_back(std::filesystem::u8path(fields(l).at(1)));
        auto vanilla = Pack::open(paths.at(0));
        auto index = Pack::open("build/fonts/assets");
        index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
        Row frame;
        Rows ee, dd;
        std::string lang;
        int pack=-1, keys=0;
        std::map<std::tuple<int,std::string,std::string>,unsigned> coverage;
        for (std::string line; std::getline(file,line);) {
            auto r = fields(line);
            if (r.empty()) throw std::runtime_error("빈 GUI 행");
            if (r[0]=="K") {
                if (guiPipelineOrder(r.at(1)) != std::stoi(r.at(2))) fail("파이프라인 순서 "+r[1]);
                ++keys;
            } else if (r[0]=="P" && frame.empty()) {
                if (++pack!=std::stoi(r.at(1))) throw std::runtime_error("팩 누락");
                std::vector<std::shared_ptr<Pack>> stack{vanilla,index};
                if (pack) stack.push_back(Pack::open(paths.at(pack)));
                a.reset();
                a = std::make_unique<Assets>(std::move(stack));
                host.resources = &a->resources;
                host.font = &a->font;
                host.language = &a->language;
                lang.clear();
            } else if (!a) throw std::runtime_error("팩 지정 누락");
            else if (r[0]=="L" && frame.empty()) {
                lang = r.at(1);
                a->language = Language::load(a->resources,lang);
            } else if (r[0]=="T") a->keys[r.at(1)] = std::stoi(r.at(2));
            else if (r[0]=="F" && frame.empty() && !lang.empty()) frame = r;
            else if (r[0]=="E" && r.size()==8) ee.push_back(std::move(r));
            else if (r[0]=="D" && r.size()==10) dd.push_back(std::move(r));
            else if (r[0]=="Z" && !ee.empty() && !dd.empty()) {
                const auto& name=frame.at(1);
                int scale=std::stoi(frame.at(4));
                if (scale<1 || scale>4) throw std::runtime_error("GUI 배율 오류");
                coverage[{pack,lang,name}] |= 1u<<(scale-1);
                label=std::to_string(pack)+" "+lang+" "+name+" x"+frame[4];
                GuiGraphics g(std::stoi(frame[2]),std::stoi(frame[3]),scale,a->atlas,a->fonts,a->font,a->language);
                bool tip=name.rfind("tip_",0)==0, split=name=="split";
                g.resolveItem = [](const ItemStack&,const ItemContext&,ItemRender&){};
                bool ghost=name=="ghost", creative=name=="creative";
                game.gameMode=creative ? 1 : 0;
                open(tip || split ? "generic_9x3" : creative || ghost ? "player" : name);
                auto& recipesState=recipeBook(host);
                if (ghost) {
                    recipesState.handle(host,decode(frame.at(7)));
                    recipesState.handle(host,decode(frame.at(8)));
                }
                if (name=="furnace" || name=="smoker" || name=="blast_furnace") {
                    int i=0;
                    for (int n:{111,200,35,101}) {
                        Writer w;
                        w.varint(1).u16(i++).u16(n);
                        play.inventory.handle({packets::play_in::CONTAINER_SET_DATA,std::move(w.data)});
                    }
                }
                containers::hooks(host).advanced=name=="tip_sword";
                if (tip) play.inventory.slot(0)=itemFromNbt(parseSnbt(frame.at(7)));
                auto screen=containerScreen(host);
                screen->layout(g.width(),g.height());
                if (ghost) recipesState.handle(host,decode(frame.at(9)));
                if (split) {
                    play.inventory.carried()=newItemStack("minecraft:stone",17);
                    play.inventory.slot(0)=newItemStack("minecraft:stone",61);
                    MousePress e{std::stod(frame.at(5))-18,std::stod(frame.at(6)),1};
                    screen->pressed(e);
                    screen->dragged(e,0,0);
                    e.x+=18;
                    screen->dragged(e,18,0);
                    if (!sent.empty()) fail("분배 미리보기 중 패킷을 보냄");
                }
                g.nextStratum();
                screen->draw(g,std::stoi(frame.at(5)),std::stoi(frame.at(6)),.25f);
                g.extractDeferredElements();
                compare(g,ee,dd);
                if (ghost) { screen.reset(); recipesState.reset(); }
                a->keys.clear(); frame.clear(); ee.clear(); dd.clear();
            } else throw std::runtime_error("잘못된 GUI 행 "+r[0]);
        }
        if (pack!=2 || keys!=(MC >= 260400 ? 13 : 14) || frames.n!=3*2*4*(MC >= 260400 ? 37 : 36) || !frame.empty() || !dd.empty() || !ee.empty())
            throw std::runtime_error("GUI 검사 누락 또는 중복");
        for (int p=0; p<3; ++p) for (auto code : {"en_us","ko_kr"})
            for (auto menu : {"generic_9x1","generic_9x2","generic_9x3","generic_9x4","generic_9x5","generic_9x6","generic_3x3","hopper","shulker_box",
                              "grindstone","brewing_stand","cartography_table","crafter_3x3","tip_sword","tip_potion","tip_empty","tip_bundle","split",
                              "stonecutter","crafting","furnace","blast_furnace","smoker","merchant","anvil","beacon",
                              "loom","enchantment","smithing","player","creative","ghost",
                              "mount_horse","mount_donkey","mount_llama","mount_nautilus"})
                if (coverage[{p,code,menu}]!=15) throw std::runtime_error(std::string("GUI 검사 누락 ")+code+" "+menu);
#if MC >= 260400
        for (int p=0; p<3; ++p) for (auto code : {"en_us","ko_kr"}) if (coverage[{p,code,"jukebox"}]!=15) throw std::runtime_error("GUI 검사 누락 jukebox");
#endif
        clicks(dir/"clicks.tsv");
        clicks(dir/"clicks.tsv",false,true);
        clicks(dir/"clicks_creative.tsv",true);
        recipes(dir/"recipes.tsv");
        stone(dir/"stone.tsv");
        frames.report("container frames"); elements.report("elements"); draws.report("draws"); bytes.report("bytes in identical buffers");
        events.report("input events"); emitted.report("output packets");
        creativeEvents.report("creative events"); creativePackets.report("creative packets");
        recipePackets.report("recipe packets"); recipeChecks.report("recipe checks"); stoneInputs.report("stonecutter inputs");
        audio.report("recipe sounds");
        label="권한과 툴팁";
        containers::hooks(host).advanced=false;
        for (bool enabled:{true,false}) {
            options.advancedItemTooltips=enabled;
            if (containers::advanced(host)!=enabled) fail("고급 툴팁 전환");
        }
        auto command=newItemStack("minecraft:command_block");
        command.components["minecraft:block_entity_data"]=parseSnbt("{id:\"minecraft:command_block\"}");
        command.components["minecraft:tooltip_display"]=parseSnbt("{hide_tooltip:1b}");
        for (int level:{1,2,0}) {
            game.permission=level;
            Writer w;
            w.i32(game.playerId).u8(24+level);
            containerPacket(host,{packets::play_in::ENTITY_EVENT,std::move(w.data)});
            if (itemTooltip(command,false,&game.registries).size()!=(level>=2?3u:0u)) fail("관리자 경고");
            for (bool tab:{false,true}) for (bool build:{false,true}) {
                options.operatorItemsTab=tab;
                containers::hooks(host).infinite=build;
                if (containers::operatorTab(host)!=(tab && build && level>=2)) fail("운영자 탭");
            }
        }
        return errors ? 1 : 0;
    }
};
} // namespace container_checks

int verifyContainerGui(const std::filesystem::path& dir) {
    return std::make_unique<container_checks::Checks>()->run(dir);
}

namespace container_checks {

std::string describe(const StyledText& value) {
    std::ostringstream s;
    for (auto& run : value) {
        auto& st=run.style;
        s << '[' << std::hex << st.color.value_or(0xffffffff) << std::dec;
        if (st.bold) s << " b=" << *st.bold;
        if (st.italic) s << " i=" << *st.italic;
        if (st.underlined) s << " u=" << *st.underlined;
        if (st.strikethrough) s << " s=" << *st.strikethrough;
        if (st.obfuscated) s << " o=" << *st.obfuscated;
        if (st.hoverEvent) s << " hover=" << snbt(*st.hoverEvent);
        s << ']';
        for (auto c : run.text) {
            if (c < 128) s << char(c);
            else if (c < 2048) s << char(192|(c>>6)) << char(128|(c&63));
            else if (c < 65536) s << char(224|(c>>12)) << char(128|((c>>6)&63)) << char(128|(c&63));
            else s << "U+" << std::hex << unsigned(c) << std::dec;
        }
    }
    return s.str();
}

int tooltips(const Path& dir) {
    std::ifstream file(dir/"tooltips.tsv"), packs("dev/packs.txt"), tabs("data/creative_tabs.tsv");
    if (!file || !packs || !tabs) throw std::runtime_error("툴팁 정답표 또는 팩 목록 누락");
    loadItems("data/item_components.tsv");
    Registries reg("data/registries.tsv",nullptr);
    std::vector<Language> languages;
    std::shared_ptr<Pack> vanilla;
    auto indexed=Pack::open("build/fonts/assets");
    indexed->launcher = true;
    for (int i=0; i<3; ++i) {
        std::string line;
        if (!std::getline(packs,line)) throw std::runtime_error("리소스팩 누락");
        auto pack = Pack::open(std::filesystem::u8path(fields(line).at(1)));
        if (!i) vanilla=pack;
        std::vector<std::shared_ptr<Pack>> stack{vanilla,indexed};
        if (i) {
            int sprites=0;
            pack->list("assets/minecraft/textures/gui/sprites/",[&](const std::string& path) {
                if (path.size()>=4 && path.compare(path.size()-4,4,".png")==0 && vanilla->has(path)) ++sprites;
            });
            if (i==1 && !sprites) throw std::runtime_error("교체된 GUI 스프라이트가 없는 팩 "+line);
            std::cout << "pack " << i << " GUI sprites " << sprites << '\n';
            stack.push_back(pack);
        }
        Resources resources(std::move(stack));
        for (auto code : {"en_us","ko_kr"}) languages.push_back(Language::load(resources,code));
    }
    std::map<std::string,int> creative;
    for (std::string line; std::getline(tabs,line);) if (line.rfind("{components:",0)==0) ++creative[line];
    const int items=reg.size("minecraft:item")-1;
    Count cases, translated, lines;
    std::vector<int> covered(std::size_t(items)+1,0);
    std::map<std::string,int> failures;
    int extra=0;
    std::string previous;
    for (std::string line; std::getline(file,line);) {
        auto row=fields(line);
        bool advanced=(cases.n%2)!=0;
        if (row.size()<2 || row[1]!=(advanced?"1":"0") || (advanced && previous!=row[0]))
            throw std::runtime_error("툴팁 일반·고급 입력 쌍 오류 #"+std::to_string(cases.n+1));
        previous=row[0];
        try {
            auto input=parseSnbt(row[0]);
            auto item=itemFromNbt(input);
            int id=reg.id("minecraft:item",item.item);
            if (id<=0) throw std::runtime_error("알 수 없는 아이템");
            if (!advanced) {
                auto it=creative.find(row[0]);
                if (!input.find("components")) covered.at(id)|=1;
                else if (it!=creative.end() && it->second>0) --it->second;
                else if (item.component("minecraft:custom_name") && item.component("minecraft:lore")) covered.at(id)|=2;
                else ++extra;
            }
            std::vector<Component> expected;
            for (std::size_t i=2; i<row.size(); ++i) expected.push_back(Component::fromNbt(parseSnbt(row[i])));
            auto actual=itemTooltip(item,advanced);
            bool pass=true;
            for (int lang=0; lang<int(languages.size()); ++lang) {
                bool ok=true;
                for (std::size_t i=0; i<std::max(expected.size(),actual.size()); ++i) {
                    auto want=i<expected.size()?visualOrder(flatten(expected[i],languages[lang])):StyledText{};
                    auto got=i<actual.size()?visualOrder(flatten(actual[i],languages[lang])):StyledText{};
                    bool same=i<expected.size() && i<actual.size() &&
                        std::equal(want.begin(),want.end(),got.begin(),got.end(),
                                   [](const StyledRun& a,const StyledRun& b){return a.style==b.style && a.text==b.text;});
                    lines.add(same);
                    if (!same) {
                        if (pass && ok && failures[item.item]++==0 && failures.size()<=20)
                            std::cerr << "tooltip #" << cases.n+1 << " " << item.item << " " << (advanced?"advanced":"normal")
                                      << " pack=" << lang/2 << " " << (lang%2?"ko_kr":"en_us") << " line=" << i
                                      << " " << (i<expected.size()?describe(want):"<missing>") << " / "
                                      << (i<actual.size()?describe(got):"<missing>") << '\n';
                        ok=false;
                    }
                }
                translated.add(ok);
                pass &= ok;
            }
            cases.add(pass);
        } catch (const std::exception& e) {
            if (cases.n-cases.ok<20) std::cerr << "tooltip #" << cases.n+1 << " " << row[0] << " " << e.what() << '\n';
            translated.add(false,int(languages.size()));
            cases.add(false);
        }
    }
    int missing=0;
    for (int i=1; i<=items; ++i) if (covered[i]!=3) ++missing;
    int creativeMissing=0;
    for (auto& [s,n] : creative) creativeMissing+=n;
    std::cout << "tooltip items " << items-missing << "/" << items << ", creative missing " << creativeMissing
              << ", extra " << extra << ", failures " << cases.n-cases.ok << "/" << cases.n
              << " (" << 100.0*(cases.n-cases.ok)/std::max(cases.n,1) << "%)\n";
    cases.report("tooltip cases"); translated.report("localized cases"); lines.report("styled lines");
    if (cases.n%2 || missing || creativeMissing || extra!=19+128) {
        std::cerr << "툴팁 검사 누락\n";
        return 1;
    }
    return cases.ok==cases.n ? 0 : 1;
}

} // namespace container_checks

int main(int argc, char** argv) try {
    auto dir=std::filesystem::u8path(argc>1?argv[1]:"build/containers");
    int status=container_checks::tooltips(dir);
    return status | verifyContainerGui(dir);
} catch (const std::exception& e) {
    std::cerr << "verify_containers " << e.what() << '\n';
    return 1;
}
