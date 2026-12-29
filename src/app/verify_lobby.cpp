// dev/tools/oracle.sh Lobby --options data
// dev/tools/oracle.sh Lobby screens dev/packs.txt build/lobby/oracle.tsv
// OUT=build/lobby ./build.sh verify_lobby
// ./build/lobby/verify_lobby.exe
#include "../lobby_screens.h"
#include "../server_ping.h"
#include "../widgets.h"
#include "../item_codec.h"
#include <fstream>
#include <iostream>
#include "../gen/packet_ids.h"
#include <set>
#include <algorithm>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#if 0
// build.py가 검사 코드도 별도 단위로 컴파일한다.
#include "../lobby_checks.cpp"
#include "../option_checks.cpp"
#include "../option_menu_checks.cpp"
#include "../lobby_ui_checks.cpp"
#endif

void verifyLobbyServers();
void verifyLobbyOptions();
void verifyLobbyMenus(mc::ScreenHost&);
void verifyLobbyPackHooks(mc::OptionHooks&);
void verifyLobbyServerMenus(mc::ScreenHost&);

namespace {
using namespace mc;
using Row = std::vector<std::string>;
Row split(const std::string& s) {
    Row r;
    size_t i = 0;
    for (;;) {
        auto end = s.find('\t',i);
        r.push_back(s.substr(i,end-i));
        if (end == s.npos) return r;
        i = end+1;
    }
}
void require(bool ok,const std::string& label) {
    if (!ok) throw std::runtime_error(label);
}
int bits(float f) { int b; std::memcpy(&b,&f,4); return b; }
std::string hex(const Bytes& data) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size()*2);
    for (auto v : data) out += digits[v>>4], out += digits[v&15];
    return out;
}
GuiRect rect(const Row& r) { return {std::stoi(r.at(4)),std::stoi(r.at(5)),std::stoi(r.at(6)),std::stoi(r.at(7))}; }
std::string show(GuiRect r) {
    return std::to_string(r.x)+","+std::to_string(r.y)+" "+std::to_string(r.w)+"x"+std::to_string(r.h);
}
struct Assets {
    Resources resources;
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string,int> sort;
    explicit Assets(std::vector<std::shared_ptr<Pack>> packs)
        : resources(std::move(packs)), atlas(resources,"minecraft:gui"), fonts(resources,"dev/natives/freetype.dll"), font(fonts) {
        renderer.textureSortKey = [this](const std::string& id) {
            auto it = sort.find(id.empty() ? "-" : id);
            return it == sort.end() ? 0 : it->second;
        };
    }
};
struct Script {
    Options options;
    ScreenHost host;
    LobbyHooks hooks;
    std::unique_ptr<Screen> screen, next;
    std::vector<std::string> events;
    int width = 0, height = 0;
    Script(Game& game, Interaction& play, Assets& a, const std::string& locale)
        : host{game,play,options,&a.resources,&a.font,&a.language} {
        options.lang = locale;
        options.keys.install(a.language);
        host.millis = [] { return 1234; };
        host.send = [this](int id,const Writer& body) {
            require(id == packets::play_out::CLIENT_INFORMATION, "packet id "+std::to_string(id));
            events.push_back("N\tclient_information\t"+hex(body.data));
        };
        host.sound = [this](auto& id,float volume,float pitch) {
            events.push_back("S\t"+id+"\t"+std::to_string(bits(volume))+"\t"+std::to_string(bits(pitch)));
        };
        host.open = [this](std::unique_ptr<Screen> s) { next = std::move(s); };
        hooks.network = false;
        hooks.servers = std::make_shared<ServerList>();
        hooks.splash = "Hello!";
        hooks.seed = 1;
        hooks.options.save = [] {};
        hooks.options.directory = "build/lobby/menu-empty";
        hooks.options.maxDistance = 16;
        hooks.options.panorama = [](GuiGraphics& g,float) {
            g.blit("minecraft:textures/gui/title/background/panorama_overlay.png",0,0,g.width(),g.height(),0,1,0,1);
        };
        hooks.options.back = [this] { events.push_back("O\tnull"); };
    }
    void transition() {
        require(bool(next),"expected screen change");
        if (screen) screen->closed();
        screen = std::move(next);
        screen->layout(width,height);
    }
    void click(int x,int y) {
        MousePress m{double(x),double(y),1};
        host.input = InputType::Mouse;
        screen->pressed(m);
        screen->released(m);
    }
    void type(std::string_view s) {
        for (char32_t c : utf32(s)) screen->typed(c);
    }
    void run(const std::string& name, GuiGraphics& g, int x, int y, Assets& a, int w, int h) {
        width = g.width();
        height = g.height();
        int mid = width/2;
        host.input = InputType::Mouse;
        if (name=="title" || name=="tab" || name=="warning") next = titleScreen(host,hooks);
        else if (name=="connect" || name=="cancel") next = connectingScreen(host,{},hooks.options.back,hooks);
        else if (name=="transfer") next = connectingScreen(host,[] { return Component::translatable("connect.transferring"); },hooks.options.back,hooks);
        else if (name=="direct" || name=="ip") next = directJoinScreen(host,hooks);
        else if (name=="add" || name=="pack") next = multiplayerScreen(host,hooks);
        else if (name=="servers" || name=="selected" || name=="ping" || name=="players" || name=="edit" || name=="delete") {
            for (int i=0;i<2;++i) {
                ServerData entry(i?"B":"A",i?"127.0.0.1:25001":"127.0.0.1:25000");
                entry.state = i ? ServerData::State::Incompatible : ServerData::State::Successful;
                entry.motd = Component::literal("Hello\n서버");
                entry.ping = 149;
                entry.status = Component::literal("4/16");
                entry.playerList = {Component::literal("Alex"),Component::literal("Steve")};
                entry.version = Component::literal("Old");
                hooks.servers->add(std::move(entry));
            }
            next = multiplayerScreen(host,hooks);
        } else {
            static const std::map<std::string,OptionPage> pages{
                {"main",OptionPage::Main},{"skin",OptionPage::Skin},{"chat",OptionPage::Chat},{"controls",OptionPage::Controls},
                {"mouse",OptionPage::Mouse},{"sound",OptionPage::Sound},{"video",OptionPage::Video},{"language",OptionPage::Language},
                {"binds",OptionPage::KeyBinds},{"font",OptionPage::Font},{"accessibility",OptionPage::Accessibility},{"online",OptionPage::Online},
                {"packs",OptionPage::Packs},{"bindselect",OptionPage::KeyBinds},{"bindconflict",OptionPage::KeyBinds}
            };
            hooks.options.inGame = name == "skin";
            if (name=="packs") verifyLobbyPackHooks(hooks.options);
            next = optionScreen(host,pages.at(name),hooks.options);
        }
        transition();
        if (name=="add" || name=="pack" || name=="warning" || name=="edit" || name=="delete") {
            if (name=="edit" || name=="delete") {
                click(mid,47);
                click(mid-(name=="edit" ? 115 : 40),height-18);
            } else click(name=="warning" ? mid : mid+100,name=="warning" ? height/4+79 : height-42);
            transition();
            require(events.size()==1 && events.front().find("S\tminecraft:ui.button.click\t")==0,"open button sound");
            events.clear();
        }
        if (name=="tab") {
#if MC >= 260400
            host.input = InputType::Tab;
#endif
            screen->key({43,9});
        }
        if (name=="edit") {
            screen->key({4,'a',{64}});
            type("B");
        }
        if (name=="ip") {
            type("localhost:2556X");
            screen->key({42,8});
            type("5");
        }
        if (name=="pack") {
            type("My server");
            click(mid,110);
            type("localhost");
            click(mid,height/4+80);
        }
        if (name=="cancel") click(mid,height/4+138);
        if (name=="selected") click(mid,47);
        if (name=="skin" || name=="bindselect" || name=="bindconflict") {
            GuiGraphics before(w,h,g.guiScale(),a.atlas,a.fonts,a.font,a.language);
            screen->draw(before,0,0,.25f);
            before.extractDeferredElements();
            if (name=="skin") click(mid-80,47);
            else {
                click(mid+65,65);
                if (name=="bindconflict") screen->key({30,'1'});
            }
        }
        screen->draw(g,x,y,.25f);
        g.extractDeferredElements();
        if (name=="skin") {
            screen->key({41,27});
            screen->closed();
        }
    }
};

struct Counts {
    int passed = 0,total = 0;
    void check(bool ok,int n = 1) { total += n; if (ok) passed += n; }
    void showCount(const char* name) const { std::cout << name << " " << passed << "/" << total << "  "; }
};
struct Verification {
    Counts frames,elements,draws,bytes,sounds,packetsSent,transitions;
    std::map<std::string,int> reports;
    std::map<std::string,Counts> cases;
    std::set<std::tuple<int,std::string,std::string,int>> seen;
    int errors = 0;
    void compare(Assets& a, Game& game,Interaction& play,int pack,const std::string& lang,const Row& header,
                 const std::vector<Row>& ee,const std::vector<Row>& dd,const std::vector<std::string>& events) {
        int w = std::stoi(header.at(2)),h = std::stoi(header.at(3)),scale = std::stoi(header.at(4));
        const auto& name = header.at(1);
        require(seen.emplace(pack,lang,name,scale).second,"duplicate fixture");
        int before = errors;
        auto fail = [&](const std::string& reason) {
            auto group = reason.find(" gui_text ") == std::string::npos ? "geometry " : "glyph ";
            if (++reports[group+name+lang] <= 3) std::cerr << pack << " " << lang << " " << name << " x" << scale << " " << reason << "\n";
            ++errors;
        };
        Script script(game,play,a,lang);
        GuiGraphics g(w,h,scale,a.atlas,a.fonts,a.font,a.language);
        script.run(name,g,std::stoi(header.at(5)),std::stoi(header.at(6)),a,w,h);
        auto actual = g.elements();
        auto frame = a.renderer.prepare(g);
        if (actual.size()!=ee.size()) fail("elements "+std::to_string(ee.size())+" vs "+std::to_string(actual.size()));
        for (size_t i=0;i<ee.size();++i) {
            auto& r = ee[i];
            bool ok = i < actual.size();
            if (ok) {
                auto& e = actual[i];
                ok = e.stratum==std::stoi(r.at(1)) && e.layer==std::stoi(r.at(2)) && e.kind==r.at(3) && e.bounds==rect(r);
                if (!ok) fail("element "+std::to_string(i)+" "+r[1]+"/"+r[2]+" "+r[3]+" "+show(rect(r))+
                    " vs "+std::to_string(e.stratum)+"/"+std::to_string(e.layer)+" "+e.kind+" "+show(e.bounds));
            }
            elements.check(ok);
        }
        if (dd.size()!=frame.draws.size()) fail("draws "+std::to_string(dd.size())+" vs "+std::to_string(frame.draws.size()));
        for (size_t i=0;i<dd.size();++i) {
            auto& r = dd[i];
            auto& expected = r.at(8);
            bool ok = i < frame.draws.size(),same = false;
            if (ok) {
                auto& d = frame.draws[i];
                std::string id = d.texture.empty() ? "-" : d.texture;
                std::string label = "draw "+std::to_string(i)+" "+r[2]+" "+r[3];
                ok = (int(i)>=frame.firstAfterBlur)==bool(std::stoi(r[1])) && r[2]==d.pipeline && r[3]==id &&
                     rect(r)==d.scissor.value_or(GuiRect{}) && r.at(9)==(d.lightmap ? "UI Lightmap" : "-") && a.sort.count(id);
                if (!ok) fail(label+" "+show(rect(r))+" vs "+d.pipeline+" "+id+" "+show(d.scissor.value_or(GuiRect{})));
                auto data = hex(d.vertices);
                same = expected==data;
                if (!same) {
                    auto p = size_t(std::mismatch(expected.begin(),expected.end(),data.begin(),data.end()).first-expected.begin())/2;
                    fail(label+" byte "+std::to_string(p)+"/"+std::to_string(expected.size()/2)+" "+expected.substr(p*2,32)+" vs "+data.substr(p*2,32));
                }
            }
            draws.check(ok && same);
            bytes.check(same,int(expected.size()/2));
        }
        for (size_t i=0;i<std::max(events.size(),script.events.size());++i) {
            std::string want = i < events.size() ? events[i] : "-";
            std::string got = i < script.events.size() ? script.events[i] : "-";
            if (want!=got) fail("event "+want+" vs "+got);
            (want[0]=='N' ? packetsSent : want[0]=='S' ? sounds : transitions).check(want==got);
        }
        frames.check(before==errors);
        cases[name].check(before==errors);
    }
};
bool screens(const char* answers) {
    std::ifstream input(answers), paths("dev/packs.txt");
    require(input && paths,"missing oracle.tsv or dev/packs.txt");
    std::vector<std::filesystem::path> files;
    for (std::string line;files.size()<3 && std::getline(paths,line);)
        if (!line.empty()) files.push_back(std::filesystem::u8path(split(line).at(1)));
    auto vanilla = Pack::open(files.at(0)), index = Pack::open("build/fonts/assets");
    index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    require(index->has("assets/minecraft/lang/ko_kr.json"),"ko_kr missing");
    auto game = std::make_unique<Game>("data",vanilla);
    Interaction play(*game);
    std::unique_ptr<Assets> assets;
    Verification v;
    Row header;
    std::string lang;
    int pack = -1;
    std::vector<Row> elements,draws;
    std::vector<std::string> events;
    bool menus = true;
    for (std::string line;std::getline(input,line);) {
        auto r = split(line);
        auto& kind = r.at(0);
        if (kind=="P" && header.empty()) {
            int p = std::stoi(r.at(1));
            lang = r.at(2);
            if (p!=pack) {
                require(p==pack+1 && p<3,"pack order");
                pack = p;
                assets.reset();
                std::vector<std::shared_ptr<Pack>> layers{vanilla,index};
                if (p) layers.push_back(Pack::open(files[p]));
                assets = std::make_unique<Assets>(std::move(layers));
            }
            assets->language = Language::load(assets->resources,lang);
        } else if (!assets) throw std::runtime_error("missing pack");
        else if (kind=="T" && header.empty()) assets->sort[r.at(1)] = std::stoi(r.at(2));
        else if (kind=="F" && header.empty()) header = std::move(r);
        else if (kind=="D" && r.size()==10) draws.push_back(std::move(r));
        else if (kind=="E" && r.size()==8) elements.push_back(std::move(r));
        else if (kind=="S" || kind=="N" || kind=="O") events.push_back(line);
        else if (kind=="Z" && !header.empty() && !elements.empty() && !draws.empty()) {
            v.compare(*assets,*game,play,pack,lang,header,elements,draws,events);
            header.clear(); elements.clear(); draws.clear(); events.clear(); assets->sort.clear();
        } else throw std::runtime_error("bad oracle record "+kind);
    }
    require(header.empty() && elements.empty() && draws.empty() && events.empty(),"truncated oracle");
    for (auto& c : v.cases) { c.second.showCount(c.first.c_str()); std::cout << "\n"; }
    v.frames.showCount("frames"); v.elements.showCount("elements"); v.draws.showCount("draws"); v.bytes.showCount("bytes");
    v.sounds.showCount("sounds"); v.packetsSent.showCount("packets"); v.transitions.showCount("opens");
    std::cout << "\n";
    for (int p : {0,1,2}) for (auto locale : {"en_us","ko_kr"}) for (int scale : {1,2,3,4}) {
        for (auto name : {"title","tab","connect","cancel","direct","ip","add","pack","warning","servers","selected",
                          "main","controls","mouse","chat","skin","sound","font","binds","language","video","accessibility","online","packs",
                          "edit","delete","ping","players","transfer","bindselect","bindconflict"})
            require(v.seen.count({p,locale,name,scale})==1,std::string("missing ")+name);
    }
    require(v.packetsSent.total>=24 && v.sounds.total>=120 && v.transitions.total>=48,"missing event");
    // 별도 입력 검사가 오라클의 글리프 아틀라스 배치를 바꾸지 않게 마지막에 한다.
    assets.reset();
    Assets test({vanilla,index});
    test.language = Language::load(test.resources,"en_us");
    Script script(*game,play,test,"en_us");
    for (auto check : {verifyLobbyMenus, verifyLobbyServerMenus}) try { check(script.host); }
    catch (const std::exception& e) { menus = false; std::cerr << e.what() << "\n"; }
    return !v.errors && menus;
}
}  // namespace

int main(int argc, char** argv) try {
    SetDllDirectoryW(std::filesystem::absolute("dev/natives").c_str());
    bool ok = true;
    for (auto check : {verifyLobbyOptions,verifyLobbyServers}) try { check(); }
    catch (const std::exception& e) { ok = false; std::cerr << e.what() << "\n"; }
    return screens(argc > 1 ? argv[1] : "build/lobby/oracle.tsv") && ok ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << "verify_lobby " << e.what() << "\n";
    return 1;
}
