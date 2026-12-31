// dev/tools/oracle.sh Overlays dev/packs.txt build/overlays/oracle.tsv
// OUT=build/overlays ./build.sh verify_overlays && ./build/overlays/verify_overlays.exe
#include "../debug_screen.h"
#include "../profile.h"
#include "../loading_overlay.h"
#include "../toasts.h"
#include "../recipe_book.h"
#include "../item_codec.h"
#include "../gen/packet_ids.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <set>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
namespace {
using namespace mc;
using Row = std::vector<std::string>;
Row splitRow(const std::string& line) {
    Row out;
    std::size_t pos = 0;
    do {
        const auto end = line.find('\t', pos);
        out.push_back(line.substr(pos, end - pos));
        if (end == std::string::npos) break;
        pos = end + 1;
    } while (pos <= line.size());
    return out;
}
GuiRect box(const Row& row) { return {std::stoi(row.at(4)), std::stoi(row.at(5)), std::stoi(row.at(6)), std::stoi(row.at(7))}; }
std::string show(const GuiRect& b) {
    return std::to_string(b.x) + "," + std::to_string(b.y) + " " + std::to_string(b.w) + "x" + std::to_string(b.h);
}
std::string hex(const std::vector<std::uint8_t>& vertices) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string s;
    s.reserve(vertices.size() * 2);
    for (auto c : vertices) s += digits[c >> 4], s += digits[c & 15];
    return s;
}

struct Counts {
    int total = 0, passed = 0;
    void check(bool ok) { ++total; if (ok) ++passed; }
    void print(const std::string& name) const { std::cout << name << " " << passed << "/" << total << "\n"; }
};
void profile(const Row& row, Counts& saved, Counts& enabled) {
    // 사용자 파일에는 접근하지 않는다. 저장된 항목은 JSON 키 순서를 제외하고 전부 비교한다.
    struct Temp {
        wchar_t path[MAX_PATH]{};
        Temp() {
            if (!GetTempFileNameW(L"build\\overlays",L"dbg",0,path)) throw std::runtime_error("profile temp");
        }
        ~Temp() { DeleteFileW(path); }
    } temp;
    const std::filesystem::path path(temp.path);
    std::ofstream(path,std::ios::binary) << row[2];
    DebugScreen d(path.u8string());
    if (int(d.profile())!=saved.total || !d.save()) throw std::runtime_error("profile load/save");
    std::ifstream input(path,std::ios::binary);
    const Json a=Json::parse(row[2]), b=Json::parse(std::string{std::istreambuf_iterator<char>(input),{}});
    bool ok=a.fields().size()==b.fields().size() && a.at("DataVersion").integer()==b.at("DataVersion").integer();
    if (auto* custom=a.find("custom")) {
        const auto& result=b.at("custom");
        ok &= custom->fields().size()==result.fields().size();
        for (auto& [key,value]:custom->fields()) ok &= result.at(key).string()==value.string();
    } else ok &= a.at("profile").string()==b.at("profile").string();
    saved.check(ok);
    for (int i=0;i<4;++i) {
        d.setReduced(i>=2);
        if (d.overlay()!=bool(i%2)) d.toggleOverlay();
        const auto& expected=row[3+i];
        if (expected.size()!=int(DebugScreen::Id::Count)) throw std::runtime_error("profile width");
        for (int j=0;j<int(DebugScreen::Id::Count);++j)
            enabled.check(expected[j]==(d.enabled(j)?'1':'0'));
    }
}
struct Verify {
    std::map<std::string, Counts> kinds;
    Counts frames, draws, bytes, packets, sounds, events;
    int errors = 0;
    std::map<std::string, int> reported;
    std::string label;
    void fail(const std::string& why) {
        if (++reported[label] <= 3 && reported.size() <= 12) std::cerr << label << " " << why << "\n";
        ++errors;
    }

    void compare(const GuiGraphics& g, const GuiRenderer::Frame& frame, const std::vector<Row>& ee, const std::vector<Row>& dd, const Row& expectedEvents, const Row& actualEvents) {
        const int before = errors;
        if (expectedEvents.size() != actualEvents.size()) fail("event count " + std::to_string(expectedEvents.size()) + " vs " + std::to_string(actualEvents.size()));
        for (std::size_t i = 0; i < expectedEvents.size(); ++i) {
            const auto& expected = expectedEvents[i];
            const auto actual = i < actualEvents.size() ? actualEvents[i] : "-";
            if (expected != actual) fail(expected + " vs " + actual);
            (expected.at(0) == 'P' ? packets : expected.at(0) == 'S' ? sounds : events).check(expected == actual);
        }
        auto elements = g.elements();
        if (ee.size() != elements.size()) fail("elements " + std::to_string(ee.size()) + " vs " + std::to_string(elements.size()));
        for (std::size_t i = 0; i < ee.size(); ++i) {
            const auto& r = ee[i];
            bool ok = i < elements.size();
            if (ok) {
                const auto& e = elements[i];
                ok = r[3] == e.kind && std::stoi(r[1]) == e.stratum && std::stoi(r[2]) == e.layer && box(r) == e.bounds;
                if (!ok) fail("element #" + std::to_string(i) + " " + r[1] + "/" + r[2] + " " + r[3] + " " + show(box(r)) +
                              " vs " + std::to_string(e.stratum) + "/" + std::to_string(e.layer) + " " + e.kind + " " + show(e.bounds));
            }
            kinds[r[3]].check(ok);
        }
        if (dd.size() != frame.draws.size()) fail("draws " + std::to_string(dd.size()) + " vs " + std::to_string(frame.draws.size()));
        for (std::size_t i = 0; i < dd.size(); ++i) {
            const auto& r = dd[i];
            const std::string prefix = "draw #" + std::to_string(i) + " " + r[2] + " " + r[3] + " ";
            const auto& expected = r.at(8);
            bytes.total += int(expected.size() / 2);
            bool ok = i < frame.draws.size();
            if (ok) {
                const auto& d = frame.draws[i];
                const auto texture = d.texture.empty() ? "-" : d.texture;
                const auto scissor = d.scissor.value_or(GuiRect{});
                const std::string light = d.lightmap ? "UI Lightmap" : "-";
                const int blur = int(i) >= frame.firstAfterBlur;
                ok = std::stoi(r[1]) == blur && r[2] == d.pipeline && r[3] == texture && box(r) == scissor && light == r.at(9);
                if (!ok) fail(prefix + r.at(9) + " " + show(box(r)) + " blur=" + r[1] + " vs " + d.pipeline + " " + texture +
                              " " + light + " " + show(scissor) + " blur=" + std::to_string(blur));
                const auto actual = hex(d.vertices);
                if (expected != actual) {
                    const auto stop = std::mismatch(expected.begin(), expected.end(), actual.begin(), actual.end()).first;
                    const auto pos = std::size_t(stop - expected.begin()) / 2;
                    fail(prefix + "byte " + std::to_string(pos) + " of " + std::to_string(expected.size() / 2) + " " +
                         expected.substr(pos * 2, 40) + " vs " + actual.substr(pos * 2, 40));
                    ok = false;
                } else bytes.passed += int(d.vertices.size());
            }
            draws.check(ok);
        }
        frames.check(before == errors);
    }
};


struct Assets {
    Resources resources;
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string,int> keys;
    explicit Assets(std::vector<std::shared_ptr<Pack>> packs)
        : resources(std::move(packs)), atlas(resources,"minecraft:gui"), fonts(resources,"dev/natives/freetype.dll"), font(fonts) {
        renderer.textureSortKey = [this](const std::string& tex) { return keys.at(tex.empty() ? "-" : tex); };
    }
};
Bytes decode(const std::string& s) {
    Bytes out;
    for (std::size_t i=0; i<s.size(); i+=2) out.push_back(std::uint8_t(std::stoi(s.substr(i,2),nullptr,16)));
    if (hex(out) != s) throw std::runtime_error("packet hex");
    return out;
}
std::string bits(float f) {
    int i;
    std::memcpy(&i,&f,sizeof i);
    return std::to_string(i);
}
std::string flag(bool b) { return b ? "true" : "false"; }
struct Fixture {
    Game game;
    Interaction play;
    Options options;
    ScreenHost host{game,play,options};
    Row events;
    explicit Fixture(std::shared_ptr<Pack> base) : game("data",std::move(base)), play(game) {
        game.playerId = game.entities.playerId = 421;
        game.entities.add(421,game.registries.id("minecraft:entity_type","minecraft:player"));
        game.entities.add(951,game.registries.id("minecraft:entity_type","minecraft:pig")).pos={-18.375,72.125,544.625};
        options.maxFps = 120;
        host.millis = [] { return 3750; };
        host.sound = [this](const std::string& id,float v,float p) { events.push_back("S"+id+","+bits(v)+","+bits(p)); };
        host.copy = [this](const std::string& s) { events.push_back("copy="+s); };
        host.send = [this](int id,const Writer& b) { events.push_back("P"+hex(Writer().varint(id).raw(b.data.data(),b.data.size()).data)); };
        host.open = [this](std::unique_ptr<Screen> s) { events.push_back(s ? "open" : "close"); };
    }
    void loading(GuiGraphics& g,GuiGraphics& scratch,const std::string& name) {
        bool fade = name != "start";
        LoadingOverlay overlay(fade);
        int t = 2000;
        if (fade) {
            overlay.draw(scratch,2000,.8125f,false);
            if (overlay.tick(2233,true)) events.push_back("early");
            t = 2233;
            if (name != "in") {
                if (overlay.tick(3000,true)) events.push_back("finished");
                t = name=="bar" ? 3350 : name=="end" ? 5000 : 4412;
            }
        }
        overlay.draw(g,t,.8125f,name=="dark");
        events.push_back("progress="+bits(overlay.progress()));
        if (auto color=overlay.clearColor()) events.push_back("clear="+std::to_string(*color));
        events.push_back("active="+flag(overlay.visible(t)));
    }
    void toast(GuiGraphics& g,const std::string& name,const std::string& input) {
        options.set("musicToast",name=="music" ? "\"pause_and_toast\"" : "\"never\"");
        ToastManager manager(host);
        const auto id = ToastManager::System::PackLoadFailure;
        if (name=="music") {
            manager.nowPlaying("minecraft:music/game/calm1");
            for (int t:{1000,1300,1600}) manager.update(t);
            if (!manager.visible() || manager.visible(true)) throw std::runtime_error("music visibility");
            manager.draw(g);
            return;
        } else if (name=="recipe") {
            recipeBook(host).handle(host,{packets::play_in::RECIPE_BOOK_ADD,decode(input)});
        } else if (name.find("challenge")==0) {
            manager.handle({packets::play_in::UPDATE_ADVANCEMENTS,decode(input)});
            manager.recipe(newItemStack("minecraft:crafting_table"),newItemStack("minecraft:stick"));
        } else {
            manager.system(id,Component::literal("Pack"),Component::literal("A file"));
            manager.tutorial(ToastManager::Icon::SocialInteractions,Component::literal("Friends"),
                             Component::literal("A second line that wraps"),true,8000);
            manager.lowDiskSpace();
            manager.fileDropFailure(3);
            manager.packCopyFailure("sample.zip");
        }
        manager.update(1000);
        manager.update(1000);
        manager.update(1300);
        if (name!="slide") {
            manager.update(1600);
            if (name=="replace") manager.system(id,Component::literal("Reload"));
            manager.update(name=="hide" ? 6600 : name=="challenge" ? 2930 : name=="challenge2" ? 3200 : 2017);
            if (name=="hide") { manager.update(7210); manager.update(7510); }
        }
        if (!manager.visible()) throw std::runtime_error("toasts not visible");
        manager.draw(g);
    }
    void debug(GuiGraphics& g, DebugScreen& d, DebugScreen::Input& in,const std::string& name,const std::string& input) {
        d.loadProfile(DebugScreen::Profile::Custom);
        d.setStatus(DebugScreen::Id::GameVersion,DebugScreen::Status::AlwaysOn);
        d.setStatus(DebugScreen::Id::GpuUtilization,DebugScreen::Status::AlwaysOn);
        for (int i=0; i<254; ++i) {
            d.logFrame(1234567LL * (i%47+1));
            Writer sample;
            sample.varint(4).i64(49000000LL+(i%17)*1000000).i64(12500000).i64(3000000).i64(9000000).varint(0);
            d.handle({packets::play_in::DEBUG_SAMPLE,std::move(sample.data)},3750);
            d.handle({packets::play_in::PONG_RESPONSE,Writer().i64(3750-i*13%530).data},3750);
            d.logBandwidth(7LL*i*i);
        }
        DebugKeys keys;
        auto feedback = [&](const DebugKeyResult& result) {
            for (auto& message:result.messages) {
                std::string text="chat=";
                for (const auto& part:flatten(message,*host.language)) text+=widgets::utf8(part.text);
                events.push_back(std::move(text));
            }
        };
        auto key = [&](int code) {
            DebugKeyInput context;
            context.gameMaster = true;
            if (code==12) {
                context.hit.emplace();
                context.hit->type=HitResult::Entity;
                context.hit->entity=951;
            }
            keys.key(host,d,{60},true,context);
            const auto result=keys.key(host,d,{code},true,context);
            feedback(result);
            events.push_back("handled="+flag(result.handled));
            keys.key(host,d,{code},false,context);
            keys.key(host,d,{60},false,context);
            d.tick(host);
        };
        if (name=="position") {
            d.setStatus(DebugScreen::Id::PlayerPosition,DebugScreen::Status::AlwaysOn);
            d.setStatus(DebugScreen::Id::PlayerSectionPosition,DebugScreen::Status::AlwaysOn);
            d.setStatus(DebugScreen::Id::Fps,DebugScreen::Status::AlwaysOn);
            in.x=-18.375; in.y=72.125; in.z=544.625;
            in.yaw=225.25f; in.pitch=-45.25f;
        }
        if (name=="targets") {
            d.setStatus(DebugScreen::Id::LookingAtBlockState,DebugScreen::Status::AlwaysOn);
            d.setStatus(DebugScreen::Id::LookingAtFluidState,DebugScreen::Status::AlwaysOn);
            in.block={43,68,-2,"minecraft:oak_stairs",{{"facing","north"},{"half","bottom"},{"shape","straight"},{"waterlogged","false"}},{}};
#if MC >= 260400
            in.fluid={43,68,-1,"minecraft:water",{{"level","6"},{"source","false"}},{}};
#else
            in.fluid={43,68,-1,"minecraft:flowing_water",{{"falling","true"},{"level","6"}},{}};
#endif
        }
        if (name=="keys") {
            for (int code:{5,5,10,17,20,12}) key(code);
            feedback(keys.handle(host,{packets::play_in::TAG_QUERY,decode(input)}));
        }
        if (name=="fps" || name=="net") key(31);
        if (name=="net") key(32);
        if (name=="light") key(33);
        d.draw(g,in);
    }
    void frame(Assets& a,const Row& f,Verify& v,const std::vector<Row>& elements,const std::vector<Row>& draws,const Row& actions) {
        using namespace std::string_literals;
        events.clear();
        const auto& name = f[1];
        int w=std::stoi(f[2]), h=std::stoi(f[3]), scale=std::stoi(f[4]);
        auto graphics = [&] { return GuiGraphics(w,h,scale,a.atlas,a.fonts,a.font,a.language); };
        auto g=graphics(), scratch=graphics();
        g.resolveItem = scratch.resolveItem = [this](const ItemStack& stack,const ItemContext&,ItemRender& m) {
            events.push_back("I"+stack.item);
            m.context=ItemDisplayContext::Gui;
        };
        DebugScreen d("");
        DebugScreen::Input in;
        in.pixelWidth=w; in.pixelHeight=h; in.options=&options;
        in.refreshRate=f.at(6); in.gpuUtilization=105.3;
        d.behindOptions = [&](GuiGraphics& target) { d.draw(target,in); };
        if (name=="start" || name=="in" || name=="bar" || name=="dark" || name=="end") loading(g,scratch,name);
        else if (name=="slide" || name=="replace" || name=="hide" || name=="music" || name=="recipe" || name.find("challenge")==0) toast(g,name,f[5]);
        else if (name=="text" || name=="fps" || name=="net" || name=="light" || name=="position" || name=="keys" || name=="targets") debug(g,d,in,name,f[5]);
        else if (name=="mode" || name=="mode2") {
            GameModeSwitcherScreen s(host);
            s.layout(g.width(),g.height());
            int x=g.width()/2, y=g.height()/2;
            if (name=="mode2") {
                s.draw(scratch,x,y,0);
                s.key({61});
                s.draw(scratch,x,y,0);
                x+=45; y-=20;
                s.draw(scratch,x,y,0);
                s.draw(scratch,x,y,0);
            }
            s.draw(g,x,y,0);
            if (name=="mode2") s.keyUp({60});
        } else {
            DebugOptionsScreen s(host,d);
            s.layout(g.width(),g.height());
            auto click = [&](int x,int y) {
                MousePress e{double(x),double(y),1};
                s.pressed(e);
                s.released(e);
            };
            if (name=="search") {
                for (char c : "chunk"s) s.typed(c);
                s.draw(scratch,0,0,0);
                click(g.width()/2+130,90);
            } else if (name=="profile") {
                click(g.width()/2-25,g.height()-16);
                s.scrolled(g.width()/2,g.height()/2,0,-4);
            }
            s.draw(g,0,0,0);
            g.extractDeferredElements();
            events.push_back("profile="+flag(d.profile()==DebugScreen::Profile::Performance));
            const char* states[]={"never","inOverlay","alwaysOn"};
            events.push_back("status="s+states[int(d.status(DebugScreen::Id::ChunkGenerationStats))]);
        }
        v.compare(g,a.renderer.prepare(g),elements,draws,actions,events);
    }
};

int verify(const char* list,const char* path) {
    std::ifstream file(std::filesystem::u8path(path)), packs(std::filesystem::u8path(list));
    if (!file || !packs) throw std::runtime_error("missing oracle or pack list");
    Row paths;
    for (std::string s;std::getline(packs,s);) if (!s.empty()) paths.push_back(splitRow(s).at(1));
    auto base=Pack::open(std::filesystem::u8path(paths.at(0))), index=Pack::open("build/fonts/assets");
    index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    if (!index->has("assets/minecraft/lang/ko_kr.json")) throw std::runtime_error("missing ko_kr");
    loadItems("data/item_components.tsv");
    auto fixture=std::make_unique<Fixture>(base);
    std::unique_ptr<Assets> assets;
    Verify v;
    Counts saved,enabled;
    std::string language;
    std::vector<Row> elements, draws;
    Row header, actions;
    int pack=-1,end=-1;
    std::set<int> ids;
    std::set<std::string> seen;
    for (std::string line; std::getline(file,line);) {
        if (!line.empty() && line.back()=='\r') line.pop_back();
        auto r=splitRow(line);
        if (end>=0) throw std::runtime_error("extra row");
        if (r[0]=="R" && !assets && r.size()==7 && r[1]==std::to_string(saved.total)) {
            profile(r,saved,enabled);
        } else if (r[0]=="P" && header.empty()) {
            pack=std::stoi(r.at(1));
            if (!ids.insert(pack).second) throw std::runtime_error("duplicate pack");
            std::vector<std::shared_ptr<Pack>> stack{base,index};
            if (pack) stack.push_back(Pack::open(std::filesystem::u8path(paths.at(pack))));
            assets.reset();
            assets=std::make_unique<Assets>(std::move(stack));
            fixture->host.resources=&assets->resources;
            fixture->host.font=&assets->font;
            fixture->host.language=&assets->language;
            language.clear();
        } else if (!assets) throw std::runtime_error("missing pack");
        else if (r[0]=="L" && header.empty()) {
            language=r.at(1);
            assets->language=Language::load(assets->resources,language);
            fixture->options.keys.install(assets->language);
        } else if (r[0]=="T") assets->keys[r.at(1)]=std::stoi(r.at(2));
        else if (r[0]=="F" && header.empty() && r.size()==7) header=r;
        else if (r[0]=="A" && !header.empty()) actions.push_back(r.at(1));
        else if (r[0]=="E" && r.size()==8) elements.push_back(std::move(r));
        else if (r[0]=="D" && r.size()==10) draws.push_back(std::move(r));
        else if (r[0]=="Z" && !header.empty() && ((!elements.empty() && !draws.empty()) || (MC >= 260400 && header[1]=="end"))) {
            v.label=std::to_string(pack)+"/"+language+"/"+header[1]+"/"+header[4];
            if (!seen.insert(v.label).second) throw std::runtime_error("duplicate frame");
            try { fixture->frame(*assets,header,v,elements,draws,actions); }
            catch(const std::exception& e) { throw std::runtime_error(v.label+" "+e.what()); }
            header.clear(); actions.clear(); elements.clear(); draws.clear(); assets->keys.clear();
        } else if (r[0]=="END" && header.empty()) end=std::stoi(r.at(1));
        else throw std::runtime_error("invalid oracle row "+r[0]);
    }
    const Row cases={"start","in","bar","dark","end","slide","replace","hide","challenge","challenge2",
                     "text","fps","net","light","options","search","profile","mode","mode2","music","recipe","position","keys","targets"};
    if (saved.total!=3) throw std::runtime_error("incomplete profiles");
    if (end!=v.frames.total || end!=int(cases.size()*ids.size())*8 || ids.size()<2 || !ids.count(0))
        throw std::runtime_error("incomplete oracle");
    for (int id:ids) for (auto lang:{"en_us","ko_kr"}) for (int s=1;s<=4;++s)
        for (auto& name:cases) if (!seen.count(std::to_string(id)+"/"+lang+"/"+name+"/"+std::to_string(s)))
            throw std::runtime_error("missing case "+name);
    for (auto& kind:v.kinds) kind.second.print(kind.first);
    v.frames.print("frames"); v.draws.print("draws"); v.bytes.print("bytes in matching buffers");
    v.packets.print("packets"); v.sounds.print("sounds"); v.events.print("other events");
    saved.print("profile JSON"); enabled.print("enabled entries");
    {
        DebugScreen d("");
        DebugKeys keys;
        ProfileStage tick{"게임 틱"};
        profileStages().push_back(&tick);
        d.toggleProfiler();
        d.beginFrame(0);
        tick.wall=9;
        d.beginFrame(.01);
        profileStages().pop_back();
        auto chart = [&] {
            GuiGraphics g(900,540,1,assets->atlas,assets->fonts,assets->font,assets->language);
            DebugScreen::Input input;
            input.options=&fixture->options;
            d.draw(g,input);
            for (const auto& e:g.elements()) if (e.kind=="pip") return e.bounds;
            return GuiRect{};
        };
        auto key = [&](int scan){return keys.key(fixture->host,d,{scan},true,{}).handled;};
        const auto root=chart();
        if (root.w!=260 || root.h!=114 || key(30) || chart().y!=root.y+9 || key(98) || !(chart()==root))
            throw std::runtime_error("프로파일러 원형 차트 숫자 탐색");
        d.toggleChart(DebugScreen::Chart::Fps);
        if (chart().y!=root.y-59) throw std::runtime_error("프레임 차트와 원형 차트 간격");
    }
    return int(v.errors!=0 || saved.passed!=saved.total || enabled.passed!=enabled.total);
}
}

int main(int argc,char** argv) try {
    SetDllDirectoryW(std::filesystem::absolute("dev/natives").c_str());
    return verify(argc>1?argv[1]:"dev/packs.txt",argc>2?argv[2]:"build/overlays/oracle.tsv");
} catch(const std::exception& e) {
    std::cerr<<"verify_overlays "<<e.what()<<"\n";
    return 1;
}
