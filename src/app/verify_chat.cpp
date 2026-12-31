// dev/tools/oracle.sh Chat dev/packs.txt build/chat/oracle.tsv
// OUT=build/chat ./build.sh verify_chat
#include "../chat_link.h"
#include "../chat_screen.h"
#include "../widgets.h"
#include "../hud.h"
#include "../item_codec.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>

namespace {
using namespace mc;
using Row = std::vector<std::string>;
Row fields(const std::string& s) {
    Row out;
    std::size_t i = 0;
    for (;;) {
        auto end = s.find('\t',i);
        out.push_back(s.substr(i,end-i));
        if (end == s.npos) return out;
        i = end+1;
    }
}
Bytes decode(std::string_view text) {
    auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        throw std::runtime_error("invalid hex");
    };
    if (text.size() % 2) throw std::runtime_error("odd hex");
    Bytes result(text.size()/2);
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = std::uint8_t(16 * digit(text[2*i]) + digit(text[2*i+1]));
    return result;
}
struct Totals {
    int failures = 0;
    std::map<std::string,std::pair<int,int>> counts;
    std::string label;
    void check(const std::string& group, bool ok, const std::string& detail = {}, int amount = 1) {
        auto& count = counts[group];
        count.second += amount;
        if (ok) count.first += amount;
        else if (++failures <= 24) std::cerr << label << " " << group << " " << detail << "\n";
    }
};
struct Assets {
    Atlas atlas;
    FontManager fonts;
    Font font;
    Language language;
    GuiRenderer renderer;
    std::map<std::string,int> sort;
    explicit Assets(const Resources& r) : atlas(r,"minecraft:gui"), fonts(r,"dev/natives/freetype.dll"), font(fonts) {
        renderer.textureSortKey = [this](const std::string& s) { return sort.at(s.empty() ? "-" : s); };
    }
};
GuiRect rectangle(const Row& row) {
    return {std::stoi(row.at(4)),std::stoi(row.at(5)),std::stoi(row.at(6)),std::stoi(row.at(7))};
}
void compare(Totals& totals, GuiGraphics& g, GuiRenderer::Frame frame, const std::vector<Row>& elements, const std::vector<Row>& draws) {
    auto actual = g.elements();
    int before = totals.failures;
    totals.check("element counts", actual.size() == elements.size(), std::to_string(actual.size()) + "/" + std::to_string(elements.size()));
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const auto& r = elements[i];
        bool ok = i < actual.size() && actual[i].stratum == std::stoi(r[1]) && actual[i].layer == std::stoi(r[2])
            && actual[i].kind == r[3] && actual[i].bounds == rectangle(r);
        totals.check("elements",ok,std::to_string(i) + " " + r[3] + " " + r[4] + "," + r[5] +
            (i < actual.size() ? " got " + actual[i].kind + " " + std::to_string(actual[i].bounds.x) + "," + std::to_string(actual[i].bounds.y) : ""));
    }
    totals.check("draw counts", frame.draws.size() == draws.size());
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const auto& r = draws[i];
        auto expected = decode(r.at(8));
        bool present = i < frame.draws.size(), same = false, bytes = false;
        std::string detail = std::to_string(i) + " " + r[2] + " " + r[3];
        if (present) {
            auto& d = frame.draws[i];
            same = int(int(i) >= frame.firstAfterBlur) == std::stoi(r[1]) && d.pipeline == r[2] &&
                r[3] == (d.texture.empty() ? "-" : d.texture) && d.scissor.value_or(GuiRect{}) == rectangle(r)
                && r.at(9) == (d.lightmap ? "UI Lightmap" : "-");
            bytes = d.vertices == expected;
            if (!bytes) {
                auto it = std::mismatch(expected.begin(),expected.end(),d.vertices.begin(),d.vertices.end());
                detail += " byte " + std::to_string(it.first - expected.begin()) + " sizes " + std::to_string(d.vertices.size()) + "/" + std::to_string(expected.size());
                if (d.pipeline == "gui_text") {
                    const auto n = std::size_t(it.first - expected.begin()) / 24 * 24;
                    auto dump = [&](const Bytes& bytes) {
                        if (n+20 > bytes.size()) return std::string();
                        float p[5];
                        std::memcpy(p,bytes.data()+n,sizeof p);
                        return std::to_string(int(p[0])) + "," + std::to_string(int(p[1])) + " uv " + std::to_string(int(p[3]*256)) + "," + std::to_string(int(p[4]*256));
                    };
                    detail += " expected "+dump(expected)+" got "+dump(d.vertices);
                }
            }
        }
        totals.check("draws",same && bytes,detail);
        totals.check("bytes in identical buffers",bytes,detail,int(expected.size()));
    }
    totals.check("frames",totals.failures == before);
}
}

namespace {
using namespace mc;
void widgetFrame(ScreenHost& h, GuiGraphics& g, int mode) {
    auto draw = [&](Widget& w){
        if (mode == 2) w.setFocused(true);
        if (mode == 3) w.active = false;
        w.draw(g,mode == 1 ? w.box.x+1 : -1,mode == 1 ? w.box.y+1 : -1,0);
    };
    auto lit = Component::literal;
    Button done(h,{10,10,100,20},Component::translatable("gui.done"));
    draw(done);
    Button image(h,{120,10,20,20},{});
    image.kind = Button::Image;
    image.sprite = "hud/crosshair";
    draw(image);
    Button icon(h,{150,10,100,20},lit("Go"));
    icon.kind = Button::Icon;
    icon.sprite = image.sprite;
    draw(icon);
    Button link(h,{260,10,60,20},lit("Link"));
    link.kind = Button::Link;
    draw(link);
    Checkbox check(h,{10,40,100,17},lit("Check"),(mode & 1) != 0);
    draw(check);
    CycleButton cycle(h,{120,40,100,20},lit("Mode"),{lit("A"),lit("B")},mode & 1);
    draw(cycle);
    Slider slider(h,{230,40,100,20},lit("Speed"),.625);
    draw(slider);
    EditBox edit(h,{10,70,100,20});
    edit.hint = lit("Hint");
    if (mode) edit.setValue("Hello 한글");
    if (mode == 1) edit.suggestion = " world";
    if (mode == 2) { edit.moveCursorTo(2,true); edit.preedit(Preedit{"가나다",1,1}); }
    if (mode == 3) edit.editable = false;
    draw(edit);
    TextLabel label(h,{120,70,100,20},lit("Label"));
    draw(label);
    TextLabel wrapped(h,{230,70,100,18},lit("one two three four five six"),true);
    draw(wrapped);
    MultiLineEditBox multi(h,{10,100,150,50},lit("Type"));
    multi.setMaxLength(80);
    if (mode) multi.setValue("line one\n한글 line two");
    draw(multi);
    edit.drawPreedit(g);
    g.extractDeferredElements();
}
KeyPress event(int code, int mods) {
    int scan = code > 1073741824 ? code & 1023 : code == 8 ? 42 : code == 9 ? 43 : code == 127 ? 76 :
        code == 13 ? 40 : code == 27 ? 41 : code - 93;
    return {scan,code,{mods}};
}
struct Script {
    WidgetScreen screen;
    int clicks = 0, sounds = 0;
    std::string sound;
    float volume = 0, pitch = 0;
    Button button;
    std::array<Button*,6> targets{};
    EditBox edit;
    std::string clipboard;
    explicit Script(ScreenHost& h) : screen(h), button(h,{10,10,80,20},{},[this]{ ++clicks; }), edit(h,{10,10,66,20}) {
        screen.layout(320,240);
        for (int i=0; i<6; ++i) {
            auto& b = screen.add<Button>({10+i%3*90,10+i/3*30,80,20},Component{});
            b.active = i != 1;
            targets[i] = &b;
        }
        h.clipboard = [this]{ return clipboard; };
        h.copy = [this](const std::string& s){ clipboard = s; };
        h.sound = [this](const std::string& id, float v, float p) { ++sounds; sound = id; volume = v; pitch = p; };
        edit.setFocused(true);
    }
    void click(Totals& t, const Row& r) {
        const auto& op = r.at(1);
        int mods = std::stoi(r.at(2));
        sound = "-";
        sounds = 0;
        volume = pitch = 0;
        button.active = op != "disabled";
        bool result = op == "enter" ? button.key({40,13,{mods}}) : op == "space" ? button.key({44,32,{mods}}) :
            button.pressed({15,15,op == "right" ? 3 : 1,{mods}});
        t.check("button inputs",int(result) == std::stoi(r.at(3)) && clicks == std::stoi(r.at(4)));
        t.check("button audio",sounds == int(r.at(5) != "-") && sound == r.at(5) && volume == std::stof(r.at(6)) && pitch == std::stof(r.at(7)));
    }
    void navigation(Totals& t, const Row& r) {
        screen.key(event(std::stoi(r.at(1)),std::stoi(r.at(2))));
        auto found = std::find(targets.begin(),targets.end(),screen.focused());
        int i = found == targets.end() ? -1 : int(found-targets.begin());
        t.check("focus",i == std::stoi(r.at(3)),r[1]+" expected "+r[3]+" got "+std::to_string(i));
    }
    void action(Totals& t, const Row& r) {
        auto op = r.at(1);
        int code = op == "P" ? 0 : std::stoi(r.at(2)), mods = std::stoi(r.at(3));
        MousePress mouse{double(code),15,1,{mods},op == "X"};
        bool consumed = true;
        if (op == "P") clipboard = r[2];
        else if (op == "T") consumed = edit.typed(code);
        else if (op == "K") consumed = edit.key(event(code,mods));
        else if (op == "M" || op == "X") consumed = edit.pressed(mouse);
        else if (op == "D") consumed = edit.dragged(mouse,5,0);
        else throw std::runtime_error("unknown action");
        t.check("editing",int(consumed) == std::stoi(r.at(4)) && edit.value() == r.at(5) && edit.cursor() == std::stoi(r.at(6))
            && edit.anchor() == std::stoi(r.at(7)) && edit.displayPos() == std::stoi(r.at(8)) && clipboard == r.at(9),
            op+" "+r[2]+" got "+edit.value()+" "+std::to_string(edit.cursor())+"/"+std::to_string(edit.anchor())+"/"+std::to_string(edit.displayPos()));
    }
};
}

#include "../gen/packet_ids.h"
#include <set>

namespace {
void listsFrame(ScreenHost& h, GuiGraphics& g, int n) {
    auto lit = Component::literal;
    TabBar tabs(h,{0,0,g.width(),24},{lit("A"),lit("B"),lit("C")},n%3);
    if (n == 2) tabs.setFocused(true);
    tabs.active = n != 3;
    tabs.draw(g,n == 1 ? g.width()/2 : -1,n == 1 ? 10 : -1,0);
    SelectionList list(h,{0,40,g.width(),100},10,20,220);
    list.inWorld = false;
    list.selected = 2;
    list.setScroll(n*9);
    if (n == 2) list.setFocused(true);
    list.drawRow = [](GuiGraphics& graphics,int i,GuiRect r,int,int,float) {
        graphics.text(std::to_string(i),r.x+2,r.y+2,0xffffffff);
    };
    list.draw(g,-1,-1,0);
    TextLabel focus(h,{10,155,120,17},lit("Focus"),true,true);
    ScrollArea scroll(h,{150,155,140,60},116);
    scroll.setScroll(n*9);
    scroll.drawContents = [](GuiGraphics& graphics,int,int,float) {
        for (int i=0; i<12; ++i) graphics.text(std::to_string(i),154,159+i*9,0xffffffff);
    };
    for (Widget* obj : {static_cast<Widget*>(&focus),static_cast<Widget*>(&scroll)}) {
        if (n == 2) obj->setFocused(true);
        if (n == 3) obj->active = false;
        obj->draw(g,n == 1 ? obj->box.x+1 : -1,n == 1 ? obj->box.y+1 : -1,0);
    }
}
int verify(const std::string& list, const std::string& path) {
    std::vector<std::filesystem::path> paths;
    std::ifstream input(std::filesystem::u8path(list));
    for (std::string s; std::getline(input,s);) if (s.find('\t') != s.npos) paths.push_back(std::filesystem::u8path(fields(s).at(1)));
    auto vanilla = Pack::open(paths.at(0)), index = Pack::open("build/fonts/assets");
    index->launcher = true;  // 게임에 든 것 (Pack::fromAssetIndex)
    std::unique_ptr<Resources> packResources;
    std::ifstream file(std::filesystem::u8path(path));
    if (!file) throw std::runtime_error("cannot read " + path);
    auto game = std::make_unique<Game>("data",nullptr);
    auto play = std::make_unique<Interaction>(*game);
    Options opts;
    ScreenHost host{*game,*play,opts};
    std::int64_t millis = 0;
    host.millis = [&]{ return millis; };
    using namespace packets;
    std::vector<std::pair<int,Bytes>> sent;
    host.send = [&](int id,const Writer& data){ sent.emplace_back(id,data.data); };
    auto packet = [&](int id,const std::string& data) {
        return sent.size() == 1 && sent[0].first == id && sent[0].second == decode(data);
    };
    ChatSession session(host);
    Hud hud;
    std::unique_ptr<ChatScreen> prompt;
    std::string promptText;
    auto& commands = session.commands;
    std::unique_ptr<Assets> assets;
    std::unique_ptr<Script> script;
    std::vector<Row> elements,draws;
    std::set<int> seen;
    std::set<std::string> frames;
    int pack = -1;
    std::string lang, request, asked;
    Row header;
    Totals totals;
    for (std::string line; std::getline(file,line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto r = fields(line);
        const auto& type = r[0];
        totals.label = line.substr(0,50);
        sent.clear();
        if (type == "C") {
            auto buf = decode(r.at(1));
            int n = Reader(buf).varint();
            totals.check("command tree",session.receive(play_in::COMMANDS,Reader(buf)) && n >= 1000 && n == int(commands.size()));
        } else if (type == "Q") {
            request = asked = r.at(1);
            commands.update(host,request);
            totals.check("server requests",commands.result.pending && packet(play_out::COMMAND_SUGGESTION,r.at(2)));
            session.receive(play_in::COMMAND_SUGGESTIONS,Reader(decode(r.at(3))));
        } else if (type == "S") {
            if (request.empty()) commands.update(host,r.at(1));
            else if (request != r.at(1)) throw std::runtime_error("mismatched Q");
            request.clear();
            const auto& a = commands.result;
            totals.check("command parse",a.parsed == std::stoi(r.at(2)),std::to_string(a.parsed));
            Row names;
            for (const auto& s : a.suggestions) names.push_back(s.text);
            bool ok = !a.pending && a.start == std::stoi(r.at(3)) && a.end == std::stoi(r.at(4)) &&
                std::equal(names.begin(),names.end(),r.begin()+5,r.end());
            std::string detail = std::to_string(a.start)+"-"+std::to_string(a.end);
            if (!ok) for (const auto& name : names) detail += " "+name;
            totals.check("suggestions",ok,detail);
        } else if (type == "H") {
            Style style;
            style.clickEvent = std::make_shared<Nbt>(parseSnbt(R"({action:"custom",id:"minecraft:test",payload:"한😀"})"));
            totals.check("custom click",chatClick(host,style) == 0 && packet(play_out::CUSTOM_CLICK_ACTION,r.at(1)));
        } else if (type == "J") {
            session.receive(play_in::CUSTOM_CHAT_COMPLETIONS,Reader(decode(r.at(1))));
            commands.update(host,"hi ");
            Row names;
            for (const auto& s : commands.result.suggestions) names.push_back(s.text);
            totals.check("custom completions",commands.result.message && std::equal(names.begin(),names.end(),r.begin()+2,r.end()));
        } else if (type == "A" || type == "I") {
            ChatSession::Signature sig;
            sig.fill(std::uint8_t(std::stoi(r.at(1))));
            sig.back() = std::uint8_t(std::stoi(r[1])*7+19);
            if (type == "I") session.ignorePending(sig);
            else {
                session.processed(sig,r.at(2) == "1");
                totals.check("ack timing",r.at(3) == "-" ? sent.empty() : packet(play_out::CHAT_ACK,r[3]));
            }
        } else if (type == "B") {
            session.timestamp = [t=std::stoll(r.at(2))]{ return t; };
            session.salt = [v=std::stoll(r.at(3))]{ return v; };
            int id = r.at(4) == "CHAT" ? play_out::CHAT : r[4] == "CHAT_COMMAND" ? play_out::CHAT_COMMAND : play_out::CHAT_COMMAND_SIGNED;
            session.submit(r.at(1));
            totals.check(r[4],packet(id,r.at(5)),sent.empty() ? "no packet" : std::to_string(sent[0].first));
        } else if (type == "P") {
            pack = std::stoi(r.at(1));
            if (!seen.insert(pack).second) throw std::runtime_error("duplicate pack");
            assets.reset();
            std::vector<std::shared_ptr<Pack>> stack{vanilla,index};
            if (pack) stack.push_back(Pack::open(paths.at(pack)));
            packResources = std::make_unique<Resources>(std::move(stack));
            host.resources = packResources.get();
            assets = std::make_unique<Assets>(*host.resources);
            host.font = &assets->font;
            lang.clear();
        } else if (!assets) throw std::runtime_error("missing P");
        else if (type == "L") {
            lang = r.at(1);
            assets->language = Language::load(*host.resources,lang);
            host.language = &assets->language;
            script = std::make_unique<Script>(host);
        } else if (type == "R") script->action(totals,r);
        else if (type == "N") script->navigation(totals,r);
        else if (type == "K") script->click(totals,r);
        else if (type == "U") {
            if (!prompt || promptText != r.at(1)) {
                promptText = r[1];
                prompt = std::make_unique<ChatScreen>(host,session,hud);
                prompt->layout(320,240);
                prompt->insertText(promptText,true);
            }
            prompt->key(event(std::stoi(r.at(2)),std::stoi(r.at(3))));
            totals.check("completion keys",prompt->editor().value() == r.at(4) && prompt->editor().cursor() == std::stoi(r.at(5)),
                         prompt->editor().value());
        }
        else if (type == "T") assets->sort[r.at(1)] = std::stoi(r.at(2));
        else if (type == "F" && header.empty()) header = r;
        else if (type == "E" && r.size() == 8) elements.push_back(std::move(r));
        else if (type == "D" && r.size() == 10) draws.push_back(std::move(r));
        else if (type == "Z" && !elements.empty() && !draws.empty()) {
            const auto& name = header.at(1);
            int w = std::stoi(header.at(2)), h = std::stoi(header.at(3)), scale = std::stoi(header.at(4));
            totals.label = std::to_string(pack)+lang+name+"x"+header.at(4);
            if (!frames.insert(totals.label).second) throw std::runtime_error("duplicate frame");
            GuiGraphics g(w,h,scale,assets->atlas,assets->fonts,assets->font,assets->language);
            millis = 0;
            if (name.back() == '2' && name.find("chat") != 0) host.input = InputType::Tab;  // 정답도 초점을 키보드로 그린다
            if (name.find("widgets") == 0) widgetFrame(host,g,name.back()-'0');
            else if (name.find("tooltip") == 0) {
                int n = name.back()-'0', x = n == 3 ? g.width()-84 : 10, y = n == 3 ? g.height()-24 : 10;
                Button tip(host,{x,y,80,20},Component::literal("Tip"));
                tip.tooltip = Component::literal("Hover 한글");
                tip.tooltipDelay = 100;
                if (n == 2) { tip.keyboardFocus = true; tip.setFocused(true); }
                int mx = n == 2 ? -1 : x+75, my = n == 2 ? -1 : y+8;
                tip.draw(g,mx,my,0);
                millis = n == 0 ? 100 : 101;
                tip.draw(g,mx,my,0);
                g.extractDeferredElements();
            }
            else if (name.find("lists") == 0) listsFrame(host,g,name.back()-'0');
            else if (name.find("chat") == 0) {
                const char* cases[] = {"/gamem","/gamemode ","/tp @","/say Hello"};
                ChatScreen chat(host,session,hud);
                chat.layout(g.width(),g.height());
                chat.insertText(cases[name.back()-'0'],true);
                chat.drawEditor(g,-1,-1,0);
            }
            else throw std::runtime_error("unknown frame " + name);
            host.input = InputType::Mouse;
            int before = totals.failures;
            compare(totals,g,assets->renderer.prepare(g),elements,draws);
            totals.check(std::to_string(pack)+lang+name.substr(0,name.size()-1),before == totals.failures);
            elements.clear(); draws.clear(); header.clear(); assets->sort.clear();
        } else throw std::runtime_error("unknown row "+type);
    }
    // 범위가 글보다 길거나 없는 자리인 제안, 모르는 인수: 바닐라는 넘어간다
    for (const auto& [start, len, shown] : std::vector<std::array<int,3>>{{{1,1000,1}}, {{1000,1,0}}, {{-1,1,0}}}) {
        sent.clear(), commands.update(host,""), sent.clear(), commands.update(host,asked);
        if (sent.empty()) throw std::runtime_error("no request");
        session.receive(play_in::COMMAND_SUGGESTIONS,Reader(Writer().varint(Reader(sent.back().second).varint()).varint(start).varint(len).varint(1).utf("zz").u8(0).data));
        const auto& got = commands.result.suggestions;
        totals.check("suggestion range",!commands.result.pending && std::any_of(got.begin(),got.end(),[](const auto& s) { return s.text.find("zz") != s.text.npos; }) == bool(shown),std::to_string(start));
    }
#if MC < 260400
    session.receive(play_in::COMMANDS,Reader(Writer().varint(3).u8(0).varint(2).varint(1).varint(2).u8(2).varint(0).utf("odd").varint(99999).u8(5).varint(0).utf("fine").varint(0).data));
    commands.update(host,"/f");
    totals.check("unknown argument",commands.size() == 3 && commands.result.suggestions.size() == 1 && commands.result.suggestions[0].text.find("fine") != std::string::npos);
#endif
    totals.label = "coverage";
    for (auto expected : std::map<std::string,int>{{"command tree",1},{"command parse",24},{"server requests",1},{"ack timing",81},
             {"CHAT",2},{"CHAT_COMMAND",2},{"CHAT_COMMAND_SIGNED",2},{"custom click",1},{"custom completions",4},
             {"focus",14},{"editing",33},{"completion keys",21},{"button inputs",5},{"frames",128*int(seen.size())}})
        totals.check("script coverage",totals.counts[expected.first].second == expected.second,expected.first);
    totals.check("packs",seen.size() >= 2 && seen.count(0));
    for (int id : seen) for (auto code : {"en_us","ko_kr"}) for (auto kind : {"widgets","lists","chat","tooltip"})
        for (int n=0; n<4; ++n) for (int s=1; s<=4; ++s)
            totals.check("scale coverage",frames.count(std::to_string(id)+code+kind+std::to_string(n)+"x"+std::to_string(s)) != 0);
    if (!header.empty() || !elements.empty() || !draws.empty() || !request.empty()) throw std::runtime_error("incomplete oracle");
    std::cout << commands.size() << " nodes\n";
    for (const auto& [name, pair] : totals.counts) std::cout << name << " " << pair.first << "/" << pair.second << "\n";
    return totals.failures ? 1 : 0;
}
}

int main(int argc, char** argv) try {
    mc::loadItems("data/item_components.tsv");
    return verify(argc>1 ? argv[1] : "dev/packs.txt",argc>2 ? argv[2] : "build/chat/oracle.tsv");
} catch (const std::exception& e) {
    std::cerr << "verify_chat: " << e.what() << "\n";
    return 1;
}
